# Shared archive decoder — ZIP encryption increment

## Build

Requirements: CMake 3.20+, a C++20 compiler, OpenSSL, zlib, pkg-config, and libzstd.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

## Password-based encryption support

- Traditional PKWARE ZipCrypto: 12-byte encryption header and password check byte.
- WinZip AES AE-1/AE-2, strengths 1/2/3 (AES-128/192/256): PBKDF2-HMAC-SHA1 with 1000 iterations, password verifier, WinZip AES-CTR, and 10-byte HMAC-SHA1 authentication.
- ZIP AES method 99 metadata is parsed from extra field 0x9901. AE-2 entries with zero CRC rely on the AES authentication tag.

Pass the password through `ZipReadOptions`, e.g. `ZipReadOptions{true, "password"}`.

## PKWARE Strong Encryption (EFS) status

The parser now recognizes general-purpose bits 0 and 6 together and parses the central-directory 0x0017 Strong Encryption extra field, retaining its format, algorithm ID, key length, and processing flags. It distinguishes password-required, password-or-certificate, and certificate-only entries. A regression test verifies parsing and verifies that decryption fails closed with an explicit explanation.

**Password-based PKWARE Strong Encryption is not decrypted yet.** The public APPNOTE describes the flow using `DeriveKey(SHA1(password))` and `DeriveKey(SHA1(IV + RD))`, but does not define `DeriveKey()` sufficiently to implement an interoperable key schedule. It also notes that parts of the strong-encryption technology are subject to PKWARE licensing. Substituting PBKDF2 or an arbitrary hash expansion would be incorrect. No plaintext is returned for these entries. Certificate processing is intentionally out of scope, as requested.

Recognized algorithm identifiers in the 0x0017 field include DES (0x6601), RC2 (0x6602/0x6702), 3DES (0x6603/0x6609), AES-128/192/256 (0x660E/0x660F/0x6610), Blowfish (0x6720), Twofish (0x6721), RC4 (0x6801), and unknown (0xFFFF). Recognition is metadata parsing only, not a claim that those algorithms can currently be decrypted.

## Tests

CTest covers generated ZipCrypto and WinZip AES entries (including incorrect passwords), strong-encryption metadata recognition/fail-closed behavior, ZIP extraction, Zstandard frame indexing/ranges, and persistent index handling.

## Other limitations

- ZIP extraction methods in this baseline are Stored and DEFLATE only.
- Compressed-entry range reads decrypt/decompress the complete entry before slicing.
- The local-header AES extra field is not cross-validated against central-directory AES metadata.
- Multi-disk ZIP archives are rejected; data descriptors are not parsed or independently validated.
- This is not yet the requested complete libarchive-based multi-format reader, persistent codec checkpoints, solid 7z/RAR support, or SDL/SFML frontends.
