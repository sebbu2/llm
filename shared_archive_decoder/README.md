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
| Shrink | 1 | Delegated to system libarchive ZIP reader when available |
| Implode | 6 | Delegated to system libarchive ZIP reader when available |
| Deflate64 | 9 | Delegated to system libarchive ZIP reader when available |
| JPEG | 96 | Delegated to system libarchive ZIP reader when available; codec support is build-dependent |
| WavPack | 97 | Delegated to system libarchive ZIP reader when available; codec support is build-dependent |
| PPMd | 98 | Delegated to system libarchive ZIP/PPMd8 reader when available |

The in-tree decoders enforce the declared uncompressed size and reject truncated or trailing compressed data. Full-entry extraction performs CRC-32 verification, except WinZip AES AE-2 entries with a zero CRC, which rely on the AES authentication code.

## Password-based encryption

- Traditional PKWARE ZipCrypto: 12-byte encryption header and password check byte.
- WinZip AES AE-1/AE-2, strengths 1/2/3 (AES-128/192/256): PBKDF2-HMAC-SHA1 with 1000 iterations, password verifier, WinZip AES-CTR, and 10-byte HMAC-SHA1 authentication.
- ZIP AES method 99 metadata is parsed from extra field 0x9901.

Pass the password through `ZipReadOptions`, e.g. `ZipReadOptions{true, "password"}`.

## PKWARE Strong Encryption (EFS) status

The parser recognizes general-purpose bits 0 and 6 together and parses the central-directory 0x0017 Strong Encryption extra field. It retains the format, algorithm ID, key length, and processing flags. Password-based PKWARE Strong Encryption is not decrypted: the public APPNOTE describes `DeriveKey()` but does not define its operation sufficiently for an interoperable implementation. The decoder fails closed rather than guessing a key schedule. Certificate processing is out of scope.

## Range reads and limitations

- Stored, unencrypted entries support byte-range reads. With CRC verification enabled (the default), a partial read scans the complete stored payload in fixed-size chunks to validate the entry CRC while retaining only the requested bytes; with verification disabled, it reads only the requested range.
- Raw-DEFLATE (method 8) range reads stream both compressed input from the archive file and decompressed output. For unencrypted entries, memory use is bounded by fixed-size input/output buffers plus the requested result; the complete compressed or uncompressed entry is not buffered. CRC verification, when enabled, still scans the complete uncompressed stream. This still starts decoding at the beginning; it is not indexed/random seeking. Encrypted DEFLATE ranges still require buffering/decrypting the encrypted payload first.
- BZIP2 (method 12), when unencrypted, has a file-backed streaming range reader. It uses fixed-size compressed-input and decompressed-output buffers, retains only the requested bytes, validates the full output size, rejects trailing/truncated data, and optionally verifies CRC across the complete decoded stream. Other compressed methods and legacy fallback entries still extract the complete entry before slicing.
- Zstandard (methods 93 and compatibility ID 20), when unencrypted, now has a file-backed range reader. It scans concatenated frames with fixed 64 KiB input/output buffers, determines frame output sizes by decoding (so frame content-size metadata is not required), and decodes only the frames intersecting the requested range unless full CRC verification is enabled. CRC verification decodes all frames while retaining only the requested slice. The frame index is currently rebuilt on each range request; it is not persisted, and this is not yet a checkpoint-based solid/random-access index.
- Legacy-method fallback uses the installed libarchive ZIP reader rather than in-tree codecs. It requires the relevant decoder to be enabled in the libarchive build. The parser records each entry's zero-based central-directory ordinal. The libarchive fallback selects by ordinal and then cross-checks the pathname and uncompressed size, so duplicate filenames are no longer inherently ambiguous. This assumes libarchive presents ZIP entries in central-directory order; the fallback fails closed if the ordinal/name check disagrees. Successful extraction of independent Shrink, Implode, Deflate64, and PPMd archives still needs interoperability testing; malformed-stream rejection alone does not establish support.
- Multi-disk ZIP archives are rejected; data descriptors are not parsed or independently validated.
- The local-header AES extra field is not cross-validated against central-directory AES metadata.
- This project is not yet the requested complete libarchive-based multi-format reader: 7z/RAR solid decoding, persistent codec checkpoints, and SDL/SFML frontends remain outstanding.

## Tests

CTest exercises Stored, DEFLATE, BZIP2, ZIP-LZMA, Zstandard, XZ, legacy-method fallback error handling (Shrink, Implode, Deflate64, JPEG, WavPack, PPMd) and duplicate-name central-directory ordinals, ZipCrypto, WinZip AES, strong-encryption metadata fail-closed behavior, Zstandard frame indexing/ranges (including concatenated frames without content-size metadata and cross-frame slices), streamed DEFLATE and BZIP2 range extraction (including CRC failure detection), stored partial-range CRC validation, and persistent index save/load.

## Latest increment: file-backed ZIP-LZMA and XZ range reads

`read_zip_entry_range()` now has streaming, file-backed paths for ZIP method 14
(LZMA) and method 95 (XZ), alongside the existing Stored, DEFLATE, and BZIP2
paths. Compressed input and discarded output are processed in bounded 64 KiB
buffers; only the requested output slice is retained. When CRC verification is
enabled, the complete decoded stream is checksummed even when the caller asks
for only a small range.

These readers still decode sequentially from the beginning of the member.
They do **not** yet restore persistent decoder checkpoints, so they should not
be described as constant-time/random-access reads. Encrypted LZMA/XZ members
continue through the existing whole-payload decryption/extraction path.

## Project documentation

- [Architecture](docs/ARCHITECTURE.md)
- [Format support matrix](docs/FORMATS.md)
- [Requirements and acceptance criteria](docs/SPECIFICATIONS.md)
- [Implementation internals](docs/internals.md)
- [Implementation decisions](docs/implementation-choices.md)
- [Decoder memory and checkpoint policy](docs/MEMORY.md)
- [Developer skills and workflow](docs/SKILLS.md)
- [Project context and handoff](CONTEXT.md)

The documentation explicitly separates implemented behavior from target requirements and known gaps.
