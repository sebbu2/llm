# FLTK + SFML cross-platform example

A small C++17 application using **FLTK 1.4.x** for the application window and menu bar, and **SFML 3.1.0** for sprite rendering.

The SFML scene is rendered into an off-screen `sf::RenderTexture`. Its pixels are copied to an RGB buffer and displayed by an FLTK `Fl_RGB_Image`. This deliberately avoids embedding a platform-native SFML window: there is no HWND/Win32 code, X11 window ID, Cocoa view, or platform-specific window procedure.

## Features

- FLTK File/Quit and Help/About menus
- Ctrl+Q to quit; Alt+F opens the File menu where supported by the FLTK platform backend
- Arrow keys move the sprite while the render widget has focus
- Sprite movement is clamped to the render area
- Resizing recreates the off-screen render target
- The sample image is copied into the build directory by CMake

## Dependencies

- CMake 3.24 or newer
- A C++17 compiler
- FLTK 1.4.x (1.4.5 recommended)
- SFML 3.1.0, installed with its CMake package files
- The platform's normal graphics/window-system development dependencies required by FLTK and SFML

The project intentionally does not hard-code platform libraries such as `user32`, `gdi32`, X11, or Cocoa frameworks. Those dependencies should be provided transitively by the installed FLTK/SFML packages.

## Configure and build

Run these commands from the project root after installing FLTK and SFML:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

Run the executable from the build directory:

```sh
./fltk-sfml
```

On Windows, run `build\\fltk-sfml.exe` (or `build/Debug/fltk-sfml.exe` for a multi-configuration generator).

### Windows: MSYS2 UCRT64

Open the **UCRT64** shell and install the matching MinGW-w64 FLTK, SFML 3.1.0 and CMake packages. Configure with the UCRT64 CMake and compiler so that CMake does not mix MSVC, MINGW64, and UCRT64 dependencies.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

If the SFML package is installed in a non-default prefix, pass `-DCMAKE_PREFIX_PATH=<prefix>`.

### Linux

Install the development packages for FLTK 1.4.x and SFML 3.1.0 from your distribution or build/install those versions from source. Also install the X11/Wayland, OpenGL, and other development dependencies required by the chosen FLTK and SFML builds.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
./build/fltk-sfml
```

### macOS

Install CMake and the required FLTK 1.4.x and SFML 3.1.0 builds for macOS. Homebrew or source builds can be used, provided their CMake package files are discoverable by CMake.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
./build/fltk-sfml
```

If dependencies are installed outside standard prefixes, set `CMAKE_PREFIX_PATH` to include their installation prefixes.

## Notes

- The current `ASSET_DIR` definition points at the copied `assets` directory in the build tree. Keep the `assets` directory alongside the build configuration when regenerating the build.
- The RGB readback is intentionally simple and portable, but it copies the rendered frame from the GPU to CPU memory every frame. For a more demanding application, consider a native platform-specific shared-context embedding path or a different cross-platform presentation layer.
- Alt+F behavior depends on the platform's FLTK menu/keyboard handling. The explicit FLTK event handler is retained for the sample; arrow keys are handled by the focused render widget.
