# Architecture

## Current snapshot
This is a ZIP-focused C++20 prototype, not yet the complete multi-format, multi-framework library. `include/arcidx/` contains public declarations; `src/` contains ZIP parsing, entry reading/decryption, generic index handling, and Zstandard frame scanning; `tests/test.cpp` is an assertion-based fixture test; CMake defines dependencies and build configuration.

## Current data flow
1. Locate ZIP EOCD and parse the central directory, including ZIP64 and supported encryption metadata.
2. Resolve the local header and compressed payload range.
3. Select a decoder by ZIP method.
4. Authenticate/decrypt encrypted payloads where supported.
5. Serve the requested range. Stored data is directly addressable. Most streaming codecs restart at entry start. Zstandard builds a transient frame table and decodes intersecting independent frames.

## Target architecture
Separate format frontends (ZIP/ZIP64, 7z, RAR3/4/5), an archive-stream abstraction, codecs and filters, codec-owned checkpoint serialization, a persistent index, and framework adapters. The five thin adapters are SDL 1.2 `SDL_RWops`, SDL 2 `SDL_RWops`, SDL 3 `SDL_IOStream`, SFML 2 `sf::InputStream`, and SFML 3 `sf::InputStream`. All adapters must share the same archive core.

## Important boundary
The generic index currently stores opaque checkpoint bytes but does not capture or restore real decoder state. It does not provide persistent random access into solid 7z/RAR streams. A sequential API such as libarchive `archive_read_data()` does not expose the compressed offsets and serializable codec state required for this feature.
