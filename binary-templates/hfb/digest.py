"""Checksums, hashes and signatures for the explorer.

Two families live here.  Checksums are the small, fast, non-cryptographic
values that file formats embed after their headers.  The CRC family is the
big one: CRC_MODELS carries every model from the RevEng "Catalogue of
parametrised CRC algorithms" (reveng.sourceforge.io/crc-catalogue), 113
models from 3 to 82 bits, each stored as
(width, poly, init, refin, refout, xorout, check) where `check` is the
model's published value for b"123456789" -- the test-suite runs the whole
table against those values, so a transcription typo cannot survive.  A
generic engine evaluates any of them; models of 8 bits and wider go through
a cached 256-entry table, the rare sub-byte widths fall back to bit-serial
processing.  Next to the CRCs: Adler, Fletcher, byte sums and the tar header
checksum.  Hashes and signatures are the cryptographic kind: every algorithm
`hashlib` offers plus the PyCryptodome-only ones (MD2, MD4, RIPEMD-160,
Keccak) when that library is installed, HMAC, and RSA PKCS#1 v1.5
verification, which needs nothing beyond Python's big integers.

Names are resolved leniently: CRC_MODELS uses the catalogue's canonical
names ("CRC-32/ISO-HDLC"), CRC_ALIASES maps the legacy spellings people
actually type ("crc32", "crc16-xmodem", "x25"), and lookup ignores case,
punctuation and the "crc" prefix, so "ccitt-false" and "CRC16/CCITT-FALSE"
both land on CRC-16/IBM-3740.
"""

from __future__ import annotations

import hashlib
import hmac
import re
import zlib

# Every model from the RevEng catalogue, sorted by width then name.
# (width, poly, init, refin, refout, xorout, check)  -- check is for b"123456789".
CRC_MODELS = {
    "CRC-3/GSM": (3, 0x3, 0x0, False, False, 0x7, 0x4),
    "CRC-3/ROHC": (3, 0x3, 0x7, True, True, 0x0, 0x6),
    "CRC-4/G-704": (4, 0x3, 0x0, True, True, 0x0, 0x7),
    "CRC-4/INTERLAKEN": (4, 0x3, 0xf, False, False, 0xf, 0xb),
    "CRC-5/EPC-C1G2": (5, 0x09, 0x09, False, False, 0x00, 0x00),
    "CRC-5/G-704": (5, 0x15, 0x00, True, True, 0x00, 0x07),
    "CRC-5/USB": (5, 0x05, 0x1f, True, True, 0x1f, 0x19),
    "CRC-6/CDMA2000-A": (6, 0x27, 0x3f, False, False, 0x00, 0x0d),
    "CRC-6/CDMA2000-B": (6, 0x07, 0x3f, False, False, 0x00, 0x3b),
    "CRC-6/DARC": (6, 0x19, 0x00, True, True, 0x00, 0x26),
    "CRC-6/G-704": (6, 0x03, 0x00, True, True, 0x00, 0x06),
    "CRC-6/GSM": (6, 0x2f, 0x00, False, False, 0x3f, 0x13),
    "CRC-7/MMC": (7, 0x09, 0x00, False, False, 0x00, 0x75),
    "CRC-7/ROHC": (7, 0x4f, 0x7f, True, True, 0x00, 0x53),
    "CRC-7/UMTS": (7, 0x45, 0x00, False, False, 0x00, 0x61),
    "CRC-8/AUTOSAR": (8, 0x2f, 0xff, False, False, 0xff, 0xdf),
    "CRC-8/BLUETOOTH": (8, 0xa7, 0x00, True, True, 0x00, 0x26),
    "CRC-8/CDMA2000": (8, 0x9b, 0xff, False, False, 0x00, 0xda),
    "CRC-8/DARC": (8, 0x39, 0x00, True, True, 0x00, 0x15),
    "CRC-8/DVB-S2": (8, 0xd5, 0x00, False, False, 0x00, 0xbc),
    "CRC-8/GSM-A": (8, 0x1d, 0x00, False, False, 0x00, 0x37),
    "CRC-8/GSM-B": (8, 0x49, 0x00, False, False, 0xff, 0x94),
    "CRC-8/HITAG": (8, 0x1d, 0xff, False, False, 0x00, 0xb4),
    "CRC-8/I-432-1": (8, 0x07, 0x00, False, False, 0x55, 0xa1),
    "CRC-8/I-CODE": (8, 0x1d, 0xfd, False, False, 0x00, 0x7e),
    "CRC-8/LTE": (8, 0x9b, 0x00, False, False, 0x00, 0xea),
    "CRC-8/MAXIM-DOW": (8, 0x31, 0x00, True, True, 0x00, 0xa1),
    "CRC-8/MIFARE-MAD": (8, 0x1d, 0xc7, False, False, 0x00, 0x99),
    "CRC-8/NRSC-5": (8, 0x31, 0xff, False, False, 0x00, 0xf7),
    "CRC-8/OPENSAFETY": (8, 0x2f, 0x00, False, False, 0x00, 0x3e),
    "CRC-8/ROHC": (8, 0x07, 0xff, True, True, 0x00, 0xd0),
    "CRC-8/SAE-J1850": (8, 0x1d, 0xff, False, False, 0xff, 0x4b),
    "CRC-8/SMBUS": (8, 0x07, 0x00, False, False, 0x00, 0xf4),
    "CRC-8/TECH-3250": (8, 0x1d, 0xff, True, True, 0x00, 0x97),
    "CRC-8/WCDMA": (8, 0x9b, 0x00, True, True, 0x00, 0x25),
    "CRC-10/ATM": (10, 0x233, 0x000, False, False, 0x000, 0x199),
    "CRC-10/CDMA2000": (10, 0x3d9, 0x3ff, False, False, 0x000, 0x233),
    "CRC-10/GSM": (10, 0x175, 0x000, False, False, 0x3ff, 0x12a),
    "CRC-11/FLEXRAY": (11, 0x385, 0x01a, False, False, 0x000, 0x5a3),
    "CRC-11/UMTS": (11, 0x307, 0x000, False, False, 0x000, 0x061),
    "CRC-12/CDMA2000": (12, 0xf13, 0xfff, False, False, 0x000, 0xd4d),
    "CRC-12/DECT": (12, 0x80f, 0x000, False, False, 0x000, 0xf5b),
    "CRC-12/GSM": (12, 0xd31, 0x000, False, False, 0xfff, 0xb34),
    "CRC-12/UMTS": (12, 0x80f, 0x000, False, True, 0x000, 0xdaf),
    "CRC-13/BBC": (13, 0x1cf5, 0x0000, False, False, 0x0000, 0x04fa),
    "CRC-14/DARC": (14, 0x0805, 0x0000, True, True, 0x0000, 0x082d),
    "CRC-14/GSM": (14, 0x202d, 0x0000, False, False, 0x3fff, 0x30ae),
    "CRC-15/CAN": (15, 0x4599, 0x0000, False, False, 0x0000, 0x059e),
    "CRC-15/MPT1327": (15, 0x6815, 0x0000, False, False, 0x0001, 0x2566),
    "CRC-16/ARC": (16, 0x8005, 0x0000, True, True, 0x0000, 0xbb3d),
    "CRC-16/CDMA2000": (16, 0xc867, 0xffff, False, False, 0x0000, 0x4c06),
    "CRC-16/CMS": (16, 0x8005, 0xffff, False, False, 0x0000, 0xaee7),
    "CRC-16/DDS-110": (16, 0x8005, 0x800d, False, False, 0x0000, 0x9ecf),
    "CRC-16/DECT-R": (16, 0x0589, 0x0000, False, False, 0x0001, 0x007e),
    "CRC-16/DECT-X": (16, 0x0589, 0x0000, False, False, 0x0000, 0x007f),
    "CRC-16/DNP": (16, 0x3d65, 0x0000, True, True, 0xffff, 0xea82),
    "CRC-16/EN-13757": (16, 0x3d65, 0x0000, False, False, 0xffff, 0xc2b7),
    "CRC-16/GENIBUS": (16, 0x1021, 0xffff, False, False, 0xffff, 0xd64e),
    "CRC-16/GSM": (16, 0x1021, 0x0000, False, False, 0xffff, 0xce3c),
    "CRC-16/IBM-3740": (16, 0x1021, 0xffff, False, False, 0x0000, 0x29b1),
    "CRC-16/IBM-SDLC": (16, 0x1021, 0xffff, True, True, 0xffff, 0x906e),
    "CRC-16/ISO-IEC-14443-3-A": (16, 0x1021, 0xc6c6, True, True, 0x0000, 0xbf05),
    "CRC-16/KERMIT": (16, 0x1021, 0x0000, True, True, 0x0000, 0x2189),
    "CRC-16/LJ1200": (16, 0x6f63, 0x0000, False, False, 0x0000, 0xbdf4),
    "CRC-16/M17": (16, 0x5935, 0xffff, False, False, 0x0000, 0x772b),
    "CRC-16/MAXIM-DOW": (16, 0x8005, 0x0000, True, True, 0xffff, 0x44c2),
    "CRC-16/MCRF4XX": (16, 0x1021, 0xffff, True, True, 0x0000, 0x6f91),
    "CRC-16/MODBUS": (16, 0x8005, 0xffff, True, True, 0x0000, 0x4b37),
    "CRC-16/NRSC-5": (16, 0x080b, 0xffff, True, True, 0x0000, 0xa066),
    "CRC-16/OPENSAFETY-A": (16, 0x5935, 0x0000, False, False, 0x0000, 0x5d38),
    "CRC-16/OPENSAFETY-B": (16, 0x755b, 0x0000, False, False, 0x0000, 0x20fe),
    "CRC-16/PROFIBUS": (16, 0x1dcf, 0xffff, False, False, 0xffff, 0xa819),
    "CRC-16/RIELLO": (16, 0x1021, 0xb2aa, True, True, 0x0000, 0x63d0),
    "CRC-16/SPI-FUJITSU": (16, 0x1021, 0x1d0f, False, False, 0x0000, 0xe5cc),
    "CRC-16/T10-DIF": (16, 0x8bb7, 0x0000, False, False, 0x0000, 0xd0db),
    "CRC-16/TELEDISK": (16, 0xa097, 0x0000, False, False, 0x0000, 0x0fb3),
    "CRC-16/TMS37157": (16, 0x1021, 0x89ec, True, True, 0x0000, 0x26b1),
    "CRC-16/UMTS": (16, 0x8005, 0x0000, False, False, 0x0000, 0xfee8),
    "CRC-16/USB": (16, 0x8005, 0xffff, True, True, 0xffff, 0xb4c8),
    "CRC-16/XMODEM": (16, 0x1021, 0x0000, False, False, 0x0000, 0x31c3),
    "CRC-17/CAN-FD": (17, 0x1685b, 0x00000, False, False, 0x00000, 0x04f03),
    "CRC-21/CAN-FD": (21, 0x102899, 0x000000, False, False, 0x000000, 0x0ed841),
    "CRC-24/BLE": (24, 0x00065b, 0x555555, True, True, 0x000000, 0xc25a56),
    "CRC-24/FLEXRAY-A": (24, 0x5d6dcb, 0xfedcba, False, False, 0x000000, 0x7979bd),
    "CRC-24/FLEXRAY-B": (24, 0x5d6dcb, 0xabcdef, False, False, 0x000000, 0x1f23b8),
    "CRC-24/INTERLAKEN": (24, 0x328b63, 0xffffff, False, False, 0xffffff, 0xb4f3e6),
    "CRC-24/LTE-A": (24, 0x864cfb, 0x000000, False, False, 0x000000, 0xcde703),
    "CRC-24/LTE-B": (24, 0x800063, 0x000000, False, False, 0x000000, 0x23ef52),
    "CRC-24/OPENPGP": (24, 0x864cfb, 0xb704ce, False, False, 0x000000, 0x21cf02),
    "CRC-24/OS-9": (24, 0x800063, 0xffffff, False, False, 0xffffff, 0x200fa5),
    "CRC-30/CDMA": (30, 0x2030b9c7, 0x3fffffff, False, False, 0x3fffffff, 0x04c34abf),
    "CRC-31/PHILIPS": (31, 0x04c11db7, 0x7fffffff, False, False, 0x7fffffff, 0x0ce9e46c),
    "CRC-32/AIXM": (32, 0x814141ab, 0x00000000, False, False, 0x00000000, 0x3010bf7f),
    "CRC-32/AUTOSAR": (32, 0xf4acfb13, 0xffffffff, True, True, 0xffffffff, 0x1697d06a),
    "CRC-32/BASE91-D": (32, 0xa833982b, 0xffffffff, True, True, 0xffffffff, 0x87315576),
    "CRC-32/BZIP2": (32, 0x04c11db7, 0xffffffff, False, False, 0xffffffff, 0xfc891918),
    "CRC-32/CD-ROM-EDC": (32, 0x8001801b, 0x00000000, True, True, 0x00000000, 0x6ec2edc4),
    "CRC-32/CKSUM": (32, 0x04c11db7, 0x00000000, False, False, 0xffffffff, 0x765e7680),
    "CRC-32/ISCSI": (32, 0x1edc6f41, 0xffffffff, True, True, 0xffffffff, 0xe3069283),
    "CRC-32/ISO-HDLC": (32, 0x04c11db7, 0xffffffff, True, True, 0xffffffff, 0xcbf43926),
    "CRC-32/JAMCRC": (32, 0x04c11db7, 0xffffffff, True, True, 0x00000000, 0x340bc6d9),
    "CRC-32/MEF": (32, 0x741b8cd7, 0xffffffff, True, True, 0x00000000, 0xd2c22f51),
    "CRC-32/MPEG-2": (32, 0x04c11db7, 0xffffffff, False, False, 0x00000000, 0x0376e6e7),
    "CRC-32/XFER": (32, 0x000000af, 0x00000000, False, False, 0x00000000, 0xbd0be338),
    "CRC-40/GSM": (40, 0x0004820009, 0x0000000000, False, False, 0xffffffffff, 0xd4164fc646),
    "CRC-64/ECMA-182": (64, 0x42f0e1eba9ea3693, 0x0000000000000000, False, False, 0x0000000000000000, 0x6c40df5f0b497347),
    "CRC-64/GO-ISO": (64, 0x000000000000001b, 0xffffffffffffffff, True, True, 0xffffffffffffffff, 0xb90956c775a41001),
    "CRC-64/MS": (64, 0x259c84cba6426349, 0xffffffffffffffff, True, True, 0x0000000000000000, 0x75d4b74f024eceea),
    "CRC-64/NVME": (64, 0xad93d23594c93659, 0xffffffffffffffff, True, True, 0xffffffffffffffff, 0xae8b14860a799888),
    "CRC-64/REDIS": (64, 0xad93d23594c935a9, 0x0000000000000000, True, True, 0x0000000000000000, 0xe9c6d914c4b8d9ca),
    "CRC-64/WE": (64, 0x42f0e1eba9ea3693, 0xffffffffffffffff, False, False, 0xffffffffffffffff, 0x62ec59e3f1a4f00a),
    "CRC-64/XZ": (64, 0x42f0e1eba9ea3693, 0xffffffffffffffff, True, True, 0xffffffffffffffff, 0x995dc9bbdf1939fa),
    "CRC-82/DARC": (82, 0x0308c0111011401440411, 0x000000000000000000000, True, True, 0x000000000000000000000, 0x09ea83f625023801fd612),
}

# Legacy and shorthand spellings -> canonical catalogue names.
CRC_ALIASES = {
    "crc32": "CRC-32/ISO-HDLC", "crc-32": "CRC-32/ISO-HDLC",
    "crc32c": "CRC-32/ISCSI", "crc-32c": "CRC-32/ISCSI",
    "crc32-bzip2": "CRC-32/BZIP2", "crc32-mpeg2": "CRC-32/MPEG-2",
    "crc32-posix": "CRC-32/CKSUM", "cksum": "CRC-32/CKSUM",
    "crc16": "CRC-16/ARC", "crc-16": "CRC-16/ARC", "crc16-ibm": "CRC-16/ARC",
    "crc16-ccitt-false": "CRC-16/IBM-3740", "ccitt-false": "CRC-16/IBM-3740",
    "crc-ccitt": "CRC-16/IBM-3740", "crc16-ccitt": "CRC-16/IBM-3740",
    "crc16-xmodem": "CRC-16/XMODEM", "xmodem": "CRC-16/XMODEM", "zmodem": "CRC-16/XMODEM",
    "crc16-x25": "CRC-16/IBM-SDLC", "x25": "CRC-16/IBM-SDLC",
    "crc16-kermit": "CRC-16/KERMIT", "kermit": "CRC-16/KERMIT",
    "crc16-modbus": "CRC-16/MODBUS", "modbus": "CRC-16/MODBUS",
    "crc16-usb": "CRC-16/USB", "crc16-aug-ccitt": "CRC-16/SPI-FUJITSU",
    "aug-ccitt": "CRC-16/SPI-FUJITSU", "crc16-buypass": "CRC-16/UMTS",
    "buypass": "CRC-16/UMTS", "crc16-maxim": "CRC-16/MAXIM-DOW",
    "maxim": "CRC-16/MAXIM-DOW", "crc16-dnp": "CRC-16/DNP",
    "crc64": "CRC-64/XZ", "crc-64": "CRC-64/XZ", "crc64-ecma": "CRC-64/ECMA-182",
    "crc8": "CRC-8/SMBUS", "crc-8": "CRC-8/SMBUS", "smbus": "CRC-8/SMBUS",
    "crc8-itu": "CRC-8/I-432-1", "crc4-itu": "CRC-4/G-704",
    "crc5-itu": "CRC-5/G-704", "crc5-epc": "CRC-5/EPC-C1G2",
    "crc24-openpgp": "CRC-24/OPENPGP", "pgp": "CRC-24/OPENPGP",
    "jamcrc": "CRC-32/JAMCRC", "crc-82-darc": "CRC-82/DARC",
}

# Non-CRC checksums, for the GUI drop-down and error messages.
CHECKSUM_ALGOS = {
    "adler32": "Adler-32 (zlib)",
    "fletcher16": "Fletcher-16",
    "fletcher32": "Fletcher-32",
    "sum8": "sum of bytes, mod 256",
    "sum16": "sum of bytes, mod 65536",
    "sum32": "sum of bytes, mod 2^32",
    "xor8": "XOR of all bytes",
    "tar": "POSIX tar header checksum (sum with the chksum field blanked)",
}

# Hashes PyCryptodome adds on top of hashlib (available only when installed).
_PYCA_HASHES = ("md2", "md4", "ripemd160", "keccak224", "keccak256",
                "keccak384", "keccak512")
try:  # optional dependency: digest.py must import without pycryptodome
    from Crypto.Hash import MD2, MD4, RIPEMD160
    from Crypto.Hash import keccak as KECCAK  # module is lowercase in pycryptodome
    _HAVE_PYCA = True
except ImportError:  # pragma: no cover
    _HAVE_PYCA = False

HASH_ALGOS = sorted(a for a in hashlib.algorithms_available if not a.startswith("shake"))
if _HAVE_PYCA:
    HASH_ALGOS = sorted(set(HASH_ALGOS) | set(_PYCA_HASHES))
ALL_ALGOS = sorted(CRC_MODELS) + sorted(CHECKSUM_ALGOS) + HASH_ALGOS


def _norm(name: str) -> str:
    return re.sub(r"[^a-z0-9]", "", name.lower().removeprefix("crc"))


# Normalised alias spellings, so "CRC-16/CCITT-FALSE" and "ccitt_false" land
# on the same model as "crc16-ccitt-false".
_ALIAS_BY_NORM = {_norm(k): CRC_MODELS[v] for k, v in CRC_ALIASES.items()}


def resolve_crc(name: str):
    """Map a user-spelled CRC name onto its CRC_MODELS entry."""
    n = str(name).lower().strip()
    if n in CRC_MODELS:
        return CRC_MODELS[n]
    if n in CRC_ALIASES:
        return CRC_MODELS[CRC_ALIASES[n]]
    want = _norm(n)
    if want in _ALIAS_BY_NORM:
        return _ALIAS_BY_NORM[want]
    for canon, model in CRC_MODELS.items():
        if _norm(canon) == want:
            return model
    raise ValueError(f"unknown CRC {name!r}; see CRC_MODELS "
                     f"({len(CRC_MODELS)} models)")


def crc_width(name: str) -> int:
    return resolve_crc(name)[0]


def crc_check_value(name: str) -> int:
    """The model's published value for b"123456789", for the GUI."""
    return resolve_crc(name)[6]


# Cached 256-entry tables, one per (width, poly, refin).  Table entries are
# full register states after processing one byte from a zero register.
_TABLES = {}


def _table(width: int, poly: int, refin: bool):
    key = (width, poly, refin)
    t = _TABLES.get(key)
    if t is not None:
        return t
    mask = (1 << width) - 1
    rp = int(format(poly & mask, "0%db" % width)[::-1], 2) if refin else 0
    t = []
    for x in range(256):
        c = 0
        if refin:
            for i in range(8):
                fb = (c ^ ((x >> i) & 1)) & 1
                c = (c >> 1) & mask
                if fb:
                    c ^= rp
        else:
            for i in range(7, -1, -1):
                fb = ((c >> (width - 1)) & 1) ^ ((x >> i) & 1)
                c = (c << 1) & mask
                if fb:
                    c ^= poly
        t.append(c)
    _TABLES[key] = t
    return t


def _reflect(v: int, width: int) -> int:
    return int(format(v & ((1 << width) - 1), "0%db" % width)[::-1], 2)


def crc(data: bytes, model) -> int:
    """CRC of `data` for a CRC_MODELS tuple (6- or 7-long; the check field
    is ignored here).  For refin models the catalogue's init is written in
    the polynomial's bit order, so a reflected implementation must load the
    reflected init; refout=true then means the register already holds the
    transmitted value."""
    width, poly, init, refin, refout, xorout = model[:6]
    mask = (1 << width) - 1
    if width >= 8:
        t = _table(width, poly, refin)
        c = (_reflect(init, width) if refin else init) & mask
        w8 = width - 8
        if refin:
            for b in data:
                c = ((c >> 8) & mask) ^ t[(c ^ b) & 0xFF]
        else:
            for b in data:
                c = ((c << 8) & mask) ^ t[((c >> w8) ^ b) & 0xFF]
    else:
        # Sub-byte widths: bit-serial, one byte at a time.  For refin the
        # register is that narrow that table indexing by (c ^ b) would be
        # correct too, but the serial loop is clearer and these widths are rare.
        rp = _reflect(poly & mask, width) if refin else 0
        c = (_reflect(init, width) if refin else init) & mask
        for b in data:
            if refin:
                for i in range(8):
                    fb = (c ^ ((b >> i) & 1)) & 1
                    c = (c >> 1) & mask
                    if fb:
                        c ^= rp
            else:
                for i in range(7, -1, -1):
                    fb = ((c >> (width - 1)) & 1) ^ ((b >> i) & 1)
                    c = (c << 1) & mask
                    if fb:
                        c ^= poly
    if refout != refin:
        c = _reflect(c, width)
    return (c ^ xorout) & mask


def _fletcher(data: bytes, wide: bool) -> int:
    mod, shift, mask = (65535, 16, 0xFFFFFFFF) if wide else (255, 8, 0xFFFF)
    a, b = 0, 0
    it = range(0, len(data), shift) if wide else data
    if wide:
        for i in it:
            word = int.from_bytes(data[i:i + 2], "little")
            a = (a + word) % mod
            b = (b + a) % mod
    else:
        for byte in it:
            a = (a + byte) % mod
            b = (b + a) % mod
    return (b << shift) | a


def tar_checksum(header: bytes) -> int:
    """The POSIX tar checksum: every byte counted, with the chksum field
    (offsets 148..156) treated as eight spaces."""
    if len(header) < 512:
        raise ValueError("tar header must be 512 bytes")
    h = bytearray(header)
    h[148:156] = b" " * 8
    return sum(h)


def checksum(data: bytes, algo: str) -> int:
    n = str(algo).lower().strip()
    try:
        return crc(data, resolve_crc(n))
    except ValueError:
        pass
    if n == "adler32":
        return zlib.adler32(data) & 0xFFFFFFFF
    if n == "fletcher16":
        return _fletcher(data, False)
    if n == "fletcher32":
        return _fletcher(data, True)
    if n == "sum8":
        return sum(data) & 0xFF
    if n == "sum16":
        return sum(data) & 0xFFFF
    if n == "sum32":
        return sum(data) & 0xFFFFFFFF
    if n == "xor8":
        v = 0
        for b in data:
            v ^= b
        return v
    if n == "tar":
        return tar_checksum(data)
    raise ValueError(f"unknown checksum {algo!r}; choose from ALL_ALGOS")


def hash_hex(data: bytes, algo: str) -> str:
    n = str(algo).lower().strip().replace("-", "")
    try:
        return hashlib.new(n, data).hexdigest()
    except ValueError:
        pass
    if _HAVE_PYCA:
        # PyCryptodome covers the legacy and Keccak-family digests that
        # OpenSSL-based hashlib leaves out (keccak != sha3: different padding).
        if n == "keccak256":
            h = KECCAK.new(digest_bits=256)
        elif n == "keccak224":
            h = KECCAK.new(digest_bits=224)
        elif n == "keccak384":
            h = KECCAK.new(digest_bits=384)
        elif n == "keccak512":
            h = KECCAK.new(digest_bits=512)
        elif n in ("md2", "md4", "ripemd160"):
            h = {"md2": MD2, "md4": MD4, "ripemd160": RIPEMD160}[n].new()
        else:
            raise ValueError(f"unknown hash {algo!r}; choose from ALL_ALGOS")
        h.update(data)
        return h.hexdigest()
    raise ValueError(f"unknown hash {algo!r}; choose from ALL_ALGOS")


def hmac_hex(key: bytes, data: bytes, algo: str = "sha256") -> str:
    return hmac.new(key, data, algo).hexdigest()


# RSA PKCS#1 v1.5 verification: only public numbers are involved, so plain
# modular exponentiation on Python's big integers is enough.

_DIGEST_INFO = {
    "md5": "3020300c06082a864886f70d020505000410",
    "sha1": "3021300906052b0e03021a05000414",
    "sha256": "3031300d060960864801650304020105000420",
    "sha384": "3041300d060960864801650304020205000430",
    "sha512": "3051300d060960864801650304020305000440",
}


def rsa_pkcs1_verify(modulus_hex: str, exponent: int, signature: bytes,
                     hash_algo: str, message: bytes) -> bool:
    n = int(modulus_hex, 16)
    k = (n.bit_length() + 7) // 8
    if len(signature) != k or int.from_bytes(signature, "big") >= n:
        return False
    if hash_algo not in _DIGEST_INFO or hash_algo not in HASH_ALGOS:
        raise ValueError(f"unsupported hash for RSA: {hash_algo!r}")
    em = pow(int.from_bytes(signature, "big"), exponent, n).to_bytes(k, "big")
    prefix = bytes.fromhex(_DIGEST_INFO[hash_algo])
    digest = hashlib.new(hash_algo, message).digest()
    pad_len = k - 3 - len(prefix) - len(digest)
    expected = b"\\x00\\x01" + b"\\xff" * pad_len + b"\\x00" + prefix + digest
    return hmac.compare_digest(em, expected)


def verify(data: bytes, algo: str, expected: str):
    """Compute `algo` over `data` and compare.  `expected` may be decimal,
    0x-prefixed hex, or bare hex (for hash algorithms).  Returns
    (computed_as_text, ok)."""
    n = str(algo).lower().strip()
    if n in CHECKSUM_ALGOS:
        got = checksum(data, n)
        text = str(got)
        want = int(str(expected).strip(), 0)
        return text, got == want
    try:
        model = resolve_crc(n)
    except ValueError:
        model = None
    if model is not None:
        got = crc(data, model)
        text = "0x%0*x" % ((model[0] + 7) // 8, got)
        want = int(str(expected).strip(), 0)
        return text, got == want
    text = hash_hex(data, n)
    want = str(expected).strip().lower().removeprefix("0x").replace(" ", "")
    return text, hmac.compare_digest(text, want)
