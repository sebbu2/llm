"""Batch conversion of entire upstream libraries, with per-file accounting."""

from __future__ import annotations

import csv
import glob
import os
from typing import Dict, List

from . import ir
from .convert import TARGETS, convert, to_ir
from .catalog import _norm
from .errors import HfbError


def sources(bt_dir=None, hexpat_dir=None, ksy_dir=None) -> List[dict]:
    """Every native schema in the catalog, in the dialect that file is written in.

    Falls back to the three upstream directories when the catalog is empty, so
    ``hfb batch`` still works on a machine that has only cloned those three.
    """
    from . import harvest
    srcs = harvest.catalog_sources()
    if srcs:
        return srcs
    from .catalog import corpus
    bt_dir = bt_dir or corpus("HFB_BT_DIR", "/tmp/bt010")
    hexpat_dir = hexpat_dir or corpus("HFB_HEXPAT_DIR", "/tmp/ImHex-Patterns/patterns")
    ksy_dir = ksy_dir or corpus("HFB_KSY_DIR", "/tmp/kaitai_struct_formats")
    out = []
    for p in sorted(glob.glob(os.path.join(bt_dir, "*.bt"))):
        out.append({"lang": "bt", "path": p, "name": "bt_" + os.path.basename(p)[:-3],
                    "tool": "010", "format": "", "formats": []})
    for p in sorted(glob.glob(os.path.join(hexpat_dir, "**", "*.hexpat"), recursive=True)):
        out.append({"lang": "hexpat", "path": p,
                    "name": "hexpat_" + os.path.basename(p)[:-7],
                    "tool": "imhex", "format": "", "formats": []})
    for p in sorted(glob.glob(os.path.join(ksy_dir, "**", "*.ksy"), recursive=True)):
        name = os.path.basename(p)[:-4]
        try:
            sch = to_ir(open(p, encoding="utf-8", errors="replace").read(), "ksy", p)
            name = sch.id or name
        except Exception:
            pass
        out.append({"lang": "ksy", "path": p, "name": "kaitai_" + name,
                    "tool": "kaitai", "format": "", "formats": []})
    return out


def sources_from_globs(patterns) -> List[dict]:
    """``["ksy:/path/**/*.ksy", "poke:out/converted/poke/*.pk"]`` -> source rows."""
    out = []
    for pat in patterns:
        lang, _, glob_pat = pat.partition(":")
        if not glob_pat:
            raise ValueError(f"expected lang:glob, got {pat!r}")
        for p in sorted(glob.glob(glob_pat, recursive=True)):
            out.append({"lang": lang, "path": p, "name": os.path.basename(p).rsplit(".", 1)[0]})
    return out


def run(outdir="out/converted", limit=None, targets=None, globs=None) -> List[dict]:
    rows = []
    targets = targets or list(TARGETS)
    srcs = sources_from_globs(globs) if globs else sources()
    if limit:
        srcs = srcs[:limit]
    for s in srcs:
        try:
            text = open(s["path"], encoding="utf-8", errors="replace").read()
            sch = to_ir(text, s["lang"], s["path"])
        except Exception as e:
            rows.append({"source_lang": s["lang"], "source": s["path"], "target": "-",
                         "status": "parse_fail", "detail": f"{type(e).__name__}: {e}"[:120],
                         "fields": 0, "bytes": 0})
            continue
        nfields = sum(len(st.fields) for st in sch.types.values())
        if nfields == 0:
            rows.append({"source_lang": s["lang"], "source": s["path"], "target": "-",
                         "status": "empty", "detail": "schema declares no fields",
                         "fields": 0, "bytes": 0})
            continue
        for t in targets:
            dest_dir = os.path.join(outdir, t)
            os.makedirs(dest_dir, exist_ok=True)
            dest = os.path.join(dest_dir, f"{s['name']}.{TARGETS[t].ext.lstrip('.')}")
            row = {"source_lang": s["lang"], "source": s["path"], "target": t,
                   "status": "ok", "detail": "", "fields": nfields, "bytes": 0}
            try:
                out = convert(sch, t)
                with open(dest, "w", encoding="utf-8") as f:
                    f.write(out)
                row["bytes"] = len(out)
            except HfbError as e:
                row["status"] = "unsupported"
                row["detail"] = str(e)[:120]
            except Exception as e:
                row["status"] = "error"
                row["detail"] = f"{type(e).__name__}: {e}"[:120]
            rows.append(row)
    return rows


def write_csv(path, rows):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    keys = ["source_lang", "source", "target", "status", "fields", "bytes", "detail"]
    with open(path, "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=keys)
        w.writeheader()
        w.writerows(rows)


def stats(rows) -> Dict[str, dict]:
    out: Dict[str, dict] = {}
    for r in rows:
        if r["target"] == "-":
            continue
        d = out.setdefault(r["target"], {"ok": 0, "unsupported": 0, "error": 0,
                                         "empty": 0, "fields": 0, "bytes": 0})
        if r["status"] == "ok":
            d["ok"] += 1
            d["fields"] += r["fields"]
        else:
            d[r["status"]] += 1
        d["bytes"] += r["bytes"]
    return out
