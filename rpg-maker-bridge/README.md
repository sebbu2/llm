# RPG Maker Runtime Bridge Suite

Includes two projects:
1. **RpgMakerBridge** (`version.dll` proxy in C++20): Exports standard Windows `version.dll` functions and bridges to NW.js (MV/MZ), RGSS (XP/VX/VX Ace), and RPG Maker 2000/2003 / EasyRPG over a per-PID Named Pipe (`\\.\pipe\RpgMakerBridge_<PID>`).
2. **RpgMakerBridgeGui** (.NET 8 / WPF controller): Scans active bridge pipes, edits switches/variables/self-switches, inspects database & party objects, and provides a live REPL console.

## Building

### Proxy DLL (`RpgMakerBridge`)
```bash
cd RpgMakerBridge
cmake -B build -A x64   # or -A Win32 for 32-bit RPG Maker games (2000/2003/XP/VX/VXAce)
cmake --build build --config Release
```
Copy `build/Release/version.dll` next to the target RPG Maker executable (`Game.exe` or `RPG_RT.exe`).

### GUI Controller (`RpgMakerBridgeGui`)
```bash
cd RpgMakerBridgeGui
dotnet build -c Release
dotnet run -c Release
```
