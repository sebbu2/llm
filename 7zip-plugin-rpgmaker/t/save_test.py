# Save-file codecs (.rpgsave / .rmmzsave / .rxdata .rvdata .rvdata2) against independent references.
import base64, json, os, subprocess, sys, tempfile, zlib
sys.path.insert(0, "t")
D = tempfile.mkdtemp()
def P(n): return os.path.join(D, n)
def W(n, data): open(P(n), "wb").write(data if isinstance(data, bytes) else data.encode()); return P(n)
def R(n): return open(P(n), "rb").read()
def tool(*a):
    r = subprocess.run(["t/savetool", *a], capture_output=True, text=True)
    return r
def lz(text):      # reference: literal JS transcription of lz-string
    W("lz_in", text); subprocess.run(["node", "t/lzref.js", "c", P("lz_in"), P("lz_out")], check=True); return R("lz_out")
fails = 0
def ok(cond, name):
    global fails
    print(("ok   " if cond else "FAIL ") + name)
    if not cond: fails += 1

save = {"system": {"_saveCount": 12, "switches": {"_data": [None, True, False, True]}},
        "party": {"_gold": 4200, "_actors": [1, 2]},
        "actors": {"_data": [None, {"@": "Game_Actor", "_name": "Ralph", "_hp": 311, "_note": "日本語 \"quoted\" \\ 😀\nline2", "_ratio": 1.5e-05}]},
        "empty": {"a": [], "o": {}}}
minified = json.dumps(save, separators=(",", ":"), ensure_ascii=False)

# ---------------- MV (.rpgsave): LZString base64 ----------------
mv = lz(minified)
W("mv.rpgsave", mv)
r = tool("decode", "mv", P("mv.rpgsave"), P("mv.json")); ok(r.returncode == 0, "MV decode " + r.stderr.strip())
pretty = R("mv.json").decode()
ok(json.loads(pretty) == save, "MV decoded JSON equals the original data")
ok("\n  " in pretty and pretty.count("\n") > 20 and '"a": []' in pretty, "MV JSON is indented")
r = tool("encode", "mv", P("mv.json"), P("mv2.rpgsave"), P("mv.rpgsave")); ok(R("mv2.rpgsave") == mv, "MV unchanged JSON -> identical .rpgsave bytes")
r = tool("encode", "mv", P("mv.json"), P("mv3.rpgsave")); ok(R("mv3.rpgsave") == mv, "MV re-encode without original matches the game's LZString output")
edited = json.loads(pretty); edited["party"]["_gold"] = 99999; edited["actors"]["_data"][1]["_name"] = "Rudolf ✨"
W("mv_edit.json", json.dumps(edited, indent=4, ensure_ascii=False))     # different indentation than ours
r = tool("encode", "mv", P("mv_edit.json"), P("mv_edit.rpgsave"), P("mv.rpgsave"))
ok(R("mv_edit.rpgsave") == lz(json.dumps(edited, separators=(",", ":"), ensure_ascii=False)), "MV edited JSON -> byte-identical to LZString.compressToBase64(minified)")
W("mv_bad.json", "{ not json"); r = tool("encode", "mv", P("mv_bad.json"), P("mv_bad.out"), P("mv.rpgsave"))
ok(r.returncode != 0 and "valid" in r.stderr, "MV invalid JSON rejected: " + r.stderr.strip())
W("mv_garbage", "this is not a save"); ok(tool("decode", "mv", P("mv_garbage"), P("x")).returncode != 0, "MV garbage rejected")
W("mv_nl.rpgsave", mv + b"\r\n"); ok(tool("decode", "mv", P("mv_nl.rpgsave"), P("x")).returncode == 0, "MV tolerates a trailing newline")

# ---------------- MZ (.rmmzsave): zlib, raw and base64 forms ----------------
z = zlib.compress(minified.encode(), 1)
for form, blob in (("raw zlib", z), ("base64 zlib", base64.b64encode(z))):
    W("mz.rmmzsave", blob)
    r = tool("decode", "mz", P("mz.rmmzsave"), P("mz.json")); ok(r.returncode == 0, f"MZ decode ({form}) " + r.stderr.strip())
    ok(json.loads(R("mz.json")) == save, f"MZ ({form}) decoded JSON equals the original data")
    tool("encode", "mz", P("mz.json"), P("mz2.rmmzsave"), P("mz.rmmzsave")); ok(R("mz2.rmmzsave") == blob, f"MZ ({form}) unchanged JSON -> identical bytes")
    W("mz_edit.json", json.dumps(edited, indent=2, ensure_ascii=False))
    tool("encode", "mz", P("mz_edit.json"), P("mz3.rmmzsave"), P("mz.rmmzsave")); out = R("mz3.rmmzsave")
    body = out if form == "raw zlib" else base64.b64decode(out)
    ok(zlib.decompress(body) == json.dumps(edited, separators=(",", ":"), ensure_ascii=False).encode(), f"MZ ({form}) edited JSON -> valid zlib with the new content")
    ok((out[0] == 0x78) == (form == "raw zlib"), f"MZ ({form}) container form preserved after editing")
tool("encode", "mz", P("mz.json"), P("mz_new.rmmzsave")); ok(base64.b64decode(R("mz_new.rmmzsave")) and zlib.decompress(base64.b64decode(R("mz_new.rmmzsave"))) == minified.encode(), "MZ new save defaults to base64 + zlib")
W("mz_garbage", "hello"); ok(tool("decode", "mz", P("mz_garbage"), P("x")).returncode != 0, "MZ garbage rejected")

# ---------------- RGSS saves: several Marshal documents ----------------
H = b"\x04\x08"
from marshal_build import B, L
def save_doc(name, gold):
    b = B(); b.arr(2)
    b.obj("Game_Party", 2); b.sym("@gold"); b.i(gold); b.sym("@name"); b.str(name)
    b.flt("0.25")
    return b.bytes()
raw = save_doc("Ralph", 1000) + save_doc("Ralph", 1000) + (H + b"i" + L(5))
W("s.rvdata2", raw)
r = tool("decode", "rgss", P("s.rvdata2"), P("s.json")); ok(r.returncode == 0, "RGSS save decode " + r.stderr.strip())
doc = json.loads(R("s.json")); ok("$roots" in doc and len(doc["$roots"]) == 3, "RGSS save has 3 documents in $roots")
tool("encode", "rgss", P("s.json"), P("s2.rvdata2"), P("s.rvdata2")); ok(R("s2.rvdata2") == raw, "RGSS unchanged JSON -> identical bytes")
W("s_crlf.json", R("s.json").decode().replace("\n", "\r\n")); tool("encode", "rgss", P("s_crlf.json"), P("s3.rvdata2"), P("s.rvdata2")); ok(R("s3.rvdata2") == raw, "RGSS JSON saved with CRLF line endings -> identical bytes")
doc["$roots"][0][0]["@gold"] = 777; W("s_edit.json", json.dumps(doc, indent=2))
tool("encode", "rgss", P("s_edit.json"), P("s4.rvdata2"), P("s.rvdata2"))
ok(R("s4.rvdata2") == save_doc("Ralph", 777) + save_doc("Ralph", 1000) + (H + b"i" + L(5)), "RGSS edited JSON -> only that document changes")

# ---------------- archive listing and update rules ----------------
r = tool("open", "mv", P("mv.rpgsave"), "file1", "rpgsave")
ok(r.stdout.split() == ["ITEM", "file1.rpgsave", str(len(mv)), "ITEM", "file1.json", str(len(R("mv.json")))], "MV opens as file1.rpgsave + file1.json")
r = tool("open", "mv", P("mv_garbage"), "x", "rpgsave"); ok("NOTOPEN" in r.stdout, "MV garbage does not open")
r = tool("open", "rgss", P("s.rvdata2"), "Save1", "rvdata2"); ok("Save1.rvdata2" in r.stdout and "Save1.json" in r.stdout, "RGSS opens as Save1.rvdata2 + Save1.json")
W("odd.rvdata2", H + b"e" + b"\x00")     # valid header, unsupported construct -> raw entry only
r = tool("open", "rgss", P("odd.rvdata2"), "odd", "rvdata2"); ok("odd.rvdata2" in r.stdout and "odd.json" not in r.stdout, "unsupported Marshal content lists only the raw file")
W("notmarshal", "xxxx"); ok("NOTOPEN" in tool("open", "rgss", P("notmarshal"), "a", "rvdata2").stdout, "non-Marshal file does not open as RGSS save")

# extract .json, remove everything but .json, re-add it => identical file
tool("update", "mv", P("u1"), P("mv.rpgsave"), "file1.json:keep"); ok(R("u1") == mv, "update: only the unchanged .json kept -> original save kept")
tool("update", "mv", P("u2"), P("mv.rpgsave"), "file1.rpgsave:keep", "file1.json:keep"); ok(R("u2") == mv, "update: both unchanged -> original save kept")
tool("update", "mv", P("u3"), P("mv.rpgsave"), "file1.json:new:" + P("mv.json")); ok(R("u3") == mv, "update: .json extracted and re-added unchanged -> identical save")
tool("update", "mv", P("u4"), P("mv.rpgsave"), "file1.json:new:" + P("mv_edit.json")); ok(R("u4") == R("mv_edit.rpgsave"), "update: edited .json re-added -> converted save")
tool("update", "mv", P("u5"), P("mv.rpgsave"), "file1.rpgsave:new:" + P("mv_edit.rpgsave"), "file1.json:keep"); ok(R("u5") == R("mv_edit.rpgsave"), "update: replaced save file wins")
tool("update", "mv", P("u6"), "-", "x.json:new:" + P("mv.json")); ok(R("u6") == mv, "update: new archive from .json only -> game-compatible save")
tool("update", "mv", P("u7"), P("mv.rpgsave")); ok(R("u7") == b"", "update: no entries -> empty file")
r = tool("update", "mv", P("u8"), P("mv.rpgsave"), "file1.json:new:" + P("mv_bad.json")); ok(r.returncode != 0, "update: invalid JSON fails the update")
print("SAVE TEST OK" if not fails else f"{fails} FAILED")
sys.exit(1 if fails else 0)
