"""A tiny expression language shared by every front/back end.

All four schema languages embed arithmetic over fields; the operators are the
same, only the spelling of the *environment* differs (``_root`` vs ``root`` vs
``this``) and the accessors (``_io.pos`` vs ``std::mem::tell()``).  So we parse
to a common AST once and re-spell on output.  That is what makes cross-language
conversion possible without a per-pair translator.
"""

from __future__ import annotations

import re
from typing import Any, List, Optional

from .errors import Unsupported

# ---------------------------------------------------------------- AST nodes
# Tuples keep the AST trivially hashable/comparable, which the test-suite uses
# to assert that ksy -> IR -> hexpat -> IR is lossless.

def num(v):  return ("num", v)
def s(v):    return ("str", v)
def name(v): return ("name", v)
def attr(o, n): return ("attr", o, n)
def idx(o, i):  return ("idx", o, i)
def call(f, args): return ("call", f, list(args))
def un(op, x): return ("un", op, x)
def bin_(op, l, r): return ("bin", op, l, r)
def cond(c, a, b): return ("cond", c, a, b)
def lst(items): return ("list", list(items))


CANON_NAMES = {
    "_root": "root", "root()": "root", "_parent": "parent", "parent()": "parent",
    "_io.pos": "pos", "FTell()": "pos", "std::mem::tell()": "pos", "tell": "pos",
    "_index": "_index", "index": "_index", "_": "_", "this": "this",
}

TOKEN_RE = re.compile(r"""
    (?P<ws>\s+)
  | (?P<comm>\#[^\n]*|//[^\n]*)
  | (?P<num>0[xX][0-9a-fA-F_']+|0[bB][01_']+|0[oO][0-7_]+|b[01][01_]*|\d+\.\d*(?:[eE][-+]?\d+)?|\d+(?:[eE][-+]?\d+)?)
  | (?P<str>"(?:[^"\\]|\\.)*"|'(?:[^'\\]|\\.)*')
  | (?P<ident>[A-Za-z_$][A-Za-z0-9_$]*)
  | (?P<op><<|>>|<=|>=|==|!=|&&|\|\||::|[-+*/%&|^~!<>?:()\[\],.])
""", re.VERBOSE)


class ExprError(ValueError):
    pass


def _dotted(e):
    if e[0] == "name":
        return e[1]
    if e[0] == "attr":
        base = _dotted(e[1])
        return f"{base}.{e[2]}" if base else None
    return None


def lex(text: str) -> List[tuple]:
    out, pos = [], 0
    while pos < len(text):
        m = TOKEN_RE.match(text, pos)
        if not m:
            raise ExprError(f"bad char {text[pos]!r} in {text!r}")
        pos = m.end()
        kind = m.lastgroup
        if kind in ("ws", "comm"):
            continue
        val = m.group()
        if kind == "str":
            val = bytes(val[1:-1], "utf-8").decode("unicode_escape")
            out.append(("str", val))
        elif kind == "num":
            lv = val.lower()
            val = val.replace("_", "").replace("'", "")
            if lv.startswith("b") and not lv.startswith("0b"):
                out.append(("num", int(val[1:], 2)))
            elif lv.startswith("0x"):
                out.append(("num", int(val, 16)))
            elif lv.startswith("0o"):
                out.append(("num", int(val, 8)))
            elif lv.startswith("0b"):
                out.append(("num", int(val, 2)))
            elif "." in val or "e" in lv:
                out.append(("num", float(val)))
            else:
                out.append(("num", int(val, 10)))
        else:
            out.append((kind, val))
    out.append(("eof", ""))
    return out


PREC = [("||",), ("&&",), ("|",), ("^",), ("&",), ("==", "!="), ("<", "<=", ">", ">="),
        ("<<", ">>"), ("+", "-"), ("*", "/", "%")]


class Parser:
    def __init__(self, text: str):
        self.toks = lex(text)
        self.i = 0

    def peek(self):
        return self.toks[self.i]

    def take(self):
        t = self.toks[self.i]
        self.i += 1
        return t

    def expect(self, val):
        t = self.take()
        if t[1] != val:
            raise ExprError(f"expected {val!r}, got {t[1]!r}")

    def parse(self):
        e = self.ternary()
        if self.peek()[0] != "eof":
            raise ExprError(f"trailing tokens at {self.peek()!r}")
        return e

    def ternary(self):
        c = self.binary(0)
        if self.peek()[1] == "?":
            self.take()
            a = self.ternary()
            self.expect(":")
            b = self.ternary()
            return cond(c, a, b)
        return c

    def binary(self, level):
        if level >= len(PREC):
            return self.unary()
        left = self.binary(level + 1)
        while True:
            t = self.peek()
            op = t[1]
            if t[0] == "ident" and op in ("and", "or"):
                op = {"and": "&&", "or": "||"}[op]
            if t[0] in ("op", "ident") and op in PREC[level]:
                self.take()
                right = self.binary(level + 1)
                left = bin_(op, left, right)
            else:
                return left

    def unary(self):
        t = self.peek()
        if t[0] == "op" and t[1] in ("-", "!", "~", "+"):
            op = t[1]
            self.take()
            return un(op, self.unary())
        if t[0] == "ident" and t[1] == "not":
            self.take()
            return un("!", self.unary())
        return self.postfix()

    def postfix(self):
        e = self.primary()
        while True:
            t = self.peek()
            if t[1] == ".":
                self.take()
                n = self.take()
                if n[0] != "ident":
                    raise ExprError("bad attribute")
                if n[1] == "as" and self.peek()[1] == "<":
                    self.take()
                    tn = self.take()
                    if tn[0] != "ident":
                        raise ExprError("bad cast type")
                    self.expect(">")
                    e = ("cast", e, tn[1])
                    continue
                e = attr(e, n[1])
            elif t[1] == "::":
                self.take()
                n = self.take()
                e = attr(e, n[1])
            elif t[0] == "ident" and t[1] == "as" and self.toks[self.i + 1][1] == "<":
                self.take(); self.take()
                tn = self.take()
                if tn[0] != "ident":
                    raise ExprError("bad cast type")
                self.expect(">")
                e = ("cast", e, tn[1])
            elif t[1] == "[":
                self.take()
                i = self.ternary()
                self.expect("]")
                e = idx(e, i)
            elif t[1] == "(" and e[0] in ("name", "attr", "idx"):
                self.take()
                args = []
                if self.peek()[1] != ")":
                    while True:
                        args.append(self.ternary())
                        if self.peek()[1] == ",":
                            self.take()
                            continue
                        break
                self.expect(")")
                fname = e[1] if e[0] == "name" else (_dotted(e) or "?")
                e = call(fname, args)
            else:
                return e

    def primary(self):
        t = self.take()
        if t[0] == "num":
            return num(t[1])
        if t[0] == "str":
            return s(t[1])
        if t[1] == "(":
            e = self.ternary()
            self.expect(")")
            return e
        if t[1] == "[":
            items = []
            if self.peek()[1] != "]":
                while True:
                    items.append(self.ternary())
                    if self.peek()[1] == ",":
                        self.take()
                        if self.peek()[1] == "]":
                            break
                        continue
                    break
            self.expect("]")
            return lst(items)
        if t[0] == "ident" and t[1] == "sizeof" and self.peek()[1] == "<":
            self.take()
            tn = self.take()
            self.expect(">")
            return ("sizeof", tn[1])
        if t[0] == "ident":
            if t[1] == "true":
                return num(1)
            if t[1] == "false":
                return num(0)
            return name(CANON_NAMES.get(t[1], t[1]))
        raise ExprError(f"unexpected token {t[1]!r}")


def parse(text: str):
    if text is None:
        return None
    if not isinstance(text, str):
        return text
    text = text.replace("\\n", " ").replace("\n", " ").strip()
    if not text:
        return None
    return Parser(text).parse()


# ------------------------------------------------------------- re-spelling

def _prec(e):
    if e[0] != "bin":
        return 100
    op = e[1]
    for i, ops in enumerate(PREC):
        if op in ops:
            return i
    return 100


def _need_paren(e, parent_prec, right=False):
    p = _prec(e)
    return p < parent_prec or (p == parent_prec and right and e[0] == "bin")


def render(e, style: str, names: Optional[dict] = None) -> str:
    """Render an AST in the dialect ``style`` in {ksy, hexpat, c, poke, lua, py}."""
    names = names or {}
    if isinstance(e, (int, float)):
        return str(e)
    if isinstance(e, str):
        return e
    return _render(e, style, names, 0, False)


def _render(e, style, names, prec, right):
    if e is None:
        return ""
    k = e[0]
    if k == "raw":
        # an expression the parser could not model: keep the author's text verbatim
        return e[1]
    if k == "num":
        v = e[1]
        if isinstance(v, float):
            return repr(v)
        if style in ("ksy", "poke") and v > 9:
            return hex(v)
        return str(v)
    if k == "str":
        return '"' + e[1].replace("\\", "\\\\").replace('"', '\\"') + '"'
    if k == "name":
        n = e[1]
        n = names.get(n, n)
        if n == "root":
            return {"ksy": "_root", "hexpat": "root", "c": "HfbRoot",
                    "poke": "root", "lua": "root", "py": "self._root"}[style]
        if n == "parent":
            return {"ksy": "_parent", "hexpat": "parent", "c": "HfbParent",
                    "poke": "parent", "lua": "parent", "py": "self._parent"}[style]
        if n == "this":
            return {"ksy": "_", "hexpat": "this", "c": "this", "poke": ".",
                    "lua": "self", "py": "self"}.get(style, "this")
        if n == "pos":
            return {"ksy": "_io.pos", "hexpat": "std::mem::tell()", "c": "FTell()",
                    "poke": "get_offset ()", "lua": "buffer:pos()", "py": "self._io.pos()"}[style]
        if n == "_index":
            return {"ksy": "_index", "hexpat": "std::core::array_index()",
                    "c": "HfbIndex", "poke": "i", "lua": "i", "py": "self._index"}.get(style, n)
        if n == "_":
            return {"ksy": "_", "hexpat": "hfb_raw_byte(0)", "c": "HfbRawByte(0)",
                    "poke": "byte @ (get_offset () - 1)", "lua": "buffer:byte()",
                    "py": "self._raw"}[style]
        return n
    if k == "attr":
        base, a = e[1], e[2]
        if style == "poke" and base == ("name", "."):
            return "." + a
        return f"{_render(base, style, names, 100, False)}.{a}"
    if k == "idx":
        if e[1] == ("name", "_"):
            i = _render(e[2], style, names, 0, False)
            return {"hexpat": f"hfb_raw_byte({i})", "c": f"HfbRawByte({i})",
                    "poke": f"byte @ (get_offset () - 1 + {i})",
                    "lua": f"buffer:byte({i})", "py": f"self._raw({i})",
                    "ksy": f"_[{i}]"}[style]
        return f"{_render(e[1], style, names, 100, False)}[{_render(e[2], style, names, 0, False)}]"
    if k == "call":
        f = e[1]
        args = [_render(a, style, names, 0, False) for a in e[2]]
        if f == "len":
            if style == "ksy":
                return (args[0] + ".size") if args else "0"
            return f"sizeof({args[0]})" if style == "c" else f"len({args[0]})"
        if f in ("sizeof", "len") and style == "c":
            return f"sizeof({args[0]})"
        return f"{f}(" + ", ".join(args) + ")"
    if k == "un":
        op = e[1]
        if op == "!" and style in ("ksy", "py"):
            op = "not "
        inner = _render(e[2], style, names, 11, False)
        return op + inner
    if k == "bin":
        op = e[1]
        if style in ("ksy", "py"):
            op = {"&&": "and", "||": "or"}.get(op, op)
        elif style in ("lua", "poke"):
            op = {"&&": "and", "||": "or", "!": "not"}.get(op, op)
        else:
            op = {"&&": "&&", "||": "||"}.get(op, op)
        l = _render(e[2], style, names, _prec(e), False)
        r = _render(e[3], style, names, _prec(e) + 1, True)
        out = f"{l} {op} {r}"
        if _need_paren(e, prec, right):
            out = f"({out})"
        return out
    if k == "cond":
        c = _render(e[1], style, names, 0, False)
        a = _render(e[2], style, names, 0, False)
        b = _render(e[3], style, names, 0, False)
        if style == "ksy":
            out = f"{c} ? {a} : {b}"
            return f"({out})" if prec > 0 else out
        if style in ("py",):
            return f"({a} if {c} else {b})"
        if style == "lua":
            return f"({c} and {a} or {b})"
        return f"({c} ? {a} : {b})"
    if k == "sizeof":
        return f"sizeof<{e[1]}>" if style == "ksy" else f"sizeof({e[1]})"
    if k == "cast":
        if style == "ksy":
            return f"{_render(e[1], style, names, 100, False)}.as<{e[2]}>"
        return _render(e[1], style, names, prec, right)
    if k == "list":
        return "[" + ", ".join(_render(x, style, names, 0, False) for x in e[1]) + "]"
    raise Unsupported(f"cannot render expr node {k}")


def names_in(e, acc=None) -> set:
    acc = acc if acc is not None else set()
    if isinstance(e, tuple):
        if e and e[0] == "name":
            acc.add(e[1])
        for x in e[1:]:
            names_in(x, acc)
    elif isinstance(e, list):
        for x in e:
            names_in(x, acc)
    return acc


def walk(e, fn):
    """Apply fn to every node, bottom-up; useful for field-renaming passes."""
    if isinstance(e, tuple):
        items = [walk(x, fn) for x in e[1:]]
        return fn((e[0], *items)) if items else fn(e)
    if isinstance(e, list):
        return [walk(x, fn) for x in e]
    return e
