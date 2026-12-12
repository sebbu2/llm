# FLTK + SFML + Live2D + Spine

Cross-platform application that combines:

- **FLTK 1.4** for the native window, menu bar and future multi-window support
- **SFML 3** for rendering (off-screen `RenderTexture` → RGB buffer → FLTK)
- **Live2D Cubism** (Haru model)
- **Spine** (Spineboy)

Press **Tab** or use the **View** menu to switch between the Live2D and Spine models.  
**File → New Window** opens additional independent viewers.

## Features

- Native menu bar (File / View / Help)
- Tab / View menu to switch Live2D ↔ Spine
- Multiple windows (each has its own model instance and can be switched independently)
- Resizable window; render target is recreated on resize
- Ctrl+Q / File → Quit closes the current window
- Ctrl+N / File → New Window

## Dependencies

- CMake ≥ 3.24
- C++17 compiler
- FLTK 1.4.x
- SFML 3.x (Graphics, Window, System)
- GLEW + OpenGL
- Live2D Cubism SDK for Native (not redistributed)
- spine-cpp (from the spine-runtimes repository, 4.3 branch recommended)

## Build

```bash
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

The build copies `resources/`, `data/` and `assets/` next to the executable.

## Architecture notes

- The SFML scene is rendered into an off-screen `sf::RenderTexture`.
- Live2D Cubism draws with OpenGL into the same RenderTexture’s framebuffer (context is activated before drawing).
- Spine draws through the existing SFML vertex path into the RenderTexture.
- After each frame the texture is read back to an RGB buffer and displayed by FLTK (`Fl_RGB_Image`).
- This design stays portable (no HWND / X11 / Cocoa embedding code) while still supporting both runtimes.

## Known limitations

- Live2D requires a working OpenGL context on the RenderTexture. If the platform’s SFML build does not provide a sufficiently complete context, Live2D may fail to initialise while Spine continues to work.
- Pixel read-back every frame is simple and portable but not the highest-performance path. For production use a native shared-context embedding would be preferable.
