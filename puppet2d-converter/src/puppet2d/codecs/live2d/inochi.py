from __future__ import annotations
import json
import struct
from pathlib import Path
from typing import Union
from ..base import BaseCodec
from ...ir.models import (
    DeformerNode,
    Paradigm,
    ParameterBinding,
    ParameterDef,
    RigDocument,
    TextureRef,
)
from ...ir.bridge import canonical_to_live2d_param

INP_MAGIC = b"TRNSRTS\x00"
TEX_SECT_MAGIC = b"TEX_SECT"


class Inochi2DCodec(BaseCodec):
    format_id = "inochi2d"
    display_name = "Inochi2D Puppet (.inp / .inx / .json)"
    software = "Inochi Creator & Inochi Session"
    paradigm = Paradigm.MESH_DEFORM
    extensions = (".inp", ".inx", ".inochi.json")
    description = "Inochi2D binary container (.inp with TRNSRTS big-endian sections) and JSON puppet tree."

    @classmethod
    def can_read(cls, path: Union[str, Path], raw_bytes: bytes) -> bool:
        if raw_bytes.startswith(INP_MAGIC):
            return True
        p = str(path).lower()
        if p.endswith((".inp", ".inx", ".inochi.json")):
            return True
        try:
            data = json.loads(raw_bytes.decode("utf-8"))
            return isinstance(data, dict) and "puppet" in data and "nodes" in data["puppet"]
        except Exception:
            return False

    def _parse_inp_bytes(self, data: bytes) -> tuple[dict, list[TextureRef]]:
        if not data.startswith(INP_MAGIC):
            raise ValueError("Invalid INP magic header (expected TRNSRTS\0)")
        offset = 8
        (json_len,) = struct.unpack(">I", data[offset : offset + 4])
        offset += 4
        json_raw = data[offset : offset + json_len].decode("utf-8")
        offset += json_len
        puppet_json = json.loads(json_raw)

        textures: list[TextureRef] = []
        if offset + 12 <= len(data) and data[offset : offset + 8] == TEX_SECT_MAGIC:
            offset += 8
            (tex_count,) = struct.unpack(">I", data[offset : offset + 4])
            offset += 4
            enc_map = {0: "png", 1: "tga", 2: "bc7"}
            for idx in range(tex_count):
                if offset + 5 > len(data):
                    break
                (tex_len,) = struct.unpack(">I", data[offset : offset + 4])
                enc_byte = data[offset + 4]
                offset += 5
                tex_bytes = data[offset : offset + tex_len]
                offset += tex_len
                ext = enc_map.get(enc_byte, "png")
                textures.append(
                    TextureRef(path=f"texture_{idx:02d}.{ext}", encoding=ext, raw_bytes=tex_bytes)
                )
        return puppet_json, textures

    def _build_inp_bytes(self, puppet_json: dict, textures: list[TextureRef]) -> bytes:
        json_bytes = json.dumps(puppet_json, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
        buf = bytearray()
        buf.extend(INP_MAGIC)
        buf.extend(struct.pack(">I", len(json_bytes)))
        buf.extend(json_bytes)
        buf.extend(TEX_SECT_MAGIC)
        buf.extend(struct.pack(">I", len(textures)))
        enc_rev = {"png": 0, "tga": 1, "bc7": 2}
        for tex in textures:
            payload = tex.raw_bytes or b""
            buf.extend(struct.pack(">I", len(payload)))
            buf.append(enc_rev.get(tex.encoding.lower(), 0))
            buf.extend(payload)
        return bytes(buf)

    def _walk_nodes(self, node: dict, parent_id: str | None, out: list[DeformerNode]) -> None:
        node_name = node.get("name", "Node")
        node_id = str(node.get("uuid", node_name))
        tf = node.get("transform", {})
        trans = tf.get("trans", [0.0, 0.0, 0.0])
        rot = tf.get("rot", [0.0, 0.0, 0.0])
        scale = tf.get("scale", [1.0, 1.0])
        out.append(
            DeformerNode(
                id=node_id,
                name=node_name,
                node_type=node.get("type", "Node"),
                parent_id=parent_id,
                position=(float(trans[0]), float(trans[1])) if len(trans) >= 2 else (0.0, 0.0),
                rotation=float(rot[2]) if len(rot) >= 3 else 0.0,
                scale=(float(scale[0]), float(scale[1])) if len(scale) >= 2 else (1.0, 1.0),
            )
        )
        for child in node.get("children", []):
            self._walk_nodes(child, node_id, out)

    def load(self, path: Union[str, Path]) -> RigDocument:
        p = Path(path)
        raw = p.read_bytes()
        if raw.startswith(INP_MAGIC):
            data, textures = self._parse_inp_bytes(raw)
        else:
            data = json.loads(raw.decode("utf-8"))
            textures = []

        puppet = data.get("puppet", data)
        meta = puppet.get("meta", {})
        name = meta.get("name") or puppet.get("name") or p.stem

        doc = RigDocument(
            name=name,
            source_format=self.format_id,
            paradigm=Paradigm.MESH_DEFORM,
            version=str(data.get("version", meta.get("version", "1.0.0"))),
            textures=textures,
        )

        root_node = puppet.get("nodes")
        if isinstance(root_node, dict):
            self._walk_nodes(root_node, None, doc.deformers)

        for param in puppet.get("parameters", []):
            p_name = param.get("name", "param")
            l2d_id = canonical_to_live2d_param(p_name)
            bindings = [
                ParameterBinding(
                    target_id=str(b.get("node_target", b.get("node", ""))),
                    property_name=b.get("property", b.get("param_name", "deform")),
                )
                for b in param.get("bindings", [])
            ]
            doc.parameters.append(
                ParameterDef(
                    id=l2d_id,
                    name=p_name,
                    group="EyeBlink" if "eye" in p_name else ("LipSync" if "mouth" in p_name else "Parameters"),
                    min_value=float(param.get("min", -1.0)),
                    default_value=float(param.get("default", 0.0)),
                    max_value=float(param.get("max", 1.0)),
                    bindings=bindings,
                )
            )
        return doc

    def save(self, doc: RigDocument, path: Union[str, Path]) -> Path:
        p = Path(path)
        p.parent.mkdir(parents=True, exist_ok=True)

        children = []
        for idx, d in enumerate(doc.deformers):
            if d.name == "Root" and d.parent_id is None:
                continue
            children.append(
                {
                    "uuid": idx + 100,
                    "name": d.name,
                    "type": d.node_type if d.node_type in ("Node", "Part", "Composite", "SimplePhysics") else "Part",
                    "enabled": True,
                    "transform": {
                        "trans": [d.position[0], d.position[1], 0.0],
                        "rot": [0.0, 0.0, d.rotation],
                        "scale": [d.scale[0], d.scale[1]],
                    },
                    "children": [],
                }
            )

        params_json = []
        for idx, prm in enumerate(doc.parameters):
            params_json.append(
                {
                    "uuid": 1000 + idx,
                    "name": prm.name,
                    "type": "1D",
                    "min": prm.min_value,
                    "default": prm.default_value,
                    "max": prm.max_value,
                    "is_animated": True,
                    "bindings": [
                        {"node_target": b.target_id, "property": b.property_name}
                        for b in (prm.bindings or [ParameterBinding(target_id=f"Mesh_{prm.name}", property_name="deform")])
                    ],
                }
            )

        puppet_json = {
            "version": "1.0.0",
            "puppet": {
                "name": doc.name,
                "meta": {
                    "name": doc.name,
                    "version": "1.0.0",
                    "runtimes": ["inochi2d"],
                },
                "nodes": {
                    "uuid": 1,
                    "type": "Node",
                    "name": "Root",
                    "enabled": True,
                    "children": children,
                },
                "parameters": params_json,
            },
        }

        if p.suffix.lower() in (".inp", ".inx"):
            p.write_bytes(self._build_inp_bytes(puppet_json, doc.textures))
        else:
            p.write_text(json.dumps(puppet_json, indent=4, ensure_ascii=False), encoding="utf-8")
        return p
