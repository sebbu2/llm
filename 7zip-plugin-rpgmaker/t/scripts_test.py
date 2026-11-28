# Scripts.* conversion: per-script fallbacks, idempotent round trip, readable text.
import json, os, random, subprocess, tempfile, zlib
H = b"\x04\x08"
TOOL = os.environ.get("MJTOOL", "t/mjtool")
def L(n):
    if n == 0: return b"\x00"
    if 0 < n < 123: return bytes([n + 5])
    for i in range(1, 5):
        if n < 256 ** i: return bytes([i]) + n.to_bytes(i, "little")
def sym(s): return b":" + L(len(s)) + s.encode()
def s_(v): b = v.encode(); return b'I"' + L(len(b)) + b + L(1) + sym("E") + b"T"
def bin_(v): return b'"' + L(len(v)) + v
def run(mode, data):
    d = tempfile.mkdtemp(); a, b = os.path.join(d, "a"), os.path.join(d, "b")
    open(a, "wb").write(data)
    r = subprocess.run([TOOL, mode, a, b], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    return open(b, "rb").read()
random.seed(7)
words = "def class end if Window_Base @actor $game_party self.update super # comment".split()
big = (" ".join(random.choice(words) for _ in range(60000)) + "\n").encode()
sjis = "# テスト\nputs 1\n".encode("cp932")
rows = [(1, "Main", zlib.compress(b"puts 'hi'\n")),
        (2, "Big", zlib.compress(big, 9)),
        (3, "SJIS comment", zlib.compress(sjis)),
        (4, "Broken", b"not a zlib stream")]
data = H + b"[" + L(len(rows))
for i, t, c in rows: data += b"[" + L(3) + b"i" + L(i) + s_(t) + bin_(c)
data += b""  # (ids above are plain Fixnums)
j = run("tojson", data)
doc = json.loads(j)["$root"]
code = [r[2] for r in doc]
assert code[0] == {"$zlib": "puts 'hi'\n", "$enc": "plain"}, code[0]   # binary code string: encoding recorded
assert code[1]["$zlib"].encode() == big
assert set(code[2]) == {"$zlib64", "$enc"} and __import__("base64").b64decode(code[2]["$zlib64"]) == sjis, code[2]
assert code[3] == {"$s": "not a zlib stream", "$enc": "plain"}, code[3]   # not zlib: left as an ordinary string
back = run("tomarshal", j)
assert run("tojson", back) == j, "Scripts JSON is not stable across a round trip"
# bignum id must not disable the readable view
d2 = H + b"[" + L(1) + b"[" + L(3) + b"l+" + L(2) + (3000000000).to_bytes(4, "little") + s_("x") + bin_(zlib.compress(b"a=1\n"))
assert '"$zlib"' in run("tojson", d2).decode()
# Real VX Ace files: the compressed code string carries the UTF-8 flag -> no $enc needed, flag preserved
real_rows = [(1, "Main", zlib.compress(b"puts 'hi'\n")), (2, "Other", zlib.compress("# \u00e9\n".encode()))]
d3 = H + b"[" + L(2)
for i, t, c in real_rows: d3 += b"[" + L(3) + b"i" + L(i) + s_(t) + b'I"' + L(len(c)) + c + L(1) + sym("E") + b"T"
j3 = run("tojson", d3)
r3 = json.loads(j3)["$root"]
assert all(set(r[2]) == {"$zlib"} for r in r3), r3
assert r3[0][2]["$zlib"] == "puts 'hi'\n" and r3[1][2]["$zlib"] == "# \u00e9\n"
assert b"\x06:\x06ET" in run("tomarshal", j3), "UTF-8 flag on the code string was lost"
assert run("tojson", run("tomarshal", j3)) == j3
print("SCRIPTS TEST OK")
