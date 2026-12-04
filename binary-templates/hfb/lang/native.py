"""Readers for the *upstream* files of the tools, not for hfb's own output.

The nine generated dialects carry a descriptor (see ``hfb.desc``) so that what
hfb writes can be read back.  That is enough for round-tripping, but it says
nothing about the thousands of schemas that already exist in the wild in those
tools' own repositories.  This module closes that gap for the dialects whose
native files actually describe a layout:

* Wireshark C dissectors -- ``hf_register_info hf[]`` field tables
* Synalyze It! / Hexinator ``.grammar`` -- ``ufwb`` XML
* KDE Okteta ``.osd`` -- XML structures
* GNU poke ``.pk`` -- ``type X = struct {...}`` definitions
* Hex Editor Neo ``.h`` -- C-like declarations, read with the 010 reader
* Hex Fiend ``.tcl`` -- the template command vocabulary

Binary Ninja views, ReHex plugins and UltraEdit scripts are code, not schemas,
so there is nothing to read: they stay descriptor-only, which is why they are
counted as "no layout" rather than as failures.
"""

from __future__ import annotations

import re
from typing import Dict, List, Optional
from xml.etree import ElementTree as ET

from .. import expr, ir
from ..errors import ParseError

# --------------------------------------------------------------------- helpers

SIZES = {1: "u1", 2: "u2", 4: "u4", 8: "u8"}
SSIZES = {1: "s1", 2: "s2", 4: "s4", 8: "s8"}
FSIZES = {4: "f4", 8: "f8"}


def _prim(kind: str, endian: str = "le") -> ir.Type:
    return ir.Type("prim", kind, endian)


def _sized(n: int, signed: bool = False, endian: str = "le") -> Optional[ir.Type]:
    if signed:
        return _prim(SSIZES.get(n, "s1"), endian)
    if n in FSIZES:
        return _prim(FSIZES[n], endian)
    if n in (3, 5, 6, 7):
        return ir.Type("bytes", size=n)
    return _prim(SIZES.get(n, "u1"), endian)


def _expr(txt, sch=None):
    if txt is None:
        return None
    txt = str(txt).strip()
    if not txt:
        return None
    try:
        return expr.parse(txt)
    except Exception:
        if sch is not None:
            sch.warnings.append(f"expression kept verbatim: {txt[:60]}")
        return None


def _unique(names: List[str]) -> List[str]:
    seen: Dict[str, int] = {}
    out = []
    for n in names:
        if n not in seen:
            seen[n] = 1
            out.append(n)
        else:
            out.append(f"{n}_{seen[n]}")
            seen[n] += 1
    return out


def _clean(name: Optional[str], fallback: str) -> str:
    n = re.sub(r"[^0-9A-Za-z_]", "_", (name or "").strip())
    if not n or n[0].isdigit():
        n = f"_{n}" if n else fallback
    return n


def _finish(sch: ir.Schema, root: Optional[str]) -> ir.Schema:
    if root and root in sch.types:
        sch.root = root
    elif sch.types:
        sch.root = next(iter(sch.types))
    return sch


# ------------------------------------------------------- Wireshark C dissectors

# FT_* value types that carry bytes, with their width in bytes when fixed.
_FT_SIZES = {
    "FT_UINT8": 1, "FT_UINT16": 2, "FT_UINT24": 3, "FT_UINT32": 4, "FT_UINT64": 8,
    "FT_INT8": 1, "FT_INT16": 2, "FT_INT24": 3, "FT_INT32": 4, "FT_INT64": 8,
    "FT_FLOAT": 4, "FT_DOUBLE": 8, "FT_IEEE_11073_SFLOAT": 4,
    "FT_IEEE_11073_FLOAT": 4, "FT_UINT_BYTES": 1,
}
_FT_SIGNED = {"FT_INT8", "FT_INT16", "FT_INT24", "FT_INT32", "FT_INT64"}
_FT_STRINGS = {"FT_STRING", "FT_STRINGZ", "FT_UINT_STRING", "FT_STRINGZPAD",
               "FT_STRINGZTRUNC", "FT_ABSOLUTE_TIME", "FT_RELATIVE_TIME",
               "FT_SYSTEMID", "FT_FCWWN", "FT_AX25"}
_FT_BLOBS = {"FT_BYTES", "FT_ETHER", "FT_IPv4", "FT_IPv6", "FT_IPXNET", "FT_GUID",
             "FT_OID", "FT_EUI64", "FT_RELATIVE_TIME", "FT_BYTE", "FT_ID",
             "FT_VINES_ADDR"}

_HF_ENTRY = re.compile(
    r"\{\s*&hf_[A-Za-z0-9_]+,\s*\{\s*"
    r'"([^"]*)",\s*"([^"]*)",\s*'
    r"([A-Z][A-Z0-9_]*),\s*"          # FT_*
    r"([A-Z][A-Z0-9_]*(?:\s*\|\s*[A-Z][A-Z0-9_]*)*),\s*"   # BASE_*/SEP
    r"(?:(?:VALS|RVALS|TFS|CF_FUNC|VAL64_STRING|VALS64|VALS_EXT|TFS_EXT)\s*(?:\(&?([A-Za-z0-9_]+)\))?\s*,|NULL\s*,)"
    r"\s*([^,]+),",                     # bitmask or bit width
    re.S)


def parse_wireshark_c(text: str, source: str = "input") -> ir.Schema:
    """A dissector's registered field table, in registration order."""
    proto = re.search(r'proto_register_protocol\s*\(\s*"([^"]*)"\s*,\s*"([^"]*)"\s*,\s*"([^"]*)"',
                      text)
    title, short, filt = ("", "", "")
    if proto:
        title, short, filt = proto.group(1), proto.group(2), proto.group(3)
    sch = ir.Schema(id=_clean(filt or short, "wireshark_dissector"),
                    source_lang="wireshark")
    sch.title = title or short
    sch.meta["display-filter"] = filt

    fields: List[ir.Field] = []
    names: List[str] = []
    seen_ft: Dict[str, int] = {}
    spans = [m.start() for m in re.finditer(r"hf_register_info\s+\w+\s*\[\s*\]", text)]
    blocks = []
    for start in spans:
        end = text.find("};", start)
        blocks.append(text[start:end if end > 0 else len(text)])
    if not blocks:
        sch.warnings.append("no hf_register_info table found in this dissector")
        return _finish(sch, None)

    for block in blocks:
        for m in _HF_ENTRY.finditer(block):
            label, abbrev, ft, _base, _vals, mask = m.groups()
            ft = ft.strip()
            seen_ft[ft] = seen_ft.get(ft, 0) + 1
            if ft in ("FT_NONE", "FT_PROTOCOL", "FT_FRAMENUM"):
                continue
            name = abbrev.rsplit(".", 1)[-1] if abbrev else label
            names.append(_clean(name, f"field_{len(fields)}"))
            endian = "le"
            if ft in _FT_SIZES:
                n = _FT_SIZES[ft]
                typ = _sized(n, signed=ft in _FT_SIGNED, endian=endian)
                mwidth = re.fullmatch(r"\s*(0x[0-9A-Fa-f]+)\s*", mask or "")
                if mwidth and int(mwidth.group(1), 16) and n <= 8:
                    bits = int(mwidth.group(1), 16).bit_count()
                    if bits < n * 8:
                        typ = ir.Type("bits", width=bits)
            elif ft == "FT_BOOLEAN":
                mwidth = re.fullmatch(r"\s*(\d+)\s*", mask or "")
                width = int(mwidth.group(1)) if mwidth else 8
                typ = ir.Type("bits", width=min(width, 8))
            elif ft in _FT_STRINGS:
                typ = ir.Type("str", terminator=0, encoding="ascii")
            elif ft in _FT_BLOBS:
                typ = ir.Type("bytes", size=1)
            else:
                typ = ir.Type("bytes", size=1)
                sch.warnings.append(f"field {name}: unmapped Wireshark type {ft}")
            f = ir.Field(name=names[-1], type=typ)
            if label and label != name:
                f.doc = label
            fields.append(f)

    names = _unique(names)
    for f, n in zip(fields, names):
        f.name = n
    st = ir.Struct("root", fields)
    sch.add(st)
    sch.meta["field-types"] = seen_ft
    return _finish(sch, "root")


# ------------------------------------------------- Synalyze It! / Hexinator XML

_SYN_TYPES = {"integer": False, "float": True}


def parse_synalyze_xml(text: str, source: str = "input") -> ir.Schema:
    """A ``.grammar`` file: structures, numbers, binaries and strings."""
    try:
        root = ET.fromstring(text)
    except ET.ParseError as e:
        raise ParseError(f"synalyze: {e}")
    grammar = root.find(".//grammar")
    if grammar is None:
        grammar = root if root.tag == "grammar" else None
    if grammar is None:
        raise ParseError("synalyze: no <grammar> element")
    name = grammar.get("name") or "grammar"
    sch = ir.Schema(id=_clean(name.lower().replace(" file", ""), "grammar"),
                    source_lang="synalyze", title=name)
    g_endian = "be" if (grammar.get("endian") or "big").startswith("big") else "le"
    sch.endian = g_endian
    ext = grammar.get("fileextension")
    if ext:
        sch.meta["file-extension"] = [e.strip() for e in ext.split(",") if e.strip()]

    structures = grammar.iter("structure")
    by_id: Dict[str, str] = {}
    structs: List[ir.Struct] = []
    for el in structures:
        sid = el.get("id") or ""
        sname = _clean(el.get("name"), f"struct_{sid or len(structs)}")
        by_id[sid] = sname
    for el in grammar.iter("structure"):
        sid = el.get("id") or ""
        sname = by_id.get(sid) or _clean(el.get("name"), f"struct_{len(structs)}")
        endian = "be" if (el.get("endian") or "big").startswith("big") else "le"
        st = ir.Struct(sname, endian=endian)
        desc = el.find("description")
        if desc is not None and (desc.text or "").strip():
            st.doc = desc.text.strip()[:400]
        _syn_fields(el, st, sch, endian, by_id)
        structs.append(st)
    for st in structs:
        sch.add(st)
    sch.types = {st.name: st for st in structs}

    start = grammar.get("start") or ""
    root_name = by_id.get(start.split(":")[-1].strip())
    return _finish(sch, root_name)


def _syn_fields(el, st: ir.Struct, sch: ir.Schema, endian: str, by_id: Dict[str, str]):
    for ch in el:
        tag = ch.tag
        nm = _clean(ch.get("name"), f"field_{len(st.fields)}")
        repeat = ch.get("repeatmax")
        if tag == "structure":
            sid = ch.get("id") or ""
            target = by_id.get(sid) or _clean(ch.get("name"), "anon")
            f = ir.Field(name=nm, type=ir.Type("named", target, endian))
        elif tag == "structref":
            target = _clean(ch.get("structure"), "anon")
            f = ir.Field(name=nm, type=ir.Type("named", target, endian))
        elif tag == "number":
            kind = (ch.get("type") or "integer").lower()
            n = _int_or_none(ch.get("length") or 1)
            signed = (ch.get("signed") or "no") == "yes"
            if n is None:
                # a computed width: keep it as a byte field of that expression
                f = ir.Field(name=nm, type=ir.Type("bytes",
                                                   size=_expr(ch.get("length"), sch)))
            elif kind == "float":
                f = ir.Field(name=nm, type=_prim(FSIZES.get(n, "f4"), endian))
            else:
                f = ir.Field(name=nm, type=_sized(n, signed=signed, endian=endian))
        elif tag == "binary":
            length = ch.get("length")
            n = _int_or_none(length)
            f = ir.Field(name=nm, type=ir.Type(
                "bytes", size=n if n is not None else _expr(length, sch)))
        elif tag == "string":
            length = ch.get("length")
            if (ch.get("type") or "") == "terminated":
                f = ir.Field(name=nm, type=ir.Type("str", terminator=0))
            else:
                f = ir.Field(name=nm, type=ir.Type("str", size=_int_or_none(length)))
        elif tag in ("mask", "fixedvalues", "description", "offset", "scriptelement",
                     "script", "custom", "source", "scripts"):
            continue
        else:
            sch.warnings.append(f"synalyze: <{tag}> not modelled")
            continue
        if repeat:
            try:
                n = int(repeat)
            except ValueError:
                n = -1
            f.repeat = ir.Repeat(count=None if n < 0 else expr.parse(str(n)))
        st.fields.append(f)


def _int_or_none(v):
    if v is None:
        return None
    if isinstance(v, int):
        return v
    try:
        return int(str(v).strip(), 0)
    except (TypeError, ValueError):
        return None


# ------------------------------------------------------------------- Okteta XML

_OKTETA_PRIMS = {
    "UInt8": "u1", "UInt16": "u2", "UInt32": "u4", "UInt64": "u8",
    "Int8": "s1", "Int16": "s2", "Int32": "s4", "Int64": "s8",
    "Float32": "f4", "Float64": "f8", "Bool8": "bool", "Char": "u1",
    "ASCII": "u1",
}


def parse_okteta_osd(text: str, source: str = "input") -> ir.Schema:
    try:
        root = ET.fromstring(text)
    except ET.ParseError as e:
        raise ParseError(f"okteta: {e}")
    sch = ir.Schema(id=_clean((source.rsplit("/", 2)[-2] if "/" in source else "okteta"),
                              "okteta"), source_lang="okteta")
    for ed in root.iter("enumDef"):
        base = _OKTETA_PRIMS.get(ed.get("type") or "", "u1")
        entries = {}
        for e in ed.iter("entry"):
            try:
                entries[_clean(e.get("name"), "entry")] = int(e.get("value") or 0, 0)
            except ValueError:
                pass
        if entries:
            sch.enums[_clean(ed.get("name"), "enum")] = ir.Enum(
                _clean(ed.get("name"), "enum"), base, entries)
    structs: List[ir.Struct] = []
    for el in root.iter("struct"):
        name = _clean(el.get("name"), f"struct_{len(structs)}")
        st = ir.Struct(name)
        _okteta_fields(el, st, sch)
        structs.append(st)
    if not structs and root.tag == "data":
        # a bare definition: enum/array/primitive elements directly under <data>
        st = ir.Struct("root")
        _okteta_fields(root, st, sch)
        structs.append(st)
    for st in structs:
        sch.add(st)
    if not sch.types:
        raise ParseError("okteta: no structure elements")
    return _finish(sch, structs[0].name)


def _okteta_fields(el, st: ir.Struct, sch: ir.Schema):
    for ch in el:
        tag = ch.tag
        if tag == "primitive":
            prim = _OKTETA_PRIMS.get(ch.get("type") or "", None)
            if prim is None:
                sch.warnings.append(f"okteta: primitive type {ch.get('type')!r} unmapped")
                prim = "u1"
            st.fields.append(ir.Field(name=_clean(ch.get("name"), "field"),
                                      type=_prim(prim)))
        elif tag in ("array", "string"):
            inner = next((c for c in ch if c.tag in ("primitive", "struct", "enum",
                                                    "bitfield", "union")), None)
            if tag == "string":
                size = _int_or_none(ch.get("maxLength") or ch.get("length"))
                st.fields.append(ir.Field(name=_clean(ch.get("name"), "text"),
                                          type=ir.Type("str", size=size, terminator=0)))
                continue
            if inner is None:
                st.fields.append(ir.Field(name=_clean(ch.get("name"), "blob"),
                                          type=ir.Type("bytes", size=1)))
                continue
            tmp = ir.Struct("_tmp")
            _okteta_fields_one(inner, tmp, sch)
            elem = tmp.fields[0].type if tmp.fields else ir.Type("bytes", size=1)
            count = _int_or_none(ch.get("length"))
            st.fields.append(ir.Field(name=_clean(ch.get("name"), "items"),
                                      type=ir.Type("array", elem=elem,
                                                   count=_expr(count))))
        elif tag == "enum":
            st.fields.append(ir.Field(name=_clean(ch.get("name"), "field"),
                                      type=_prim("u1"), enum=ch.get("type")))
        elif tag == "bitfield":
            st.fields.append(ir.Field(name=_clean(ch.get("name"), "flags"),
                                      type=ir.Type("bits", width=8)))
        elif tag == "union":
            inner = next(iter(ch), None)
            if inner is not None:
                tmp = ir.Struct("_tmp")
                _okteta_fields_one(inner, tmp, sch)
                if tmp.fields:
                    st.fields.append(ir.Field(name=_clean(ch.get("name"), "union"),
                                              type=tmp.fields[0].type))
        elif tag in ("pointer", "enumDef", "flags"):
            continue
        elif tag == "struct":
            tmp = ir.Struct("_tmp")
            _okteta_fields(ch, tmp, sch)
            st.fields.append(ir.Field(name=_clean(ch.get("name"), "nested"),
                                      type=ir.Type("named", ch.get("name") or "")))


def _okteta_fields_one(el, st: ir.Struct, sch: ir.Schema):
    fake = ET.Element("x")
    fake.append(el)
    _okteta_fields(fake, st, sch)


# ------------------------------------------------------------------- GNU poke

_POKE_PRIMS = {"uint8": "u1", "uint16": "u2", "uint32": "u4", "uint64": "u8",
               "int8": "s1", "int16": "s2", "int32": "s4", "int64": "s8",
               "char": "u1", "byte": "u1"}
_POKE_TYPE = re.compile(r"\btype\s+([A-Za-z_][A-Za-z0-9_]*)\s*=")


def parse_poke(text: str, source: str = "input") -> ir.Schema:
    """``type X = struct { uint32 a; ... };`` definitions from a pickle."""
    stem = source.rsplit("/", 1)[-1].rsplit(".", 1)[0]
    sch = ir.Schema(id=_clean(stem, "poke"), source_lang="poke")
    structs: List[ir.Struct] = []
    for m in _POKE_TYPE.finditer(text):
        name = m.group(1)
        body_start = text.find("{", m.end())
        semi = text.find(";", m.end())
        if body_start < 0 or (0 <= semi < body_start):
            continue
        body, _ = _brace_body(text, body_start)
        if body is None:
            continue
        st = ir.Struct(_clean(name, "poke_type"))
        _poke_fields(body, st, sch)
        structs.append(st)
    for st in structs:
        sch.add(st)
    if not structs:
        sch.warnings.append("this pickle defines functions only, no types")
        return sch
    return _finish(sch, structs[0].name)


def _brace_body(text: str, i: int):
    depth, start = 0, i
    while i < len(text):
        c = text[i]
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return text[start + 1:i], i + 1
        i += 1
    return None, i


def _poke_fields(body: str, st: ir.Struct, sch: ir.Schema):
    for decl in _split_top(body):
        d = decl.strip()
        if not d or d.startswith(("fun ", "method ", "defvar ", "defun ")):
            continue
        m = re.match(r"(.+?)\s*\b([A-Za-z_][A-Za-z0-9_]*)\s*$", d, re.S)
        if not m:
            continue
        typ_txt, fname = m.group(1).strip(), m.group(2)
        typ = _poke_type(typ_txt, sch)
        if typ is None:
            continue
        st.fields.append(ir.Field(name=_clean(fname, "field"), type=typ))


def _poke_type(txt: str, sch: ir.Schema) -> Optional[ir.Type]:
    t = txt.replace(" ", "")
    if t.startswith("offset<"):
        return _prim("u4")
    m = re.fullmatch(r"(u?int)<(\d+)>", t)
    if m:
        n = int(m.group(2)) // 8
        return _sized(n, signed=m.group(1) == "int")
    if t == "string":
        return ir.Type("str", terminator=0)
    if t.startswith("("):
        return None
    arr = re.fullmatch(r"(.+)\[(\d*)\]", t)
    if arr:
        base = _poke_type(arr.group(1), sch)
        if base is None:
            return None
        count = int(arr.group(2)) if arr.group(2) else None
        return ir.Type("array", elem=base, count=_expr(count))
    if re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", t):
        return ir.Type("named", t)
    return _prim("u1")


def _split_top(body: str) -> List[str]:
    """Split on ';' at brace/paren depth 0."""
    out, depth, cur = [], 0, []
    for c in body:
        if c in "({[":
            depth += 1
        elif c in ")}]":
            depth -= 1
        if c == ";" and depth <= 0:
            out.append("".join(cur))
            cur = []
        else:
            cur.append(c)
    if "".join(cur).strip():
        out.append("".join(cur))
    return out


# ------------------------------------------------------------ Hex Editor Neo

_NEO_DEFINE = re.compile(r"^\s*#\s*define\s+([A-Za-z_][A-Za-z0-9_]*)\s+\(?\s*'(.{1,4})'\s*\)?",
                         re.M)
_NEO_FOURCC = re.compile(r"'([ -~]{4})'")


def parse_hexneo(text: str, source: str = "input") -> ir.Schema:
    """Hex Editor Neo's C-like declaration files, via the 010 reader."""
    from . import bt

    clean = re.sub(r"^\s*#\s*(include|pragma|import)\b.*$", "", text, flags=re.M)
    defines = {}
    for m in _NEO_DEFINE.finditer(clean):
        raw = m.group(2)
        defines[m.group(1)] = int.from_bytes(raw.encode("latin-1", "replace")[:4]
                                             .ljust(4, b"\0"), "big" if True else "little")
    # four-character constants are written 'vids' and only ever compared
    clean = _NEO_FOURCC.sub(lambda m: hex(int.from_bytes(m.group(1).encode("latin-1"),
                                                          "big")), clean)
    for k, v in defines.items():
        clean = re.sub(rf"\b{re.escape(k)}\b", hex(v), clean)
    clean = re.sub(r"^\s*#\s*define\b.*$", "", clean, flags=re.M)
    clean = re.sub(r"\benum\s+([A-Za-z_][A-Za-z0-9_]*)\s*:\s*[A-Za-z_][A-Za-z0-9_]*",
                   r"enum \1", clean)
    sch = bt.parse_bt(clean, source)
    sch.source_lang = "hexneo"
    sch.id = _clean(source.rsplit("/", 1)[-1].rsplit(".", 1)[0], sch.id)
    for st in sch.types.values():
        st.endian = "le"
    sch.endian = "le"
    return sch


# -------------------------------------------------------------- Hex Fiend Tcl

_TCL_READERS = {
    "uint8": ("u1", 1), "uint16": ("u2", 2), "uint32": ("u4", 4), "uint64": ("u8", 8),
    "int8": ("s1", 1), "int16": ("s2", 2), "int32": ("s4", 4), "int64": ("s8", 8),
    "float": ("f4", 4), "double": ("f8", 8), "binary": ("u1", 1),
}
# `uint16 "Name"`, `ascii 100 Name`, `scan [ascii 12] %o size`, `hex 10 "x"`
_TCL_READ = re.compile(
    r"\b(uint8|uint16|uint32|uint64|int8|int16|int32|int64|float|double|binary|"
    r"ascii|hex|bytes|bitfield)\b"
    r"(?:\s+(\$?[A-Za-z_][\w.]*|\d+))?"
    r"(?:\s+(\"[^\"]*\"|[A-Za-z_][\w]*))?")


def parse_hexfiend(text: str, source: str = "input") -> ir.Schema:
    """Hex Fiend templates: read commands, ``section`` blocks, ``while``, ``if``."""
    stem = source.rsplit("/", 1)[-1].rsplit(".", 1)[0]
    sch = ir.Schema(id=_clean(stem, "hexfiend"), source_lang="hexfiend")
    endian = "be" if re.search(r"^\s*big_endian\b", text, re.M) else "le"
    sch.endian = endian
    m = re.search(r'\brequires\s+\d+\s+"[^"]*"\s*;?\s*#?\s*(.+)$', text, re.M)
    if m and m.group(1).strip():
        sch.title = m.group(1).strip()[:120]
    root = ir.Struct("root", endian=endian)
    _tcl_seq(text, 0, root, sch, endian)
    # `proc name {} { ... }` bodies hold layout too; keep the ones that are called
    for m in re.finditer(r"\bproc\s+([A-Za-z_][\w]*)", text):
        pname = m.group(1)
        eol = text.find("\n", m.end())
        brace = text.rfind("{", m.end(), eol if eol > 0 else len(text))
        if brace < 0:
            continue
        body, _ = _tcl_brace(text, brace)
        if not body or len(re.findall(rf"\b{re.escape(pname)}\b", text)) < 2:
            continue
        sub = ir.Struct(_clean(pname, "proc"), endian=endian)
        _tcl_seq(body, 0, sub, sch, endian)
        if not sub.fields:
            continue
        sch.types.setdefault(sub.name, sub)
        if not any(f.type and f.type.name == sub.name for f in root.fields):
            root.fields.append(ir.Field(name=sub.name,
                                        type=ir.Type("named", sub.name)))
    sch.add(root)
    if not root.fields:
        sch.warnings.append("this template only disassembles; it declares no layout")
    return _finish(sch, "root")


def _strip_comment(line: str) -> str:
    out, q = [], False
    i = 0
    while i < len(line):
        c = line[i]
        if c == '"':
            q = not q
        elif c == "#" and not q:
            break
        out.append(c)
        i += 1
    return "".join(out)


def _tcl_seq(text: str, i: int, st: ir.Struct, sch: ir.Schema, endian: str) -> int:
    """Parse statements until the '}' that closes the current block."""
    while i < len(text):
        j = text.find("\n", i)
        if j < 0:
            j = len(text)
        line = _strip_comment(text[i:j]).strip()
        i = j + 1
        if not line:
            continue
        if line.startswith("}"):
            return i
        # `section "name" {` -> a nested struct field
        sec = re.match(r'section\s+(?:"([^"]*)"|(\w+))\s*\{', line)
        if sec:
            name = _clean(sec.group(1) or sec.group(2), "section")
            sub = ir.Struct(name, endian=endian)
            i = _tcl_seq(text, i, sub, sch, endian)
            sch.types.setdefault(name, sub)
            st.fields.append(ir.Field(name=name, type=ir.Type("named", name)))
            continue
        # `while {![end]} {` -> repeat to end of stream
        if re.search(r"while\s*\{\s*!\[end\]\s*\}\s*\{", line):
            tmp = ir.Struct("_tmp", endian=endian)
            i = _tcl_seq(text, i, tmp, sch, endian)
            for f in tmp.fields:
                f.repeat = ir.Repeat(count=None)
                st.fields.append(f)
            continue
        # `if {cond} {` / `elseif {cond} {` / `else {`
        blk = re.search(r"\b(if|elseif)\s*\{(.+?)\}\s*\{", line)
        if blk:
            cond = _tcl_cond(blk.group(2), sch)
            tmp = ir.Struct("_tmp", endian=endian)
            i = _tcl_seq(text, i, tmp, sch, endian)
            for f in tmp.fields:
                f.if_ = cond
                st.fields.append(f)
            continue
        if re.match(r"\belse\s*\{", line):
            tmp = ir.Struct("_tmp", endian=endian)
            i = _tcl_seq(text, i, tmp, sch, endian)
            for f in tmp.fields:
                st.fields.append(f)
            continue
        if re.match(r"\bproc\s", line):
            if line.rstrip().endswith("{"):
                _, i = _tcl_brace(text, text.rfind("{", 0, i))
            continue
        if re.match(r"\b(endif|endwhile|endsection|endsection)\b", line):
            continue
        m = _TCL_READ.search(line)
        if not m:
            continue
        cmd = m.group(1)
        size_tok = (m.group(2) or "").lstrip("$")
        label = (m.group(3) or "").strip('"')
        if cmd in ("ascii", "hex", "bytes", "bitfield"):
            size = _int_or_none(size_tok)
            name = _clean(label or size_tok or cmd, f"field_{len(st.fields)}")
            if cmd == "ascii":
                typ = ir.Type("str", size=size, terminator=0)
            elif cmd == "bitfield":
                n = _int_or_none(size_tok) or 1
                typ = ir.Type("bits", width=max(1, n * 8))
            else:
                typ = ir.Type("bytes", size=size)
            st.fields.append(ir.Field(name=name, type=typ))
            continue
        prim, width = _TCL_READERS[cmd]
        name = _clean(label, f"{prim}_{len(st.fields)}")
        st.fields.append(ir.Field(name=name, type=_prim(prim, endian)))
    return i


def _tcl_cond(txt: str, sch: ir.Schema):
    """`$var == "TAG"`, `$var >= 4`, `![end]` -> an IR expression."""
    t = txt.strip()
    t = re.sub(r"^\{?(.*?)\}?$", r"\1", t).strip()
    m = re.match(r'\$([A-Za-z_][\w]*)\s*(==|!=|>=|<=|>|<)\s*(.+)$', t)
    if m:
        var, op, val = m.group(1), m.group(2), m.group(3).strip()
        if not re.fullmatch(r'"[^"]*"|-?\d+|0x[0-9A-Fa-f]+', val):
            return None
        return _expr(f"{var} {op} {val}", sch)
    return None


def _tcl_brace(text: str, i: int):
    depth = 0
    start = i
    while i < len(text):
        c = text[i]
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return text[start + 1:i], i + 1
        elif c == '"':
            j = i + 1
            while j < len(text) and text[j] != '"':
                j += 2 if text[j] == "\\" else 1
            i = j
        i += 1
    return None, i
