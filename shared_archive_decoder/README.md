# Shared archive decoder — ZIP encryption increment

This increment adds password-based decryption for two ZIP encryption schemes.

## Build

Requirements: CMake 3.20+, a C++20 compiler, OpenSSL, zlib, pkg-config, and libzstd.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

## Encryption implemented

- Traditional PKWARE ZIP encryption (12-byte encryption header and password check byte).
- WinZip AES AE-1/AE-2, strengths 1/2/3 (AES-128/192/256): PBKDF2-HMAC-SHA1 with 1000 iterations, two-byte password verifier, AES-CTR using the WinZip little-endian counter convention, and 10-byte HMAC-SHA1 authentication tag.
- WinZip AES method 99 metadata is parsed from the central-directory extra field; the embedded compression method is used to select decompression.
- AE-2 entries with zero CRC rely on the AES authentication tag, as specified by the format.

Pass the password through `ZipReadOptions`, e.g. `ZipReadOptions{true, "password"}`. The first field enables/disables CRC verification. A wrong password or invalid AES authentication tag fails before plaintext is returned.

## Tests

CTest covers a generated traditional-PKWARE-encrypted stored entry (correct and incorrect passwords) and a generated WinZip AES-128 AE-2 stored entry (correct and incorrect passwords), in addition to the prior ZIP, DEFLATE, Zstandard-frame, and persistent-index tests.

## Limitations

- Encryption support is for traditional PKWARE and WinZip AES only. Other strong-encryption schemes are rejected.
- Only ZIP methods 0 (Stored) and 8 (DEFLATE) are currently supported by this baseline.
- Encrypted compressed-entry range reads still decrypt and decompress the whole entry before slicing; they are not random-access reads.
- The local-header AES extra field is not yet cross-validated against central-directory AES metadata.
- Multi-disk ZIP archives are rejected; data descriptors are not parsed or independently validated.
- This is not yet a full implementation of the requested system-libarchive-based multi-format reader, persistent codec checkpoints, solid 7z/RAR support, or SDL/SFML frontends.
