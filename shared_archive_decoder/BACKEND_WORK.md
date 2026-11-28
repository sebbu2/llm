# Required codec backend work (not implemented in this package)

## 7z / LZMA SDK
Use the public-domain LZMA SDK sources. Do not snapshot C++ objects by copying
their raw memory. Add explicit versioned serializers for:
- LZMA decoder probability arrays, state, reps, range/code, dictionary ring,
  dictionary position and pending input/output.
- LZMA2 chunk/control state and reset flags, plus the embedded LZMA state.
- PPMd allocator arena, model references as arena-relative offsets, contexts,
  range coder and all model-specific fields.
- Every filter node in the 7z coder graph, in graph order, including BCJ2's
  multiple input cursors and range state.

The public SDK extraction API does not itself provide these serializable
snapshots. Instrumenting decoder internals is mandatory.

## RAR3 / RAR4 / RAR5
Use UnRAR as an extraction implementation, with its licence paragraph retained.
Add explicit save/restore support for each unpacker generation, including
dictionary/window, tables/models, bit/range state, filter state, solid history,
and encryption state. Do not serialize raw object memory or pointers.

## Acceptance tests
For each codec, generate solid archives with several files; capture checkpoints
at non-file boundaries; terminate and restart; restore from persisted checkpoints;
compare random reads against a trusted full sequential extraction. Include
encrypted fixtures, multi-volume fixtures, filter chains, corrupted indexes,
archive replacement and version mismatch tests.
