// KeyFinder.h -- recovers a Godot script_encryption_key automatically from a companion
// executable, instead of asking the person to type 64 hex characters.
//
// Two strategies, tried in order, both checked against a caller-supplied verifier so a
// wrong guess can never be returned:
//
//  1. PE heuristic (Windows x64 export templates), following the approach documented by
//     Titoot/KeyDot (https://github.com/Titoot/KeyDot, MIT):
//       a. find the literal error string Godot prints when a wrong key is used
//          ("Can't open encrypted pack directory.") in the file;
//       b. find a `lea reg, [rip+disp]` instruction in an executable section that
//          references that string -- i.e. the code path that failed;
//       c. within a short window after it, find a `mov reg, [rip+disp]` instruction:
//          it loads a pointer to the key from a fixed global;
//       d. dereference that pointer; the 32 bytes there are the candidate key.
//     This is a handful of candidates, verified in microseconds.
//
//  2. Brute-force fallback: scan the file (or, when a PE was parsed, just its data
//     sections) for any 32-byte window that verifies. This is format-agnostic (works for
//     an ELF, a Mach-O binary, a .wasm export, or a PE the heuristic missed), the same
//     idea as DmitriySalnikov/GodotPCKExplorer's Bruteforcer, but slower.
//
// The verifier is expected to be cheap for the vast majority of candidates (see
// PckCrypto::DecryptBlockWithPrev) and to only fall back to a full decrypt + MD5 check
// for the few candidates that pass a first filter; KeyFinder itself has no opinion on
// what is being decrypted.

#pragma once

#include "PckCrypto.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace KeyFinder {

typedef unsigned char Byte;

// Returns true and fills outKey[32] as soon as `verify` accepts a candidate.
// `budget` caps how many bytes the brute-force fallback (strategy 2) will scan, to keep
// a search bounded on a huge or unrecognized file; the PE heuristic ignores it.
struct Options
{
    uint64_t bruteForceByteBudget = 64ull * 1024 * 1024; // 64 MiB of candidate offsets
};

bool FindEncryptionKey(const std::vector<Byte> &companion,
                       const std::function<bool(const Byte key[32])> &verify,
                       Byte outKey[32], const Options &options = Options());

// Builds the list of sibling file names worth trying next to a .pck, in order of
// likelihood: same base name with a platform executable extension (or none, for Linux),
// then a macOS .app bundle's main binary. `pckName` is the pck's own file name (not a
// full path: 7-Zip's volume callback resolves names against the pck's own folder).
std::vector<std::wstring> CandidateCompanionNames(const std::wstring &pckName);

} // namespace KeyFinder
