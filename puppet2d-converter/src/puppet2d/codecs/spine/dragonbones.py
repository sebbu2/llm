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
    Paradigm,
    RigDocument,
    SlotNode,
    Timeline,
)


class DragonBonesCodec(BaseCodec):
    format_id = "dragonbones"
    display_name = "DragonBones Pro (_ske.json / 5.6)"
    software = "DragonBones Pro & Egret/Pixi/Phaser Runtimes"
    paradigm = Paradigm.SKELETAL
    extensions = ("_ske.json", ".db.json")
    description = "DragonBones 5.x skeletal JSON (armatures, bones, slots, skins, animations)."

    @classmethod
    def can_read(cls, path: Union[str, Path], raw_bytes: bytes) -> bool:
        p = str(path).lower()
        if p.endswith(("_ske.json", ".db.json")):
            return True
        try:
            data = json.loads(raw_bytes.decode("utf-8"))
            return isinstance(data, dict) and "armature" in data and isinstance(data["armature"], list)
        except Exception:
            return False

    def load(self, path: Union[str, Path]) -> RigDocument:
        p = Path(path)
        data = json.loads(p.read_text(encoding="utf-8"))
        armature = (data.get("armature") or [{}])[0]
        doc = RigDocument(
            name=data.get("name") or armature.get("name") or p.stem.replace("_ske", ""),
            source_format=self.format_id,
            paradigm=Paradigm.SKELETAL,
            version=str(data.get("version", data.get("dataVersion", "5.6"))),
            fps=int(armature.get("frameRate", 30)),
        )

        for b in armature.get("bone", []):
            tf = b.get("transform", {})
            doc.bones.append(
                BoneNode(
                    name=b["name"],
                    parent=b.get("parent"),
                    x=float(tf.get("x", 0.0)),
                    y=float(tf.get("y", 0.0)),
                    rotation=float(tf.get("skX", 0.0)),
                    scale_x=float(tf.get("scX", 1.0)),
                    scale_y=float(tf.get("scY", 1.0)),
                    length=float(b.get("length", 0.0)),
                )
            )

        for s in armature.get("slot", []):
            doc.slots.append(
                SlotNode(
                    name=s["name"],
                    bone=s.get("parent", "root"),
                    attachment=s.get("name"),
                )
            )

        for skin in armature.get("skin", []):
            for slot_entry in skin.get("slot", []):
                sname = slot_entry.get("name", "")
                for disp in slot_entry.get("display", []):
                    tf = disp.get("transform", {})
                    doc.attachments.append(
                        AttachmentDef(
                            slot_name=sname,
                            name=disp.get("name", sname),
                            x=float(tf.get("x", 0.0)),
                            y=float(tf.get("y", 0.0)),
                            rotation=float(tf.get("skX", 0.0)),
                            scale_x=float(tf.get("scX", 1.0)),
                            scale_y=float(tf.get("scY", 1.0)),
                        )
                    )

        fps = max(1, doc.fps)
        for anim in armature.get("animation", []):
            timelines = []
            dur = float(anim.get("duration", 30)) / fps
            for b_tl in anim.get("bone", []):
                bname = b_tl.get("name", "")
                t_cursor = 0.0
                rot_keys = []
                trans_keys = []
                for frame in b_tl.get("frame", []):
                    tf = frame.get("transform", {})
                    if "skX" in tf:
                        rot_keys.append(Keyframe(time=t_cursor, value=float(tf["skX"])))
                    if "x" in tf or "y" in tf:
                        trans_keys.append(Keyframe(time=t_cursor, value=[float(tf.get("x", 0.0)), float(tf.get("y", 0.0))]))
                    t_cursor += float(frame.get("duration", 1)) / fps
                if rot_keys:
                    timelines.append(Timeline(target=bname, property_name="rotate", keyframes=rot_keys))
                if trans_keys:
                    timelines.append(Timeline(target=bname, property_name="translate", keyframes=trans_keys))
            doc.animations.append(AnimationClip(name=anim.get("name", "idle"), duration=dur, fps=fps, timelines=timelines))

        return doc

    def save(self, doc: RigDocument, path: Union[str, Path]) -> Path:
        p = Path(path)
        p.parent.mkdir(parents=True, exist_ok=True)

        bones_out = []
        for b in doc.bones or [BoneNode(name="root")]:
            entry = {
                "name": b.name,
                "transform": {
                    "x": b.x,
                    "y": b.y,
                    "skX": b.rotation,
                    "skY": b.rotation,
                    "scX": b.scale_x,
                    "scY": b.scale_y,
                },
            }
            if b.parent:
                entry["parent"] = b.parent
            if b.length:
                entry["length"] = b.length
            bones_out.append(entry)

        slots_out = [{"name": s.name, "parent": s.bone, "displayIndex": 0} for s in doc.slots]

        skin_slots = []
        by_slot: dict[str, list] = {}
        for att in doc.attachments:
            by_slot.setdefault(att.slot_name, []).append(
                {
                    "name": att.name,
                    "type": "image",
                    "transform": {
                        "x": att.x,
                        "y": att.y,
                        "skX": att.rotation,
                        "skY": att.rotation,
                        "scX": att.scale_x,
                        "scY": att.scale_y,
                    },
                }
            )
        for sname, displays in by_slot.items():
            skin_slots.append({"name": sname, "display": displays})

        fps = max(1, doc.fps)
        anims_out = []
        for anim in doc.animations:
            bone_tls = []
            by_bone: dict[str, list[Keyframe]] = {}
            for tl in anim.timelines:
                if tl.property_name == "rotate":
                    by_bone[tl.target] = tl.keyframes
            for bname, kfs in by_bone.items():
                frames = []
                for idx, kf in enumerate(kfs):
                    next_t = kfs[idx + 1].time if idx + 1 < len(kfs) else anim.duration
                    dur_frames = max(1, int(round((next_t - kf.time) * fps)))
                    frames.append({"duration": dur_frames, "transform": {"skX": kf.value, "skY": kf.value}})
                bone_tls.append({"name": bname, "frame": frames})
            anims_out.append(
                {
                    "name": anim.name,
                    "duration": max(1, int(round(anim.duration * fps))),
                    "playTimes": 0,
                    "bone": bone_tls,
                }
            )

        payload = {
            "frameRate": fps,
            "name": doc.name,
            "version": "5.5",
            "dataVersion": "5.6",
            "compatibleVersion": "5.5",
            "armature": [
                {
                    "type": "Armature",
                    "frameRate": fps,
                    "name": "Armature",
                    "bone": bones_out,
                    "slot": slots_out,
                    "skin": [{"name": "default", "slot": skin_slots}],
                    "animation": anims_out,
                }
            ],
        }
        p.write_text(json.dumps(payload, indent=4, ensure_ascii=False), encoding="utf-8")
        return p
