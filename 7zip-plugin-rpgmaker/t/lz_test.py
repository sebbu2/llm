# C++ LZString port vs. a literal JS transcription (and the external lz-string vectors), both directions.
import os, random, subprocess, tempfile
random.seed(11)
CPP = ["t/lztool"]; JS = ["node", "t/lzref.js"]
def run_mode(cmd, mode, data):
    d = tempfile.mkdtemp(); p, q = os.path.join(d, "in"), os.path.join(d, "out")
    open(p, "wb").write(data)
    r = subprocess.run(cmd + [mode, p, q], capture_output=True)
    return open(q, "rb").read() if r.returncode == 0 else None
# external vectors (from the lz-string R port documentation)
assert run_mode(CPP, "c", b"The quick brown fox jumps over the lazy dog!") == b"CoCwpgBAjgrglgYwNYQEYCcD2B3AdhAM0wA8IArGAWwAcBnCTANzHQgBdwIAbAQwC8AnhAAmmAOYBCIA"
assert run_mode(CPP, "d", b"N4IgdghgtgpiBcBtEApA9gCzAAgCJrgF0AaECAcziQGYAGEkGKCASwBsFkArTMAOgAmBAAIwAHtAAObGHwDGaKCEIBfIA===") == b'{"name":["John Doe"],"age":[30],"email":["john.doe@example.com"]}'
alphabets = ["ab", "abc ", "{}[]\":,0123456789", "".join(chr(i) for i in range(32, 127)), "éüñ日本語😀\u00ff\u0100", "\x00\x01\u2028"]
cases = [b"", b"a", b"aa", b"ab" * 500, b"a" * 5000, os.urandom(0)]
for alpha in alphabets:
    for n in (1, 2, 3, 10, 100, 1000, 20000):
        cases.append("".join(random.choice(alpha) for _ in range(n)).encode("utf-8", "surrogatepass"))
import json
cases.append(json.dumps({"party": [{"name": "Ralph", "hp": i, "skills": list(range(i % 7))} for i in range(400)], "s": {"switches": [bool(i % 3) for i in range(3000)]}}, separators=(",", ":")).encode())
bad = 0
for k, data in enumerate(cases):
    c1 = run_mode(CPP, "c", data)
    c2 = run_mode(JS, "c", data)
    if data == b"": continue   # JS decompress of "" is null by design
    ok = c1 == c2 and run_mode(CPP, "d", c1) == data and run_mode(JS, "d", c1) == data and run_mode(CPP, "d", c2) == data
    if not ok: bad += 1; print("FAIL case", k, len(data), c1[:40] if c1 else None, c2[:40] if c2 else None)
print("LZSTRING TEST OK" if not bad else f"{bad} FAILED", f"({len(cases)} cases)")
raise SystemExit(1 if bad else 0)
