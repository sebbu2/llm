# Godot PCK plugin for 7-Zip (7zFM)

Read-only format handler: lets 7-Zip File Manager list, test and extract `.pck` files.
Supports PCK format versions 1, 2 and 3 (Godot 3.x and 4.x).

## Build (Windows, Visual Studio, 7-Zip 23.01 or later source)

1. Download the 7-Zip source from https://www.7-zip.org/download.html (the `-src` archive).
2. Copy files into the source tree:
   - `PckHandler.cpp`, `StdAfx.h` -> `CPP/7zip/Archive/Pck/`
   - `makefile` -> `CPP/7zip/Bundles/FormatPck/`
   - Also copy `StdAfx.cpp` and `resource.rc` from `CPP/7zip/Bundles/Format7zF/` into `FormatPck/`
     (edit the strings in `resource.rc` if you like).
3. Open "x64 Native Tools Command Prompt for VS", then:
   ```
   cd CPP\7zip\Bundles\FormatPck
   nmake
   ```
   Output: `x64\Pck.dll` (use `PLATFORM=x86` / `arm64` to match your 7-Zip install).
4. Copy `Pck.dll` into `C:\Program Files\7-Zip\Formats\` (create the folder if needed).
   The DLL's bitness must match the installed 7-Zip.
5. Restart 7zFM, then open any `.pck` file.

To associate `.pck` with 7-Zip: Tools -> Options -> System (or "Open with" in Explorer).

## Notes

- Archives are detected by the `GDPC` signature at offset 0.
- `res://` and `user://` prefixes are stripped from displayed paths.
- Not supported: encrypted directories, encrypted files (reported as unsupported method),
  PCK embedded at the end of an executable.
- Patch-pack "removal" entries are hidden.
- Handler ID `0xF7` is arbitrary; change it in `PckHandler.cpp` if it collides with another plugin.
- I could not compile this here. It targets the `Z7_*` macro API of 7-Zip 23.01+; with older source
  (<= 22.x) the class/method macros differ and need adapting. If the linker asks for extra objects,
  add them to the makefile lists, mirroring `Format7zF`.
