"""Turn the format catalog into a list of source schemas.

``hfb.batch`` used to walk three hard-coded directories (010, ImHex, Kaitai).
That covered 848 files and left every other tool's corpus unused, so the
support matrix claimed conversions for formats that had never been parsed.
This module walks the catalog instead: every format that some tool implements
natively contributes the file that implements it, tagged with the dialect that
file is written in.  Nothing is invented -- a source row exists only when the
harvested corpus has the file.
"""

from __future__ import annotations

import os
from typing import Dict, List

from . import catalog

#: catalog tool key -> the dialect its native corpus is written in
TOOL_LANG = {
    "010": "bt",
    "imhex": "hexpat",
    "kaitai": "kaitai",
    "wireshark": "wireshark",
    "poke": "poke",
    "synalyze": "synalyze",
    "hexneo": "hexneo",
    "okteta": "okteta",
    "hexfiend": "hexfiend",
    # these three describe parsers in code, not layouts: kept as targets only
    "binja": "binja",
    "rehex": "rehex",
    "ultraedit": "ultraedit",
}

#: tools whose corpus is a declarative schema hfb can read back
LAYOUT_TOOLS = ["010", "imhex", "kaitai", "wireshark", "poke", "synalyze",
                "hexneo", "okteta", "hexfiend"]


def catalog_sources(fmts: Dict[str, catalog.Format] | None = None,
                    tools: List[str] | None = None,
                    skip_missing: bool = True) -> List[dict]:
    """[{lang, path, name, tool, format, formats}] -- one row per native file."""
    fmts = fmts if fmts is not None else catalog.scan()
    tools = tools or LAYOUT_TOOLS
    by_file: Dict[tuple, dict] = {}
    for f in sorted(fmts.values(), key=lambda x: (x.category, x.key)):
        for tool in tools:
            src = f.impl.get(tool)
            if not src:
                continue
            lang = TOOL_LANG.get(tool)
            if not lang:
                continue
            if not os.path.isfile(src):
                if skip_missing:
                    continue
                continue
            base = os.path.basename(src)
            # wiretap's open_info table lists 98 file formats but is not a schema
            if tool == "wireshark" and not base.startswith("packet-"):
                continue
            key = (lang, os.path.realpath(src))
            row = by_file.get(key)
            if row is None:
                stem = base.rsplit(".", 1)[0]
                row = {"lang": lang, "path": src, "name": f"{lang}_{stem}",
                       "tool": tool, "format": f.key, "formats": []}
                by_file[key] = row
            row["formats"].append(f.key)
    # de-duplicate display names (packet-a.c vs packet_a.c, same stems, etc.)
    seen: Dict[str, int] = {}
    out = []
    for row in sorted(by_file.values(), key=lambda r: (r["lang"], r["name"])):
        n = seen.get(row["name"], 0)
        seen[row["name"]] = n + 1
        if n:
            row["name"] = f"{row['name']}_{n}"
        out.append(row)
    return out


def summary(srcs: List[dict]) -> Dict[str, int]:
    out: Dict[str, int] = {}
    for s in srcs:
        out[s["lang"]] = out.get(s["lang"], 0) + 1
    return out
