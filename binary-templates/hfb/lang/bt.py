"""010 Editor Binary Template (.bt) front- and back-end.

.bt files are C with a parsing runtime bolted on: declarations look like
``uint32 width <format=hex>;``, structures are ``typedef struct {...} NAME;``
and behaviour lives in imperative code (``BigEndian()``, ``FTell()``,
``for`` loops).  We take the declarative part and record the imperative part as
a warning so the conversion report can be honest about what was dropped.
"""

from __future__ import annotations

import json
import re
from typing import List, Optional

from .. import expr, ir
from ..errors import ParseError

TYPES = {
    "uint8": "u1", "uint16": "u2", "uint32": "u4", "uint64": "u8",
    "int8": "s1", "int16": "s2", "int32": "s4", "int64": "s8",
    "BYTE": "u1", "UBYTE": "u1", "CHAR": "u1", "UCHAR": "u1",
    "WORD": "u2", "USHORT": "u2", "DWORD": "u4", "UINT": "u4",
    "QWORD": "u8", "ULONG": "u4", "ULONGLONG": "u8", "LONG": "s4",
    "int": "s4", "unsigned": "u4", "float": "f4", "double": "f8",
    "hfloat": "f4", "BOOL": "u1", "bool": "u1",
}

TOK = re.compile(r"""
    (?P<ws>\s+)
  | (?P<lc>//[^\n]*)
  | (?P<bc>/\*.*?\*/)
  | (?P<pp>\#[^\n]*)
  | (?P<str>"(?:[^"\\]|\\.)*")
  | (?P<chr>'(?:[^'\\]|\\.)*')
  | (?P<num>0[xX][0-9a-fA-F]+|\d+\.\d+|\d+)
  | (?P<id>[A-Za-z_][A-Za-z0-9_]*)
  | (?P<op><<|>>|<=|>=|==|!=|&&|\|\||::|[-+*/%&|^~!<>?:()\[\]{},;.=])
""", re.VERBOSE | re.DOTALL)


def tokenize(text):
    toks, i = [], 0
    while i < len(text):
        m = TOK.match(text, i)
        if not m:
            i += 1
            continue
        i = m.end()
        if m.lastgroup in ("ws", "lc", "bc"):
            continue
        toks.append((m.lastgroup, m.group()))
    toks.append(("eof", ""))
    return toks


class P:
    def __init__(self, toks):
        self.t = toks
        self.i = 0

    def peek(self, k=0):
        return self.t[min(self.i + k, len(self.t) - 1)]

    def next(self):
        t = self.t[self.i]
        self.i += 1
        return t

    def at(self, v):
        return self.t[self.i][1] == v

    def eat(self, v):
        if self.at(v):
            self.i += 1
            return True
        return False

    def expect(self, v):
        if not self.eat(v):
            raise ParseError(f"expected {v!r}, got {self.peek()[1]!r}")

    def ident(self):
        k, v = self.next()
        if k != "id":
            raise ParseError(f"expected identifier, got {v!r}")
        return v


def parse_bt(text: str, source: str = "input.bt") -> ir.Schema:
    sid = source.rsplit("/", 1)[-1].replace(".bt", "")
    sch = ir.Schema(id=sid, source_lang="bt", root="root", endian="le")
    sch.types["root"] = ir.Struct("root")
    p = P(tokenize(text))

    # header comment metadata (File Mask / ID Bytes / Purpose)
    m = re.search(r"File Mask:\s*([^\n]*)", text)
    if m:
        sch.meta["file-mask"] = m.group(1).strip()
    m = re.search(r"ID Bytes:\s*([^\n]*)", text)
    if m:
        sch.meta["id-bytes"] = m.group(1).strip()
    m = re.search(r"Purpose:\s*([^\n]*)", text)
    if m:
        sch.title = m.group(1).strip()

    while p.peek()[0] != "eof":
        k, v = p.peek()
        if k == "pp":
            p.next()
            continue
        try:
            _top(p, sch)
        except ParseError as e:
            sch.warnings.append(str(e))
            _recover(p)
    return sch


def _recover(p: P):
    depth = 0
    while p.peek()[0] != "eof":
        if p.at("{"):
            depth += 1
        elif p.at("}"):
            if depth == 0:
                p.next()
                return
            depth -= 1
        elif p.at(";") and depth == 0:
            p.next()
            return
        p.next()


def _skip_function(p: P):
    """`type name(args) { body }` -- 010 functions have no IR equivalent."""
    while p.peek()[0] != "eof" and not p.at("(") and not p.at(";"):
        p.next()
    if p.at(";"):
        p.next()
        return
    depth = 0
    while p.peek()[0] != "eof":
        if p.at("("):
            depth += 1
        elif p.at(")"):
            depth -= 1
            if depth == 0:
                p.next()
                break
        p.next()
    if p.at("{"):
        _skip_block(p)
    elif p.at(";"):
        p.next()


def _skip_block(p: P):
    while p.peek()[0] != "eof" and not p.at("{"):
        p.next()
    depth = 0
    while p.peek()[0] != "eof":
        if p.at("{"):
            depth += 1
        elif p.at("}"):
            depth -= 1
            if depth == 0:
                p.next()
                p.eat(";")
                return
        p.next()


def _top(p: P, sch: ir.Schema):
    if p.at("BigEndian"):
        p.next()
        _call_args(p)
        sch.endian = "be"
        return
    if p.at("LittleEndian"):
        p.next()
        _call_args(p)
        sch.endian = "le"
        return
    if p.at("typedef"):
        p.next()
        _typedef(p, sch)
        return
    if p.at("struct") or p.at("union"):
        _anon_or_named_struct(p, sch)
        return
    if p.at("enum"):
        _enum(p, sch, None)
        return
    if p.at("void") or p.at("fn"):
        _skip_function(p)
        return
    if p.at("while"):
        _while(p, sch, sch.types["root"])
        return
    if p.at("if"):
        _cond(p, sch, sch.types["root"])
        return
    if p.at("for") or p.at("switch"):
        sch.warnings.append("top-level control flow skipped")
        _skip_block(p)
        return
    if p.peek()[0] == "id" and p.peek(1)[0] == "id" and p.peek(2)[1] == "(":
        _skip_function(p)
        return
    if p.peek()[0] == "id" and p.peek(1)[1] in ("=", ".", "(", "["):
        _recover(p)
        return
    f = _decl(p, sch)
    if f:
        sch.types["root"].fields.append(f)


def _call_args(p: P):
    p.expect("(")
    depth = 1
    while p.peek()[0] != "eof" and depth:
        t = p.next()
        if t[1] == "(":
            depth += 1
        elif t[1] == ")":
            depth -= 1
    p.eat(";")


def _typedef(p: P, sch: ir.Schema):
    if p.at("struct") or p.at("union"):
        p.next()
        name = None
        if p.peek()[0] == "id":
            name = p.ident()
        body = _collect_struct_body(p)
        # 010 allows the name either before the body (`typedef struct FOO {...};`)
        # or after it in C style (`typedef struct {...} FOO;`).
        alias = (name if p.at(";") else p.ident())
        p.eat(";")
        st = _parse_body(body, sch, alias, name)
        sch.types[alias] = st
        return
    if p.at("enum"):
        _enum(p, sch, None)
        return
    # typedef <type> ALIAS;
    t = p.ident()
    alias = p.ident()
    p.eat(";")
    if t in TYPES:
        pass  # alias of a primitive: record so later fields resolve
        sch.meta.setdefault("aliases", {})[alias] = TYPES[t]


def _enum(p: P, sch: ir.Schema, _ignored):
    p.expect("enum")
    base = "u1"
    if p.eat("<"):
        bt = p.ident()
        base = TYPES.get(bt, "u1")
        p.expect(">")
    name = p.ident() if p.peek()[1] != "{" else ""
    body = _collect_struct_body(p)
    alias = name
    if p.peek()[0] == "id":
        alias = p.ident()
    if not alias:
        alias = "enum_%d" % (len(sch.enums) + 1)
    p.eat(";")
    entries, cur = {}, 0
    for m in re.finditer(r"([A-Za-z_][A-Za-z0-9_]*)\s*(?:=\s*([^,]+?))?\s*(?:,|$)", body):
        k, v = m.group(1), m.group(2)
        if v:
            try:
                e = expr.parse(v)
                if e and e[0] == "num":
                    cur = e[1]
            except Exception:
                pass
        entries[k] = int(cur)
        cur += 1
    sch.enums[alias] = ir.Enum(alias, base, entries)
    if name and name != alias:
        sch.enums[name] = sch.enums[alias]


def _collect_struct_body(p: P) -> str:
    p.expect("{")
    depth, out = 1, []
    while p.peek()[0] != "eof" and depth:
        t = p.next()
        if t[1] == "{":
            depth += 1
        elif t[1] == "}":
            depth -= 1
            if depth == 0:
                break
        out.append(t[1])
    return " ".join(out)


def _anon_or_named_struct(p: P, sch: ir.Schema, parent: ir.Struct = None):
    p.next()  # struct/union
    name = None
    if p.peek()[0] == "id" and not p.at("{"):
        name = p.ident()
    body = _collect_struct_body(p)
    if name is None:
        name = f"anon_{len(sch.types)}"
    st = _parse_body(body, sch, name, name)
    sch.types[name] = st
    if p.peek()[0] == "id":
        var = p.ident()
        _attrs(p)
        p.eat(";")
        (parent or sch.types["root"]).fields.append(ir.Field(name=var, type=ir.Type("named", name)))
        if p.at("["):
            pass
        return
    p.eat(";")


def _parse_body(body: str, sch: ir.Schema, name: str, _orig=None) -> ir.Struct:
    st = sch.types.get(name) or ir.Struct(name)
    sub = P(tokenize(body))
    while sub.peek()[0] != "eof":
        if sub.at("else"):
            # a body captured mid-chain: `else if (...)` continues the previous test
            sub.next()
            if sub.at("if"):
                _cond(sub, sch, st)
            elif sub.at("{"):
                _collect_struct_body(sub)
            continue
        if sub.at("if"):
            _cond(sub, sch, st)
            continue
        if sub.at("while"):
            _while(sub, sch, st)
            continue
        if sub.at("for") or sub.at("switch"):
            sch.warnings.append(f"{name}: loop skipped")
            _skip_block(sub)
            continue
        if sub.at("struct") or sub.at("union"):
            # nested/anonymous struct declaration: becomes a named field
            _anon_or_named_struct(sub, sch, parent=st)
            continue
        if sub.at(";"):
            sub.next()
            continue
        if sub.peek()[0] == "id" and sub.peek(1)[1] in ("=", ".", "(", "["):
            _recover(sub)
            continue
        try:
            f = _decl(sub, sch)
            if isinstance(f, ir.Field):
                st.fields.append(f)
            elif isinstance(f, list):
                for x in f:
                    if isinstance(x, ir.Field):
                        st.fields.append(x)
                    elif isinstance(x, list):
                        st.fields.extend(y for y in x if isinstance(y, ir.Field))
        except ParseError as e:
            sch.warnings.append(f"{name}: {e}")
            _recover(sub)
    st.fields = [f for f in st.fields if isinstance(f, ir.Field)]
    return st


def _while(p: P, sch, st):
    p.expect("while")
    p.expect("(")
    depth, out = 1, []
    while p.peek()[0] != "eof" and depth:
        t = p.next()
        if t[1] == "(":
            depth += 1
        elif t[1] == ")":
            depth -= 1
            if depth == 0:
                break
        out.append(t[1])
    if not p.at("{"):
        # `while (...) BYTE Pad;` -- single statement, repeated until EOF
        try:
            f = _decl(p, sch)
        except ParseError as e:
            sch.warnings.append(f"{st.name}: {e}")
            _recover(p)
            return
        for one in (f if isinstance(f, list) else ([f] if f else [])):
            if isinstance(one, ir.Field):
                one.repeat = ir.Repeat(count=None)
                st.fields.append(one)
        return
    body = _collect_struct_body(p)
    inner = ir.Struct(f"{st.name}_w{len(st.fields)}")
    sch.types[inner.name] = inner
    _parse_body(body, sch, inner.name)
    inner = sch.types[inner.name]
    if len(inner.fields) == 1:
        f = inner.fields[0]
        f.repeat = ir.Repeat(count=None)
        st.fields.append(f)
    else:
        sch.types[inner.name] = inner
        st.fields.append(ir.Field(name=None, type=ir.Type("named", inner.name),
                                  repeat=ir.Repeat(count=None)))


def _cond(p: P, sch, st):
    p.expect("if")
    p.expect("(")
    cond, depth, out = None, 1, []
    while p.peek()[0] != "eof" and depth:
        t = p.next()
        if t[1] == "(":
            depth += 1
        elif t[1] == ")":
            depth -= 1
            if depth == 0:
                break
        out.append(t[1])
    try:
        cond = expr.parse(" ".join(out).replace("this.", ""))
    except Exception:
        cond = None
    inner = ir.Struct(f"{st.name}_c{len(st.fields)}")
    sch.types[inner.name] = inner
    if p.at("{"):
        body = _collect_struct_body(p)
        _parse_body(body, sch, inner.name)
        inner = sch.types[inner.name]
    else:
        # `if (cond) uint32 x;` -- single-statement form
        try:
            one = _decl(p, sch)
        except Exception:
            _recover(p)
            one = None
        for x in (one if isinstance(one, list) else ([one] if one else [])):
            if isinstance(x, ir.Field):
                inner.fields.append(x)
    if p.at("else"):
        p.next()
        if p.at("if"):
            _cond(p, sch, st)
            return
        p.eat("{")
        _skip_block(p)
    if len(inner.fields) == 1:
        f = inner.fields[0]
        f.if_ = cond
        st.fields.append(f)
    else:
        sch.types[inner.name] = inner
        st.fields.append(ir.Field(name=None, type=ir.Type("named", inner.name), if_=cond))


def _attrs(p: P) -> dict:
    out = {}
    if p.at("<"):
        p.next()
        depth = 1
        buf = []
        while p.peek()[0] != "eof" and depth:
            t = p.next()
            if t[1] == "<":
                depth += 1
            elif t[1] == ">":
                depth -= 1
                if depth == 0:
                    break
            buf.append(t[1])
        for part in " ".join(buf).split(","):
            if "=" in part:
                k, v = part.split("=", 1)
                v = v.strip()
                if len(v) > 1 and v[0] == '"' and v[-1] == '"':
                    v = v[1:-1].replace('\\"', '"').replace("\\\\", "\\")
                out[k.strip()] = v
    return out


def _decl(p: P, sch: ir.Schema):
    # optional qualifiers
    while p.peek()[0] == "id" and p.peek()[1] in ("local", "const", "static", "register"):
        p.next()
        return None
    tname = p.ident()
    is_struct = False
    if tname == "unsigned":
        if p.peek()[0] == "id" and p.peek()[1] in ("int", "short", "char", "long"):
            tname = p.ident()
        tname = "uint32" if tname in ("int", "unsigned") else tname
    if tname == "struct" or tname == "union":
        tname = p.ident()
        is_struct = True
    name = p.ident()
    dims = []
    while p.eat("["):
        d = []
        while p.peek()[0] != "eof" and not p.at("]"):
            d.append(p.next()[1])
        p.expect("]")
        dims.append(" ".join(d))
    bits = None
    if p.eat(":"):
        b = []
        while p.peek()[0] != "eof" and not p.at(";"):
            b.append(p.next()[1])
        bits = " ".join(b)
    attrs = _attrs(p)
    if p.at(","):
        out = []
        p.eat(",")
        while True:
            nm = p.ident()
            out.append(_mk_field(nm, tname, dims, attrs, sch, is_struct))
            if not p.eat(","):
                break
        p.eat(";")
        return out
    p.eat(";")
    if bits:
        return ir.Field(name=name, type=ir.Type("bits", "bits", width=1, raw=bits), ext={"bit": True})
    return _mk_field(name, tname, dims, attrs, sch, is_struct)


def _mk_field(name, tname, dims, attrs, sch, is_struct=False) -> ir.Field:
    doc = attrs.get("comment")
    ftype = _resolve(tname, sch, is_struct)
    if dims:
        first = dims[0]
        n = None
        try:
            n = expr.parse(first.replace("this.", ""))
        except Exception:
            n = None
        if tname == "char" and len(dims) == 1:
            f = ir.Field(name=name, type=ir.Type("str", "str", size=n, encoding="ascii"), doc=doc)
        elif ftype.is_prim() and ftype.name == "u1" and n is not None and n[0] == "num":
            f = ir.Field(name=name, type=ir.Type("bytes", "bytes", size=n), doc=doc)
        else:
            f = ir.Field(name=name, type=ir.Type("array", "array", elem=ftype, count=n), doc=doc)
        if len(dims) > 1:
            f.ext["dims"] = dims
    else:
        f = ir.Field(name=name, type=ftype, doc=doc)
    f.ext.update(attrs)
    return f


def _resolve(tname: str, sch: ir.Schema, is_struct=False) -> ir.Type:
    if tname in TYPES:
        return ir.Type("prim", TYPES[tname])
    if tname in ("char", "CHAR", "uchar", "UCHAR", "byte", "BYTE"):
        return ir.Type("prim", "u1")
    if tname in ("wchar_t", "WCHAR"):
        return ir.Type("prim", "u2")
    aliases = sch.meta.get("aliases", {})
    if tname in aliases:
        return ir.Type("prim", aliases[tname])
    if tname in ("time_t",):
        return ir.Type("prim", "u4")
    if tname in ("DOSDATE", "DOSTIME"):
        return ir.Type("prim", "u2")
    return ir.Type("named", tname)


# ------------------------------------------------------------------ writing

BT_PRIM = {"u1": "uint8", "u2": "uint16", "u4": "uint32", "u8": "uint64",
           "s1": "int8", "s2": "int16", "s4": "int32", "s8": "int64",
           "f4": "float", "f8": "double", "bool": "uint8"}


def _bt_expr(e):
    return expr.render(e, "c") if e is not None else "0"


def emit_bt(sch: ir.Schema) -> str:
    out = ["// generated by hfb (Hex Format Bridge)",
           f'// source: {sch.id}',
           "BigEndian();" if sch.endian == "be" else "LittleEndian();", ""]
    if sch.title:
        out.insert(1, f"// {sch.title}")
    for name, e in sch.enums.items():
        base = BT_PRIM.get(e.base, "uint8")
        out.append(f"typedef enum <{base}> {name} {{")
        for i, (k, v) in enumerate(e.entries.items()):
            if isinstance(v, int) and not isinstance(v, bool):
                out.append(f"    {k} = {v:#x}," if v > 9 else f"    {k} = {v},")
            else:
                # 010 enums are integer-only: keep the symbolic name as a comment
                out.append(f'    {k} = {i}, // {v!r}')
        out.append(f"}} {name};\n")
    order = [n for n in sch.types if n not in ("root", "__root__")]
    for name in order:
        st = sch.types[name]
        out.append(f"typedef struct {{")
        for f in st.fields:
            out.extend(_bt_indent(_bt_field(f), "    "))
        out.append(f"}} {name};\n")
    root = sch.types.get("root") or sch.types.get("__root__")
    if root:
        for f in root.fields:
            out.extend(_bt_indent(_bt_field(f), ""))
    return "\n".join(out) + "\n"


def _bt_case(k) -> str:
    if isinstance(k, str):
        return json.dumps(k)
    if isinstance(k, bool):
        return "true" if k else "false"
    return str(k)


def _bt_switch(f: ir.Field, t: ir.Type) -> str:
    """010 has no switch type either: one guarded block per case."""
    on = _bt_expr(t.on)
    guard = f"({_bt_expr(f.if_)}) && " if f.if_ is not None else ""
    blocks = []
    for k, ct in (t.cases or {}).items():
        sub = ir.Field(name=f.name, type=ct, doc=f.doc)
        blocks.append(f"if ({guard}{on} == {_bt_case(k)}) {{\n    {_bt_field(sub)}\n}}")
    neg = " && ".join(f"{on} != {_bt_case(k)}" for k in (t.cases or {})) or "true"
    if t.default is not None:
        sub = ir.Field(name=f.name, type=t.default, doc=f.doc)
        blocks.append(f"if ({guard}{neg}) {{\n    {_bt_field(sub)}\n}}")
    elif f.size is not None:
        raw = ir.Field(name=f"_{f.name or 'raw'}_rest", doc="remaining bytes of the sized switch", size=f.size)
        blocks.append(f"if ({guard}{neg}) {{\n    {_bt_field(raw)}\n}}")
    return "\n".join(blocks)


def _bt_indent(text: str, pad: str) -> list:
    return [pad + line if line.strip() else line for line in text.split("\n")]


def _bt_field(f: ir.Field) -> str:
    t = f.type
    if t is None:
        return f"uint8 {f.name or 'x'}[{_bt_expr(f.size)}];"
    if f.value is not None:
        return f"// computed: {f.name} = {expr.render(f.value, 'c')}"
    if t.kind == "array":
        if t.elem is None:
            s = f"uint8 {f.name or 'x'}[{_bt_expr(t.count if t.count is not None else f.size)}]"
        else:
            s = f"{BT_PRIM.get(t.elem.name, t.elem.name) if t.elem.kind == 'prim' else t.elem.name} {f.name or 'x'}[{_bt_expr(t.count)}]"
    elif t.kind == "str":
        s = f"char {f.name or 'x'}[{_bt_expr(t.size) if t.size is not None else _bt_expr(f.size)}]"
    elif t.kind == "bytes":
        s = f"uint8 {f.name or 'x'}[{_bt_expr(t.size if t.size is not None else f.size)}]"
    elif t.kind == "bits":
        return f"uint8 {f.name or 'x'} <comment=\"bitfield {t.raw or ''}\">;"
    elif t.kind == "switch":
        return _bt_switch(f, t)
    elif t.kind == "prim":
        s = f"{BT_PRIM.get(t.name, 'uint8')} {f.name or 'x'}"
    else:
        s = f"{t.name} {f.name or 'x'}"
    if f.repeat is not None and t.kind != "array":
        if f.repeat.count is not None:
            s += f"[{_bt_expr(f.repeat.count)}]"
        else:
            return f"while (FTell() < FileSize()) {{\n    {s};\n}}"
    if f.doc:
        s += f' <comment="{f.doc.strip()[:80]}">'
    elif f.ext.get("format"):
        s += f' <format={f.ext["format"]}>'
    if f.if_ is not None:
        return f"if ({_bt_expr(f.if_)})\n    {s};"
    return s + ";"
