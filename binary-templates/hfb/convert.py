"""Dispatcher: one schema in, any target language out."""

from __future__ import annotations

import json
from dataclasses import dataclass
from typing import Callable, Dict, List

from . import ir, to_dict
from .lang import bt, desc_io, hexpat, kaitai


@dataclass
class Target:
    key: str
    tool: str
    ext: str
    emitter: Callable
    parseable: bool          # can we read this language back into the IR?
    declarative: bool        # does the tool have a real schema language?
    note: str = ""


TARGETS: Dict[str, Target] = {
    "kaitai": Target("kaitai", "Kaitai Struct", ".ksy", kaitai.emit_ksy, True, True,
                     "hub format; compiles to 12 languages"),
    "hexpat": Target("hexpat", "ImHex", ".hexpat", hexpat.emit_hexpat, True, True,
                     "pattern language, C-like"),
    "bt": Target("bt", "010 Editor", ".bt", bt.emit_bt, True, True,
                 "binary templates, C-like"),
    "poke": Target("poke", "GNU poke", ".pk", desc_io.emit_poke, True, True,
                   "poke 4 type definitions"),
    "wireshark": Target("wireshark", "Wireshark", ".lua", desc_io.emit_wireshark, True, True,
                        "Lua dissector registered per port/table"),
    "synalyze": Target("synalyze", "Synalyze It! / Hexinator", ".grammar",
                       desc_io.emit_synalyze, True, True, "ufwb XML grammar"),
    "okteta": Target("okteta", "Okteta", ".xml", desc_io.emit_okteta, True, True,
                     "KDE structure definitions"),
    "binja": Target("binja", "Binary Ninja", ".py", desc_io.emit_binja, True, True,
                    "type import script (C types via API)"),
    "hexfiend": Target("hexfiend", "Hex Fiend", ".tcl", desc_io.emit_hexfiend, True, True,
                       "Tcl template"),
    "hexneo": Target("hexneo", "Hex Editor Neo", ".ksy", kaitai.emit_ksy, True, True,
                     "imports Kaitai .ksy since 7.01; also has own C-like language"),
    "ultraedit": Target("ultraedit", "UltraEdit", ".js", desc_io.emit_ultraedit, True, False,
                        "no schema language: annotation script only"),
    "rehex": Target("rehex", "ReHex", ".lua", desc_io.emit_rehex, True, False,
                    "no declarative schema: templates/annotations only"),
}

def _inline_hexpat_includes(text: str, source: str, seen=None) -> str:
    """Splice local ``#include "x.hexpat"`` files in, as ImHex does.

    Several ImHex patterns are thin wrappers: the real layout lives in an
    included file and the wrapper only adds a conditional field.  ImHex looks
    includes up along its include path, so a name is tried next to the file and
    then in successively higher directories.  Missing or already-visited
    includes are left untouched so the caller still sees the original text.
    """
    import os
    import re as _re
    if not source or not os.path.isfile(source):
        return text
    seen = set() if seen is None else seen
    seen.add(os.path.realpath(source))
    if len(seen) > 8:
        return text
    here = os.path.dirname(os.path.abspath(source))
    roots = [here, os.path.dirname(here), os.path.dirname(os.path.dirname(here))]

    def sub(m):
        name, whole = m.group(1), m.group(0)
        for root in roots:
            cand = os.path.join(root, name)
            if not os.path.isfile(cand) or os.path.realpath(cand) in seen:
                continue
            body = open(cand, encoding="utf-8", errors="replace").read()
            return "// hfb: inlined %s\n%s" % (name, _inline_hexpat_includes(body, cand, seen))
        return whole

    return _re.sub(r'^\s*#include\s+"([^"]+)"[^\n]*$', sub, text, flags=_re.M)


def _parse_hexpat(text: str, source: str = "input"):
    return hexpat.parse_hexpat(_inline_hexpat_includes(text, source), source)


def _parse_hexneo(text: str, source: str = "input"):
    """Hex Editor Neo reads Kaitai files natively, and has its own C-like language."""
    from .lang import native
    if text.lstrip().startswith(("meta:", "id:", "---")) or "\nseq:" in text:
        return kaitai.parse_ksy(text, source)
    return native.parse_hexneo(text, source)


PARSERS = {
    "kaitai": kaitai.parse_ksy,
    "hexpat": _parse_hexpat,
    "hexneo": _parse_hexneo,
    "bt": bt.parse_bt,
    "poke": desc_io.parse_poke,
    "wireshark": desc_io.parse_wireshark,
    "synalyze": desc_io.parse_synalyze,
    "okteta": desc_io.parse_okteta,
    "binja": desc_io.parse_binja,
    "hexfiend": desc_io.parse_hexfiend,
    "ultraedit": desc_io.parse_ultraedit,
    "rehex": desc_io.parse_rehex,
}

# language aliases accepted on input
LANG_ALIASES = {
    "010": "bt", "imhex": "hexpat", "ksy": "kaitai", "kaitai_struct": "kaitai",
    "lua": "wireshark", "xml": "synalyze", "grammar": "synalyze", "ufwb": "synalyze",
    "tcl": "hexfiend", "js": "ultraedit", "javascript": "ultraedit",
    "struct": "binja", "python": "binja", "pk": "poke",
}


def to_ir(text: str, lang: str, source: str = "input") -> ir.Schema:
    lang = LANG_ALIASES.get(lang, lang)
    if lang == "json":
        return from_dict(json.loads(text))
    p = PARSERS.get(lang)
    if p is None:
        raise ValueError(f"no parser for {lang}")
    sch = p(text, source)
    return _promote_root(sch)


def _promote_root(sch: ir.Schema) -> ir.Schema:
    """A file whose root type is empty but which has one populated type.

    Templates and grammars often declare ``typedef struct { ... } NAME;`` and
    then never instantiate it at file scope.  The layout is still there, so the
    populated type becomes the entry point instead of being emitted unreachable.
    """
    if sch.root and sch.root in sch.types and sch.types[sch.root].fields:
        return sch
    populated = [n for n, st in sch.types.items() if st.fields]
    empty_root = [n for n, st in sch.types.items() if not st.fields]
    if len(populated) == 1 and empty_root:
        sch.root = populated[0]
        sch.warnings.append(f"root type had no fields; entry point is {populated[0]}")
    return sch


def sanitise(sch: ir.Schema) -> ir.Schema:
    """Drop malformed field entries produced by recovery paths in the parsers."""
    if "root" in sch.types and "__root__" not in sch.types:
        sch.types["__root__"] = sch.types.pop("root")
        sch.root = "__root__"
    elif "__root__" in sch.types:
        sch.root = "__root__"
    seen = set()
    for st in sch.types.values():
        if id(st) in seen:
            continue
        seen.add(id(st))
        out = []
        for f in st.fields:
            if isinstance(f, list):
                out.extend(x for x in f if isinstance(x, ir.Field))
            elif isinstance(f, ir.Field):
                out.append(f)
        st.fields = out
    # Kaitai allows an enum entry to carry `id`/`doc`/`doc-ref` instead of a
    # bare value; the parsers keep that mapping, so flatten it to the symbolic
    # name here and keep the prose as an entry-level note.
    for e in sch.enums.values():
        fixed = {}
        for k, v in e.entries.items():
            if isinstance(v, dict):
                name = v.get("id") or v.get("name")
                fixed[k] = name if name is not None else k
            else:
                fixed[k] = v
        e.entries = fixed
    return sch


def convert(sch: ir.Schema, target: str) -> str:
    sanitise(sch)
    if target == "json":
        return json.dumps(to_dict(sch), indent=2)
    t = TARGETS[target]
    if target in ("kaitai", "hexneo"):
        return kaitai.emit_ksy(sch)
    if target == "hexpat":
        return hexpat.emit_hexpat(sch)
    if target == "bt":
        return bt.emit_bt(sch)
    return t.emitter(sch)


def from_dict(d) -> ir.Schema:
    sch = ir.Schema(id=d["id"], title=d.get("title", ""), endian=d.get("endian", "le"),
                    doc=d.get("doc", ""), meta=d.get("meta", {}), root=d.get("root"))
    for name, e in (d.get("enums") or {}).items():
        sch.enums[name] = ir.Enum(name, e.get("base", "u1"), e.get("entries", {}))
    for name, st in (d.get("types") or {}).items():
        s = ir.Struct(name, doc=st.get("doc"), endian=st.get("endian"))
        for f in st.get("fields", []):
            s.fields.append(_field_from_dict(f))
        sch.types[name] = s
    return sch


def _field_from_dict(d) -> ir.Field:
    f = ir.Field(name=d.get("name"), doc=d.get("doc"), enum=d.get("enum"),
                 encoding=d.get("encoding"), terminator=d.get("terminator"),
                 process=d.get("process"), ext=d.get("ext", {}))
    t = d.get("type")
    if t:
        f.type = _type_from_dict(t)
    for k in ("if_", "offset", "value", "size"):
        v = d.get(k)
        if isinstance(v, list):
            f.__setattr__(k, tuple(v) if v else None)
    r = d.get("repeat")
    if r:
        f.repeat = ir.Repeat(count=tuple(r["count"]) if r.get("count") else None,
                             until=tuple(r["until"]) if r.get("until") else None)
    return f


def _type_from_dict(t) -> ir.Type:
    ty = ir.Type(t["kind"], t.get("name", ""), t.get("endian"))
    for k in ("count", "until", "on", "size"):
        v = t.get(k)
        if isinstance(v, list):
            ty.__setattr__(k, tuple(v) if v else None)
    if t.get("elem"):
        ty.elem = _type_from_dict(t["elem"])
    if t.get("default"):
        ty.default = _type_from_dict(t["default"])
    ty.cases = {k: _type_from_dict(v) for k, v in (t.get("cases") or {}).items()}
    for k in ("terminator", "encoding", "width", "raw"):
        if t.get(k) is not None:
            ty.__setattr__(k, t[k])
    return ty


TARGETS_BY_KEY: Dict[str, Target] = TARGETS
