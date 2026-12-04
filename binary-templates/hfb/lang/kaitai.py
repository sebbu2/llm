"""Kaitai Struct (.ksy) front- and back-end.

Kaitai is the best-specified of the schema languages, so it is the hub of the
converter: everything can be read into the IR from .ksy and written back out in
a form the official compiler accepts.
"""

from __future__ import annotations

import re
from typing import Any, Dict, List, Optional

import yaml

from .. import expr, ir
from ..errors import ParseError, Unsupported

PRIM = {"u1", "u2", "u4", "u8", "s1", "s2", "s4", "s8", "f4", "f8", "bool"}


# ------------------------------------------------------------------ reading

def _e(v):
    if v is None:
        return None
    if isinstance(v, (int, float)) and not isinstance(v, bool):
        return expr.num(v)
    txt = str(v)
    try:
        e = expr.parse(txt)
    except Exception:
        return ("raw", txt)
    # `[a, b].as<bytes>.to_s("ASCII")` parses to a `?` call; keep the source text
    if _has_unknown_call(e):
        return ("raw", txt)
    return e


def _has_unknown_call(e) -> bool:
    if isinstance(e, tuple):
        if e and e[0] == "call" and e[1] in ("?", ""):
            return True
        return any(_has_unknown_call(x) for x in e[1:] if isinstance(x, (tuple, list)))
    if isinstance(e, list):
        return any(_has_unknown_call(x) for x in e)
    return False


def _type(v, endian=None, size=None, terminator=None, encoding=None) -> ir.Type:
    if isinstance(v, str):
        if v in PRIM:
            return ir.Type("prim", v, endian=endian)
        m = re.fullmatch(r"b(\d+)", v)
        if m:
            return ir.Type("bits", "b" + m.group(1), width=int(m.group(1)), endian=endian)
        if v == "str":
            return ir.Type("str", "str", size=_e(size),
                           terminator=terminator, encoding=encoding)
        if v in ("bytes", "byte"):
            return ir.Type("bytes", "bytes", size=_e(size))
        return ir.Type("named", v, endian=endian)
    if isinstance(v, dict):
        if "switch-on" in v:
            on = _e(v["switch-on"])
            cases = {}
            for k, ct in (v.get("cases") or {}).items():
                key = k
                if isinstance(k, str) and len(k) >= 2 and k[0] in "'\"" and k[-1] == k[0]:
                    key = k[1:-1]
                cases[key] = _type(ct)
            default = _type(v["default"]) if v.get("default") else None
            return ir.Type("switch", "switch", on=on, cases=cases, default=default)
        if "id" in v and "type" in v:
            return _type(v["type"])
    raise Unsupported(f"kaitai type {v!r}")


def parse_ksy(text: str, source: str = "input.ksy") -> ir.Schema:
    doc = yaml.safe_load(text)
    if not isinstance(doc, dict):
        raise ParseError("not a ksy document", src=source)
    meta = doc.get("meta") or {}
    sid = meta.get("id") or source.rsplit("/", 1)[-1].replace(".ksy", "")
    endian = meta.get("endian", "le")
    if isinstance(endian, dict):
        endian = "le"
    sch = ir.Schema(id=sid, title=meta.get("title", ""), endian=endian, doc=doc.get("doc") or "")
    sch.meta = {k: v for k, v in meta.items() if k not in ("endian",)}
    sch.meta["ks-version"] = meta.get("ks-version", "")
    sch.source_lang = "kaitai"

    for name, body in (doc.get("enums") or {}).items():
        if isinstance(body, dict):
            base = body.get("base", "u4")
            # ksy maps value -> name; the IR stores name -> value.
            entries = {v: k for k, v in body.items()
                       if isinstance(k, int) and isinstance(v, str)}
            if not entries and "seq" in body:
                entries = {}
            sch.enums[name] = ir.Enum(name, base, entries)

    root_name = "root"
    _read_struct_body(sch, root_name, doc, meta, source)
    sch.root = root_name
    for name, body in (doc.get("types") or {}).items():
        _read_struct_body(sch, name, body, meta, source)
    _resolve_enums(sch)
    return sch


def _resolve_enums(sch: ir.Schema):
    """`type: some_enum` means "read the enum's base integer", not a struct."""
    for st in sch.types.values():
        for f in st.fields:
            t = f.type
            if t is None:
                continue
            if t.kind == "named" and t.name in sch.enums:
                base = sch.enums[t.name].base or "u4"
                f.type = ir.Type("prim", base)
                f.enum = f.enum or t.name
            elif t.kind == "switch":
                for ct in (t.cases or {}).values():
                    if ct.kind == "named" and ct.name in sch.enums:
                        ct.kind, ct.name = "prim", sch.enums[ct.name].base or "u4"
                if t.default is not None and t.default.kind == "named" and t.default.name in sch.enums:
                    t.default.kind, t.default.name = "prim", sch.enums[t.default.name].base or "u4"


def _read_struct_body(sch: ir.Schema, name: str, body: dict, meta: dict, source: str):
    st = sch.types.get(name) or ir.Struct(name)
    st.doc = body.get("doc")
    if isinstance(body.get("meta", {}).get("endian"), str):
        st.endian = body["meta"]["endian"]
    sch.types[name] = st

    for item in body.get("seq") or []:
        f = ir.Field(name=item.get("id"))
        f.doc = item.get("doc")
        if "contents" in item:
            f.ext["contents"] = item["contents"]
        if "if" in item:
            f.if_ = _e(item["if"])
        if "repeat" not in item and "repeat-expr" in item:
            item["repeat"] = item["repeat-expr"]
        if "repeat" in item:
            r = item["repeat"]
            if r == "eos":
                f.repeat = ir.Repeat(count=None)
            elif r == "until":
                f.repeat = ir.Repeat(until=_e(item.get("until") or item.get("repeat-until")))
            elif r == "expr":
                f.repeat = ir.Repeat(count=_e(item.get("repeat-expr")))
            else:
                f.repeat = ir.Repeat(count=_e(r))
        f.encoding = item.get("encoding")
        f.terminator = item.get("terminator")
        f.process = item.get("process")
        if item.get("enum"):
            f.enum = item["enum"]
        t = item.get("type")
        size = item.get("size")
        if "size-eos" in item and item["size-eos"]:
            size = None
            f.ext["size_eos"] = True
        if t is None and size is not None:
            f.type = ir.Type("bytes", "bytes", size=_e(size))
        elif t is not None:
            f.type = _type(t, size=size, terminator=item.get("terminator"),
                           encoding=item.get("encoding"))
            if size is not None and f.type.kind not in ("bytes", "str"):
                f.size = _e(size)
            if f.type.kind == "str":
                if isinstance(size, str):
                    f.type.size = _e(size)
                elif isinstance(size, int):
                    f.type.size = expr.num(size)
                f.type.terminator = item.get("terminator")
                f.type.encoding = item.get("encoding")
            if f.type.kind == "named" and f.type.name not in sch.types:
                pass  # may be defined later / imported
        elif "value" in item:
            f.value = _e(item["value"])
        st.fields.append(f)

    for iname, ibody in (body.get("instances") or {}).items():
        if not isinstance(ibody, dict):
            continue
        f = ir.Field(name=iname, doc=ibody.get("doc"))
        if "value" in ibody:
            f.value = _e(ibody["value"])
            f.ext["instance"] = True
        else:
            f.ext["instance"] = True
            f.offset = _e(ibody.get("pos")) if "pos" in ibody else None
            t = ibody.get("type")
            if t is not None:
                f.type = _type(t, size=ibody.get("size"), encoding=ibody.get("encoding"))
            elif "size" in ibody:
                s = ibody["size"]
                f.type = ir.Type("bytes", "bytes", size=_e(s) if isinstance(s, str) else s)
            if "io" in ibody:
                f.ext["io"] = ibody["io"]
        st.fields.append(f)


# ------------------------------------------------------------------ writing

class _HexInt(int):
    """Enum keys must be written as ``0x01``; PyYAML would print decimal."""

    def __str__(self):
        return f"0x{int(self):02x}"


class _Dumper(yaml.SafeDumper):
    def increase_indent(self, flow=False, indentless=False):
        return super().increase_indent(flow, False)


_YAML_PLAIN = re.compile(r"[A-Za-z0-9_./][A-Za-z0-9_./ \-]*")


def _str_rep(dumper, data):
    if "\n" in data:
        return dumper.represent_scalar("tag:yaml.org,2002:str", data, style="|")
    if not _YAML_PLAIN.fullmatch(data):
        # expressions like `?("ASCII")` must stay a quoted scalar
        return dumper.represent_scalar("tag:yaml.org,2002:str", data, style="'")
    return dumper.represent_scalar("tag:yaml.org,2002:str", data)


_Dumper.add_representer(str, _str_rep)
_Dumper.add_representer(
    _HexInt, lambda d, v: d.represent_scalar("tag:yaml.org,2002:int", str(v)))


def _emit_expr(e):
    return expr.render(e, "ksy")


def _emit_type(t: ir.Type):
    if t.kind == "prim":
        return t.name
    if t.kind == "named":
        return t.name
    if t.kind == "bits":
        return f"b{t.width or 8}"
    if t.kind == "str":
        return "str"
    if t.kind == "bytes":
        return "bytes"
    if t.kind == "array":
        elem = t.elem
        while elem is not None and elem.kind == "array":
            elem = elem.elem
        if elem is None:
            return "bytes"
        return _emit_type(elem)
    if t.kind == "switch":
        d = {"switch-on": _emit_expr(t.on), "cases": {}}
        for k, ct in t.cases.items():
            key = k
            if isinstance(k, str):
                key = f"'{k}'"
            d["cases"][key] = _emit_type(ct)
        if t.default:
            d["default"] = _emit_type(t.default)
        return d
    raise Unsupported(f"cannot emit type {t.kind}")


def emit_ksy(sch: ir.Schema, doc: bool = True) -> str:
    meta: Dict[str, Any] = {"id": sch.id}
    if sch.title:
        meta["title"] = sch.title
    for k in ("file-extension", "license", "ks-version", "imports", "xref"):
        if sch.meta.get(k):
            meta[k] = sch.meta[k]
    meta.setdefault("ks-version", "0.11")
    meta["endian"] = sch.endian

    out: Dict[str, Any] = {"meta": meta}
    if doc and sch.doc:
        out["doc"] = sch.doc
    root = sch.struct(sch.root or "root")
    if root:
        out["seq"] = _emit_fields(root, sch)
    instances = {}
    for st in sch.types.values():
        for f in st.fields:
            if f.ext.get("instance"):
                pass
    if sch.enums:
        block = {}
        for n, e in sch.enums.items():
            if not e.entries:
                continue
            body = {"base": e.base or "u4"}
            for name_, val in e.entries.items():
                body[_HexInt(val)] = name_
            block[n] = body
        if block:
            out["enums"] = block
    types = {}
    for name, st in sch.types.items():
        if name == (sch.root or "root"):
            continue
        body: Dict[str, Any] = {}
        if st.doc:
            body["doc"] = st.doc
        body["seq"] = _emit_fields(st, sch)
        types[name] = body
    if types:
        out["types"] = types
    if any(f.ext.get("instance") for st in sch.types.values() for f in st.fields):
        inst = {}
        for st in sch.types.values():
            for f in st.fields:
                if not f.ext.get("instance"):
                    continue
                d = {}
                if f.doc:
                    d["doc"] = f.doc
                if f.value is not None:
                    d["value"] = _emit_expr(f.value)
                else:
                    if f.offset is not None:
                        d["pos"] = _emit_expr(f.offset)
                    if f.type is not None:
                        d["type"] = _emit_type(f.type)
                inst[f.name] = d
        if inst:
            out["instances"] = inst
    return yaml.dump(out, Dumper=_Dumper, sort_keys=False, width=1000, allow_unicode=True)


def _emit_fields(st: ir.Struct, sch: ir.Schema) -> List[Dict[str, Any]]:
    seq = []
    for f in st.fields:
        if f.ext.get("instance"):
            continue
        d: Dict[str, Any] = {}
        if f.name:
            d["id"] = f.name
        t = f.type
        if f.value is not None:
            d["value"] = _emit_expr(f.value)
        elif t is not None:
            if t.kind in ("bytes", "str"):
                d["type"] = "str" if t.kind == "str" else "bytes"
                size = t.size if t.size is not None else f.size
                if size is not None:
                    d["size"] = _emit_expr(size) if isinstance(size, tuple) else size
                if t.kind == "str":
                    if t.terminator is not None:
                        d["terminator"] = t.terminator
                    if t.encoding or f.encoding:
                        d["encoding"] = f.encoding or t.encoding
            elif t.kind == "array":
                elem, count = t.elem, t.count
                while elem is not None and elem.kind == "array":
                    inner = elem.count
                    if isinstance(count, tuple) and count[0] == "num" and isinstance(inner, tuple) and inner[0] == "num":
                        count = ("num", count[1] * inner[1])
                    elif count is None:
                        count = inner
                    else:
                        count = ("bin", "*", count, inner)
                    elem = elem.elem
                d["type"] = _emit_type(elem) if elem is not None else "bytes"
                if count is not None:
                    d["repeat"] = "expr"
                    d["repeat-expr"] = _emit_expr(count)
                if f.repeat is not None:
                    pass  # already expressed as repeat-expr above
            elif t.kind == "named" and t.name in sch.enums and not f.enum:
                base = sch.enums[t.name].base or "u4"
                d["type"] = _emit_type(ir.Type("prim", base))
                d["enum"] = t.name
            else:
                d["type"] = _emit_type(t)
                if f.size is not None and t.kind not in ("bytes", "str"):
                    d["size"] = _emit_expr(f.size) if isinstance(f.size, tuple) else f.size
        if f.repeat is not None:
            if f.repeat.count is not None:
                d["repeat"] = _emit_expr(f.repeat.count)
            elif f.repeat.until is not None:
                d["repeat"] = "until"
                d["until"] = _emit_expr(f.repeat.until)
            else:
                d["repeat"] = "eos"
        if f.if_ is not None:
            d["if"] = _emit_expr(f.if_)
        if f.enum:
            d["enum"] = f.enum
        if f.terminator is not None and (t is None or t.kind != "str"):
            d["terminator"] = f.terminator
        if f.process:
            d["process"] = f.process
        if f.doc:
            d["doc"] = f.doc.strip()
        if f.ext.get("contents"):
            d["contents"] = f.ext["contents"]
        seq.append(d)
    return seq
