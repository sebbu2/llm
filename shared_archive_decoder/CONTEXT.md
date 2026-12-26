# Project context and handoff

## Goal
Build a shared C++ unarchiver core with five thin integrations: SDL 1.2, SDL 2, SDL 3, SFML 2, and SFML 3. Expose seekable archive-entry streams suitable for graphics assets.

## Required coverage
- **ZIP/ZIP64:** Stored, DEFLATE, BZIP2, ZIP-LZMA, XZ, Zstandard, PPMd, other selected methods; ZipCrypto and password-based WinZip AES.
- **7z:** solid archives; LZMA/LZMA2, PPMd, Copy; Delta, BCJ, BCJ2, ARM, ARM64, ARMT, PPC, IA64, SPARC, RISC-V filters.
- **RAR:** solid RAR3, RAR4, RAR5.

## Key architecture constraint
Solid random access must use persistent decoder checkpoints, not persistent decompressed blocks/folders. Build indexes when missing, validate them against every volume, and invalidate them when archives change.

## Current snapshot
This is a ZIP-focused C++20 prototype containing ZIP/ZIP64 central-directory parsing; Stored, DEFLATE, BZIP2, ZIP-LZMA, Zstandard, and XZ paths; selected libarchive fallbacks; ZipCrypto and WinZip AES-128/192/256 password decryption; PKWARE Strong Encryption metadata parsing only; transient Zstandard frame-based range reads; and a generic opaque index prototype.

Not implemented: real codec checkpoint save/restore, solid 7z/RAR random access, 7z/RAR frontends, SDL/SFML adapters. Multi-disk ZIP and complete data-descriptor validation are also outstanding.

## Dependencies and build
CMake currently discovers C++20, zlib, BZip2, liblzma, OpenSSL, libarchive, pkg-config, and libzstd.

```sh
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build --output-on-failure
```

A successful build/test of this snapshot does not imply the unimplemented target features are supported.

## Recommended next steps
1. Improve ZIP correctness: parse/validate data descriptors; add multi-disk only with comprehensive fixtures.
2. Add a format/backend capability registry and structured errors.
3. Design a portable, checksummed index with per-volume fingerprints and bounded records.
4. Select an instrumentable solid-archive decoder and prototype explicit checkpoint/restore for one codec.
5. Prove restored decoding equals uninterrupted decoding.
6. Implement remaining codecs/filters and RAR after documenting backend and licensing choices.
7. Add five independent SDL/SFML adapters over the common stream abstraction.
8. Add external fixtures, fuzzing, sanitizers, and cross-platform CI.

## Documentation map
- [Architecture](docs/ARCHITECTURE.md)
- [Formats and feature support](docs/FORMATS.md)
- [Specifications and acceptance criteria](docs/SPECIFICATIONS.md)
- [Implementation internals](docs/internals.md)
- [Implementation choices](docs/implementation-choices.md)
- [Memory and checkpoint policy](docs/MEMORY.md)
- [Developer skills and workflow](docs/SKILLS.md)
