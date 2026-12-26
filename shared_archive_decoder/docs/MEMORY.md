# Memory and checkpoint policy

## Non-negotiable policy
Do not persist decompressed blocks, extracted files, or decompressed solid folders as the random-access index. Persist decoder state instead.

## Three data classes
1. **Decoded output:** caller-visible bytes; retain only bounded transient buffers.
2. **Live decoder state:** in-memory history and entropy/model state needed to continue decoding.
3. **Checkpoint metadata:** a versioned serialization of decoder state, archive position, and validation information.

## Expected codec state
Exact details depend on the selected decoder backend. Typical state includes:
- **LZMA:** range coder, probability models, LZMA state, repeat distances, dictionary ring, positions, pending input/output.
- **LZMA2:** LZMA state plus chunk/control state, reset flags, and properties.
- **PPMd:** model arena and contexts, allocator state, range decoder.
- **Copy:** compressed and uncompressed positions.
- **Delta:** circular history and current position.
- **BCJ:** instruction position and pending bytes.
- **BCJ2:** four input streams, range coder, probability state, pending bytes.
- **RAR3/4/5:** version-specific dictionary, entropy tables, bit/range state, filters, solid history, and relevant encryption state.

A checkpoint format is tied to the exact decoder/backend version it serializes.

## Fingerprints and invalidation
Fingerprint every volume with robust identity data; size and timestamp alone are insufficient. Reject indexes with invalid signatures, unsupported versions, mismatched fingerprints, invalid offsets, unreasonable counts, or checksum failures. Treat index bytes as untrusted input.

## Current limitation
The generic index stores opaque byte vectors and basic file fingerprints, but no codec supplies restorable state. The solid random-access requirement is not met.
