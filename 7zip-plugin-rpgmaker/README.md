# 7-Zip RPG Maker Plugin (`rpgmaker.dll` / `librpgmaker.so`)

A C++ 7-Zip format plugin implementing read/write support for **RGSS1 (`.rgssad`)**, **RGSS2 (`.rgss2a`)**, and **RGSS3 (`.rgss3a`)**, along with **Ruby Marshal 4.8** parsing and serialization for **`Scripts`**, **`System`**, and **`States`** (`rxdata`, `rvdata`, `rvdata2`, `*.*_`, and arbitrary file formats).

## Features

- **Full RGSS1 / RGSS2 / RGSS3 Container Read & Write (`src/RgssContainer.cpp`):**
  - Registers three formats (`7z i` lists **RGSS1**, **RGSS2**, **RGSS3**).
  - RGSS1 (XP `.rgssad`) and RGSS2 (VX `.rgss2a`) use the header `RGSSAD\0\x01`; RGSS3 (VX Ace `.rgss3a`) uses `RGSSAD\0\x03`.
  - RGSS1/2: rolling key from `0xDEADCAFE` (`key = key*7+3`); each field is XORed with the key *before* it advances.
  - RGSS3: `baseKey = rawKey*9+3`; table fields and file names are XORed with the constant `baseKey` (names cycle its 4 bytes); the table ends at `offset == 0`; file data uses the per-entry key advancing `*7+3` per 32-bit word.
- **Dual-Entry Virtual Listing with Identical Timestamps:**
  - Every entry is listed under its archive path with the real stored (RGSS-decrypted) bytes, plus a readable sibling sharing the same `FILETIME`.
  - `Data/Actors.rvdata2` (also `.rvdata` / `.rxdata`) gets a sibling **`Data/Actors.json`**: a lossless JSON conversion of the Ruby Marshal 4.8 data (`src/MarshalJson.cpp`). `Scripts.*` appears the same way, with each script's code as readable text (`{"$zlib": "..."}`). A script whose code is not valid UTF-8 (e.g. Shift-JIS comments in XP projects) uses `{"$zlib64": "<base64>"}` for that script only.
  - MV/MZ `foo.png_` assets get a clean sibling `foo.png` (key read from `System.json` when present).
  - Marshal data the converter cannot represent is listed as a plain file without a `.json` sibling.
- **Bidirectional Sync on Add/Update (`IOutArchive::UpdateItems`):**
  - Updating either side updates the pair. Replacing `<name>.json` converts the JSON back to Marshal bytes; invalid JSON aborts the update with an error and leaves the archive untouched.
  - Entries removed in the update list are removed from the archive; unchanged entries are kept as they are.
- **Full `Scripts`, `System`, and `States` Support (`src/RpgCrypto.cpp`):**
  - Pure C++ RFC 1950/1951 zlib inflate/deflate and Ruby Marshal 4.8 reader/writer so `Scripts.*`, `System.*`, and `States.*` are never skipped.

## Building with CMake

### Auto-detect 7-Zip / LZMA SDK or pass as parameter:

```bash
cmake -B build -DSEVENZIP_SDK_DIR=/path/to/7zip-sdk
cmake --build build --config Release
```

Or via `LZMA_SDK_DIR` / environment variable:

```bash
export SEVENZIP_SDK_DIR=/path/to/7zip-sdk
cmake -B build
cmake --build build --config Release
```

If no SDK path is found, CMake automatically falls back to `compat/7zip_compat.h` so you can compile and verify the C++ codebase standalone.

## Tests

`t/run_tests.sh` builds a standalone harness (no 7-Zip SDK needed) and checks parsing and serialization of RGSS1/2/3 against an independent Python reference (`t/ref.py`).

## JSON format for `.rxdata` / `.rvdata` / `.rvdata2`

The document is `{"$marshal": "4.8", "$strings": "utf8"|"plain", "$root": ...}`. `$strings` says which string encoding is written as a bare JSON string (VX/VX Ace data is UTF-8; XP data usually has no encoding flag).

| Ruby | JSON |
|------|------|
| nil / true / false / Integer | `null` / `true` / `false` / number |
| Float | number with `.` or exponent (`0.95`, `1.0`); odd texts as `{"$float": "inf"}` |
| String | `"text"`; other encodings `{"$s": "...", "$enc": "plain"\|"ascii"}`; non-UTF-8 bytes `{"$b64": "..."}` |
| Symbol | `{"$sym": "name"}` |
| Array | `[...]` |
| Hash | `{"key": ...}` if all keys are plain strings, else `{"$hash": [[key, value], ...]}` |
| Object | `{"$class": "RPG::Actor", "@id": 1, "@name": "Ralph", ...}` |
| Table / Color / Tone / Rect | `{"$user": "Table", "dim": 2, "x": .., "y": .., "z": .., "data": [...]}`, `{"$user": "Color", "red": .., ...}`; other `u` types as `{"$user": "Name", "$b64": "..."}` |
| shared object | first use gets `"$id": n`, later uses are `{"$ref": n}` |

Converting back writes the same bytes Ruby would (symbol and object links included), so an unedited file round-trips byte-for-byte. The exception is Scripts: code is re-compressed with stored (uncompressed) zlib blocks, which Ruby reads fine but are larger than the original. Floats keep their original text. When editing, keep a `$ref` after the object carrying its `$id`.

Unsupported Marshal constructs (extended objects `e`, user classes `C`, `d` data) leave the file unconverted, so no `.json` sibling is created for that file.
