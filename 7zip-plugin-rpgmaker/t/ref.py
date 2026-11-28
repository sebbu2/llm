# Independent reference implementation of RGSS1/2/3 (written from the format spec)
import struct, sys
M=0xFFFFFFFF
def pack1(files):
    out=bytearray(b"RGSSAD\0\1"); key=0xDEADCAFE
    def adv(k): return (k*7+3)&M
    for name,data in files:
        nb=name.encode()
        out+=struct.pack("<I",len(nb)^key); key=adv(key)
        for c in nb: out.append(c^(key&0xFF)); key=adv(key)
        out+=struct.pack("<I",len(data)^key); key=adv(key)
        dk=key; buf=bytearray(data)
        for i in range(0,len(buf),4):
            for j in range(min(4,len(buf)-i)): buf[i+j]^=(dk>>(8*j))&0xFF
            dk=adv(dk)
        out+=buf
    return bytes(out)
def unpack1(b):
    assert b[:8]==b"RGSSAD\0\1"; pos=8; key=0xDEADCAFE; res=[]
    adv=lambda k:(k*7+3)&M
    while pos<len(b):
        n=struct.unpack_from("<I",b,pos)[0]^key; key=adv(key); pos+=4
        nm=bytearray()
        for i in range(n): nm.append(b[pos+i]^(key&0xFF)); key=adv(key)
        pos+=n
        sz=struct.unpack_from("<I",b,pos)[0]^key; key=adv(key); pos+=4
        dk=key; d=bytearray(b[pos:pos+sz]); pos+=sz
        for i in range(0,sz,4):
            for j in range(min(4,sz-i)): d[i+j]^=(dk>>(8*j))&0xFF
            dk=adv(dk)
        res.append((nm.decode(),bytes(d)))
    return res
def pack3(files,rawkey=0x1badc0de):
    key=(rawkey*9+3)&M
    table=bytearray(); datas=bytearray()
    tbl=12+sum(16+len(n.encode()) for n,_ in files)+4
    off=tbl
    for idx,(name,data) in enumerate(files):
        nb=name.encode(); ek=(0xA5A50000+idx*77+13)&M
        buf=bytearray(data); dk=ek
        for i in range(0,len(buf),4):
            for j in range(min(4,len(buf)-i)): buf[i+j]^=(dk>>(8*j))&0xFF
            dk=(dk*7+3)&M
        table+=struct.pack("<IIII",off^key,len(data)^key,ek^key,len(nb)^key)
        table+=bytes(c^((key>>(8*(i%4)))&0xFF) for i,c in enumerate(nb))
        datas+=buf; off+=len(data)
    table+=struct.pack("<I",0^key)
    return b"RGSSAD\0\3"+struct.pack("<I",rawkey)+bytes(table)+bytes(datas)
def unpack3(b):
    assert b[:8]==b"RGSSAD\0\3"
    key=(struct.unpack_from("<I",b,8)[0]*9+3)&M; pos=12; res=[]
    while True:
        off=struct.unpack_from("<I",b,pos)[0]^key
        if off==0: break
        sz,ek,n=[x^key for x in struct.unpack_from("<III",b,pos+4)]; pos+=16
        nm=bytes(c^((key>>(8*(i%4)))&0xFF) for i,c in enumerate(b[pos:pos+n])); pos+=n
        d=bytearray(b[off:off+sz]); dk=ek
        for i in range(0,sz,4):
            for j in range(min(4,sz-i)): d[i+j]^=(dk>>(8*j))&0xFF
            dk=(dk*7+3)&M
        res.append((nm.decode(),bytes(d)))
    return res
FILES=[("Data\\Scripts.rvdata2",b"\x04\x08[\x00"),
       ("Graphics\\Pictures\\Hero.png",bytes(range(256))*3+b"xyz"),
       ("Data\\Map001.rvdata2",b""),
       ("Audio\\BGM\\テスト.ogg".replace("テスト","Theme"),b"OggS"+b"\x01"*7)]
if __name__=="__main__":
    open("t/a1.rgssad","wb").write(pack1(FILES))
    open("t/a2.rgss2a","wb").write(pack1(FILES))
    open("t/a3.rgss3a","wb").write(pack3(FILES))
    assert unpack1(pack1(FILES))==FILES and unpack3(pack3(FILES))==FILES
    print("reference self-check ok")
