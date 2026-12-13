from __future__ import annotations
import subprocess
import sys
import tempfile
from pathlib import Path


def main() -> int:
    root = Path(__file__).resolve().parent.parent
    entry_code = (
        "import runpy\n"
        "if __name__ == '__main__':\n"
        "    runpy.run_module('puppet2d.cli', run_name='__main__')\n"
    )
    with tempfile.NamedTemporaryFile("w", suffix="_entry.py", delete=False, encoding="utf-8") as tmp:
        tmp.write(entry_code)
        entry_path = Path(tmp.name)

    try:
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
            "puppet2d.cli",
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
            str(entry_path),
        ]
        print("Running:", " ".join(cmd))
        return subprocess.call(cmd, cwd=str(root))
    finally:
        entry_path.unlink(missing_ok=True)


if __name__ == "__main__":
    raise SystemExit(main())
