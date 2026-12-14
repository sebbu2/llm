"""Headless core of the explorer.

The GUI (hfb/guiapp.py) is a thin tkinter layer; everything that can be tested
without a display lives here.  A Session holds the file bytes, the templates
loaded into it (built-in or in any of the twelve dialects, all through
hfb.convert.to_ir), the regions parsed so far, and an undo stack.  Parsing a
template over a byte range reuses the reference interpreter unchanged: the
range is sliced out and handed to hfb.engine.parse, which is what makes nested
exploration trivial -- parse the TAR, take the payload field of one member,
parse that slice with the GZIP template, take its payload, parse with JPEG.
"""

from __future__ import annotations

import bz2
import gzip
import lzma
import os
import re
import zlib
from dataclasses import dataclass, field
from typing import Dict, List, Optional

from . import builtin, datatypes, digest, ir
from .convert import to_ir
from .engine import Node, parse as engine_parse


@dataclass
class Region:
    name: str
    offset: int
    size: int
    template: str
    root: Node
    # tolerant-parse diagnostics, with byte offsets translated to the file
    errors: List[str] = field(default_factory=list)


@dataclass
class Edit:
    offset: int
    old: bytes
    new: bytes
    note: str = ""


class Session:
    def __init__(self, data: bytes, path: str = ""):
        self.data = bytearray(data)
        self.path = path
        self.templates: Dict[str, ir.Schema] = {}
        self.regions: List[Region] = []
        self.undo_stack: List[Edit] = []
        self.load_builtins()

    # ------------------------------------------------------------ templates
    def load_builtins(self):
        for name, text in builtin.templates().items():
            try:
                self.add_template(name, text, "kaitai")
            except Exception:
                pass  # a broken built-in must not stop the GUI from opening

    def add_template(self, name: str, text: str, lang: str = "kaitai",
                     source: str = "<memory>") -> ir.Schema:
        sch = to_ir(text, lang, source)
        self.templates[name] = sch
        return sch

    def add_template_file(self, path: str, lang: str = None) -> ir.Schema:
        text = open(path, encoding="utf-8", errors="replace").read()
        if lang is None:
            ext = os.path.splitext(path)[1].lower()
            from .cli import EXT_LANG
            lang = EXT_LANG.get(ext, "kaitai")
        name = os.path.splitext(os.path.basename(path))[0]
        return self.add_template(name, text, lang, path)

    # -------------------------------------------------------------- parsing
    @staticmethod
    def _to_file_offsets(messages: List[str], base: int) -> List[str]:
        """Region-relative 'bytes a..b' in error texts become file offsets."""
        out = []
        for msg in messages:
            out.append(re.sub(r"bytes (\d+)\.\.(\d+)",
                              lambda m: f"file bytes 0x{base + int(m.group(1)):x}"
                                        f"..0x{base + int(m.group(2)):x}", msg))
        return out

    def parse(self, template: str, offset: int = 0, size: int = None,
              strict: bool = False) -> Region:
        if template not in self.templates:
            raise ValueError(f"template {template!r} is not loaded")
        if offset < 0 or offset >= len(self.data):
            raise ValueError(f"offset {offset} is outside the file")
        end = len(self.data) if size is None else min(len(self.data), offset + size)
        data = bytes(self.data[offset:end])
        try:
            # tolerant by default: broken fields become error nodes and the
            # tree still shows how far the template got; strict=True raises
            node = engine_parse(self.templates[template], data,
                                collect_errors=not strict)
        except Exception as e:
            # pin the failure to an absolute file offset when the message
            # carries one ("bytes a..b" from the loops, "at n" from Reader)
            m = re.search(r"bytes (\d+)", str(e)) or re.search(r"\bat (\d+)", str(e))
            at = offset + int(m.group(1)) if m else offset
            raise type(e)(f"{template} at file offset 0x{at:x} "
                          f"(template {template!r}): {e}") from e
        region = Region(f"{template}@0x{offset:x}", offset, end - offset, template, node)
        region.errors = self._to_file_offsets(node.errors, offset)
        self.regions = [r for r in self.regions
                        if not (r.template == template and r.offset == offset)]
        self.regions.append(region)
        return region

    # ---------------------------------------------------------------- bytes
    def node_slice(self, region: Region, node: Node) -> bytes:
        return bytes(self.data[region.offset + node.offset:
                               region.offset + node.offset + node.size])

    def selection_slice(self, offset: int, size: int) -> bytes:
        return bytes(self.data[offset:offset + size])

    # -------------------------------------------------------------- editing
    def patch(self, offset: int, new: bytes, note: str = "") -> Edit:
        if offset < 0 or offset + len(new) > len(self.data):
            raise ValueError("patch falls outside the file")
        old = bytes(self.data[offset:offset + len(new)])
        self.data[offset:offset + len(new)] = new
        edit = Edit(offset, old, bytes(new), note)
        self.undo_stack.append(edit)
        return edit

    def undo(self) -> Optional[Edit]:
        if not self.undo_stack:
            return None
        edit = self.undo_stack.pop()
        self.data[edit.offset:edit.offset + len(edit.new)] = edit.old
        return edit

    def save(self, path: str = None):
        path = path or self.path
        if not path:
            raise ValueError("no file name; use save(path)")
        with open(path, "wb") as fh:
            fh.write(bytes(self.data))
        self.path = path

    def set_value(self, region: Region, node: Node, text: str, endian: str = None) -> Edit:
        """Write a new value for one leaf field, converting `text` back to
        bytes under the field's own type."""
        off = region.offset + node.offset
        t = node.type
        e = endian or node.endian or "le"
        if t in ("u1", "u2", "u4", "u8", "s1", "s2", "s4", "s8"):
            size, signed = ir.PRIMS[t][0], ir.PRIMS[t][1]
            raw = datatypes.encode_text(("s" if signed else "u") + str(size * 8) + e,
                                        text, size=node.size)
        elif t in ("f4", "f8"):
            raw = datatypes.encode_text(("f32" if t == "f4" else "f64") + e,
                                        text, size=node.size)
        elif t == "bool":
            raw = datatypes.encode_text("u8le", text, size=node.size)
        elif t == "str":
            raw = text.encode("utf-8")
            if len(raw) > node.size:
                raise ValueError(f"text needs {len(raw)} bytes, the field holds {node.size}")
            raw = raw + b"\x00" * (node.size - len(raw))
        elif t == "bytes":
            raw = bytes.fromhex("".join(c for c in text if c.isalnum()))
            if len(raw) != node.size:
                raise ValueError(f"expected {node.size} bytes, got {len(raw)}")
        else:
            raise ValueError(f"cannot set a value on a {t} node; edit its leaf fields")
        return self.patch(off, raw, f"{node.name} = {text}")

    # ---------------------------------------------------------- inspection
    def enum_name(self, region: Region, node: Node) -> Optional[str]:
        if not node.enum_name:
            return None
        sch = self.templates.get(region.template)
        if not sch:
            return None
        e = sch.enums.get(node.enum_name)
        if not e:
            return None
        for name, val in e.entries.items():
            if val == node.value:
                return name
        return None

    # ----------------------------------------------------------- transforms
    def decompress(self, data: bytes, method: str) -> bytes:
        fns = {
            "zlib": zlib.decompress,
            "gzip": gzip.decompress,
            "deflate": lambda d: zlib.decompress(d, -15),
            "bz2": bz2.decompress,
            "lzma": lzma.decompress,
        }
        if method not in fns:
            raise ValueError(f"unknown compression {method!r}")
        return fns[method](data)

    def compress(self, data: bytes, method: str) -> bytes:
        fns = {
            "zlib": lambda d: zlib.compress(d),
            "gzip": lambda d: gzip.compress(d),
            "deflate": lambda d: zlib.compress(d)[2:-4],
            "bz2": bz2.compress,
            "lzma": lzma.compress,
        }
        if method not in fns:
            raise ValueError(f"unknown compression {method!r}")
        return fns[method](data)

    def decrypt(self, data: bytes, spec: dict) -> bytes:
        """`spec` carries algorithm, key, iv and how they are spelled; the
        fields may come straight from the parsed file (the GUI maps them)."""
        from . import crypto
        klen = {"aes-128": 16, "aes-192": 24, "aes-256": 32}.get(
            spec.get("algorithm", ""), 32)
        key = crypto.load_secret(spec["key"], key_len=klen,
                                 salt=spec.get("salt", b"hfb"),
                                 iterations=spec.get("iterations", 100000))
        iv = crypto.load_secret(spec["iv"]) if spec.get("iv") else None
        return crypto.transform(data, spec["algorithm"], key, iv,
                                decrypt=spec.get("decrypt", True),
                                padding=spec.get("padding", "pkcs7"))

    def verify(self, data: bytes, algo: str, expected: str):
        return digest.verify(data, algo, expected)

    def guess_templates(self) -> List[str]:
        return builtin.guess(bytes(self.data))
