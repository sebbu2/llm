# Universal Windows Media & Image Extensions

A drop-in Windows codec and shell extension suite replicating and unifying Microsoft's store extensions (HEIF, WebP, JPEG XL, Raw Image, HEVC, AV1, MPEG-2) while extending support to **all formats handled by `libvips`, `ImageMagick`, and `FFmpeg`**, plus **Apple `CgBI` PNGs** and **multi-frame animated GIFs**.

## Components

1. **`UniversalImageCodec.dll` (WIC Decoder)**
   - Implements `IWICBitmapDecoder` and `IWICBitmapFrameDecode`.
   - Includes `CgBIFixer` to transparently convert Apple Xcode-optimized PNGs (`CgBI` chunk, raw deflate, BGRA premultiplied alpha) into standard RGBA bitmaps.
   - Uses `libvips` as primary fast-path decoder (including multi-page animated GIFs) and `ImageMagick` as secondary fallback.
2. **`UniversalMediaMFT.dll` (Media Foundation Transform & Demuxer)**
   - Implements `IMFTransform` (registered with low merit `1` so Windows hardware inbox decoders always take precedence) and `IMFByteStreamHandler` (demuxing `.mkv`, `.webm`, `.flv`, `.ogg`, `.opus`, `.mpg`, `.ts` via `libavformat`).
3. **`UniversalThumbnailHandler.dll` (Windows Shell Thumbnail Provider)**
   - Implements `IInitializeWithStream` and `IThumbnailProvider` to render File Explorer thumbnails for exotic image, RAW, and video formats.
4. **`FormatInfoApp.exe` (Diagnostic Utility)**
   - Inspects registered WIC and Media Foundation handlers and allows live test-decoding of sample files.

## Building with CMake & vcpkg

```powershell
# 1. Install dependencies via vcpkg
vcpkg install --triplet x64-windows

# 2. Configure & Build
cmake -B build -S . -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"
cmake --build build --config Release

# 3. Register COM Servers (Developer Mode / Elevated Prompt)
regsvr32 build\UniversalImageCodec\Release\UniversalImageCodec.dll
regsvr32 build\UniversalMediaMFT\Release\UniversalMediaMFT.dll
regsvr32 build\UniversalThumbnailHandler\Release\UniversalThumbnailHandler.dll

# 4. Generate Sample Files
python Scripts\generate_samples.py
```
