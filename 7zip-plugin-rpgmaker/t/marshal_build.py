# Tiny Ruby-compatible Marshal builder used by the tests (independent of the C++ code)
import struct
H = b"\x04\x08"
def L(n):  # Ruby w_long
    if n == 0: return b"\x00"
    if 0 < n < 123: return bytes([n + 5])
    if -124 < n < 0: return bytes([(n - 5) & 0xFF])
    out = bytearray()
    x = n
    for i in range(1, 9):
        out.append(x & 0xFF); x >>= 8
        if x == 0: return bytes([i]) + bytes(out)
        if x == -1: return bytes([(-i) & 0xFF]) + bytes(out)
sym_tab = {}
class B:
    """tiny Ruby-compatible Marshal builder (independent of the C++ code)"""
    def __init__(s): s.o = bytearray(); s.sy = {}; s.n = 0
    def sym(s, name):
        if name in s.sy: s.o += b";" + L(s.sy[name])
        else:
            s.sy[name] = len(s.sy); s.o += b":" + L(len(name)) + name.encode()
    def reg(s): s.n += 1; return s.n - 1
    def nil(s): s.o += b"0"
    def t(s): s.o += b"T"
    def f(s): s.o += b"F"
    def i(s, v): s.o += b"i" + L(v)
    def flt(s, text): s.reg(); s.o += b"f" + L(len(text)) + text.encode()
    def str(s, v, enc="utf8"):
        raw = v if isinstance(v, bytes) else v.encode()
        if enc: s.o += b"I"
        s.reg(); s.o += b'"' + L(len(raw)) + raw
        if enc == "utf8": s.o += L(1); s.sym("E"); s.t()
        elif enc == "ascii": s.o += L(1); s.sym("E"); s.f()
        return s.n - 1
    def arr(s, n): s.reg(); s.o += b"[" + L(n)
    def hsh(s, n): s.reg(); s.o += b"{" + L(n)
    def obj(s, cls, n): s.o += b"o"; s.sym(cls); s.reg(); s.o += L(n)
    def user(s, cls, data): s.o += b"u"; s.sym(cls); s.o += L(len(data)) + data; s.reg()
    def link(s, idx): s.o += b"@" + L(idx)
    def bytes(s): return H + bytes(s.o)

