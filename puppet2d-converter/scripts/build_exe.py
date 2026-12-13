from __future__ import annotations
import subprocess
import sys
from pathlib import Path


def main() -> int:
    root = Path(__file__).resolve().parent.parent
    entry = root / "src" / "puppet2d" / "cli.py"
    cmd = [
        sys.executable,
        "-m",
        "PyInstaller",
        "--noconfirm",
        "--clean",
        "--onefile",
        "--name",
        "puppet2d",
        "--paths",
        str(root / "src"),
        "--hidden-import",
        "PIL",
        "--hidden-import",
        "puppet2d.codecs.live2d.cubism",
        "--hidden-import",
        "puppet2d.codecs.live2d.inochi",
        "--hidden-import",
        "puppet2d.codecs.live2d.ayagami",
        "--hidden-import",
        "puppet2d.codecs.live2d.ayatsuri",
        "--hidden-import",
        "puppet2d.codecs.spine.spine_json",
        "--hidden-import",
        "puppet2d.codecs.spine.dragonbones",
        "--hidden-import",
        "puppet2d.codecs.spine.spriter",
        "--hidden-import",
        "puppet2d.codecs.spine.creature2d",
        "--hidden-import",
        "puppet2d.codecs.spine.coatools",
        "--hidden-import",
        "puppet2d.codecs.spine.godot",
        str(entry),
    ]
    print("Running:", " ".join(cmd))
    return subprocess.call(cmd, cwd=str(root))


if __name__ == "__main__":
    raise SystemExit(main())
