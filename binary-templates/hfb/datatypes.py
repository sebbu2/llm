"""Value-level conversions for the explorer: integers, floats, posits,
timestamps and character sets.

The converter (hfb/convert.py) moves *schemas* between dialects; this module
moves *values* between representations.  It is deliberately self-contained and
dependency-free: the GUI (hfb/guiapp.py) and the `hfb dt` command both call
decode_bytes()/encode_text() with a small spec string:

    u16le / s32be / u24le ...   integers: width in bits (8..64, multiples of
                                8), u = unsigned, s = signed, byte order
    f16 / bf16 / f32 / f64 / f128 / x87    the IEEE-754 family plus the x87
                                80-bit extended format; "be" suffix flips
    posit16e1 / posit8e0le ...  posits (Gustafson); the sign is part of the
                                format, byte order comes from the suffix
    unix_s / unix_ms / unix_us / unix_ns / filetime / chrome / hfs / cocoa /
    ntp / ole / dos / iso8601   timestamps; see TIMESTAMP_FORMATS
    utf-8, shift_jis, cp1252 .. any codec name Python knows

Decoding a value Python cannot represent exactly (binary128, posit) rounds to
the nearest binary64; encoding is exact for anything that fits.
"""

from __future__ import annotations

import codecs
import math
import re
import struct
from datetime import datetime, timedelta, timezone
from fractions import Fraction

# ------------------------------------------------------------------ integers

INT_RE = re.compile(r"^([us])(8|16|24|32|40|48|56|64)(le|be)?$")
FLOAT_RE = re.compile(r"^(f16|bf16|f32|f64|f128|x87)(le|be)?$")
POSIT_RE = re.compile(r"^posit(\d+)(?:e(\d+))?(le|be)?$")

FLOAT_WIDTH = {"f16": 2, "bf16": 2, "f32": 4, "f64": 8, "f128": 16, "x87": 10}


def _pyendian(endian: str) -> str:
    """'le'/'be' (spec spelling) -> 'little'/'big' (int.to_bytes spelling)."""
    return {"le": "little", "be": "big"}.get(endian, endian)


def int_decode(data: bytes, signed: bool, endian: str) -> int:
    return int.from_bytes(data, _pyendian(endian), signed=signed)


def int_encode(value: int, size: int, signed: bool, endian: str) -> bytes:
    lo, hi = (-(1 << (8 * size - 1)), (1 << (8 * size)) - 1) if signed else (0, (1 << (8 * size)) - 1)
    if not lo <= value <= hi:
        raise ValueError(f"{value} does not fit in {8 * size} bits "
                         f"({'signed' if signed else 'unsigned'})")
    return int(value).to_bytes(size, _pyendian(endian), signed=signed)


# -------------------------------------------------------------------- floats
# binary16/32/64 come from struct; the others are built bit by bit.  Encoding
# is done with exact rational arithmetic so that no precision is lost before
# the final rounding.

def _p2(e: int) -> Fraction:
    return Fraction(1 << e) if e >= 0 else Fraction(1, 1 << -e)


def _floor_log2(f: Fraction) -> int:
    e = f.numerator.bit_length() - f.denominator.bit_length()

    def p2(x):
        return _p2(x)
    if p2(e) > f:
        e -= 1
    if p2(e + 1) <= f:
        e += 1
    return e


def _round_half_even(f: Fraction) -> int:
    n, d = f.numerator, f.denominator
    q, r = divmod(n, d)
    if 2 * r > d or (2 * r == d and q % 2 == 1):
        q += 1
    return q


def _bf16_decode(data: bytes, endian: str) -> float:
    # bfloat16 is the top half of a float32, so on disk the two payload bytes
    # sit where the float32's high half is: after the two zero bytes when the
    # float32 is spelled little-endian, before them when big-endian.
    if endian == "le":
        return struct.unpack("<f", b"\x00\x00" + data)[0]
    return struct.unpack(">f", data + b"\x00\x00")[0]


def _bf16_encode(v: float, endian: str) -> bytes:
    raw = struct.pack(">f", v)
    hi, lo = raw[0:2], raw[2]
    # round to nearest even on the dropped 16 low bits: a tie only when the
    # dropped byte is exactly 0x80 and the two zero bytes that follow are 0
    if lo > 0x80 or (lo == 0x80 and (raw[1] & 1 or raw[3])):
        hi = ((int.from_bytes(hi, "big") + 1) & 0xFFFF).to_bytes(2, "big")
    return hi if endian == "be" else hi[::-1]


def _f128_decode(x: int) -> float:
    sign = -1.0 if (x >> 127) else 1.0
    exp = (x >> 112) & 0x7FFF
    frac = x & ((1 << 112) - 1)
    if exp == 0x7FFF:
        return sign * (math.nan if frac else math.inf)
    if exp == 0:
        if frac == 0:
            return sign * 0.0
        return sign * math.ldexp(frac / float(1 << 112), -16382)
    return sign * math.ldexp(1.0 + frac / float(1 << 112), exp - 16383)


def _f128_encode(v: float) -> int:
    sign = 1 << 127 if (v < 0 or (v == 0 and math.copysign(1.0, v) < 0)) else 0
    if math.isnan(v):
        return sign | (0x7FFF << 112) | (1 << 111)
    if math.isinf(v):
        return sign | (0x7FFF << 112)
    if v == 0:
        return sign
    f = Fraction(abs(v))
    e = _floor_log2(f)
    if e < -16382:  # subnormal: exponent field stays 0
        return sign | _round_half_even(f / _p2(-16382) * (1 << 112))
    # _f128_decode applies 2^(exp - 16383) * (1 + frac), so the biased
    # exponent is e + 16383 (x87 below uses the same convention)
    exp_f = e + 16383
    frac = _round_half_even((f / _p2(e) - 1) * (1 << 112))
    if frac >> 112:  # rounding carried into the next binade
        exp_f += 1
        frac = 0
        if exp_f >= 0x7FFF:
            return sign | (0x7FFF << 112)
    return sign | (exp_f << 112) | frac


def _x87_decode(x: int) -> float:
    sign = -1.0 if (x >> 79) else 1.0
    exp = (x >> 64) & 0x7FFF
    j = (x >> 63) & 1
    frac = x & ((1 << 63) - 1)
    if exp == 0x7FFF:
        return sign * (math.nan if (j or frac) else math.inf)
    if exp == 0 and j == 0 and frac == 0:
        return sign * 0.0
    if exp == 0 and j == 1:
        # pseudo-denormal: the 80x87 treats it as a normal number, e = -16382
        return sign * math.ldexp(1.0 + frac / float(1 << 63), -16382)
    mag = (j + frac / float(1 << 63)) if exp else frac / float(1 << 63)
    return sign * math.ldexp(mag, (exp - 16383) if exp else -16382)


def _x87_encode(v: float) -> int:
    sign = 1 << 79 if (v < 0 or (v == 0 and math.copysign(1.0, v) < 0)) else 0
    if math.isnan(v):
        return sign | (0x7FFF << 64) | (1 << 63)
    if math.isinf(v):
        return sign | (0x7FFF << 64)
    if v == 0:
        return sign
    f = Fraction(abs(v))
    e = _floor_log2(f)
    exp_f = e + 16383
    if exp_f < 1:  # denormal
        return sign | _round_half_even(f / _p2(-16382) * (1 << 63))
    frac = _round_half_even((f / _p2(e) - 1) * (1 << 63))
    if frac >> 63:
        exp_f += 1
        frac = 0
        if exp_f >= 0x7FFF:
            return sign | (0x7FFF << 64)
    return sign | (exp_f << 64) | (1 << 63) | frac


def float_decode(spec: str, data: bytes) -> float:
    m = FLOAT_RE.match(spec)
    if not m:
        raise ValueError(f"not a float spec: {spec!r}")
    name, endian = m.group(1), m.group(2) or "le"
    if len(data) != FLOAT_WIDTH[name]:
        raise ValueError(f"{spec} needs {FLOAT_WIDTH[name]} bytes, got {len(data)}")
    if name == "f16":
        return struct.unpack("<e" if endian == "le" else ">e", data)[0]
    if name == "f32":
        return struct.unpack("<f" if endian == "le" else ">f", data)[0]
    if name == "f64":
        return struct.unpack("<d" if endian == "le" else ">d", data)[0]
    x = int.from_bytes(data, _pyendian(endian))
    if name == "bf16":
        return _bf16_decode(data, endian)
    if name == "f128":
        return _f128_decode(x)
    return _x87_decode(x)


def float_encode(spec: str, value: float) -> bytes:
    m = FLOAT_RE.match(spec)
    if not m:
        raise ValueError(f"not a float spec: {spec!r}")
    name, endian = m.group(1), m.group(2) or "le"
    v = float(value)
    if name == "f16":
        fmt = "<e" if endian == "le" else ">e"
    elif name == "f32":
        fmt = "<f" if endian == "le" else ">f"
    else:
        fmt = None
    if fmt:
        try:
            return struct.pack(fmt, v)
        except OverflowError:
            # a float64 value beyond the format's range saturates to the
            # IEEE infinity, like a hardware narrowing cast
            return struct.pack(fmt, math.inf if v > 0 else -math.inf)
    if name == "f64":
        return struct.pack("<d" if endian == "le" else ">d", v)
    if name == "bf16":
        return _bf16_encode(v, endian)
    x = _f128_encode(v) if name == "f128" else _x87_encode(v)
    return x.to_bytes(FLOAT_WIDTH[name], _pyendian(endian))


# -------------------------------------------------------------------- posits
# posit<n, es>: value = useed^k * 2^e * (1 + fraction), useed = 2^(2^es).
# Decode works for any n <= 64 and any es; encode rounds to nearest-even.
# NaR (all bits zero after the sign) decodes to NaN and encodes from NaN.

def posit_decode(n: int, es: int, bits: int) -> float:
    if bits == 0:
        return 0.0
    sign = -1.0 if (bits >> (n - 1)) else 1.0
    x = bits & ((1 << (n - 1)) - 1)
    if x == 0:
        return math.nan  # NaR
    rest = n - 1
    b = (x >> (rest - 1)) & 1
    r = 0
    while r < rest and ((x >> (rest - 1 - r)) & 1) == b:
        r += 1
    used = r + (1 if r < rest else 0)
    k = (r - 1) if b else -r
    rem = rest - used
    e = 0
    if es and rem > 0:
        take = min(es, rem)
        e = (x >> (rem - take)) & ((1 << take) - 1)
        if take < es:
            e <<= (es - take)
        rem -= take
    frac_bits = max(rem, 0)
    frac = (x & ((1 << frac_bits) - 1)) if frac_bits else 0
    mag = 1.0 + frac / float(1 << frac_bits) if frac_bits else 1.0
    try:
        return sign * math.ldexp(mag, k * (1 << es) + e)
    except OverflowError:
        return sign * math.inf


def _posit_pack(n: int, es: int, k: int, e: int, mant: Fraction) -> int:
    """Build the bits for one (k, e, mantissa) triple; saturates toward the
    nearer end of the dynamic range when even the regime does not fit."""
    while True:
        regime = ("1" * (k + 1) + "0") if k >= 0 else ("0" * (-k) + "1")
        if len(regime) > n - 1:
            # the regime alone no longer fits: saturate toward the maximum
            # (all ones) or the minimum positive value (a single 1 bit)
            return (1 << (n - 1)) - 1 if k >= 0 else 1
        regime = regime[:n - 1]
        avail = n - 1 - len(regime)
        ebits = min(es, avail)
        frac_rem = avail - ebits
        eu = e >> (es - ebits) if ebits < es else e
        if frac_rem > 0:
            frac = _round_half_even(mant * (1 << frac_rem))
            if frac >= (1 << frac_rem):
                frac, eu = 0, eu + 1
        else:
            frac = 0
            if mant >= Fraction(1, 2):
                eu += 1
        if eu >> ebits:
            # rounding carried into the next binade, so the rounded value is
            # exactly the binade boundary: the leftover mantissa is spent
            k, e, mant = k + 1, 0, Fraction(0)
            continue
        bits = (int(regime, 2) << avail) | (eu << frac_rem) | frac
        return bits


def posit_encode(n: int, es: int, value: float) -> int:
    if math.isnan(value):
        return 1 << (n - 1)  # NaR
    if value == 0:
        return 0
    sign = 1 if value < 0 else 0
    f = Fraction(abs(value))
    maxk = n - 2
    if maxk < 0:
        raise ValueError("posit needs n >= 3")
    span = maxk * (1 << es)
    e_big = _floor_log2(f)
    if e_big > span:  # saturate toward the maximum
        return (sign << (n - 1)) | ((1 << (n - 1)) - 1)
    if e_big < -span:  # saturate toward minpos: a single 1 bit after the sign
        return (sign << (n - 1)) | 1
    k = e_big // (1 << es)
    e = e_big - k * (1 << es)
    mant = f / _p2(e_big) - 1  # in [0, 1)
    # _posit_pack always answers now (it saturates by itself), but keep the
    # retry guard for safety
    for _ in range(3):
        bits = _posit_pack(n, es, k, e, mant)
        if bits is not None:
            return (sign << (n - 1)) | bits
        k += 1
    return (sign << (n - 1)) | ((1 << (n - 1)) - 1)


# ---------------------------------------------------------------- timestamps

_UTC = timezone.utc
_EPOCH_UNIX = datetime(1970, 1, 1, tzinfo=_UTC)
_EPOCH_1601 = datetime(1601, 1, 1, tzinfo=_UTC)
_EPOCH_1900 = datetime(1900, 1, 1, tzinfo=_UTC)
_EPOCH_1904 = datetime(1904, 1, 1, tzinfo=_UTC)
_EPOCH_1899 = datetime(1899, 12, 30, tzinfo=_UTC)
_EPOCH_2001 = datetime(2001, 1, 1, tzinfo=_UTC)

TIMESTAMP_FORMATS = {
    "unix_s": "seconds since 1970-01-01",
    "unix_ms": "milliseconds since 1970-01-01",
    "unix_us": "microseconds since 1970-01-01",
    "unix_ns": "nanoseconds since 1970-01-01",
    "filetime": "100 ns ticks since 1601-01-01 (Windows FILETIME)",
    "chrome": "microseconds since 1601-01-01 (Chrome / WebKit)",
    "hfs": "seconds since 1904-01-01 (classic Mac OS)",
    "cocoa": "seconds since 2001-01-01 (Apple absolute time)",
    "ntp": "seconds since 1900-01-01 as 32.32 fixed point",
    "ole": "days since 1899-12-30 as a float64 (OLE automation date)",
    "dos": "packed DOS date+time: (u16 date << 16) | u16 time",
    "iso8601": "text, e.g. 2026-12-06T12:00:00+00:00",
}

_TS_DIVISOR = {
    "unix_s": (1.0, _EPOCH_UNIX), "unix_ms": (1e3, _EPOCH_UNIX),
    "unix_us": (1e6, _EPOCH_UNIX), "unix_ns": (1e9, _EPOCH_UNIX),
    "filetime": (1e7, _EPOCH_1601), "chrome": (1e6, _EPOCH_1601),
    "hfs": (1.0, _EPOCH_1904),
}


def ts_to_datetime(fmt: str, value) -> datetime:
    if fmt == "iso8601":
        if isinstance(value, datetime):
            return value.astimezone(_UTC)
        return datetime.fromisoformat(str(value).strip().replace("Z", "+00:00")).astimezone(_UTC)
    if fmt == "dos":
        v = int(value)
        d, t = v >> 16, v & 0xFFFF
        return datetime((d >> 9) + 1980, (d >> 5) & 0xF, d & 0x1F,
                        t >> 11, (t >> 5) & 0x3F, (t & 0x1F) * 2, tzinfo=_UTC)
    if fmt == "ole":
        return _EPOCH_1899 + timedelta(days=float(value))
    if fmt == "ntp":
        v = int(value)
        return _EPOCH_1900 + timedelta(seconds=v >> 32,
                                       microseconds=(v & 0xFFFFFFFF) * 1e6 / (1 << 32))
    if fmt == "cocoa":
        return _EPOCH_2001 + timedelta(seconds=float(value))
    if fmt not in _TS_DIVISOR:
        raise ValueError(f"unknown timestamp format {fmt!r}")
    div, epoch = _TS_DIVISOR[fmt]
    try:
        return epoch + timedelta(seconds=float(value) / div)
    except (OverflowError, OSError, ValueError):
        raise ValueError(f"timestamp {value!r} ({fmt}) is outside the calendar range")


def ts_from_datetime(fmt: str, dt: datetime):
    dt = dt.astimezone(_UTC)
    if fmt == "iso8601":
        return dt.isoformat()
    if fmt == "dos":
        if not 1980 <= dt.year <= 2107:
            raise ValueError("DOS timestamps cover 1980..2107")
        d = ((dt.year - 1980) << 9) | (dt.month << 5) | dt.day
        t = (dt.hour << 11) | (dt.minute << 5) | (dt.second // 2)
        return (d << 16) | t
    if fmt == "ole":
        return (dt - _EPOCH_1899) / timedelta(days=1)
    if fmt == "ntp":
        total = (dt - _EPOCH_1900) / timedelta(seconds=1)
        secs = int(total)
        return (secs << 32) | int((total - secs) * (1 << 32))
    if fmt == "cocoa":
        return (dt - _EPOCH_2001) / timedelta(seconds=1)
    if fmt not in _TS_DIVISOR:
        raise ValueError(f"unknown timestamp format {fmt!r}")
    div, epoch = _TS_DIVISOR[fmt]
    return int((dt - epoch) / timedelta(seconds=1) * div)


# ----------------------------------------------------------------- charsets

CHARSETS = [
    "ascii", "latin-1", "utf-8", "utf-16-le", "utf-16-be", "utf-32-le", "utf-32-be",
    "utf-7", "cp437", "cp850", "cp866", "cp1250", "cp1251", "cp1252", "mac_roman",
    "koi8_r", "shift_jis", "euc_jp", "iso2022_jp", "big5", "gbk", "gb18030",
]


def charset_decode(name: str, data: bytes) -> str:
    return data.decode(codecs.lookup(name).name, "replace")


def charset_encode(name: str, text: str) -> bytes:
    return text.encode(codecs.lookup(name).name, "replace")


# ----------------------------------------------------------------- dispatch

def natural_size(spec: str) -> int:
    m = INT_RE.match(spec)
    if m:
        return int(m.group(2)) // 8
    m = FLOAT_RE.match(spec)
    if m:
        return FLOAT_WIDTH[m.group(1)]
    m = POSIT_RE.match(spec)
    if m:
        return (int(m.group(1)) + 7) // 8
    if spec == "ole":
        return 8
    if spec in ("unix_s", "unix_ms", "unix_us", "unix_ns", "filetime", "chrome", "cocoa", "ntp"):
        return 8
    if spec in ("hfs", "dos"):
        return 4
    return 0  # charset: free-form


def decode_bytes(spec: str, data: bytes):
    """Decode raw bytes under `spec`; returns int | float | str | datetime."""
    m = INT_RE.match(spec)
    if m:
        return int_decode(data, m.group(1) == "s", m.group(3) or "le")
    m = FLOAT_RE.match(spec)
    if m:
        return float_decode(spec, data)
    m = POSIT_RE.match(spec)
    if m:
        n = int(m.group(1))
        if len(data) * 8 < n:
            raise ValueError(f"posit{n} needs {(n + 7) // 8} bytes, got {len(data)}")
        bits = int.from_bytes(data[: (n + 7) // 8], "big" if (m.group(3) or "be") == "be" else "little")
        return posit_decode(n, int(m.group(2) or 0), bits)
    if spec in TIMESTAMP_FORMATS:
        if spec == "iso8601":
            return ts_to_datetime(spec, data.decode("utf-8", "replace"))
        if spec == "ole":
            return ts_to_datetime(spec, struct.unpack("<d", data[:8])[0])
        v = int.from_bytes(data, "little")
        return ts_to_datetime(spec, v)
    try:
        return charset_decode(spec, data)
    except LookupError:
        raise ValueError(f"unknown value spec {spec!r}")


def encode_text(spec: str, text: str, size: int = None) -> bytes:
    """Parse `text` under `spec` and encode it; pads or truncates to `size`
    when given (the explorer patches in place, so the width must match)."""
    def fit(raw: bytes) -> bytes:
        if size is None or len(raw) == size:
            return raw
        if len(raw) < size:
            return raw + b"\x00" * (size - len(raw))
        raise ValueError(f"value needs {len(raw)} bytes, the field holds {size}")

    m = INT_RE.match(spec)
    if m:
        w = int(m.group(2)) // 8
        return fit(int_encode(int(text, 0), size or w, m.group(1) == "s", m.group(3) or "le"))
    m = FLOAT_RE.match(spec)
    if m:
        return fit(float_encode(spec, float(text)))
    m = POSIT_RE.match(spec)
    if m:
        n, es = int(m.group(1)), int(m.group(2) or 0)
        raw = posit_encode(n, es, float(text)).to_bytes((n + 7) // 8, "big")
        if (m.group(3) or "be") == "le":
            raw = raw[::-1]
        return fit(raw)
    if spec in TIMESTAMP_FORMATS:
        if spec == "iso8601":
            return fit(str(text).encode("utf-8"))
        if spec == "dos":
            try:
                v = ts_from_datetime(spec, ts_to_datetime("iso8601", text))
            except ValueError:
                v = int(text, 0)
        elif spec == "ole":
            v = float(text)
        else:
            v = float(text) if ("." in text or "e" in text.lower()) else int(text, 0)
            v = ts_from_datetime(spec, ts_to_datetime(spec, v))
        if isinstance(v, float):
            raw = struct.pack("<d", v)
        else:
            raw = int(v).to_bytes(natural_size(spec), "little")
        return fit(raw)
    try:
        return fit(charset_encode(spec, text))
    except LookupError:
        raise ValueError(f"unknown value spec {spec!r}")


def catalog() -> list:
    """Every spec string the GUI offers."""
    out = []
    for w in (8, 16, 32, 64):
        for s in ("u", "s"):
            for e in ("le", "be"):
                out.append(f"{s}{w}{e}")
    for f in ("f16", "bf16", "f32", "f64", "f128", "x87"):
        out += [f, f + "be"]
    for n in (8, 16, 32, 64):
        for es in (0, 1, 2):
            out.append(f"posit{n}e{es}")
    out += list(TIMESTAMP_FORMATS)
    out += CHARSETS
    return out
