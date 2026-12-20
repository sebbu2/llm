# Project Context and Handoff

## 1. Project identity

This repository is a C++ archive decoder prototype named `arcidx`. Its long-term purpose is to let graphics applications read assets directly from archives through a shared stream interface.

## 2. Long-term user requirements

The intended deliverables are five framework integrations sharing one backend:

- SDL 1.2
- SDL 2
- SDL 3
- SFML 2
- SFML 3

The archive backend is expected to cover ZIP/ZIP64, 7z, and RAR3/4/5, including solid archives. Required 7z methods/filters include LZMA, LZMA2, PPMd, Copy, Delta, BCJ, BCJ2, ARM, ARM64, ARMT, PPC, IA64, SPARC, and RISC-V.

The core performance requirement is persistent random access into compressed members and solid streams. Persistent indexes must store decoder checkpoints, not decompressed blocks or extracted-file caches.

The user prefers unmodified system libarchive for archive parsing where it can support the necessary stream/memory input model. UnRAR is acceptable for an unarchiver if licence conditions are addressed.

Password-based ZIP encryption is the current scope: traditional PKWARE ZipCrypto and WinZip AES. Certificate-based processing is deferred.

## 3. Current repository snapshot

This source tree contains:
- ZIP/ZIP64 central-directory parser.
- ZIP extraction for Stored, DEFLATE, BZIP2, ZIP-LZMA, Zstandard, and XZ.
- Selected legacy ZIP-method fallback through installed libarchive.
- ZipCrypto and WinZip AES AE-1/AE-2 decryption.
- PKWARE Strong Encryption metadata parsing with explicit fail-closed behavior.
- Streaming range readers for Stored, DEFLATE, BZIP2, ZIP-LZMA, XZ, and Zstandard.
- Zstandard concatenated-frame scanning and cross-frame range reads.
- A generic SHA-256/size/mtime fingerprint and opaque checkpoint-file prototype.
- One assertion-based CTest executable.

## 4. What is not implemented

Do not infer these from the project goals:
- 7z parser/decoder.
- RAR3/4/5 parser/decoder.
- Solid archive decoding.
- Codec checkpoint export/import.
- Persistent Zstandard frame index.
- Integrated persistent random-access index.
- SDL or SFML adapters.
- ZIP multi-disk support.
- Data-descriptor parsing/validation.
- PKWARE Strong Encryption password decryption.
- Certificate encryption.
- Positive interoperability fixtures for all delegated legacy ZIP methods.

## 5. Latest implementation increment

The latest source snapshot includes file-backed Zstandard frame scanning and range extraction. It uses fixed 64 KiB input/output buffers, supports concatenated frames and frames without content-size metadata, and can read a slice crossing a frame boundary. With CRC verification enabled, it decodes all frames to verify the whole entry.

The frame index is rebuilt for each range request; it is not persisted. This is not checkpoint-based random access.

## 6. Build and verification

Dependencies:
- CMake 3.20+
- C++20 compiler
- zlib
- bzip2
- liblzma
- OpenSSL Crypto
- libarchive
- pkg-config
- libzstd

Commands:
```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

The source snapshot was configured and built with GNU C++ 14.2.0 on Linux against zlib 1.3.1, bzip2 1.0.8, liblzma 5.8.1, OpenSSL 3.5.7, libarchive 3.7.4, and libzstd 1.5.7. CTest passed: 1/1 test. OpenSSL 3 deprecation warnings remain for the low-level SHA-256 API used by `index.cpp`.

This verification is limited to that environment; it is not a Windows/macOS build matrix.

## 7. Next recommended engineering steps

1. Persist and validate the Zstandard frame table separately from decoder checkpoints, keyed by archive fingerprint and member identity.
2. Harden and redesign the generic index serialization (fixed endian, checksums, codec identifiers, multi-volume identity, durable atomic replacement).
3. Define a format-neutral stream/entry API.
4. Decide how to meet the libarchive-first parsing requirement without replacing it with an unsupported custom parser.
5. Prototype a real codec checkpoint export/restore path and prove resumed output against uninterrupted decoding.
6. Investigate 7z solid-stream integration and RAR/UnRAR licensing before claiming coverage.
7. Add SDL/SFML adapters only after the core stream contract is stable.

## 8. Documentation rule

The `docs/` files distinguish current behavior from target requirements. Update the status tables whenever code changes. A feature must not be promoted from “planned” or “delegated” to “implemented” without source, positive fixtures, and verified tests.
