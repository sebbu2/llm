# Universal Windows Media & Image Extensions

A unified, fallback-first Windows codec and shell extension suite replicating Microsoft's first-party extensions (HEIF, WebP, JPEG XL, Raw Image, HEVC, AV1, MPEG-2) while expanding native support in **Microsoft Photos**, **Movies & TV**, **Windows Media Player**, and **File Explorer** to **249 file formats** across `libvips`, `ImageMagick` or `GraphicsMagick`, and `FFmpeg`—plus **Apple `CgBI` PNGs** and **animated GIF/WebP**.

## Features
- **Swappable Magick Engine (`-DUSE_GRAPHICSMAGICK=ON|OFF`)**: Compile against either `ImageMagick++` or `GraphicsMagick++` via `MagickCompat.hpp`.
- **Reproducible / Deterministic Builds**: Configured with MSVC `/Brepro`, `/ZH:SHA_256`, `/experimental:deterministic`, .NET `<Deterministic>true</Deterministic>`, pinned `vcpkg-configuration.json` baseline, and timestamp normalization in `Scripts/build_reproducible.ps1`.
- **Strict Fallback Arbitration**:
  - WIC decoder registers only when Windows native codecs cannot decode a stream or format.
  - Media Foundation MFT registers with `MFTSetMerit(..., 1)` so hardware inbox decoders (HEVC/AV1/VP9) always take priority.

## Reproducible Build Instructions

```powershell
# Build with ImageMagick++ (default)
.\Scripts\build_reproducible.ps1 -MagickBackend ImageMagick

# Or build with GraphicsMagick++
.\Scripts\build_reproducible.ps1 -MagickBackend GraphicsMagick
```
