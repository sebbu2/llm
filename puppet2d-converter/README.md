# puppet2d-converter

A zero-bloat, offline-capable Python library and standalone CLI tool for **bidirectional conversion** between 2D animation and VTuber rigging formats across two distinct ecosystems—plus an explicit structural bridge between mesh-deformation and skeletal rigs.

## Architecture: Two Native Hubs + Cross-Paradigm Bridge

1. **Mesh-Deformation / Parameter-Driven Hub (Live2D Ecosystem):**
   * **Formats:** Live2D Cubism (`model3.json` + `cdi3.json` + `physics3.json` + `pose3.json`), Inochi2D (`.inp` binary container & JSON puppet), Ayagami (`.ayagami.json`), and Ayatsuri2D (`.aom` JSON).
   * **Model:** Driven by scalar parameters (`ParamAngleX`, `ParamEyeOpenL`, `head_yaw`), warp/rotation deformers, part hierarchies, and spring-pendulum physics.
2. **Vector Skeletal / Bone-Driven Hub (Spine Ecosystem):**
   * **Formats:** Esoteric Spine 2D (`.json` + `.atlas`), DragonBones Pro (`_ske.json`), BrashMonkey Spriter (`.scml` XML & `.scon` JSON), Kestrel Moon Creature 2D (`.creature.json`), Blender CoaTools (`.coa.json`), and Godot Engine 4 (`Skeleton2D` / `Polygon2D` `.tscn`).
   * **Model:** Driven by hierarchical bone transforms (`x`, `y`, `rotation`, `scaleX`, `scaleY`), slots, skin attachments, and keyframed timelines.
3. **Experimental Cross-Ecosystem Bridge (Live2D <-> Spine):**
   * Direct 1:1 fidelity between Live2D and Spine is impossible because Live2D has no bone hierarchy or keyframe-driven skeletal skinning, while Spine has no continuous N-dimensional parameter deformer grid.
   * When `allow_cross_paradigm=True` (default; disable via `--strict-paradigm`), `puppet2d` synthesizes a virtual bone hierarchy and parameter-sweep animation clips from Live2D deformers/parameters, or synthesizes rotation/part deformers and scalar parameters from Spine bones/slots.

## Installation & PyInstaller Single-File Build

```bash
pip install puppet2d-converter

# Or build a standalone single-file executable:
pip install -e ".[dev]"
python scripts/build_exe.py
```

## CLI Usage

```bash
puppet2d formats
puppet2d convert avatar.model3.json avatar.inp --to inochi2d
puppet2d convert avatar.inp avatar_restored.model3.json --to live2d
puppet2d convert hero.json hero.scml --from spine --to spriter
puppet2d convert hero.json hero.tscn --from spine --to godot
puppet2d atlas-unpack character.atlas ./layers --png character.png
puppet2d atlas-pack ./layers packed.atlas --png packed.png
puppet2d validate avatar.inp
```
