from __future__ import annotations
import json
from pathlib import Path
from typing import Union
from ..base import BaseCodec
from ...ir.models import (
    DeformerNode,
    Paradigm,
    ParameterBinding,
    ParameterDef,
    PhysicsGroup,
    PoseGroup,
    RigDocument,
    TextureRef,
)
from ...ir.bridge import normalize_param_to_canonical


class Live2DCubismCodec(BaseCodec):
    format_id = "live2d"
    display_name = "Live2D Cubism 3/4/5"
    software = "Live2D Cubism Editor & Cubism SDK"
    paradigm = Paradigm.MESH_DEFORM
    extensions = (".model3.json", ".l2d.json")
    description = "Live2D Cubism model manifest (.model3.json) with optional .cdi3.json, .physics3.json, and .pose3.json sidecars."

    @classmethod
    def can_read(cls, path: Union[str, Path], raw_bytes: bytes) -> bool:
        p = str(path).lower()
        if p.endswith((".model3.json", ".l2d.json")):
            return True
        try:
            data = json.loads(raw_bytes.decode("utf-8"))
            return isinstance(data, dict) and ("FileReferences" in data or ("Version" in data and "Groups" in data))
        except Exception:
            return False

    def load(self, path: Union[str, Path]) -> RigDocument:
        p = Path(path)
        data = json.loads(p.read_text(encoding="utf-8"))
        file_refs = data.get("FileReferences", {})
        meta = data.get("Meta", {})
        name = meta.get("DisplayName") or p.stem.replace(".model3", "")

        doc = RigDocument(
            name=name,
            source_format=self.format_id,
            paradigm=Paradigm.MESH_DEFORM,
            version=str(data.get("Version", 3)),
        )

        for tex_path in file_refs.get("Textures", []):
            doc.textures.append(TextureRef(path=tex_path))

        cdi_rel = file_refs.get("DisplayInfo")
        cdi_names = {}
        if cdi_rel:
            cdi_path = p.parent / cdi_rel
            if cdi_path.exists():
                cdi_data = json.loads(cdi_path.read_text(encoding="utf-8"))
                for param_entry in cdi_data.get("Parameters", []):
                    cdi_names[param_entry.get("Id")] = param_entry.get("Name")
                for part_entry in cdi_data.get("Parts", []):
                    pid = part_entry.get("Id")
                    doc.deformers.append(
                        DeformerNode(id=pid, name=part_entry.get("Name", pid), node_type="Part")
                    )

        seen_params = set()
        for group in data.get("Groups", []):
            target = group.get("Target", "Parameter")
            g_name = group.get("Name", "Default")
            ids = group.get("Ids", [])
            if target == "Parameter":
                for pid in ids:
                    if pid not in seen_params:
                        seen_params.add(pid)
                        canonical = cdi_names.get(pid) or normalize_param_to_canonical(pid)
                        doc.parameters.append(
                            ParameterDef(
                                id=pid,
                                name=canonical,
                                group=g_name,
                                min_value=-30.0 if "Angle" in pid else 0.0,
                                default_value=0.0,
                                max_value=30.0 if "Angle" in pid else 1.0,
                                bindings=[ParameterBinding(target_id=f"Deformer_{pid}", property_name="deform")],
                            )
                        )
            elif target == "Part":
                for part_id in ids:
                    if not any(d.id == part_id for d in doc.deformers):
                        doc.deformers.append(DeformerNode(id=part_id, name=part_id, node_type="Part"))

        phys_rel = file_refs.get("Physics")
        if phys_rel:
            phys_path = p.parent / phys_rel
            if phys_path.exists():
                phys_data = json.loads(phys_path.read_text(encoding="utf-8"))
                for idx, setting in enumerate(phys_data.get("PhysicsSettings", [])):
                    in_ids = [i.get("Source", {}).get("Id", "") for i in setting.get("Input", [])]
                    out_ids = [o.get("Destination", {}).get("Id", "") for o in setting.get("Output", [])]
                    doc.physics.append(
                        PhysicsGroup(
                            id=setting.get("Id", f"Physics_{idx}"),
                            name=setting.get("Id", f"Physics_{idx}"),
                            input_params=in_ids,
                            output_params=out_ids,
                        )
                    )

        pose_rel = file_refs.get("Pose")
        if pose_rel:
            pose_path = p.parent / pose_rel
            if pose_path.exists():
                pose_data = json.loads(pose_path.read_text(encoding="utf-8"))
                for idx, pgroup in enumerate(pose_data.get("Groups", [])):
                    doc.poses.append(
                        PoseGroup(
                            name=f"PoseGroup_{idx}",
                            part_ids=[item.get("Id", "") for item in pgroup],
                        )
                    )

        doc.extra_meta["moc"] = file_refs.get("Moc", f"{name}.moc3")
        return doc

    def save(self, doc: RigDocument, path: Union[str, Path]) -> Path:
        p = Path(path)
        p.parent.mkdir(parents=True, exist_ok=True)
        stem = p.name.replace(".model3.json", "").replace(".json", "") or doc.name

        groups_by_name = {}
        for param in doc.parameters:
            gname = param.group or ("EyeBlink" if "eye" in param.name.lower() else ("LipSync" if "mouth" in param.name.lower() else "Parameters"))
            groups_by_name.setdefault(gname, []).append(param.id)

        groups_list = [
            {"Target": "Parameter", "Name": gname, "Ids": ids}
            for gname, ids in groups_by_name.items()
        ]
        if not groups_list:
            groups_list = [
                {"Target": "Parameter", "Name": "EyeBlink", "Ids": []},
                {"Target": "Parameter", "Name": "LipSync", "Ids": []},
            ]

        textures = [t.path for t in doc.textures] or [f"{stem}.2048/texture_00.png"]
        file_refs = {
            "Moc": doc.extra_meta.get("moc", f"{stem}.moc3"),
            "Textures": textures,
            "DisplayInfo": f"{stem}.cdi3.json",
        }
        if doc.physics:
            file_refs["Physics"] = f"{stem}.physics3.json"
        if doc.poses:
            file_refs["Pose"] = f"{stem}.pose3.json"

        payload = {
            "Version": 3,
            "Meta": {"DisplayName": doc.name},
            "FileReferences": file_refs,
            "Groups": groups_list,
        }
        p.write_text(json.dumps(payload, indent=4, ensure_ascii=False), encoding="utf-8")

        cdi_payload = {
            "Version": 3,
            "Parameters": [
                {"Id": prm.id, "GroupId": prm.group, "Name": prm.name}
                for prm in doc.parameters
            ],
            "ParameterGroups": [
                {"Id": gname, "GroupId": "", "Name": gname}
                for gname in groups_by_name.keys()
            ],
            "Parts": [
                {"Id": d.id, "Name": d.name}
                for d in doc.deformers
            ],
        }
        (p.parent / f"{stem}.cdi3.json").write_text(
            json.dumps(cdi_payload, indent=4, ensure_ascii=False), encoding="utf-8"
        )

        if doc.physics:
            phys_payload = {
                "Version": 3,
                "Meta": {"PhysicsSettingCount": len(doc.physics)},
                "PhysicsSettings": [
                    {
                        "Id": ph.id,
                        "Input": [{"Source": {"Target": "Parameter", "Id": pid}, "Weight": 100} for pid in ph.input_params],
                        "Output": [{"Destination": {"Target": "Parameter", "Id": pid}, "Scale": 1.0} for pid in ph.output_params],
                    }
                    for ph in doc.physics
                ],
            }
            (p.parent / f"{stem}.physics3.json").write_text(
                json.dumps(phys_payload, indent=4, ensure_ascii=False), encoding="utf-8"
            )

        if doc.poses:
            pose_payload = {
                "Version": 3,
                "Groups": [[{"Id": pid} for pid in pg.part_ids] for pg in doc.poses],
            }
            (p.parent / f"{stem}.pose3.json").write_text(
                json.dumps(pose_payload, indent=4, ensure_ascii=False), encoding="utf-8"
            )

        return p
