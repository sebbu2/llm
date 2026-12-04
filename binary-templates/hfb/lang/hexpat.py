"""ImHex pattern language (.hexpat) front- and back-end.

ImHex is C-like with a pattern DSL on top: ``struct``/``union``/``enum``/
``bitfield`` declarations, attribute brackets (``[[comment("..")]]``) and
placement syntax (``Foo x @ 0x10;``).  We parse the declarative subset and
record anything executable (functions, preprocessor maths) as a warning, since
that cannot be carried into the other languages.
"""

from __future__ import annotations

import json
import re
from typing import List, Optional

from .. import expr, ir
from ..errors import ParseError, Unsupported

PRIM = {
    "u8": "u1", "u16": "u2", "u32": "u4", "u64": "u8",
    "s8": "s1", "s16": "s2", "s32": "s4", "s64": "s8",
    "float": "f4", "double": "f8", "bool": "bool",
    "char": "u1",
}

TOK = re.compile(r"""
    (?P<ws>\s+)
  | (?P<lcomment>//[^\n]*)
  | (?P<bcomment>/\*.*?\*/)
  | (?P<pp>\#[a-zA-Z]+[^\n]*)
  | (?P<str>"(?:[^"\\]|\\.)*")
  | (?P<chr>'{3}|'(?:[^'\\]|\\.)*')
  | (?P<num>0[xX][0-9a-fA-F']+|0[bB][01']+|\d[\d']*\.?\d*)
  | (?P<id>[A-Za-z_][A-Za-z0-9_]*)
  | (?P<op><<|>>|<=|>=|==|!=|&&|\|\||::|[-+*/%&|^~!<>?:()\[\]{},;.=@$])
""", re.VERBOSE | re.DOTALL)


def tokenize(text: str):
    toks, i = [], 0
    while i < len(text):
        m = TOK.match(text, i)
        if not m:
            raise ParseError(f"bad char {text[i]!r}")
        i = m.end()
        if m.lastgroup in ("ws", "lcomment", "bcomment"):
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
            raise ParseError(f"expected {v!r} got {self.peek()[1]!r} (token {self.i})")

    def ident(self):
        k, v = self.next()
        if k != "id":
            raise ParseError(f"expected identifier, got {v!r}")
        return v


def parse_hexpat(text: str, source: str = "input.hexpat") -> ir.Schema:
    toks = tokenize(text)
    sid = source.rsplit("/", 1)[-1].replace(".hexpat", "")
    sch = ir.Schema(id=sid, source_lang="hexpat", root="__root__")
    sch.types["__root__"] = ir.Struct("__root__")
    # pre-scan pragmas
    for k, v in toks:
        if k == "pp":
            m = re.match(r"#pragma\s+(\S+)\s*(.*)", v)
            if m and m.group(1) == "endian":
                sch.endian = "be" if m.group(2).strip().startswith("big") else "le"
            if m and m.group(1) == "description":
                sch.title = m.group(2).strip()
    p = P(toks)
    _decls(p, sch)
    if "__root__" not in sch.types:
        sch.types["__root__"] = ir.Struct("__root__")
    rf = sch.types["__root__"].fields
    if (len(rf) == 1 and rf[0].type is not None and rf[0].type.kind == "named"
            and rf[0].type.name in sch.types):
        sch.root = rf[0].type.name
        sch.types["__root__"].fields = []
    return sch


def _decls(p: P, sch: ir.Schema):
    """Declaration loop, shared by the file scope and ``namespace`` bodies."""
    while p.peek()[0] != "eof" and not p.at("}"):
        k, v = p.peek()
        if k == "pp":
            p.next()
            continue
        if v == "import" or v == "using":
            while p.peek()[0] != "eof" and not p.at(";"):
                p.next()
            p.eat(";")
            continue
        if v == "namespace":
            p.next()
            while p.peek()[0] == "id":
                p.next()
            if p.at("{"):
                p.next()
                _decls(p, sch)
                p.eat("}")
            p.eat(";")
            continue
        try:
            if v == "struct" or v == "union":
                _struct(p, sch, v == "union")
                continue
            if v == "enum":
                _enum(p, sch)
                continue
            if v == "bitfield":
                _skip_block(p, sch, "bitfield")
                continue
            if v == "fn":
                _skip_block(p, sch, "function")
                continue
            if v in ("if", "for", "match"):
                # file-scope control flow (wrappers around an included layout)
                root = sch.types.setdefault("__root__", ir.Struct("__root__"))
                {"if": _conditional, "for": _for, "match": _match}[v](p, sch, root)
                continue
            # top-level placement:  Foo x @ 0x10;   or   Foo x[4] @ 0;
            _top_level(p, sch)
        except ParseError as e:
            sch.warnings.append(str(e))
            _recover(p)
            p.eat(";")


def _skip_block(p, sch, what):
    sch.warnings.append(f"skipped {what} (no IR equivalent)")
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


def _struct(p: P, sch: ir.Schema, is_union: bool):
    p.expect("union" if is_union else "struct")
    name = None
    if p.peek()[0] == "id" and p.peek()[1] not in ("parent", "this"):
        name = p.ident()
    if name is None:
        name = f"__anon_{len(sch.types)}"
    if p.at("<"):
        while p.peek()[0] != "eof" and not p.at(">"):
            p.next()
        p.eat(">")
    st = ir.Struct(name, endian=None)
    st.ext["union"] = is_union
    sch.types[name] = st
    # optional inheritance `: Base`
    if p.eat(":"):
        p.ident()
    p.expect("{")
    while p.peek()[0] != "eof" and not p.at("}"):
        if p.at("if"):
            _conditional(p, sch, st)
            continue
        if p.at("fn") or p.at("union"):
            _skip_block(p, sch, "nested function/union")
            continue
        if p.at("match"):
            _match(p, sch, st)
            continue
        if p.at("for"):
            _for(p, sch, st)
            continue
        if p.at(";") or p.at("return") or p.at("else"):
            _recover(p)
            continue
        if p.peek()[0] == "id" and p.peek(1)[1] in ("=", ".", "["):
            _recover(p)
            continue
        if p.peek()[0] == "id" and p.peek(1)[1] in ("+=", "-=", "++", "--"):
            _recover(p)
            continue
        try:
            f = _field(p, sch)
            if f is not None:
                st.fields.append(f)
        except ParseError as e:
            sch.warnings.append(f"{name}: {e}")
            _recover(p)
    p.expect("}")
    _attrs(p)          # `struct X { ... } [[static]];` - attributes precede the semicolon
    p.eat(";")
    if is_union:
        sch.warnings.append(f"union {name} flattened: IR has no overlap support")


def _conditional(p: P, sch, st):
    p.expect("if")
    p.expect("(")
    cond_txt = _collect_until(p, ")")
    cond = _safe_expr(cond_txt, sch)
    inner = ir.Struct(f"__cond_{len(st.fields)}")
    if p.at("{"):
        sub = P(tokenize(_block(p)))
        while sub.peek()[0] != "eof" and not sub.at("}"):
            if sub.at("if"):
                _conditional(sub, sch, inner)
                continue
            try:
                f = _field(sub, sch)
                for one in (f if isinstance(f, list) else ([f] if f else [])):
                    inner.fields.append(one)
            except ParseError:
                _recover(sub)
            if sub.at(";"):
                sub.next()
    else:
        # `if (cond) u8 field;` single-statement form
        try:
            f = _field(p, sch)
        except ParseError:
            _recover(p)
            f = None
        for one in (f if isinstance(f, list) else ([f] if f else [])):
            inner.fields.append(one)
    if p.at("else"):
        p.next()
        if p.at("if"):
            _conditional(p, sch, st)
            return
        if p.at("{"):
            _skip_block_body(p)
        else:
            _recover(p)
    if not inner.fields:
        return                            # branch declares nothing
    if len(inner.fields) == 1:
        f = inner.fields[0]
        f.if_ = cond
        st.fields.append(f)
    else:
        st.fields.append(ir.Field(name=None, type=ir.Type("named", inner.name), if_=cond))
        sch.types[inner.name] = inner


def _body_fields(p: P, sch, st):
    """Parse a braced or single-statement body into ``st`` (shared by
    ``if``/``for``/``match`` arms)."""
    if p.at("{"):
        sub = P(tokenize(_block(p)))
        _statements(sub, sch, st)
        return
    _statements(p, sch, st, single=True)


def _statements(p: P, sch, st, single: bool = False):
    while p.peek()[0] != "eof" and not p.at("}"):
        if p.at("match"):
            _match(p, sch, st)
        elif p.at("for"):
            _for(p, sch, st)
        elif p.at("if"):
            _conditional(p, sch, st)
        elif p.at(";"):
            p.next()
        elif p.peek()[0] == "id" and p.peek(1)[1] in ("=", ".", "[", "+=", "-="):
            _recover(p)
        else:
            try:
                f = _field(p, sch)
            except ParseError:
                _recover(p)
                f = None
            for one in (f if isinstance(f, list) else ([f] if f else [])):
                if isinstance(one, ir.Field):
                    st.fields.append(one)
        if p.at(";"):
            p.next()
        if single:
            return


def _case_value(txt, sch):
    """Turn one ``match`` arm pattern into an IR switch key.

    Returns ``(_DEFAULT)`` for the ``_`` wildcard and ``None`` when the
    pattern is not a literal this bridge can spell in another dialect.
    """
    txt = re.sub(r"\s*::\s*", "::", (txt or "").strip())
    if txt in ("_", "default"):
        return _DEFAULT
    if len(txt) >= 2 and txt[0] in "\"'" and txt[-1] == txt[0]:
        return txt[1:-1]
    if re.fullmatch(r"-?\d+", txt):
        return int(txt)
    m = re.fullmatch(r"([A-Za-z_][\w:]*?)::([A-Za-z_]\w*)", txt)
    if m:
        e = sch.enums.get(m.group(1).split("::")[-1])
        if e is not None and m.group(2) in e.entries:
            return e.entries[m.group(2)]
    if re.fullmatch(r"0x[0-9a-fA-F]+", txt):
        return int(txt, 16)
    return None


_DEFAULT = object()


def _match(p: P, sch, st):
    """ImHex ``match (on) { (pattern): Type name; ... }`` -> IR switch.

    The construct is a switch in all but spelling, so the whole body is
    preserved instead of being skipped: each arm becomes a case type, ``_``
    becomes the default, and arms written as blocks become anonymous structs.
    """
    p.expect("match")
    p.expect("(")
    on = _safe_expr(_collect_until(p, ")"), sch)
    p.expect("{")
    cases, default, names = {}, None, []
    while p.peek()[0] != "eof" and not p.at("}"):
        if not p.at("("):
            sch.warnings.append("match: arm without a pattern")
            _recover(p)
            continue
        p.next()
        pattern = _collect_until(p, ")")
        p.expect(":")
        ctype, cname = _arm_type(p, sch)
        if cname:
            names.append(cname)
        for key in _split_cases(pattern):
            k = _case_value(key, sch)
            if k is _DEFAULT:
                default = ctype
            elif k is None:
                sch.warnings.append(f"match: pattern {key.strip()!r} is not a literal")
            else:
                cases[k] = ctype
        if p.at(";"):
            p.next()
    p.expect("}")
    p.eat(";")
    if not cases and default is None:
        return
    name = names[0] if names and len(set(names)) == 1 else None
    st.fields.append(ir.Field(name=name, type=ir.Type("switch", "switch", on=on,
                                                      cases=cases, default=default)))


def _arm_type(p: P, sch):
    """Return ``(type, field name)`` for one ``match`` arm."""
    if p.at("{"):
        inner = ir.Struct(f"__arm_{len(sch.types)}")
        sch.types[inner.name] = inner
        _body_fields(p, sch, inner)
        inner = sch.types[inner.name]
        if len(inner.fields) == 1:
            f = inner.fields[0]
            return f.type, f.name
        return ir.Type("named", inner.name), None
    try:
        f = _field(p, sch)
    except ParseError:
        _recover(p)
        return None, None
    if isinstance(f, list):
        f = f[0] if f else None
    if f is None:
        return None, None
    return f.type, f.name


def _split_cases(pattern: str):
    out, depth, buf = [], 0, []
    for ch in pattern:
        if ch in "([{":
            depth += 1
        elif ch in ")]}":
            depth -= 1
        if ch == "," and depth == 0:
            out.append("".join(buf))
            buf = []
        else:
            buf.append(ch)
    out.append("".join(buf))
    return [c for c in (x.strip() for x in out) if c]


def _for(p: P, sch, st):
    """ImHex ``for (T i = a, i < b, i += s) { ... }`` -> repeated field.

    The body is kept and the iteration count becomes the field's repeat count.
    Only the canonical counting form is modelled; anything else keeps the body
    once and says so in the warnings.
    """
    p.expect("for")
    p.expect("(")
    init = _collect_until(p, ",")
    cond = _collect_until(p, ",")
    _collect_until(p, ")")           # step: derived from the condition instead
    count, var = _loop_count(init, cond, sch)
    inner = ir.Struct(f"{st.name}_loop{len(st.fields)}")
    sch.types[inner.name] = inner
    _body_fields(p, sch, inner)
    inner = sch.types[inner.name]
    if not inner.fields:
        sch.types.pop(inner.name, None)   # pure computation loop
        return
    if count is None:
        sch.warnings.append(f"for loop over {var or '?'}: bound not modelled, body kept once")
        st.fields.extend(inner.fields)
        sch.types.pop(inner.name, None)
        return
    if len(inner.fields) == 1:
        f = inner.fields[0]
        f.repeat = ir.Repeat(count=count)
        st.fields.append(f)
    else:
        st.fields.append(ir.Field(name=None, type=ir.Type("named", inner.name),
                                  repeat=ir.Repeat(count=count)))


def _loop_count(init: str, cond: str, sch):
    """Derive ``(count expr, loop var name)`` from ``for`` initialiser+condition."""
    m = re.match(r"^\s*(?:[A-Za-z_]\w*\s+)?([A-Za-z_]\w*)\s*=\s*(.+?)\s*$", init or "")
    if not m:
        return None, None
    var, start = m.group(1), m.group(2)
    m = re.match(r"^\s*[A-Za-z_]\w*\s*<\s*(.+?)\s*$", cond or "")
    if not m:
        return None, var
    upper = _safe_expr(m.group(1), sch)
    try:
        lo = expr.parse(start)
    except Exception:
        lo = None
    if upper is None:
        return None, var
    if lo is None or (lo[0] == "num" and lo[1] == 0):
        return upper, var
    return ("bin", "-", upper, lo), var


def _block(p: P) -> str:
    p.expect("{")
    depth, out = 0, []
    while p.peek()[0] != "eof":
        if p.at("{"):
            depth += 1
        elif p.at("}"):
            if depth == 0:
                p.next()
                return " ".join(out)
            depth -= 1
        out.append(p.next()[1])
    return " ".join(out)


def _skip_block_body(p: P):
    depth = 0
    while p.peek()[0] != "eof":
        if p.at("{"):
            depth += 1
        elif p.at("}"):
            depth -= 1
            if depth == 0:
                p.next()
                return
        p.next()


def _collect_until(p: P, stop: str) -> str:
    depth, out = 0, []
    while p.peek()[0] != "eof":
        if p.at(stop) and depth == 0:
            p.next()
            break
        if p.at("(") or p.at("["):
            depth += 1
        if p.at(")") or p.at("]"):
            depth -= 1
        out.append(p.next()[1])
    return " ".join(out)


def _safe_expr(txt, sch):
    try:
        txt = (txt or "").replace("$", "pos")
        if "while" in txt or "sizeof" in txt and "<" in txt:
            return None
        return expr.parse(txt)
    except Exception as e:
        sch.warnings.append(f"unparsed expression {txt!r}: {e}")
        return None


def _recover(p: P):
    """Skip one statement, but never swallow the brace that closes our scope.

    A desynchronised statement must leave the enclosing ``}`` for the struct
    parser, otherwise one bad field swallows the rest of the file.
    """
    depth = 0
    while p.peek()[0] != "eof":
        if p.at("{"):
            depth += 1
        elif p.at("(") or p.at("["):
            depth += 1
        elif p.at("}"):
            if depth == 0:
                return
            depth -= 1
        elif p.at(")") or p.at("]"):
            if depth > 0:
                depth -= 1
        elif p.at(";") and depth == 0:
            p.next()
            return
        p.next()


def _raw_until(p: P, open_tok: str, close_tok: str) -> str:
    """Consume a balanced bracketed region and return its inner text."""
    p.expect(open_tok)
    depth, out = 1, []
    while p.peek()[0] != "eof" and depth:
        t = p.next()
        if t[1] == open_tok:
            depth += 1
        elif t[1] == close_tok:
            depth -= 1
            if depth == 0:
                break
        out.append(t[1])
    return " ".join(out)


def _attrs(p: P) -> dict:
    out = {}
    if p.at("["):
        txt = _raw_until(p, "[", "]")
        txt = _raw_until(P(tokenize(txt)), "[", "]") if txt.strip().startswith("[") else txt
        for m in re.finditer(r"([A-Za-z_][\w:]*)\s*(?:\(\s*(.*?)\s*\))?(?=,|$)", txt):
            k, v = m.group(1), m.group(2)
            if v is None:
                out[k] = True
            else:
                if v[:1] in "\"'" and v[-1:] == v[:1]:
                    body = v[1:-1]
                    out[k] = (body.replace('\\"', '"').replace("\\\\", "\\")
                              if v[:1] == '"' else body)
                else:
                    out[k] = v
    return out


def _field(p: P, sch: ir.Schema):
    # modifier keywords we ignore but must consume
    while p.peek()[0] == "id" and p.peek()[1] in ("le", "be", "static", "const"):
        p.next()
    if p.at("padding"):
        p.next()
        p.expect("[")
        n = _collect_until(p, "]")
        p.eat(";")
        return ir.Field(name=None, type=ir.Type("bytes", "bytes", size=_safe_expr(n, sch)))
    tname = p.ident()
    name = None
    if p.peek()[0] == "id" and p.peek()[1] not in ("parent", "this"):
        name = p.ident()
    # ImHex uses `parent`/`this` inside expressions only; a bare type is fine
    arr = None
    if p.eat("["):
        arr = _collect_until(p, "]")
    offset = None
    if p.eat("@"):
        offset = _collect_until(p, ";")
        p.eat(";")
        attributes = {}
    else:
        attributes = _attrs(p)
        if p.at(";"):
            p.next()
    doc = attributes.get("comment") or None
    if arr is not None:
        n = _safe_expr(arr, sch)
        if tname == "char":
            f = ir.Field(name=name, type=ir.Type("str", "str", size=n, encoding="ascii"),
                         doc=doc)
        elif tname in PRIM and PRIM[tname] == "u1" and n is not None and n[0] == "num":
            f = ir.Field(name=name, type=ir.Type("bytes", "bytes", size=n), doc=doc)
        else:
            elem = _t(tname)
            f = ir.Field(name=name, type=ir.Type("array", "array", elem=elem, count=n), doc=doc)
        if offset is not None:
            f.offset = _safe_expr(offset, sch)
        f.ext.update(attributes)
        return f
    if p.at(","):
        # `float x, y, z;`  -> repeated fields
        fields = [ir.Field(name=name, type=_t(tname), doc=doc)]
        while p.eat(","):
            fields.append(ir.Field(name=p.ident(), type=_t(tname), doc=doc))
        p.eat(";")
        st = fields
        return fields
    if p.at(":"):
        p.next()
        w = _collect_until(p, ";")
        return ir.Field(name=name, type=ir.Type("bits", "bits", width=1,
                                              raw=expr.render(expr.parse(w), "hexpat") if w else None),
                        doc=doc, ext={"bit": True})
    f = ir.Field(name=name, type=_t(tname), doc=doc)
    if offset is not None:
        f.offset = _safe_expr(offset, sch)
    if attributes.get("name") and name is None:
        f.name = attributes["name"]
    f.ext.update({k: v for k, v in attributes.items() if k not in ("comment",)})
    return f


def _t(tname: str) -> ir.Type:
    if tname in PRIM:
        return ir.Type("prim", PRIM[tname])
    if tname == "char":
        return ir.Type("prim", "u1")
    return ir.Type("named", tname)


def _enum(p: P, sch: ir.Schema):
    p.expect("enum")
    name = p.ident()
    base = "u1"
    if p.eat(":"):
        bt = p.ident()
        base = PRIM.get(bt, "u1")
    body = _raw_until(p, "{", "}")
    p.eat(";")
    entries, cur = {}, 0
    for m in re.finditer(r"([A-Za-z_][A-Za-z0-9_]*)\s*(?:=\s*([^,]+?))?\s*(?:,|$)", body):
        key, val = m.group(1), m.group(2)
        if val is not None:
            try:
                e = expr.parse(val)
                if e and e[0] == "num":
                    cur = e[1]
            except Exception:
                pass
        entries[key] = int(cur)
        cur += 1
    sch.enums[name] = ir.Enum(name, base, entries)


def _top_level(p: P, sch: ir.Schema):
    f = _field(p, sch)
    fs = f if isinstance(f, list) else [f]
    for x in fs:
        if isinstance(x, ir.Field):
            sch.types["__root__"].fields.append(x)


# ------------------------------------------------------------------ writing

HEXPAT_PRIM = {"u1": "u8", "u2": "u16", "u4": "u32", "u8": "u64",
               "s1": "s8", "s2": "s16", "s4": "s32", "s8": "s64",
               "f4": "float", "f8": "double", "bool": "bool"}


def _hexpat_expr(e):
    if e is None:
        return "0"
    if isinstance(e, (int, float)):
        return str(e)
    return expr.render(e, "hexpat")


def _hexpat_type(t: ir.Type) -> str:
    if t.kind == "prim":
        return HEXPAT_PRIM.get(t.name, "u8")
    if t.kind == "named":
        return t.name
    if t.kind == "str":
        return "char"
    if t.kind == "bytes":
        return "u8"
    if t.kind == "bits":
        return "u8"
    # switch / nested array used as an element type: ImHex has no such
    # construct, so the caller degrades to a byte blob.
    return "u8"


_EMPTY_STRUCTS: set = set()


def emit_hexpat(sch: ir.Schema) -> str:
    _EMPTY_STRUCTS.clear()
    _EMPTY_STRUCTS.update(n for n, st in sch.types.items() if not st.fields)
    out = [f'#pragma description {sch.title or sch.id}',
           f'#pragma endian {"big" if sch.endian == "be" else "little"}', ""]
    for name, e in sch.enums.items():
        base = HEXPAT_PRIM.get(e.base, "u8")
        out.append(f"enum {name} : {base} {{")
        for i, (k, v) in enumerate(e.entries.items()):
            if isinstance(v, int) and not isinstance(v, bool):
                out.append(f"    {k} = {v:#x}," if v > 9 else f"    {k} = {v},")
            else:
                # ImHex enums are integer-only: keep the symbolic name as a
                # comment and use a stable ordinal so the file stays valid.
                out.append(f'    {k} = {i},  // {v!r}')
        out.append("};")
        out.append("")
    for name, st in sch.types.items():
        if not st.fields or name == "__root__":
            continue
        out.append(f"struct {name} {{")
        for f in st.fields:
            out.extend(_indent(_hexpat_field(f), "    "))
        out.append("};")
        out.append("")
    root = sch.types.get("__root__")
    if root and root.fields:
        for f in root.fields:
            out.extend(_indent(_hexpat_field(f), ""))
    elif "__root__" not in sch.types or not sch.types["__root__"].fields:
        # a schema whose root is a named struct: place it at offset 0
        rn = sch.root or "root"
        if rn in sch.types:
            out.append(f"{rn} {rn} @ 0x0;")
    return "\n".join(out) + "\n"


def _hexpat_case(k) -> str:
    if isinstance(k, str):
        return json.dumps(k)
    if isinstance(k, bool):
        return "true" if k else "false"
    return str(k)


def _hexpat_switch(f: ir.Field, t: ir.Type) -> str:
    """ImHex has no switch type: spell it as one guarded block per case."""
    on = _hexpat_expr(t.on)
    guard = f"({_hexpat_expr(f.if_)}) and " if f.if_ is not None else ""
    blocks = []
    for k, ct in (t.cases or {}).items():
        sub = ir.Field(name=f.name, type=ct, doc=f.doc, offset=f.offset)
        body = _hexpat_field(sub)
        blocks.append(f"if ({guard}{on} == {_hexpat_case(k)}) {{\n    {body}\n}}")
    neg = " and ".join(f"{on} != {_hexpat_case(k)}" for k in (t.cases or {})) or "true"
    if t.default is not None:
        sub = ir.Field(name=f.name, type=t.default, doc=f.doc, offset=f.offset)
        blocks.append(f"if ({guard}{neg}) {{\n    {_hexpat_field(sub)}\n}}")
    elif f.size is not None:
        raw = ir.Field(name=f"_{f.name or 'raw'}_rest", doc="remaining bytes of the sized switch", offset=f.offset, size=f.size)
        blocks.append(f"if ({guard}{neg}) {{\n    {_hexpat_field(raw)}\n}}")
    return "\n".join(blocks)


def _indent(text: str, pad: str) -> list:
    return [pad + line if line.strip() else line for line in text.split("\n")]


def _hexpat_field(f: ir.Field) -> str:
    attrs = []
    if f.doc:
        attrs.append("comment(" + json.dumps(f.doc.strip()[:200]) + ")")
    for k in ("color", "format", "name", "sealed", "inline"):
        if k in f.ext and f.ext[k] not in (None, True):
            v = f.ext[k]
            attrs.append(f"{k}({json.dumps(v)})" if isinstance(v, str) else f"{k}({v})")
    t = f.type
    if t is not None and t.kind == "named" and t.name in _EMPTY_STRUCTS:
        return f"// {f.name or 'x'}: {t.name} carries no fields in the source schema"
    if t is None:
        return f"u8 {f.name or 'x'}[{_hexpat_expr(f.size)}];"
    if f.value is not None:
        return "u32 " + (f.name or "x") + " [[comment(" + json.dumps(
            "computed: " + expr.render(f.value, "hexpat")) + ")]];"
    prefix = ""
    if f.if_ is not None:
        prefix = f"if ({_hexpat_expr(f.if_)}) "
    if t.kind == "array":
        if t.elem is None:
            s = f"u8 {f.name or 'x'}[{_hexpat_expr(t.count if t.count is not None else f.size)}]"
        else:
            s = f"{_hexpat_type(t.elem)} {f.name or 'x'}[{_hexpat_expr(t.count)}]"
    elif t.kind == "str":
        s = f"char {f.name or 'x'}[{_hexpat_expr(t.size) if t.size is not None else _hexpat_expr(f.size)}]"
    elif t.kind in ("bytes",):
        s = f"u8 {f.name or 'x'}[{_hexpat_expr(t.size if t.size is not None else f.size)}]"
    elif f.repeat is not None:
        if f.repeat.count is None:
            s = f"{_hexpat_type(t)} {f.name or 'x'}[while(std::mem::tell() < std::mem::size())]"
        else:
            s = f"{_hexpat_type(t)} {f.name or 'x'}[{_hexpat_expr(f.repeat.count)}]"
    elif getattr(t, "kind", "") == "switch":
        return _hexpat_switch(f, t)
    elif t.kind == "prim" and t.name not in HEXPAT_PRIM:
        n = ir.prim_size(t.name) or 1
        s = f"u8 {f.name or 'x'}[{n}]"
    else:
        s = f"{_hexpat_type(t)} {f.name or 'x'}"
    if f.offset is not None:
        s += f" @ {_hexpat_expr(f.offset)}"
    if attrs:
        s += " [[" + ", ".join(attrs) + "]]"
    return prefix + s + ";"
