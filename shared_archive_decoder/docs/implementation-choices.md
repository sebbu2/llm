# Implementation Choices and Rationale

## 1. C++20 and CMake

The project uses C++20 and CMake 3.20 as a portable baseline. Dependencies are discovered from the system rather than vendored in this source snapshot.

## 2. Codec libraries

| Dependency | Role |
|---|---|
| zlib | raw DEFLATE and CRC-32 |
| libbz2 | ZIP BZIP2 |
| liblzma | ZIP-LZMA and XZ |
| libzstd | Zstandard |
| OpenSSL Crypto | WinZip AES primitives, HMAC, PBKDF2, SHA-256 |
| libarchive | selected legacy ZIP-method fallback |

Using established codec libraries avoids writing compression algorithms from scratch. However, the current custom ZIP parser is not the originally desired unmodified-libarchive parser architecture. The legacy fallback is narrow and must not be confused with full libarchive format coverage.

## 3. Why streaming range readers exist

Full-entry extraction is simple but can require memory proportional to compressed and uncompressed member size. Specialized range readers use fixed-size input/output buffers and retain only the requested bytes.

Streaming from the beginning is a memory improvement, not a seek-time improvement. To make seeks efficient, the decoder must be restored from a valid restart point.

## 4. Why Zstandard is frame-indexed

Zstandard frames are independently decodable. Recording compressed and logical boundaries allows a range reader to start at the beginning of a frame that intersects the requested range, rather than at the beginning of the entire ZIP member.

Frames without declared content size are supported by decoding them during the scan to discover their output lengths. This costs a full scan and means the current index is rebuilt per request. Persisting and validating the frame table is a logical next step, but is not implemented here.

## 5. Why solid archives need codec checkpoints

A solid archive stores multiple files in a shared compressed stream. The decoder state at a later file boundary depends on earlier data and codec history. A file's compressed offset alone cannot restore that state.

The chosen project constraint is to persist decoder checkpoints rather than decompressed blocks. Each codec integration must define a stable serialization of all state required to resume: dictionary/history, entropy models, range-coder state, filter state, input/output positions, and any encryption state.

A checkpoint is only useful if a decoder can restore it and produce byte-identical output. Generic opaque byte storage alone does not provide that capability.

## 6. Why libarchive fallback is narrow

The current implementation uses libarchive for selected legacy ZIP methods because its installed build may provide codecs that are not implemented in-tree. The fallback selects by ordinal and validates name/size to reduce duplicate-name ambiguity.

This is a pragmatic compatibility route, not a guarantee of method availability. It remains dependent on the installed libarchive build and requires successful positive fixtures for each delegated method.

## 7. Encryption policy

- Implement standard password-based ZipCrypto and WinZip AES where the format behavior is defined and can be verified.
- Verify WinZip AES authentication before exposing plaintext.
- Refuse unsupported PKWARE Strong Encryption password decryption rather than guess an undocumented key derivation.
- Defer certificate-based processing as agreed for the current project phase.

## 8. Persistent index design: intended evolution

The current `ARCI` format is only a basic prototype. A production format should be redesigned before relying on long-lived indexes:

- fixed-width little-endian fields,
- explicit format version and codec/backend identifiers,
- archive fingerprint for every volume,
- source size and cryptographic digest,
- optional metadata identity (entry/folder mapping, method, filter chain, encryption parameters),
- bounded checkpoint count and payload size,
- per-record and whole-file checksums,
- atomic replacement with durability guarantees,
- strict validation before allocating checkpoint payloads,
- migration or safe invalidation when the format changes.

Do not store decompressed block caches. Codec dictionaries and probability models are allowed only as genuine decoder state required for resumption.

## 9. Deferred decisions

- Exact public stream class and error taxonomy.
- Whether the format adapters are separate libraries or optional CMake targets.
- Which 7z SDK integration provides checkpoint hooks without maintaining a private archive parser.
- Whether UnRAR is acceptable for distribution after licence review.
- Cross-platform cache directory and locking policy.
- Checkpoint interval selection and its storage/performance trade-off.
