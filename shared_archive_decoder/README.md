# Shared archive decoder backend (incremental)

This increment adds real **concatenated Zstandard frame indexing and byte-range extraction** (each frame is an independent restart point), plus a fingerprinted binary index container.

Build: `cmake -S . -B build && cmake --build build && ctest --test-dir build --output-on-failure`

Frame indexing requires each frame to advertise its content size. This module is not a solid-archive checkpoint engine for ZIP/7z/RAR and does not yet serialize DEFLATE, LZMA, PPMd, or UnRAR decoder state. The index stores opaque state bytes supplied by codec implementations; no raw object dumps.

## Raw DEFLATE checkpoints

The new `deflate_index.hpp` indexes a raw DEFLATE payload (ZIP method 8's compressed bytes, not its headers). It records block-boundary byte/bit positions and the preceding 32 KiB dictionary. Range reads restore the nearest checkpoint and inflate forward only as far as necessary. This stores decoder continuation data, not decoded-entry caches.

The caller must supply the exact payload offset and compressed size from ZIP metadata. ZIP/ZIP64 parsing, data descriptors, encryption wrappers, multi-disk ZIP, and persistence integration for these codec checkpoints are not yet implemented. This is not a full ZIP reader.

## ZIP / ZIP64 central-directory parser

`zip_directory.hpp` now parses the ZIP end-of-central-directory record, ZIP64 locator/EOCD, central directory entries, and ZIP64 extended size/offset fields. It exposes method IDs, flags, CRC, compressed/uncompressed sizes, and local-header offsets, including traditional and strong-encryption flag detection. It rejects multi-disk archives rather than silently misreading them.

This is metadata parsing only: local-header/data-descriptor validation, encrypted payload decoding, decompression, and solid codec checkpoints are separate unfinished work.
