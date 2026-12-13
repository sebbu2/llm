from __future__ import annotations
from pathlib import Path
from typing import Dict, List, Optional, Tuple, Type, Union

from .codecs.base import BaseCodec
from .codecs.live2d.cubism import Live2DCubismCodec
from .codecs.live2d.inochi import Inochi2DCodec
from .codecs.live2d.ayagami import AyagamiCodec
from .codecs.live2d.ayatsuri import Ayatsuri2DCodec
from .codecs.spine.spine_json import SpineJsonCodec
from .codecs.spine.dragonbones import DragonBonesCodec
from .codecs.spine.spriter import SpriterCodec
from .codecs.spine.creature2d import Creature2DCodec
from .codecs.spine.coatools import CoaToolsCodec
from .codecs.spine.godot import GodotSkeleton2DCodec
from .ir.models import Paradigm, RigDocument
from .ir.bridge import bridge_mesh_to_skeletal, bridge_skeletal_to_mesh


CODEC_REGISTRY: Dict[str, Type[BaseCodec]] = {
    c.format_id: c
    for c in [
        Live2DCubismCodec,
        Inochi2DCodec,
        AyagamiCodec,
        Ayatsuri2DCodec,
        SpineJsonCodec,
        DragonBonesCodec,
        SpriterCodec,
        Creature2DCodec,
        CoaToolsCodec,
        GodotSkeleton2DCodec,
    ]
}


class ConversionParadigmError(ValueError):
    """Raised when converting between Mesh-Deformation and Skeletal formats without allow_cross_paradigm=True."""


def get_codec(format_id: str) -> BaseCodec:
    key = format_id.lower().strip()
    if key not in CODEC_REGISTRY:
        raise ValueError(f"Unsupported format '{format_id}'. Available: {', '.join(CODEC_REGISTRY.keys())}")
    return CODEC_REGISTRY[key]()


def detect_codec(path: Union[str, Path]) -> BaseCodec:
    p = Path(path)
    if not p.exists():
        raise FileNotFoundError(f"Input file not found: {p}")
    raw = p.read_bytes()
    for codec_cls in CODEC_REGISTRY.values():
        if any(str(p).lower().endswith(ext) for ext in codec_cls.extensions):
            return codec_cls()
    for codec_cls in CODEC_REGISTRY.values():
        if codec_cls.can_read(p, raw):
            return codec_cls()
    raise ValueError(f"Could not auto-detect 2D rigging format for: {p}")


def convert_document(
    doc: RigDocument,
    target_format: str,
    allow_cross_paradigm: bool = True,
) -> RigDocument:
    target_codec = get_codec(target_format)
    if doc.paradigm != target_codec.paradigm:
        if not allow_cross_paradigm:
            raise ConversionParadigmError(
                f"Cannot convert {doc.source_format} ({doc.paradigm.value}) to "
                f"{target_codec.format_id} ({target_codec.paradigm.value}) without allow_cross_paradigm=True."
            )
        if doc.paradigm == Paradigm.MESH_DEFORM and target_codec.paradigm == Paradigm.SKELETAL:
            return bridge_mesh_to_skeletal(doc)
        return bridge_skeletal_to_mesh(doc)
    return doc


def convert_file(
    source_path: Union[str, Path],
    target_path: Union[str, Path],
    target_format: Optional[str] = None,
    source_format: Optional[str] = None,
    allow_cross_paradigm: bool = True,
    validate_output: bool = True,
) -> Path:
    src_codec = get_codec(source_format) if source_format else detect_codec(source_path)

    if target_format:
        dst_codec = get_codec(target_format)
    else:
        dst_str = str(target_path).lower()
        matched = None
        for c_cls in CODEC_REGISTRY.values():
            if any(dst_str.endswith(ext) for ext in c_cls.extensions):
                matched = c_cls()
                break
        if matched is None:
            raise ValueError(f"Cannot infer target format from '{target_path}'. Pass target_format explicitly.")
        dst_codec = matched

    doc = src_codec.load(source_path)
    converted_doc = convert_document(doc, dst_codec.format_id, allow_cross_paradigm=allow_cross_paradigm)
    out_file = dst_codec.save(converted_doc, target_path)

    if validate_output:
        ok, msg = dst_codec.validate(out_file)
        if not ok:
            raise IOError(f"Output validation failed: {msg}")

    return out_file


def validate_file(path: Union[str, Path], format_id: Optional[str] = None) -> Tuple[bool, str]:
    p = Path(path)
    if not p.exists():
        return False, f"File does not exist: {p}"
    if p.stat().st_size == 0:
        return False, f"File is empty: {p}"
    try:
        codec = get_codec(format_id) if format_id else detect_codec(p)
        return codec.validate(p)
    except Exception as exc:
        return False, str(exc)


def list_supported_formats() -> List[dict]:
    return [
        {
            "format_id": c.format_id,
            "display_name": c.display_name,
            "software": c.software,
            "paradigm": c.paradigm.value,
            "extensions": list(c.extensions),
            "description": c.description,
        }
        for c in CODEC_REGISTRY.values()
    ]
