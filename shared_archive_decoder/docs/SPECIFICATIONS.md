# Project Specifications

## 1. Product goal

Build a reusable C++ archive-reading backend for graphics and asset applications. Applications should be able to open an archive, enumerate members, read bytes, and seek within a member without extracting the entire archive to disk.

The intended framework integrations are five separate examples/adapters:

1. SDL 1.2
2. SDL 2
3. SDL 3
4. SFML 2
5. SFML 3

All five should share the same archive core. The current source snapshot does not yet contain these adapters.

## 2. Functional requirements

### 2.1 Archive formats

Required:
- ZIP and ZIP64
- 7z
- RAR3, RAR4, RAR5

ZIP methods required include Stored, DEFLATE, Shrink, Implode, Deflate64, BZIP2, LZMA, PPMd, Zstandard, XZ, and other methods realistically supported by selected dependencies.

7z methods/filters required:
- LZMA, LZMA2, PPMd, Copy
- Delta, BCJ, BCJ2
- ARM, ARM64, ARMT, PPC, IA64, SPARC, RISC-V

RAR requirements:
- RAR3/4 and RAR5
- solid and non-solid archives

### 2.2 Encryption

Password-based encryption is the current priority. ZIP requirements include traditional PKWARE encryption and WinZip AES-128/AES-256. AES-192 support is also present in the current implementation.

Certificate-based encryption is deferred. Unsupported encryption must fail clearly and must never return unauthenticated or incorrectly decrypted bytes as valid output.

### 2.3 Reading interface

The future public API should provide:

- archive open/close,
- entry enumeration and metadata,
- sequential read,
- seek/tell/size,
- optional CRC/authentication verification,
- password callbacks or explicit password options,
- conversion/adapters for SDL_RWops (SDL 1.2/2), SDL_IOStream (SDL 3), and `sf::InputStream` (SFML 2/3).

A seek operation must have documented semantics and error behavior. Framework adapters must not own or duplicate archive parsing logic.

### 2.4 Random access and indexing

The core requirement is to seek into compressed members without restarting decompression from the beginning on every read.

Persistent indexes must store **decoder checkpoints**, not persistent decompressed blocks or decompressed file caches.

The index should:
- be generated on first open when absent or stale,
- be validated against source archive identity,
- support atomic replacement,
- be versioned and bounded when loading,
- preserve enough codec/filter state to resume decoding,
- support multi-volume fingerprints,
- be invalidated when archive content or relevant decoder configuration changes.

For solid archives, checkpoints must represent the full state needed to resume the shared solid stream. A file offset alone is insufficient.

### 2.5 Integrity and correctness

- Validate compressed and uncompressed boundaries.
- Validate declared uncompressed sizes.
- Detect truncation and trailing compressed bytes where the codec permits.
- Verify ZIP CRC-32 when requested.
- Verify WinZip AES authentication before returning plaintext.
- Validate checkpoint format, bounds, version, and archive fingerprint.
- Test arbitrary range reads against a trusted sequential extraction result.

## 3. Non-functional requirements

- C++20 baseline in the current CMake project.
- Portable filesystem and stream code; target Windows, Linux, and macOS.
- Fixed-size streaming buffers for large payload processing.
- Avoid full decompressed archive caches.
- Avoid writing decompressed blocks as persistent indexes.
- Use unmodified system libarchive for format parsing where its public API supports the required input mode; any additional decoder integration must be explicit and documented.
- Third-party licensing must be reviewed before bundling or redistributing dependencies, especially UnRAR.
- Clear separation between format readers, codec state, index storage, and UI/framework adapters.

## 4. Current implementation status

| Area | Status in this snapshot |
|---|---|
| ZIP/ZIP64 central directory | Partial in-tree parser |
| Stored/DEFLATE/BZIP2/LZMA/Zstandard/XZ | Implemented paths |
| Legacy ZIP methods | libarchive fallback, actual support build-dependent |
| ZipCrypto | Implemented |
| WinZip AES AE-1/AE-2 | Implemented |
| PKWARE Strong Encryption | Metadata only; decryption unavailable |
| Generic fingerprint/index file | Basic implementation |
| Persisted codec checkpoints | Not implemented/integrated |
| Zstandard frame range reads | Implemented; frame table rebuilt per call |
| 7z | Not implemented |
| RAR3/4/5 | Not implemented |
| Solid archive random access | Not implemented |
| SDL/SFML adapters | Not implemented |
| Cross-platform validation matrix | Not established |

## 5. Acceptance criteria for future increments

An increment is complete only when:
1. Source code implements the stated behavior.
2. Tests include positive fixtures and relevant negative cases.
3. Build and tests pass on the stated toolchain.
4. Documentation distinguishes implemented, delegated, experimental, and planned behavior.
5. The generated archive is integrity-checked and its contents are inspected.
6. No unsupported capability is described as complete.

## 6. Required test strategy

- Unit tests for binary parsing and bounds checks.
- Fixture tests for each compression/encryption combination.
- Duplicate filenames and central-directory ordinal tests.
- Truncated, malformed, trailing-data, bad-CRC, and wrong-password cases.
- Differential tests: compare range reads with bytes from trusted full extraction.
- Checkpoint round-trip tests and resume-equivalence tests for every codec that claims snapshot support.
- Multi-volume invalidation tests when multi-volume support is added.
- Fuzzing of metadata parsers and checkpoint deserializers.
- Sanitizer builds and Windows/Linux/macOS CI.
