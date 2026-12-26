# Implementation choices

## Language and build
The prototype uses C++20 and CMake. Current dependencies include zlib, BZip2, liblzma, OpenSSL, libarchive, pkg-config, and libzstd.

## Parsing and fallback
A custom ZIP central-directory parser retains entry metadata and payload offsets. System libarchive is a fallback for selected legacy methods where the installed build supports them. It is not treated as a source of serializable solid-stream state. Its public sequential read API does not expose the compressed offsets and decoder internals required for persistent solid random access.

## Range reads
Stored entries use direct reads. Streaming codecs use bounded buffers and explicit range accounting. Zstandard independent frames are natural range units; the current frame table is transient and rebuilt.

## Checkpoints
Checkpoint support must be codec-owned and explicitly serialized. Never dump internal structs or pointer graphs. Records should identify codec/backend version, compressed and uncompressed positions, required history, and validated serialized state.

## Encryption
ZipCrypto and password-based WinZip AES are implemented in this snapshot. Authentication errors must be reported before data is trusted. Unsupported Strong Encryption modes must return an explicit unsupported-feature error, not plaintext-like output.

## Index format
The current format is only a prototype. Production format requirements: fixed byte order and integer widths, version, codec/backend identifiers, full-index checksum, bounded counts/lengths, per-volume fingerprints, and atomic replacement.

## Licensing
Record exact versions, licences, source modifications, and redistribution obligations for every external component. Evaluate UnRAR licensing before adopting it for RAR support.
