#!/usr/bin/env python3
"""Collect, parse, and merge installed app metadata from Android and iOS on Windows."""

from __future__ import annotations

import argparse
import csv
import json
import re
import shutil
import subprocess
import sys
import urllib.error
import urllib.parse
import urllib.request
from dataclasses import asdict, dataclass, field
from pathlib import Path
from typing import Any


@dataclass
class AppRecord:
    platform: str
    app_identifier: str
    app_id: str | None = None
    original_name: str | None = None
    localized_name: str | None = None
    version: str | None = None
    size_bytes: int | None = None
    store_link: str | None = None
    extra: dict[str, Any] = field(default_factory=dict)


def decode_bytes(raw: bytes) -> str:
    """Decode command output bytes as UTF-8 with replacement fallback."""
    return raw.decode("utf-8", errors="replace")


def run_cmd(cmd: list[str]) -> tuple[int, str, str]:
    """Execute a command and return (returncode, stdout_str, stderr_str) decoded as UTF-8."""
    proc = subprocess.run(
        cmd,
        capture_output=True,
        text=False,
        check=False,
    )
    return proc.returncode, decode_bytes(proc.stdout), decode_bytes(proc.stderr)


def read_text_file(path: Path) -> str:
    """Read a text/log file as UTF-8, repairing cp1252 mojibake only if present."""
    text = path.read_text(encoding="utf-8", errors="replace")
    if "\ufffd" in text:
        try:
            raw_bytes = path.read_bytes()
            return decode_bytes(raw_bytes)
        except OSError:
            pass
    return text


# ---------------------------------------------------------------------------
# Android: adb + stat/ls + aapt2
# ---------------------------------------------------------------------------

def parse_adb_packages(text: str) -> dict[str, dict[str, Any]]:
    """Parse `adb shell pm list packages -f` and `adb shell cmd package list packages -i`."""
    apps: dict[str, dict[str, Any]] = {}
    for line in text.splitlines():
        line = line.strip()
        if not line.startswith("package:"):
            continue
        payload = line.removeprefix("package:")
        # Format from `-f`: /data/app/.../base.apk=com.example.app
        if "=" in payload and payload.rsplit("=", 1)[1].count(".") >= 1:
            apk_path, pkg = payload.rsplit("=", 1)
            entry = apps.setdefault(pkg.strip(), {"apk_paths": []})
            if apk_path.strip() not in entry["apk_paths"]:
                entry["apk_paths"].append(apk_path.strip())
        else:
            # Format from `-i`: com.example.app  installer=com.android.vending
            parts = payload.split()
            pkg = parts[0].strip()
            entry = apps.setdefault(pkg, {"apk_paths": []})
            for part in parts[1:]:
                if part.startswith("installer="):
                    entry["installer"] = part.split("=", 1)[1].strip()
    return apps


def fetch_remote_apk_sizes(adb_path: str, apk_paths: list[str], batch_size: int = 50) -> dict[str, int]:
    """Query byte sizes of remote APK paths in batched `adb shell stat` calls (with `ls` fallback)."""
    sizes: dict[str, int] = {}
    unique_paths = list(dict.fromkeys(p for p in apk_paths if p))
    if not unique_paths:
        return sizes

    for i in range(0, len(unique_paths), batch_size):
        chunk = unique_paths[i : i + batch_size]
        quoted = " ".join(f"'{p}'" for p in chunk)
        rc, out, _ = run_cmd([adb_path, "shell", f"stat -c '%n|%s' {quoted} 2>/dev/null"])
        parsed_any = False
        if rc == 0 and out.strip():
            for line in out.splitlines():
                if "|" in line:
                    path_part, size_part = line.rsplit("|", 1)
                    if size_part.strip().isdigit():
                        sizes[path_part.strip()] = int(size_part.strip())
                        parsed_any = True

        if not parsed_any:
            rc_ls, out_ls, _ = run_cmd([adb_path, "shell", f"ls -l {quoted} 2>/dev/null"])
            if rc_ls == 0 and out_ls.strip():
                for line in out_ls.splitlines():
                    parts = line.split()
                    # Typical toybox/toolbox `ls -l`: perms links owner group size date time path
                    if len(parts) >= 8 and parts[4].isdigit():
                        sizes[parts[-1]] = int(parts[4])

    return sizes


def select_localized_label(labels: dict[str, str], locale: str, default_label: str | None) -> str | None:
    """Select localized label by exact locale, language prefix, split/region match, or default."""
    lang_prefix = locale.split("-", 1)[0].lower()
    locale_lower = locale.lower()

    # Exact match (case-insensitive)
    for k, v in labels.items():
        if k.lower() == locale_lower:
            return v

    # Exact language prefix match (e.g. "fr")
    for k, v in labels.items():
        if k.lower() == lang_prefix:
            return v

    # Regional/script variant starting with "<lang>-" (e.g. "fr-FR", "fr-CA")
    for k, v in labels.items():
        if k.lower().startswith(f"{lang_prefix}-"):
            return v

    return default_label


def parse_aapt2_badging(text: str, locale: str = "fr") -> dict[str, Any]:
    """Parse `aapt2 dump badging <file.apk>` for package name, version, and labels."""
    info: dict[str, Any] = {"labels": {}}
    pkg_match = re.search(
        r"package:\s+name='([^']+)'(?:\s+versionCode='([^']*)')?(?:\s+versionName='([^']*)')?",
        text,
    )
    if pkg_match:
        info["package"] = pkg_match.group(1)
        info["version_code"] = pkg_match.group(2)
        info["version_name"] = pkg_match.group(3)

    labels: dict[str, str] = {}
    default_label: str | None = None

    for line in text.splitlines():
        s = line.strip()
        m = re.match(r"^application-label(?:-([A-Za-z0-9_-]+))?:'(.*)'$", s)
        if not m:
            continue
        loc_tag, val = m.group(1), m.group(2)
        if loc_tag is None:
            default_label = val
            labels["default"] = val
        else:
            labels[loc_tag] = val

    info["labels"] = labels
    info["original_name"] = default_label
    info["localized_name"] = select_localized_label(labels, locale=locale, default_label=default_label)
    return info


def merge_badging_dicts(base_info: dict[str, Any], extra_info: dict[str, Any], locale: str) -> dict[str, Any]:
    """Merge labels/metadata from a split APK badging result into a base badging dict."""
    merged = dict(base_info)
    merged_labels: dict[str, str] = dict(base_info.get("labels") or {})
    extra_labels: dict[str, str] = dict(extra_info.get("labels") or {})

    for k, v in extra_labels.items():
        if k != "default":
            merged_labels[k] = v
        elif "default" not in merged_labels:
            merged_labels["default"] = v

    merged["labels"] = merged_labels
    merged["version_name"] = merged.get("version_name") or extra_info.get("version_name")
    merged["version_code"] = merged.get("version_code") or extra_info.get("version_code")

    default_label = merged_labels.get("default") or merged.get("original_name") or extra_info.get("original_name")
    merged["original_name"] = default_label
    merged["localized_name"] = select_localized_label(merged_labels, locale=locale, default_label=default_label)
    return merged


def apk_paths_to_pull(apk_paths: list[str], locale: str) -> list[str]:
    """Choose base APK plus relevant localized split APKs (e.g., split_config.fr.apk)."""
    if not apk_paths:
        return []
    lang_prefix = locale.split("-", 1)[0].lower()
    locale_lower = locale.lower()
    selected: list[str] = []

    for p in apk_paths:
        lower = p.lower()
        if lower.endswith("/base.apk") or lower == "base.apk":
            selected.append(p)
        elif f"split_config.{locale_lower}.apk" in lower or f"split_config.{lang_prefix}.apk" in lower:
            selected.append(p)

    return selected if selected else [apk_paths[0]]


def collect_android(
    adb_path: str = "adb",
    aapt2_path: str | None = "aapt2",
    adb_out: Path | None = None,
    aapt2_out: Path | None = None,
    locale: str = "fr",
    pull_apks: bool = False,
    keep_apks: bool = False,
    third_party_only: bool = False,
    temp_dir: Path = Path("./_apk_tmp"),
) -> list[AppRecord]:
    if adb_out is not None:
        adb_text = read_text_file(adb_out)
    else:
        cmd = [adb_path, "shell", "pm", "list", "packages", "-f"]
        if third_party_only:
            cmd.append("-3")
        rc, out, err = run_cmd(cmd)
        if rc != 0:
            raise RuntimeError(f"adb pm list failed ({rc}): {err.strip()}")
        adb_text = out

    pkg_map = parse_adb_packages(adb_text)

    badging_by_pkg: dict[str, dict[str, Any]] = {}
    if aapt2_out is not None:
        aapt_text = read_text_file(aapt2_out)
        parsed = parse_aapt2_badging(aapt_text, locale=locale)
        if "package" in parsed:
            badging_by_pkg[parsed["package"]] = parsed
    elif aapt2_path and pull_apks and adb_out is None:
        temp_dir.mkdir(parents=True, exist_ok=True)
        try:
            for idx, (pkg, meta) in enumerate(sorted(pkg_map.items())):
                targets = apk_paths_to_pull(meta.get("apk_paths", []), locale=locale)
                if not targets:
                    continue
                pkg_dir = temp_dir / pkg
                pkg_dir.mkdir(parents=True, exist_ok=True)
                pkg_badging: dict[str, Any] = {"package": pkg, "labels": {}}

                for t_idx, remote_apk in enumerate(targets):
                    local_apk = pkg_dir / f"{t_idx}_{Path(remote_apk).name}"
                    rc_pull, _, _ = run_cmd([adb_path, "pull", remote_apk, str(local_apk)])
                    if rc_pull == 0 and local_apk.exists():
                        rc_aapt, aapt_out_str, _ = run_cmd([aapt2_path, "dump", "badging", str(local_apk)])
                        if rc_aapt == 0:
                            parsed_part = parse_aapt2_badging(aapt_out_str, locale=locale)
                            pkg_badging = merge_badging_dicts(pkg_badging, parsed_part, locale=locale)

                if pkg_badging.get("labels"):
                    badging_by_pkg[pkg] = pkg_badging

                if not keep_apks and pkg_dir.exists():
                    shutil.rmtree(pkg_dir, ignore_errors=True)
        finally:
            if not keep_apks and temp_dir.exists():
                shutil.rmtree(temp_dir, ignore_errors=True)

    all_apk_paths: list[str] = [p for meta in pkg_map.values() for p in meta.get("apk_paths", [])]
    remote_sizes: dict[str, int] = fetch_remote_apk_sizes(adb_path, all_apk_paths) if adb_out is None else {}

    records: list[AppRecord] = []
    for pkg, meta in sorted(pkg_map.items()):
        version: str | None = None
        apk_paths: list[str] = meta.get("apk_paths", [])

        if remote_sizes:
            matched_sizes = [remote_sizes[p] for p in apk_paths if p in remote_sizes]
            size_bytes: int | None = sum(matched_sizes) if matched_sizes else None
        else:
            size_bytes = None

        if adb_out is None:
            rc_dump, dump_out, _ = run_cmd([adb_path, "shell", "dumpsys", "package", pkg])
            if rc_dump == 0:
                for line in dump_out.splitlines():
                    s = line.strip()
                    if s.startswith("versionName="):
                        version = s.split("=", 1)[1].strip()
                        break

        b = badging_by_pkg.get(pkg, {})
        version = b.get("version_name") or version
        localized = b.get("localized_name")
        original = b.get("original_name")

        records.append(
            AppRecord(
                platform="android",
                app_identifier=pkg,
                app_id=None,
                original_name=original,
                localized_name=localized,
                version=version,
                size_bytes=size_bytes,
                store_link=f"https://play.google.com/store/apps/details?id={urllib.parse.quote(pkg)}",
                extra={
                    "apk_paths": apk_paths,
                    "installer": meta.get("installer"),
                },
            )
        )

    return records


# ---------------------------------------------------------------------------
# iOS: ideviceinstaller / pymobiledevice3 + iTunes Lookup API
# ---------------------------------------------------------------------------

def parse_ideviceinstaller_list(text: str) -> list[dict[str, Any]]:
    """Parse `ideviceinstaller -l` output."""
    items: list[dict[str, Any]] = []
    for line in text.splitlines():
        s = line.strip()
        if not s or s.startswith("CFBundleIdentifier") or s.startswith("Total:"):
            continue
        m = re.match(r'^([^,\s]+),\s*"([^"]*)"\s*,\s*"([^"]*)"\s*$', s)
        if m:
            items.append(
                {
                    "bundle_id": m.group(1).strip(),
                    "version": m.group(2).strip() or None,
                    "display_name": m.group(3).strip() or None,
                }
            )
            continue
        parts = re.split(r"\s{2,}|\t+", s, maxsplit=1)
        if len(parts) == 2 and "." in parts[0]:
            items.append(
                {
                    "bundle_id": parts[0].strip(),
                    "version": None,
                    "display_name": parts[1].strip() or None,
                }
            )
    return items


def parse_pymobiledevice3_apps(text: str) -> list[dict[str, Any]]:
    """Parse JSON or key-value output from `pymobiledevice3 apps list`."""
    stripped = text.strip()
    if not stripped:
        return []
    try:
        data = json.loads(stripped)
        if isinstance(data, dict):
            return [
                {
                    "bundle_id": k,
                    "display_name": v.get("CFBundleDisplayName") or v.get("CFBundleName") if isinstance(v, dict) else None,
                    "version": v.get("CFBundleShortVersionString") or v.get("CFBundleVersion") if isinstance(v, dict) else None,
                }
                for k, v in data.items()
            ]
        if isinstance(data, list):
            out = []
            for item in data:
                if isinstance(item, dict):
                    bid = item.get("CFBundleIdentifier") or item.get("bundle_id") or item.get("id")
                    if bid:
                        out.append(
                            {
                                "bundle_id": str(bid),
                                "display_name": item.get("CFBundleDisplayName") or item.get("CFBundleName") or item.get("name"),
                                "version": item.get("CFBundleShortVersionString") or item.get("CFBundleVersion") or item.get("version"),
                            }
                        )
            return out
    except json.JSONDecodeError:
        pass

    return parse_ideviceinstaller_list(stripped)


def lookup_itunes_batch(bundle_ids: list[str], country: str = "fr", batch_size: int = 100) -> dict[str, dict[str, Any]]:
    """Query Apple iTunes Lookup API in batches by bundleId."""
    results_by_bid: dict[str, dict[str, Any]] = {}
    for i in range(0, len(bundle_ids), batch_size):
        chunk = bundle_ids[i : i + batch_size]
        query = urllib.parse.urlencode({"id": ",".join(chunk), "country": country})
        url = f"https://itunes.apple.com/lookup?{query}"
        req = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0"})
        try:
            with urllib.request.urlopen(req, timeout=15) as resp:
                payload = json.loads(decode_bytes(resp.read()))
                for item in payload.get("results", []):
                    bid = item.get("bundleId")
                    if bid:
                        results_by_bid[bid] = item
        except (urllib.error.URLError, TimeoutError, json.JSONDecodeError):
            continue
    return results_by_bid


def collect_ios(
    ideviceinstaller_path: str = "ideviceinstaller",
    pymobiledevice3_path: str = "pymobiledevice3",
    idevice_out: Path | None = None,
    pymobile_out: Path | None = None,
    lookup_itunes: bool = True,
    country: str = "fr",
) -> list[AppRecord]:
    raw_items: list[dict[str, Any]] = []

    if idevice_out is not None:
        raw_items.extend(parse_ideviceinstaller_list(read_text_file(idevice_out)))
    elif pymobile_out is not None:
        raw_items.extend(parse_pymobiledevice3_apps(read_text_file(pymobile_out)))
    else:
        rc, out, _ = run_cmd([ideviceinstaller_path, "-l"])
        if rc == 0 and out.strip():
            raw_items.extend(parse_ideviceinstaller_list(out))
        else:
            rc2, out2, err2 = run_cmd([pymobiledevice3_path, "apps", "list"])
            if rc2 != 0:
                raise RuntimeError(f"iOS tool failed ({rc2}): {err2.strip()}")
            raw_items.extend(parse_pymobiledevice3_apps(out2))

    bundle_ids = sorted({item["bundle_id"] for item in raw_items if item.get("bundle_id")})
    itunes_map = lookup_itunes_batch(bundle_ids, country=country) if (lookup_itunes and bundle_ids) else {}

    records: list[AppRecord] = []
    for item in raw_items:
        bid = item["bundle_id"]
        store = itunes_map.get(bid, {})
        track_id = store.get("trackId")
        file_size = store.get("fileSizeBytes")
        size_bytes = int(file_size) if str(file_size).isdigit() else None
        store_name = store.get("trackName")
        localized_name = item.get("display_name") or store_name
        original_name = store_name or item.get("display_name")

        records.append(
            AppRecord(
                platform="ios",
                app_identifier=bid,
                app_id=str(track_id) if track_id is not None else None,
                original_name=original_name,
                localized_name=localized_name,
                version=item.get("version") or store.get("version"),
                size_bytes=size_bytes,
                store_link=store.get("trackViewUrl"),
                extra={"artist_name": store.get("artistName")},
            )
        )

    return records


# ---------------------------------------------------------------------------
# Output & CLI
# ---------------------------------------------------------------------------

def write_csv(records: list[AppRecord], path: Path) -> None:
    fieldnames = [
        "platform",
        "original_name",
        "localized_name",
        "version",
        "size_bytes",
        "store_link",
        "app_id",
        "app_identifier",
    ]
    with path.open("w", newline="", encoding="utf-8") as f:
        writer = csv.DictWriter(f, fieldnames=fieldnames)
        writer.writeheader()
        for r in records:
            row = asdict(r)
            writer.writerow({k: row.get(k) for k in fieldnames})


def main() -> int:
    parser = argparse.ArgumentParser(description="Collect and merge Android & iOS app inventories.")
    parser.add_argument("--run-android", action="store_true", help="Invoke adb / stat / aapt2 live")
    parser.add_argument("--run-ios", action="store_true", help="Invoke ideviceinstaller / pymobiledevice3 live")
    parser.add_argument("--adb-path", default="adb")
    parser.add_argument("--aapt2-path", default="aapt2")
    parser.add_argument("--ideviceinstaller-path", default="ideviceinstaller")
    parser.add_argument("--pymobiledevice3-path", default="pymobiledevice3")
    parser.add_argument("--adb-out", type=Path, help="Path to saved `adb shell pm list packages -f` output")
    parser.add_argument("--aapt2-out", type=Path, help="Path to saved `aapt2 dump badging` output")
    parser.add_argument("--idevice-out", type=Path, help="Path to saved `ideviceinstaller -l` output")
    parser.add_argument("--pymobile-out", type=Path, help="Path to saved `pymobiledevice3 apps list` output")
    parser.add_argument("--pull-apks", action="store_true", help="Pull APKs over adb and run aapt2 badging")
    parser.add_argument("--keep-apks", action="store_true", help="Keep pulled APK files in temp dir after badging")
    parser.add_argument("--third-party-only", action="store_true", help="List only third-party Android packages (-3)")
    parser.add_argument("--locale", default="fr", help="Preferred locale tag for localized name (e.g., fr, fr-FR, en)")
    parser.add_argument("--country", default="fr", help="App Store storefront country code for iTunes lookup")
    parser.add_argument("--no-itunes-lookup", action="store_true", help="Skip iTunes Lookup API requests")
    parser.add_argument("--json-out", type=Path, default=Path("apps_merged.json"))
    parser.add_argument("--csv-out", type=Path, default=Path("apps_merged.csv"))

    args = parser.parse_args()
    merged: list[AppRecord] = []

    if args.run_android or args.adb_out or args.aapt2_out:
        merged.extend(
            collect_android(
                adb_path=args.adb_path,
                aapt2_path=args.aapt2_path,
                adb_out=args.adb_out,
                aapt2_out=args.aapt2_out,
                locale=args.locale,
                pull_apks=args.pull_apks,
                keep_apks=args.keep_apks,
                third_party_only=args.third_party_only,
            )
        )

    if args.run_ios or args.idevice_out or args.pymobile_out:
        merged.extend(
            collect_ios(
                ideviceinstaller_path=args.ideviceinstaller_path,
                pymobiledevice3_path=args.pymobiledevice3_path,
                idevice_out=args.idevice_out,
                pymobile_out=args.pymobile_out,
                lookup_itunes=not args.no_itunes_lookup,
                country=args.country,
            )
        )

    if not merged:
        parser.print_help()
        return 1

    args.json_out.write_text(
        json.dumps([asdict(r) for r in merged], indent=2, ensure_ascii=False),
        encoding="utf-8",
    )
    write_csv(merged, args.csv_out)
    print(f"Wrote {len(merged)} records to {args.json_out} and {args.csv_out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())