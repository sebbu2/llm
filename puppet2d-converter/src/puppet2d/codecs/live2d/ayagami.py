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
    RigDocument,
)
from ...ir.bridge import canonical_to_live2d_param


class AyagamiCodec(BaseCodec):
    format_id = "ayagami"
    display_name = "Ayagami VTuber Puppet (.ayagami.json)"
    software = "Ayagami Studio & Ayagami Model Poser"
    paradigm = Paradigm.MESH_DEFORM
    extensions = (".ayagami.json", ".ayagami")
    description = "Open-source Inochi-derived VTuber puppet format with extended spring physics metadata."

    @classmethod
    def can_read(cls, path: Union[str, Path], raw_bytes: bytes) -> bool:
        p = str(path).lower()
        if p.endswith((".ayagami.json", ".ayagami")):
            return True
        try:
            data = json.loads(raw_bytes.decode("utf-8"))
            return isinstance(data, dict) and data.get("format") == "ayagami"
        except Exception:
            return False

    def load(self, path: Union[str, Path]) -> RigDocument:
        p = Path(path)
        data = json.loads(p.read_text(encoding="utf-8"))
        puppet = data.get("puppet", data)
        doc = RigDocument(
            name=puppet.get("name", p.stem),
            source_format=self.format_id,
            paradigm=Paradigm.MESH_DEFORM,
            version=str(data.get("version", "1.0.0")),
        )
        for layer in puppet.get("layers", []):
            doc.deformers.append(
                DeformerNode(
                    id=layer.get("id", layer.get("name", "Layer")),
                    name=layer.get("name", "Layer"),
                    node_type="Part",
                    parent_id=layer.get("parent"),
                )
            )
        for prm in puppet.get("parameters", []):
            pname = prm.get("name", "param")
            doc.parameters.append(
                ParameterDef(
                    id=canonical_to_live2d_param(pname),
                    name=pname,
                    group=prm.get("group", "Parameters"),
                    min_value=float(prm.get("min", -1.0)),
                    default_value=float(prm.get("default", 0.0)),
                    max_value=float(prm.get("max", 1.0)),
                    bindings=[
                        ParameterBinding(target_id=b.get("target", ""), property_name=b.get("property", "deform"))
                        for b in prm.get("bindings", [])
                    ],
                )
            )
        for ph in puppet.get("physics", []):
            doc.physics.append(
                PhysicsGroup(
                    id=ph.get("id", "phys"),
                    name=ph.get("name", "phys"),
                    input_params=ph.get("inputs", []),
                    output_params=ph.get("outputs", []),
                    damping=float(ph.get("damping", 0.8)),
                    frequency=float(ph.get("frequency", 2.0)),
                )
            )
        return doc

    def save(self, doc: RigDocument, path: Union[str, Path]) -> Path:
        p = Path(path)
        p.parent.mkdir(parents=True, exist_ok=True)
        payload = {
            "format": "ayagami",
            "version": "1.0.0",
            "puppet": {
                "name": doc.name,
                "layers": [
                    {"id": d.id, "name": d.name, "parent": d.parent_id}
                    for d in doc.deformers
                ],
                "parameters": [
                    {
                        "name": prm.name,
                        "group": prm.group,
                        "min": prm.min_value,
                        "default": prm.default_value,
                        "max": prm.max_value,
                        "bindings": [{"target": b.target_id, "property": b.property_name} for b in prm.bindings],
                    }
                    for prm in doc.parameters
                ],
                "physics": [
                    {
                        "id": ph.id,
                        "name": ph.name,
                        "inputs": ph.input_params,
                        "outputs": ph.output_params,
                        "damping": ph.damping,
                        "frequency": ph.frequency,
                    }
                    for ph in doc.physics
                ],
            },
        }
        p.write_text(json.dumps(payload, indent=4, ensure_ascii=False), encoding="utf-8")
        return p
