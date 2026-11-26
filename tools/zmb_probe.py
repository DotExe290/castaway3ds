"""Walk a ZMB per Wii loader CzanModel::Bind (main.dol 0x801c4b7c). Big-endian, offsets relative to ZMB start."""
import struct, sys
sys.path.insert(0, __import__("os").path.dirname(__file__))
import wiiarc
u32=lambda b,o: struct.unpack_from(">I",b,o)[0]
s16=lambda b,o: struct.unpack_from(">h",b,o)[0]
u16=lambda b,o: struct.unpack_from(">H",b,o)[0]
f32=lambda b,o: struct.unpack_from(">f",b,o)[0]
data=open(sys.argv[1],"rb").read()
ent=wiiarc.parse(data)[int(sys.argv[2])]
z=data[ent[1]:ent[1]+ent[2]]
nodesec=u32(z,0x20); ncount=u32(z,nodesec); nver=f32(z,nodesec+4); nptr=u32(z,nodesec+8)
print("nodes",ncount,"ver",nver)
for n in range(min(ncount,int(sys.argv[3]) if len(sys.argv)>3 else 6)):
    nb=nptr+n*0xa0
    name=z[nb:nb+0x20].split(b"\0")[0].decode("shift_jis","replace")
    nm=s16(z,nb+0x9a); mp=u32(z,nb+0x9c)
    print("node",n,ascii(name),"type",u32(z,nb+0x2c),"meshes",nm, "mat0",[round(f32(z,nb+0x30+i*4),3) for i in range(12)])
    for m in range(nm):
        mb=mp+m*0x40
        hdr=[hex(u32(z,mb+i*4)) for i in range(16)]
        print("  mesh",m,hdr)
        pg=u32(z,mb+0x20); stride=0x20 if s16(z,mb+4) else 0x14
        for g in range(min(s16(z,mb+10),3)):
            gb=pg+g*stride
            print("    grp",g,[hex(u32(z,gb+i*4)) for i in range(stride//4)])
