"""Round-trip validation: re-parse every emitted schema back into the IR."""

from __future__ import annotations

import os
from typing import List

from .convert import to_ir

# every dialect is readable again: the eight generated ones carry a descriptor
# in their host language's own syntax (Lua/JS/Tcl/XML literal or comment)
REPARSERS = {
    "kaitai": "kaitai", "hexneo": "hexneo", "hexpat": "hexpat", "bt": "bt",
    "poke": "poke", "wireshark": "wireshark", "synalyze": "synalyze",
    "okteta": "okteta", "binja": "binja", "hexfiend": "hexfiend",
    "ultraedit": "ultraedit", "rehex": "rehex",
}


def reparse_emitted(outdir="out/converted", rows: List[dict] | None = None) -> dict:
    res = {"checked": 0, "ok": 0, "fail": []}
    for target, lang in REPARSERS.items():
        d = os.path.join(outdir, target)
        if not os.path.isdir(d):
            continue
        for fn in sorted(os.listdir(d)):
            p = os.path.join(d, fn)
            if not os.path.isfile(p):
                continue
            res["checked"] += 1
            try:
                text = open(p, encoding="utf-8", errors="replace").read()
                sch = to_ir(text, lang, p)
                n = sum(len(st.fields) for st in sch.types.values())
                if n == 0:
                    raise ValueError("no fields recovered after re-parse")
                res["ok"] += 1
            except Exception as e:
                res["fail"].append({"file": p, "error": f"{type(e).__name__}: {e}"[:160]})
    return res
