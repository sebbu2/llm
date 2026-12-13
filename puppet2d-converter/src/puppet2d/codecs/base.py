from __future__ import annotations
from abc import ABC, abstractmethod
from pathlib import Path
from typing import Tuple, Union
from ..ir.models import Paradigm, RigDocument


class BaseCodec(ABC):
    format_id: str = ""
    display_name: str = ""
    software: str = ""
    paradigm: Paradigm = Paradigm.MESH_DEFORM
    extensions: Tuple[str, ...] = ()
    description: str = ""

    @classmethod
    def can_read(cls, path: Union[str, Path], raw_bytes: bytes) -> bool:
        p = str(path).lower()
        return any(p.endswith(ext.lower()) for ext in cls.extensions)

    @abstractmethod
    def load(self, path: Union[str, Path]) -> RigDocument:
        raise NotImplementedError

    @abstractmethod
    def save(self, doc: RigDocument, path: Union[str, Path]) -> Path:
        raise NotImplementedError

    @classmethod
    def validate(cls, path: Union[str, Path]) -> Tuple[bool, str]:
        p = Path(path)
        if not p.exists():
            return False, f"File not found: {p}"
        if p.stat().st_size == 0:
            return False, f"File is empty: {p}"
        try:
            codec = cls()
            doc = codec.load(p)
            if doc.paradigm == Paradigm.MESH_DEFORM and not (doc.parameters or doc.deformers or doc.extra_meta):
                return False, f"Parsed {cls.format_id} contains no parameters or deformers"
            if doc.paradigm == Paradigm.SKELETAL and not (doc.bones or doc.slots):
                return False, f"Parsed {cls.format_id} contains no bones or slots"
            return True, f"Valid {cls.display_name} rig ({doc.name})"
        except Exception as exc:
            return False, f"Validation failed for {cls.display_name}: {exc}"
