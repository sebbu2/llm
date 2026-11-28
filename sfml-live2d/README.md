# SFML + Live2D Cubism starter

C++20 / SFML 3 sample: arrow-key-controlled sprite on the left and a fixed,
gently animated character preview on the right. The right-hand figure in this
starter is an SFML placeholder, **not an actual Cubism model loader**.
Cubism Core and the Native SDK are proprietary/separately licensed and are
not included in this archive.

## Build requirements
CMake 3.24+, a C++20 compiler, and internet access on first configure
(CMake fetches SFML 3.0.2).

### Windows (PowerShell / Visual Studio)
```powershell
cmake -S . -B build
cmake --build build --config Release
.\build\Release\sfml_live2d.exe
```

### Linux (Ubuntu/Debian)
```bash
sudo apt install build-essential cmake libgl1-mesa-dev libx11-dev libxrandr-dev libxcursor-dev libxi-dev libudev-dev libfreetype-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/sfml_live2d
```

### macOS
```bash
xcode-select --install
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/sfml_live2d
```

Place your sprite PNG at `assets/player.png`. Without it, a green square is used.

## Actual Cubism integration
1. Download the [Cubism SDK for Native](https://www.live2d.com/en/sdk/download/native/).
2. Review Live2D's license. Do not redistribute Cubism Core unless permitted.
3. Use the official [Cubism Native Framework](https://github.com/Live2D/CubismNativeFramework)
   and [Native Samples](https://github.com/Live2D/CubismNativeSamples).
4. Port the matching official OpenGL sample's framework initialization, model3
   JSON/assets loading, textures, motion manager, breath, physics and pose
   into `Live2DView`.
5. Render with `CubismRenderer_OpenGL` using the SFML window's current OpenGL
   context. Update the Cubism model every frame; render it in the right panel.
   Preserve/restore OpenGL state around Cubism drawing.
6. Add the SDK framework sources, include paths and platform-specific Core
   library to CMake. Their paths and library names vary by SDK version.

See the [Cubism platform notes](https://docs.live2d.com/en/cubism-sdk-manual/platform/).
