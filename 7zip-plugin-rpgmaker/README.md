# 7-Zip RPG Maker Plugin (`rpgmaker.dll` / `librpgmaker.so`)

A C++ 7-Zip format plugin implementing read/write support for **RGSS1 (`.rgssad`)**, **RGSS2 (`.rgss2a`)**, and **RGSS3 (`.rgss3a`)**, along with **Ruby Marshal 4.8** parsing and serialization for **`Scripts`**, **`System`**, and **`States`** (`rxdata`, `rvdata`, `rvdata2`, `*.*_`, and arbitrary file formats).

## Features

- **Full RGSS1 / RGSS2 / RGSS3 Container Read & Write (`src/RgssContainer.cpp`):**
  - Parses and serializes `RGSSAD\0\x01`, `RGSSAD\0\x02`, and `RGSS3A\0\x00` containers.
- **Dual-Entry Virtual Listing with Identical Timestamps:**
  - Every entry is exposed as both `raw/<path>` (actual archive bytes) and `decrypted/<path>` (decrypted/unpacked representation) sharing the same `FILETIME` timestamp (`kpidMTime` / `kpidCTime` / `kpidATime`).
- **Bidirectional Sync on Add/Update (`IOutArchive::UpdateItems`):**
  - Adding either a raw/encrypted entry or a decrypted/unpacked entry updates the container and keeps both `raw/<path>` and `decrypted/<path>` represented.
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
