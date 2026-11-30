# Runs the real handler classes (through CreateObject) with mock 7-Zip callbacks, for MV, MZ and RGSS saves.
import base64, json, os, subprocess, sys, tempfile, zlib
sys.path.insert(0, "t")
from marshal_build import B, L, H
D = tempfile.mkdtemp()
def P(n): return os.path.join(D, n)
def W(n, data): open(P(n), "wb").write(data if isinstance(data, bytes) else data.encode()); return P(n)
def R(n): return open(P(n), "rb").read()
def tool(*a): return subprocess.run(["t/savetool", *a], capture_output=True, text=True)
fails = 0
def ok(c, name):
    global fails
    print(("ok   " if c else "FAIL ") + name)
    if not c: fails += 1

save = {"party": {"_gold": 4200}, "actors": {"_data": [None, {"_name": "Ralph", "_note": "日本語 😀"}]}}
mini = json.dumps(save, separators=(",", ":"), ensure_ascii=False)
edited = json.loads(mini); edited["party"]["_gold"] = 1
def run_case(label, kind, ext, clsidx, saveBytes, expectEdited):
    W("save", saveBytes)
    assert tool("decode", kind, P("save"), P("json")).returncode == 0
    W("edited.json", json.dumps(edited, indent=2, ensure_ascii=False)); W("bad.json", "{ nope")
    r = subprocess.run(["t/handler_test", P("save"), P("json"), P("edited.json"), P("bad.json"), D, ext, str(clsidx)], capture_output=True, text=True)
    out = r.stdout
    ok(r.returncode == 0 and "ERROR" not in r.stderr, f"{label}: handler test ran cleanly " + r.stderr[:200].strip())
    ok(f"ITEM 0 Save1.{ext} size={len(saveBytes)}" in out and "ITEM 1 Save1.json size=" in out, f"{label}: opens as Save1.{ext} + Save1.json")
    ok("OPEN hr=0 items=2" in out and "EXTRACT hr=0 results=2" in out, f"{label}: open + extract-all report success")
    ok(R("ex0") == saveBytes, f"{label}: extracting the save entry gives the identical file")
    ok(R("ex1") == R("json"), f"{label}: extracting the .json entry gives the JSON view")
    ok(R("up_keep") == saveBytes and R("up_keepjson") == saveBytes, f"{label}: update with unchanged items keeps the file")
    ok(R("up_readd") == saveBytes, f"{label}: .json re-added unchanged -> identical file")
    ok(expectEdited(R("up_edit")), f"{label}: edited .json is converted back into a valid save")
    ok("UPD bad-json ok=0" in out, f"{label}: invalid JSON fails the update")
    ok("UPD empty ok=1 size=0" in out, f"{label}: update with no items gives an empty file")
    ok("NONAME hr=0 first=save." + ext in out, f"{label}: without an archive name the entry is called save.{ext}")
    ok("GARBAGE hr=1" in out, f"{label}: a non-save file is refused (S_FALSE)")
    ok("UPD fresh ok=1" in out and len(R("up_fresh")) > 0, f"{label}: a new archive can be created from a .json")
    return out

# MV: LZString (reference = literal JS transcription)
W("lz_in", mini); subprocess.run(["node", "t/lzref.js", "c", P("lz_in"), P("lz_out")], check=True)
mv = R("lz_out")
def mv_edit_ok(b):
    W("chk", json.dumps(edited, separators=(",", ":"), ensure_ascii=False)); subprocess.run(["node", "t/lzref.js", "c", P("chk"), P("chk_out")], check=True)
    return b == R("chk_out")
out = run_case("MV", "mv", "rpgsave", 4, mv, mv_edit_ok)
print("\n".join(l for l in out.splitlines() if l.startswith("FORMAT")))
# MZ (raw zlib form)
mz = zlib.compress(mini.encode(), 1)
run_case("MZ", "mz", "rmmzsave", 5, mz, lambda b: zlib.decompress(b) == json.dumps(edited, separators=(",", ":"), ensure_ascii=False).encode())
# RGSS (Ace save: several Marshal documents)
def doc(gold):
    b = B(); b.arr(1); b.obj("Game_Party", 1); b.sym("@gold"); b.i(gold); return b.bytes()
rg = doc(1000) + doc(2000)
def rg_edit_ok(b): return b == doc(1) + doc(2000)
edited = {"$marshal": "4.8", "$strings": "utf8", "$roots": [[{"$class": "Game_Party", "@gold": 1}], [{"$class": "Game_Party", "@gold": 2000}]]}
mini = None
def run_rgss():
    W("save", rg); assert tool("decode", "rgss", P("save"), P("json")).returncode == 0
    W("edited.json", json.dumps(edited, indent=2)); W("bad.json", "{ nope")
    r = subprocess.run(["t/handler_test", P("save"), P("json"), P("edited.json"), P("bad.json"), D, "rvdata2", "3"], capture_output=True, text=True)
    out = r.stdout
    ok(r.returncode == 0, "RGSS: handler test ran cleanly " + r.stderr[:200].strip())
    ok("ITEM 0 Save1.rvdata2" in out and "ITEM 1 Save1.json" in out, "RGSS: opens as Save1.rvdata2 + Save1.json")
    ok(R("ex0") == rg and R("ex1") == R("json"), "RGSS: extract-all gives the file and its JSON")
    ok(R("up_keep") == rg and R("up_readd") == rg, "RGSS: unchanged update / re-added .json -> identical file")
    ok(rg_edit_ok(R("up_edit")), "RGSS: edited .json converted back (only the changed document differs)")
    ok("UPD bad-json ok=0" in out and "GARBAGE hr=1" in out, "RGSS: invalid JSON and non-saves are refused")
run_rgss()
print("HANDLER TEST OK" if not fails else f"{fails} FAILED")
sys.exit(1 if fails else 0)
