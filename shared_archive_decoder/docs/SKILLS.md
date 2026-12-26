# Developer skills and workflow

## Build workflow
C++20, CMake, cross-platform dependency discovery for zlib, BZip2, liblzma, OpenSSL, libarchive, and Zstandard; reproducible builds and CI on Windows/Linux/macOS.

```sh
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build --output-on-failure
```

## Binary format engineering
ZIP/ZIP64 end records, central directory, local headers, extra fields, descriptors, encryption metadata; 7z/RAR metadata, solid-folder relationships, multi-volume handling; defensive parsing, overflow prevention, bounds checks, malformed-input tests.

## Codec engineering
Streaming decompression and range accounting; Zstandard frame scanning; LZMA/LZMA2, PPMd, Copy, Delta, BCJ/BCJ2, and RAR decoder state; stable checkpoint serialization and restoration.

## Security engineering
Password derivation and authentication; fail-closed wrong-password/corruption handling; untrusted index parsing, resource limits, fuzzing, sanitizers.

## Framework integration
SDL 1.2/2 `SDL_RWops`; SDL 3 `SDL_IOStream`; SFML 2/3 `sf::InputStream`; correct ownership, lifetime, seeking, short-read, and error semantics.

## Required discipline
Separate current implementation from target requirements. Do not mark a feature complete until code, fixtures, and tests demonstrate it. Record external component versions and licences.
