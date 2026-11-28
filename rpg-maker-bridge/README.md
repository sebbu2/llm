# RPG Maker Runtime Bridge Suite (v12)

Includes two projects:
1. **RpgMakerBridge** (`version.dll` proxy in C++20):
   - Exports all standard `version.dll` functions cleanly and forwards to `System32\version.dll` via `GetSystemDirectoryW`.
   - Detects RGSS (`RGSS104E.dll`, `RGSS202E.dll`, `RGSS300.dll`, `RGSS301.dll`) via `GetModuleHandleW` + case-insensitive module scan, and falls back to RGSS when `nw.dll` / `node.dll` are absent.
   - Logs step-by-step diagnostics to `%TEMP%\RpgMakerBridge_<PID>.log` so crashes can be pinpointed immediately.
   - Multi-client named pipe server (`\\.\pipe\RpgMakerBridge_<PID>`) with per-connection worker threads.
2. **RpgMakerBridgeGui** (.NET 8 / WPF controller):
   - Fast concurrent pipe scanner across active pipes and processes.
   - Switch and variable names + database counts + live values for both NW.js (MV/MZ) and RGSS (XP/VX/VX Ace).
   - Self-switch listing (`$game_self_switches` / `$gameSelfSwitches._data`) and inline ON/OFF toggles.
