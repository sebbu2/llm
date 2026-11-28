# RPG Maker Runtime Bridge Suite (v4)

Includes two projects:
1. **RpgMakerBridge** (`version.dll` proxy in C++20): Exports standard Windows `version.dll` functions and bridges to NW.js (MV/MZ), RGSS (XP/VX/VX Ace), and RPG Maker 2000/2003 / EasyRPG over a per-PID Named Pipe (`\\.\pipe\RpgMakerBridge_<PID>`).
   - Auto-injects `--remote-debugging-port=9222` on NW.js via `GetCommandLineW` / `GetCommandLineA` hooking so CDP works without manual CLI flags.
   - Keeps retrying engine detection until the runtime script globals (`$gameSwitches`, `$gameVariables`, `$dataSystem`, or `RGSS*` / `RPG_RT`) are actually live.
   - Runs a multi-client worker thread per Named Pipe connection so concurrent/rapid requests never block or time out the server loop.
2. **RpgMakerBridgeGui** (.NET 8 / WPF controller):
   - Scans running processes directly for active `RpgMakerBridge_<PID>` pipes (does not depend on `Directory.GetFiles(@"\\.\pipe\")`).
   - Displays total counts and names for Switches and Variables (from `$dataSystem` / `$data_system`) alongside live states/values.
   - Includes a Self-Switch list/scanner (`LIST` / `$gameSelfSwitches._data` / `$game_self_switches`) plus single-entry Read / ON / OFF controls.
   - Fixes Party & World actions and REPL output formatting.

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
Copy `build-x64/Release/version.dll` (or `build-win32/Release/version.dll`) next to the target RPG Maker executable (`Game.exe` or `RPG_RT.exe`).

### GUI Controller (`RpgMakerBridgeGui`)
```bash
cd RpgMakerBridgeGui
dotnet build -c Release
dotnet run -c Release
```
