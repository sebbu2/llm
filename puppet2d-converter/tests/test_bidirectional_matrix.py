from __future__ import annotations
import json
from pathlib import Path
import pytest
from PIL import Image

from puppet2d import (
    CODEC_REGISTRY,
    ConversionParadigmError,
    convert_file,
    detect_codec,
    list_supported_formats,
    pack_spine_atlas,
    unpack_spine_atlas,
    validate_file,
)
from puppet2d.cli import main as cli_main


MESH_FORMATS = ["live2d", "inochi2d", "ayagami", "ayatsuri2d"]
SKELETAL_FORMATS = ["spine", "dragonbones", "spriter", "creature2d", "coatools", "godot"]

EXT_FOR_FORMAT = {
    "live2d": ".model3.json",
    "inochi2d": ".inp",
    "ayagami": ".ayagami.json",
    "ayatsuri2d": ".aom",
    "spine": ".spine.json",
    "dragonbones": "_ske.json",
    "spriter": ".scml",
    "creature2d": ".creature.json",
    "coatools": ".coa.json",
    "godot": ".tscn",
}


@pytest.fixture
def sample_live2d(tmp_path: Path) -> Path:
    model_path = tmp_path / "hiyori.model3.json"
    cdi_path = tmp_path / "hiyori.cdi3.json"
    phys_path = tmp_path / "hiyori.physics3.json"
    pose_path = tmp_path / "hiyori.pose3.json"

    model_data = {
        "Version": 3,
        "Meta": {"DisplayName": "Hiyori"},
        "FileReferences": {
            "Moc": "hiyori.moc3",
            "Textures": ["hiyori.2048/texture_00.png"],
            "DisplayInfo": "hiyori.cdi3.json",
            "Physics": "hiyori.physics3.json",
            "Pose": "hiyori.pose3.json",
        },
        "Groups": [
            {"Target": "Parameter", "Name": "EyeBlink", "Ids": ["ParamEyeOpenL", "ParamEyeOpenR"]},
            {"Target": "Parameter", "Name": "LipSync", "Ids": ["ParamMouthOpenY"]},
            {"Target": "Parameter", "Name": "Head", "Ids": ["ParamAngleX", "ParamAngleY", "ParamAngleZ"]},
        ],
    }
    cdi_data = {
        "Version": 3,
        "Parameters": [
            {"Id": "ParamAngleX", "GroupId": "Head", "Name": "head_yaw"},
            {"Id": "ParamEyeOpenL", "GroupId": "EyeBlink", "Name": "eye_open_left"},
        ],
        "Parts": [
            {"Id": "PartHead", "Name": "Head"},
            {"Id": "PartHairFront", "Name": "FrontHair"},
        ],
    }
    phys_data = {
        "Version": 3,
        "PhysicsSettings": [
            {
                "Id": "HairPhysics",
                "Input": [{"Source": {"Target": "Parameter", "Id": "ParamAngleX"}}],
                "Output": [{"Destination": {"Target": "Parameter", "Id": "ParamHairFront"}}],
            }
        ],
    }
    pose_data = {
        "Version": 3,
        "Groups": [[{"Id": "PartArmA"}, {"Id": "PartArmB"}]],
    }

    model_path.write_text(json.dumps(model_data), encoding="utf-8")
    cdi_path.write_text(json.dumps(cdi_data), encoding="utf-8")
    phys_path.write_text(json.dumps(phys_data), encoding="utf-8")
    pose_path.write_text(json.dumps(pose_data), encoding="utf-8")
    return model_path


@pytest.fixture
def sample_spine(tmp_path: Path) -> Path:
    spine_path = tmp_path / "spineboy.spine.json"
    spine_data = {
        "skeleton": {"spine": "4.2.0", "width": 512, "height": 512, "fps": 30},
        "bones": [
            {"name": "root"},
            {"name": "hip", "parent": "root", "x": 0.0, "y": 80.0, "rotation": 0.0},
            {"name": "torso", "parent": "hip", "x": 0.0, "y": 40.0, "rotation": 5.0},
            {"name": "head", "parent": "torso", "x": 0.0, "y": 65.0, "rotation": -2.5},
        ],
        "slots": [
            {"name": "torso_slot", "bone": "torso", "attachment": "torso_img"},
            {"name": "head_slot", "bone": "head", "attachment": "head_img"},
        ],
        "skins": [
            {
                "name": "default",
                "attachments": {
                    "torso_slot": {"torso_img": {"x": 0.0, "y": 20.0, "width": 64, "height": 80}},
                    "head_slot": {"head_img": {"x": 0.0, "y": 30.0, "width": 72, "height": 72}},
                },
            }
        ],
        "animations": {
            "walk": {
                "bones": {
                    "torso": {
                        "rotate": [
                            {"time": 0.0, "value": 0.0},
                            {"time": 0.5, "value": 12.0},
                            {"time": 1.0, "value": 0.0},
                        ]
                    }
                }
            }
        },
    }
    spine_path.write_text(json.dumps(spine_data), encoding="utf-8")
    return spine_path


@pytest.mark.parametrize("alt_fmt", MESH_FORMATS)
def test_live2d_bidirectional_roundtrip(sample_live2d: Path, tmp_path: Path, alt_fmt: str):
    mid_path = tmp_path / f"mid_{alt_fmt}{EXT_FOR_FORMAT[alt_fmt]}"
    back_path = tmp_path / f"back_{alt_fmt}.model3.json"

    convert_file(sample_live2d, mid_path, source_format="live2d", target_format=alt_fmt)
    assert mid_path.exists()
    ok_mid, _ = validate_file(mid_path, format_id=alt_fmt)
    assert ok_mid

    convert_file(mid_path, back_path, source_format=alt_fmt, target_format="live2d")
    ok_back, _ = validate_file(back_path, format_id="live2d")
    assert ok_back

    reloaded = json.loads(back_path.read_text(encoding="utf-8"))
    all_ids = [pid for g in reloaded["Groups"] for pid in g["Ids"]]
    assert "ParamAngleX" in all_ids
    assert "ParamEyeOpenL" in all_ids
    assert "ParamMouthOpenY" in all_ids


@pytest.mark.parametrize("alt_fmt", SKELETAL_FORMATS)
def test_spine_bidirectional_roundtrip(sample_spine: Path, tmp_path: Path, alt_fmt: str):
    mid_path = tmp_path / f"mid_{alt_fmt}{EXT_FOR_FORMAT[alt_fmt]}"
    back_path = tmp_path / f"back_{alt_fmt}.spine.json"

    convert_file(sample_spine, mid_path, source_format="spine", target_format=alt_fmt)
    assert mid_path.exists()
    ok_mid, _ = validate_file(mid_path, format_id=alt_fmt)
    assert ok_mid

    convert_file(mid_path, back_path, source_format=alt_fmt, target_format="spine")
    ok_back, _ = validate_file(back_path, format_id="spine")
    assert ok_back

    reloaded = json.loads(back_path.read_text(encoding="utf-8"))
    bone_names = {b["name"]: b.get("parent") for b in reloaded["bones"]}
    assert "root" in bone_names
    assert bone_names["hip"] == "root"
    assert bone_names["torso"] == "hip"
    assert bone_names["head"] == "torso"
    slot_names = {s["name"] for s in reloaded["slots"]}
    assert "torso_slot" in slot_names
    assert "head_slot" in slot_names


def test_cross_paradigm_live2d_to_spine_and_back(sample_live2d: Path, tmp_path: Path):
    spine_out = tmp_path / "bridged.spine.json"
    l2d_back = tmp_path / "bridged_back.model3.json"

    with pytest.raises(ConversionParadigmError):
        convert_file(sample_live2d, spine_out, target_format="spine", allow_cross_paradigm=False)

    convert_file(sample_live2d, spine_out, target_format="spine", allow_cross_paradigm=True)
    ok_s, _ = validate_file(spine_out, format_id="spine")
    assert ok_s

    convert_file(spine_out, l2d_back, target_format="live2d", allow_cross_paradigm=True)
    ok_l, _ = validate_file(l2d_back, format_id="live2d")
    assert ok_l


def test_cross_paradigm_spine_to_live2d_and_back(sample_spine: Path, tmp_path: Path):
    l2d_out = tmp_path / "from_spine.model3.json"
    spine_back = tmp_path / "from_spine_back.spine.json"

    convert_file(sample_spine, l2d_out, target_format="live2d", allow_cross_paradigm=True)
    assert validate_file(l2d_out, format_id="live2d")[0]

    convert_file(l2d_out, spine_back, target_format="spine", allow_cross_paradigm=True)
    assert validate_file(spine_back, format_id="spine")[0]
    reloaded = json.loads(spine_back.read_text(encoding="utf-8"))
    bone_names = {b["name"] for b in reloaded["bones"]}
    assert {"root", "hip", "torso", "head"}.issubset(bone_names)


def test_spriter_scon_json_roundtrip(sample_spine: Path, tmp_path: Path):
    scon_path = tmp_path / "knight.scon"
    spine_back = tmp_path / "knight_back.spine.json"
    convert_file(sample_spine, scon_path, target_format="spriter")
    assert validate_file(scon_path, format_id="spriter")[0]
    convert_file(scon_path, spine_back, target_format="spine")
    assert validate_file(spine_back, format_id="spine")[0]


def test_inochi_binary_inp_magic_and_textures(sample_live2d: Path, tmp_path: Path):
    inp_path = tmp_path / "avatar.inp"
    convert_file(sample_live2d, inp_path, target_format="inochi2d")
    raw = inp_path.read_bytes()
    assert raw.startswith(b"TRNSRTS")
    assert b"TEX_SECT" in raw
    assert detect_codec(inp_path).format_id == "inochi2d"


def test_atlas_pack_and_unpack_roundtrip(tmp_path: Path):
    layers_dir = tmp_path / "layers"
    layers_dir.mkdir()
    Image.new("RGBA", (32, 48), (255, 0, 0, 255)).save(layers_dir / "head.png")
    Image.new("RGBA", (64, 64), (0, 255, 0, 255)).save(layers_dir / "torso.png")

    atlas_path = tmp_path / "char.atlas"
    pack_spine_atlas(layers_dir, atlas_path)
    assert atlas_path.exists()
    assert atlas_path.with_suffix(".png").exists()

    unpacked_dir = tmp_path / "unpacked"
    extracted = unpack_spine_atlas(atlas_path, unpacked_dir)
    assert len(extracted) == 2
    assert Image.open(unpacked_dir / "head.png").size == (32, 48)
    assert Image.open(unpacked_dir / "torso.png").size == (64, 64)


def test_rotated_spine_atlas_unpack(tmp_path: Path):
    sheet = Image.new("RGBA", (64, 64), (0, 0, 0, 0))
    for x in range(20):
        for y in range(40):
            sheet.putpixel((x, y), (10, 20, 30, 255))
    png_path = tmp_path / "rot.png"
    sheet.save(png_path)

    atlas_path = tmp_path / "rot.atlas"
    atlas_path.write_text(
        "rot.png\n"
        "size: 64,64\n"
        "format: RGBA8888\n"
        "filter: Linear,Linear\n"
        "repeat: none\n"
        "sword\n"
        "  rotate: true\n"
        "  xy: 0, 0\n"
        "  size: 40, 20\n"
        "  orig: 40, 20\n"
        "  offset: 0, 0\n"
        "  index: -1\n",
        encoding="utf-8",
    )
    out_dir = tmp_path / "out"
    unpack_spine_atlas(atlas_path, out_dir)
    img = Image.open(out_dir / "sword.png")
    assert img.size == (40, 20)


def test_validation_catches_missing_and_corrupt_files(tmp_path: Path):
    ok_missing, msg_missing = validate_file(tmp_path / "does_not_exist.json")
    assert not ok_missing
    assert "does not exist" in msg_missing

    bad_file = tmp_path / "broken.spine.json"
    bad_file.write_text("{ invalid json", encoding="utf-8")
    ok_bad, _ = validate_file(bad_file)
    assert not ok_bad


def test_cli_end_to_end(sample_live2d: Path, tmp_path: Path, capsys):
    assert cli_main(["formats"]) == 0
    captured = capsys.readouterr()
    assert "live2d" in captured.out
    assert "spine" in captured.out

    out_inp = tmp_path / "cli_out.inp"
    assert cli_main(["convert", str(sample_live2d), str(out_inp), "--to", "inochi2d"]) == 0
    assert cli_main(["validate", str(out_inp)]) == 0
    assert len(list_supported_formats()) == len(CODEC_REGISTRY)
