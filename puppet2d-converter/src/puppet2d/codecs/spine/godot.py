from __future__ import annotations
import re
from pathlib import Path
from typing import Union
from ..base import BaseCodec
from ...ir.models import (
    AnimationClip,
    AttachmentDef,
    BoneNode,
    Paradigm,
    RigDocument,
    SlotNode,
)


class GodotSkeleton2DCodec(BaseCodec):
    format_id = "godot"
    display_name = "Godot Engine 4 Skeleton2D Scene (.tscn)"
    software = "Godot Engine 3.x / 4.x (Skeleton2D + Bone2D + Polygon2D)"
    paradigm = Paradigm.SKELETAL
    extensions = (".tscn",)
    description = "Godot 4 text scene (.tscn) with Skeleton2D, Bone2D hierarchy, Polygon2D/Sprite2D parts, and AnimationPlayer."

    @classmethod
    def can_read(cls, path: Union[str, Path], raw_bytes: bytes) -> bool:
        p = str(path).lower()
        if p.endswith(".tscn"):
            return True
        return b"[gd_scene" in raw_bytes[:128]

    def load(self, path: Union[str, Path]) -> RigDocument:
        p = Path(path)
        text = p.read_text(encoding="utf-8")
        doc = RigDocument(
            name=p.stem,
            source_format=self.format_id,
            paradigm=Paradigm.SKELETAL,
            version="4.0",
        )
        node_header_re = re.compile(r'^\[node name="([^"]+)" type="([^"]+)"(?: parent="([^"]*)")?\]', re.MULTILINE)
        blocks = list(node_header_re.finditer(text))
        for idx, match in enumerate(blocks):
            n_name, n_type, n_parent = match.group(1), match.group(2), match.group(3)
            start = match.end()
            end = blocks[idx + 1].start() if idx + 1 < len(blocks) else len(text)
            body = text[start:end]

            pos_m = re.search(r"position\s*=\s*Vector2\(\s*([-0-9.eE+]+)\s*,\s*([-0-9.eE+]+)\s*\)", body)
            rot_m = re.search(r"rotation\s*=\s*([-0-9.eE+]+)", body)
            x = float(pos_m.group(1)) if pos_m else 0.0
            y = float(pos_m.group(2)) if pos_m else 0.0
            rot_deg = (float(rot_m.group(1)) * 57.29577951308232) if rot_m else 0.0

            if n_type == "Bone2D":
                parent_bone = n_parent.split("/")[-1] if (n_parent and n_parent != "Skeleton2D") else None
                doc.bones.append(BoneNode(name=n_name, parent=parent_bone, x=x, y=y, rotation=rot_deg))
            elif n_type in ("Polygon2D", "Sprite2D"):
                parent_bone = n_parent.split("/")[-1] if n_parent else "root"
                doc.slots.append(SlotNode(name=n_name, bone=parent_bone, attachment=n_name))
                doc.attachments.append(AttachmentDef(slot_name=n_name, name=n_name))
            elif n_type == "Animation":
                doc.animations.append(AnimationClip(name=n_name))
        return doc

    def save(self, doc: RigDocument, path: Union[str, Path]) -> Path:
        p = Path(path)
        p.parent.mkdir(parents=True, exist_ok=True)
        lines = [
            "[gd_scene format=3]",
            "",
            f'[node name="{doc.name}" type="Node2D"]',
            "",
            '[node name="Skeleton2D" type="Skeleton2D" parent="."]',
            "",
        ]

        bone_paths: dict[str, str] = {}
        bones = doc.bones or [BoneNode(name="root")]
        for b in bones:
            if b.parent and b.parent in bone_paths:
                parent_str = bone_paths[b.parent]
                bone_paths[b.name] = f"{parent_str}/{b.name}"
            else:
                parent_str = "Skeleton2D"
                bone_paths[b.name] = f"Skeleton2D/{b.name}"
            rot_rad = b.rotation / 57.29577951308232
            lines.append(f'[node name="{b.name}" type="Bone2D" parent="{parent_str}"]')
            lines.append(f"position = Vector2({b.x}, {b.y})")
            lines.append(f"rotation = {rot_rad:.6f}")
            lines.append(f"scale = Vector2({b.scale_x}, {b.scale_y})")
            lines.append("")

        for s in doc.slots:
            parent_str = bone_paths.get(s.bone, "Skeleton2D")
            lines.append(f'[node name="{s.name}" type="Polygon2D" parent="{parent_str}"]')
            lines.append("")

        p.write_text("\n".join(lines), encoding="utf-8")
        return p
