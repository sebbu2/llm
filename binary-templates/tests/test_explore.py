"""Tests for the explorer stack: datatypes, digest, crypto, explore core.

Run with:  python3 -m pytest tests -q
Everything here is offline; the GUI itself is only imported, never launched.
"""

import math
import os
import struct
import sys

import pytest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from hfb import builtin, datatypes, digest, explore  # noqa: E402
from hfb.samples import _ico, _png, _zip  # noqa: E402

try:
    from hfb import crypto  # the cipher tests need pycryptodome
    HAVE_CRYPTO = True
except ImportError:
    HAVE_CRYPTO = False
    crypto = None

NEEDS_CRYPTO = pytest.mark.skipif(not HAVE_CRYPTO, reason="pycryptodome not installed")


# ----------------------------------------------------------------- datatypes

def test_int_roundtrip_all_widths():
    for bits in (8, 16, 24, 32, 64):
        spec = f"u{bits}le"
        # one value per width, each inside the field (0x1234567890 is 36 bits
        # and cannot fit a u32)
        text = {8: "0x5a", 16: "0x5a5a", 24: "0x5a5a5a",
                32: "0x12345678", 64: "0x1234567890abcdef"}[bits]
        raw = datatypes.encode_text(spec, text)
        assert len(raw) == bits // 8
        assert datatypes.decode_bytes(spec, raw) == int(text, 0)
    assert datatypes.encode_text("s8le", "-1", 1) == b"\xff"
    assert datatypes.decode_bytes("s16be", b"\x01\x00") == 256
    with pytest.raises(ValueError):
        datatypes.encode_text("u8le", "300")


def test_ieee754_family():
    # bfloat16 is the top half of a float32: spelled little-endian, 1.0 is
    # the byte pair 80 3f (the f32 bytes 00 00 80 3f minus the zeros)
    assert datatypes.decode_bytes("bf16", bytes.fromhex("803f")) == 1.0
    assert datatypes.decode_bytes("bf16be", bytes.fromhex("3f80")) == 1.0
    assert datatypes.float_encode("bf16", 1.0) == bytes.fromhex("803f")
    assert datatypes.float_encode("bf16be", 1.0) == bytes.fromhex("3f80")
    assert struct.unpack("<e", datatypes.float_encode("f16", 1.5))[0] == 1.5
    # binary64 through binary128: exact for anything a float64 holds.  f32
    # cannot hold the extremes: 1e300 saturates to the IEEE infinity and the
    # float64 subnormal 5e-324 underflows to zero.
    for v in (0.1, -2.5, 3.141592653589793, 1e300, 5e-324):
        for spec in ("f32", "f64", "f128", "x87"):
            back = datatypes.decode_bytes(spec, datatypes.float_encode(spec, v))
            if spec == "f32" and math.isinf(back):
                assert (back > 0) == (v > 0), (spec, v)
            elif spec == "f32" and back == 0.0 and v != 0:
                assert abs(v) < 2 ** -126, (spec, v)
            else:
                assert back == pytest.approx(v, rel=1e-6 if spec == "f32" else 1e-15), (spec, v)
    # inf and nan survive every width
    for spec in ("f16", "bf16", "f32", "f64", "f128", "x87"):
        raw = datatypes.float_encode(spec, math.inf)
        assert math.isinf(datatypes.float_decode(spec, raw))
        raw = datatypes.float_encode(spec, math.nan)
        assert math.isnan(datatypes.float_decode(spec, raw))


def test_posit8_standard_values():
    p = lambda b: datatypes.posit_decode(8, 0, b)
    assert p(0x40) == 1.0
    assert p(0x20) == 0.5
    assert p(0x60) == 2.0
    assert p(0x10) == 0.25
    assert p(0x70) == 4.0
    assert p(0x7C) == 16.0
    assert p(0x7F) == 64.0
    assert p(0x01) == 2.0 ** -6
    assert math.isnan(p(0x80))
    assert datatypes.posit_decode(8, 0, 0) == 0.0


def test_posit_roundtrip():
    values = {8: (1.0, 0.5, 2.0, 0.05, 30.0, 0.02),  # inside posit8's 2^-6 .. 64
              16: (1.0, 0.5, 2.0, 0.05, 100.0, 1e-6),
              32: (1.0, 0.5, 2.0, 0.05, 100.0, 1e-6)}
    for n, es in ((8, 0), (16, 1), (32, 2)):
        # Precision varies with the regime: deep in the exponent range only a
        # few fraction bits survive (posit<16,1> quantizes 1e-6 to 4.6%), and
        # posit<8,0> has no exponent field at all, so a correctly rounded
        # encode may still sit a factor-of-useed step away.  2% holds from
        # 32 bits up.
        tol = {8: 0.5, 16: 0.06, 32: 0.02}[n]
        for v in values[n]:
            bits = datatypes.posit_encode(n, es, v)
            back = datatypes.posit_decode(n, es, bits)
            assert back == pytest.approx(v, rel=tol), (n, es, v, hex(bits))
    assert datatypes.posit_encode(8, 0, math.nan) == 0x80


def test_timestamps():
    dt = datatypes.ts_to_datetime("unix_s", 0)
    assert dt.year == 1970 and dt.month == 1 and dt.day == 1
    # Windows FILETIME epoch is 1601-01-01; the well-known offset to Unix is
    # 11644473600 seconds
    ft = 116444736000000000
    assert int(datatypes.ts_to_datetime("filetime", ft).timestamp()) == 0
    assert datatypes.ts_to_datetime("hfs", 0).year == 1904
    assert datatypes.ts_to_datetime("cocoa", 0).year == 2001
    # DOS round trip
    v = datatypes.ts_from_datetime("dos", datatypes.ts_to_datetime("iso8601", "2024-06-01T12:30:14+00:00"))
    back = datatypes.ts_to_datetime("dos", v)
    assert (back.year, back.month, back.day, back.hour, back.minute) == (2024, 6, 1, 12, 30)
    # NTP 32.32 fixed point: 3.5 s after the 1900 epoch
    now = datatypes.ts_to_datetime("ntp", (3 << 32) | (1 << 31))
    assert (now.year, now.second, now.microsecond) == (1900, 3, 500000)
    # encode_text pads to a field size (unix_ms is naturally 8 bytes)
    raw = datatypes.encode_text("unix_ms", "1000", size=16)
    assert len(raw) == 16
    assert int.from_bytes(raw[:8], "little") == 1000


def test_charsets():
    assert datatypes.decode_bytes("utf-8", "héllo".encode("utf-8")) == "héllo"
    assert datatypes.decode_bytes("shift_jis", "こんにちは".encode("shift_jis")) == "こんにちは"
    raw = datatypes.encode_text("utf-16-le", "AB", size=4)
    assert raw == b"A\x00B\x00"


# -------------------------------------------------------------------- digest

def test_crc_known_answers():
    assert digest.checksum(b"123456789", "crc32") == 0xCBF43926
    assert digest.checksum(b"123456789", "crc32c") == 0xE3069283
    assert digest.checksum(b"123456789", "crc16-ccitt-false") == 0x29B1
    import zlib
    assert digest.checksum(b"hello world", "crc32") == zlib.crc32(b"hello world") & 0xFFFFFFFF


def test_crc_catalogue_sweep():
    """Every RevEng catalogue model must reproduce its published check
    value; this is what catches transcription typos in the 113-entry table,
    including the sub-byte widths and CRC-82/DARC."""
    msg = b"123456789"
    assert len(digest.CRC_MODELS) == 113
    for name, model in digest.CRC_MODELS.items():
        assert digest.crc(msg, model) == model[6], name
        # the lenient lookup must land on the same model
        assert digest.checksum(msg, name.lower()) == model[6], name


def test_crc_alias_lookup():
    for legacy, canonical in (("crc32", "CRC-32/ISO-HDLC"),
                              ("CRC-16/CCITT-FALSE", "CRC-16/IBM-3740"),
                              ("x25", "CRC-16/IBM-SDLC"),
                              ("ccitt_false", "CRC-16/IBM-3740"),
                              ("CRC64/XZ", "CRC-64/XZ")):
        assert digest.resolve_crc(legacy) == digest.resolve_crc(canonical)
    # spot checks from the catalogue for the widths that changed recently
    assert digest.checksum(b"123456789", "CRC-82/DARC") == 0x09EA83F625023801FD612
    assert digest.checksum(b"123456789", "crc-11/flexray") == 0x5A3
    assert digest.checksum(b"123456789", "crc-24/ble") == 0xC25A56
    assert digest.checksum(b"123456789", "crc-16/usb") == 0xB4C8


@NEEDS_CRYPTO
def test_hash_pyca_only_algorithms():
    # PyCryptodome-only digests: RIPEMD-160 and Keccak (not SHA3: the
    # padding differs, so keccak256(b"") != sha3_256(b"")).
    assert digest.hash_hex(b"abc", "ripemd160") == \
        "8eb208f7e05d987a9b044a8e98c6b087f15a0bfc"
    assert digest.hash_hex(b"", "keccak256") == \
        "c5d2460186f7233c927e7db2dcc703c0e500b653ca82273b7bfad8045d85a470"


def test_hash_known_answers():
    assert digest.hash_hex(b"abc", "md5") == "900150983cd24fb0d6963f7d28e17f72"
    assert digest.hash_hex(b"abc", "sha256") == \
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
    got, ok = digest.verify(b"abc", "sha256",
                            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad")
    assert ok and not digest.verify(b"abd", "sha256", got)[1]


def test_hmac_known_answer():
    assert digest.hmac_hex(b"key", b"The quick brown fox jumps over the lazy dog") == \
        "f7bc83f430538424b13298e6aa6fb143ef4d59a14946175997479dbc2d1a3cd8"


# -------------------------------------------------------------------- crypto

@NEEDS_CRYPTO
def test_aes_fips197_vector():
    key = bytes(range(16))
    pt = bytes.fromhex("00112233445566778899aabbccddeeff")
    ct = crypto.transform(pt, "aes-128-ecb", key, decrypt=False, padding=None)
    assert ct == bytes.fromhex("69c4e0d86a7b0430d8cdb78070b4c55a")
    assert crypto.transform(ct, "aes-128-ecb", key, padding=None) == pt


@NEEDS_CRYPTO
def test_aes_modes_roundtrip():
    key = b"K" * 32
    iv = bytes(range(16))
    msg = b"payload" * 5
    for alg in ("aes-128-cbc", "aes-256-ctr", "aes-192-ecb"):
        k = key[:crypto.parse_algorithm(alg)[1] // 8]
        ct = crypto.transform(msg, alg, k, iv, decrypt=False)
        assert crypto.transform(ct, alg, k, iv) == msg


@NEEDS_CRYPTO
def test_chacha20_rfc8439_vector():
    key = bytes(range(32))
    nonce = bytes.fromhex("000000000000004a00000000")
    pt = (b"Ladies and Gentlemen of the class of '99: If I could offer you "
          b"only one tip for the future, sunscreen would be it.")
    ct = crypto.transform(pt, "chacha20", key, nonce, counter=1)
    assert ct[:16] == bytes.fromhex("6e2e359a2568f98041ba0728dd0d6981")
    assert crypto.transform(ct, "chacha20", key, nonce, counter=1) == pt


@NEEDS_CRYPTO
def test_rc4_vector():
    ct = crypto.transform(b"Plaintext", "rc4", b"Key")
    assert ct == bytes.fromhex("bbf316e8d940af0ad3")


@NEEDS_CRYPTO
def test_load_secret_spellings():
    assert crypto.load_secret("hex:00ff") == b"\x00\xff"
    assert crypto.load_secret("text:AB") == b"AB"
    assert len(crypto.load_secret("pass:secret", key_len=32)) == 32


@NEEDS_CRYPTO
def test_algorithm_list_shape():
    # the family catalogue drives the GUI drop-down; AEAD stays AES-only
    assert "aes-256-gcm" in crypto.ALGORITHMS
    assert "blowfish-cbc" in crypto.ALGORITHMS
    assert "des3-cbc" in crypto.ALGORITHMS
    assert not any(a.startswith("blowfish-gcm") for a in crypto.ALGORITHMS)
    assert crypto.parse_algorithm("aes-gcm") == ("aes", 256, "gcm")
    assert crypto.parse_algorithm("blowfish-cbc") == ("blowfish", None, "cbc")


@NEEDS_CRYPTO
def test_block_ciphers_roundtrip():
    msg = b"explorer payload" * 4
    key = bytes(range(1, 33))
    iv8 = bytes(range(8))
    iv16 = bytes(range(16))
    for alg, iv, klen in (("aes-128-cbc", iv16, 16), ("aes-192-ctr", iv16, 24),
                          ("aes-256-cfb", iv16, 32), ("aes-128-ofb", iv16, 16),
                          ("blowfish-cbc", iv8, 16), ("blowfish-ctr", iv8, 24),
                          ("cast-cbc", iv8, 16), ("des-cbc", iv8, 8),
                          ("des3-cbc", iv8, 24), ("arc2-cbc", iv8, 16)):
        k = key[:klen]
        ct = crypto.transform(msg, alg, k, iv, decrypt=False)
        assert crypto.transform(ct, alg, k, iv) == msg, alg


@NEEDS_CRYPTO
def test_blowfish_ecb_vector():
    # Eric Young's classic Blowfish test: zero key, zero block
    ct = crypto.transform(b"\x00" * 8, "blowfish-ecb", b"\x00" * 8,
                          decrypt=False, padding=None)
    assert ct == bytes.fromhex("4ef997456198dd78")


@NEEDS_CRYPTO
def test_aes_gcm_spec_vector_and_tamper():
    # GCM spec test case 1: zero key, zero 12-byte IV, 16 zero bytes
    key = b"\x00" * 16
    iv = b"\x00" * 12
    pt = b"\x00" * 16
    wire = crypto.transform(pt, "aes-128-gcm", key, iv, decrypt=False)
    assert wire == bytes.fromhex("0388dace60b6a392f328c2b971b2fe78"
                                 "ab6e47d42cec13bdf53a67b21257bddf")
    assert crypto.transform(wire, "aes-128-gcm", key, iv) == pt
    # flipping one bit anywhere must fail authentication, not decrypt to junk
    bad = wire[:20] + bytes([wire[20] ^ 1]) + wire[21:]
    try:
        crypto.transform(bad, "aes-128-gcm", key, iv)
        assert False, "tampered wire must raise"
    except ValueError as e:
        assert "authentication failed" in str(e)


@NEEDS_CRYPTO
def test_aad_and_siv():
    key = bytes(range(32))
    iv = b"nonce" * 3  # 15 bytes
    msg = b"hidden"
    wire = crypto.transform(msg, "aes-siv", key, iv, decrypt=False)
    assert len(wire) == 16 + len(msg)  # SIV wire is tag || ciphertext
    assert crypto.transform(wire, "aes-siv", key, iv) == msg
    # additional authenticated data participates in the tag
    w2 = crypto.transform(msg, "aes-256-gcm", key[:32], iv, decrypt=False,
                          aad=b"header")
    assert crypto.transform(w2, "aes-256-gcm", key[:32], iv,
                            aad=b"header") == msg
    try:
        crypto.transform(w2, "aes-256-gcm", key[:32], iv, aad=b"hanker")
        assert False, "wrong AAD must raise"
    except ValueError:
        pass


@NEEDS_CRYPTO
def test_salsa20_roundtrip():
    msg = b"salsa" * 10
    key = b"S" * 32
    nonce = b"\x01" * 8
    ct = crypto.transform(msg, "salsa20", key, nonce, decrypt=False)
    assert crypto.transform(ct, "salsa20", key, nonce) == msg


@NEEDS_CRYPTO
def test_kdf_names():
    for name in ("pbkdf2", "scrypt", "hkdf"):
        k = crypto.kdf(name, b"secret", salt=b"pepper", key_len=32,
                       iterations=1024)
        assert len(k) == 32
    assert crypto.kdf("hkdf-sha512", b"secret", salt=b"pepper",
                      key_len=32) == crypto.kdf("hkdf-sha512", b"secret",
                                                salt=b"pepper", key_len=32)
    # scrypt must not silently equal pbkdf2
    assert crypto.kdf("scrypt", b"secret", key_len=32, iterations=1024) != \
        crypto.kdf("pbkdf2", b"secret", key_len=32, iterations=1024)


# ------------------------------------------------------------------- explore

def test_builtin_templates_load():
    names = builtin.templates()
    assert {"png", "zip", "tar", "gzip", "elf", "jpeg"} <= set(names)


def test_session_zip():
    s = explore.Session(_zip(), "t.zip")
    s.parse("zip")
    root = s.regions[0].root
    assert root["signature"] == 0x04034B50
    assert root["name"] == "hello.txt"
    assert root["method"] == 8


def test_session_patch_and_undo():
    s = explore.Session(_zip())
    before = bytes(s.data)
    s.patch(0, b"XXXX", "test")
    assert bytes(s.data[:4]) == b"XXXX"
    s.undo()
    assert bytes(s.data) == before


def test_session_edit_string_field():
    s = explore.Session(_zip())
    region = s.parse("zip")
    node = region.root.get("name")
    s.set_value(region, node, "hejgo.txt")  # same length: editing is byte-exact
    region2 = s.parse("zip")
    assert region2.root["name"] == "hejgo.txt"
    s.undo()
    assert s.parse("zip").root["name"] == "hello.txt"


def test_nested_templates_ico_png():
    s = explore.Session(_ico())
    region = s.parse("ico")
    entry = region.root.get("entries").children[0]
    off = entry.get("offset").value
    size = entry.get("size").value
    assert off == 22
    inner = s.parse("png", off, size)
    chunks = inner.root.get("chunks").children
    assert chunks[0].get("type").value == b"IHDR"
    assert chunks[0].get("body").children[0].value == 1


def test_jpeg_template():
    soi = b"\xff\xd8"
    seg = lambda m, payload: m + struct.pack(">H", 2 + len(payload)) + payload
    data = (soi + seg(b"\xff\xe1", b"hfb\x00\x00\x00") + seg(b"\xff\xdb", b"\x00\x01\x02")
            + seg(b"\xff\xda", b"\x01\x02\x03") + b"\xff\xd9" + b"trailer")
    s = explore.Session(data)
    region = s.parse("jpeg")
    root = region.root
    assert root["soi"] == 0xFFD8
    segs = root.get("segments").children
    assert len(segs) == 3  # stops at SOS even though bytes follow EOI
    assert segs[2].get("marker").value == 0xFFDA


def test_zip_crc_verification():
    data = _zip()
    s = explore.Session(data)
    region = s.parse("zip")
    root = region.root
    import zlib
    comp = data[30 + root["name_len"] + root["extra_len"]:]
    comp = comp[:root["comp_size"]]
    raw = zlib.decompress(comp, -15)
    got, ok = s.verify(raw, "crc32", str(root["crc"]))
    assert ok


@NEEDS_CRYPTO
def test_decrypt_region_workflow():
    key = bytes(range(16))
    iv = bytes(range(16))
    msg = b"secret payload here"
    ct = crypto.transform(msg, "aes-128-cbc", key, iv, decrypt=False)
    s = explore.Session(ct)
    out = s.decrypt(ct, {"algorithm": "aes-128-cbc",
                         "key": "hex:" + key.hex(), "iv": "hex:" + iv.hex()})
    assert out == msg


def test_gui_importable():
    try:
        import tkinter  # noqa: F401
    except ImportError:
        pytest.skip("tkinter not built")
    import hfb.guiapp  # noqa: F401


def test_tolerant_parse_reports_and_shows_tree():
    s = explore.Session(_zip())
    # a template whose first field reads past the data: the strict parse
    # raises, the tolerant default records the failure and keeps the tree
    broken = "meta:\n  id: broken\nseq:\n  - id: blob\n    size: 100000\n"
    s.add_template("broken", broken, "kaitai")
    with pytest.raises(Exception):
        s.parse("broken", strict=True)
    region = s.parse("broken")
    assert region.errors, "the tolerant parse must report the failure"
    assert "file bytes 0x" in region.errors[0]
    err_nodes = [c for c in region.root.children if c.type == "error"]
    assert err_nodes


def test_runaway_array_names_field_and_offset(monkeypatch):
    from hfb import engine
    monkeypatch.setattr(engine, "MAX_REPEAT_ITEMS", 50)
    s = explore.Session(bytes(range(256)))
    # a repeat-until that can never match: the guard stops it and the error
    # names the field and the byte offset
    t = ("meta:\n  id: run\nseq:\n"
         "  - id: vals\n    type: u1\n    repeat: until\n"
         "    repeat-until: 1 == 2\n")
    s.add_template("run", t, "kaitai")
    with pytest.raises(Exception) as exc:
        s.parse("run", strict=True)
    assert "vals" in str(exc.value) and "byte" in str(exc.value)
    region = s.parse("run")
    assert any("runaway" in e and "vals" in e for e in region.errors)
    arr = region.root.get("vals")
    assert arr is not None and arr.type == "array"
    assert any(c.type == "error" for c in arr.children)
