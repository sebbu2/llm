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
    """Fallback for a function signature we cannot read: skip it whole."""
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


def _function_def(p: P, sch: ir.Schema):
    """`type name(params) { body }` -- remembered, then inlined at each call.

    010 templates are ordinary programs: a template very often reads its
    structures inside a function and calls it from main.  Skipping the body
    loses those fields entirely, so the definition is stored with its
    parameter list and replayed at every call site (``_inline_call``).
    """
    head = []
    while p.peek()[0] != "eof" and not p.at("(") and not p.at(";"):
        head.append(p.next()[1])
    name = head[-1] if head else None
    if p.at(";") or name is None:
        p.eat(";")
        return
    params = []
    if p.at("("):
        ptxt = _collect_parens(p)
        for part in _split_commas(ptxt):
            part = part.strip()
            if not part or part == "void":
                continue
            mm = re.match(r"^(.*?)([A-Za-z_]\w*)\s*(\[[^\]]*\])?$", part)
            if not mm:
                continue
            ptype = mm.group(1).replace("&", " ").strip()
            params.append((ptype, mm.group(2)))
    if not p.at("{"):
        p.eat(";")
        return
    body = _collect_struct_body(p)
    if name not in sch.funcs:
        sch.funcs[name] = {"params": params, "body": body}
    p.eat(";")
    # A function may also declare local struct types that later code reads.
    if "typedef" in body or "struct " in body:
        _scan_local_types(body, sch)


def _scan_local_types(body: str, sch: ir.Schema):
    sub = P(tokenize(body))
    while sub.peek()[0] != "eof":
        if sub.at("typedef"):
            sub.next()
            try:
                _typedef(sub, sch)
            except ParseError:
                _recover(sub)
            continue
        sub.next()


def _collect_parens(p: P) -> str:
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
    return " ".join(out)


def _split_commas(txt: str):
    out, depth, quote, buf = [], 0, None, []
    prev = ""
    for ch in txt or "":
        if quote:
            buf.append(ch)
            if ch == quote and prev != "\\":
                quote = None
            prev = ch
            continue
        if ch in "\"'":
            quote = ch
        elif ch in "([{<":
            depth += 1
        elif ch in ")]}>":
            depth -= 1
        if ch == "," and depth == 0:
            out.append("".join(buf))
            buf = []
        else:
            buf.append(ch)
        prev = ch
    out.append("".join(buf))
    return out


def _inline_call(p: P, sch: ir.Schema, st: ir.Struct) -> bool:
    """`Name(args);` -> parse the stored body into ``st`` with args bound."""
    name = p.ident()
    if not p.at("("):
        _recover(p)
        return True
    arg_txt = _collect_parens(p)
    p.eat(";")
    fn = sch.funcs.get(name)
    if fn is None:
        sch.warnings.append(f"call to unknown function {name}() kept as a comment")
        return True
    stack = sch.meta.setdefault("_inline_stack", [])
    if name in stack or len(stack) > 8:
        sch.warnings.append(f"recursive call {name}() not inlined")
        return True
    binds = {}
    for (ptype, pname), arg in zip(fn["params"], _split_commas(arg_txt)):
        binds[pname] = arg.strip()
    body = fn["body"]
    for pname, arg in binds.items():
        body = re.sub(r"(?<![\w.])" + re.escape(pname) + r"(?![\w(])", arg or pname, body)
    stack.append(name)
    try:
        _parse_body(body, sch, st.name)
    finally:
        stack.pop()
    return True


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
    if p.at("void") or p.at("fn") or (p.peek()[0] == "id" and p.peek(1)[0] == "id"
                                      and p.peek(2)[1] == "("):
        _function_def(p, sch)
        return
    if p.at("while"):
        _while(p, sch, sch.types["root"])
        return
    if p.at("for"):
        _for(p, sch, sch.types["root"])
        return
    if p.at("do"):
        _do_while(p, sch, sch.types["root"])
        return
    if p.at("switch"):
        _switch(p, sch, sch.types["root"])
        return
    if p.at("if"):
        _cond(p, sch, sch.types["root"])
        return
    if p.peek()[0] == "id" and p.peek(1)[1] == "(" and p.peek()[1] in sch.funcs:
        _inline_call(p, sch, sch.types["root"])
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
        if p.peek()[0] == "id" and not p.at("("):
            name = p.ident()
        params = _struct_params(p)
        if p.at(";"):
            p.next()      # `typedef struct FOO;` forward declaration
            return
        body = _collect_struct_body(p)
        # 010 allows the name either before the body (`typedef struct FOO {...};`)
        # or after it in C style (`typedef struct {...} FOO;`).
        alias = (name if p.at(";") or p.at("<") else p.ident())
        attrs = _attrs(p)          # `} NAME <bgcolor=..., read=...>;`
        p.eat(";")
        st = _parse_body(body, sch, alias, name)
        if attrs:
            st.ext.update({k: v for k, v in attrs.items() if k != "comment"})
        if params:
            st.ext["params"] = [n for _, n in params]
            sch.warnings.append(
                f"{alias}: template parameter(s) {', '.join(n for _, n in params)} "
                f"modelled as free values")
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
    if p.at("<"):
        _attrs(p)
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


def _struct_params(p: P):
    """010 allows ``typedef struct (int count) {...} NAME;`` -- capture the
    parameter names so the body renders instead of aborting at the ``(``."""
    if not p.at("("):
        return []
    txt = _collect_parens(p)
    out = []
    for part in _split_commas(txt):
        part = part.strip()
        if not part:
            continue
        mm = re.match(r"^(.*?)([A-Za-z_]\w*)\s*$", part)
        if mm:
            out.append((mm.group(1).replace("&", " ").strip(), mm.group(2)))
    return out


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
    if p.at(";"):
        p.next()          # `struct FOO;` forward declaration
        return
    _struct_params(p)
    body = _collect_struct_body(p)
    if name is None:
        name = f"anon_{len(sch.types)}"
    st = _parse_body(body, sch, name, name)
    sch.types[name] = st
    if p.peek()[0] == "id":
        var = p.ident()
        dims = []
        while p.eat("["):
            dims.append(_read_until(p, "]"))
        attrs = _attrs(p)
        p.eat(";")
        f = _mk_field(var, name, dims, attrs, sch, True)
        (parent or sch.types["root"]).fields.append(f)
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
        if sub.at("for"):
            _for(sub, sch, st)
            continue
        if sub.at("do"):
            _do_while(sub, sch, st)
            continue
        if sub.at("{"):
            # a bare scope block: its declarations belong to this struct
            _parse_body(_collect_struct_body(sub), sch, st.name)
            continue
        if sub.at("enum"):
            _enum(sub, sch, None)
            continue
        if sub.at("typedef"):
            sub.next()
            _typedef(sub, sch)
            continue
        if sub.at("switch"):
            _switch(sub, sch, st)
            continue
        if sub.at("struct") or sub.at("union"):
            # nested/anonymous struct declaration: becomes a named field
            _anon_or_named_struct(sub, sch, parent=st)
            continue
        if sub.at("break") or sub.at("continue"):
            sub.next()
            sub.eat(";")
            continue
        if sub.at(";"):
            sub.next()
            continue
        if sub.peek()[0] == "id" and sub.peek(1)[1] == "(":
            if sub.peek()[1] in sch.funcs:
                _inline_call(sub, sch, st)
            else:
                _recover(sub)
            continue
        if sub.peek()[0] == "id" and sub.peek(1)[1] in ("=", ".", "[", "+=", "-=", "++", "--"):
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


def _for(p: P, sch, st):
    """`for (i = 0; i < n; i++) { Type v; }` -> field repeated n times.

    This is how 010 templates write arrays of structures, so the body is kept
    and the trip count becomes the field's repeat count.  A loop whose bound
    cannot be read keeps its body once and records why.
    """
    p.expect("for")
    p.expect("(")
    init = _read_until(p, ";")
    cond = _read_until(p, ";")
    step = _read_until(p, ")")
    count, var = _trip_count(init, cond, step, sch)
    inner = ir.Struct(f"{st.name}_loop{len(st.fields)}")
    sch.types[inner.name] = inner
    if p.at("{"):
        body = _collect_struct_body(p)
        _parse_body(body, sch, inner.name)
    else:
        try:
            one = _decl(p, sch)
        except ParseError:
            _recover(p)
            one = None
        for x in (one if isinstance(one, list) else ([one] if one else [])):
            if isinstance(x, ir.Field):
                inner.fields.append(x)
    inner = sch.types[inner.name]
    if not inner.fields:
        sch.types.pop(inner.name, None)      # loop that only computes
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


def _read_until(p: P, stop: str) -> str:
    depth, out = 0, []
    while p.peek()[0] != "eof":
        if p.at(stop) and depth == 0:
            p.next()
            break
        if p.at("(") or p.at("["):
            depth += 1
        elif p.at(")") or p.at("]"):
            depth -= 1
        out.append(p.next()[1])
    return " ".join(out)


def _trip_count(init: str, cond: str, step: str, sch):
    m = re.match(r"^\s*(?:[A-Za-z_]\w*\s+)?([A-Za-z_]\w*)\s*=\s*(.+?)\s*$", init or "")
    if not m:
        return None, None
    var, start = m.group(1), m.group(2)
    m = re.match(r"^\s*[A-Za-z_]\w*\s*<=?\s*(.+?)\s*$", cond or "")
    if not m:
        return None, var
    upper = _expr(m.group(1), sch)
    lo = _expr(start, sch)
    if upper is None:
        return None, var
    if not _is_const(lo, 0):
        upper = ("bin", "-", upper, lo) if lo is not None else None
    step_txt = re.sub(r"\s+", "", step or "")
    if step_txt not in (f"{var}++", f"++{var}", f"{var}+=1"):
        sch.warnings.append(f"for loop with non-unit step {step_txt!r}: count may be off")
    return upper, var


def _is_const(e, val):
    return e is None or (e[0] == "num" and e[1] == val)


def _expr(txt, sch):
    try:
        return expr.parse((txt or "").replace("this.", ""))
    except Exception:
        return None


def _switch(p: P, sch, st):
    """010 `switch (on) { case 1: ... break; default: ... }` -> IR switch."""
    p.expect("switch")
    p.expect("(")
    on = _expr(_read_until(p, ")"), sch)
    p.expect("{")
    cases, default, names = {}, None, []
    while p.peek()[0] != "eof" and not p.at("}"):
        if p.at("case"):
            p.next()
            key_txt = _read_until(p, ":")
            ctype, cname = _case_arm(p, sch)
            if cname:
                names.append(cname)
            for k in _split_commas(key_txt):
                key = _case_key(k, sch)
                if key is None:
                    sch.warnings.append(f"switch: case {k.strip()!r} is not a literal")
                else:
                    cases[key] = ctype
            continue
        if p.at("default"):
            p.next()
            p.eat(":")
            default, cname = _case_arm(p, sch)
            if cname:
                names.append(cname)
            continue
        p.next()
    p.expect("}")
    p.eat(";")
    if not cases and default is None:
        return
    name = names[0] if names and len(set(names)) == 1 else None
    st.fields.append(ir.Field(name=name, type=ir.Type("switch", "switch", on=on,
                                                      cases=cases, default=default)))


def _case_arm(p: P, sch):
    inner = ir.Struct(f"__case_{len(sch.types)}")
    sch.types[inner.name] = inner
    while p.peek()[0] != "eof" and not p.at("}") and not p.at("case") and not p.at("default"):
        if p.at("break"):
            p.next()
            p.eat(";")
            break
        if p.at("{"):
            body = _collect_struct_body(p)
            _parse_body(body, sch, inner.name)
            continue
        if p.at(";") or p.at("break") or p.at("continue"):
            p.next()
            p.eat(";")
            continue
        try:
            f = _decl(p, sch)
        except ParseError:
            _recover(p)
            continue
        for x in (f if isinstance(f, list) else ([f] if f else [])):
            if isinstance(x, ir.Field):
                inner.fields.append(x)
    inner = sch.types[inner.name]
    if not inner.fields:
        sch.types.pop(inner.name, None)
        return ir.Type("bytes", "bytes", size=expr.num(0)), None
    if len(inner.fields) == 1:
        f = inner.fields[0]
        return f.type, f.name
    return ir.Type("named", inner.name), None


def _case_key(txt, sch):
    txt = (txt or "").strip().replace(" ", "")
    if re.fullmatch(r"-?\d+", txt):
        return int(txt)
    if re.fullmatch(r"0[xX][0-9a-fA-F]+", txt):
        return int(txt, 16)
    if len(txt) >= 2 and txt[0] in "\"'" and txt[-1] == txt[0]:
        return txt[1:-1]
    for e in sch.enums.values():
        if txt in e.entries:
            return e.entries[txt]
    return None


def _do_while(p: P, sch, st):
    """`do { ... } while (cond);` -- one or more iterations of the body."""
    p.expect("do")
    inner = ir.Struct(f"{st.name}_do{len(st.fields)}")
    sch.types[inner.name] = inner
    if p.at("{"):
        _parse_body(_collect_struct_body(p), sch, inner.name)
    else:
        try:
            one = _decl(p, sch)
        except ParseError:
            _recover(p)
            one = None
        for x in (one if isinstance(one, list) else ([one] if one else [])):
            if isinstance(x, ir.Field):
                inner.fields.append(x)
    cond = None
    if p.at("while"):
        p.next()
        p.expect("(")
        cond = _expr(_read_until(p, ")"), sch)
        p.eat(";")
    inner = sch.types[inner.name]
    if not inner.fields:
        sch.types.pop(inner.name, None)
        return
    if cond is not None:
        # do..while runs while cond holds, i.e. until it fails
        rep = ir.Repeat(until=("un", "!", cond))
    else:
        rep = ir.Repeat(count=None)
    if len(inner.fields) == 1:
        f = inner.fields[0]
        f.repeat = rep
        st.fields.append(f)
    else:
        st.fields.append(ir.Field(name=None, type=ir.Type("named", inner.name), repeat=rep))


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
        if p.peek()[0] == "id" and p.peek(1)[1] == "(":
            if p.peek()[1] in sch.funcs:
                _inline_call(p, sch, inner)
            else:
                _recover(p)
            one = None
        elif p.peek()[0] == "id" and p.peek(1)[1] in ("=", ".", "[", "+=", "-=", "++", "--"):
            _recover(p)
            one = None
        else:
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
        if p.at("{"):
            _collect_struct_body(p)      # the alternative branch declares nothing
        else:
            _recover(p)                  # `else pos = ...;` is one statement
    if not inner.fields:
        sch.types.pop(inner.name, None)   # branch declares nothing
        return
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
        for part in _split_commas(" ".join(buf)):
            if "=" in part:
                k, v = part.split("=", 1)
                v = v.strip()
                if len(v) > 1 and v[0] == '"' and v[-1] == '"':
                    v = v[1:-1].replace('\\"', '"').replace("\\\\", "\\")
                out[k.strip()] = v
    return out


def _decl(p: P, sch: ir.Schema):
    # Qualifiers.  `local`/`static`/`register` declare variables, not fields,
    # so the whole statement is consumed and nothing is emitted -- treating
    # them as fields used to invent phantom layout.
    if p.peek()[0] == "id" and p.peek()[1] in ("local", "static", "register"):
        _recover(p)
        return None
    while p.peek()[0] == "id" and p.peek()[1] == "const":
        p.next()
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
    call_args = None
    if p.at("("):
        # `IMAGE channel(width, height);` -- a parameterised template instance
        call_args = _collect_parens(p)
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
    if p.at("="):
        # `uint32 x = expr;` is an assignment, not a field declaration.
        while p.peek()[0] != "eof" and not p.at(";"):
            p.next()
        p.eat(";")
        return None
    p.eat(";")
    if bits:
        return ir.Field(name=name, type=ir.Type("bits", "bits", width=1, raw=bits), ext={"bit": True})
    f = _mk_field(name, tname, dims, attrs, sch, is_struct)
    if call_args is not None and isinstance(f, ir.Field):
        f.ext["args"] = call_args.strip()
        sch.warnings.append(
            f"{tname}: template instance {name or ''}({call_args.strip()}) "
            f"modelled with free parameter values")
    return f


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
