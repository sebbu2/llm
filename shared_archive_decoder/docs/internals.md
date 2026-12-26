# Implementation internals

## ZIP directory parsing
The parser locates EOCD and reads the central directory. ZIP64 values come from ZIP64 end records and extended information. Entries retain their central-directory ordinal so duplicate names remain distinct. Multi-disk ZIP is rejected. Local headers are resolved to compute payload positions; data-descriptor parsing and complete validation remain gaps.

## Decoder paths
Stored entries map logical offsets directly to payload offsets. DEFLATE uses raw zlib streaming; BZIP2 uses libbz2; ZIP-LZMA and XZ use liblzma; Zstandard scans frame boundaries with bounded buffers and decodes intersecting frames. Selected legacy methods may use system libarchive. Most streaming range reads still decode from entry start.

## Encryption
ZipCrypto maintains its three keys while processing ciphertext. WinZip AES derives keys with PBKDF2-HMAC-SHA1 (1000 iterations), verifies the password verifier, decrypts AES-CTR data, and checks the ten-byte HMAC-SHA1 authentication code. PKWARE Strong Encryption metadata is recognized but not decrypted. Certificate encryption is out of scope.

## Index prototype
The generic index records a file fingerprint (size, modification time, SHA-256) and opaque checkpoint byte blobs. It uses an `ARCI` signature/version and writes through a temporary file followed by rename. It is not production-ready: integer encoding is host-native, no whole-index checksum or backend/codec identifier exists, multi-volume fingerprints are absent, and no codec currently serializes/restores live decoder state through it.

## Tests
The current executable uses assertions and temporary fixtures. This is not yet a broad external corpus, fuzzing setup, or cross-platform CI matrix. A local pass does not prove complete format compatibility.
