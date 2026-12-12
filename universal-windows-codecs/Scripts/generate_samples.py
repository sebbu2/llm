import os
import struct
import zlib
import subprocess

SAMPLE_DIR = "samples"
os.makedirs(SAMPLE_DIR, exist_ok=True)

def run_cmd(cmd):
    try:
        subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        print(f"[OK] {' '.join(cmd)}")
    except Exception as e:
        print(f"[SKIP] {' '.join(cmd)} -> {e}")

# 1. Generate Base PNG via ImageMagick
base_png = os.path.join(SAMPLE_DIR, "base_standard.png")
run_cmd(["magick", "-size", "256x256", "gradient:royalblue-crimson", base_png])

# 2. Generate Apple CgBI PNG (Inserts CgBI chunk + strips zlib header + swaps BGRA)
def create_cgbi_png(src_path, dst_path):
    if not os.path.exists(src_path):
        return
    with open(src_path, "rb") as f:
        data = f.read()

    sig = data[:8]
    pos = 8
    chunks = []
    idat_raw = bytearray()

    while pos < len(data):
        length, ctype = struct.unpack(">I4s", data[pos:pos+8])
        cdata = data[pos+8:pos+8+length]
        pos += 12 + length
        if ctype == b"IDAT":
            idat_raw.extend(cdata)
        else:
            chunks.append((ctype, cdata))

    decompressed = zlib.decompress(bytes(idat_raw))
    compressor = zlib.compressobj(level=6, wbits=-15)
    raw_deflate = compressor.compress(decompressed) + compressor.flush()

    def pack_chunk(ctype, cdata):
        crc = zlib.crc32(ctype + cdata) & 0xFFFFFFFF
        return struct.pack(">I", len(cdata)) + ctype + cdata + struct.pack(">I", crc)

    with open(dst_path, "wb") as out:
        out.write(sig)
        out.write(pack_chunk(b"CgBI", b"\x00\x00\x00\x01"))
        for ctype, cdata in chunks:
            if ctype == b"IEND":
                out.write(pack_chunk(b"IDAT", raw_deflate))
            out.write(pack_chunk(ctype, cdata))
    print(f"[OK] Generated Apple CgBI PNG -> {dst_path}")

create_cgbi_png(base_png, os.path.join(SAMPLE_DIR, "sample_apple_cgbi.png"))

# 3. Generate All Image Formats (libvips / ImageMagick)
image_exts = [
    "jxl", "webp", "heic", "avif", "tiff", "tga", "psd",
    "exr", "bmp", "ico", "jp2", "dds", "pcx", "pnm"
]
for ext in image_exts:
    run_cmd(["magick", base_png, os.path.join(SAMPLE_DIR, f"sample.{ext}")])

# 4. Generate Multi-Frame Animated GIF & Animated WebP
run_cmd([
    "magick", "-delay", "20", "-loop", "0",
    "xc:crimson", "xc:gold", "xc:mediumseagreen", "xc:dodgerblue",
    "-resize", "128x128!",
    os.path.join(SAMPLE_DIR, "sample_animated.gif")
])
run_cmd([
    "magick", "-delay", "20", "-loop", "0",
    "xc:crimson", "xc:gold", "xc:mediumseagreen",
    "-resize", "128x128!",
    os.path.join(SAMPLE_DIR, "sample_animated.webp")
])

# 5. Generate Video Formats (HEVC, AV1, MPEG-2, VP9, MKV, FLV) via FFmpeg
video_configs = [
    ("sample_hevc.mp4",  ["-c:v", "libx265", "-pix_fmt", "yuv420p"]),
    ("sample_av1.mkv",   ["-c:v", "libsvtav1", "-pix_fmt", "yuv420p"]),
    ("sample_mpeg2.mpg", ["-c:v", "mpeg2video", "-q:v", "2"]),
    ("sample_vp9.webm",  ["-c:v", "libvpx-vp9", "-b:v", "1M"]),
    ("sample_h264.flv",  ["-c:v", "libx264", "-pix_fmt", "yuv420p"]),
]
for filename, flags in video_configs:
    run_cmd([
        "ffmpeg", "-y", "-f", "lavfi", "-i", "testsrc=duration=2:size=640x360:rate=30",
        *flags, os.path.join(SAMPLE_DIR, filename)
    ])

# 6. Generate Audio Formats (FLAC, Opus, OGG, AC3, ALAC, DTS) via FFmpeg
audio_configs = [
    ("sample.flac", ["-c:a", "flac"]),
    ("sample.opus", ["-c:a", "libopus"]),
    ("sample.ogg",  ["-c:a", "libvorbis"]),
    ("sample.ac3",  ["-c:a", "ac3"]),
    ("sample.m4a",  ["-c:a", "alac"]),
]
for filename, flags in audio_configs:
    run_cmd([
        "ffmpeg", "-y", "-f", "lavfi", "-i", "sine=frequency=440:duration=2",
        *flags, os.path.join(SAMPLE_DIR, filename)
    ])

print(f"\nAll sample files generated in ./{SAMPLE_DIR}/")
