# Specifications and acceptance criteria

## Product goal
One shared C++ archive-reading core with five thin integrations: SDL 1.2, SDL 2.x, SDL 3.x, SFML 2.x, and SFML 3.x. This is an unarchiver, not an archiver. Expose archive entries as readable streams and support random access where decoder state permits it.

## Format requirements
**ZIP/ZIP64:** Stored, DEFLATE, Deflate64, Shrink, Implode, BZIP2, ZIP-LZMA, XZ, Zstandard, PPMd, and other deliberately selected backends. Support ZipCrypto and password-based WinZip AES-128/192/256. Certificate encryption is deferred.

**7z:** solid archives; LZMA, LZMA2, PPMd, Copy; Delta, BCJ, BCJ2, ARM, ARM64, ARMT, PPC, IA64, SPARC, RISC-V filters.

**RAR:** solid RAR3, RAR4, and RAR5, subject to compatible unarchiver code and licence terms.

## Solid random access
Persist decoder checkpoints, never decompressed blocks or whole decompressed solid folders. Build indexes immediately when absent. Fingerprint every archive volume, detect updates, reject stale/corrupt indexes, and restore close enough to a requested range to avoid decoding the solid stream from its beginning.

## Stream interfaces
Provide a common seekable/readable stream abstraction, then SDL 1.2/2 `SDL_RWops`, SDL 3 `SDL_IOStream`, and SFML 2/3 `sf::InputStream` adapters. The core must not depend on SDL/SFML headers.

## Persistence and security
The index must be versioned, endian-defined, bounded, checksummed, and atomically updated. Never serialize raw C++ object layouts or pointers. Validate offsets and lengths before allocation/I/O. Password and authentication failures must fail closed.

## Acceptance criteria
- Compare extraction and arbitrary range reads with trusted reference tools/fixtures for every supported method.
- Test correct, incorrect, and empty passwords as applicable.
- Test malformed, truncated, oversized, and adversarial metadata.
- Test index invalidation after archive changes and across all volumes.
- Prove checkpoint serialize/restore equivalence with uninterrupted decoding.
- Verify memory bounds and absence of persistent decompressed-block caches.
- Build/test Windows, Linux, and macOS.
- Test each framework adapter independently.

## Current status
The snapshot is a ZIP-oriented prototype. Solid checkpoint restoration, 7z, RAR, and all five adapters remain unimplemented. See `FORMATS.md`.
