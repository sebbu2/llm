#!/usr/bin/env python3
"""Collect, parse, and merge installed app metadata from Android and iOS on Windows."""

from __future__ import annotations

import argparse
import csv
import ctypes
import json
import os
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

__version__ = "1.4.1"

KNOWN_INSTALLERS: dict[str, str] = {
    "com.android.vending": "google_play",
    "com.sec.android.app.samsungapps": "samsung_store",
    "com.amazon.venezia": "amazon_appstore",
    "org.fdroid.fdroid": "fdroid",
    "org.fdroid.fdroid.privileged": "fdroid",
    "dev.imranr.obtainium": "obtainium",
}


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
    installer: str | None = None
    install_source: str | None = None
    extra: dict[str, Any] = field(default_factory=dict)


def classify_installer(installer: str | None, platform: str = "android") -> str:
    """Map an installer package identifier to a readable source label."""
    if platform != "android":
        return "app_store"
    if not installer or installer.lower() == "null":
        return "direct_or_sideload"
    if installer in KNOWN_INSTALLERS:
        return KNOWN_INSTALLERS[installer]
    return f"app:{installer}"


def configure_utf8_console() -> None:
    """Configure Python stdio and Windows console output code page (CP 65001) to UTF-8."""
    os.environ.setdefault("PYTHONIOENCODING", "utf-8")
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            try:
                stream.reconfigure(encoding="utf-8", errors="replace")
            except (OSError, ValueError):
                pass

    if sys.platform == "win32":
        try:
            kernel32 = ctypes.windll.kernel32
            kernel32.SetConsoleOutputCP(65001)
            kernel32.SetConsoleCP(65001)
        except Exception:
            pass


def log_verbose(verbosity: int, msg: str, min_level: int = 1) -> None:
    """Write diagnostic output to stderr when verbosity meets min_level."""
    if verbosity >= min_level:
        print(msg, file=sys.stderr)


def decode_bytes(raw: bytes) -> str:
    """Decode command output bytes as UTF-8 with replacement fallback."""
    return raw.decode("utf-8", errors="replace")


def format_cmd_for_log(cmd: list[str]) -> str:
    """Format a command argument list for readable verbose display."""
    return " ".join(f'"{arg}"' if (" " in arg or "\t" in arg) else arg for arg in cmd)


def run_cmd(cmd: list[str], verbosity: int = 0) -> tuple[int, str, str]:
    """Execute a command and optionally log sent command (-v) and received output (-vv)."""
    log_verbose(verbosity, f"[CMD] {format_cmd_for_log(cmd)}", min_level=1)
    proc = subprocess.run(
        cmd,
        capture_output=True,
        text=False,
        check=False,
    )
    out = decode_bytes(proc.stdout)
    err = decode_bytes(proc.stderr)
    if verbosity >= 2:
        log_verbose(verbosity, f"[RC] {proc.returncode}", min_level=2)
        if out:
            log_verbose(verbosity, f"[STDOUT]\n{out.rstrip()}", min_level=2)
        if err:
            log_verbose(verbosity, f"[STDERR]\n{err.rstrip()}", min_level=2)
    return proc.returncode, out, err


def read_text_file(path: Path) -> str:
    """Read a text/log file as UTF-8 with replacement fallback."""
    text = path.read_text(encoding="utf-8", errors="replace")
    if "\ufffd" in text:
        try:
            return decode_bytes(path.read_bytes())
        except OSError:
            pass
    return text


# ---------------------------------------------------------------------------
# Separate Names / IDs Cache File
# ---------------------------------------------------------------------------

def cache_key(platform: str, app_identifier: str) -> str:
    return f"{platform}:{app_identifier}"


def load_names_cache(path: Path) -> dict[str, dict[str, Any]]:
    """Load cached app metadata including store_link and size_bytes."""
    if not path.exists():
        return {}
    try:
        raw = json.loads(read_text_file(path))
    except json.JSONDecodeError:
        return {}

    entries: dict[str, dict[str, Any]] = {}
    if isinstance(raw, dict):
        items = raw.values()
    elif isinstance(raw, list):
        items = raw
    else:
        return {}

    for item in items:
        if not isinstance(item, dict):
            continue
        plat = item.get("platform")
        ident = item.get("app_identifier")
        raw_size = item.get("size_bytes")
        size_val = int(raw_size) if raw_size is not None and str(raw_size).isdigit() else None
        if plat and ident:
            entries[cache_key(str(plat), str(ident))] = {
                "platform": str(plat),
                "original_name": item.get("original_name"),
                "localized_name": item.get("localized_name"),
                "app_id": item.get("app_id"),
                "store_link": item.get("store_link"),
                "size_bytes": size_val,
                "app_identifier": str(ident),
                "locale": item.get("locale"),
            }
    return entries


def save_names_cache(path: Path, cache: dict[str, dict[str, Any]]) -> None:
    """Write cached entries sorted by key."""
    ordered = [cache[k] for k in sorted(cache.keys())]
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(ordered, indent=2, ensure_ascii=False), encoding="utf-8")


def update_names_cache_from_records(
    cache: dict[str, dict[str, Any]],
    records: list[AppRecord],
    locale: str,
    force_names: bool,
) -> None:
    """Update cache from collected records while preserving known fields."""
    for r in records:
        key = cache_key(r.platform, r.app_identifier)
        existing = cache.get(key)
        if existing and not force_names:
            cache[key] = {
                "platform": r.platform,
                "original_name": existing.get("original_name") or r.original_name,
                "localized_name": existing.get("localized_name") or r.localized_name,
                "app_id": existing.get("app_id") or r.app_id,
                "store_link": existing.get("store_link") or r.store_link,
                "size_bytes": existing.get("size_bytes") if existing.get("size_bytes") is not None else r.size_bytes,
                "app_identifier": r.app_identifier,
                "locale": existing.get("locale") or locale,
            }
        else:
            cache[key] = {
                "platform": r.platform,
                "original_name": r.original_name,
                "localized_name": r.localized_name,
                "app_id": r.app_id,
                "store_link": r.store_link,
                "size_bytes": r.size_bytes,
                "app_identifier": r.app_identifier,
                "locale": locale,
            }


def apply_names_cache_to_records(
    records: list[AppRecord],
    cache: dict[str, dict[str, Any]],
) -> None:
    """Populate fields from cache when available."""
    for r in records:
        entry = cache.get(cache_key(r.platform, r.app_identifier))
        if not entry:
            continue
        if entry.get("original_name") is not None:
            r.original_name = entry.get("original_name")
        if entry.get("localized_name") is not None:
            r.localized_name = entry.get("localized_name")
        if entry.get("app_id") is not None and r.app_id is None:
            r.app_id = entry.get("app_id")
        if entry.get("store_link") is not None and r.store_link is None:
            r.store_link = entry.get("store_link")
        if entry.get("size_bytes") is not None and r.size_bytes is None:
            r.size_bytes = entry.get("size_bytes")


# ---------------------------------------------------------------------------
# Android: adb + stat/ls + dumpsys + aapt2 (local or remote on device)
# ---------------------------------------------------------------------------

def parse_adb_packages(text: str, mode: str | None = None) -> dict[str, dict[str, Any]]:
    """Parse `adb shell pm list packages -f` (`mode='f'`) and `-i` (`mode='i'`)."""
    apps: dict[str, dict[str, Any]] = {}
    for raw_line in text.splitlines():
        line = raw_line.strip()
        if not line.startswith("package:"):
            continue
        payload = line.removeprefix("package:").strip()

        is_f = (mode == "f") or (
            mode is None
            and "installer=" not in payload
            and "=" in payload
            and payload.rsplit("=", 1)[1].strip().lower() != "null"
        )

        if is_f and "=" in payload:
            apk_path, pkg = payload.rsplit("=", 1)
            pkg = pkg.strip()
            entry = apps.setdefault(pkg, {"apk_paths": []})
            clean_path = apk_path.strip()
            if clean_path and clean_path not in entry["apk_paths"]:
                entry["apk_paths"].append(clean_path)
        else:
            m_inst = re.search(r"\binstaller=([^\s]+)", payload)
            pkg = re.split(r"\s+", payload, maxsplit=1)[0].strip()
            if not pkg:
                continue
            entry = apps.setdefault(pkg, {"apk_paths": []})
            if m_inst:
                val = m_inst.group(1).strip()
                entry["installer"] = None if val.lower() == "null" else val
    return apps


def fetch_remote_apk_sizes(
    adb_path: str,
    apk_paths: list[str],
    batch_size: int = 50,
    verbosity: int = 0,
) -> dict[str, int]:
    """Query byte sizes of remote APK paths in batched `adb shell stat` calls (with `ls` fallback)."""
    sizes: dict[str, int] = {}
    unique_paths = list(dict.fromkeys(p for p in apk_paths if p))
    if not unique_paths:
        return sizes

    for i in range(0, len(unique_paths), batch_size):
        chunk = unique_paths[i : i + batch_size]
        quoted = " ".join(f"'{p}'" for p in chunk)
        rc, out, _ = run_cmd([adb_path, "shell", f"stat -c '%n|%s' {quoted} 2>/dev/null"], verbosity=verbosity)
        parsed_any = False
        if rc == 0 and out.strip():
            for line in out.splitlines():
                if "|" in line:
                    path_part, size_part = line.rsplit("|", 1)
                    if size_part.strip().isdigit():
                        sizes[path_part.strip()] = int(size_part.strip())
                        parsed_any = True

        if not parsed_any:
            rc_ls, out_ls, _ = run_cmd([adb_path, "shell", f"ls -l {quoted} 2>/dev/null"], verbosity=verbosity)
            if rc_ls == 0 and out_ls.strip():
                for line in out_ls.splitlines():
                    parts = line.split()
                    if len(parts) >= 8 and parts[4].isdigit():
                        sizes[parts[-1]] = int(parts[4])

    return sizes


def fetch_remote_versions_chunked(
    adb_path: str,
    packages: list[str],
    chunk_size: int = 25,
    verbosity: int = 0,
) -> dict[str, str]:
    """Query `versionName` for packages in chunks via `adb shell dumpsys package ...`."""
    versions: dict[str, str] = {}
    if not packages:
        return versions

    for i in range(0, len(packages), chunk_size):
        chunk = packages[i : i + chunk_size]
        quoted_pkgs = " ".join(f"'{pkg}'" for pkg in chunk)
        rc, out, _ = run_cmd([adb_path, "shell", f"dumpsys package {quoted_pkgs}"], verbosity=verbosity)
        if rc != 0 or not out.strip():
            continue

        current_pkg: str | None = None
        for line in out.splitlines():
            s = line.strip()
            m_pkg = re.match(r"^Package\s+\[([^\]]+)\]", s)
            if m_pkg:
                current_pkg = m_pkg.group(1)
                continue
            if current_pkg and s.startswith("versionName=") and current_pkg not in versions:
                versions[current_pkg] = s.split("=", 1)[1].strip()

    return versions


def select_localized_label(labels: dict[str, str], locale: str, default_label: str | None) -> str | None:
    """Select localized label by exact locale, language prefix, split/region match, or default."""
    lang_prefix = locale.split("-", 1)[0].lower()
    locale_lower = locale.lower()

    for k, v in labels.items():
        if k.lower() == locale_lower:
            return v

    for k, v in labels.items():
        if k.lower() == lang_prefix:
            return v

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


def apk_paths_to_inspect(apk_paths: list[str], locale: str) -> list[str]:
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


def needs_name_lookup(
    pkg: str,
    cache: dict[str, dict[str, Any]],
    locale: str,
    force_names: bool,
) -> bool:
    """Return True if package names are not yet cached for this locale or force_names is set."""
    if force_names:
        return True
    entry = cache.get(cache_key("android", pkg))
    if not entry:
        return True
    if not entry.get("localized_name") and not entry.get("original_name"):
        return True
    cached_locale = (entry.get("locale") or "").lower()
    if (
        cached_locale
        and cached_locale != locale.lower()
        and cached_locale.split("-", 1)[0] != locale.split("-", 1)[0].lower()
    ):
        return True
    return False


def collect_remote_badging_chunked(
    adb_path: str,
    remote_aapt2: str,
    pkg_map: dict[str, dict[str, Any]],
    locale: str,
    names_cache: dict[str, dict[str, Any]],
    force_names: bool,
    chunk_size: int = 20,
    verbosity: int = 0,
) -> dict[str, dict[str, Any]]:
    """Run `aapt2 dump badging` on the Android device in chunks via `adb shell`."""
    badging_by_pkg: dict[str, dict[str, Any]] = {}
    apk_to_pkg: list[tuple[str, str]] = []

    for pkg, meta in sorted(pkg_map.items()):
        if not needs_name_lookup(pkg, names_cache, locale=locale, force_names=force_names):
            continue
        for remote_apk in apk_paths_to_inspect(meta.get("apk_paths", []), locale=locale):
            apk_to_pkg.append((remote_apk, pkg))

    if not apk_to_pkg:
        return badging_by_pkg

    marker_prefix = "___INVENTORY_APK_MARKER___:"
    quoted_aapt = f"'{remote_aapt2}'"

    for i in range(0, len(apk_to_pkg), chunk_size):
        chunk = apk_to_pkg[i : i + chunk_size]
        shell_lines = []
        for remote_apk, _ in chunk:
            quoted_apk = f"'{remote_apk}'"
            shell_lines.append(f"printf '{marker_prefix}%s\\n' {quoted_apk}")
            shell_lines.append(f"{quoted_aapt} dump badging {quoted_apk}")
        script = " ; ".join(shell_lines)
        rc, out, _ = run_cmd([adb_path, "shell", script], verbosity=verbosity)
        if rc != 0 or not out.strip():
            continue

        current_apk: str | None = None
        buf: list[str] = []

        def flush_block(apk_path: str | None, lines_buf: list[str]) -> None:
            if not apk_path or not lines_buf:
                return
            pkg_name = next((p for r_path, p in chunk if r_path == apk_path), None)
            if not pkg_name:
                return
            parsed_part = parse_aapt2_badging("\n".join(lines_buf), locale=locale)
            if parsed_part.get("labels") or parsed_part.get("version_name"):
                existing = badging_by_pkg.get(pkg_name, {"package": pkg_name, "labels": {}})
                badging_by_pkg[pkg_name] = merge_badging_dicts(existing, parsed_part, locale=locale)

        for line in out.splitlines():
            if line.startswith(marker_prefix):
                flush_block(current_apk, buf)
                current_apk = line.removeprefix(marker_prefix).strip()
                buf = []
            else:
                buf.append(line)
        flush_block(current_apk, buf)

    return badging_by_pkg


def collect_android(
    adb_path: str = "adb",
    aapt2_path: str | None = "aapt2",
    remote_aapt2: str | None = None,
    adb_out: Path | None = None,
    aapt2_out: Path | None = None,
    locale: str = "fr",
    pull_apks: bool = False,
    keep_apks: bool = False,
    third_party_only: bool = False,
    names_cache: dict[str, dict[str, Any]] | None = None,
    force_names: bool = False,
    verbosity: int = 0,
    temp_dir: Path = Path("./_apk_tmp"),
) -> list[AppRecord]:
    cache_ref = names_cache if names_cache is not None else {}

    if adb_out is not None:
        adb_text = read_text_file(adb_out)
    else:
        cmd = [adb_path, "shell", "pm", "list", "packages", "-f"]
        if third_party_only:
            cmd.append("-3")
        rc, out, err = run_cmd(cmd, verbosity=verbosity)
        if rc != 0:
            raise RuntimeError(f"adb pm list failed ({rc}): {err.strip()}")
        adb_text = out

    pkg_map = parse_adb_packages(adb_text, mode="f")

    if adb_out is None:
        cmd_i = [adb_path, "shell", "pm", "list", "packages", "-i"]
        if third_party_only:
            cmd_i.append("-3")
        rc_i, out_i, _ = run_cmd(cmd_i, verbosity=verbosity)
        if rc_i == 0 and out_i.strip():
            inst_map = parse_adb_packages(out_i, mode="i")
            for pkg, imeta in inst_map.items():
                if "installer" in imeta and pkg in pkg_map:
                    pkg_map[pkg]["installer"] = imeta["installer"]

    badging_by_pkg: dict[str, dict[str, Any]] = {}
    if aapt2_out is not None:
        aapt_text = read_text_file(aapt2_out)
        parsed = parse_aapt2_badging(aapt_text, locale=locale)
        if "package" in parsed:
            badging_by_pkg[parsed["package"]] = parsed
    elif remote_aapt2 and adb_out is None:
        badging_by_pkg = collect_remote_badging_chunked(
            adb_path=adb_path,
            remote_aapt2=remote_aapt2,
            pkg_map=pkg_map,
            locale=locale,
            names_cache=cache_ref,
            force_names=force_names,
            verbosity=verbosity,
        )
    elif aapt2_path and pull_apks and adb_out is None:
        temp_dir.mkdir(parents=True, exist_ok=True)
        try:
            for pkg, meta in sorted(pkg_map.items()):
                if not needs_name_lookup(pkg, cache_ref, locale=locale, force_names=force_names):
                    continue
                targets = apk_paths_to_inspect(meta.get("apk_paths", []), locale=locale)
                if not targets:
                    continue
                pkg_dir = temp_dir / pkg
                pkg_dir.mkdir(parents=True, exist_ok=True)
                pkg_badging: dict[str, Any] = {"package": pkg, "labels": {}}

                for t_idx, remote_apk in enumerate(targets):
                    local_apk = pkg_dir / f"{t_idx}_{Path(remote_apk).name}"
                    rc_pull, _, _ = run_cmd([adb_path, "pull", remote_apk, str(local_apk)], verbosity=verbosity)
                    if rc_pull == 0 and local_apk.exists():
                        rc_aapt, aapt_out_str, _ = run_cmd(
                            [aapt2_path, "dump", "badging", str(local_apk)],
                            verbosity=verbosity,
                        )
                        if rc_aapt == 0:
                            parsed_part = parse_aapt2_badging(aapt_out_str, locale=locale)
                            pkg_badging = merge_badging_dicts(pkg_badging, parsed_part, locale=locale)

                if pkg_badging.get("labels") or pkg_badging.get("version_name"):
                    badging_by_pkg[pkg] = pkg_badging

                if not keep_apks and pkg_dir.exists():
                    shutil.rmtree(pkg_dir, ignore_errors=True)
        finally:
            if not keep_apks and temp_dir.exists():
                shutil.rmtree(temp_dir, ignore_errors=True)

    all_apk_paths: list[str] = [p for meta in pkg_map.values() for p in meta.get("apk_paths", [])]
    remote_sizes: dict[str, int] = (
        fetch_remote_apk_sizes(adb_path, all_apk_paths, verbosity=verbosity) if adb_out is None else {}
    )
    remote_versions: dict[str, str] = (
        fetch_remote_versions_chunked(adb_path, sorted(pkg_map.keys()), verbosity=verbosity)
        if adb_out is None
        else {}
    )

    records: list[AppRecord] = []
    for pkg, meta in sorted(pkg_map.items()):
        apk_paths: list[str] = meta.get("apk_paths", [])
        installer = meta.get("installer")

        if remote_sizes:
            matched_sizes = [remote_sizes[p] for p in apk_paths if p in remote_sizes]
            size_bytes: int | None = sum(matched_sizes) if matched_sizes else None
        else:
            size_bytes = None

        b = badging_by_pkg.get(pkg, {})
        version = b.get("version_name") or remote_versions.get(pkg)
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
                installer=installer,
                install_source=classify_installer(installer, platform="android"),
                extra={
                    "apk_paths": apk_paths,
                    "installer": installer,
                },
            )
        )

    apply_names_cache_to_records(records, cache_ref)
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


def _query_itunes_lookup(params: dict[str, str], verbosity: int = 0) -> list[dict[str, Any]]:
    query = urllib.parse.urlencode(params)
    url = f"https://itunes.apple.com/lookup?{query}"
    log_verbose(verbosity, f"[HTTP GET] {url}", min_level=1)
    req = urllib.request.Request(
        url,
        headers={"User-Agent": "Mozilla/5.0 (Windows NT 10.0; Win64; x64)"},
    )
    with urllib.request.urlopen(req, timeout=20) as resp:
        raw_body = resp.read()
        decoded = decode_bytes(raw_body)
        if verbosity >= 2:
            log_verbose(verbosity, f"[HTTP {resp.status}] {decoded[:2000]}", min_level=2)
        payload = json.loads(decoded)
        items = payload.get("results", [])
        return [item for item in items if isinstance(item, dict)]


def lookup_itunes_batch(
    bundle_ids: list[str],
    country: str = "fr",
    batch_size: int = 25,
    verbosity: int = 0,
) -> dict[str, dict[str, Any]]:
    """Query Apple iTunes Lookup API by bundleId (with fallback without country)."""
    results_by_bid: dict[str, dict[str, Any]] = {}
    remaining: list[str] = []

    for i in range(0, len(bundle_ids), batch_size):
        chunk = bundle_ids[i : i + batch_size]
        try:
            items = _query_itunes_lookup(
                {"bundleId": ",".join(chunk), "country": country, "entity": "software"},
                verbosity=verbosity,
            )
            log_verbose(verbosity, f"[ITUNES] batch={len(chunk)} country={country} matched={len(items)}", min_level=1)
            matched_in_chunk: set[str] = set()
            for item in items:
                bid = item.get("bundleId")
                if bid:
                    key = str(bid).lower()
                    results_by_bid[key] = item
                    matched_in_chunk.add(key)
            for bid in chunk:
                if bid.lower() not in matched_in_chunk:
                    remaining.append(bid)
        except (urllib.error.URLError, TimeoutError, json.JSONDecodeError) as exc:
            log_verbose(verbosity, f"[HTTP ERR] {exc}", min_level=1)
            remaining.extend(chunk)

    # Fallback lookup without country for unmatched or errored bundle IDs
    for bid in remaining:
        if bid.lower() in results_by_bid:
            continue
        try:
            items = _query_itunes_lookup(
                {"bundleId": bid, "entity": "software"},
                verbosity=verbosity,
            )
            for item in items:
                item_bid = item.get("bundleId")
                if item_bid and str(item_bid).lower() == bid.lower():
                    results_by_bid[bid.lower()] = item
                    break
        except (urllib.error.URLError, TimeoutError, json.JSONDecodeError) as exc:
            log_verbose(verbosity, f"[HTTP ERR fallback {bid}] {exc}", min_level=1)

    return results_by_bid


def collect_ios(
    ideviceinstaller_path: str = "ideviceinstaller",
    pymobiledevice3_path: str = "pymobiledevice3",
    idevice_out: Path | None = None,
    pymobile_out: Path | None = None,
    lookup_itunes: bool = True,
    country: str = "fr",
    names_cache: dict[str, dict[str, Any]] | None = None,
    force_names: bool = False,
    verbosity: int = 0,
) -> list[AppRecord]:
    cache_ref = names_cache if names_cache is not None else {}
    raw_items: list[dict[str, Any]] = []

    if idevice_out is not None:
        raw_items.extend(parse_ideviceinstaller_list(read_text_file(idevice_out)))
    elif pymobile_out is not None:
        raw_items.extend(parse_pymobiledevice3_apps(read_text_file(pymobile_out)))
    else:
        rc, out, _ = run_cmd([ideviceinstaller_path, "list"], verbosity=verbosity)
        if rc == 0 and out.strip():
            raw_items.extend(parse_ideviceinstaller_list(out))
        else:
            rc2, out2, err2 = run_cmd([pymobiledevice3_path, "apps", "list"], verbosity=verbosity)
            if rc2 != 0:
                raise RuntimeError(f"iOS tool failed ({rc2}): {err2.strip()}")
            raw_items.extend(parse_pymobiledevice3_apps(out2))

    bundle_ids_to_lookup: list[str] = []
    for item in raw_items:
        bid = item.get("bundle_id")
        if not bid:
            continue
        cached = cache_ref.get(cache_key("ios", bid))
        missing_store_fields = (
            bool(cached and cached.get("app_id"))
            and (not cached.get("store_link") or cached.get("size_bytes") is None)
        )
        if (
            force_names
            or not cached
            or not cached.get("app_id")
            or not cached.get("original_name")
            or missing_store_fields
        ):
            bundle_ids_to_lookup.append(bid)

    unique_lookup_ids = sorted(set(bundle_ids_to_lookup))
    itunes_map = (
        lookup_itunes_batch(unique_lookup_ids, country=country, verbosity=verbosity)
        if (lookup_itunes and unique_lookup_ids)
        else {}
    )

    records: list[AppRecord] = []
    for item in raw_items:
        bid = item["bundle_id"]
        cached = cache_ref.get(cache_key("ios", bid), {})
        store = itunes_map.get(bid.lower(), {})

        raw_track_id = store.get("trackId")
        app_id = str(raw_track_id) if raw_track_id is not None else cached.get("app_id")

        file_size = store.get("fileSizeBytes")
        if str(file_size).isdigit():
            size_bytes: int | None = int(file_size)
        else:
            cached_size = cached.get("size_bytes")
            size_bytes = int(cached_size) if str(cached_size).isdigit() else None

        store_link = store.get("trackViewUrl") or cached.get("store_link")
        store_name = store.get("trackName")
        localized_name = item.get("display_name") or store_name or cached.get("localized_name")
        original_name = store_name or item.get("display_name") or cached.get("original_name")

        records.append(
            AppRecord(
                platform="ios",
                app_identifier=bid,
                app_id=app_id,
                original_name=original_name,
                localized_name=localized_name,
                version=item.get("version") or store.get("version"),
                size_bytes=size_bytes,
                store_link=store_link,
                installer="com.apple.AppStore",
                install_source=classify_installer(None, platform="ios"),
                extra={"artist_name": store.get("artistName")},
            )
        )

    apply_names_cache_to_records(records, cache_ref)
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
        "installer",
        "install_source",
    ]
    with path.open("w", newline="", encoding="utf-8") as f:
        writer = csv.DictWriter(f, fieldnames=fieldnames)
        writer.writeheader()
        for r in records:
            row = asdict(r)
            writer.writerow({k: row.get(k) for k in fieldnames})


def main() -> int:
    configure_utf8_console()

    parser = argparse.ArgumentParser(description="Collect and merge Android & iOS app inventories.")
    parser.add_argument("-V", "--version", action="version", version=f"%(prog)s {__version__}")
    parser.add_argument(
        "-v",
        "--verbose",
        action="count",
        default=0,
        help="Show commands sent (-v) and received outputs (-vv)",
    )
    parser.add_argument("--run-android", action="store_true", help="Invoke adb / stat / dumpsys / aapt2 live")
    parser.add_argument("--run-ios", action="store_true", help="Invoke ideviceinstaller / pymobiledevice3 live")
    parser.add_argument("--adb-path", default="adb")
    parser.add_argument("--aapt2-path", default="aapt2")
    parser.add_argument("--ideviceinstaller-path", default="ideviceinstaller")
    parser.add_argument("--pymobiledevice3-path", default="pymobiledevice3")
    parser.add_argument(
        "--remote-aapt2",
        help="Path to an Android ARM64 aapt2/aapt binary on device (e.g. /data/local/tmp/aapt2) to avoid pulling APKs",
    )
    parser.add_argument("--adb-out", type=Path, help="Path to saved `adb shell pm list packages -f` output")
    parser.add_argument("--aapt2-out", type=Path, help="Path to saved `aapt2 dump badging` output")
    parser.add_argument("--idevice-out", type=Path, help="Path to saved `ideviceinstaller -l` output")
    parser.add_argument("--pymobile-out", type=Path, help="Path to saved `pymobiledevice3 apps list` output")
    parser.add_argument("--pull-apks", action="store_true", help="Pull APKs over adb and run local aapt2 badging")
    parser.add_argument("--keep-apks", action="store_true", help="Keep pulled APK files in temp dir after badging")
    parser.add_argument("--third-party-only", action="store_true", help="List only third-party Android packages (-3)")
    parser.add_argument("--locale", default="fr", help="Preferred locale tag for localized name (e.g., fr, fr-FR, en)")
    parser.add_argument("--country", default="fr", help="App Store storefront country code for iTunes lookup")
    parser.add_argument("--no-itunes-lookup", action="store_true", help="Skip iTunes Lookup API requests")
    parser.add_argument(
        "--names-cache",
        type=Path,
        default=Path("app_names.json"),
        help="Separate JSON file storing platform, original_name, localized_name, app_id, app_identifier",
    )
    parser.add_argument(
        "--force-names",
        action="store_true",
        help="Re-fetch and overwrite cached app names/IDs even when already present in --names-cache",
    )
    parser.add_argument("--json-out", type=Path, default=Path("apps_merged.json"))
    parser.add_argument("--csv-out", type=Path, default=Path("apps_merged.csv"))

    args = parser.parse_args()
    names_cache = load_names_cache(args.names_cache)
    merged: list[AppRecord] = []

    if args.run_android or args.adb_out or args.aapt2_out:
        merged.extend(
            collect_android(
                adb_path=args.adb_path,
                aapt2_path=args.aapt2_path,
                remote_aapt2=args.remote_aapt2,
                adb_out=args.adb_out,
                aapt2_out=args.aapt2_out,
                locale=args.locale,
                pull_apks=args.pull_apks,
                keep_apks=args.keep_apks,
                third_party_only=args.third_party_only,
                names_cache=names_cache,
                force_names=args.force_names,
                verbosity=args.verbose,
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
                names_cache=names_cache,
                force_names=args.force_names,
                verbosity=args.verbose,
            )
        )

    if not merged:
        parser.print_help()
        return 1

    update_names_cache_from_records(names_cache, merged, locale=args.locale, force_names=args.force_names)
    save_names_cache(args.names_cache, names_cache)

    args.json_out.write_text(
        json.dumps([asdict(r) for r in merged], indent=2, ensure_ascii=False),
        encoding="utf-8",
    )
    write_csv(merged, args.csv_out)
    print(f"Wrote {len(merged)} records to {args.json_out} and {args.csv_out} (cache: {args.names_cache})")
    return 0


if __name__ == "__main__":
    sys.exit(main())