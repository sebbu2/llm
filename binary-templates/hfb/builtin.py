"""The templates that ship with the explorer.

Every `.ksy` that `hfb/samples.py` already embeds for its 21-sample corpus is
reused here as a GUI template (PNG with its chunk variants, ZIP, TAR, GZIP,
ELF, WAV, GIF, BMP, ICO, SQLite, MIDI, PCAP, WASM, Java class, CBOR, TGA,
MP4, AVI and the rest), so the GUI is useful out of the box.  One new template
is added: JPEG.  `guess()` maps magic numbers to template names so the GUI
can suggest what to apply.
"""

from __future__ import annotations

from . import samples

_JPEG = """
meta:
  id: jpeg
  title: JPEG image (markers up to SOS)
  endian: be
seq:
  - id: soi
    type: u2
  - id: segments
    type: segment
    repeat: until
    repeat-until: marker == 0xffda or marker == 0xffd9
types:
  segment:
    seq:
      - id: marker
        type: u2
      - id: length
        type: u2
        if: marker != 0xff01 and marker != 0xffd8 and marker != 0xffd9 and (marker < 0xffd0 or marker > 0xffd7)
      - id: payload
        size: length - 2
        if: length != 0
"""


def templates() -> dict:
    out = {}
    for s in samples.SAMPLES:
        if s.get("ksy"):
            out[s["name"]] = s["ksy"]
    out["jpeg"] = _JPEG
    return out


_MAGIC = [
    (b"\x89PNG\r\n\x1a\n", "png"),
    (b"GIF8", "gif"),
    (b"BM", "bmp"),
    (b"PK\x03\x04", "zip"),
    (b"\x1f\x8b", "gzip"),
    (b"RIFF", "wav"),
    (b"\x7fELF", "elf"),
    (b"%PDF", "pdf"),
    (b"MThd", "midi"),
    (b"\x00asm", "wasm"),
    (b"\xca\xfe\xba\xbe", "javaclass"),
    (b"SQLite format 3\x00", "sqlite"),
    (b"\xff\xd8\xff", "jpeg"),
]


def guess(data: bytes) -> list:
    hits = []
    for magic, name in _MAGIC:
        if data.startswith(magic):
            hits.append(name)
    if len(data) >= 512 and data[257:263] in (b"ustar\x00", b"ustar "):
        hits.append("tar")
    return hits
