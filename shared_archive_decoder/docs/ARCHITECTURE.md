# Architecture

## 1. Purpose

`arcidx` is an archive-decoding library prototype. Its intended role is to expose archive members as readable byte streams to graphics applications, while eventually supporting efficient seeking into compressed and solid archives.

The current source is substantially narrower than that target: it implements a ZIP directory reader, ZIP member extraction, a generic fingerprinted checkpoint container, and Zstandard frame scanning/range extraction. It does **not** yet provide the complete multi-format architecture described by the long-term requirements.

## 2. Current source layout

```text
include/arcidx/
  index.hpp          Fingerprints and generic checkpoint/index data structures
  zip_directory.hpp  ZIP central-directory model and parser API
  zip_entry.hpp      ZIP extraction and range-read API
  zstd_frames.hpp    Zstandard frame index and range-read API
src/
  index.cpp          SHA-256 fingerprinting and index serialization
  zip_directory.cpp  EOCD, ZIP64 EOCD, central-directory and extra-field parsing
  zip_entry.cpp      ZIP payload validation, decryptors, codecs, libarchive fallback
  zstd_frames.cpp    Bounded-memory Zstandard frame scanning and range decoding
tests/
  test.cpp           Single executable containing the current regression tests
```

The build produces one static library target, `arcidx`, and one test executable, `arcidx_tests`.

## 3. Current data flow

### ZIP metadata

1. `read_zip_directory(path)` opens the archive.
2. It searches the permitted tail region for the End of Central Directory (EOCD).
3. It reads ZIP64 metadata when sentinel values indicate ZIP64.
4. It parses central-directory records and supported extra fields.
5. It returns `ZipDirectory`, whose entries preserve their central-directory ordinal.

The parser currently rejects multi-disk archives. It is an in-tree ZIP parser, not a wrapper around libarchive's ZIP metadata API.

### ZIP member extraction

1. `read_zip_entry()` validates the local header against central-directory metadata.
2. It reads the compressed payload into memory.
3. It decrypts supported password-protected payloads, if applicable.
4. It dispatches to the selected decompressor.
5. It validates output size and, when requested, CRC-32 (or WinZip AES authentication rules).

Some legacy methods are delegated to libarchive. That fallback walks entries by central-directory ordinal and checks the selected name and size.

### ZIP range extraction

`read_zip_entry_range()` has specialized range paths:

- Stored: direct payload access; optional CRC verification scans the whole member.
- DEFLATE: file-backed streaming decode with fixed buffers.
- BZIP2: file-backed streaming decode with fixed buffers.
- ZIP-LZMA and XZ: file-backed streaming decode with fixed buffers.
- Zstandard: scan concatenated frames, then decode the frames intersecting the requested logical range. With CRC verification enabled, all frames are decoded to verify the whole member.

These are streaming range readers, not general random-access readers. Except Stored and frame-aligned Zstandard reads, decoding begins at the start of the relevant compressed stream/frame. The Zstandard frame index is rebuilt for each range request and is not persisted.

## 4. Intended target architecture

The desired end state is a shared archive core with format adapters and graphics-framework adapters:

```text
SDL 1.2 adapter ─┐
SDL 2 adapter   ─┤
SDL 3 adapter   ─┼── arcidx public stream API
SFML 2 adapter  ─┤          │
SFML 3 adapter  ─┘          ├── format readers
                            │    ├── ZIP/ZIP64
                            │    ├── 7z
                            │    └── RAR3/4/5
                            │
                            ├── codec/filter pipelines
                            ├── password/encryption providers
                            └── persistent index/checkpoint store
```

This diagram is a target, not a description of current code. None of the five SDL/SFML adapters is present in this source snapshot. Neither 7z nor RAR decoding is present.

## 5. Core abstractions to preserve

- **Archive**: owns the source identity, format metadata, and member catalogue.
- **Entry**: identifies a member and its logical uncompressed size.
- **Reader**: provides sequential reads and seeks without exposing codec internals.
- **Codec pipeline**: represents decompression and post-processing filters.
- **Checkpoint**: a codec-defined, versioned restart state at a logical/compressed position.
- **Index**: binds checkpoints to an exact archive fingerprint and codec/configuration identity.

The current public API does not yet implement the first four as general cross-format abstractions. Avoid presenting `ZipEntry` as a format-neutral entry type.

## 6. Dependency direction

Format parsing and codec code should not depend on SDL or SFML. Framework adapters should depend on the public stream abstraction only. The core should not include framework headers.

The current library links zlib, bzip2, liblzma, OpenSSL Crypto, libarchive, and libzstd. CMake also requires pkg-config to locate libzstd.

## 7. Error model

The current API reports failures using standard C++ exceptions, generally `std::runtime_error` for malformed or unsupported archive data and `std::out_of_range` for invalid ranges. A future stable public API should define typed error categories (I/O, malformed archive, unsupported feature, authentication, integrity failure, stale index, and resource limit) without leaking third-party library error types.

## 8. Security boundaries

Treat archive bytes, filenames, extra fields, passwords, and checkpoint files as untrusted input. Validate all offsets and sizes before seeking or allocating. Fail closed for encryption modes that are parsed but not decrypted. Do not silently downgrade authentication or integrity checks.
