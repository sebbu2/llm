import os
import shutil
import struct
import zlib
import subprocess

SAMPLE_DIR = "samples"
os.makedirs(SAMPLE_DIR, exist_ok=True)

# Auto-detect ImageMagick (`magick`) or GraphicsMagick (`gm`)
MAGICK_BIN = shutil.which("magick")
GM_BIN = shutil.which("gm")

def run_magick(args):
    if MAGICK_BIN:
        cmd = [MAGICK_BIN] + args
    elif GM_BIN:
        cmd = [GM_BIN, "convert"] + args
    else:
        print("[WARN] Neither ImageMagick (`magick`) nor GraphicsMagick (`gm`) found in PATH.")
        return False
    try:
        subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        print(f"[OK] {' '.join(cmd)}")
        return True
    except Exception as e:
        print(f"[SKIP] {' '.join(cmd)} -> {e}")
        return False

def run_ffmpeg(args):
    cmd = ["ffmpeg", "-y", "-hide_banner", "-loglevel", "error"] + args
    try:
        subprocess.run(cmd, check=True)
        print(f"[OK] {' '.join(cmd)}")
        return True
    except Exception as e:
        print(f"[SKIP] {' '.join(cmd)} -> {e}")
        return False

# 1. Base Standard PNG
base_png = os.path.join(SAMPLE_DIR, "base_standard.png")
run_magick(["-size", "256x256", "gradient:royalblue-crimson", base_png])

# 2. Apple CgBI PNG (Inserts CgBI chunk + raw deflate without zlib header)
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

# 3. Animated GIF & Animated WebP
run_magick([
    "-delay", "20", "-loop", "0",
    "xc:crimson", "xc:gold", "xc:mediumseagreen", "xc:dodgerblue",
    "-resize", "128x128!",
    os.path.join(SAMPLE_DIR, "sample_animated.gif")
])
run_magick([
    "-delay", "20", "-loop", "0",
    "xc:crimson", "xc:gold", "xc:mediumseagreen",
    "-resize", "128x128!",
    os.path.join(SAMPLE_DIR, "sample_animated.webp")
])

# 4. All Image Formats supported by libvips / ImageMagick / GraphicsMagick
IMAGE_EXTS = ['.png', '.apng', '.gif', '.bmp', '.dib', '.ico', '.cur', '.jpg', '.jpeg', '.jpe', '.jfif', '.jxl', '.webp', '.heic', '.heif', '.hif', '.avif', '.avifs', '.jp2', '.j2k', '.jpf', '.jpx', '.jpm', '.dng', '.cr2', '.cr3', '.crw', '.nef', '.nrw', '.arw', '.srf', '.sr2', '.orf', '.rw2', '.raf', '.pef', '.ptx', '.srw', '.x3f', '.erf', '.mef', '.mrw', '.mdc', '.mos', '.iiq', '.3fr', '.fff', '.rwl', '.bay', '.kdc', '.dcr', '.drf', '.k25', '.ari', '.cap', '.eip', '.pxn', '.r3d', '.tiff', '.tif', '.psd', '.psb', '.xcf', '.exr', '.hdr', '.rgbe', '.pic', '.pfm', '.pam', '.pbm', '.pgm', '.ppm', '.pnm', '.fits', '.fit', '.fts', '.dcm', '.dicom', '.svg', '.svgz', '.eps', '.ps', '.pdf', '.ai', '.wmf', '.emf', '.tga', '.icb', '.vda', '.vst', '.dds', '.pcx', '.dcx', '.sgi', '.rgb', '.rgba', '.bw', '.xbm', '.xpm', '.wbmp', '.mng', '.jng', '.cin', '.dpx', '.pcd', '.mtv', '.otb', '.palm', '.pict', '.pct', '.pix', '.pwp', '.rla', '.rle', '.sct', '.sfw', '.sun', '.ras', '.tim', '.uyvy', '.vicar', '.viff', '.xv', '.mat', '.vips', '.v']
for ext in IMAGE_EXTS:
    if ext in (".png", ".gif"):
        continue
    out_file = os.path.join(SAMPLE_DIR, f"sample{ext}")
    if not run_magick([base_png, out_file]):
        # Fallback to FFmpeg for formats like .yuv or .j2k if Magick lacks delegate
        run_ffmpeg(["-i", base_png, out_file])

# 5. All Video Formats & Codecs via FFmpeg
VIDEO_CONFIGS = [
    ("sample_hevc.mp4",   ["-c:v", "libx265", "-pix_fmt", "yuv420p"]),
    ("sample_av1.mkv",    ["-c:v", "libsvtav1", "-pix_fmt", "yuv420p"]),
    ("sample_av1.ivf",    ["-c:v", "libsvtav1", "-pix_fmt", "yuv420p"]),
    ("sample_mpeg2.mpg",  ["-c:v", "mpeg2video", "-q:v", "2"]),
    ("sample_mpeg2.ts",   ["-c:v", "mpeg2video", "-q:v", "2"]),
    ("sample_mpeg2.vob",  ["-c:v", "mpeg2video", "-q:v", "2"]),
    ("sample_vp9.webm",   ["-c:v", "libvpx-vp9", "-b:v", "1M"]),
    ("sample_vp8.webm",   ["-c:v", "libvpx", "-b:v", "1M"]),
    ("sample_theora.ogv", ["-c:v", "libtheora", "-q:v", "6"]),
    ("sample_h264.mov",   ["-c:v", "libx264", "-pix_fmt", "yuv420p"]),
    ("sample_h264.avi",   ["-c:v", "libx264", "-pix_fmt", "yuv420p"]),
    ("sample_h264.flv",   ["-c:v", "libx264", "-pix_fmt", "yuv420p"]),
    ("sample_wmv.wmv",    ["-c:v", "wmv2", "-b:v", "1M"]),
    ("sample_mxf.mxf",    ["-c:v", "mpeg2video", "-pix_fmt", "yuv422p", "-r", "25"]),
    ("sample_y4m.y4m",    ["-pix_fmt", "yuv420p"]),
    ("sample_3gp.3gp",    ["-c:v", "h263", "-s", "352x288"]),
]
for filename, flags in VIDEO_CONFIGS:
    run_ffmpeg([
        "-f", "lavfi", "-i", "testsrc=duration=2:size=640x360:rate=30",
        *flags, os.path.join(SAMPLE_DIR, filename)
    ])

# 6. All Audio Formats & Codecs via FFmpeg
AUDIO_CONFIGS = [
    ("sample.flac",   ["-c:a", "flac"]),
    ("sample.opus",   ["-c:a", "libopus"]),
    ("sample.oga",    ["-c:a", "libvorbis"]),
    ("sample.ogg",    ["-c:a", "libvorbis"]),
    ("sample.spx",    ["-c:a", "libspeex"]),
    ("sample.m4a",    ["-c:a", "alac"]),
    ("sample.aac",    ["-c:a", "aac"]),
    ("sample.mp3",    ["-c:a", "libmp3lame"]),
    ("sample.wav",    ["-c:a", "pcm_s16le"]),
    ("sample.aiff",   ["-c:a", "pcm_s16be"]),
    ("sample.caf",    ["-c:a", "pcm_s16le"]),
    ("sample.au",     ["-c:a", "pcm_s16be"]),
    ("sample.ac3",    ["-c:a", "ac3"]),
    ("sample.eac3",   ["-c:a", "eac3"]),
    ("sample.dts",    ["-strict", "-2", "-c:a", "dca"]),
    ("sample.wv",     ["-c:a", "wavpack"]),
    ("sample.wma",    ["-c:a", "wmav2"]),
    ("sample.mka",    ["-c:a", "flac"]),
]
for filename, flags in AUDIO_CONFIGS:
    run_ffmpeg([
        "-f", "lavfi", "-i", "sine=frequency=440:duration=2:sample_rate=48000",
        *flags, os.path.join(SAMPLE_DIR, filename)
    ])

print(f"\nSample generation complete in ./{SAMPLE_DIR}/")
