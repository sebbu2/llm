import os
import shutil
import struct
import zlib
import subprocess

SAMPLE_DIR = "samples"
os.makedirs(SAMPLE_DIR, exist_ok=True)

MAGICK_BIN = shutil.which("magick")
GM_BIN = shutil.which("gm")

def run_magick(args):
    if MAGICK_BIN:
        cmd = [MAGICK_BIN] + args
    elif GM_BIN:
        cmd = [GM_BIN, "convert"] + args
    else:
        return False
    try:
        subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        print(f"[OK] {' '.join(cmd)}")
        return True
    except Exception:
        return False

def run_ffmpeg(args):
    cmd = ["ffmpeg", "-y", "-hide_banner", "-loglevel", "error"] + args
    try:
        subprocess.run(cmd, check=True)
        print(f"[OK] {' '.join(cmd)}")
        return True
    except Exception:
        return False

base_png = os.path.join(SAMPLE_DIR, "base_standard.png")
run_magick(["-size", "256x256", "gradient:royalblue-crimson", base_png])

# CD-Video / VCD / SVCD sample MPEG stream (.dat / .vcd / .svcd)
for cd_ext in [".dat", ".vcd", ".svcd"]:
    run_ffmpeg([
        "-f", "lavfi", "-i", "testsrc=duration=2:size=352x288:rate=25",
        "-f", "lavfi", "-i", "sine=frequency=440:duration=2:sample_rate=44100",
        "-c:v", "mpeg1video", "-b:v", "1150k", "-c:a", "mp2", "-b:a", "224k",
        "-f", "mpeg", os.path.join(SAMPLE_DIR, f"sample_cdvideo{cd_ext}")
    ])

# DVD VOB & IFO/BUP placeholder structures
run_ffmpeg([
    "-f", "lavfi", "-i", "testsrc=duration=2:size=720x480:rate=30000/1001",
    "-f", "lavfi", "-i", "sine=frequency=440:duration=2:sample_rate=48000",
    "-target", "ntsc-dvd", os.path.join(SAMPLE_DIR, "sample_dvd.vob")
])
with open(os.path.join(SAMPLE_DIR, "VIDEO_TS.IFO"), "wb") as f:
    f.write(b"DVDVIDEO-VMG" + b"\x00" * 2036)
with open(os.path.join(SAMPLE_DIR, "VIDEO_TS.BUP"), "wb") as f:
    f.write(b"DVDVIDEO-VMG" + b"\x00" * 2036)

# Blu-ray M2TS & MPLS/CLPI structures
run_ffmpeg([
    "-f", "lavfi", "-i", "testsrc=duration=2:size=1280x720:rate=30",
    "-c:v", "libx264", "-pix_fmt", "yuv420p", "-f", "mpegts",
    os.path.join(SAMPLE_DIR, "00000.m2ts")
])
with open(os.path.join(SAMPLE_DIR, "00000.mpls"), "wb") as f:
    f.write(b"MPLS0100" + b"\x00" * 120)
with open(os.path.join(SAMPLE_DIR, "00000.clpi"), "wb") as f:
    f.write(b"HDMV0100" + b"\x00" * 120)

# HD-DVD EVO sample
run_ffmpeg([
    "-f", "lavfi", "-i", "testsrc=duration=2:size=1280x720:rate=30",
    "-c:v", "libx264", "-pix_fmt", "yuv420p", "-f", "mpeg",
    os.path.join(SAMPLE_DIR, "sample_hddvd.evo")
])

print(f"\nOptical disc & media samples generated in ./{SAMPLE_DIR}/")
