# Godot PCK plugin for 7-Zip (7zFM)

Read-only format handler: lets 7-Zip File Manager list, test and extract Godot `.pck` files.
Supports PCK format versions 1, 2 and 3 (Godot 3.x and 4.x).

## Build (MSYS2 / MinGW + CMake)

Needs the 7-Zip source or SDK (only its headers are used: `CPP/7zip/Archive/IArchive.h` etc.).

```
./build.sh          # edit SEVENZIP_SDK_DIR inside if your SDK is elsewhere
./copy.sh           # copies the DLL into the 7-Zip "Formats" folders
```

`build-debug.sh` / `copy-debug.sh` do the same for a debug build.
`build.sh` ends with an `ldd` check: the DLL should only depend on Windows system DLLs
(no `libwinpthread-1.dll`, `libstdc++-6.dll` or `libgcc_s_*.dll`).

Restart 7zFM, then open any `.pck`.

## Notes

- Archives are detected by the `GDPC` signature at offset 0.
- `res://` and `user://` prefixes are stripped from displayed paths.
- Not supported: encrypted directories, encrypted files (reported as unsupported method),
  PCK embedded at the end of an executable.
- Patch-pack "removal" entries are hidden.
- Handler ID `0xF7` is arbitrary; change `kPckHandlerId` in `src/PckHandler.h` if it collides
  with another plugin.
