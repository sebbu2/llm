from __future__ import annotations
import json
from pathlib import Path
from typing import Union
from ..base import BaseCodec
from ...ir.models import (
    AnimationClip,
    AttachmentDef,
    BoneNode,
    MeshData,
    Paradigm,
    RigDocument,
    SlotNode,
)


class Creature2DCodec(BaseCodec):
    format_id = "creature2d"
    display_name = "Kestrel Moon Creature 2D (.creature.json)"
    software = "Creature 2D Procedural Bone + Mesh Animation Tool"
    paradigm = Paradigm.SKELETAL
    extensions = (".creature.json",)
    description = "Creature 2D JSON export (mesh topology, skeleton hierarchy, and procedural bone/mesh animations)."

    @classmethod
    def can_read(cls, path: Union[str, Path], raw_bytes: bytes) -> bool:
        p = str(path).lower()
        if p.endswith(".creature.json"):
            return True
        try:
            data = json.loads(raw_bytes.decode("utf-8"))
            return isinstance(data, dict) and "mesh" in data and "skeleton" in data and "animation" in data
        except Exception:
            return False

    def load(self, path: Union[str, Path]) -> RigDocument:
        p = Path(path)
        data = json.loads(p.read_text(encoding="utf-8"))
        doc = RigDocument(
            name=p.stem.replace(".creature", ""),
            source_format=self.format_id,
            paradigm=Paradigm.SKELETAL,
            version="2.0",
        )
        skel = data.get("skeleton", {})
        for bname, binfo in skel.items():
            rest_start = binfo.get("restParentMat", [0.0, 0.0])
            doc.bones.append(
                BoneNode(
                    name=bname,
                    parent=binfo.get("parent"),
                    x=float(binfo.get("x", rest_start[0] if len(rest_start) >= 2 else 0.0)),
                    y=float(binfo.get("y", rest_start[1] if len(rest_start) >= 2 else 0.0)),
                    rotation=float(binfo.get("rotation", 0.0)),
                )
            )

        mesh_sec = data.get("mesh", {})
        regions = mesh_sec.get("regions", {})
        for rname, rinfo in regions.items():
            bone = rinfo.get("bone", doc.bones[0].name if doc.bones else "root")
            doc.slots.append(SlotNode(name=rname, bone=bone, attachment=rname))
            doc.attachments.append(
                AttachmentDef(
                    slot_name=rname,
                    name=rname,
                    attachment_type="mesh",
                    mesh=MeshData(name=rname),
                )
            )

        for aname in data.get("animation", {}).keys():
            doc.animations.append(AnimationClip(name=aname))

        return doc

    def save(self, doc: RigDocument, path: Union[str, Path]) -> Path:
        p = Path(path)
        p.parent.mkdir(parents=True, exist_ok=True)
        skel_out = {}
        for b in doc.bones or [BoneNode(name="root")]:
            skel_out[b.name] = {
                "parent": b.parent,
                "x": b.x,
                "y": b.y,
                "rotation": b.rotation,
                "restParentMat": [b.x, b.y],
            }
        regions_out = {
            s.name: {"bone": s.bone, "start_pt_index": 0, "end_pt_index": 0}
            for s in doc.slots
        }
        anims_out = {
            a.name: {"bones": {}, "meshes": {}, "uv_swaps": {}}
            for a in (doc.animations or [AnimationClip(name="default")])
        }
        payload = {
            "mesh": {"points": [], "uvs": [], "indices": [], "regions": regions_out},
            "skeleton": skel_out,
            "animation": anims_out,
        }
        p.write_text(json.dumps(payload, indent=4, ensure_ascii=False), encoding="utf-8")
        return p
