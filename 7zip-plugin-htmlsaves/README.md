# 7z-saves-plugin

7-Zip format handler that opens and writes `.save` and `.savesbundle` files
(Twine/SugarCube, Harlowe-style exports, Potato VN Engine, other HTML game engines).

## What you see in 7-Zip

| Archive          | Items listed                                   |
|------------------|------------------------------------------------|
| `x.save`         | one `.json` (the decoded payload)              |
| `x.savesbundle`  | for each save `N`: `N.save` (raw) **and** `N.json` (decoded) |

`N.save` is the stored bytes, untouched. `N.json` is the same save converted to JSON.

## Update rules (what makes the round trip byte-exact)

* An entry stays while either `N.save` or `N.json` is present; delete both to remove it.
* If both are present, the **new/modified** one wins; ties go to `.save`.
* Untouched rows keep the original bytes (never re-encoded). Only a new/edited `.json` is re-encoded,
  using the archive's detected encoding (LZString-base64 if unknown).
* Bundles are written canonically: entries sorted by name, fixed timestamps, deterministic deflate.
  Extract one `.save`, delete it, add it back, and the bundle is identical to the original.
  A bundle made by another tool is normalised the first time it is modified; after that it is stable.

## Formats, and what is verified vs. assumed

Implemented and unit-tested: payload encodings **plain JSON, LZString-base64 (SugarCube's `Save.*.export`),
base64, base64+zlib, gzip, zip-with-one-.json**, auto-detected. Bundle containers: **zip** and
**JSON map** (`{"slot0":"<serialized save>",...}`, the shape of SugarCube's serialize-all).

**Assumed, not verified against real files:** I couldn't find a public spec for `.savesbundle` or for
Potato VN Engine's `.save`. If your real files differ (different container, extra metadata, different
naming), send me one sample of each; adding a codec/container is a small change in `src/savefmt.cpp`.

## Tests

    make test                 # core unit tests (222 checks, incl. the identity test), no 7-Zip needed
    make tools                # builds build/savetool (fixture generator)
    tests/roundtrip_7z.sh     # end-to-end through a real 7z binary with the plugin installed

## Building the plugin  (untested: needs the 7-Zip source tree)

`sevenzip/SaveHandler.cpp` is the 7-Zip glue. It was written against 7-Zip 23.01+ and has **not** been
compiled; expect to adjust `REGISTER_ARC_R` arguments or include paths for your version.

1. Copy `sevenzip/SaveHandler.cpp`, `src/savefmt.cpp`, `src/lzstring.cpp`, `include/savefmt.h`
   into `CPP/7zip/Archive/Saves/` of the 7-Zip source.
2. Use `CPP/7zip/Bundles/Format7zF` as the template for a small format DLL: replace its object list with
   the three .cpp files above, add `-lz` (or zlib sources), keep `ArchiveExports.cpp`/`DllExports2.cpp`.
3. Put the DLL in `7-Zip\Formats\` next to `7z.dll` (the `Formats` folder is how 7-Zip loads external format DLLs).
