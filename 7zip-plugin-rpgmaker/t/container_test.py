import subprocess, sys
sys.path.insert(0,'t')
from ref import pack3, unpack3
H=b"\x04\x08"
def L(n):
    if n==0: return b"\x00"
    if 0<n<123: return bytes([n+5])
    raise ValueError
def sym(s): return b":"+L(len(s))+s.encode()
def s_(v): return b'I"'+L(len(v))+v.encode()+L(1)+sym("E")+b"T"
actor=b"o"+sym("RPG::Actor")+L(2)+sym("@id")+b"i"+L(1)+sym("@name")+s_("Ralph")
actors=H+b"["+L(2)+b"0"+actor
files=[("Data\\Actors.rvdata2",actors),("Graphics\\Pictures\\Hero.png",bytes(range(200)))]
open("t/c3.rgss3a","wb").write(pack3(files))
r=subprocess.run(["t/ctest","t/c3.rgss3a","t/c3_out.rgss3a"],capture_output=True,text=True)
print(r.stdout)
assert "LIST raw/Data/Actors.rvdata2 " in r.stdout
assert "LIST decrypted/Data/Actors.rvdata2.json " in r.stdout
assert "LIST decrypted/Graphics/Pictures/Hero.png " in r.stdout
assert "EDIT ok=1 pairs=2" in r.stdout and "RAW has Rudolf=1 Ralph=0" in r.stdout
assert "BADJSON accepted=0" in r.stdout
out=dict(unpack3(open("t/c3_out.rgss3a","rb").read()))
assert b"Rudolf" in out["Data/Actors.rvdata2"] and out["Graphics/Pictures/Hero.png"]==bytes(range(200))
print("CONTAINER TEST OK")
