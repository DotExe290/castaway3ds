"""ZMB model -> little-endian 3DS meshes, following CzanModel::Bind (Wii main.dol 0x801c4b7c).

ZMB (big-endian, offsets relative to file start):
  +0x18 texture-name section {u32 count, f32 ver, u32 ptr} -> count x 32-byte names
  +0x1c material section     {count, ver, ptr}  stride 0x50 if ver >= 3.0 else 0x38   (r2-0x4194 = 3.0)
  +0x20 node section         {count, ver, ptr}  stride 0xA0
Material: +0 RGBA diffuse, +4 RGBA ambient, +0x10 u8 second colour channel, +0x17 u8 "no rescale" flag,
          +0x18 ptr -> u32 texture-frame list (runtime frame index, starts at 0).  Colours are scaled by 255/149 when +0x17 == 0 (r2-0x4190/-0x418c).
Node: +0 name[32], +0x2c type (1 static, 2 skinned), +0x30 three 16-B rotation columns, +0x60 translation,
      +0x94 s32 parent, +0x9a s16 mesh count, +0x9c ptr meshes (stride 0x40).
Mesh: +0 material, +4 s16 extended-group flag (group stride 0x20 else 0x14), +0xa s16 group count,
      +0xc/+0x24 positions (12 B each when node ver >= 2.0, else 16 B; r2-0x4184 = 2.0),
      +0x10/+0x28 per-position weight groups {u32 count, ptr -> 0x40-B entries: bone name, f32 weight at +0x3c},
      +0x14/+0x2c normals, +0x18/+0x30 UVs (2 x f32), +0x1c/+0x34 colours (RGBA8), +0x20 groups.
Group: +2 u16 vertex count, +4/+8/+0xc/+0x10 ptrs to u32 indices (pos, normal, colour, uv).
Every group is drawn with GXBegin(0x98) = GX_TRIANGLESTRIP (call sites 0x801c898c, 0x801c9058, ...).
"""
import struct

OUT_MAGIC = b"CMSH"
VERT = struct.Struct("<3f2f3f4B")  # 36 bytes: pos, uv, normal, rgba
SKIN_MAGIC = b"CSKN"
SUB_MATERIAL_BASE = 1000  # second-pass batches sort after their base material
NO_MATERIAL = (0xffffffff, bytes([255] * 4), bytes([255, 255, 255, 0]))  # collision models have no material section
SKIN_MAX_FRAMES = 32  # per-batch texture-frame table after the indices: {u32 channel, u32 n, u32 frames[32], u32 key_ticks[32]}
SKIN_VERT = struct.Struct("<3f3f2f4B4B4f")  # 56 bytes: pos, normal, uv, rgba, 4 bone indices, 4 weights

def mat_mul(a, b):
    return [[sum(a[r][k] * b[k][c] for k in range(3)) + (a[r][3] if c == 3 else 0.0) for c in range(4)] for r in range(3)]

def xform(m, p):
    return tuple(m[r][0] * p[0] + m[r][1] * p[1] + m[r][2] * p[2] + m[r][3] for r in range(3))

def rotate(m, n):
    return tuple(m[r][0] * n[0] + m[r][1] * n[1] + m[r][2] * n[2] for r in range(3))

class Zmb:
    def __init__(self, z):
        self.z = z
        u32 = lambda o: struct.unpack_from(">I", z, o)[0]
        f32 = lambda o: struct.unpack_from(">f", z, o)[0]
        self.u32, self.f32 = u32, f32
        ts = u32(0x18)
        self.textures = [z[u32(ts + 8) + i * 32: u32(ts + 8) + i * 32 + 32].split(b"\0")[0].decode("ascii", "replace")
                         for i in range(u32(ts))] if ts else []
        ms = u32(0x1c)  # 0 for collision models; Bind skips the section then
        mstride = 0x50 if ms and f32(ms + 4) >= 3.0 else 0x38
        self.materials, self.sub_materials, self.mat_anim = [], {}, {}
        for i in range(u32(ms) if ms else 0):
            b = u32(ms + 8) + i * mstride
            dif, amb = list(z[b:b + 4]), list(z[b + 4:b + 8])
            if z[b + 0x17]:
                dif, amb = [255] * 4, [255] * 4
            else:
                dif = [int(255.0 * c / 149.0) & 0xff for c in dif[:3]] + [255]
                amb = [int(255.0 * c / 149.0) & 0xff for c in amb[:3]] + [255]
            tex = u32(u32(b + 0x18)) if u32(b + 0x18) else 0xffffffff  # frame 0 of the texture list (draw FUN_801c7e58)
            # alpha test, FUN_801f462c: blend mode +0x12 (low 7 bits) != 0 on a material without a sub-material ->
            # GX_SetAlphaCompare(GREATER, 0xa0) (bit 7 set -> GREATER 0); otherwise ALWAYS. Stored in amb[3] as the
            # "alpha > ref" threshold the renderer applies (ambient alpha is otherwise unused).
            mode = z[b + 0x12]
            ref = 0xa0 if (mode & 0x7f) and not u32(b + 0x2c) and not (mode & 0x80) else 0
            # blend mode 1 = additive (GX_SetBlendMode(BLEND, SRCALPHA, ONE), no Z update): flagged in amb[3] bit 0
            amb = amb[:3] + [ref | (1 if (mode & 0x7f) == 1 else 0)]
            self.materials.append((tex, bytes(dif), bytes(amb)))
            self.mat_anim[i] = self._frames(b)
            # Sub-material (+0x2a count, +0x2c ptr): FUN_801c7e58 redraws the mesh with it and UV set 2 (group +0x14)
            # unless its +0x13 flag is set (other paths FUN_801ceab4/FUN_801cef9c, not ported). Faces use it for eyes/mouth.
            sp = u32(b + 0x2c)
            if struct.unpack_from(">h", z, b + 0x2a)[0] and sp and z[sp + 0x13] == 0 and u32(sp + 0x18):
                self.sub_materials[i] = (u32(u32(sp + 0x18)), bytes(dif), bytes(amb[:3] + [0]))  # sub pass: ALWAYS
                self.mat_anim[SUB_MATERIAL_BASE + i] = self._frames(sp)
        ns = u32(0x20)
        self.node_ver = f32(ns + 4)
        self.nodes = [u32(ns + 8) + i * 0xa0 for i in range(u32(ns))]
        self.node_index = {self.node_name(nb): i for i, nb in enumerate(self.nodes)}

    def _frames(self, m):
        """(expression channel, texture-frame list, key ticks): +0x15 channel (1 eyes, 2 mouth; FUN_801d1a04 matches
        channel+1), +0x18 frame list, +0x30/+0x34 key end ticks at 60/s (free-running animation, FUN_801ccee8)."""
        u32 = self.u32
        if not u32(m + 0x18):
            return 0, [], []
        n = max(u32(m + 0x30), 1)
        keys = [u32(u32(m + 0x34) + k * 4) for k in range(u32(m + 0x30))] if u32(m + 0x30) else []
        return self.z[m + 0x15], [u32(u32(m + 0x18) + k * 4) for k in range(n)], keys

    def material(self, mat):
        if mat - SUB_MATERIAL_BASE in self.sub_materials:  # raw out-of-range indices (e.g. 9010) stay untextured
            return self.sub_materials[mat - SUB_MATERIAL_BASE]
        return self.materials[mat] if mat < len(self.materials) else NO_MATERIAL

    def node_name(self, nb):
        return self.z[nb:nb + 32].split(b"\0")[0].decode("shift_jis", "replace")

    def local_matrix(self, nb):
        """3x4 row-major, built as Bind does: rotation columns at +0x30/+0x40/+0x50, translation at +0x60."""
        f = self.f32
        return [[f(nb + 0x30 + c * 0x10 + r * 4) for c in range(3)] + [f(nb + 0x60 + r * 4)] for r in range(3)]

    def parent(self, nb):
        return struct.unpack_from(">i", self.z, nb + 0x94)[0]

    def world_matrices(self):
        """world = parent_world * local (PSMTXConcat 0x80214278 in FUN_801ccc88)."""
        out = []
        for nb in self.nodes:
            l, p = self.local_matrix(nb), self.parent(nb)
            out.append(mat_mul(out[p], l) if p >= 0 else l)
        return out

    def corners(self):
        """Yield (node_index, material, tri); corner = (pos_index, mesh_base, pos, uv, normal, rgba), model space."""
        z, u32 = self.z, self.u32
        pstride = 12 if self.node_ver >= 2.0 else 16
        for ni, nb in enumerate(self.nodes):
            mp = u32(nb + 0x9c)
            for k in range(struct.unpack_from(">h", z, nb + 0x9a)[0]):
                mb = mp + k * 0x40
                mat = u32(mb)
                gstride = 0x20 if struct.unpack_from(">h", z, mb + 4)[0] else 0x14
                pos, nrm, uv, col = u32(mb + 0x24), u32(mb + 0x2c), u32(mb + 0x30), u32(mb + 0x34)
                for g in range(struct.unpack_from(">h", z, mb + 0xa)[0]):
                    gb = u32(mb + 0x20) + g * gstride
                    n = struct.unpack_from(">H", z, gb + 2)[0]
                    ip, inn, icol, iuv = (u32(gb + o) for o in (4, 8, 0xc, 0x10))
                    strip = []
                    for i in range(n):
                        pi = u32(ip + i * 4)
                        p = struct.unpack_from(">3f", z, pos + pi * pstride)
                        nn = struct.unpack_from(">3f", z, nrm + u32(inn + i * 4) * 12) if inn else (0.0, 1.0, 0.0)
                        t = struct.unpack_from(">2f", z, uv + u32(iuv + i * 4) * 8) if iuv else (0.0, 0.0)
                        c = z[col + u32(icol + i * 4) * 4: col + u32(icol + i * 4) * 4 + 4] if icol else b"\xff\xff\xff\xff"
                        strip.append((pi, mb, p, t, nn, c))
                    passes = [(mat, strip)]
                    if gstride == 0x20 and mat in self.sub_materials and u32(gb + 0x14):
                        iuv2 = u32(gb + 0x14)
                        passes.append((SUB_MATERIAL_BASE + mat, [v[:3] + (struct.unpack_from(">2f", z, uv + u32(iuv2 + i * 4) * 8),) + v[4:]
                                                                for i, v in enumerate(strip)]))
                    for pmat, pstrip in passes:
                        for i in range(n - 2):  # GX strip winding alternates
                            a, b, c = (pstrip[i], pstrip[i + 1], pstrip[i + 2]) if i % 2 == 0 else (pstrip[i + 1], pstrip[i], pstrip[i + 2])
                            if a[2] != b[2] and b[2] != c[2] and a[2] != c[2]:
                                yield ni, pmat, (a, b, c)

    def influences(self, mb, pi):
        """[(node_index, weight)] for one position (skinning in FUN_801c7c38; Bind resolves bone names in place)."""
        z, u32 = self.z, self.u32
        g = u32(mb + 0x28) + pi * 8
        out = []
        for e in range(u32(g)):
            eb = u32(g + 4) + e * 0x40
            name = z[eb:eb + 0x3c].split(b"\0")[0].decode("shift_jis", "replace")
            out.append((self.node_index[name], struct.unpack_from(">f", z, eb + 0x3c)[0]))
        return out

def convert(zbytes, out_path, only_node=None):
    """Static model (stage): world-space triangles batched per material.
    only_node: keep just that node's geometry (the stage layout file mixes COL_base with marker nodes).
    Layout (LE): 'CMSH', u32 ver, ntex, nbatch; tex names[32]; batches {tex, first, count, dif[4], amb[4]}; VERT[]."""
    zm = Zmb(zbytes)
    world = zm.world_matrices()
    by_mat = {}
    for ni, mat, tri in zm.corners():
        if only_node is not None and zm.node_name(zm.nodes[ni]) != only_node:
            continue
        m = world[ni]
        by_mat.setdefault(mat, []).extend((xform(m, v[2]), v[3], rotate(m, v[4]), v[5]) for v in tri)
    verts, batches = bytearray(), []
    for mat in sorted(by_mat):  # material batching (CLAUDE.md framerate rule)
        tex, dif, amb = zm.material(mat)
        first = len(verts) // VERT.size
        for p, t, n, c in by_mat[mat]:
            verts += VERT.pack(*p, *t, *n, *c)
        batches.append(struct.pack("<III4s4s", tex, first, len(by_mat[mat]), dif, amb))
    with open(out_path, "wb") as f:
        f.write(OUT_MAGIC + struct.pack("<III", 1, len(zm.textures), len(batches)))
        for name in zm.textures:
            f.write(name.encode("ascii", "replace")[:31].ljust(32, b"\0"))
        f.write(b"".join(batches) + verts)
    return len(verts) // VERT.size, len(batches), zm.textures

def convert_skinned(zbytes, out_path, switch=None, skip=()):
    """switch: {channel: key index} fixes a game-switched texture channel to one of its keys (e.g. {52: 1})."""
    """Character model for CPU skinning, as the Wii does in FUN_801c7c38.
    Layout (LE): 'CSKN', u32 ver, nbones, ntex, nbatch, nvert, nidx; bones {name[32], s32 parent, f32 local[12]};
    tex names[32]; batches {tex, first_idx, count, dif[4], amb[4]}; SKIN_VERT[]; u16 indices.
    Rigid (type 1) node geometry is written as weight-1 vertices on its own node."""
    zm = Zmb(zbytes)
    bind = zm.world_matrices()
    verts, vmap, by_mat = bytearray(), {}, {}
    for ni, mat, tri in zm.corners():
        if skip and zm.node_name(zm.nodes[ni]).startswith(tuple(skip)):
            continue  # e.g. OBJCOL_ collision hulls
        skinned = zm.u32(zm.nodes[ni] + 0x2c) == 2
        for pi, mb, p, t, n, c in tri:
            key = (ni, mb, pi, p, n, t, bytes(c))
            if key not in vmap:
                if not skinned:  # rigid geometry is node-local (drawn with the node's world matrix); bake bind pose
                    p, n = xform(bind[ni], p), rotate(bind[ni], n)
                inf = zm.influences(mb, pi) if skinned else [(ni, 1.0)]
                inf = sorted(inf, key=lambda x: -x[1])[:4]  # shortcut: top-4 influences; raise if a model needs more
                tot = sum(w for _, w in inf) or 1.0
                inf += [(0, 0.0)] * (4 - len(inf))
                vmap[key] = len(vmap)
                verts += SKIN_VERT.pack(*p, *n, *t, *c, *[b for b, _ in inf], *[w / tot for _, w in inf])
            by_mat.setdefault(mat, []).append(vmap[key])
    assert len(vmap) < 65536, "u16 index overflow"
    idx, batches, anim = bytearray(), [], bytearray()
    for mat in sorted(by_mat):
        tex, dif, amb = zm.material(mat)
        batches.append(struct.pack("<III4s4s", tex, len(idx) // 2, len(by_mat[mat]), dif, amb))
        idx += struct.pack("<%dH" % len(by_mat[mat]), *by_mat[mat])
        ch, frames, keys = zm.mat_anim.get(mat, (0, [], []))
        if ch == 0:  # channel 0 with keys = free-running texture animation (FUN_801ccee8)
            if len(keys) != len(frames) or len(frames) < 2:
                frames, keys = [], []
        elif switch and ch in switch:  # fixed state chosen by the caller: that key's texture becomes the base
            tex = frames[switch[ch]]
            batches[-1] = struct.pack("<III4s4s", tex, len(idx) // 2 - len(by_mat[mat]), len(by_mat[mat]), dif, amb)
            ch, frames, keys = 0, [], []
        elif ch not in (1, 2):
            # other channels (e.g. 52 on Aidan's bag) are switched by game code via FUN_801d1a04; until that
            # caller is ported they keep frame 0 (base texture) instead of cycling
            ch, frames, keys = 0, [], []
        frames, keys = frames[:SKIN_MAX_FRAMES], keys[:SKIN_MAX_FRAMES]
        pad = lambda v: v + [0] * (SKIN_MAX_FRAMES - len(v))
        anim += struct.pack("<II%dI%dI" % (SKIN_MAX_FRAMES, SKIN_MAX_FRAMES), ch, len(frames), *pad(frames), *pad(keys))
    with open(out_path, "wb") as f:
        f.write(SKIN_MAGIC + struct.pack("<6I", 1, len(zm.nodes), len(zm.textures), len(batches), len(vmap), len(idx) // 2))
        for nb in zm.nodes:
            f.write(zm.node_name(nb).encode("ascii", "replace")[:31].ljust(32, b"\0")
                    + struct.pack("<i12f", zm.parent(nb), *sum(zm.local_matrix(nb), [])))
        for name in zm.textures:
            f.write(name.encode("ascii", "replace")[:31].ljust(32, b"\0"))
        f.write(b"".join(batches) + verts + idx + anim)
    return len(vmap), len(idx) // 6, len(zm.nodes)
