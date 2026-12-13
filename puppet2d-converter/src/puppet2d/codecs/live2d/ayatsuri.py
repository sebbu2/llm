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
    RigDocument,
)
from ...ir.bridge import normalize_param_to_canonical


class Ayatsuri2DCodec(BaseCodec):
    format_id = "ayatsuri2d"
    display_name = "Ayatsuri2D Open Model (.aom)"
    software = "Ayatsuri2D (操り2D)"
    paradigm = Paradigm.MESH_DEFORM
    extensions = (".aom", ".aom.json")
    description = "Ayatsuri2D documented open superset of Live2D moc3 (.aom)."

    @classmethod
    def can_read(cls, path: Union[str, Path], raw_bytes: bytes) -> bool:
        p = str(path).lower()
        if p.endswith((".aom", ".aom.json")):
            return True
        try:
            data = json.loads(raw_bytes.decode("utf-8"))
            return isinstance(data, dict) and data.get("schema") == "ayatsuri.aom"
        except Exception:
            return False

    def load(self, path: Union[str, Path]) -> RigDocument:
        p = Path(path)
        data = json.loads(p.read_text(encoding="utf-8"))
        doc = RigDocument(
            name=data.get("name", p.stem),
            source_format=self.format_id,
            paradigm=Paradigm.MESH_DEFORM,
            version=str(data.get("version", "1.0")),
        )
        for part in data.get("parts", []):
            doc.deformers.append(
                DeformerNode(
                    id=part["id"],
                    name=part.get("name", part["id"]),
                    node_type=part.get("type", "Part"),
                    parent_id=part.get("parent"),
                )
            )
        for prm in data.get("parameters", []):
            pid = prm["id"]
            doc.parameters.append(
                ParameterDef(
                    id=pid,
                    name=prm.get("name") or normalize_param_to_canonical(pid),
                    group=prm.get("group", "Parameters"),
                    min_value=float(prm.get("min", -1.0)),
                    default_value=float(prm.get("default", 0.0)),
                    max_value=float(prm.get("max", 1.0)),
                    bindings=[
                        ParameterBinding(target_id=b["target"], property_name=b.get("property", "deform"))
                        for b in prm.get("bindings", [])
                    ],
                )
            )
        return doc

    def save(self, doc: RigDocument, path: Union[str, Path]) -> Path:
        p = Path(path)
        p.parent.mkdir(parents=True, exist_ok=True)
        payload = {
            "schema": "ayatsuri.aom",
            "version": "1.0",
            "name": doc.name,
            "parts": [
                {"id": d.id, "name": d.name, "type": d.node_type, "parent": d.parent_id}
                for d in doc.deformers
            ],
            "parameters": [
                {
                    "id": prm.id,
                    "name": prm.name,
                    "group": prm.group,
                    "min": prm.min_value,
                    "default": prm.default_value,
                    "max": prm.max_value,
                    "bindings": [{"target": b.target_id, "property": b.property_name} for b in prm.bindings],
                }
                for prm in doc.parameters
            ],
        }
        p.write_text(json.dumps(payload, indent=4, ensure_ascii=False), encoding="utf-8")
        return p
