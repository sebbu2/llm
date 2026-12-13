from __future__ import annotations
import json
from pathlib import Path
from typing import Dict, List, Union
from PIL import Image


def unpack_spine_atlas(
    atlas_path: Union[str, Path],
    output_dir: Union[str, Path],
    png_path: Union[str, Path, None] = None,
) -> List[Path]:
    """
    Parses a compiled Spine / LibGDX .atlas file and extracts individual layered PNG sprites.
    Supports rotated regions (rotate: true / 90) and multi-page atlases.
    """
    atlas_file = Path(atlas_path)
    out_root = Path(output_dir)
    out_root.mkdir(parents=True, exist_ok=True)

    lines = atlas_file.read_text(encoding="utf-8").splitlines()
    extracted: List[Path] = []

    current_page_img: Image.Image | None = None
    current_entry: str | None = None
    props: Dict[str, str] = {}

    def flush_entry() -> None:
        nonlocal current_entry, props
        if not current_entry or current_page_img is None or "xy" not in props or "size" not in props:
            current_entry = None
            props = {}
            return
        xy = [int(v.strip()) for v in props["xy"].split(",")]
        size = [int(v.strip()) for v in props["size"].split(",")]
        rot_val = props.get("rotate", "false").lower()
        is_rotated = rot_val in ("true", "90")

        crop_w, crop_h = (size[1], size[0]) if is_rotated else (size[0], size[1])
        box = (xy[0], xy[1], xy[0] + crop_w, xy[1] + crop_h)
        cropped = current_page_img.crop(box)
        if is_rotated:
            cropped = cropped.rotate(270, expand=True)

        clean_name = current_entry.replace("\\", "/").split("/")[-1]
        out_path = out_root / f"{clean_name}.png"
        cropped.save(out_path)
        extracted.append(out_path)
        current_entry = None
        props = {}

    for raw_line in lines:
        line = raw_line.strip()
        if not line:
            flush_entry()
            current_page_img = None
            continue

        if ":" not in line:
            if line.lower().endswith((".png", ".jpg", ".jpeg", ".webp")):
                flush_entry()
                img_candidate = Path(png_path) if png_path else (atlas_file.parent / line)
                current_page_img = Image.open(img_candidate).convert("RGBA")
            else:
                flush_entry()
                current_entry = line
                props = {}
        else:
            key, val = line.split(":", 1)
            props[key.strip()] = val.strip()

    flush_entry()
    return extracted


def pack_spine_atlas(
    input_dir: Union[str, Path],
    atlas_out_path: Union[str, Path],
    png_out_path: Union[str, Path, None] = None,
    padding: int = 2,
) -> Path:
    """
    Packs a directory of PNG layers into a shelf-packed PNG texture sheet and Spine .atlas file.
    """
    in_root = Path(input_dir)
    atlas_file = Path(atlas_out_path)
    atlas_file.parent.mkdir(parents=True, exist_ok=True)
    png_file = Path(png_out_path) if png_out_path else atlas_file.with_suffix(".png")

    pngs = sorted(in_root.glob("*.png"))
    if not pngs:
        raise FileNotFoundError(f"No PNG files found in {in_root}")

    images = [(p.stem, Image.open(p).convert("RGBA")) for p in pngs]
    max_row_w = max(1024, max(im.width for _, im in images) + padding * 2)

    placements = []
    cur_x, cur_y, row_h = padding, padding, 0
    for name, im in images:
        if cur_x + im.width + padding > max_row_w:
            cur_x = padding
            cur_y += row_h + padding
            row_h = 0
        placements.append((name, im, cur_x, cur_y))
        cur_x += im.width + padding
        row_h = max(row_h, im.height)

    sheet_h = max(64, cur_y + row_h + padding)
    sheet = Image.new("RGBA", (max_row_w, sheet_h), (0, 0, 0, 0))

    atlas_lines = [
        png_file.name,
        f"size: {max_row_w},{sheet_h}",
        "format: RGBA8888",
        "filter: Linear,Linear",
        "repeat: none",
    ]
    for name, im, x, y in placements:
        sheet.paste(im, (x, y))
        atlas_lines.extend(
            [
                name,
                "  rotate: false",
                f"  xy: {x}, {y}",
                f"  size: {im.width}, {im.height}",
                f"  orig: {im.width}, {im.height}",
                "  offset: 0, 0",
                "  index: -1",
            ]
        )

    sheet.save(png_file)
    atlas_file.write_text("\n".join(atlas_lines) + "\n", encoding="utf-8")
    return atlas_file


def inspect_live2d_manifest(model_json_path: Union[str, Path]) -> dict:
    p = Path(model_json_path)
    data = json.loads(p.read_text(encoding="utf-8"))
    return {
        "Textures": data.get("FileReferences", {}).get("Textures", []),
        "Physics_File": data.get("FileReferences", {}).get("Physics", "None"),
        "Pose_File": data.get("FileReferences", {}).get("Pose", "None"),
        "Groups": [
            {
                "Target": g.get("Target"),
                "Name": g.get("Name"),
                "Ids": g.get("Ids", []),
            }
            for g in data.get("Groups", [])
        ],
    }
