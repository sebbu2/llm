# Supported Formats and Methods

This document describes the source snapshot, not aspirational format support.

## 1. ZIP and ZIP64

### Container metadata

The current parser handles:

- EOCD discovery, including the maximum EOCD-comment search window.
- ZIP64 EOCD locator and ZIP64 EOCD records.
- Central-directory records.
- ZIP64 extra field `0x0001` for sizes, local-header offsets, and disk number.
- WinZip AES extra field `0x9901`.
- PKWARE Strong Encryption extra field `0x0017`.
- Central-directory ordinal tracking for duplicate member names.

Current restrictions:

- Multi-disk ZIP/ZIP64 archives are rejected.
- Local data descriptors are not parsed or independently validated.
- Local-header AES metadata is not cross-validated against central-directory AES metadata.
- Filename decoding is not a complete Unicode/path canonicalization layer.
- This parser is custom code; system libarchive is used only for selected legacy method extraction.

### Compression methods

| Method ID | Name | Current implementation |
|---:|---|---|
| 0 | Stored | In-tree |
| 1 | Shrink | libarchive fallback, build-dependent |
| 6 | Implode | libarchive fallback, build-dependent |
| 8 | DEFLATE | In-tree raw-DEFLATE decoder |
| 9 | Deflate64 | libarchive fallback, build-dependent |
| 12 | BZIP2 | In-tree via libbz2 |
| 14 | LZMA | In-tree ZIP-LZMA framing and LZMA1 decoder |
| 20 | Zstandard compatibility ID | In-tree Zstandard decoder; compatibility alias requires wider corpus validation |
| 93 | Zstandard | In-tree via libzstd |
| 95 | XZ | In-tree via liblzma |
| 96 | JPEG | libarchive fallback; codec support is build-dependent |
| 97 | WavPack | libarchive fallback; codec support is build-dependent |
| 98 | PPMd | libarchive ZIP/PPMd8 fallback; build-dependent |

A fallback route is not proof that every archive variant for that method is interoperably supported. The current tests cover fallback error handling for legacy methods; successful independent fixtures for Shrink, Implode, Deflate64, JPEG, WavPack, and PPMd remain necessary.

### Password-based encryption

| Scheme | Current status |
|---|---|
| Traditional PKWARE ZipCrypto | Implemented |
| WinZip AES AE-1 | Implemented for strengths 1, 2, and 3 |
| WinZip AES AE-2 | Implemented for strengths 1, 2, and 3 |
| PKWARE Strong Encryption password mode | Metadata parsed; decryption not implemented |
| PKWARE certificate mode | Not implemented |
| Other vendor-specific encryption | Not implemented |

WinZip AES uses PBKDF2-HMAC-SHA1 with 1000 iterations, a two-byte password verifier, AES-CTR, and a 10-byte HMAC-SHA1 authentication code. Supported strengths map to AES-128, AES-192, and AES-256. AE-2 entries with a zero CRC rely on the AES authentication code rather than CRC-32.

Traditional ZipCrypto uses its 12-byte encryption header and the check byte selected according to the data-descriptor flag.

The PKWARE Strong Encryption parser recognizes metadata and relevant general-purpose flag bits but refuses to guess an undefined key derivation operation. Certificate support is out of scope.

## 2. Zstandard frame handling

The Zstandard helper scans a bounded file region using 64 KiB input/output buffers. It supports concatenated frames and determines each frame's decoded size by streaming, including frames that do not carry a content-size field.

A frame record contains:

- compressed offset relative to the scanned payload,
- compressed byte size,
- logical output offset,
- logical output size.

The ZIP range reader uses these records to decode only intersecting frames when CRC verification is disabled. When CRC verification is enabled, all frames are decoded so the whole-entry CRC can be checked while only the requested range is retained.

The frame table is transient. It is not stored in `Index`, and each call currently rescans the compressed payload.

## 3. 7z

Not implemented in this snapshot.

Required future coverage includes solid folders and the following methods/filters:

- LZMA, LZMA2, PPMd, Copy
- Delta
- BCJ, BCJ2
- ARM, ARM64, ARMT, PPC, IA64, SPARC, RISC-V

The target design requires persistent decoder checkpoints for solid streams. Merely caching decompressed folder output does not satisfy the storage constraint.

## 4. RAR

Not implemented in this snapshot.

Required future coverage includes RAR3, RAR4, and RAR5, including solid archives. UnRAR may be evaluated as an unarchiver dependency subject to its licence and redistribution terms. RAR5 must be treated as a distinct decoding implementation rather than assuming RAR3/4 state is reusable.

## 5. Multi-volume archives

ZIP multi-disk input is currently rejected. Multi-volume 7z/RAR support is not implemented. A future archive fingerprint must include every volume and preserve volume ordering and identity.

## 6. Explicit non-goals of this snapshot

- Creating or modifying archives.
- Full extraction compatibility for all ZIP methods.
- Solid 7z/RAR random access.
- Persistent codec-state snapshots.
- SDL or SFML stream adapters.
- Certificate-based decryption.
