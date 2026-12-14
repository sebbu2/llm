"""Reference interpreter for the IR.

Every converter in this project is judged by one question: does the emitted
schema still describe the same bytes?  Rather than shelling out to eight GUI
applications, we parse the sample with the IR and compare the resulting field
tree before and after a conversion.  The interpreter also gives us a way to
test schemas for tools we cannot install in this sandbox.
"""

from __future__ import annotations

import struct
from dataclasses import dataclass, field
from typing import Any, Dict, List, Optional

from . import ir
from .errors import Unsupported

# safety net against until-conditions that never match; exported so tests
# can lower it instead of waiting out five million iterations
MAX_REPEAT_ITEMS = 5_000_000


@dataclass
class Node:
    name: str
    type: str
    value: Any = None
    offset: int = 0
    size: int = 0
    children: List["Node"] = field(default_factory=list)
    enum_name: Optional[str] = None
    doc: Optional[str] = None
    endian: Optional[str] = None   # byte order the value was read with (editing)
    scope: Any = None              # the Scope this node was parsed into (until conditions)
    errors: List[str] = field(default_factory=list)  # tolerant-parse diagnostics (root)

    def get(self, name):
        for c in self.children:
            if c.name == name:
                return c
        return None

    def __getitem__(self, name):
        n = self.get(name)
        if n is None:
            raise KeyError(name)
        return n.value

    def flat(self, prefix=""):
        path = f"{prefix}.{self.name}" if prefix else self.name
        yield path, self
        for c in self.children:
            yield from c.flat(path)

    def to_dict(self):
        d = {"name": self.name, "type": self.type, "offset": self.offset, "size": self.size}
        if self.children:
            d["children"] = [c.to_dict() for c in self.children]
        else:
            v = self.value
            d["value"] = v.hex() if isinstance(v, (bytes, bytearray)) else v
        if self.enum_name:
            d["enum"] = self.enum_name
        return d


class Reader:
    def __init__(self, data: bytes):
        self.data = data
        self.pos = 0

    def read(self, n: int) -> bytes:
        if self.pos + n > len(self.data):
            raise EOFError(f"need {n} bytes at {self.pos}, have {len(self.data) - self.pos}")
        b = self.data[self.pos:self.pos + n]
        self.pos += n
        return b

    def at(self, n: int, size: int) -> bytes:
        return self.data[n:n + size]

    def seek(self, n: int):
        self.pos = n


class Scope:
    def __init__(self, interp: "Interpreter", node: Node, parent=None):
        self.interp = interp
        self.node = node
        self.parent = parent
        self.vars: Dict[str, Any] = {}

    def get(self, name):
        if name in self.vars:
            return self.vars[name]
        if self.parent is not None:
            return self.parent.get(name)
        return self.interp.globals.get(name, 0)


class Interpreter:
    def __init__(self, schema: ir.Schema, data: bytes, collect_errors: bool = False):
        self.schema = schema
        self.r = Reader(data)
        self.data = data
        self.globals: Dict[str, Any] = {}
        # tolerant mode: a field that fails becomes an "error" node in the
        # tree (and an entry in self.errors) instead of aborting the parse,
        # so a broken template still shows how far it got
        self.collect_errors = collect_errors
        self.errors: List[str] = []

    # -- expression evaluation -------------------------------------------------
    def ev(self, e, scope: Scope):
        if e is None:
            return None
        k = e[0]
        if k == "num":
            return e[1]
        if k == "str":
            return e[1]
        if k == "name":
            n = e[1]
            if n == "root":
                return scope.node
            if n == "parent":
                return scope.node
            if n == "pos":
                return self.r.pos
            if n == "_index":
                return scope.get("_index")
            return scope.get(n)
        if k == "attr":
            base = self.ev(e[1], scope)
            return self.attr(base, e[2])
        if k == "idx":
            base = self.ev(e[1], scope)
            i = int(self.ev(e[2], scope))
            if isinstance(base, (bytes, bytearray)):
                return base[i]
            if isinstance(base, Node):
                return base.children[i]
            return base[i]
        if k == "call":
            f, args = e[1], [self.ev(a, scope) for a in e[2]]
            if f in ("len", "sizeof"):
                v = args[0]
                if isinstance(v, (bytes, bytearray, str, list)):
                    return len(v)
                if isinstance(v, Node):
                    return v.size
                return 0
            if f in ("min", "max", "abs"):
                return {"min": min, "max": max, "abs": abs}[f](*args)
            raise Unsupported(f"runtime function {f}()")
        if k == "un":
            v = self.ev(e[2], scope)
            return {"-": lambda x: -x, "!": lambda x: 0 if x else 1, "~": lambda x: ~int(x), "+": lambda x: x}[e[1]](v)
        if k == "bin" and e[1] in ("==", "!=", "<", "<=", ">", ">="):
            a, b = self.ev(e[2], scope), self.ev(e[3], scope)
            if isinstance(a, (bytes, bytearray)) and isinstance(b, str):
                a = bytes(a).decode("latin-1").rstrip("\x00")
            elif isinstance(b, (bytes, bytearray)) and isinstance(a, str):
                b = bytes(b).decode("latin-1").rstrip("\x00")
            op = e[1]
            if op == "==":
                return int(a == b)
            if op == "!=":
                return int(a != b)
            # ordering only makes sense within one type; mixed types never match
            try:
                return int({"<": a < b, "<=": a <= b, ">": a > b, ">=": a >= b}[op])
            except TypeError:
                return 0
        if k == "bin":
            op = e[1]
            if op == "&&":
                return 1 if (self.ev(e[2], scope) and self.ev(e[3], scope)) else 0
            if op == "||":
                return 1 if (self.ev(e[2], scope) or self.ev(e[3], scope)) else 0
            a, b = self.ev(e[2], scope), self.ev(e[3], scope)
            f = {"+": lambda a, b: a + b, "-": lambda a, b: a - b, "*": lambda a, b: a * b,
                 "/": lambda a, b: a // b if isinstance(a, int) and isinstance(b, int) else a / b,
                 "%": lambda a, b: a % b, "<<": lambda a, b: int(a) << int(b),
                 ">>": lambda a, b: int(a) >> int(b), "&": lambda a, b: int(a) & int(b),
                 "|": lambda a, b: int(a) | int(b), "^": lambda a, b: int(a) ^ int(b),
                 "==": lambda a, b: int(a == b), "!=": lambda a, b: int(a != b),
                 "<": lambda a, b: int(a < b), "<=": lambda a, b: int(a <= b),
                 ">": lambda a, b: int(a > b), ">=": lambda a, b: int(a >= b)}[op]
            return f(a, b)
        if k == "cond":
            return self.ev(e[2], scope) if self.ev(e[1], scope) else self.ev(e[3], scope)
        if k == "sizeof":
            st = self.schema.struct(e[1])
            return 0
        if k == "cast":
            return self.ev(e[1], scope)
        if k == "list":
            return [self.ev(x, scope) for x in e[1]]
        raise Unsupported(f"eval {k}")

    def attr(self, base, name):
        if isinstance(base, Node):
            if name in ("size", "_sizeof"):
                return base.size
            if name == "pos":
                return base.offset
            n = base.get(name)
            if n is not None:
                return n.value
            return 0
        if isinstance(base, dict):
            return base.get(name, 0)
        return 0

    # -- decoding --------------------------------------------------------------
    def read_prim(self, name: str, endian: str):
        size, signed, isf = ir.PRIMS[name]
        if isf:
            fmt = ("<" if endian == "le" else ">") + ("f" if size == 4 else "d")
        else:
            fmt = ("<" if endian == "le" else ">") + {1: "b" if signed else "B", 2: "h" if signed else "H",
                                                     4: "i" if signed else "I", 8: "q" if signed else "Q"}[size]
        raw = self.r.read(size)
        return struct.unpack(fmt, raw)[0]

    def _record_error(self, parent: Node, where: str, start: int, e) -> None:
        """Tolerant mode: pin the failure to its place in the file and the
        template, leave an error node in the tree, and keep going."""
        msg = (f"{where}: {type(e).__name__}: {e} "
               f"(bytes {start}..{self.r.pos} of the region)")
        self.errors.append(msg)
        parent.children.append(Node(f"!error:{where}", "error",
                                    f"{type(e).__name__}: {e}", start,
                                    max(self.r.pos - start, 0)))

    def parse_struct(self, st: ir.Struct, endian: str, name: str, parent: Scope = None) -> Node:
        node = Node(name=name, type=st.name, offset=self.r.pos)
        scope = Scope(self, node, parent)
        node.scope = scope
        for f in st.fields:
            field_start = self.r.pos
            try:
                self.parse_field(f, scope, endian, node)
            except EOFError:
                if f.ext.get("optional"):
                    break
                if self.collect_errors:
                    self._record_error(node, f"{st.name}.{f.name or '<anon>'}",
                                       field_start, EOFError("unexpected end of data"))
                    break
                raise
            except Exception as e:
                if not self.collect_errors:
                    raise
                self._record_error(node, f"{st.name}.{f.name or '<anon>'}", field_start, e)
                # the cursor may be anywhere now; the next field starts from
                # there, so one bad field does not hide the rest of the tree
                continue
        node.size = self.r.pos - node.offset
        return node

    def parse_field(self, f: ir.Field, scope: Scope, endian: str, parent: Node):
        start = self.r.pos
        if f.offset is not None:
            self.r.seek(int(self.ev(f.offset, scope)))
            start = self.r.pos
        if f.if_ is not None and not self.ev(f.if_, scope):
            return
        if f.value is not None:
            v = self.ev(f.value, scope)
            n = Node(f.name or "", "value", v, start, 0)
            parent.children.append(n)
            if f.name:
                scope.vars[f.name] = v
            return

        rep = f.repeat
        if rep is not None:
            items = []
            count = int(self.ev(rep.count, scope)) if rep.count is not None else None
            i = 0
            while True:
                if count is not None and i >= count:
                    break
                if rep.count is None and self.r.pos >= len(self.data):
                    break
                try:
                    item_node = self.parse_one(f, scope, endian, i)
                except Exception as e:
                    if not self.collect_errors:
                        raise
                    self._record_error(scope.node, f"{scope.node.type}.{f.name or '<anon>'}[{i}]",
                                       self.r.pos, e)
                    break
                items.append(item_node)
                i += 1
                if rep.until is not None:
                    us = item_node.scope or scope
                    us.vars["_index"] = i - 1
                    us.vars["_"] = item_node.value if item_node.children == [] else item_node
                    if self.ev(rep.until, us):
                        break
                if i > MAX_REPEAT_ITEMS:
                    msg = (f"runaway array in {scope.node.type}.{f.name or '<anon>'}: "
                           f"stopped after {i} items (bytes {start}..{self.r.pos} "
                           f"of the region); the until condition never matched")
                    if self.collect_errors:
                        self.errors.append(msg)
                        items.append(Node(f"!error:{f.name or 'array'}[{i}]", "error",
                                          msg, self.r.pos, 0))
                        break
                    raise Unsupported(msg)
            arr = Node(f.name or "", "array", None, start, self.r.pos - start, items)
            parent.children.append(arr)
            if f.name:
                scope.vars[f.name] = arr
            return

        n = self.parse_one(f, scope, endian, None, start=start)
        parent.children.append(n)
        if f.name:
            v = n.value if not n.children else n
            scope.vars[f.name] = v

    def parse_one(self, f: ir.Field, scope: Scope, endian: str, index, start=None) -> Node:
        start = self.r.pos if start is None else start
        t = f.type
        name = f.name or ""
        if t is None:
            # raw byte blob declared with size only
            size = int(self.ev(f.size, scope)) if f.size is not None else 0
            raw = self.r.read(size)
            return Node(name, "bytes", raw, start, size)

        if t.kind == "prim":
            e = t.endian or endian
            v = self.read_prim(t.name, e)
            n = Node(name, t.name, v, start, ir.prim_size(t.name))
            n.endian = e
        elif t.kind == "str":
            enc = f.encoding or t.encoding or "utf-8"
            term = f.terminator if f.terminator is not None else t.terminator
            if t.size is not None:
                raw = self.r.read(int(self.ev(t.size, scope)))
            elif f.size is not None:
                raw = self.r.read(int(self.ev(f.size, scope)))
            elif term is not None:
                buf = bytearray()
                while True:
                    b = self.r.read(1)[0]
                    if b == term:
                        break
                    buf.append(b)
                raw = bytes(buf)
            else:
                raw = self.r.read(len(self.data) - self.r.pos)
            v = raw.decode(enc, "replace") if enc != "ascii" else raw.decode("latin-1")
            n = Node(name, "str", v, start, len(raw))
        elif t.kind == "bytes":
            size = 0
            if t.size is None and f.size is None:
                raw = self.r.read(len(self.data) - self.r.pos)
                return Node(name, "bytes", raw, start, len(raw))
            if t.size is not None:
                size = int(self.ev(t.size, scope))
            elif f.size is not None:
                size = int(self.ev(f.size, scope))
            raw = self.r.read(size)
            n = Node(name, "bytes", raw, start, size)
        elif t.kind == "bits":
            width = t.width or 8
            total = (width + 7) // 8
            raw = self.r.read(total)
            v = int.from_bytes(raw, "little" if (t.endian or endian) == "le" else "big")
            n = Node(name, t.name or "bits", v, start, total)
        elif t.kind == "named":
            st = self.schema.struct(t.name)
            if st is None:
                raise Unsupported(f"undefined type {t.name}")
            n = self.parse_struct(st, t.endian or st.endian or endian, name or t.name, scope)
        elif t.kind == "array":
            items = []
            count = int(self.ev(t.count, scope)) if t.count is not None else None
            i = 0
            while True:
                if count is not None and i >= count:
                    break
                if count is None and self.r.pos >= len(self.data):
                    break
                sub = ir.Field(name=name, type=t.elem, encoding=f.encoding)
                try:
                    item = self.parse_one(sub, scope, endian, i)
                except Exception as e:
                    if not self.collect_errors:
                        raise
                    self._record_error(scope.node, f"{scope.node.type}.{name}[{i}]",
                                       self.r.pos, e)
                    break
                items.append(item)
                i += 1
                if t.until is not None:
                    # ir.Field carries no scope; the parsed node does
                    us = item.scope or scope
                    us.vars["_index"] = i - 1
                    us.vars["_"] = item.value if item.children == [] else item
                    if self.ev(t.until, us):
                        break
                if i > MAX_REPEAT_ITEMS:
                    msg = (f"runaway array in {scope.node.type}.{name}: "
                           f"stopped after {i} items (bytes {start}..{self.r.pos} "
                           f"of the region); the until condition never matched")
                    if self.collect_errors:
                        self.errors.append(msg)
                        items.append(Node(f"!error:{name}[{i}]", "error",
                                          msg, self.r.pos, 0))
                        break
                    raise Unsupported(msg)
            n = Node(name, "array", None, start, self.r.pos - start, items)
        elif t.kind == "switch":
            on = self.ev(t.on, scope)
            if isinstance(on, (bytes, bytearray)):
                on = bytes(on).decode("latin-1").rstrip("\x00")
            chosen = None
            for k, ct in t.cases.items():
                if isinstance(k, str):
                    if str(on) == k:
                        chosen = ct
                        break
                elif k == on:
                    chosen = ct
                    break
            if chosen is None:
                chosen = t.default
            if chosen is None:
                skip = t.size if t.size is not None else f.size
                if skip is not None:
                    raw = self.r.read(int(self.ev(skip, scope)))
                    n = Node(name, "bytes", raw, start, len(raw))
                else:
                    n = Node(name, "unknown", None, start, 0)
            else:
                sub = ir.Field(name=name, type=chosen, encoding=f.encoding)
                n = self.parse_one(sub, scope, endian, index)
                n.type = chosen.name or chosen.kind
        else:
            raise Unsupported(f"type kind {t.kind}")

        if f.enum and isinstance(n.value, int):
            n.enum_name = f.enum
        if f.doc:
            n.doc = f.doc
        return n

    def run(self, type_name: str = None) -> Node:
        name = type_name or self.schema.root or next(iter(self.schema.types))
        st = self.schema.struct(name)
        if st is None:
            raise Unsupported(f"root type {name} missing")
        return self.parse_struct(st, self.schema.endian, name)


def parse(schema: ir.Schema, data: bytes, type_name: str = None,
          collect_errors: bool = False) -> Node:
    interp = Interpreter(schema, data, collect_errors=collect_errors)
    root = interp.run(type_name)
    root.errors = list(interp.errors)
    return root


def flatten(node: Node) -> Dict[str, Any]:
    out = {}
    for path, n in node.flat():
        out[path] = n.value if not n.children else f"<{n.type}:{len(n.children)}>"
    return out
