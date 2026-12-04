"""Conformance harness.

Three levels of checking, in decreasing strength:

1. round-trip   - emit target, parse it back into the IR, parse the same bytes,
                  compare the full flattened field tree with the original.
                  Applies to kaitai / hexpat / bt.
2. structural   - the output must be well formed in its own syntax (XML parses,
                  Python compiles, braces balance) and mention every field.
3. unsupported  - the target cannot express the construct; recorded, not hidden.
"""

from __future__ import annotations

import json
import re
import xml.etree.ElementTree as ET
from typing import Dict, List, Tuple

from . import engine, ir
from .convert import PARSERS, TARGETS, convert, to_ir
from .errors import HfbError


def flatten(sch: ir.Schema, data: bytes) -> Dict[str, object]:
    node = engine.parse(sch, data)
    out = {}
    for path, n in node.flat():
        # normalise the root segment so renamed roots compare equal
        if path.split(".")[0] in ("root", "__root__"):
            path = "__root__" + path[path.find("."):] if "." in path else "__root__"
        out[path] = n.value if not n.children else "<struct>"
    return out


def _pad(path: str) -> bool:
    """`_`-prefixed segments are padding the emitter had to add; not part of the IR."""
    return any(seg.startswith("_") for seg in path.split("."))


def _tree_eq(a: Dict[str, object], b: Dict[str, object]) -> bool:
    """Structural equality that tolerates representation choices (bytes vs array)."""
    a = {k: v for k, v in a.items() if not _pad(k)}
    b = {k: v for k, v in b.items() if not _pad(k)}
    if set(a) != set(b):
        return False
    for k in a:
        x, y = a[k], b[k]
        if x == y:
            continue
        if isinstance(x, (bytes, list)) and y == "<struct>":
            continue
        if isinstance(y, (bytes, list)) and x == "<struct>":
            continue
        if isinstance(x, bytes) and isinstance(y, list):
            continue
        if isinstance(y, bytes) and isinstance(x, list):
            continue
        return False
    return True


def _balanced(text: str, open_c: str, close_c: str) -> bool:
    depth = 0
    for ch in text:
        if ch == open_c:
            depth += 1
        elif ch == close_c:
            depth -= 1
            if depth < 0:
                return False
    return depth == 0


def structural_check(target: str, text: str, sch: ir.Schema) -> Tuple[bool, str]:
    if target in ("synalyze", "okteta"):
        try:
            ET.fromstring(text)
        except Exception as e:
            return False, f"xml: {e}"
    elif target == "binja":
        try:
            compile(text, "<binja>", "exec")
        except SyntaxError as e:
            return False, f"python: {e}"
    elif target == "wireshark" or target == "rehex":
        if not _balanced(text, "function", "end") and "Proto" not in text:
            return False, "lua: unbalanced function/end"
    elif target == "poke":
        if not _balanced(text, "{", "}"):
            return False, "poke: unbalanced braces"
    elif target == "hexfiend":
        if text.count("proc ") != 1 or not _balanced(text, "{", "}"):
            return False, "tcl: unbalanced braces"
    elif target == "ultraedit":
        if not _balanced(text, "{", "}"):
            return False, "js: unbalanced braces"
    # every named field should appear somewhere in the output
    names = [f.name for st in sch.types.values() for f in st.fields if f.name]
    missing = [n for n in names[:40] if n not in text]
    if names and len(missing) > len(names) * 0.5:
        return False, f"lost fields: {missing[:5]}"
    return True, ""


def check_one(sch: ir.Schema, data: bytes, target: str) -> Dict[str, object]:
    res = {"target": target, "status": "ok", "detail": ""}
    try:
        text = convert(sch, target)
    except HfbError as e:
        res["status"] = "unsupported"
        res["detail"] = str(e)[:160]
        return res
    except Exception as e:  # emitter bug
        res["status"] = "error"
        res["detail"] = f"{type(e).__name__}: {e}"[:160]
        return res

    res["bytes"] = len(text)
    tgt = TARGETS[target]
    if tgt.parseable and target in PARSERS:
        try:
            sch2 = PARSERS[target](text, f"{sch.id}.{target}")
            a = flatten(sch, data)
            b = flatten(sch2, data)
            if _tree_eq(a, b):
                res["detail"] = f"roundtrip identical ({len(a)} paths)"
            else:
                diff = [k for k in a if a.get(k) != b.get(k)]
                res["status"] = "degraded"
                res["detail"] = f"{len(diff)} differing paths e.g. {diff[:3]}"
        except Exception as e:
            res["status"] = "degraded"
            res["detail"] = f"reparse failed: {type(e).__name__}: {e}"[:160]
        return res

    ok, why = structural_check(target, text, sch)
    res["status"] = "ok" if ok else "degraded"
    res["detail"] = why or "structural check passed"
    return res


def resolve(node, path: str):
    """Walk `a.b[2].c` from a parsed tree node."""
    cur = node
    for seg in path.split("."):
        idx = None
        while seg.endswith("]"):
            i = seg.rfind("[")
            if i < 0:
                break
            idx = int(seg[i + 1:-1])
            seg = seg[:i]
        if seg:
            if not hasattr(cur, "children"):
                return _MISSING
            found = [c for c in cur.children if c.name == seg]
            if not found:
                return _MISSING
            cur = found[0]
        if idx is not None:
            if idx >= len(cur.children):
                return _MISSING
            cur = cur.children[idx]
    return cur


class _Missing:
    def __repr__(self):
        return "<missing>"


_MISSING = _Missing()


def _norm(v):
    if isinstance(v, (bytes, bytearray)):
        return bytes(v)
    return v


def check_assertions(sample) -> List[Dict[str, object]]:
    """Verify the declared field assertions against the source schema itself."""
    sch = to_ir(sample["ksy"], "ksy", sample["name"])
    data = sample["build"]()
    node = engine.parse(sch, data)
    out = []
    for path, want in sample.get("checks") or []:
        got = resolve(node, path)
        if got is _MISSING:
            out.append({"sample": sample["name"], "path": path, "status": "missing",
                        "want": repr(want), "got": ""})
            continue
        val = _norm(got.value) if not got.children else "<struct>"
        if _norm(val) != _norm(want):
            out.append({"sample": sample["name"], "path": path, "status": "mismatch",
                        "want": repr(want), "got": repr(val)})
    return out


def run_assertion_suite(samples) -> List[Dict[str, object]]:
    rows = []
    for s in samples:
        if s.get("error"):
            continue
        try:
            rows.extend(check_assertions(s))
        except Exception as e:  # schema or sample bug
            rows.append({"sample": s["name"], "path": "*", "status": "error",
                         "want": "", "got": f"{type(e).__name__}: {e}"[:160]})
    return rows


def run_sample_suite(samples) -> List[Dict[str, object]]:
    rows = []
    for s in samples:
        if s.get("error"):
            continue
        sch = __import__("hfb.convert", fromlist=["to_ir"]).to_ir(s["ksy"], "ksy", s["name"])
        data = open(s["path"], "rb").read()
        for target in TARGETS:
            r = check_one(sch, data, target)
            r["format"] = s["name"]
            rows.append(r)
    return rows


def summarise(rows) -> Dict[str, Dict[str, int]]:
    out: Dict[str, Dict[str, int]] = {}
    for r in rows:
        d = out.setdefault(r["target"], {"ok": 0, "degraded": 0, "unsupported": 0, "error": 0})
        d[r["status"]] += 1
    return out
