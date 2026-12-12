# SFML + Live2D + Spine (merged)

Press **Tab** to switch the displayed model between the Live2D Haru character and the Spine Spineboy character. Both are positioned and scaled to occupy roughly the same area on screen.

## Controls
- **Tab** – switch between Live2D and Spine
- **Esc** – quit

## Dependencies
1. **SFML 3.x** (Graphics, Window, System)
2. **GLEW** + OpenGL
3. **Live2D Cubism SDK for Native** (not redistributed – download from Live2D)
4. **spine-cpp** from the [spine-runtimes](https://github.com/esotericsoftware/spine-runtimes) repository (4.3 branch recommended)

## Build

Edit the two CACHE paths in `CMakeLists.txt` (or pass them on the command line):

```bash
# Example (Windows / adjust paths)
cmake -S . -B build \
  -DCUBISM_ROOT="D:/CubismSdkForNative-5-r.5" \
  -DSPINE_CPP_DIR="D:/spine-runtimes/spine-cpp"

cmake --build build --config Release
```

Linux example:

```bash
cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=Release \
  -DCUBISM_ROOT="/opt/CubismSdkForNative-5-r.5" \
  -DSPINE_CPP_DIR="$HOME/src/spine-runtimes/spine-cpp"
cmake --build build -j
```

The build copies `resources/` (Live2D Haru) and `data/` (Spineboy) next to the executable.

## Notes
- The Spine SFML renderer was ported to SFML 3 API (PrimitiveType enum class, BlendMode::Factor, etc.).
- Live2D drawing uses the OpenGL path; Spine drawing goes through SFML’s vertex arrays (with `pushGLStates` / `popGLStates`).
- Adjust `spineX`, `spineY` and `spineScale` in `main.cpp` if you want finer visual matching of size/position.
