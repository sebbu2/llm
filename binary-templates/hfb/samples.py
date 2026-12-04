"""Byte-exact sample files plus the schema that should parse each one.

Samples are produced rather than downloaded so the tests are reproducible
offline: stdlib writers for the archive/audio/database formats, gcc for ELF,
and hand-assembled bytes for the rest.  Each entry carries assertions on
decoded field values, which is what makes the parse test meaningful.
"""

from __future__ import annotations

import gzip
import io
import os
import struct
import subprocess
import tarfile
import tempfile
import wave
import zipfile

SAMPLES = []


def S(name, ext, data_fn, ksy, checks, note=""):
    SAMPLES.append(dict(name=name, ext=ext, build=data_fn, ksy=ksy, checks=checks, note=note))


def _png() -> bytes:
    import zlib
    sig = b"\x89PNG\r\n\x1a\n"

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    ihdr = struct.pack(">IIBBBBB", 1, 1, 8, 2, 0, 0, 0)
    idat = zlib.compress(b"\x00\xff\x00\x00")
    return sig + chunk(b"IHDR", ihdr) + chunk(b"IDAT", idat) + chunk(b"IEND", b"")


S("png", "png", _png, """
meta:
  id: png
  title: PNG image
  endian: be
seq:
  - id: signature
    size: 8
  - id: chunks
    type: chunk
    repeat: eos
types:
  chunk:
    seq:
      - id: len
        type: u4
      - id: type
        size: 4
      - id: body
        size: len
        type:
          switch-on: type
          cases:
            '"IHDR"': ihdr
      - id: crc
        type: u4
  ihdr:
    seq:
      - id: width
        type: u4
      - id: height
        type: u4
      - id: bit_depth
        type: u1
      - id: color_type
        type: u1
      - id: compression
        type: u1
      - id: filter
        type: u1
      - id: interlace
        type: u1
""", [("signature", b"\x89PNG\r\n\x1a\n"), ("chunks[0].len", 13),
      ("chunks[0].type", b"IHDR"), ("chunks[0].body.width", 1)])


def _apng() -> bytes:
    """APNG: a switch over four chunk types, two enums, and an until-repeat."""
    import zlib

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

    ihdr = struct.pack(">IIBBBBB", 1, 1, 8, 2, 0, 0, 0)
    actl = struct.pack(">II", 1, 0)
    fctl = struct.pack(">IIIIIHHBB", 0, 1, 1, 0, 0, 1, 10, 0, 0)
    idat = zlib.compress(b"\x00\xff\x00\x00")
    fdat = struct.pack(">I", 1) + zlib.compress(b"\x00\xff\x00\x00")[2:]
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"acTL", actl)
            + chunk(b"fcTL", fctl) + chunk(b"IDAT", idat) + chunk(b"fdAT", fdat)
            + chunk(b"IEND", b""))


S("apng", "png", _apng, """
meta:
  id: apng
  title: Animated PNG
  endian: be
seq:
  - id: signature
    size: 8
  - id: chunks
    type: chunk
    repeat: until
    repeat-until: type == "IEND"
types:
  chunk:
    seq:
      - id: len
        type: u4
      - id: type
        size: 4
      - id: body
        size: len
        type:
          switch-on: type
          cases:
            '"IHDR"': ihdr
            '"acTL"': actl
            '"fcTL"': fctl
            '"fdAT"': fdat
      - id: crc
        type: u4
  ihdr:
    seq:
      - id: width
        type: u4
      - id: height
        type: u4
      - id: bit_depth
        type: u1
      - id: color_type
        type: u1
      - id: compression
        type: u1
      - id: filter
        type: u1
      - id: interlace
        type: u1
  actl:
    seq:
      - id: num_frames
        type: u4
      - id: num_plays
        type: u4
  fctl:
    seq:
      - id: sequence_number
        type: u4
      - id: width
        type: u4
      - id: height
        type: u4
      - id: x_offset
        type: u4
      - id: y_offset
        type: u4
      - id: delay_num
        type: u2
      - id: delay_den
        type: u2
      - id: dispose_op
        type: dispose_op
      - id: blend_op
        type: blend_op
  fdat:
    seq:
      - id: sequence_number
        type: u4
      - id: frame_data
        size: len - 4
enums:
  dispose_op:
    base: u1
    0: none
    1: background
    2: previous
  blend_op:
    base: u1
    0: source
    1: over
""", [("signature", b"\x89PNG\r\n\x1a\n"),
      ("chunks[0].type", b"IHDR"),
      ("chunks[0].body.width", 1),
      ("chunks[1].type", b"acTL"),
      ("chunks[1].body.num_frames", 1),
      ("chunks[2].type", b"fcTL"),
      ("chunks[2].body.sequence_number", 0),
      ("chunks[2].body.delay_num", 1),
      ("chunks[2].body.delay_den", 10),
      ("chunks[2].body.dispose_op", 0),
      ("chunks[2].body.blend_op", 0),
      ("chunks[4].type", b"fdAT"),
      ("chunks[4].body.sequence_number", 1),
      ("chunks[5].type", b"IEND"),
      ("chunks[5].len", 0)])


def _png_text() -> bytes:
    """PNG with the ancillary chunks a real encoder emits: CgBI, tEXt, iTXt, pHYs.

    CgBI is the Apple iPhone variant that sits *before* IHDR, so a parser has to
    cope with a chunk type that is neither the header nor image data.
    """
    import zlib

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

    cgbi = struct.pack(">I", 0x50002002)
    ihdr = struct.pack(">IIBBBBB", 1, 1, 8, 2, 0, 0, 0)
    text = b"Note" + b"hfb sample"
    itxt = b"Note" + bytes([0, 0]) + b"en\x00" + b"English\x00" + b"utf-8 text"
    phys = struct.pack(">IIB", 2835, 2835, 1)
    idat = zlib.compress(b"\x00\xff\x00\x00")
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"CgBI", cgbi) + chunk(b"IHDR", ihdr)
            + chunk(b"tEXt", text) + chunk(b"iTXt", itxt) + chunk(b"pHYs", phys)
            + chunk(b"IDAT", idat) + chunk(b"IEND", b""))


S("png_text", "png", _png_text, """
meta:
  id: png_text
  title: PNG with ancillary text chunks
  endian: be
seq:
  - id: signature
    size: 8
  - id: chunks
    type: chunk
    repeat: until
    repeat-until: type == "IEND"
types:
  chunk:
    seq:
      - id: len
        type: u4
      - id: type
        size: 4
      - id: body
        size: len
        type:
          switch-on: type
          cases:
            '"CgBI"': cgbi
            '"IHDR"': ihdr
            '"tEXt"': text
            '"iTXt"': itxt
            '"pHYs"': phys
      - id: crc
        type: u4
  cgbi:
    seq:
      - id: flags
        type: u4
  ihdr:
    seq:
      - id: width
        type: u4
      - id: height
        type: u4
      - id: bit_depth
        type: u1
      - id: color_type
        type: u1
      - id: compression
        type: u1
      - id: filter
        type: u1
      - id: interlace
        type: u1
  text:
    seq:
      - id: keyword
        size: 4
        type: str
        encoding: ASCII
      - id: text
        size: len - 4
        type: str
        encoding: ASCII
  itxt:
    seq:
      - id: keyword
        size: 4
        type: str
        encoding: ASCII
      - id: compression_flag
        type: u1
      - id: compression_method
        type: u1
      - id: language_tag
        size: 3
        type: str
        encoding: ASCII
      - id: translated_keyword
        size: 8
        type: str
        encoding: ASCII
      - id: text
        size: len - 17
        type: str
        encoding: UTF-8
  phys:
    seq:
      - id: pixels_per_unit_x
        type: u4
      - id: pixels_per_unit_y
        type: u4
      - id: unit
        type: u1
""", [("signature", b"\x89PNG\r\n\x1a\n"),
      ("chunks[0].type", b"CgBI"),
      ("chunks[0].body.flags", 0x50002002),
      ("chunks[1].type", b"IHDR"),
      ("chunks[1].body.width", 1),
      ("chunks[2].type", b"tEXt"),
      ("chunks[2].body.keyword", "Note"),
      ("chunks[2].body.text", "hfb sample"),
      ("chunks[3].type", b"iTXt"),
      ("chunks[3].body.keyword", "Note"),
      ("chunks[3].body.compression_flag", 0),
      ("chunks[3].body.language_tag", "en\x00"),
      ("chunks[3].body.translated_keyword", "English\x00"),
      ("chunks[3].body.text", "utf-8 text"),
      ("chunks[4].type", b"pHYs"),
      ("chunks[4].body.pixels_per_unit_x", 2835),
      ("chunks[4].body.unit", 1),
      ("chunks[6].type", b"IEND")])


def _gif() -> bytes:
    return (b"GIF89a" + struct.pack("<HH", 2, 3) + bytes([0x91, 0, 0]) +
            b"\x00\x00\x00\xff\xff\xff" + b"\x2c" + struct.pack("<HHHH", 0, 0, 2, 3) + b"\x00" +
            b"\x02\x02\x44\x01\x00\x3b")


S("gif", "gif", _gif, """
meta:
  id: gif
  title: GIF89a image
  endian: le
seq:
  - id: signature
    size: 6
  - id: width
    type: u2
  - id: height
    type: u2
  - id: packed
    type: u1
  - id: bg_index
    type: u1
  - id: aspect
    type: u1
""", [("signature", b"GIF89a"), ("width", 2), ("height", 3), ("packed", 0x91)])


def _bmp() -> bytes:
    payload = b"\x00\x00\xff\x00"
    header = b"BM" + struct.pack("<IHHI", 14 + 40 + len(payload), 0, 0, 54)
    dib = struct.pack("<IiiHHIIiiII", 40, 1, 1, 1, 24, 0, len(payload), 2835, 2835, 0, 0)
    return header + dib + payload


S("bmp", "bmp", _bmp, """
meta:
  id: bmp
  title: Windows bitmap
  endian: le
seq:
  - id: magic
    size: 2
  - id: file_size
    type: u4
  - id: reserved
    type: u4
  - id: data_offset
    type: u4
  - id: dib_header_size
    type: u4
  - id: width
    type: s4
  - id: height
    type: s4
  - id: planes
    type: u2
  - id: bpp
    type: u2
""", [("magic", b"BM"), ("width", 1), ("height", 1), ("bpp", 24), ("data_offset", 54)])


def _ico() -> bytes:
    png = _png()
    return (struct.pack("<HHH", 0, 1, 1) +
            struct.pack("<BBBBHHII", 32, 32, 0, 0, 1, 32, len(png), 22) + png)


S("ico", "ico", _ico, """
meta:
  id: ico
  title: Windows icon
  endian: le
seq:
  - id: reserved
    type: u2
  - id: image_type
    type: u2
  - id: count
    type: u2
  - id: entries
    type: entry
    repeat: expr
    repeat-expr: count
types:
  entry:
    seq:
      - id: width
        type: u1
      - id: height
        type: u1
      - id: colors
        type: u1
      - id: reserved
        type: u1
      - id: planes
        type: u2
      - id: bpp
        type: u2
      - id: size
        type: u4
      - id: offset
        type: u4
""", [("count", 1), ("entries[0].bpp", 32), ("entries[0].offset", 22)])


def _wav():
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(8000)
        w.writeframes(b"\x00\x00" * 8)
    return buf.getvalue()


S("wav", "wav", _wav, """
meta:
  id: wav
  title: RIFF WAVE audio
  endian: le
seq:
  - id: riff_id
    size: 4
  - id: riff_size
    type: u4
  - id: wave_id
    size: 4
  - id: fmt_id
    size: 4
  - id: fmt_size
    type: u4
  - id: audio_format
    type: u2
  - id: channels
    type: u2
  - id: sample_rate
    type: u4
  - id: byte_rate
    type: u4
  - id: block_align
    type: u2
  - id: bits_per_sample
    type: u2
""", [("riff_id", b"RIFF"), ("wave_id", b"WAVE"), ("channels", 1),
      ("sample_rate", 8000), ("bits_per_sample", 16)])


def _zip():
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("hello.txt", "hello")
    return buf.getvalue()


S("zip", "zip", _zip, """
meta:
  id: zip
  title: ZIP archive (local file header)
  endian: le
seq:
  - id: signature
    type: u4
  - id: version
    type: u2
  - id: flags
    type: u2
  - id: method
    type: u2
  - id: mod_time
    type: u2
  - id: mod_date
    type: u2
  - id: crc
    type: u4
  - id: comp_size
    type: u4
  - id: uncomp_size
    type: u4
  - id: name_len
    type: u2
  - id: extra_len
    type: u2
  - id: name
    type: str
    encoding: UTF-8
    size: name_len
""", [("signature", 0x04034B50), ("method", 8), ("name", "hello.txt")])


def _gzip():
    return gzip.compress(b"hello world", mtime=0)


S("gzip", "gz", _gzip, """
meta:
  id: gzip
  title: gzip stream
  endian: le
seq:
  - id: magic
    type: u2
  - id: method
    type: u1
  - id: flags
    type: u1
  - id: mtime
    type: u4
  - id: xfl
    type: u1
  - id: os
    type: u1
""", [("magic", 0x8B1F), ("method", 8), ("os", 255)])


def _tar():
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w") as t:
        info = tarfile.TarInfo("a.txt")
        info.size = 5
        t.addfile(info, io.BytesIO(b"hello"))
    return buf.getvalue()


S("tar", "tar", _tar, """
meta:
  id: tar
  title: POSIX tar header
  endian: le
seq:
  - id: name
    type: str
    size: 100
    encoding: ASCII
  - id: mode
    type: str
    size: 8
    encoding: ASCII
  - id: uid
    type: str
    size: 8
    encoding: ASCII
  - id: gid
    type: str
    size: 8
    encoding: ASCII
  - id: size
    type: str
    size: 12
    encoding: ASCII
  - id: mtime
    type: str
    size: 12
    encoding: ASCII
  - id: chksum
    type: str
    size: 8
    encoding: ASCII
  - id: typeflag
    type: u1
  - id: linkname
    type: str
    size: 100
    encoding: ASCII
  - id: magic
    size: 6
  - id: version
    size: 2
""", [("typeflag", ord("0")), ("magic", b"ustar\x00")])


def _sqlite():
    with tempfile.NamedTemporaryFile(suffix=".db", delete=False) as f:
        path = f.name
    import sqlite3
    con = sqlite3.connect(path)
    con.execute("create table t(a integer)")
    con.commit()
    con.close()
    data = open(path, "rb").read()
    os.unlink(path)
    return data


S("sqlite", "sqlite", _sqlite, """
meta:
  id: sqlite
  title: SQLite 3 database header
  endian: be
seq:
  - id: magic
    size: 16
  - id: page_size
    type: u2
  - id: write_version
    type: u1
  - id: read_version
    type: u1
  - id: reserved
    type: u1
  - id: max_payload
    type: u1
  - id: min_payload
    type: u1
  - id: leaf_payload
    type: u1
  - id: file_change_counter
    type: u4
  - id: page_count
    type: u4
""", [("magic", b"SQLite format 3\x00"), ("page_size", 4096), ("page_count", 2)])


def _elf():
    src = "int main(){return 0;}"
    d = tempfile.mkdtemp()
    c, o = os.path.join(d, "a.c"), os.path.join(d, "a.o")
    open(c, "w").write(src)
    subprocess.run(["gcc", "-c", "-o", o, c], check=True)
    data = open(o, "rb").read()
    return data


S("elf", "o", _elf, """
meta:
  id: elf
  title: ELF64 relocatable object
  endian: le
seq:
  - id: ident
    size: 16
  - id: e_type
    type: u2
  - id: e_machine
    type: u2
  - id: e_version
    type: u4
  - id: e_entry
    type: u8
  - id: e_phoff
    type: u8
  - id: e_shoff
    type: u8
  - id: e_flags
    type: u4
  - id: e_ehsize
    type: u2
  - id: e_phentsize
    type: u2
  - id: e_phnum
    type: u2
  - id: e_shentsize
    type: u2
  - id: e_shnum
    type: u2
  - id: e_shstrndx
    type: u2
""", [("ident", b"\x7fELF\x02\x01\x01" + b"\x00" * 9), ("e_type", 1), ("e_machine", 62),
      ("e_ehsize", 64), ("e_phentsize", 0)])


def _pdf():
    return (b"%PDF-1.4\n1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n"
            b"2 0 obj\n<< /Type /Pages /Kids [] /Count 0 >>\nendobj\n"
            b"trailer\n<< /Root 1 0 R >>\n%%EOF\n")


S("pdf", "pdf", _pdf, """
meta:
  id: pdf
  title: PDF document
seq:
  - id: header
    size: 8
  - id: body
    size-eos: true
""", [("header", b"%PDF-1.4")])


def _midi():
    return b"MThd" + struct.pack(">IHHH", 6, 0, 1, 96) + b"MTrk" + struct.pack(">I", 4) + b"\x00\xff\x2f\x00"


S("midi", "mid", _midi, """
meta:
  id: midi
  title: Standard MIDI file
  endian: be
seq:
  - id: magic
    size: 4
  - id: header_len
    type: u4
  - id: format
    type: u2
  - id: tracks
    type: u2
  - id: division
    type: u2
""", [("magic", b"MThd"), ("header_len", 6), ("format", 0), ("tracks", 1), ("division", 96)])


def _pcap():
    return (struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, 1) +
            struct.pack("<IIII", 0, 0, 4, 4) + b"\x01\x00\x00\x00")


S("pcap", "pcap", _pcap, """
meta:
  id: pcap
  title: libpcap capture
  endian: le
seq:
  - id: magic
    type: u4
  - id: version_major
    type: u2
  - id: version_minor
    type: u2
  - id: thiszone
    type: s4
  - id: sigfigs
    type: u4
  - id: snaplen
    type: u4
  - id: network
    type: u4
""", [("magic", 0xA1B2C3D4), ("version_major", 2), ("snaplen", 65535), ("network", 1)])


def _wasm():
    return b"\x00asm" + struct.pack("<I", 1) + b"\x00"


S("wasm", "wasm", _wasm, """
meta:
  id: wasm
  title: WebAssembly module
  endian: le
seq:
  - id: magic
    size: 4
  - id: version
    type: u4
""", [("magic", b"\x00asm"), ("version", 1)])


def _class():
    return (b"\xca\xfe\xba\xbe" + struct.pack(">HHH", 0, 52, 1) + b"\x07")


S("javaclass", "class", _class, """
meta:
  id: javaclass
  title: Java class file
  endian: be
seq:
  - id: magic
    type: u4
  - id: minor
    type: u2
  - id: major
    type: u2
  - id: constant_pool_count
    type: u2
""", [("magic", 0xCAFEBABE), ("major", 52), ("constant_pool_count", 1)])


def _cbor():
    return b"\x82\x01\x18\x64"


S("cbor", "cbor", _cbor, """
meta:
  id: cbor
  title: CBOR array of two integers
seq:
  - id: head
    type: u1
  - id: first
    type: u1
  - id: second_tag
    type: u1
  - id: second
    type: u1
""", [("head", 0x82), ("first", 1), ("second_tag", 0x18), ("second", 100)])


def _tga():
    return (struct.pack("<BBBHHBHHHHBB", 0, 0, 2, 0, 0, 0, 0, 0, 1, 1, 24, 0) +
            b"\x00\x00\xff")


S("tga", "tga", _tga, """
meta:
  id: tga
  title: Truevision TGA
  endian: le
seq:
  - id: id_length
    type: u1
  - id: color_map_type
    type: u1
  - id: image_type
    type: u1
  - id: color_map_first
    type: u2
  - id: color_map_length
    type: u2
  - id: color_map_depth
    type: u1
  - id: x_origin
    type: u2
  - id: y_origin
    type: u2
  - id: width
    type: u2
  - id: height
    type: u2
  - id: bits_per_pixel
    type: u1
  - id: image_descriptor
    type: u1
""", [("image_type", 2), ("width", 1), ("height", 1), ("bits_per_pixel", 24)])


def _mp4():
    return (struct.pack(">I", 20) + b"ftyp" + b"isom" + struct.pack(">I", 512) + b"isom")


S("mp4", "mp4", _mp4, """
meta:
  id: mp4
  title: ISO base media file (ftyp box)
  endian: be
seq:
  - id: size
    type: u4
  - id: box_type
    size: 4
  - id: major_brand
    size: 4
  - id: minor_version
    type: u4
""", [("size", 20), ("box_type", b"ftyp"), ("major_brand", b"isom"),
      ("minor_version", 512)])


def _avi():
    return (b"RIFF" + struct.pack("<I", 4 + 8 + 4) + b"AVI " + b"LIST" +
            struct.pack("<I", 4) + b"hdrl")


S("avi", "avi", _avi, """
meta:
  id: avi
  title: AVI container
  endian: le
seq:
  - id: riff_id
    size: 4
  - id: riff_size
    type: u4
  - id: form_type
    size: 4
  - id: list_id
    size: 4
  - id: list_size
    type: u4
  - id: list_type
    size: 4
""", [("riff_id", b"RIFF"), ("form_type", b"AVI "), ("list_id", b"LIST"),
      ("list_type", b"hdrl")])


def build_all(outdir: str):
    os.makedirs(outdir, exist_ok=True)
    paths = {}
    for s in SAMPLES:
        try:
            data = s["build"]()
        except Exception as e:  # pragma: no cover - environment dependent
            s["error"] = str(e)
            continue
        path = os.path.join(outdir, f"{s['name']}.{s['ext']}")
        with open(path, "wb") as f:
            f.write(data)
        s["path"] = path
        s["size"] = len(data)
        paths[s["name"]] = path
    return paths
