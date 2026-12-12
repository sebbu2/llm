# Shared archive decoder — ZIP compression increment

## Build

Requirements: CMake 3.20+, a C++20 compiler, zlib, bzip2, liblzma, OpenSSL, libarchive (with ZIP/PPMd8 support), pkg-config, and libzstd.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

## ZIP extraction methods implemented

| ZIP method | ID | Status |
|---|---:|---|
| Stored | 0 | Implemented |
| DEFLATE | 8 | Implemented (raw DEFLATE) |
| BZIP2 | 12 | Implemented via system libbz2 |
| LZMA | 14 | Implemented for ZIP-LZMA framing and LZMA1 properties |
| Zstandard | 93 | Implemented via system libzstd |
| Zstandard compatibility ID | 20 | Accepted as an alias; validate against a broader archive corpus before relying on it |
| XZ | 95 | Implemented via system liblzma XZ decoder |
| PPMd | 98 | Routed through the system libarchive ZIP/PPMd8 reader |

The new decoders enforce the declared uncompressed size and reject truncated or trailing compressed data. Full-entry extraction performs CRC-32 verification, except WinZip AES AE-2 entries with a zero CRC, which rely on the AES authentication code.

## Password-based encryption

- Traditional PKWARE ZipCrypto: 12-byte encryption header and password check byte.
- WinZip AES AE-1/AE-2, strengths 1/2/3 (AES-128/192/256): PBKDF2-HMAC-SHA1 with 1000 iterations, password verifier, WinZip AES-CTR, and 10-byte HMAC-SHA1 authentication.
- ZIP AES method 99 metadata is parsed from extra field 0x9901.

Pass the password through `ZipReadOptions`, e.g. `ZipReadOptions{true, "password"}`.

## PKWARE Strong Encryption (EFS) status

The parser recognizes general-purpose bits 0 and 6 together and parses the central-directory 0x0017 Strong Encryption extra field. It retains the format, algorithm ID, key length, and processing flags. Password-based PKWARE Strong Encryption is not decrypted: the public APPNOTE describes `DeriveKey()` but does not define its operation sufficiently for an interoperable implementation. The decoder fails closed rather than guessing a key schedule. Certificate processing is out of scope.

## Range reads and limitations

- Stored, unencrypted entries support direct byte-range reads.
- Compressed and encrypted range reads currently extract/decrypt the complete entry and then slice it; this is not compressed random access.
- Deflate64 (method 9), Shrink (1), Implode (6), and other ZIP methods are not implemented yet.
- PPMd (method 98) is delegated to the installed libarchive ZIP reader rather than decoded by an in-tree codec. It requires a libarchive build with ZIP/PPMd8 support. The fallback identifies entries by pathname and deliberately refuses duplicate names because this API currently has no central-directory ordinal passed to the fallback. PPMd extraction has not yet been validated against a corpus of independently generated method-98 archives; the current test covers safe rejection of a malformed PPMd stream, not successful decoding.
- Multi-disk ZIP archives are rejected; data descriptors are not parsed or independently validated.
- The local-header AES extra field is not cross-validated against central-directory AES metadata.
- This project is not yet the requested complete libarchive-based multi-format reader: 7z/RAR solid decoding, persistent codec checkpoints, and SDL/SFML frontends remain outstanding.

## Tests

CTest exercises Stored, DEFLATE, BZIP2, ZIP-LZMA, Zstandard, XZ, PPMd fallback error handling, ZipCrypto, WinZip AES, strong-encryption metadata fail-closed behavior, Zstandard frame indexing/ranges, and persistent index save/load.
