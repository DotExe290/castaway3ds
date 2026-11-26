"""ZMB model -> little-endian 3DS mesh, following CzanModel::Bind (Wii main.dol 0x801c4b7c).

ZMB (big-endian, offsets relative to file start):
  +0x18 texture-name section {u32 count, f32 ver, u32 ptr} -> count x 32-byte names
  +0x1c material section     {count, ver, ptr}  stride 0x50 if ver >= 3.0 else 0x38   (r2-0x4194 = 3.0)
  +0x20 node section         {count, ver, ptr}  stride 0xA0
Material: +0 RGBA diffuse, +4 RGBA ambient, +0x10 u8 texture count, +0x17 u8 "no rescale" flag,
          +0x18 ptr -> u32 texture indices.  Colours are scaled by 255/149 when +0x17 == 0 (r2-0x4190/-0x418c).
Node: +0 name[32], +0x2c type, +0x30 3x4 matrix (rows of 4 floats), +0x9a s16 mesh count, +0x9c ptr meshes (stride 0x40).
Mesh: +0 material, +4 s16 extended-group flag (group stride 0x20 else 0x14), +0xa s16 group count,
      +0xc/+0x24 positions (12 B each when node ver >= 2.0, else 16 B; r2-0x4184 = 2.0),
      +0x14/+0x2c normals, +0x18/+0x30 UVs (2 x f32), +0x1c/+0x34 colours (RGBA8), +0x20 groups.
Group: +2 u16 vertex count, +4/+8/+0xc/+0x10 ptrs to u32 indices (pos, normal, colour, uv).
Every group is drawn with GXBegin(0x98) = GX_TRIANGLESTRIP (call sites 0x801c898c, 0x801c9058, ...).
"""
import struct

OUT_MAGIC = b"CMSH"
VERT = struct.Struct("<3f2f3f4B")  # 36 bytes: pos, uv, normal, rgba

class Zmb:
    def __init__(self, z):
        self.z = z
        u32 = lambda o: struct.unpack_from(">I", z, o)[0]
        f32 = lambda o: struct.unpack_from(">f", z, o)[0]
        self.u32, self.f32 = u32, f32
        ts = u32(0x18)
        self.textures = [z[u32(ts + 8) + i * 32: u32(ts + 8) + i * 32 + 32].split(b"\0")[0].decode("ascii", "replace")
                         for i in range(u32(ts))] if ts else []
        ms = u32(0x1c)
        mstride = 0x50 if f32(ms + 4) >= 3.0 else 0x38
        self.materials = []
        for i in range(u32(ms)):
            b = u32(ms + 8) + i * mstride
            dif, amb = list(z[b:b + 4]), list(z[b + 4:b + 8])
            if z[b + 0x17]:
                dif, amb = [255] * 4, [255] * 4
            else:
                dif = [int(255.0 * c / 149.0) & 0xff for c in dif[:3]] + [255]
                amb = [int(255.0 * c / 149.0) & 0xff for c in amb[:3]] + [255]
            tex = u32(u32(b + 0x18)) if z[b + 0x10] else 0xffffffff
            self.materials.append((tex, bytes(dif), bytes(amb)))
        ns = u32(0x20)
        self.node_ver = f32(ns + 4)
        self.nodes = [u32(ns + 8) + i * 0xa0 for i in range(u32(ns))]

    def node_name(self, nb):
        return self.z[nb:nb + 32].split(b"\0")[0].decode("shift_jis", "replace")

    def triangles(self):
        """Yield (material, [v0, v1, v2]) with v = (pos, uv, normal, rgba), node matrix applied."""
        z, u32, f32 = self.z, self.u32, self.f32
        pstride = 12 if self.node_ver >= 2.0 else 16
        for nb in self.nodes:
            m = [f32(nb + 0x30 + i * 4) for i in range(12)]
            xf = lambda p: tuple(m[r * 4] * p[0] + m[r * 4 + 1] * p[1] + m[r * 4 + 2] * p[2] + m[r * 4 + 3] for r in range(3))
            mp = u32(nb + 0x9c)
            for k in range(struct.unpack_from(">h", z, nb + 0x9a)[0]):
                mb = mp + k * 0x40
                mat = u32(mb)
                gstride = 0x20 if struct.unpack_from(">h", z, mb + 4)[0] else 0x14
                pos, nrm, uv, col = u32(mb + 0x24), u32(mb + 0x2c), u32(mb + 0x30), u32(mb + 0x34)
                ncol = u32(mb + 0x1c)
                for g in range(struct.unpack_from(">h", z, mb + 0xa)[0]):
                    gb = u32(mb + 0x20) + g * gstride
                    n = struct.unpack_from(">H", z, gb + 2)[0]
                    ip, inn, icol, iuv = (u32(gb + o) for o in (4, 8, 0xc, 0x10))
                    strip = []
                    for i in range(n):
                        pi = u32(ip + i * 4)
                        p = xf(struct.unpack_from(">3f", z, pos + pi * pstride))
                        nn = struct.unpack_from(">3f", z, nrm + u32(inn + i * 4) * 12) if inn else (0.0, 1.0, 0.0)
                        t = struct.unpack_from(">2f", z, uv + u32(iuv + i * 4) * 8) if iuv else (0.0, 0.0)
                        c = z[col + u32(icol + i * 4) * 4: col + u32(icol + i * 4) * 4 + 4] if icol else b"\xff\xff\xff\xff"
                        strip.append((p, t, nn, c))
                    for i in range(n - 2):  # GX strip winding alternates
                        a, b, c = (strip[i], strip[i + 1], strip[i + 2]) if i % 2 == 0 else (strip[i + 1], strip[i], strip[i + 2])
                        if a[0] != b[0] and b[0] != c[0] and a[0] != c[0]:
                            yield mat, (a, b, c)

def convert(zbytes, out_path, obj_path=None):
    zm = Zmb(zbytes)
    by_mat = {}
    for mat, tri in zm.triangles():
        by_mat.setdefault(mat, []).extend(tri)
    verts, batches = bytearray(), []
    for mat in sorted(by_mat):  # material batching (CLAUDE.md framerate rule)
        tex, dif, amb = zm.materials[mat]
        first = len(verts) // VERT.size
        for p, t, n, c in by_mat[mat]:
            verts += VERT.pack(*p, *t, *n, *c)
        batches.append(struct.pack("<III4s4s", tex, first, len(by_mat[mat]), dif, amb))
    with open(out_path, "wb") as f:
        f.write(OUT_MAGIC + struct.pack("<III", 1, len(zm.textures), len(batches)))
        for name in zm.textures:
            f.write(name.encode("ascii", "replace")[:31].ljust(32, b"\0"))
        f.write(b"".join(batches))
        f.write(verts)
    if obj_path:
        with open(obj_path, "w") as f:
            vi = 1
            for mat in sorted(by_mat):
                f.write("g mat%d\n" % mat)
                tris = by_mat[mat]
                for p, t, n, c in tris:
                    f.write("v %f %f %f\nvt %f %f\n" % (*p, t[0], 1 - t[1]))
                for i in range(0, len(tris), 3):
                    f.write("f %d/%d %d/%d %d/%d\n" % (vi, vi, vi + 1, vi + 1, vi + 2, vi + 2))
                    vi += 3
    return len(verts) // VERT.size, len(batches), zm.textures
