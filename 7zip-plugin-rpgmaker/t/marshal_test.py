# Ruby Marshal <-> JSON tests. Vectors are byte sequences produced by Ruby's Marshal.dump.
import json, os, struct, subprocess, sys, tempfile
TOOL = os.environ.get("MJTOOL", "t/mjtool")
def run(mode, data):
    d = tempfile.mkdtemp()
    a, b = os.path.join(d, "a"), os.path.join(d, "b")
    open(a, "wb").write(data)
    r = subprocess.run([TOOL, mode, a, b], capture_output=True, text=True)
    if r.returncode != 0: return None, r.stderr.strip()
    return open(b, "rb").read(), ""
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

fails = 0
def check(name, data, expect_json=None):
    global fails
    j, err = run("tojson", data)
    if j is None: print("FAIL", name, "tojson:", err); fails += 1; return None
    back, err = run("tomarshal", j)
    if back is None: print("FAIL", name, "tomarshal:", err); fails += 1; return None
    if back != data:
        print("FAIL", name, "byte mismatch\n  in :", data.hex(), "\n  out:", back.hex()); fails += 1; return None
    if os.environ.get("SKIPJSON"): print("ok  ", name); return None
    doc = json.loads(j)
    if expect_json is not None and doc["$root"] != expect_json:
        print("FAIL", name, "json mismatch:", doc["$root"], "!=", expect_json); fails += 1; return None
    print("ok  ", name)
    return doc

# ---- known Marshal.dump vectors ----
check("string utf8", H + b'I"\x08abc\x06:\x06ET', "abc")
check("symbols reuse", H + b"[\x07:\x06a;\x00", [{"$sym": "a"}, {"$sym": "a"}])
check("float 1.5", H + b"f\x081.5", 1.5)
check("int 300", H + b"i\x02,\x01", 300)
for v in (0, 1, -1, 122, 123, -123, -124, -129, 255, 256, 65535, 65536, 2**30, 2**31 - 1, -2**31, -2**30 - 1):
    check(f"int {v}", H + b"i" + L(v), v)
check("bignum 2**31", H + b"l+\x07\x00\x00\x00\x80", None)
check("bignum -2**40", H + b"l-" + L(3) + (2**40).to_bytes(6, "little"), None)
check("nil/true/false", H + b"[\x08" + b"0TF", [None, True, False])
check("shared string link", H + b'[\x07I"\x06x\x06:\x06ET@\x06', None)
check("hash str->int", H + b'{\x06I"\x06a\x06:\x06ETi\x06', {"a": 1})
check("object @a=1", H + b"o:\x08Foo\x06:\x07@ai\x06", {"$class": "Foo", "@a": 1})
check("plain (binary) string", H + b'"\x08abc', None)
check("us-ascii string", H + b'I"\x08abc\x06:\x06EF', None)

# ---- Actors.rvdata2-like composite ----
b = B()
b.arr(3); b.nil()
for idx, name in ((1, "Ralph"), (2, "Ulrika")):
    b.obj("RPG::Actor", 9)
    b.sym("@id"); b.i(idx)
    b.sym("@name"); b.str(name)
    b.sym("@nickname"); b.str("")
    b.sym("@class_id"); b.i(idx)
    b.sym("@initial_level"); b.i(1)
    b.sym("@max_level"); b.i(99)
    b.sym("@character_name"); b.str("Actor1")
    b.sym("@description"); b.str("A \"hero\"\nwith\ttabs \u00e9\u3042 \U0001F600")
    b.sym("@features")
    b.arr(1)
    b.obj("RPG::BaseItem::Feature", 3)
    b.sym("@code"); b.i(21)
    b.sym("@data_id"); b.i(0)
    b.sym("@value"); b.flt("0.95")
doc = check("Actors-like", b.bytes())
if doc:
    r = doc["$root"]
    assert r[0] is None and r[1]["$class"] == "RPG::Actor" and r[1]["@name"] == "Ralph"
    assert r[1]["@description"] == "A \"hero\"\nwith\ttabs \u00e9\u3042 \U0001F600"
    assert r[2]["@features"][0]["@value"] == 0.95
    assert doc["$strings"] == "utf8"

# ---- Table / Color / Tone / Rect ----
tbl = struct.pack("<5i", 2, 3, 2, 1, 6) + struct.pack("<6h", 0, 1, -2, 300, -32768, 32767)
b = B(); b.arr(4)
b.user("Table", tbl)
b.user("Color", struct.pack("<4d", 255, 0.5, 0, 255))
b.user("Tone", struct.pack("<4d", -68.25, 0, 12, 0))
b.user("Rect", struct.pack("<4i", 1, 2, 30, 40))
doc = check("Table/Color/Tone/Rect", b.bytes())
if doc:
    t = doc["$root"][0]
    assert t["$user"] == "Table" and t["data"] == [0, 1, -2, 300, -32768, 32767] and (t["x"], t["y"]) == (3, 2)
    assert doc["$root"][1]["alpha"] == 255 and doc["$root"][2]["red"] == -68.25
b = B(); b.arr(1); b.user("Table", b"\x01\x02\x03")        # malformed table -> raw base64
check("Table fallback (base64)", b.bytes())
b = B(); b.arr(1); b.user("Mystery", b"\x00\xff")
check("unknown user type", b.bytes())

# ---- hashes with non-string keys, symbols, floats, default value, plain-string files ----
b = B(); b.hsh(3)
b.i(1); b.str("one")
b.sym("key"); b.flt("1"); 
b.str("s"); b.arr(0)
check("hash mixed keys", b.bytes())
b = B(); b.arr(3); b.flt("1"); b.flt("2.50"); b.flt("1.0")
d = check("float texts", b.bytes())
if d: assert d["$root"][0] == 1.0 and d["$root"][1] == 2.5
b = B(); b.arr(2); b.flt("inf"); b.flt("1e-05")
check("float special", b.bytes())
b = B(); b.arr(2); b.str("plain1", enc=None); b.str("plain2", enc=None)
d = check("plain-string file", b.bytes(), ["plain1", "plain2"])
if d: assert d["$strings"] == "plain"
b = B(); b.arr(2); b.str(b"\x82\xa0 sjis", enc=None); b.str("ok")
check("non-utf8 bytes", b.bytes())
b = B(); b.arr(3); b.str("same"); b.link(1); b.link(0)
check("links to string and array", b.bytes())
# shared object referenced later, and a $ref survives list edits that keep order
b = B(); b.arr(2)
b.obj("Foo", 1); b.sym("@s"); idx = b.str("shared")
b.obj("Bar", 1); b.sym("@s"); b.link(idx)
d = check("object sharing", b.bytes())
if d: assert d["$root"][1]["@s"] == {"$ref": d["$root"][0]["@s"]["$id"]}

# ---- several consecutive Marshal.dump documents (RPG Maker save files) ----
def doc_with_sharing(tag):
    b = B(); b.arr(3)
    b.obj("Game_System", 1); b.sym("@tag"); idx = b.str(tag)
    b.link(idx)                                  # object link, local to this document
    b.sym("note")                                # symbol table restarts per document
    return b.bytes()
two = doc_with_sharing("one") + doc_with_sharing("two")
d = check("two documents (own symbol/object tables)", two)
if d:
    assert "$roots" in d and len(d["$roots"]) == 2 and "$root" not in d
    assert d["$roots"][1][0]["@tag"]["$id"] == 2 and d["$roots"][1][1] == {"$ref": 2}
three = doc_with_sharing("a") + (H + b"i" + L(7)) + (H + b"0")
check("three documents (object, integer, nil)", three)
out, err = run("tojson", doc_with_sharing("x") + b"garbage")
if out is not None: print("FAIL garbage after a document accepted"); fails += 1
else: print("ok   garbage after a document ->", err[:60])

# ---- error handling ----
for name, js in (("bad json", b"{"), ("dangling ref", b'{"$marshal":"4.8","$root":{"$ref":5}}'),
                 ("unknown key", b'{"$marshal":"4.8","$root":{"$wat":1}}')):
    out, err = run("tomarshal", js)
    if out is not None: print("FAIL", name, "should have been rejected"); fails += 1
    else: print("ok  ", name, "->", err[:70])
out, err = run("tojson", H + b"[\x06\x7f")
if out is not None: print("FAIL unsupported type accepted"); fails += 1
else: print("ok   unsupported type ->", err[:60])
out, err = run("tojson", H + b"[\x06")
if out is not None: print("FAIL truncated accepted"); fails += 1
else: print("ok   truncated ->", err[:60])

print("ALL PASS" if not fails else f"{fails} FAILED")
sys.exit(1 if fails else 0)
