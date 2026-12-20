# Developer Skills and Work Areas

This file is a map of the technical work required to maintain and extend the project. It is not a claim that every area is already implemented.

## 1. Build and test workflow

Required skills:
- C++20 and CMake.
- Dependency discovery with CMake imported targets and pkg-config.
- Reproducible builds and compiler-warning review.
- CTest, assertions, fixture generation, sanitizers, and CI.

Current build:
```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

System dependencies: zlib, bzip2, liblzma, OpenSSL Crypto, libarchive, pkg-config, and libzstd.

## 2. Binary format engineering

Required skills:
- Little-endian integer decoding without unaligned casts.
- Bounds/overflow validation before file reads and allocations.
- ZIP/ZIP64 metadata and extra-field parsing.
- Multi-volume archive layout and member mapping.
- Fuzzing hostile binary inputs.

Current implementation area: `src/zip_directory.cpp`.

## 3. Compression and filter engineering

Required skills:
- zlib raw DEFLATE.
- BZIP2 stream API.
- liblzma raw LZMA1 and XZ stream API.
- Zstandard streaming API and frame boundaries.
- 7z coder graphs and filters.
- RAR unpacker generations and solid stream semantics.

Current implementation areas: `src/zip_entry.cpp`, `src/zstd_frames.cpp`.

## 4. Cryptography and archive encryption

Required skills:
- ZipCrypto key update and check-byte semantics.
- PBKDF2-HMAC-SHA1.
- WinZip AES-CTR counter construction.
- HMAC verification and constant-time comparisons.
- Password handling, secret lifetime, and fail-closed behavior.
- Licence/specification review for proprietary or underspecified schemes.

Do not invent cryptographic algorithms or infer key schedules from algorithm identifiers.

## 5. Persistent decoder state

Required skills:
- Designing portable binary serialization.
- Converting pointer-rich model graphs into relocatable offset-based layouts.
- Codec state capture/restore hooks.
- Version compatibility and index invalidation.
- Atomic writes, file locking, checksums, and crash recovery.
- Differential tests proving resumed output equals uninterrupted output.

This is the most important missing capability for solid archive seeking.

## 6. Graphics framework adapters

Required skills:
- SDL 1.2/2 `SDL_RWops`.
- SDL 3 `SDL_IOStream`.
- SFML 2/3 `sf::InputStream`.
- Lifetime/ownership rules, read/seek/tell semantics, error translation.
- Build isolation so one framework's headers do not leak into the core.

No adapters are present in this snapshot.

## 7. Security and quality

Required practices:
- Treat archives and index files as untrusted.
- Check integer overflow and file boundaries.
- Enforce resource limits.
- Avoid raw object dumps and untrusted pointer restoration.
- Run ASan/UBSan where supported.
- Fuzz ZIP parser and index loader.
- Maintain positive fixtures for each advertised method and encryption mode.
- Test Windows, Linux, and macOS independently.

## 8. Contribution discipline

For each increment:
1. Identify the precise capability and its current status.
2. Implement the smallest coherent change.
3. Add positive and negative tests.
4. Run configure, build, and CTest.
5. Update format and architecture documentation.
6. Inspect the final source tree and package contents.
7. Report remaining limitations explicitly.

Never mark a feature “supported” solely because a dispatch branch exists or a system library might support it.
