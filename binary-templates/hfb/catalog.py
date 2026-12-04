"""Format catalog and support matrix built from the real upstream libraries.

Nothing here is hand-typed: every row comes from a corpus file that ships with
one of the twelve tools -- 010 Editor's Binary Templates, ImHex-Patterns,
kaitai_struct_formats, Wireshark's dissectors and wiretap readers, Synalyze It!
grammars, Hex Editor Neo's definition library, Hex Fiend templates, GNU poke
pickles, KDE Okteta structure definitions, ReHex plugins and Binary Ninja's
built-in views plus its community BinaryView plugins.
"""

from __future__ import annotations

import csv
import glob
import json
import os
import re
from dataclasses import dataclass, field
from typing import Dict, List, Optional

from .lang import bt as btlang
from .lang import hexpat, kaitai

TOOLS = ["010", "imhex", "kaitai", "wireshark", "poke", "synalyze", "hexneo",
         "binja", "rehex", "ultraedit", "okteta", "hexfiend"]

#: Human-readable tool names, used by the report and the CLI.
TOOL_NAMES = {
    "010": "010 Editor (Binary Templates)",
    "imhex": "ImHex (pattern language)",
    "kaitai": "Kaitai Struct (.ksy)",
    "wireshark": "Wireshark (dissectors + wiretap)",
    "poke": "GNU poke (pickles)",
    "synalyze": "Synalyze It! (grammars)",
    "hexneo": "Hex Editor Neo (structure library)",
    "binja": "Binary Ninja (views + plugins)",
    "rehex": "ReHex (Lua plugins)",
    "ultraedit": "UltraEdit (hex templates)",
    "okteta": "Okteta (structure definitions)",
    "hexfiend": "Hex Fiend (Tcl templates)",
}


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


def _read(p: str) -> str:
    try:
        return open(p, encoding="utf-8", errors="replace").read()
    except OSError:
        return ""


def _exts(raw) -> List[str]:
    out = []
    for e in re.split(r"[,;\s]+", raw or ""):
        e = e.strip().lstrip("*.").lower()
        if e and re.fullmatch(r"[a-z0-9]{1,8}", e):
            out.append(e)
    return out


def corpus(env, default):
    """Corpus location, overridable with an ``HFB_*`` environment variable."""
    return os.environ.get(env, default)


def scan(bt_dir=None, hexpat_dir=None, ksy_dir=None, ws_dir=None,
         wiretap_dir=None, grammars_dir=None, hexfiend_dir=None, okteta_dir=None,
         poke_dir=None, rehex_dir=None, binja_dir=None, binja_index=None,
         hexneo_lib=None) -> Dict[str, Format]:
    bt_dir = bt_dir or corpus("HFB_BT_DIR", "/tmp/bt010")
    hexpat_dir = hexpat_dir or corpus("HFB_HEXPAT_DIR", "/tmp/ImHex-Patterns/patterns")
    ksy_dir = ksy_dir or corpus("HFB_KSY_DIR", "/tmp/kaitai_struct_formats")
    ws_dir = ws_dir or corpus("HFB_WIRESHARK_DIR", "/tmp/ws/epan/dissectors")
    wiretap_dir = wiretap_dir or corpus("HFB_WIRETAP_DIR", "/tmp/ws/wiretap")
    grammars_dir = grammars_dir or corpus("HFB_GRAMMARS_DIR", "/tmp/Grammars")
    hexfiend_dir = hexfiend_dir or corpus("HFB_HEXFIEND_DIR", "/tmp/HexFiend/templates")
    okteta_dir = okteta_dir or corpus("HFB_OKTETA_DIR", "/tmp/okteta")
    poke_dir = poke_dir or corpus("HFB_POKE_DIR", "/tmp/poke/pickles")
    rehex_dir = rehex_dir or corpus("HFB_REHEX_DIR", "/tmp/rehex/plugins")
    binja_dir = binja_dir or corpus("HFB_BINJA_DIR", "/tmp/binaryninja-api")
    binja_index = binja_index or corpus("HFB_BINJA_INDEX", "/tmp/Community-Plugins/plugins.json")
    hexneo_lib = hexneo_lib or corpus("HFB_HEXNEO_DIR", "/tmp/hexneo-lib")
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

    # ---------------------------------------------------------------- 010 Editor
    for p in sorted(glob.glob(os.path.join(bt_dir, "*.bt"))):
        name = os.path.basename(p)[:-3]
        try:
            sch = btlang.parse_bt(_read(p), p)
            exts = _exts(sch.meta.get("file-mask", ""))
            title = sch.title or name
        except Exception:
            exts, title = [], name
        add(name, title, "010", p, exts)

    # -------------------------------------------------------------------- ImHex
    for p in sorted(glob.glob(os.path.join(hexpat_dir, "**", "*.hexpat"), recursive=True)):
        name = os.path.basename(p)[:-7]
        exts, title = [], name
        try:
            txt = _read(p)
            sch = hexpat.parse_hexpat(txt, p)
            title = sch.title or name
            m = re.search(r"#pragma\s+filename\s+([^\n]+)", txt)
            if m:
                exts = _exts(m.group(1))
            m = re.search(r"#pragma\s+MIME\s+(\S+)", txt)
            if m and not exts:
                exts = [m.group(1).split("/")[-1]]
        except Exception:
            pass
        add(name, title, "imhex", p, exts)

    # ------------------------------------------------------------ Kaitai Struct
    for p in sorted(glob.glob(os.path.join(ksy_dir, "**", "*.ksy"), recursive=True)):
        try:
            sch = kaitai.parse_ksy(_read(p), p)
        except Exception:
            continue
        meta = sch.meta
        exts = meta.get("file-extension") or []
        if isinstance(exts, str):
            exts = [exts]
        add(meta.get("id") or sch.id, sch.title or sch.id, "kaitai", p, _exts(",".join(exts)))

    # ------------------------------------- Wireshark: dissectors = wire protocols
    if os.path.isdir(ws_dir):
        for p in sorted(glob.glob(os.path.join(ws_dir, "packet-*.c"))):
            name = os.path.basename(p)[7:-2]
            if name.startswith("-"):  # packet-xxx-template
                continue
            add(name, name, "wireshark", p, [], cat="protocol")

    # ------------------------- Wireshark: wiretap open_info table = file formats
    wt = os.path.join(wiretap_dir, "file_access.c")
    if os.path.isfile(wt):
        txt = _read(wt)
        body = txt.split("open_info_base[]", 1)[-1]
        for m in re.finditer(r'\{\s*"([^"]+)"\s*,\s*(OPEN_INFO_[A-Z_]+)', body):
            label = m.group(1)
            short = re.split(r"\s+[-/]\s+|\s*\(", label)[0].strip()
            tail = label.split(".")[-1] if "." in label else ""
            add(short or label, label, "wireshark", wt, _exts(tail), cat="file")

    # -------------------------------------------------------- Synalyze It! .grammar
    for p in sorted(glob.glob(os.path.join(grammars_dir, "*.grammar"))):
        txt = _read(p)
        m = re.search(r"<grammar\b[^>]*>", txt)
        head = m.group(0) if m else ""
        nm = re.search(r'\bname="([^"]*)"', head)
        ex = re.search(r'\bfileextension="([^"]*)"', head)
        name = nm.group(1) if nm else os.path.basename(p)[:-8]
        add(name.replace(" file", "") if name.lower().endswith(" file") else name,
            name, "synalyze", p, _exts(ex.group(1) if ex else ""))

    # ------------------------------------------------- Hex Editor Neo library.json
    lib = os.path.join(hexneo_lib, "library.json")
    if os.path.isfile(lib):
        try:
            data = json.loads(_read(lib))
        except Exception:
            data = {"files": []}
        for entry in data.get("files", []):
            src = os.path.join(hexneo_lib, entry.get("name", ""))
            for sc in entry.get("schemes") or []:
                pats = sc.get("patterns") or []
                exts = []
                for pat in pats:
                    mm = re.search(r"\\\.([A-Za-z0-9]{1,8})\$", pat)
                    if mm:
                        exts.append(mm.group(1).lower())
                add(sc.get("name") or os.path.basename(src), sc.get("name") or "", "hexneo",
                    src, exts)

    # ------------------------------------------------------- Hex Fiend .tcl templates
    for p in sorted(glob.glob(os.path.join(hexfiend_dir, "**", "*.tcl"), recursive=True)):
        name = os.path.basename(p)[:-4]
        add(name, name, "hexfiend", p, [])

    # ------------------------------------------------- GNU poke pickle definitions
    for p in sorted(glob.glob(os.path.join(poke_dir, "*.pk"))):
        txt = _read(p)
        stem = os.path.basename(p)[:-3]
        m = re.search(r"^type\s+([A-Za-z_][A-Za-z0-9_]*)", txt, re.M)
        add(stem, stem, "poke", p, [])
        if m and m.group(1) != stem:
            add(m.group(1), m.group(1), "poke", p, [])

    # --------------------------------------------------------- KDE Okteta .osd files
    for p in sorted(glob.glob(os.path.join(okteta_dir, "**", "*.osd"), recursive=True)):
        name = os.path.basename(os.path.dirname(p))
        if name in ("structures", ""):
            name = os.path.basename(p)[:-4]
        add(name, name, "okteta", p, [])

    # ------------------------------------------------------------- ReHex Lua plugins
    for p in sorted(glob.glob(os.path.join(rehex_dir, "*", "plugin.lua"))):
        plug = os.path.basename(os.path.dirname(p))
        add(plug, plug, "rehex", p, [])
    for p in sorted(glob.glob(os.path.join(rehex_dir, "binary-template", "templates", "*.bt"))):
        name = os.path.basename(p)[:-3]
        add(name, name, "rehex", p, [])

    # ------------------------------ Binary Ninja: built-in views + BinaryView plugins
    for p in sorted(glob.glob(os.path.join(binja_dir, "view", "*"))):
        if not os.path.isdir(p):
            continue
        name = os.path.basename(p)
        add(name, name, "binja", p, [])
    if os.path.isfile(binja_index):
        try:
            plugins = json.loads(_read(binja_index))
        except Exception:
            plugins = []
        for pl in plugins:
            types = pl.get("type") or []
            if "binaryview" not in types:
                continue
            name = (pl.get("name") or "").strip()
            if not name:
                continue
            add(name, name, "binja", pl.get("projectUrl") or binja_index, [])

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


def write_formats(fmts: Dict[str, Format], path="report/formats.csv"):
    """The readable catalog dump: one row per format, with native/converted tool lists."""
    rows = []
    for f in sorted(fmts.values(), key=lambda x: (x.category, x.key)):
        native = sorted(f.impl)
        conv = sorted(set(f.converted) - set(f.impl))
        rows.append({
            "format": f.key, "name": f.name, "category": f.category,
            "extensions": ";".join(f.ext),
            "native_tools": ";".join(native),
            "converted_tools": ";".join(conv),
            "native_count": len(native),
            "total_count": len(set(native) | set(conv)),
        })
    if rows:
        write_csv(path, rows)
    return len(rows)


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
