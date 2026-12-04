"""Format catalog and support matrix built from the real upstream libraries.

Nothing here is hand-typed: every row comes from a file that ships with 010
Editor's repository, ImHex-Patterns, kaitai_struct_formats or Wireshark.
"""

from __future__ import annotations

import csv
import glob
import os
import re
from dataclasses import dataclass, field
from typing import Dict, List, Optional

from .lang import bt as btlang
from .lang import hexpat, kaitai

TOOLS = ["010", "imhex", "kaitai", "wireshark", "poke", "synalyze", "hexneo", "binja", "rehex", "ultraedit"]


@dataclass
class Format:
    key: str
    name: str
    ext: List[str] = field(default_factory=list)
    impl: Dict[str, str] = field(default_factory=dict)   # tool -> source file
    category: str = "file"
    converted: Dict[str, str] = field(default_factory=dict)

    @property
    def tools(self):
        return sorted(set(self.impl) | set(self.converted))


ALIASES = {
    "7zip": "7z", "7z": "7z", "gzip": "gz", "jpeg": "jpg", "tif": "tiff",
    "dosdate": "dos", "pe": "exe", "elf64": "elf", "elf32": "elf",
    "quicktime": "mov", "matroska": "mkv", "wave": "wav", "mpeg4": "mp4",
}


def _norm(s: str) -> str:
    s = s.lower()
    s = re.sub(r"[^a-z0-9]+", "", s)
    return ALIASES.get(s, s)


def scan(bt_dir="/tmp/bt010", hexpat_dir="/tmp/ImHex-Patterns/patterns",
         ksy_dir="/tmp/kaitai_struct_formats", ws_dir="/tmp/ws/epan/dissectors") -> Dict[str, Format]:
    fmts: Dict[str, Format] = {}

    def add(key, name, tool, src, ext=None, cat="file"):
        k = _norm(key)
        f = fmts.get(k)
        if f is None:
            f = Format(k, name, [], {}, cat)
            fmts[k] = f
        f.impl.setdefault(tool, src)
        if ext:
            for e in ext:
                if e and e not in f.ext:
                    f.ext.append(e.lower())

    for p in sorted(glob.glob(os.path.join(bt_dir, "*.bt"))):
        name = os.path.basename(p)[:-3]
        try:
            sch = btlang.parse_bt(open(p, encoding="utf-8", errors="replace").read(), p)
            exts = [e.strip().lstrip("*.") for e in sch.meta.get("file-mask", "").split(",") if e.strip()]
            title = sch.title or name
        except Exception:
            exts, title = [], name
        add(name, title, "010", p, exts)

    for p in sorted(glob.glob(os.path.join(hexpat_dir, "**", "*.hexpat"), recursive=True)):
        name = os.path.basename(p)[:-7]
        exts, title = [], name
        try:
            txt = open(p, encoding="utf-8", errors="replace").read()
            sch = hexpat.parse_hexpat(txt, p)
            title = sch.title or name
            m = re.search(r"#pragma\s+filename\s+([^\n]+)", txt)
            if m:
                exts = [e.strip().lstrip("*.") for e in m.group(1).split(",") if e.strip()]
            m = re.search(r"#pragma\s+MIME\s+(\S+)", txt)
            if m and not exts:
                exts = [m.group(1).split("/")[-1]]
        except Exception:
            pass
        add(name, title, "imhex", p, exts)

    for p in sorted(glob.glob(os.path.join(ksy_dir, "**", "*.ksy"), recursive=True)):
        try:
            sch = kaitai.parse_ksy(open(p, encoding="utf-8", errors="replace").read(), p)
        except Exception:
            continue
        meta = sch.meta
        exts = meta.get("file-extension") or []
        if isinstance(exts, str):
            exts = [exts]
        add(meta.get("id") or sch.id, sch.title or sch.id, "kaitai", p, exts)

    # Wireshark dissectors are wire protocols, tracked separately from file formats
    if os.path.isdir(ws_dir):
        for p in sorted(glob.glob(os.path.join(ws_dir, "packet-*.c"))):
            name = os.path.basename(p)[7:-2]
            if name.startswith("-"):  # packet-xxx-template
                continue
            add(name, name, "wireshark", p, [], cat="protocol")

    return fmts


def matrix(fmts: Dict[str, Format]) -> List[dict]:
    rows = []
    for f in sorted(fmts.values(), key=lambda x: (x.category, x.key)):
        row = {"format": f.name, "key": f.key, "category": f.category,
               "extensions": ";".join(f.ext)}
        for t in TOOLS:
            row[t] = "Y" if (t in f.impl or t in f.converted) else ""
        rows.append(row)
    return rows


def coverage(fmts: Dict[str, Format], field="impl") -> Dict[str, int]:
    out = {}
    for t in TOOLS:
        n = 0
        for f in fmts.values():
            src = getattr(f, field, {})
            if t in src:
                n += 1
        out[t] = n
    return out


def write_csv(path: str, rows: List[dict]):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", newline="", encoding="utf-8") as fh:
        w = csv.DictWriter(fh, fieldnames=list(rows[0].keys()))
        w.writeheader()
        w.writerows(rows)


def summary(fmts: Dict[str, Format]) -> dict:
    file_fmts = [f for f in fmts.values() if f.category == "file"]
    multi = [f for f in file_fmts if len(set(f.impl) & {"010", "imhex", "kaitai"}) >= 2]
    single = [f for f in file_fmts if len(set(f.impl) & {"010", "imhex", "kaitai"}) == 1]
    return {
        "formats_total": len(fmts),
        "file_formats": len(file_fmts),
        "protocols": len(fmts) - len(file_fmts),
        "implemented_in_2plus": len(multi),
        "single_implementation": len(single),
        "by_tool": {t: sum(1 for f in fmts.values() if t in f.impl) for t in TOOLS},
    }
