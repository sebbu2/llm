# Formats and feature support

This document separates current ZIP-prototype behavior from target requirements.

## ZIP / ZIP64
The parser handles EOCD, ZIP64 end records and locator, central-directory entries, ZIP64 extended information, and selected encryption extra fields. Multi-disk ZIP is unsupported. Data descriptors are not independently parsed and validated.

### Compression methods

| ID | Method | Current status |
|---:|---|---|
| 0 | Stored | Implemented; direct range reads |
| 1 | Shrink | libarchive fallback if available |
| 6 | Implode | libarchive fallback if available |
| 8 | DEFLATE | zlib; range reads restart at stream start |
| 9 | Deflate64 | libarchive fallback if available |
| 12 | BZIP2 | libbz2; range reads restart at stream start |
| 14 | ZIP-LZMA | liblzma; no persistent checkpoints |
| 20 | Zstandard legacy ID | Recognized alias |
| 93 | Zstandard | libzstd; scans independent frames |
| 95 | XZ | liblzma; no persistent checkpoints |
| 96 | JPEG | libarchive fallback if available |
| 97 | WavPack | libarchive fallback if available |
| 98 | PPMd | libarchive fallback if available |

Fallback support depends on the system libarchive build and is not guaranteed cross-platform.

### Encryption
- Traditional PKWARE ZipCrypto: password decryption implemented.
- WinZip AES AE-1/AE-2: password decryption for strengths 1, 2, and 3 (AES-128/192/256). Uses PBKDF2-HMAC-SHA1 (1000 iterations), two-byte password verifier, AES-CTR, and ten-byte HMAC-SHA1 authentication.
- PKWARE Strong Encryption: metadata/flags parsed; password decryption not implemented.
- Certificate-based encryption: not implemented.

AE-2 may have a zero CRC field; AES authentication is relied on instead of CRC comparison.

## Zstandard
Concatenated frames are scanned with bounded 64 KiB buffers, including frames with unknown decompressed content size. A transient frame table enables decoding intersecting frames; it is rebuilt rather than persisted. CRC-validation mode may decode every frame.

## 7z and RAR target coverage
These are requirements, not current features. 7z targets solid archives; LZMA, LZMA2, PPMd, Copy; and Delta, BCJ, BCJ2, ARM, ARM64, ARMT, PPC, IA64, SPARC, and RISC-V filters. RAR targets solid RAR3, RAR4, and RAR5. Do not infer either format's support from libarchive availability or the generic index prototype.
