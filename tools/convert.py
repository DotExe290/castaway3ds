"""Offline asset converter: original_assets (Wii, big-endian) -> romfs/ (3DS, little-endian).

Run from the project root:  python tools/convert.py
Outputs only what the vertical slice uses:
  romfs/ui/title.t3x       title sprite sheet (select/select_ENG.bin group 36 + Survivor Mode button)
  romfs/stage/area00.cmsh  + area00_NN.t3x   starting island (Stage/Area00.bin entry 0 + TPL entry 1)
  romfs/chr/chr01.cskn     + chr01_NN.t3x    player (Character/chr.bin entries 0 + 1)
  romfs/anim/*.canm        player animations from the opening scene (Scene/ENG/0000.bin Model00)
  romfs/snd/*.cdsp         opening-scene DSP-ADPCM clips (Scene/ENG/0000.bin 0000Snd.bin)
"""
import os, struct, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import wiiarc, tpl, zmb, zab

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "original_assets", "extracted", "DATA", "files")
OUT = os.path.join(ROOT, "romfs")
TMP = os.path.join(ROOT, "build", "assets")
TEX3DS = next(p for p in (os.path.join(os.environ.get("DEVKITPRO", ""), "tools", "bin", "tex3ds"),
                          "C:/devkitPro/tools/bin/tex3ds.exe", "/opt/devkitpro/tools/bin/tex3ds")
              if os.path.isfile(p) or os.path.isfile(p + ".exe"))
TEX_LIMIT = 256  # CLAUDE.md: max 256x256 for world textures

def read(rel):
    with open(os.path.join(SRC, rel), "rb") as f:
        return f.read()

def find(buf, base, want):
    """Depth-first search of nested WII containers for an entry name."""
    for name, off, size in wiiarc.parse(buf, base) or []:
        if name == want:
            return off, size
        if buf[off:off + 4] == b"WII\0":
            hit = find(buf, off, want)
            if hit:
                return hit
    return None

def tex3ds(args, out):
    subprocess.run([TEX3DS] + args + ["-o", out], check=True)

def tpl_to_t3x(buf, base, prefix):
    """Every image of a TPL -> <prefix>_NN.t3x (ETC1A4, downscaled to TEX_LIMIT, sizes stay powers of two)."""
    n = 0
    for i, (w, h, fmt, px) in enumerate(tpl.images(buf, base)):
        w, h, px = tpl.downscale(w, h, px, TEX_LIMIT)
        png = os.path.join(TMP, os.path.basename(prefix) + "_%02d.png" % i)
        tpl.write_png(png, w, h, px)
        tex3ds(["-f", "etc1a4", "-z", "auto", png], prefix + "_%02d.t3x" % i)
        n += 1
    return n

def dsp_to_cdsp(buf, off, out):
    """Nintendo DSP-ADPCM (BE header 0x60) -> 'CDSP' LE header + untouched ADPCM bytes (3DS NDSP decodes them natively).
    CDSP: magic, u32 samples, u32 nibbles, u32 rate, u16 loop, u16 pad, u32 loop_start, u32 loop_end,
          s16 coef[16], u16 pred_scale, s16 hist1, s16 hist2, u16 pad, then data."""
    samples, nibbles, rate = struct.unpack_from(">III", buf, off)
    loop, fmt = struct.unpack_from(">HH", buf, off + 12)
    assert fmt == 0, "not ADPCM"
    lstart, lend = struct.unpack_from(">II", buf, off + 16)
    coef = struct.unpack_from(">16h", buf, off + 0x1c)
    ps, h1, h2 = struct.unpack_from(">Hhh", buf, off + 0x3e)
    data = buf[off + 0x60: off + 0x60 + (nibbles + 1) // 2]
    with open(out, "wb") as f:
        f.write(b"CDSP" + struct.pack("<IIIHHII16hHhhH", samples, nibbles, rate, loop, 0, lstart, lend, *coef, ps, h1, h2, 0) + data)

def title_sheet():
    """Title art from select_ENG.bin: group 36 = TIT_C_KONAMI, TIT_LOGO, TIT_LIGHT; groups 0/1 = Survivor Mode off/on."""
    d = read("select/select_ENG.bin")
    groups = wiiarc.parse(d, wiiarc.parse(d)[0][1])
    def images(gi):
        sub = wiiarc.parse(d, groups[gi][1])
        return [img for _, to, _ in wiiarc.parse(d, sub[0][1]) for img in tpl.images(d, to)]
    plain = lambda img: (img[0], img[1], img[3])
    konami, logo, light = images(36)
    sprites = [
        ("light", tpl.resize(light[0], light[1], light[3], 400, 225)),   # top screen 400 wide (16:9 source)
        ("logo", tpl.resize(logo[0], logo[1], logo[3], 320, 83)),       # half size keeps aspect
        ("konami", tpl.resize(konami[0], konami[1], konami[3], 176, 24)),
        ("survivor_off", plain(images(0)[0])),
        ("survivor_on", plain(images(1)[0])),
    ]
    t3s = os.path.join(TMP, "title.t3s")
    with open(t3s, "w") as f:
        f.write("--atlas -f rgba8888 -z auto\n")
        for name, (w, h, px) in sprites:
            p = os.path.join(TMP, "title_%s.png" % name)
            tpl.write_png(p, w, h, px)
            f.write(os.path.basename(p) + "\n")  # tex3ds resolves relative to the .t3s
    tex3ds(["-i", t3s], os.path.join(OUT, "ui", "title.t3x"))
    return [s[0] for s in sprites]

def main():
    for sub in ("ui", "stage", "chr", "anim", "snd"):
        os.makedirs(os.path.join(OUT, sub), exist_ok=True)
    os.makedirs(TMP, exist_ok=True)

    print("title sprites:", title_sheet())

    a = read("Stage/Area00.bin"); e = wiiarc.parse(a)
    nv, nb, tex = zmb.convert(a[e[0][1]:e[0][1] + e[0][2]], os.path.join(OUT, "stage", "area00.cmsh"))
    nt = tpl_to_t3x(a, e[1][1], os.path.join(OUT, "stage", "area00"))
    print("area00: %d tris, %d batches, %d textures" % (nv // 3, nb, nt))
    # entry 2 = stage layout (stage init FUN_80036014 -> FUN_80066b94): COL_base ground + CHR_/OBJSET_/LIGS markers
    layout = a[e[2][1]:e[2][1] + e[2][2]]
    cv, _, _ = zmb.convert(layout, os.path.join(OUT, "stage", "area00_col.cmsh"), only_node="COL_base01")
    lz = zmb.Zmb(layout)
    world = lz.world_matrices()
    chr0 = world[lz.node_index["CHR_00"]]
    # 'CSPN': f32 x, y, z, yaw. Yaw of the marker's +Z axis (column 2 of its rotation).
    import math
    with open(os.path.join(OUT, "stage", "area00_spawn.bin"), "wb") as f:
        f.write(b"CSPN" + struct.pack("<4f", chr0[0][3], chr0[1][3], chr0[2][3], math.atan2(chr0[0][2], chr0[2][2])))
    print("area00 collision: %d tris; CHR_00 spawn %s" % (cv // 3, [round(chr0[r][3], 1) for r in range(3)]))
    w, h, _, px = next(tpl.images(read("Game2D/area00.tpl")))
    w, h, px = tpl.resize(w, h, px, 240, 240)  # bottom screen is 240 tall
    tpl.write_png(os.path.join(TMP, "minimap.png"), w, h, px)
    with open(os.path.join(TMP, "minimap.t3s"), "w") as f:
        f.write("--atlas -f rgba8888 -z auto\nminimap.png\n")
    tex3ds(["-i", os.path.join(TMP, "minimap.t3s")], os.path.join(OUT, "ui", "minimap.t3x"))

    c = read("Character/chr.bin"); e = wiiarc.parse(c)
    print("chr01 verts/tris/bones:", zmb.convert_skinned(c[e[0][1]:e[0][1] + e[0][2]], os.path.join(OUT, "chr", "chr01.cskn")),
          "textures:", tpl_to_t3x(c, e[1][1], os.path.join(OUT, "chr", "chr01")))

    s = read("Scene/ENG/0000.bin")
    m00 = find(s, 0, "0000Model00.bin")
    for name, off, size in wiiarc.parse(s, m00[0]):
        base = name.rsplit(".", 1)[0] if "." in name else name
        zab.convert(s[off:off + size], os.path.join(OUT, "anim", base + ".canm"))
    snd = find(s, 0, "0000Snd.bin")
    for name, off, size in wiiarc.parse(s, snd[0]):
        dsp_to_cdsp(s, off, os.path.join(OUT, "snd", name.split(".")[0] + ".cdsp"))
    print("anims:", len(os.listdir(os.path.join(OUT, "anim"))), "sounds:", len(os.listdir(os.path.join(OUT, "snd"))))

if __name__ == "__main__":
    main()
