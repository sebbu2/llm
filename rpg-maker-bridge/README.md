# RPG Maker Runtime Bridge Suite (v13)

Includes two projects:
1. **RpgMakerBridge** (`version.dll` proxy in C++20):
   - Exports all standard `version.dll` functions cleanly and forwards to `System32\version.dll` via `GetSystemDirectoryW`.
   - Zero game modification required: drop `version.dll` beside `Game.exe`.
   - Detects RGSS (`RGSS104E.dll`, `RGSS202E.dll`, `RGSS300.dll`, `RGSS301.dll`) via `GetModuleHandleW` + case-insensitive module scan, and falls back to RGSS when `nw.dll` / `node.dll` are absent.
   - Uses unbuffered Win32 `CreateFileW` / `WriteFile` logging to `%TEMP%\RpgMakerBridge_<PID>.log` so every step is written immediately even if a crash occurs.
   - Validates loaded module handles, export pointers, and structured JSON responses across the named pipe (`\\.\pipe\RpgMakerBridge_<PID>`).
2. **RpgMakerBridgeGui** (.NET 8 / WPF controller):
   - Fast concurrent pipe scanner across active pipes and processes.
   - Switch and variable names + database counts + live values for both NW.js (MV/MZ) and RGSS (XP/VX/VX Ace).
   - Self-switch listing (`$game_self_switches` / `$gameSelfSwitches._data`) and inline ON/OFF toggles.

## Building

### Proxy DLL (`RpgMakerBridge`)
```bash
cd RpgMakerBridge
# 32-bit for RPG Maker XP / VX / VX Ace / 2000 / 2003:
cmake --preset vs2026-win32
cmake --build --preset release-win32

# 64-bit for RPG Maker MV / MZ:
cmake --preset vs2026-x64
cmake --build --preset release-x64
```
Copy `build-win32/Release/version.dll` (for XP/VX/VX Ace/2000/2003) or `build-x64/Release/version.dll` (for MV/MZ) next to `Game.exe`.

### GUI Controller (`RpgMakerBridgeGui`)
```bash
cd RpgMakerBridgeGui
dotnet build -c Release
dotnet run -c Release
```
