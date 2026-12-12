# Universal Windows Media, Optical Disc & Image Extensions (v3)

Extends Windows WIC, Media Foundation, and Shell Thumbnails across **269 file extensions** with:
- **Image & Raster Engines**: `libvips`, swappable `ImageMagick++` or `GraphicsMagick++` (`-DUSE_GRAPHICSMAGICK=ON|OFF`), Apple `CgBI` PNG normalization, and animated GIF/WebP/APNG decoding.
- **Video, Audio & Broadcast Engines**: `FFmpeg` (`avcodec`, `avformat`, `swscale`, `swresample`), `libdvbpsi` (DVB PSI tables), and `libdvbcsa` (DVB-CSA descrambling).
- **CD-Video, DVD, Blu-ray & HD-DVD Menus + Playback**: `libdvdcss`, `libdvdread`, `libdvdnav`, `libbluray`, `libaacs`, `libbdplus`, plus White/Red Book CD-Video (VCD/SVCD PBC) and HD-DVD (`HVDVD_TS` / `.EVO`) menu navigation.
- **Reproducible Builds**: MSVC `/Brepro /ZH:SHA_256 /experimental:deterministic`, .NET `<Deterministic>true</Deterministic>`, pinned `vcpkg-configuration.json`, and `Scripts/build_reproducible.ps1`.
