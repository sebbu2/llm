from __future__ import annotations
import argparse
import json
import sys
from pathlib import Path

if __package__ in (None, ""):
    _src_dir = str(Path(__file__).resolve().parent.parent)
    if _src_dir not in sys.path:
        sys.path.insert(0, _src_dir)
    from puppet2d import __version__
    from puppet2d.engine import convert_file, list_supported_formats, validate_file
    from puppet2d.atlas import unpack_spine_atlas, pack_spine_atlas
else:
    from . import __version__
    from .engine import convert_file, list_supported_formats, validate_file
    from .atlas import unpack_spine_atlas, pack_spine_atlas


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="puppet2d",
        description="Bidirectional 2D skeletal & mesh-deformation rigging converter (Live2D, Spine, Inochi2D, DragonBones, Spriter, Godot, etc.).",
    )
    parser.add_argument("--version", action="version", version=f"%(prog)s {__version__}")
    sub = parser.add_subparsers(dest="command", required=True)

    p_conv = sub.add_parser("convert", help="Convert a 2D rig/model between supported formats.")
    p_conv.add_argument("input", help="Input file path")
    p_conv.add_argument("output", help="Output file path")
    p_conv.add_argument("--from", dest="src_fmt", default=None, help="Explicit source format ID")
    p_conv.add_argument("--to", dest="dst_fmt", default=None, help="Explicit target format ID")
    p_conv.add_argument(
        "--strict-paradigm",
        action="store_true",
        help="Disallow experimental cross-paradigm conversions (Live2D <-> Spine).",
    )

    p_fmt = sub.add_parser("formats", help="List all supported software, libraries, and file formats.")
    p_fmt.add_argument("--json", action="store_true", help="Output format matrix as JSON")

    p_val = sub.add_parser("validate", help="Validate syntax and semantic integrity of a 2D rig file.")
    p_val.add_argument("input", help="File path to validate")
    p_val.add_argument("--format", dest="fmt", default=None, help="Explicit format ID")

    p_unp = sub.add_parser("atlas-unpack", help="Extract individual PNG layers from a Spine .atlas file.")
    p_unp.add_argument("atlas", help="Path to .atlas file")
    p_unp.add_argument("output_dir", help="Output directory for PNG layers")
    p_unp.add_argument("--png", default=None, help="Optional explicit texture atlas PNG path")

    p_pak = sub.add_parser("atlas-pack", help="Pack a directory of PNG layers into a Spine .atlas + PNG sheet.")
    p_pak.add_argument("input_dir", help="Directory containing PNG layers")
    p_pak.add_argument("atlas_out", help="Output .atlas path")
    p_pak.add_argument("--png", default=None, help="Optional explicit output PNG path")

    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)

    try:
        if args.command == "formats":
            fmts = list_supported_formats()
            if args.json:
                print(json.dumps(fmts, indent=2))
            else:
                for f in fmts:
                    exts = ", ".join(f["extensions"])
                    print(f"[{f['format_id']:12}] {f['display_name']} ({f['paradigm']}) -> {exts}")
            return 0

        if args.command == "validate":
            ok, msg = validate_file(args.input, format_id=args.fmt)
            print(msg)
            return 0 if ok else 1

        if args.command == "convert":
            out = convert_file(
                args.input,
                args.output,
                target_format=args.dst_fmt,
                source_format=args.src_fmt,
                allow_cross_paradigm=not args.strict_paradigm,
            )
            print(f"Converted: {args.input} -> {out}")
            return 0

        if args.command == "atlas-unpack":
            extracted = unpack_spine_atlas(args.atlas, args.output_dir, png_path=args.png)
            print(f"Extracted {len(extracted)} layers to {args.output_dir}")
            return 0

        if args.command == "atlas-pack":
            out = pack_spine_atlas(args.input_dir, args.atlas_out, png_out_path=args.png)
            print(f"Packed atlas written to {out}")
            return 0

    except Exception as exc:
        print(f"Error: {exc}", file=sys.stderr)
        return 1

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
