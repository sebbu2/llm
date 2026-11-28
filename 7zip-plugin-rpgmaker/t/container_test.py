import subprocess, sys, zlib
sys.path.insert(0,'t')
from ref import pack3, unpack3
H=b"\x04\x08"
def L(n):
    if n==0: return b"\x00"
    if 0<n<123: return bytes([n+5])
    if 123<=n<256: return b"\x01"+bytes([n])
    if n<65536: return b"\x02"+n.to_bytes(2,"little")
    return b"\x03"+n.to_bytes(3,"little")
def sym(s): return b":"+L(len(s))+s.encode()
def s_(v): return b'I"'+L(len(v.encode()))+v.encode()+L(1)+sym("E")+b"T"
def bin_(v): return b'"'+L(len(v))+v
actor=b"o"+sym("RPG::Actor")+L(3)+sym("@id")+b"i"+L(1)+sym("@name")+s_("Ralph")+b";\x01"[:0]+sym("@x")+b"i\xfc\x00\x00\x00\x80"  # @x = -2**31
actors=H+b"["+L(2)+b"0"+actor
# Scripts.rvdata2: [[id, title, zlib(code)], ...]
rows=[(1,"Main","puts 'hi'\n"),(2,"Ünïcode","# コメント\nx = 1\n")]
scripts=H+b"["+L(len(rows))
for i,t,c in rows:
    scripts+=b"["+L(3)+b"i"+L(i)+s_(t)+bin_(zlib.compress(c.encode()))
files=[("Data\\Actors.rvdata2",actors),("Data\\Scripts.rvdata2",scripts),("Graphics\\Pictures\\Hero.png",bytes(range(200)))]
open("t/c3.rgss3a","wb").write(pack3(files))
r=subprocess.run(["t/ctest","t/c3.rgss3a","t/c3_out.rgss3a"],capture_output=True,text=True)
print(r.stdout, r.stderr)
o=r.stdout
for needle in ["LIST Data/Actors.rvdata2 ","LIST Data/Actors.json ","LIST Data/Scripts.rvdata2 ","LIST Data/Scripts.json ",
               "LIST Graphics/Pictures/Hero.png ","EDIT ok=1 pairs=3 rawHasRudolf=1 rawHasRalph=0 altHasRudolf=1",
               "BADJSON accepted=0 unchanged=1","PLAINJSON ok=1 asPlain=1 noMarshalTwin=1",
               "SCRIPTS json has code text=1 zlibKey=1","SCRIPTS edit ok=1 nowBye=1 noHi=1",
               "OWNING Data/Actors.rvdata2","RETAIN pairs=1"]:
    assert needle in o, "missing: "+needle
assert "LIST Graphics/Pictures/Hero.png.json" not in o
out=dict(unpack3(open("t/c3_out.rgss3a","rb").read()))
assert list(out)==["Data/Actors.rvdata2"], list(out)
assert b"Rudolf" in out["Data/Actors.rvdata2"]
print("CONTAINER TEST OK")
