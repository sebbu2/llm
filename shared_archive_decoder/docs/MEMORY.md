# Decoder Memory and Checkpoint Policy

## 1. Meaning of “memory” in this project

This document concerns runtime decoder memory and persistent index contents. It does not describe application/user data storage.

The project has a strict distinction between:

- **Decoded output**: bytes belonging to extracted files.
- **Decoder state**: internal history needed by a codec to continue decoding.
- **Checkpoint metadata**: positions, identifiers, lengths, checksums, and version information.

Persistent decompressed output blocks are not an acceptable substitute for decoder checkpoints.

## 2. Runtime memory targets

Large archive members should be processed incrementally. The current range readers use fixed 64 KiB input/output buffers for DEFLATE, BZIP2, ZIP-LZMA, XZ, and Zstandard paths.

The requested output slice necessarily occupies memory proportional to the requested length. Full-entry APIs return a vector and therefore necessarily allocate memory proportional to the complete decoded entry.

The current Zstandard scan stores one small record per frame. It does not retain decoded frame contents.

## 3. What a solid-stream checkpoint must contain

The exact fields are codec-specific. Depending on the decoder, a checkpoint may need:

- dictionary/ring-buffer contents and current dictionary position,
- entropy/probability model state,
- range coder or bit reader state,
- LZMA state and repeat distances,
- PPMd allocator arena and model/context references represented safely,
- filter history and instruction position,
- BCJ2 multi-stream positions and probability state,
- compressed input position and pending input bytes,
- logical output position and pending output bytes,
- encryption/cipher state and authentication progress where applicable,
- solid-folder identity and member mapping.

Do not serialize raw C++ object memory or pointer values. Use explicit versioned fields and offsets into serialized arenas.

## 4. Codec notes

- **LZMA**: dictionary, range decoder, probability models, LZMA state, repeat distances, positions, and pending input/output.
- **LZMA2**: LZMA state plus chunk/control state, reset flags, properties, and dictionary state.
- **PPMd**: model arena, allocator state, contexts, range decoder, and references converted to relocatable offsets.
- **Copy**: input/output position is usually sufficient.
- **Delta**: circular history and current position.
- **BCJ family**: instruction position and pending bytes; exact state depends on filter.
- **BCJ2**: all stream positions plus range/probability state.
- **RAR3/4/5**: dictionary, entropy tables/models, bit/range decoder, filters, solid history, and encryption state; format generations must be handled separately.

These are requirements for future integrations, not implemented serializers in this repository.

## 5. Persistent index invariants

A valid index must be tied to the exact archive input. At minimum, include cryptographic content identity and size. Modification time is useful as a quick invalidation signal but must not replace content hashing.

For multi-volume archives, include every volume in a stable ordered fingerprint.

The loader must reject:
- unknown versions,
- unsupported codec/backend identifiers,
- archive fingerprint mismatches,
- invalid offsets or non-monotonic checkpoint sequences,
- excessive checkpoint counts or payload lengths,
- truncated or corrupt records,
- mismatched filter/encryption configuration.

A checkpoint must never be trusted merely because its filename matches the archive.

## 6. Current implementation limitations

The current generic index records one file's size, modification time, and SHA-256, and can store opaque checkpoint byte arrays. It is not connected to a codec, has no multi-volume support, and uses host-native serialization without a whole-index checksum. It is a prototype only.

The Zstandard frame table is not persisted. No current codec produces or restores solid-stream snapshots.

## 7. Cache policy

Do not persist:
- extracted member contents,
- decompressed blocks for later reads,
- full decompressed solid folders,
- decoded frame payloads as a seek cache.

Allowed persistent content:
- codec state needed to resume decoding,
- compressed/logical offsets,
- archive/volume fingerprints,
- format and codec metadata needed to interpret the state,
- integrity checksums and version information.
