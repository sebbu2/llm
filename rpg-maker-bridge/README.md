# RPG Maker Runtime Bridge Suite

Includes two projects:
1. **RpgMakerBridge** (`version.dll` proxy in C++20): Exports standard Windows `version.dll` functions and bridges to NW.js (MV/MZ), RGSS (XP/VX/VX Ace), and RPG Maker 2000/2003 / EasyRPG over a per-PID Named Pipe (`\\.\pipe\RpgMakerBridge_<PID>`).
2. **RpgMakerBridgeGui** (.NET 8 / WPF controller): Scans active bridge pipes, edits switches/variables/self-switches, inspects database & party objects, and provides a live REPL console.

## Building

### Proxy DLL (`RpgMakerBridge`)

Using **Visual Studio 18 2026** (or CMake presets):
```bash
cd RpgMakerBridge

# 64-bit (RPG Maker MV / MZ)
cmake -G "Visual Studio 18 2026" -A x64 -B build-x64
cmake --build build-x64 --config Release

# 32-bit (RPG Maker 2000 / 2003 / XP / VX / VX Ace)
cmake -G "Visual Studio 18 2026" -A Win32 -B build-win32
cmake --build build-win32 --config Release
```
Alternatively, run `build_vs2026.bat` or use `CMakePresets.json`:
```bash
cmake --preset vs2026-x64
cmake --build --preset release-x64

cmake --preset vs2026-win32
cmake --build --preset release-win32
```
Copy `build-x64/Release/version.dll` (or `build-win32/Release/version.dll`) next to the target RPG Maker executable (`Game.exe` or `RPG_RT.exe`).

### GUI Controller (`RpgMakerBridgeGui`)
```bash
cd RpgMakerBridgeGui
dotnet build -c Release
dotnet run -c Release
```
