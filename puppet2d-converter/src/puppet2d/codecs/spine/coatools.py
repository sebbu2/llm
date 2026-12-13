from __future__ import annotations
import json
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


class CoaToolsCodec(BaseCodec):
    format_id = "coatools"
    display_name = "Blender CoaTools Cutout JSON (.coa.json)"
    software = "Blender Cutout Animation Tools (coa_tools2)"
    paradigm = Paradigm.SKELETAL
    extensions = (".coa.json",)
    description = "Blender 2D cutout animation JSON (nodes, bones, sprites, z-order, animations)."

    @classmethod
    def can_read(cls, path: Union[str, Path], raw_bytes: bytes) -> bool:
        p = str(path).lower()
        if p.endswith(".coa.json"):
            return True
        try:
            data = json.loads(raw_bytes.decode("utf-8"))
            return isinstance(data, dict) and "nodes" in data and isinstance(data["nodes"], list) and any(
                n.get("type") in ("BONE", "SPRITE", "SLOT") for n in data["nodes"]
            )
        except Exception:
            return False

    def load(self, path: Union[str, Path]) -> RigDocument:
        p = Path(path)
        data = json.loads(p.read_text(encoding="utf-8"))
        doc = RigDocument(
            name=data.get("name", p.stem.replace(".coa", "")),
            source_format=self.format_id,
            paradigm=Paradigm.SKELETAL,
        )
        for node in data.get("nodes", []):
            ntype = node.get("type")
            if ntype == "BONE":
                pos = node.get("position", [0.0, 0.0])
                doc.bones.append(
                    BoneNode(
                        name=node["name"],
                        parent=node.get("parent"),
                        x=float(pos[0]),
                        y=float(pos[1]),
                        rotation=float(node.get("rotation", 0.0)),
                    )
                )
            elif ntype in ("SPRITE", "SLOT"):
                sname = node["name"]
                bone = node.get("parent", "root")
                doc.slots.append(SlotNode(name=sname, bone=bone, attachment=sname))
                doc.attachments.append(AttachmentDef(slot_name=sname, name=sname))

        for anim in data.get("animations", []):
            doc.animations.append(AnimationClip(name=anim.get("name", "Action")))
        return doc

    def save(self, doc: RigDocument, path: Union[str, Path]) -> Path:
        p = Path(path)
        p.parent.mkdir(parents=True, exist_ok=True)
        nodes = []
        for b in doc.bones or [BoneNode(name="root")]:
            nodes.append(
                {
                    "name": b.name,
                    "type": "BONE",
                    "parent": b.parent,
                    "position": [b.x, b.y],
                    "rotation": b.rotation,
                }
            )
        for idx, s in enumerate(doc.slots):
            nodes.append(
                {
                    "name": s.name,
                    "type": "SPRITE",
                    "parent": s.bone,
                    "z": idx,
                    "resource_path": f"sprites/{s.attachment or s.name}.png",
                }
            )
        payload = {
            "name": doc.name,
            "nodes": nodes,
            "animations": [{"name": a.name, "length": a.duration} for a in doc.animations],
        }
        p.write_text(json.dumps(payload, indent=4, ensure_ascii=False), encoding="utf-8")
        return p
