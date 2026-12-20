# Internals

This document records implementation details visible in the current source. It is not a claim that the long-term decoder backend is complete.

## 1. ZIP metadata parser

`read_zip_directory()` in `src/zip_directory.cpp`:

1. Opens the file and obtains its size.
2. Reads at most 65,557 bytes from the tail (22-byte EOCD plus maximum 16-bit comment).
3. Searches backward for an EOCD signature whose comment length reaches the end of the tail.
4. Rejects nonzero disk numbers.
5. If count/size/offset sentinel values indicate ZIP64, reads the ZIP64 locator and fixed ZIP64 EOCD prefix.
6. Checks that the central-directory range is inside the file.
7. Parses each central-directory file header and its variable name/extra/comment fields.
8. Handles ZIP64, WinZip AES, and PKWARE Strong Encryption extra fields.
9. Records the zero-based central-directory ordinal.

The parser validates central-directory record count and consumed byte count. It does not parse data descriptors, resolve every ZIP64 extensible-data-sector variation, or support multi-disk archives.

## 2. Local-header validation

`payload_offset()` in `src/zip_entry.cpp` reads the 30-byte local header, checks its signature, verifies method and general-purpose flags against the central-directory record, reads and compares the filename, then computes the start of the payload from the local name/extra lengths.

The local AES extra field is not currently compared with the central-directory AES metadata. Data-descriptor contents are not independently validated.

## 3. ZIP decompression

- DEFLATE uses zlib raw mode (`inflateInit2(..., -MAX_WBITS)`).
- BZIP2 uses libbz2 streaming APIs.
- ZIP-LZMA uses the ZIP-specific prefix/properties framing followed by liblzma raw LZMA1 decoding.
- XZ uses liblzma's XZ stream decoder.
- Zstandard uses libzstd streaming APIs.
- Stored data is copied directly.

The in-tree full-entry paths generally buffer the compressed member and produce the decoded member in memory. Specialized range paths stream compressed input and decoded output through fixed 64 KiB buffers, retaining only the requested output interval.

## 4. Zstandard frame index

`scan_zstd_frames_file(path, base, bytes)` streams exactly the requested file region through a Zstandard DStream. On each completed frame it records:

```text
compressed_offset  relative to the scanned member
compressed_size
logical_offset     cumulative decoded position
logical_size       decoded frame length
```

The implementation counts decoded bytes, so it does not depend on frame content-size metadata. It checks offset/size accumulation for 64-bit overflow and rejects empty, truncated, or trailing/incomplete payloads.

`read_zstd_range_file()` validates that frame records are contiguous in logical order and match the declared member size. It decodes the intersecting frames for a partial read. If CRC verification is enabled, it decodes all frames and updates CRC-32 over all decoded bytes while copying only the requested slice.

The frame list is currently rebuilt on every ZIP Zstandard range request. It is not saved in the generic index file.

## 5. Encryption internals

### ZipCrypto

The implementation maintains the three traditional 32-bit keys, updates them per password/plaintext byte, decrypts the 12-byte header, and checks its final byte. If general-purpose bit 3 indicates a data descriptor, it uses the high byte of DOS time; otherwise it uses the high CRC byte.

### WinZip AES

The implementation:
- maps strength 1/2/3 to 16/24/32-byte AES keys,
- derives encryption key, authentication key, and two-byte verifier with PBKDF2-HMAC-SHA1 (1000 rounds),
- checks the verifier,
- computes HMAC-SHA1 over ciphertext and compares the first 10 bytes in constant time,
- decrypts using the WinZip AES little-endian 32-bit counter convention.

The current extraction path buffers the encrypted payload and decrypted compressed stream. Encrypted range reads are not implemented as cipher/codec checkpoint reads.

### PKWARE Strong Encryption

The metadata parser recognizes general-purpose bits 0 and 6 together and parses selected fields from extra field `0x0017`. Password decryption is deliberately not attempted. The implementation returns an explicit error rather than inventing a key derivation function.

## 6. libarchive fallback

Selected legacy ZIP methods are delegated to system libarchive. The code enables all filters and ZIP format support, optionally registers a passphrase, walks entries to the recorded ordinal, and cross-checks the pathname and uncompressed size before extraction.

The fallback depends on local libarchive build capabilities and assumes traversal order corresponds to the ZIP central-directory order. It is not a general libarchive-based archive reader and is not used for ZIP directory parsing.

## 7. Generic index file

`index.hpp` defines:

- `Fingerprint { size, mtime, sha256 }`
- `Checkpoint { logical, compressed, state }`
- `Index { version, fingerprint, points }`

`fingerprint()` hashes one file with SHA-256 and records file size and filesystem modification time.

`save()` writes an `ARCI` magic, version, fingerprint fields, checkpoint count, and each checkpoint's logical offset, compressed offset, and opaque state bytes to a temporary path before renaming it.

`load()` validates magic, version, fingerprint equality, checkpoint count limit, state-size limit, and truncation.

Important limitations of this first serialization format:
- fields are written in host-native byte order and native integer representation,
- there is no whole-file checksum or authenticated integrity,
- there is no codec/configuration identifier,
- there is no multi-volume fingerprint,
- there is no explicit compatibility migration framework,
- there is no fsync/durable-rename protocol,
- the checkpoint API is not connected to any decoder,
- no current codec exports or restores `Checkpoint::state`.

Treat this as a prototype container, not a production persistence format.

## 8. Test executable

`tests/test.cpp` is a single assertion-based test executable. It creates temporary ZIP-like fixtures and exercises parser, extraction, range, encryption, Zstandard frame, and index save/load behavior.

The current test executable is useful regression coverage but does not replace a broad external archive corpus, fuzzing, cross-platform CI, or decoder differential testing.
