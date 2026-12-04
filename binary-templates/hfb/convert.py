"""Dispatcher: one schema in, any target language out."""

from __future__ import annotations

import json
from dataclasses import dataclass
from typing import Callable, Dict, List

from . import ir, to_dict
from .lang import bt, emit_more, hexpat, kaitai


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
    "poke": Target("poke", "GNU poke", ".pk", emit_more.emit_poke, False, True,
                   "poke 4 type definitions"),
    "wireshark": Target("wireshark", "Wireshark", ".lua", emit_more.emit_wireshark, False, True,
                        "Lua dissector registered per port/table"),
    "synalyze": Target("synalyze", "Synalyze It! / Hexinator", ".grammar",
                       emit_more.emit_synalyze, False, True, "ufwb XML grammar"),
    "okteta": Target("okteta", "Okteta", ".xml", emit_more.emit_okteta, False, True,
                     "KDE structure definitions"),
    "binja": Target("binja", "Binary Ninja", ".py", emit_more.emit_binja, False, True,
                    "type import script (C types via API)"),
    "hexfiend": Target("hexfiend", "Hex Fiend", ".tcl", emit_more.emit_hexfiend, False, True,
                       "Tcl template"),
    "hexneo": Target("hexneo", "Hex Editor Neo", ".ksy", kaitai.emit_ksy, True, True,
                     "imports Kaitai .ksy since 7.01; also has own C-like language"),
    "ultraedit": Target("ultraedit", "UltraEdit", ".js", emit_more.emit_ultraedit, False, False,
                        "no schema language: annotation script only"),
    "rehex": Target("rehex", "ReHex", ".lua", emit_more.emit_rehex, False, False,
                    "no declarative schema: templates/annotations only"),
}

PARSERS = {
    "kaitai": kaitai.parse_ksy,
    "hexpat": hexpat.parse_hexpat,
    "bt": bt.parse_bt,
}


def to_ir(text: str, lang: str, source: str = "input") -> ir.Schema:
    if lang in ("ksy", "kaitai"):
        return kaitai.parse_ksy(text, source)
    if lang in ("hexpat", "imhex"):
        return hexpat.parse_hexpat(text, source)
    if lang in ("bt", "010"):
        return bt.parse_bt(text, source)
    if lang == "json":
        return from_dict(json.loads(text))
    raise ValueError(f"no parser for {lang}")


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
