# RPG Maker Runtime Bridge Suite (v5)

Includes two projects:
1. **RpgMakerBridge** (`version.dll` proxy in C++20): Exports standard Windows `version.dll` functions and bridges to NW.js (MV/MZ), RGSS (XP/VX/VX Ace), and RPG Maker 2000/2003 / EasyRPG over a per-PID Named Pipe (`\\.\pipe\RpgMakerBridge_<PID>`).
2. **RpgMakerBridgeGui** (.NET 8 / WPF controller): Scans running processes for active bridge pipes, inspects/edits switches, variables, and self-switches, and provides a live REPL console.

## Building

### Proxy DLL (`RpgMakerBridge`)
```bash
cd RpgMakerBridge
cmake --preset vs2026-x64
cmake --build --preset release-x64

# or 32-bit for RM2k/2k3/XP/VX/VXAce:
cmake --preset vs2026-win32
cmake --build --preset release-win32
```

### GUI Controller (`RpgMakerBridgeGui`)
```bash
cd RpgMakerBridgeGui
dotnet build -c Release
dotnet run -c Release
```
