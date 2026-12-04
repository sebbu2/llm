"""A dialect-neutral descriptor of a schema.

The three "native" languages (.bt, .ksy, .hexpat) have their own parsers because
people write them by hand.  The nine generated dialects are produced by hfb, so
each emitter publishes the same descriptor in the host language's own literal
syntax (a Lua table, a JS object, a Tcl value, XML elements, C struct text, Poke
type declarations) and the matching reader turns that literal back into this
descriptor.  Conversion is then symmetric: every dialect is a parser *and* an
emitter.

Expressions are stored as text in Kaitai spelling, which is the one syntax the
shared expression parser round-trips exactly.
"""

from __future__ import annotations

from typing import Any, Dict, Optional

from . import expr, ir

FIELDS = ("prim", "named", "array", "switch", "str", "bytes", "bits")


def _e(v) -> Optional[str]:
    if v is None:
        return None
    if isinstance(v, (int, float)):
        return str(v)
    if isinstance(v, str):
        return v
    return expr.render(v, "ksy")


def _p(v):
    if v is None:
        return None
    if isinstance(v, (int, float)):
        return ("num", v)
    if isinstance(v, str):
        return expr.parse(v)
    return v


def _key(k):
    """JSON object keys arrive as strings; enum ordinals must stay integers."""
    if isinstance(k, str):
        try:
            return int(k, 0)
        except ValueError:
            return k
    return k


def type_to_desc(t: Optional[ir.Type]) -> Optional[Dict[str, Any]]:
    if t is None:
        return None
    d: Dict[str, Any] = {"k": t.kind}
    if t.kind == "prim":
        d["n"] = t.name
        if t.endian:
            d["endian"] = t.endian
        return d
    if t.kind == "named":
        d["n"] = t.name
        return d
    if t.kind == "array":
        d["elem"] = type_to_desc(t.elem)
        if t.count is not None:
            d["count"] = _e(t.count)
        if t.until is not None:
            d["until"] = _e(t.until)
        return d
    if t.kind == "switch":
        d["on"] = _e(t.on)
        d["cases"] = {str(k): type_to_desc(v) for k, v in (t.cases or {}).items()}
        if t.default is not None:
            d["default"] = type_to_desc(t.default)
        return d
    if t.kind == "str":
        d["size"] = _e(t.size)
        if t.terminator is not None:
            d["term"] = t.terminator
        if t.encoding:
            d["enc"] = t.encoding
        return d
    if t.kind == "bytes":
        d["size"] = _e(t.size)
        return d
    if t.kind == "bits":
        d["w"] = t.width
        if t.raw:
            d["raw"] = t.raw
        return d
    return d


def type_from_desc(d: Optional[dict]) -> Optional[ir.Type]:
    if not d or not isinstance(d, dict):
        return None
    k = d.get("k", "prim")
    if k == "prim":
        return ir.Type("prim", d.get("n", "u1"), endian=d.get("endian"))
    if k == "named":
        return ir.Type("named", d.get("n", ""))
    if k == "array":
        return ir.Type("array", "array", elem=type_from_desc(d.get("elem")),
                       count=_p(d.get("count")), until=_p(d.get("until")))
    if k == "switch":
        cases = {key: type_from_desc(v) for key, v in (d.get("cases") or {}).items()}
        return ir.Type("switch", "switch", on=_p(d.get("on")), cases=cases,
                       default=type_from_desc(d.get("default")))
    if k == "str":
        return ir.Type("str", "str", size=_p(d.get("size")),
                       terminator=d.get("term"), encoding=d.get("enc") or "ascii")
    if k == "bytes":
        return ir.Type("bytes", "bytes", size=_p(d.get("size")))
    if k == "bits":
        return ir.Type("bits", "bits", width=d.get("w") or 1, raw=d.get("raw"))
    return ir.Type(k, k)


def field_to_desc(f: ir.Field) -> Dict[str, Any]:
    d: Dict[str, Any] = {}
    if f.name:
        d["name"] = f.name
    if f.type is not None:
        d["type"] = type_to_desc(f.type)
    if f.size is not None:
        d["size"] = _e(f.size)
    if f.if_ is not None:
        d["if"] = _e(f.if_)
    if f.offset is not None:
        d["offset"] = _e(f.offset)
    if f.value is not None:
        d["value"] = _e(f.value)
    if f.enum:
        d["enum"] = f.enum
    if f.doc:
        d["doc"] = f.doc.strip()
    if f.encoding:
        d["enc"] = f.encoding
    if f.terminator is not None:
        d["term"] = f.terminator
    if f.process:
        d["process"] = f.process
    if f.repeat is not None:
        r: Dict[str, Any] = {}
        if f.repeat.count is not None:
            r["count"] = _e(f.repeat.count)
        if f.repeat.until is not None:
            r["until"] = _e(f.repeat.until)
        if not r:
            r["eos"] = True
        d["repeat"] = r
    if f.ext.get("bit"):
        d["bit"] = True
    return d


def field_from_desc(d: dict) -> ir.Field:
    f = ir.Field(name=d.get("name"), type=type_from_desc(d.get("type")))
    if d.get("size") is not None:
        f.size = _p(d["size"])
    if d.get("if") is not None:
        f.if_ = _p(d["if"])
    if d.get("offset") is not None:
        f.offset = _p(d["offset"])
    if d.get("value") is not None:
        f.value = _p(d["value"])
    f.enum = d.get("enum")
    f.doc = d.get("doc")
    f.encoding = d.get("enc")
    f.terminator = d.get("term")
    f.process = d.get("process")
    r = d.get("repeat")
    if isinstance(r, dict):
        f.repeat = ir.Repeat(count=_p(r.get("count")), until=_p(r.get("until")))
    elif isinstance(r, str) and r:
        f.repeat = ir.Repeat(count=_p(r))
    if d.get("bit"):
        f.ext["bit"] = True
    return f


def to_desc(sch: ir.Schema) -> Dict[str, Any]:
    root_name = sch.root or "__root__"
    if root_name not in sch.types:
        root_name = "__root__" if "__root__" in sch.types else (next(iter(sch.types), "root"))
    d: Dict[str, Any] = {
        "id": sch.id,
        "title": sch.title or "",
        "endian": sch.endian,
        "root": root_name,
        "structs": [],
    }
    if sch.doc:
        d["doc"] = sch.doc
    if sch.meta.get("file-extension"):
        d["ext"] = sch.meta["file-extension"]
    for name, st in sch.types.items():
        if not st.fields and name != root_name:
            continue
        sd = {"name": name, "fields": [field_to_desc(f) for f in st.fields]}
        if st.doc:
            sd["doc"] = st.doc
        if st.endian:
            sd["endian"] = st.endian
        d["structs"].append(sd)
    if sch.enums:
        d["enums"] = {
            name: {"base": e.base, "entries": {k: v for k, v in e.entries.items()}}
            for name, e in sch.enums.items() if e.entries
        }
    return d


def from_desc(d: dict) -> ir.Schema:
    sch = ir.Schema(id=d.get("id") or "schema", title=d.get("title") or "",
                    endian=d.get("endian") or "le", doc=d.get("doc") or "")
    for sd in d.get("structs") or []:
        st = ir.Struct(sd.get("name") or "root", doc=sd.get("doc"),
                       endian=sd.get("endian"))
        st.fields = [field_from_desc(fd) for fd in sd.get("fields") or []]
        sch.types[st.name] = st
    sch.root = d.get("root") or ("__root__" if "__root__" in sch.types else
                                 (next(iter(sch.types), "root")))
    for name, ed in (d.get("enums") or {}).items():
        sch.enums[name] = ir.Enum(name, ed.get("base") or "u1",
                                  {_key(k): v for k, v in (ed.get("entries") or {}).items()})
    if d.get("ext"):
        sch.meta["file-extension"] = d["ext"]
    if not sch.root or sch.root not in sch.types:
        sch.types.setdefault("__root__", ir.Struct("__root__"))
        sch.root = "__root__" if not sch.types else sch.root
    return sch
