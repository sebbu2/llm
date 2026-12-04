"""Hex Format Bridge - intermediate representation for binary structure schemas.

The IR is deliberately small: it models what every one of the target tools can
express (struct, primitive, array, switch, enum, conditional field, computed
field, seek, string) rather than the union of all their features.  Anything a
tool can express but the IR cannot is recorded as ``ext`` metadata so that a
converter can warn instead of silently dropping it.
"""

from __future__ import annotations

from dataclasses import dataclass, field, asdict, is_dataclass
from typing import Any, Dict, List, Optional

# Canonical primitive names -> (size in bytes, signed, float)
PRIMS = {
    "u1": (1, False, False), "u2": (2, False, False), "u4": (4, False, False),
    "u8": (8, False, False), "s1": (1, True, False), "s2": (2, True, False),
    "s4": (4, True, False), "s8": (8, True, False),
    "f4": (4, False, True), "f8": (8, False, True),
    "bool": (1, False, False),
}

ALIASES = {
    # Kaitai
    "u1": "u1", "u2": "u2", "u4": "u4", "u8": "u8",
    "s1": "s1", "s2": "s2", "s4": "s4", "s8": "s8",
    "f4": "f4", "f8": "f8", "bool": "bool",
    # C / 010 Editor
    "uint8": "u1", "uint16": "u2", "uint32": "u4", "uint64": "u8",
    "int8": "s1", "int16": "s2", "int32": "s4", "int64": "s8",
    "float": "f4", "double": "f8", "byte": "u1", "ubyte": "u1",
    "uchar": "u1", "char": "u1", "short": "s2", "ushort": "u2",
    "int": "s4", "uint": "u4", "long": "s8", "ulong": "u8",
    "UCHAR": "u1", "USHORT": "u2", "UINT": "u4", "ULONG": "u4",
    "UINT64": "u8", "BYTE": "u1", "WORD": "u2", "DWORD": "u4",
    "QWORD": "u8", "ULONGLONG": "u8", "LONG": "s4", "BOOL": "u1",
    # ImHex
    "u8": "u1", "u16": "u2", "u32": "u4", "u64": "u8",
    "s8": "s1", "s16": "s2", "s32": "s4", "s64": "s8",
    "float": "f4", "double": "f8",
    # GNU poke
    "uint8": "u1", "uint16": "u2", "uint32": "u4", "uint64": "u8",
    "int8": "s1", "int16": "s2", "int32": "s4", "int64": "s8",
    "offset<uint8,B>": "u1",
}

# ImHex numeric spellings are u8/u16/... ; Kaitai are u1/u2/...  Because both
# use "u8" with different meaning, the parsers do their own mapping instead of
# relying on ALIASES for those two.


@dataclass
class Type:
    kind: str                       # prim | named | array | switch | str | bytes | bits
    name: str = ""                  # prim or named type name
    endian: Optional[str] = None    # "le" | "be"
    elem: Optional["Type"] = None   # array element
    count: Any = None               # Expr or None
    until: Any = None               # Expr or None (Kaitai repeat-until)
    on: Any = None                  # switch expression
    cases: Dict[str, "Type"] = field(default_factory=dict)
    default: Optional["Type"] = None
    size: Any = None                # bytes/str size expression
    terminator: Optional[int] = None
    encoding: Optional[str] = None
    width: Optional[int] = None     # bits
    raw: Optional[str] = None       # original spelling, for round-trip fidelity

    def is_prim(self) -> bool:
        return self.kind == "prim" and self.name in PRIMS


@dataclass
class Repeat:
    count: Any = None
    until: Any = None
    eager: bool = True


@dataclass
class Field:
    name: Optional[str] = None
    type: Optional[Type] = None
    size: Any = None                # for byte blobs
    if_: Any = None                 # condition expression
    repeat: Optional[Repeat] = None
    offset: Any = None              # seek before reading
    value: Any = None               # computed field
    enum: Optional[str] = None
    doc: Optional[str] = None
    encoding: Optional[str] = None
    terminator: Optional[int] = None
    process: Optional[str] = None   # zlib / rot13 / ...
    raw: Optional[str] = None
    ext: Dict[str, Any] = field(default_factory=dict)


@dataclass
class Struct:
    name: str
    fields: List[Field] = field(default_factory=list)
    doc: Optional[str] = None
    endian: Optional[str] = None
    ext: Dict[str, Any] = field(default_factory=dict)


@dataclass
class Enum:
    name: str
    base: str = "u1"
    entries: Dict[str, int] = field(default_factory=dict)
    ext: Dict[str, Any] = field(default_factory=dict)


@dataclass
class Schema:
    id: str
    title: str = ""
    endian: str = "le"
    types: Dict[str, Struct] = field(default_factory=dict)
    enums: Dict[str, Enum] = field(default_factory=dict)
    imports: List[str] = field(default_factory=list)
    doc: str = ""
    meta: Dict[str, Any] = field(default_factory=dict)
    root: Optional[str] = None
    source_lang: str = ""
    warnings: List[str] = field(default_factory=list)
    # 010 Editor function table: name -> {"params": [(type, name)],
    # "body": source text}.  Calls are inlined at parse time, so functions
    # that place fields are not lost; nothing here is emitted downstream.
    funcs: Dict[str, Any] = field(default_factory=dict)

    def struct(self, name: str) -> Optional[Struct]:
        return self.types.get(name)

    def add(self, s: Struct):
        self.types[s.name] = s
        return s


def to_dict(obj):
    if is_dataclass(obj):
        d = {k: to_dict(v) for k, v in asdict(obj).items()}
        return d
    if isinstance(obj, dict):
        return {k: to_dict(v) for k, v in obj.items()}
    if isinstance(obj, (list, tuple)):
        return [to_dict(v) for v in obj]
    return obj


def prim_size(name: str) -> int:
    return PRIMS.get(name, (1, False, False))[0]
