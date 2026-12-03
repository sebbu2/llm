# 7z-saves-plugin

7-Zip format plugin for `.save` and `.savesbundle` (Twine/SugarCube, Potato VN Engine, other HTML game engines).

## What you see in 7-Zip

| Archive         | Items listed                                                  |
|-----------------|---------------------------------------------------------------|
| `x.save`        | one `.json` (the decoded payload)                             |
| `x.savesbundle` | for each save `N`: `N.save` (raw bytes) **and** `N.json` (decoded) |

## Update rules (what makes round trips byte-exact)

* An entry stays while `N.save` or `N.json` is present; delete both to remove it.
* If both are present the new/modified one wins; ties go to `.save`.
* Untouched rows keep the original bytes. Only a new/edited `.json` is re-encoded, with the
  archive's detected encoding, copying layout details from the original `.save` (see below).
* Bundles are written canonically (entries sorted by name, fixed timestamps, deterministic deflate):
  extract one `.save`, delete it, add it back -> identical bundle. A bundle made by another tool is
  normalised the first time it is modified, then stays stable.

## Payload encodings (auto-detected)

plain JSON, LZString-base64 (SugarCube), base64, base64+zlib, gzip, zip-with-one-.json, and
**Potato VN Engine**.

### Potato VN Engine saves (from real exports)

A Potato export is a JSON-style wrapper (`info`, `protocol`, `date`, `user_agent`, `game_version`,
...) whose `save`, `inventory`, `quests`, `cfg`, `rollback_*` fields are **strings holding Python
literals** (single quotes, sets). Variants seen: CRLF + `{`, and LF with the opening `{` missing.
The `.json` view expands those fields into real JSON; Python types that JSON lacks are tagged:
`{"__set__":[..]}`, `{"__tuple__":[..]}`, `{"__dict__":[[key,value],..]}`.
Re-encoding regenerates the Python text (and reuses the original file's line endings / brace /
indent). Losslessness is enforced: a field is only expanded if re-printing it reproduces the original
text exactly (otherwise it stays a plain string), and a file only counts as a Potato save if
`encode(decode(file)) == file`. Known approximation: Python's "printable character" rule for
unusual Unicode is approximated; an affected field simply stays unexpanded.

### json -> .save identity

Decoding a `.save` to `.json` and encoding it back (with the original as layout hint) gives the same
`.save`. Tested on the real Potato exports, on gzip / base64 / zlib saves made by **Python's** gzip and
zlib (levels 6 and 9, with mtime), and on every encoder here. Not guaranteed for a save compressed by a
different deflate implementation. LZString is a port verified by round trip only, not against reference
vectors.

## Build (CMake) -> `saves.dll` / `saves.so`

A normal build now produces the plugin: **`saves.dll`** on Windows (MSVC or MSYS2 g++), **`saves.so`** on
Linux/macOS. Needs CMake >= 3.24 (>= 4.2 for the "Visual Studio 18 2026" generator) and a C++17 compiler.

* **7-Zip SDK (>= 23.01):** found via `-DSEVENZIP_SDK_DIR=<dir with CPP/7zip/Archive/IArchive.h>` or the
  `SEVENZIP_SDK_DIR` / `LZMA_SDK_DIR` environment variable (same discovery as the other plugin). If none is
  found, the LZMA SDK is **downloaded automatically** (`https://www.7-zip.org/a/lzma2501.7z`; change with
  `-DSEVENZIP_SDK_VERSION=2606`; disable with `-DSAVES_FETCH_7ZIP_SDK=OFF`). Offline and no SDK: configure
  stops with a message; `-DSAVES_BUILD_PLUGIN=OFF` builds just the core library and tests.
* **zlib:** an installed static zlib is used, otherwise 1.3.1 is downloaded.

MSYS2 g++ (MINGW64 shell) or Linux:

    cmake -B build -DCMAKE_BUILD_TYPE=Release          # add -DSEVENZIP_SDK_DIR=... to use a local SDK
    cmake --build build                                # -> build/saves.dll  (or build/saves.so)
    ctest --test-dir build --output-on-failure
    cmake --build build --target install-plugin        # Windows default: C:/Program Files/7-Zip/Formats

MSVC:

    cmake -S . -B build-msvc -G "Visual Studio 18 2026" -A x64
    cmake --build build-msvc --config Release          # -> build-msvc\Release\saves.dll
    ctest --test-dir build-msvc -C Release --output-on-failure
    cmake --build build-msvc --config Release --target install-plugin   # from an admin shell

(`build.sh`, `build-debug.sh`, `build-msvc.bat`, `copy.sh`, and `cmake --preset msvc|mingw|linux` wrap the same calls.)
Set `-DSEVENZIP_PLUGIN_DIR=<dir>` to choose the install folder. The MinGW build links
libgcc/libstdc++/winpthread statically; MSVC uses the static runtime (/MT).

## Using it with 7z / 7zFM

Copy the plugin into the `Formats` folder next to `7z.dll` (`install-plugin` does this on Windows), then:

    7z l  game.savesbundle        # lists N.save and N.json for every save
    7z e  game.savesbundle slot0.json
    7z a  game.savesbundle slot0.save
    7z l  potato_save.save        # shows the decoded .json

Both the `7z.exe` console tool and the 7zFM file manager read that folder (restart 7zFM after copying).

**Which 7-Zip builds load plugins:** the official Windows `7z.exe` / `7zFM.exe` do (the `Formats` folder);
the stand-alone `7za.exe`/`7zr.exe`, and the official Linux/macOS `7zz` (a single static binary) do **not**,
so the `.so` only helps hosts that load plugins, such as p7zip-style builds (put it in their `Formats/` or
`Codecs/` folder). Use the Windows `.dll` with the regular 7-Zip installer for the full experience.

Other options: `-DPOTATO_SAMPLES_DIR=<dir>` round-trips every Potato save found there in the unit tests;
`-DSAVES_E2E_7Z=ON` registers `tests/roundtrip_7z.sh`, which drives a real `7z` with the installed plugin
(extract one `.save` -> delete -> add -> `cmp`).

## Status

* Verified here: core library + unit tests (352 checks, g++ 13, `-Wall -Wextra -pedantic`), zip output
  read back by Python's `zipfile`.
* **Not verified**: the CMake files (including the SDK download and the `.so` branch) were written from the
  reference plugin's CMakeLists but never run (no CMake and no network in the authoring environment);
  `src/SaveHandler.cpp`, `src/DllMain.cpp` and `plugin.def` were never compiled against the 7-Zip SDK,
  and the plugin has never been loaded by a real 7-Zip; `tests/roundtrip_7z.sh` was never run. Expect small fixes,
  most likely in SDK include paths or `Z7_*` macro names for your SDK version. The CLSID bytes
  (0xB4/0xB5 in `DllMain.cpp`) must not collide with another installed 7-Zip format DLL.
