# RPG Maker Runtime Bridge Suite (v6)

Includes two projects:
1. **RpgMakerBridge** (`version.dll` proxy in C++20): Exports standard Windows `version.dll` functions and bridges to NW.js (MV/MZ), RGSS (XP/VX/VX Ace), and RPG Maker 2000/2003 / EasyRPG over a per-PID Named Pipe (`\\.\pipe\RpgMakerBridge_<PID>`).
   - Hooks `GetCommandLineW` / `GetCommandLineA` across the main `.exe` AND loaded `nw.dll` / `node.dll` / `chromium` modules, plus patches `base::CommandLine::Init` / `CommandLine::Init` if exported/found, and also supports launching via a `\remote-debugging-port=9222` / `--remote-debugging-port=9222` fallback.
   - Multi-client named pipe server thread per connection so calls never serialize or time out.
2. **RpgMakerBridgeGui** (.NET 8 / WPF controller):
   - Fast pipe scan: checks `\.\pipe\` / running processes with short timeouts and caches responsive PIDs so scans complete quickly.
   - Full Switch/Variable names, counts, live values, and Self-Switch list/editor.
