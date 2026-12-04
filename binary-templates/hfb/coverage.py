"""Coverage accounting: what each tool supports before and after conversion."""

from __future__ import annotations

import csv
import json
import os
from typing import Dict

from . import catalog

TARGET_TOOL = {
    "kaitai": "kaitai", "hexneo": "hexneo", "hexpat": "imhex", "bt": "010",
    "poke": "poke", "wireshark": "wireshark", "synalyze": "synalyze",
    "okteta": "okteta", "binja": "binja", "hexfiend": "hexfiend",
    "ultraedit": "ultraedit", "rehex": "rehex",
}


def load_results(path="out/conversion_results.csv"):
    with open(path, newline="", encoding="utf-8") as f:
        return list(csv.DictReader(f))


def apply(fmts: Dict[str, catalog.Format], rows) -> Dict[str, catalog.Format]:
    by_path = {}
    for f in fmts.values():
        for tool, p in f.impl.items():
            by_path.setdefault(os.path.realpath(p), f)
    for r in rows:
        if r["status"] != "ok":
            continue
        f = by_path.get(os.path.realpath(r["source"]))
        if f is None:
            continue
        tool = TARGET_TOOL.get(r["target"])
        if tool and tool not in f.impl:
            f.converted.setdefault(tool, r["target"] + "/" + os.path.basename(r["source"]))
    return fmts


def summarise(fmts, only_files=True) -> dict:
    fs = [f for f in fmts.values() if (f.category == "file" or not only_files)]
    before = [len(set(f.impl)) for f in fs]
    after = [len(set(f.impl) | set(f.converted)) for f in fs]
    gained = [f for f in fs if set(f.converted) - set(f.impl)]
    per_tool = {}
    for f in fmts.values():
        for t in set(f.impl) | set(f.converted):
            d = per_tool.setdefault(t, {"native": 0, "converted": 0})
            if t in f.impl:
                d["native"] += 1
            else:
                d["converted"] += 1
    return {
        "formats_total": len(fs),
        "formats_gained_any": len(gained),
        "impls_before": sum(before),
        "impls_after": sum(after),
        "formats_multi_before": sum(1 for b in before if b >= 2),
        "formats_multi_after": sum(1 for a in after if a >= 2),
        "formats_single_before": sum(1 for b in before if b == 1),
        "formats_single_after": sum(1 for a in after if a == 1),
        "per_tool": per_tool,
        "top_gains": sorted(
            ({"format": f.key, "ext": ",".join(f.ext), "native": sorted(f.impl),
              "added": sorted(set(f.converted) - set(f.impl))} for f in gained),
            key=lambda d: -len(d["added"]))[:25],
    }


def write_matrix(fmts, path="report/support_matrix.csv"):
    tools = catalog.TOOLS
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["format", "category", "extensions"] + tools + ["native_count", "total_count", "gained"])
        for key in sorted(fmts):
            fmt = fmts[key]
            if fmt.category != "file":
                continue
            row = [key, fmt.category, " ".join(fmt.ext)]
            for t in tools:
                if t in fmt.impl:
                    row.append("Y")
                elif t in fmt.converted:
                    row.append("C")   # converted
                else:
                    row.append("")
            native = len(set(fmt.impl))
            total = len(set(fmt.impl) | set(fmt.converted))
            row += [native, total, ",".join(sorted(set(fmt.converted) - set(fmt.impl)))]
            w.writerow(row)


def write_json(obj, path="report/coverage.json"):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        json.dump(obj, f, indent=1)
