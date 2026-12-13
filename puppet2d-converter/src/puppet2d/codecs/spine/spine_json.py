from __future__ import annotations
import json
from pathlib import Path
from typing import Union
from ..base import BaseCodec
from ...ir.models import (
    AnimationClip,
    AttachmentDef,
    BoneNode,
    Keyframe,
    MeshData,
    Paradigm,
    RigDocument,
    SlotNode,
    Timeline,
)


class SpineJsonCodec(BaseCodec):
    format_id = "spine"
    display_name = "Esoteric Spine 2D (.json)"
    software = "Esoteric Spine 2D (3.8 – 4.3)"
    paradigm = Paradigm.SKELETAL
    extensions = (".spine.json", ".spinejson")
    description = "Spine 2D skeleton JSON (bones, slots, skins, mesh attachments, keyframed animations)."

    @classmethod
    def can_read(cls, path: Union[str, Path], raw_bytes: bytes) -> bool:
        p = str(path).lower()
        if p.endswith((".spine.json", ".spinejson")):
            return True
        try:
            data = json.loads(raw_bytes.decode("utf-8"))
            return isinstance(data, dict) and "skeleton" in data and "bones" in data
        except Exception:
            return False

    def load(self, path: Union[str, Path]) -> RigDocument:
        p = Path(path)
        data = json.loads(p.read_text(encoding="utf-8"))
        skel = data.get("skeleton", {})
        doc = RigDocument(
            name=p.stem.replace(".spine", ""),
            source_format=self.format_id,
            paradigm=Paradigm.SKELETAL,
            version=str(skel.get("spine", "4.2.0")),
            fps=int(skel.get("fps", 30)),
            canvas_width=int(skel.get("width", 1024)),
            canvas_height=int(skel.get("height", 1024)),
        )

        for b in data.get("bones", []):
            doc.bones.append(
                BoneNode(
                    name=b["name"],
                    parent=b.get("parent"),
                    x=float(b.get("x", 0.0)),
                    y=float(b.get("y", 0.0)),
                    rotation=float(b.get("rotation", 0.0)),
                    scale_x=float(b.get("scaleX", 1.0)),
                    scale_y=float(b.get("scaleY", 1.0)),
                    length=float(b.get("length", 0.0)),
                )
            )

        for s in data.get("slots", []):
            doc.slots.append(
                SlotNode(
                    name=s["name"],
                    bone=s.get("bone", "root"),
                    attachment=s.get("attachment"),
                    color=s.get("color", "ffffffff"),
                    blend=s.get("blend", "normal"),
                )
            )

        skins = data.get("skins", [])
        if isinstance(skins, dict):
            skin_iter = [{"name": k, "attachments": v} for k, v in skins.items()]
        else:
            skin_iter = skins

        for skin in skin_iter:
            if skin.get("name") != "default" and doc.attachments:
                continue
            for slot_name, att_map in skin.get("attachments", {}).items():
                for att_name, att_info in att_map.items():
                    atype = att_info.get("type", "region")
                    mesh = None
                    if atype == "mesh":
                        verts_raw = att_info.get("vertices", [])
                        uvs_raw = att_info.get("uvs", [])
                        verts = [(verts_raw[i], verts_raw[i + 1]) for i in range(0, len(verts_raw) - 1, 2)]
                        uvs = [(uvs_raw[i], uvs_raw[i + 1]) for i in range(0, len(uvs_raw) - 1, 2)]
                        mesh = MeshData(
                            name=att_name,
                            vertices=verts,
                            uvs=uvs,
                            triangles=list(att_info.get("triangles", [])),
                        )
                    doc.attachments.append(
                        AttachmentDef(
                            slot_name=slot_name,
                            name=att_name,
                            attachment_type=atype,
                            x=float(att_info.get("x", 0.0)),
                            y=float(att_info.get("y", 0.0)),
                            rotation=float(att_info.get("rotation", 0.0)),
                            scale_x=float(att_info.get("scaleX", 1.0)),
                            scale_y=float(att_info.get("scaleY", 1.0)),
                            width=int(att_info.get("width", 64)),
                            height=int(att_info.get("height", 64)),
                            mesh=mesh,
                        )
                    )

        for anim_name, anim_body in data.get("animations", {}).items():
            timelines = []
            max_t = 0.0
            for bone_name, prop_map in anim_body.get("bones", {}).items():
                for prop_name, keys in prop_map.items():
                    kfs = []
                    for k in keys:
                        t = float(k.get("time", 0.0))
                        max_t = max(max_t, t)
                        if prop_name == "rotate":
                            val = float(k.get("value", k.get("angle", 0.0)))
                        elif prop_name in ("translate", "scale"):
                            val = [float(k.get("x", 0.0)), float(k.get("y", 0.0))]
                        else:
                            val = k
                        kfs.append(Keyframe(time=t, value=val, curve=str(k.get("curve", "linear"))))
                    timelines.append(Timeline(target=bone_name, property_name=prop_name, keyframes=kfs))
            doc.animations.append(AnimationClip(name=anim_name, duration=max_t or 1.0, fps=doc.fps, timelines=timelines))

        return doc

    def save(self, doc: RigDocument, path: Union[str, Path]) -> Path:
        p = Path(path)
        p.parent.mkdir(parents=True, exist_ok=True)

        bones_out = []
        for b in doc.bones or [BoneNode(name="root")]:
            entry = {
                "name": b.name,
                "x": b.x,
                "y": b.y,
                "rotation": b.rotation,
                "scaleX": b.scale_x,
                "scaleY": b.scale_y,
            }
            if b.parent:
                entry["parent"] = b.parent
            if b.length:
                entry["length"] = b.length
            bones_out.append(entry)

        slots_out = []
        for s in doc.slots:
            s_entry = {"name": s.name, "bone": s.bone}
            if s.attachment:
                s_entry["attachment"] = s.attachment
            if s.color != "ffffffff":
                s_entry["color"] = s.color
            if s.blend != "normal":
                s_entry["blend"] = s.blend
            slots_out.append(s_entry)

        default_attachments: dict[str, dict] = {}
        for att in doc.attachments:
            slot_dict = default_attachments.setdefault(att.slot_name, {})
            att_body: dict = {
                "x": att.x,
                "y": att.y,
                "rotation": att.rotation,
                "scaleX": att.scale_x,
                "scaleY": att.scale_y,
                "width": att.width,
                "height": att.height,
            }
            if att.attachment_type == "mesh" and att.mesh:
                att_body["type"] = "mesh"
                att_body["vertices"] = [c for pt in att.mesh.vertices for c in pt]
                att_body["uvs"] = [c for uv in att.mesh.uvs for c in uv]
                att_body["triangles"] = att.mesh.triangles
            slot_dict[att.name] = att_body

        animations_out = {}
        for anim in doc.animations:
            bones_anim: dict[str, dict] = {}
            for tl in anim.timelines:
                b_dict = bones_anim.setdefault(tl.target, {})
                kf_list = []
                for kf in tl.keyframes:
                    if tl.property_name == "rotate":
                        kf_list.append({"time": kf.time, "value": kf.value})
                    elif tl.property_name in ("translate", "scale") and isinstance(kf.value, (list, tuple)):
                        kf_list.append({"time": kf.time, "x": kf.value[0], "y": kf.value[1]})
                if kf_list:
                    b_dict[tl.property_name] = kf_list
            animations_out[anim.name] = {"bones": bones_anim}

        payload = {
            "skeleton": {
                "hash": "",
                "spine": "4.2.0",
                "x": 0.0,
                "y": 0.0,
                "width": doc.canvas_width,
                "height": doc.canvas_height,
                "fps": doc.fps,
                "images": "./images/",
            },
            "bones": bones_out,
            "slots": slots_out,
            "skins": [{"name": "default", "attachments": default_attachments}],
            "animations": animations_out,
        }
        p.write_text(json.dumps(payload, indent=4, ensure_ascii=False), encoding="utf-8")
        return p
