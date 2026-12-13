from __future__ import annotations
import json
import xml.etree.ElementTree as ET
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


class SpriterCodec(BaseCodec):
    format_id = "spriter"
    display_name = "BrashMonkey Spriter (.scml XML / .scon JSON)"
    software = "BrashMonkey Spriter Pro & Construct/MonoGame Runtimes"
    paradigm = Paradigm.SKELETAL
    extensions = (".scml", ".scon")
    description = "Spriter XML (.scml) and JSON (.scon) hierarchical bone & mainline/timeline animation format."

    @classmethod
    def can_read(cls, path: Union[str, Path], raw_bytes: bytes) -> bool:
        p = str(path).lower()
        if p.endswith((".scml", ".scon")):
            return True
        if b"<spriter_data" in raw_bytes[:512]:
            return True
        try:
            data = json.loads(raw_bytes.decode("utf-8"))
            return isinstance(data, dict) and "scon_version" in data and "entity" in data
        except Exception:
            return False

    def _load_scml(self, text: str, fallback_name: str) -> RigDocument:
        root = ET.fromstring(text)
        entity = root.find("entity")
        doc = RigDocument(
            name=(entity.get("name") if entity is not None else None) or fallback_name,
            source_format=self.format_id,
            paradigm=Paradigm.SKELETAL,
            version=root.get("scml_version", "1.0"),
        )
        if entity is None:
            return doc

        first_anim = entity.find("animation")
        bone_id_to_name: dict[str, str] = {}
        if first_anim is not None:
            mainline = first_anim.find("mainline")
            first_key = mainline.find("key") if mainline is not None else None
            tl_map = {tl.get("id"): tl for tl in first_anim.findall("timeline")}
            if first_key is not None:
                for bref in first_key.findall("bone_ref"):
                    bid = bref.get("id", "")
                    tl_id = bref.get("timeline", "")
                    tl = tl_map.get(tl_id)
                    bname = (tl.get("name") if tl is not None else None) or f"bone_{bid}"
                    bone_id_to_name[bid] = bname
                    parent_bid = bref.get("parent")
                    parent_name = bone_id_to_name.get(parent_bid) if parent_bid is not None else None
                    k_el = tl.find("key") if tl is not None else None
                    b_el = k_el.find("bone") if k_el is not None else None
                    doc.bones.append(
                        BoneNode(
                            name=bname,
                            parent=parent_name,
                            x=float(b_el.get("x", 0.0)) if b_el is not None else 0.0,
                            y=float(b_el.get("y", 0.0)) if b_el is not None else 0.0,
                            rotation=float(b_el.get("angle", 0.0)) if b_el is not None else 0.0,
                            scale_x=float(b_el.get("scale_x", 1.0)) if b_el is not None else 1.0,
                            scale_y=float(b_el.get("scale_y", 1.0)) if b_el is not None else 1.0,
                        )
                    )
                for oref in first_key.findall("object_ref"):
                    tl_id = oref.get("timeline", "")
                    tl = tl_map.get(tl_id)
                    sname = (tl.get("name") if tl is not None else None) or f"slot_{tl_id}"
                    parent_bid = oref.get("parent")
                    bone_name = bone_id_to_name.get(parent_bid, "root")
                    doc.slots.append(SlotNode(name=sname, bone=bone_name, attachment=sname))
                    doc.attachments.append(AttachmentDef(slot_name=sname, name=sname))

        for anim_el in entity.findall("animation"):
            dur_ms = float(anim_el.get("length", 1000))
            tls = []
            for tl_el in anim_el.findall("timeline"):
                if tl_el.get("object_type") == "bone":
                    bname = tl_el.get("name", "bone")
                    rot_kfs = []
                    for k_el in tl_el.findall("key"):
                        t_sec = float(k_el.get("time", 0)) / 1000.0
                        b_el = k_el.find("bone")
                        if b_el is not None and "angle" in b_el.attrib:
                            rot_kfs.append(Keyframe(time=t_sec, value=float(b_el.get("angle", 0.0))))
                    if rot_kfs:
                        tls.append(Timeline(target=bname, property_name="rotate", keyframes=rot_kfs))
            doc.animations.append(AnimationClip(name=anim_el.get("name", "idle"), duration=dur_ms / 1000.0, timelines=tls))

        return doc

    def _load_scon(self, text: str, fallback_name: str) -> RigDocument:
        data = json.loads(text)
        entities = data.get("entity", [])
        entity = entities[0] if entities else {}
        doc = RigDocument(
            name=entity.get("name", fallback_name),
            source_format=self.format_id,
            paradigm=Paradigm.SKELETAL,
            version=str(data.get("scon_version", "1.0")),
        )
        anims = entity.get("animation", [])
        if anims:
            first_anim = anims[0]
            tl_by_id = {str(tl["id"]): tl for tl in first_anim.get("timeline", [])}
            keys = first_anim.get("mainline", {}).get("key", [])
            bone_id_map: dict[str, str] = {}
            if keys:
                first_key = keys[0]
                for bref in first_key.get("bone_ref", []):
                    bid = str(bref["id"])
                    tl = tl_by_id.get(str(bref["timeline"]), {})
                    bname = tl.get("name", f"bone_{bid}")
                    bone_id_map[bid] = bname
                    parent_id = str(bref["parent"]) if "parent" in bref else None
                    k_list = tl.get("key", [])
                    b_pose = k_list[0].get("bone", {}) if k_list else {}
                    doc.bones.append(
                        BoneNode(
                            name=bname,
                            parent=bone_id_map.get(parent_id) if parent_id else None,
                            x=float(b_pose.get("x", 0.0)),
                            y=float(b_pose.get("y", 0.0)),
                            rotation=float(b_pose.get("angle", 0.0)),
                            scale_x=float(b_pose.get("scale_x", 1.0)),
                            scale_y=float(b_pose.get("scale_y", 1.0)),
                        )
                    )
                for oref in first_key.get("object_ref", []):
                    tl = tl_by_id.get(str(oref["timeline"]), {})
                    sname = tl.get("name", f"slot_{oref['id']}")
                    parent_id = str(oref.get("parent", ""))
                    doc.slots.append(SlotNode(name=sname, bone=bone_id_map.get(parent_id, "root"), attachment=sname))
                    doc.attachments.append(AttachmentDef(slot_name=sname, name=sname))
        return doc

    def load(self, path: Union[str, Path]) -> RigDocument:
        p = Path(path)
        text = p.read_text(encoding="utf-8")
        if text.lstrip().startswith("<") or p.suffix.lower() == ".scml":
            return self._load_scml(text, p.stem)
        return self._load_scon(text, p.stem)

    def save(self, doc: RigDocument, path: Union[str, Path]) -> Path:
        p = Path(path)
        p.parent.mkdir(parents=True, exist_ok=True)
        bones = doc.bones or [BoneNode(name="root")]
        bone_idx = {b.name: idx for idx, b in enumerate(bones)}

        if p.suffix.lower() == ".scon":
            timelines = []
            bone_refs = []
            for idx, b in enumerate(bones):
                bref = {"id": idx, "timeline": idx}
                if b.parent and b.parent in bone_idx:
                    bref["parent"] = bone_idx[b.parent]
                bone_refs.append(bref)
                timelines.append(
                    {
                        "id": idx,
                        "name": b.name,
                        "object_type": "bone",
                        "key": [
                            {
                                "id": 0,
                                "time": 0,
                                "bone": {
                                    "x": b.x,
                                    "y": b.y,
                                    "angle": b.rotation,
                                    "scale_x": b.scale_x,
                                    "scale_y": b.scale_y,
                                },
                            }
                        ],
                    }
                )
            obj_refs = []
            for s_idx, s in enumerate(doc.slots):
                tl_id = len(bones) + s_idx
                oref = {"id": s_idx, "timeline": tl_id, "z_index": s_idx}
                if s.bone in bone_idx:
                    oref["parent"] = bone_idx[s.bone]
                obj_refs.append(oref)
                timelines.append(
                    {
                        "id": tl_id,
                        "name": s.name,
                        "key": [{"id": 0, "time": 0, "object": {"folder": 0, "file": s_idx}}],
                    }
                )
            payload = {
                "scon_version": "1.0",
                "generator": "puppet2d-converter",
                "entity": [
                    {
                        "id": 0,
                        "name": doc.name,
                        "animation": [
                            {
                                "id": 0,
                                "name": doc.animations[0].name if doc.animations else "idle",
                                "length": int((doc.animations[0].duration if doc.animations else 1.0) * 1000),
                                "mainline": {"key": [{"id": 0, "time": 0, "bone_ref": bone_refs, "object_ref": obj_refs}]},
                                "timeline": timelines,
                            }
                        ],
                    }
                ],
            }
            p.write_text(json.dumps(payload, indent=4, ensure_ascii=False), encoding="utf-8")
            return p

        root = ET.Element("spriter_data", scml_version="1.0", generator="puppet2d-converter")
        folder = ET.SubElement(root, "folder", id="0", name="default")
        for s_idx, s in enumerate(doc.slots):
            ET.SubElement(folder, "file", id=str(s_idx), name=f"{s.attachment or s.name}.png")

        entity = ET.SubElement(root, "entity", id="0", name=doc.name)
        anim_name = doc.animations[0].name if doc.animations else "idle"
        anim_len = int((doc.animations[0].duration if doc.animations else 1.0) * 1000)
        anim_el = ET.SubElement(entity, "animation", id="0", name=anim_name, length=str(anim_len))
        mainline = ET.SubElement(anim_el, "mainline")
        mkey = ET.SubElement(mainline, "key", id="0", time="0")

        for idx, b in enumerate(bones):
            attrs = {"id": str(idx), "timeline": str(idx)}
            if b.parent and b.parent in bone_idx:
                attrs["parent"] = str(bone_idx[b.parent])
            ET.SubElement(mkey, "bone_ref", **attrs)
            tl_el = ET.SubElement(anim_el, "timeline", id=str(idx), name=b.name, object_type="bone")
            k_el = ET.SubElement(tl_el, "key", id="0", time="0")
            ET.SubElement(
                k_el,
                "bone",
                x=str(b.x),
                y=str(b.y),
                angle=str(b.rotation),
                scale_x=str(b.scale_x),
                scale_y=str(b.scale_y),
            )

        for s_idx, s in enumerate(doc.slots):
            tl_id = len(bones) + s_idx
            oattrs = {"id": str(s_idx), "timeline": str(tl_id), "z_index": str(s_idx)}
            if s.bone in bone_idx:
                oattrs["parent"] = str(bone_idx[s.bone])
            ET.SubElement(mkey, "object_ref", **oattrs)
            tl_el = ET.SubElement(anim_el, "timeline", id=str(tl_id), name=s.name)
            k_el = ET.SubElement(tl_el, "key", id="0", time="0")
            ET.SubElement(k_el, "object", folder="0", file=str(s_idx))

        ET.indent(root, space="  ")
        xml_str = '<?xml version="1.0" encoding="UTF-8"?>\n' + ET.tostring(root, encoding="unicode")
        p.write_text(xml_str, encoding="utf-8")
        return p
