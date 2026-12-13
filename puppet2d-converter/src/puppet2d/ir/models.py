from __future__ import annotations
from dataclasses import dataclass, field
from enum import Enum
from typing import Any, Dict, List, Optional, Tuple


class Paradigm(str, Enum):
    MESH_DEFORM = "mesh_deform"
    SKELETAL = "skeletal"


@dataclass
class TextureRef:
    path: str
    width: int = 1024
    height: int = 1024
    encoding: str = "png"
    raw_bytes: Optional[bytes] = None


@dataclass
class MeshData:
    name: str
    texture_index: int = 0
    vertices: List[Tuple[float, float]] = field(default_factory=list)
    uvs: List[Tuple[float, float]] = field(default_factory=list)
    triangles: List[int] = field(default_factory=list)
    weights: List[Dict[str, float]] = field(default_factory=list)
    opacity: float = 1.0
    z_index: int = 0


@dataclass
class DeformerNode:
    id: str
    name: str
    node_type: str = "Part"
    parent_id: Optional[str] = None
    position: Tuple[float, float] = (0.0, 0.0)
    rotation: float = 0.0
    scale: Tuple[float, float] = (1.0, 1.0)
    opacity: float = 1.0
    mesh: Optional[MeshData] = None
    children: List[str] = field(default_factory=list)


@dataclass
class ParameterBinding:
    target_id: str
    property_name: str
    min_output: float = -1.0
    max_output: float = 1.0


@dataclass
class ParameterDef:
    id: str
    name: str
    group: str = "Default"
    min_value: float = -1.0
    default_value: float = 0.0
    max_value: float = 1.0
    bindings: List[ParameterBinding] = field(default_factory=list)


@dataclass
class PhysicsGroup:
    id: str
    name: str
    input_params: List[str] = field(default_factory=list)
    output_params: List[str] = field(default_factory=list)
    damping: float = 0.8
    frequency: float = 2.0


@dataclass
class PoseGroup:
    name: str
    part_ids: List[str] = field(default_factory=list)


@dataclass
class BoneNode:
    name: str
    parent: Optional[str] = None
    x: float = 0.0
    y: float = 0.0
    rotation: float = 0.0
    scale_x: float = 1.0
    scale_y: float = 1.0
    length: float = 0.0


@dataclass
class SlotNode:
    name: str
    bone: str
    attachment: Optional[str] = None
    color: str = "ffffffff"
    blend: str = "normal"


@dataclass
class AttachmentDef:
    slot_name: str
    name: str
    attachment_type: str = "region"
    x: float = 0.0
    y: float = 0.0
    rotation: float = 0.0
    scale_x: float = 1.0
    scale_y: float = 1.0
    width: int = 64
    height: int = 64
    mesh: Optional[MeshData] = None


@dataclass
class Keyframe:
    time: float
    value: Any
    curve: str = "linear"


@dataclass
class Timeline:
    target: str
    property_name: str
    keyframes: List[Keyframe] = field(default_factory=list)


@dataclass
class AnimationClip:
    name: str
    duration: float = 1.0
    fps: int = 30
    timelines: List[Timeline] = field(default_factory=list)


@dataclass
class RigDocument:
    name: str = "UntitledRig"
    source_format: str = "unknown"
    paradigm: Paradigm = Paradigm.MESH_DEFORM
    version: str = "1.0.0"
    fps: int = 30
    canvas_width: int = 1024
    canvas_height: int = 1024
    textures: List[TextureRef] = field(default_factory=list)

    deformers: List[DeformerNode] = field(default_factory=list)
    parameters: List[ParameterDef] = field(default_factory=list)
    physics: List[PhysicsGroup] = field(default_factory=list)
    poses: List[PoseGroup] = field(default_factory=list)

    bones: List[BoneNode] = field(default_factory=list)
    slots: List[SlotNode] = field(default_factory=list)
    attachments: List[AttachmentDef] = field(default_factory=list)
    animations: List[AnimationClip] = field(default_factory=list)

    extra_meta: Dict[str, Any] = field(default_factory=dict)
