# Shared archive decoder core (checkpoint infrastructure)

This is the shared C++20 core intended to sit beneath SDL 1.2/2/3 and SFML 2/3
adapters. It deliberately separates archive metadata/streaming from codec
checkpoint state.

## What is implemented here

* A versioned, endian-defined checkpoint container with SHA-256 integrity.
* Atomic index writes (temporary file + rename).
* Archive identity validation using size, modification time and SHA-256.
* A codec-independent checkpoint interface and pipeline snapshot envelope.
* A bounded checkpoint scheduler and nearest-checkpoint lookup.
* A seekable output abstraction that restores the closest checkpoint and
  decodes forward.
* Unit tests for serialization, corruption detection, archive invalidation,
  checkpoint selection and restore/seek behavior.

## Important limitation

This package is **not yet a working 7z/RAR solid decoder**. The `CodecState`
interface is the seam where the actual codec state exporters/importers must be
implemented. No fake LZMA/PPMd/RAR snapshots are provided. In particular,
wrapping libarchive's public sequential extraction API cannot produce these
snapshots.

The following codec work is still required before claiming solid seeking:
* 7z: instrument the 7-Zip/LZMA SDK decoder internals to export/import LZMA,
  LZMA2, PPMd and filter-chain state.
* RAR3/4/5: instrument the corresponding UnRAR unpacker internals to export/
  import dictionary, tables, model, filters and crypto state.
* Parse each archive's coder graph and map folder output offsets to member files.
* Add real-world solid fixture tests against 7-Zip/UnRAR reference extraction.

The LZMA SDK is public domain; upstream describes its decoder and 7z sources at
https://www.7-zip.org/sdk.html. UnRAR source may be used to handle RAR archives
under its stated terms; include the required licence paragraph when distributing
modified UnRAR source: https://github.com/pmachapman/unrar/blob/master/license.txt.

## Build

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Requires C++20 and OpenSSL Crypto. The test suite uses a deterministic fake
codec solely to test the checkpoint manager; it does not test LZMA, PPMd, 7z,
or RAR decoding.


## Added: libarchive extraction backend

`ArchiveReader` now provides format auto-detection, entry listing, full-entry
extraction, password configuration, and range reads. Range reads reopen the
archive and discard bytes up to the requested offset. This is a correctness
fallback, not random-access solid seeking.

Capabilities depend on the installed libarchive build. Upstream documents ZIP,
ZIP64, traditional PKZIP encryption, WinZip AES, ZIPX methods including BZIP2,
Zstandard, PPMd, LZMA and XZ, plus 7z and RAR/RAR5 with format limitations:
https://github.com/libarchive/libarchive

This integration does not add decoder state serialization to libarchive.
Therefore it does not meet the persistent solid 7z/RAR checkpoint requirement.
