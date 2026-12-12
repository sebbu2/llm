# Shared archive decoder — incremental ZIP backend

A C++20 archive-decoding prototype with a versioned persistent index container, ZIP/ZIP64 directory parsing, ZIP entry extraction, and Zstandard frame indexing.

## Build

Dependencies: CMake 3.20+, C++20 compiler, zlib, bzip2, OpenSSL, and libzstd.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

## Implemented

- ZIP and ZIP64 central-directory parsing, including ZIP64 size/offset extra fields.
- ZIP extraction methods: 0 (Stored), 8 (DEFLATE), and 12 (BZIP2).
- CRC-32 verification for complete entry reads.
- Direct range reads for unencrypted Stored entries. Compressed-entry range reads decode the whole entry and then slice.
- Versioned persistent index container with opaque decoder-state payload support.
- Single-file SHA-256 archive fingerprinting.
- Zstandard concatenated-frame indexing and range extraction when frame content sizes are available.

## Tests

The test executable covers ZIP directory parsing, empty Stored entries, raw-DEFLATE extraction and range reads, BZIP2 extraction and range reads, CRC checking, Zstandard frame ranges, and index persistence/fingerprint validation.

## Not yet implemented

- Traditional PKWARE ZIP encryption and WinZip AES.
- ZIP methods other than 0, 8, and 12 (including ZIP-LZMA, PPMd, Deflate64, XZ, and Zstandard-in-ZIP).
- Multi-disk ZIP support and independent data-descriptor validation.
- True compressed-entry random access or persisted DEFLATE decoder checkpoints.
- 7z/RAR parsing, extraction, solid-archive decoder checkpoints, and multi-volume fingerprinting.
- The originally requested SDL 1.2/2/3 and SFML 2/3 frontends.
- Integration with unmodified system libarchive as the primary parser; the current ZIP directory reader is custom.

This is a small, tested implementation increment—not the complete requested archive library. The index container can hold opaque state bytes, but no ZIP/7z/RAR codec checkpoint is currently generated or restored.
