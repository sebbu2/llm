from __future__ import annotations
from copy import deepcopy
from .models import (
    AttachmentDef,
    BoneNode,
    DeformerNode,
    Paradigm,
    ParameterBinding,
    ParameterDef,
    RigDocument,
    SlotNode,
    Timeline,
    Keyframe,
)

STANDARD_PARAM_MAP = {
    "ParamAngleX": "head_yaw",
    "ParamAngleY": "head_pitch",
    "ParamAngleZ": "head_roll",
    "ParamEyeOpenL": "eye_open_left",
    "ParamEyeOpenR": "eye_open_right",
    "ParamEyeBallX": "eye_look_x",
    "ParamEyeBallY": "eye_look_y",
    "ParamBrowLY": "brow_left_y",
    "ParamBrowRY": "brow_right_y",
    "ParamMouthOpenY": "mouth_open",
    "ParamMouthForm": "mouth_form",
    "ParamBodyAngleX": "body_yaw",
    "ParamBodyAngleY": "body_pitch",
    "ParamBodyAngleZ": "body_roll",
    "ParamBreath": "breath",
    "ParamHairFront": "hair_front_sway",
    "ParamHairSide": "hair_side_sway",
    "ParamHairBack": "hair_back_sway",
}

REVERSE_PARAM_MAP = {v: k for k, v in STANDARD_PARAM_MAP.items()}


def normalize_param_to_canonical(l2d_id: str) -> str:
    if l2d_id in STANDARD_PARAM_MAP:
        return STANDARD_PARAM_MAP[l2d_id]
    cleaned = l2d_id[5:] if l2d_id.startswith("Param") else l2d_id
    out = []
    for idx, ch in enumerate(cleaned):
        if ch.isupper() and idx > 0 and not cleaned[idx - 1].isupper():
            out.append("_")
        out.append(ch.lower())
    return "".join(out) or "param_unnamed"


def canonical_to_live2d_param(canonical_name: str) -> str:
    if canonical_name in REVERSE_PARAM_MAP:
        return REVERSE_PARAM_MAP[canonical_name]
    parts = [p.capitalize() for p in canonical_name.split("_") if p]
    return "Param" + "".join(parts) if parts else "ParamCustom"


def bridge_mesh_to_skeletal(doc: RigDocument) -> RigDocument:
    """
    Synthesizes a Spine-compatible skeletal RigDocument from a Mesh-Deformation rig.
    Maps DeformerNodes -> BoneNodes + SlotNodes + Attachments, and converts
    ParameterDefs into synthetic animation clips showing min/default/max poses.
    """
    bridged = deepcopy(doc)
    bridged.paradigm = Paradigm.SKELETAL

    if not bridged.bones:
        bridged.bones.append(BoneNode(name="root", parent=None, x=0.0, y=0.0, rotation=0.0))

    existing_bones = {b.name for b in bridged.bones}

    for node in bridged.deformers:
        bone_name = node.id or node.name
        if bone_name not in existing_bones:
            parent_name = node.parent_id if (node.parent_id and node.parent_id in existing_bones) else "root"
            bridged.bones.append(
                BoneNode(
                    name=bone_name,
                    parent=parent_name,
                    x=node.position[0],
                    y=node.position[1],
                    rotation=node.rotation,
                    scale_x=node.scale[0],
                    scale_y=node.scale[1],
                )
            )
            existing_bones.add(bone_name)

        slot_name = f"slot_{bone_name}"
        if not any(s.name == slot_name for s in bridged.slots):
            bridged.slots.append(SlotNode(name=slot_name, bone=bone_name, attachment=bone_name))
            bridged.attachments.append(
                AttachmentDef(
                    slot_name=slot_name,
                    name=bone_name,
                    attachment_type="mesh" if node.mesh else "region",
                    mesh=node.mesh,
                )
            )

    for param in bridged.parameters:
        p_bone = f"ctrl_{param.name}"
        if p_bone not in existing_bones:
            bridged.bones.append(BoneNode(name=p_bone, parent="root"))
            existing_bones.add(p_bone)

    if not bridged.animations and bridged.parameters:
        timelines = []
        for param in bridged.parameters:
            target_bone = f"ctrl_{param.name}"
            timelines.append(
                Timeline(
                    target=target_bone,
                    property_name="rotate",
                    keyframes=[
                        Keyframe(time=0.0, value=param.default_value * 15.0),
                        Keyframe(time=0.5, value=param.max_value * 15.0),
                        Keyframe(time=1.0, value=param.min_value * 15.0),
                        Keyframe(time=1.5, value=param.default_value * 15.0),
                    ],
                )
            )
        bridged.animations.append(AnimationClip(name="param_sweep", duration=1.5, fps=30, timelines=timelines))

    bridged.extra_meta["bridged_from"] = Paradigm.MESH_DEFORM.value
    return bridged


def bridge_skeletal_to_mesh(doc: RigDocument) -> RigDocument:
    """
    Synthesizes a Live2D/Inochi2D-compatible Mesh-Deformation RigDocument from a Skeletal rig.
    Maps BoneNodes -> DeformerNodes (RotationDeformer/Part) and bone transforms -> ParameterDefs.
    """
    bridged = deepcopy(doc)
    bridged.paradigm = Paradigm.MESH_DEFORM

    existing_nodes = {d.id for d in bridged.deformers}
    for bone in bridged.bones:
        if bone.name not in existing_nodes:
            bridged.deformers.append(
                DeformerNode(
                    id=bone.name,
                    name=bone.name,
                    node_type="RotationDeformer" if bone.parent else "Part",
                    parent_id=bone.parent,
                    position=(bone.x, bone.y),
                    rotation=bone.rotation,
                    scale=(bone.scale_x, bone.scale_y),
                )
            )
            existing_nodes.add(bone.name)

        rot_param_id = canonical_to_live2d_param(f"{bone.name}_rot")
        if not any(p.id == rot_param_id for p in bridged.parameters):
            bridged.parameters.append(
                ParameterDef(
                    id=rot_param_id,
                    name=f"{bone.name}_rot",
                    group="SkeletalBridge",
                    min_value=-180.0,
                    default_value=bone.rotation,
                    max_value=180.0,
                    bindings=[
                        ParameterBinding(
                            target_id=bone.name,
                            property_name="rotation",
                            min_output=-180.0,
                            max_output=180.0,
                        )
                    ],
                )
            )

    att_by_slot = {a.slot_name: a for a in bridged.attachments}
    for slot in bridged.slots:
        part_id = f"part_{slot.name}"
        att = att_by_slot.get(slot.name)
        if part_id not in existing_nodes:
            bridged.deformers.append(
                DeformerNode(
                    id=part_id,
                    name=slot.name,
                    node_type="Part",
                    parent_id=slot.bone,
                    mesh=att.mesh if att else None,
                )
            )
            existing_nodes.add(part_id)

    bridged.extra_meta["bridged_from"] = Paradigm.SKELETAL.value
    return bridged
