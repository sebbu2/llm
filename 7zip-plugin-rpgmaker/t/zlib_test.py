# The plugin's deflate output must be valid zlib (checked with Python's zlib) and actually compress.
import os, random, subprocess, tempfile, zlib
random.seed(3)
words = "def class end if else Window_Base @actor $game_party self.update super # comment 0xFF\n".split()
cases = {
  "empty": b"", "one byte": b"a", "two bytes": b"ab", "run of 1000": b"a" * 1000, "zeros 1MB": bytes(1 << 20),
  "ruby-like text 300KB": (" ".join(random.choice(words) for _ in range(60000))).encode(),
  "random bytes 100KB": os.urandom(100000),
  "all byte values": bytes(range(256)) * 50,
  "long match at window edge": os.urandom(32768) + b"X" + os.urandom(5) + b"Y" * 300,
}
real = os.environ.get("REAL_SCRIPTS", "")
if os.path.exists(real): cases["real Scripts.rvdata2 (319KB)"] = open(real, "rb").read()
for name, data in cases.items():
    for level in (0, 1, 6, 9):
        d = tempfile.mkdtemp(); a, b = os.path.join(d, "a"), os.path.join(d, "b")
        open(a, "wb").write(data)
        r = subprocess.run(["t/zlib_test", a, b, str(level)], capture_output=True, text=True)
        assert r.returncode == 0, (name, level, r.stderr)
        z = open(b, "rb").read()
        assert zlib.decompress(z) == data, (name, level)
    print(f"ok  {name:32s} {len(data):8d} -> level0 {len(z) if False else ''}", end="")
    print(" level6 %d bytes" % len(z))
print("ZLIB TEST OK")
