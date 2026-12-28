"""Offline asset converter: original_assets (Wii, big-endian) -> romfs/ (3DS, little-endian).

Run from the project root:  python tools/convert.py
Outputs only what the vertical slice uses:
  romfs/ui/title.t3x       title sprite sheet (select/select_ENG.bin group 36 + Survivor Mode button)
  romfs/stage/area00.cmsh  + area00_NN.t3x   starting island (Stage/Area00.bin entry 0 + TPL entry 1)
  romfs/chr/chr01.cskn     + chr01_NN.t3x    player (Character/chr.bin entries 0 + 1)
  romfs/anim/*.canm        player animations from the opening scene (Scene/ENG/0000.bin Model00)
  romfs/snd/*.cdsp         opening-scene DSP-ADPCM clips (Scene/ENG/0000.bin 0000Snd.bin)
"""
import os, re, struct, subprocess, sys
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

def tpl_to_t3x(buf, base, prefix, character=False, start=0):
    """Every image of a TPL -> <prefix>_NN.t3x (ETC1A4, downscaled to TEX_LIMIT, sizes stay powers of two).
    character=True keeps CMPR (DXT1) skins lossless as RGB565 / RGBA5551 (DXT1 is 565 colour + 1-bit alpha): the
    eye/mouth decals carry painted skin that must match the face texture under them exactly, and ETC1 block
    colour shifts showed as dotted seams around the mouth and eyes."""
    n = 0
    for i, (w, h, fmt, px) in enumerate(tpl.images(buf, base)):
        w, h, px = tpl.downscale(w, h, px, TEX_LIMIT)
        # small RGB5A3 images are alpha decals (eyes, mouths): keep them lossless. No colour bleeding: their
        # transparent texels already hold the painted skin, which bilinear edges must blend towards.
        decal = fmt == 5 and w * h <= 128 * 128
        if decal:
            f = "rgba8888"
            # tex3ds writes alpha-0 texels as black, and bilinear edges then pull a dark line into the decal; alpha 1
            # keeps the painted skin colour (the renderer discards alpha <= 1, so they stay invisible)
            px = bytearray(px)
            for k in range(3, len(px), 4):
                if px[k] == 0:
                    px[k] = 1
            px = bytes(px)
        elif character and fmt == 14:
            f = "rgba5551" if any(a < 128 for a in px[3::4]) else "rgb565"
        else:
            f = "etc1a4"
        png = os.path.join(TMP, os.path.basename(prefix) + "_%02d.png" % i)
        tpl.write_png(png, w, h, px)
        tex3ds(["-f", f, "-z", "auto", png], prefix + "_%02d.t3x" % (start + i))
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

# Layout groups in select/select_ENG.bin (CAE + TPL pairs), in the order main.c expects (LAYOUT_* enum).
TITLE_GROUPS = [
    36,           # TIT_C_KONAMI, TIT_LOGO, TIT_LIGHT
    0, 2, 4, 6,   # menu items, unselected: Survivor Mode, Treasure Hunt, Mini-Games, Options
    1, 3, 5, 7,   # the same items, selected ("ON" animation)
    14, 8, 10, 20,  # Survivor Mode submenu top to bottom, unselected: Load Game, New as Aidan, New as Lucy, Back
    15, 9, 11, 21,  # the same, selected
]
TITLE_MAX_W = 1024  # tex3ds atlas limit; TIT_LIGHT (854x480) is halved to fit

def title_sheet():
    """Title + main menu from select_ENG.bin: one sprite atlas (ui/title.t3x) and the CAE keyframes (ui/title.lay).
    'CLAY' (LE): u32 nlayouts; per layout u32 nelem; per element u32 sprite, u32 priority (CAE id 12),
    u32 blend (CAE id 30), u32 nkeys, then nkeys x f32 {cx, cy, half_w, half_h, alpha} on the 640x480 canvas."""
    import cae
    d = read("select/select_ENG.bin")
    groups = wiiarc.parse(d, wiiarc.parse(d)[0][1])
    sprites, lay = [], bytearray(struct.pack("<I", len(TITLE_GROUPS)))
    for gi in TITLE_GROUPS:
        sub = wiiarc.parse(d, groups[gi][1])
        imgs = [img for _, to, _ in wiiarc.parse(d, sub[0][1]) for img in tpl.images(d, to)]
        first = len(sprites)
        for w, h, fmt, px in imgs:
            if w > TITLE_MAX_W // 2:
                w, h, px = tpl.resize(w, h, px, w // 2, h // 2)
            sprites.append((w, h, px))
        elems = [e for e in cae.parse(d, sub[1][1]) if e["keys"]]  # some submenu pieces have no keyframes (unused)
        lay += struct.pack("<I", len(elems))
        for e in elems:
            # CAE id 30 appears only on TIT_LIGHT (value 8): drawn additively over the scene behind the title
            lay += struct.pack("<IIII", first + e["tex"], int(e["keys"][0].get(12, 0)), int(e["keys"][0].get(30, 0)), len(e["keys"]))
            for k in e["keys"]:
                lay += struct.pack("<5f", k.get(8, 0), k.get(9, 0), k.get(6, 0), k.get(7, 0), k.get(24, 255))
    t3s = os.path.join(TMP, "title.t3s")
    with open(t3s, "w") as f:
        f.write("--atlas -f rgba8888 -z auto --border edge\n")
        for i, (w, h, px) in enumerate(sprites):
            png = os.path.join(TMP, "title_%02d.png" % i)
            tpl.write_png(png, w, h, px)
            f.write(os.path.basename(png) + "\n")  # tex3ds resolves relative to the .t3s
    tex3ds(["-i", t3s], os.path.join(OUT, "ui", "title.t3x"))
    with open(os.path.join(OUT, "ui", "title.lay"), "wb") as f:
        f.write(b"CLAY" + lay)
    return len(sprites)

def crop_alpha(w, h, fmt, px):
    """Trim fully transparent columns/rows; px is RGBA bytes."""
    cols = [x for x in range(w) if any(px[(y * w + x) * 4 + 3] for y in range(h))]
    rows = [y for y in range(h) if any(px[(y * w + x) * 4 + 3] for x in range(w))]
    if not cols or not rows:
        return w, h, fmt, px
    x0, x1, y0, y1 = cols[0], cols[-1] + 1, rows[0], rows[-1] + 1
    out = b"".join(bytes(px[(y * w + x0) * 4:(y * w + x1) * 4]) for y in range(y0, y1))
    assert len(out) == (x1 - x0) * (y1 - y0) * 4
    return x1 - x0, y1 - y0, fmt, out

def common_sheet():
    """ui/common.t3x: sprite 0 = beach sand (l07_sd01.tga, title scene TPL 0 image 6, select_ENG.bin), 1 = dialogue
    banner middle, 2 = top cap, 3 = bottom cap (Game2D/ENG/Cmn2D.bin group 1, p_ber_serif02/01/03), 4/5 = rounded
    bar p_t_waku_on (orange / grey). Also ui/names.txt: the speaker-name strings of the same file."""
    s = read("select/select_ENG.bin")
    scene = wiiarc.parse(s, wiiarc.parse(s)[1][1])
    water = [list(tpl.images(s, wiiarc.parse(s, scene[0][1])[0][1]))[6]]  # sand tile (kept name: first sprites)
    d = read("Game2D/ENG/Cmn2D.bin")
    groups = wiiarc.parse(d)  # Cmn2D.bin keeps its groups at the top level
    sub = wiiarc.parse(d, groups[1][1])
    tpls = [e for e in sub if d[e[1]:e[1] + 4] == b"WII\0"]
    dialog = [img for _, to, _ in wiiarc.parse(d, tpls[0][1]) if d[to:to + 4] == b"\x00\x20\xaf\x30" for img in tpl.images(d, to)][:5]
    dialog = [crop_alpha(*img) for img in dialog]  # pieces sit centred on power-of-two canvases (e.g. 1024 wide)
    t3s = os.path.join(TMP, "common.t3s")
    with open(t3s, "w") as f:
        f.write("--atlas -f rgba8888 -z auto --border edge\n")
        for i, (w, h, fmt, px) in enumerate(water + dialog):
            png = os.path.join(TMP, "common_%02d.png" % i)
            tpl.write_png(png, w, h, px)
            f.write(os.path.basename(png) + "\n")
    tex3ds(["-i", t3s], os.path.join(OUT, "ui", "common.t3x"))
    # Speaker names: string list starting "???", "---", "Aidan"... (2-byte aligned); the message window shows entry
    # speaker + 2 (FUN_800b9d94 -> FUN_80073c08(speaker + 2)); 17 entries up to "Gorilla" cover speakers 0-14
    p = d.index(b"???\0---\0")
    base, names = p, []
    while len(names) < 17:
        e = d.index(b"\0", p)
        names.append(d[p:e].decode("latin-1"))
        p = e + 1
        p += (p - base) & 1
    with open(os.path.join(OUT, "ui", "names.txt"), "w", encoding="latin-1") as f:
        f.write("\n".join(names) + "\n")
    return len(water), len(dialog)

# Status display: Game2D/ENG/Game2D.bin group 69, drawn by FUN_80055d5c. CAE texture id -> first TPL image
# (digit sets are 10 frames each, faces start at 55 / 59).
HUD_TEX_IMAGE = {**{t: t for t in range(11)}, 11: 11, 12: 21, 13: 22, 14: 32, 15: 33, 16: 43, 17: 44, 18: 54,
                 19: 55, 20: 59, 21: 61}
HUD_ELEMENTS = 29  # first character's set (the second, for two players, follows)
# Bottom-screen minimap circle (3DS layout choice); the sand mask is cut to match the tiled sand background.
# Round minimap filling the bottom-right corner under the status display: the vine wreath (COM_P_FRAME01) at 1.75x as the base, a clean bevelled rim covering its inner vines, the map inside (tools/mapart.py).
BADGE_W, BADGE_H = 48, 20  # first-person hint tab, top-left of the top screen (3DS layout)
MM_CX, MM_CY, MM_R, MM_MASK, MM_FSCALE, MM_RIM = 254, 62, 58, 120, 1.75, 5  # top-right, no wreath (3DS layout)

def hud_assets():
    """ui/hud.t3x (every status image, sprite = TPL image index) + ui/hud.lay ('CHUD': u32 n, n x {u32 image,
    f32 cx, cy, hw, hh} from each element's resting key on the 640x480 canvas); ui/minimapNN.t3x (sprite 0 = area NN's
    map 512x512, Game2D/areaNN.tpl loaded by FUN_8003a9a8) and ui/mmicons.t3x (Game2D/Cond2D.bin group 4, the
    CysMiniMap layout: sprite 0 = player marker COM_MAP_ICON_M) and ui/mmmask.t3x (sand with a round hole)."""
    import cae
    d = read("Game2D/ENG/Game2D.bin")
    g = wiiarc.parse(d, wiiarc.parse(d, wiiarc.parse(d)[0][1])[69][1])
    tpls = [e for e in g if d[e[1]:e[1] + 4] == b"WII\0"][0]
    ims = [im for _, to, _ in wiiarc.parse(d, tpls[1]) if d[to:to + 4] == b"\x00\x20\xaf\x30" for im in tpl.images(d, to)]
    def sheet(name, images, fmt="rgba8888"):
        t3s = os.path.join(TMP, name + ".t3s")
        with open(t3s, "w") as f:
            f.write("--atlas -f %s -z auto --border edge\n" % fmt)
            for i, (w, h, _, px) in enumerate(images):
                png = os.path.join(TMP, "%s_%02d.png" % (name, i))
                tpl.write_png(png, w, h, px)
                f.write(os.path.basename(png) + "\n")
        tex3ds(["-i", t3s], os.path.join(OUT, "ui", name + ".t3x"))
    sheet("hud", ims)
    c = [e for e in g if d[e[1]:e[1] + 4] == b"CAE_"][0]
    els = cae.parse(d, c[1])[:HUD_ELEMENTS]
    lay = bytearray(b"CHUD" + struct.pack("<I", len(els)))
    for e in els:
        k = e["keys"][-1]
        lay += struct.pack("<I4f", HUD_TEX_IMAGE[e["tex"]], k[8], k[9], k[6], k[7])
    open(os.path.join(OUT, "ui", "hud.lay"), "wb").write(lay)
    # minimap
    import mapart
    s = read("select/select_ENG.bin")
    scene = wiiarc.parse(s, wiiarc.parse(s)[1][1])
    beach = list(tpl.images(s, wiiarc.parse(s, scene[0][1])[0][1]))  # title beach textures (names in its ZMB)
    pick = lambda i: (beach[i][0], beach[i][1], beach[i][3])
    textures = {"sand": pick(6), "grass": pick(7), "rock": pick(3), "water": pick(53)}  # l07_sd01, grass01_01, rock02_01, wat03_00
    for n in AREAS:
        m = next(tpl.images(read("Game2D/" + os.path.basename(stage_file(n)).lower().replace(".bin", ".tpl"))))
        sheet("minimap%02d" % n, [(m[0], m[1], m[2], mapart.detailed_map(m[0], m[1], m[3], textures))], "rgb565")
    cd = read("Game2D/Cond2D.bin")
    top = wiiarc.parse(cd)
    cg = wiiarc.parse(cd, top[0][1]) if (cd[top[0][1]:top[0][1] + 4] == b"WII\0" and len(top) <= 2) else top
    sub = wiiarc.parse(cd, cg[4][1])
    ctp = [e for e in sub if cd[e[1]:e[1] + 4] == b"WII\0"][0]
    icons = [im for _, to, _ in wiiarc.parse(cd, ctp[1]) if cd[to:to + 4] == b"\x00\x20\xaf\x30" for im in tpl.images(cd, to)]
    sheet("mmicons", [im for im in icons if im[0] <= 64])
    # sand mask: same sand tile as the menu background, sampled at the screen positions it covers
    sw, sh, _, spx = beach[6]
    x0, y0, mask = MM_CX - MM_MASK // 2, MM_CY - MM_MASK // 2, bytearray()
    for j in range(MM_MASK):
        for i in range(MM_MASK):
            sx, sy = (x0 + i) % sw, (y0 + j) % sh
            r, gg, b, _ = spx[(sy * sw + sx) * 4:(sy * sw + sx) * 4 + 4]
            dist = ((i + 0.5 - MM_MASK / 2) ** 2 + (j + 0.5 - MM_MASK / 2) ** 2) ** 0.5
            a = max(0, min(255, int((dist - MM_R) * 255)))  # 1-pixel soft edge
            mask += bytes((r, gg, b, a))
    sheet("mmmask", [(MM_MASK, MM_MASK, 0, bytes(mask))])
    fsize, fpx = mapart.frame(ims[8][0], ims[8][1], ims[8][3], MM_FSCALE, MM_R, MM_RIM, wreath=False)  # brown rim + shadow
    sheet("mmframe", [(fsize, fsize, 0, fpx)])
    # top-screen corner badge for the first-person toggle: quarter wreath + dialogue-brown panel (3DS layout)
    # vine colours sampled from the wreath art
    vine = (0x9a, 0x8c, 0x5c)
    tab = mapart.corner_tab(BADGE_W, BADGE_H, (0x4a, 0x3c, 0x26, 170), vine, (0x5a, 0xa0, 0x30))
    row = BADGE_W * 4  # sprite 1: the same tab mirrored for the top-right ZR sprint tab
    flip = b"".join(b"".join(tab[y * row + x * 4:y * row + x * 4 + 4] for x in reversed(range(BADGE_W))) for y in range(BADGE_H))
    sheet("badge", [(BADGE_W, BADGE_H, 0, tab), (BADGE_W, BADGE_H, 0, flip)])
    return len(ims), len(els)

def sky():
    """Stage/bg.bin (resident file 8 of the name table at 0x802ede10). Sky table 0x802c31e0, 16 x 48 B entries
    {dome ZMB, dome TPL, cloud count, cloud ZMB[3], cloud TPL[3], cloud ZAB[3]} loaded by FUN_80081870 and drawn
    dome-then-clouds by FUN_80081ca8/FUN_80081d7c. Entries 0-3 = clear dawn/noon/evening/night (dome vertex colours)."""
    d = read("Stage/bg.bin")
    e = wiiarc.parse(d)
    os.makedirs(os.path.join(OUT, "sky"), exist_ok=True)
    for k in range(4):
        base = 1 + 6 * k  # entry k: dome 1+6k, clouds 2+6k/3+6k with TPL 0, dome TPL 4+6k, cloud ZAB 5+6k/6+6k
        zmb.convert_skinned(d[e[base][1]:e[base][1] + e[base][2]], os.path.join(OUT, "sky", "k%d_dome.cskn" % k))
        tpl_to_t3x(d, e[base + 3][1], os.path.join(OUT, "sky", "k%d_dome" % k))
        for c in range(2):
            n, o, sz = e[base + 1 + c]
            zmb.convert_skinned(d[o:o + sz], os.path.join(OUT, "sky", "k%d_cloud%d.cskn" % (k, c)))
            n, o, sz = e[base + 4 + c]
            zab.convert(d[o:o + sz], os.path.join(OUT, "sky", "k%d_cloud%d.canm" % (k, c)))
    tpl_to_t3x(d, e[0][1], os.path.join(OUT, "sky", "cloud"))
    # Rain set, sky table entries 8-11 (dawn/noon/evening/night; 4-7 cloudy, 12-15 storm): {dome, dome TPL, 1 cloud
    # layer, cloud TPL, no cloud motion}. romfs:/sky/r<k>_dome.cskn/.t3x, r<k>_cloud.cskn, rcloud<k>.t3x.
    from dol import Dol
    dl = Dol(os.path.join(SRC, "..", "sys", "main.dol"))
    for k in range(4):
        ent = dl.u32(0x802c31e0 + (8 + k) * 48, 12)
        dome, dome_tpl, ncl, cl0, cl_tpl = ent[0], ent[1], ent[2], ent[3], ent[6]
        zmb.convert_skinned(d[e[dome][1]:e[dome][1] + e[dome][2]], os.path.join(OUT, "sky", "r%d_dome.cskn" % k))
        tpl_to_t3x(d, e[dome_tpl][1], os.path.join(OUT, "sky", "r%d_dome" % k))
        zmb.convert_skinned(d[e[cl0][1]:e[cl0][1] + e[cl0][2]], os.path.join(OUT, "sky", "r%d_cloud.cskn" % k))
        tpl_to_t3x(d, e[cl_tpl][1], os.path.join(OUT, "sky", "rcloud%d" % k))
    # Rain streak: Effect/ef_Cmn.bin TPL image 2 (32x32 alpha streak) -> romfs:/ui/rain.t3x
    fx = read("Effect/ef_Cmn.bin")
    w, h, _, px = list(tpl.images(fx, wiiarc.parse(fx)[1][1]))[2]
    png = os.path.join(TMP, "rain.png")
    tpl.write_png(png, w, h, px)
    tex3ds(["-f", "rgba8888", png], os.path.join(OUT, "ui", "rain.t3x"))

def title_scene():
    """Wii title 3D scene (select_ENG.bin top entry 1, set up by CSelect init FUN_8002e6c8): model 0 sky dome/beach/ocean
    with TPL 0, model 1 palm with TPL 1, model 2 camera rig (cam6:4 -> cam6:4.Target); animations 0-2 loop."""
    d = read("select/select_ENG.bin")
    scene = wiiarc.parse(d, wiiarc.parse(d)[1][1])
    tpls, models, anims = (wiiarc.parse(d, e[1]) for e in scene)
    os.makedirs(os.path.join(OUT, "title"), exist_ok=True)
    for i, name in enumerate(("bg", "palm", "cam")):
        n, o, s = models[i]
        zmb.convert_skinned(d[o:o + s], os.path.join(OUT, "title", name + ".cskn"))
        if i < len(tpls):
            tpl_to_t3x(d, tpls[i][1], os.path.join(OUT, "title", name))
        n, o, s = anims[i]
        zab.convert(d[o:o + s], os.path.join(OUT, "title", name + ".canm"))

# Title menu sounds. BGM id 0xd -> sound 519 via table 0x802c4a18 (FUN_800a50d0), started by CSelect FUN_8002d158.
# UI ids from CSelect cursor FUN_8002fc38: 0 confirm, 1 back, 2 cursor move, 3 locked item; same table -> sounds 0-3.
# + the first beach's ambience: each is one held note on a looping sample (bank 23), exported the same way
UI_SOUNDS = {"ui_ok": "UI_OK", "ui_cancel": "UI_CANCEL", "ui_select": "UI_SELECT", "ui_no": "UI_NO",
             "fp_on": "UI_CAMERA_FPSON", "fp_off": "UI_CAMERA_FPSOFF",
             "amb_beach": "AREA01_DAY_BEACH", "amb_waves": "AREA01_WAVES",
             "item_get": "SYS_ITEMGET", "tree_shake": "PC_ACT_TREE", "item_fall": "G_ITEM_FALL_GROUND",
             "item_land": "G_ITEM_HIT_GROUND", "txt_one": "UI_TXTONE",
             **{"walk%02d" % i: "PC_ACT_WALK%02d" % i for i in range(1, 11)},
             "win_open": "UI_WINDOW_OPEN",
             "climb01": "PC_ACT_CLIMB01", "climb02": "PC_ACT_CLIMB02", "jumpdown": "PC_ACT_JUMPDOWN",
             "grass": "PC_ACT_GRASS",  # moving through a bush
             "rain01": "WEATHER_RAIN01", "rain02": "WEATHER_RAIN02",
             # fire starting: G02 = MG_Hiokosi (hand drill), G03 = MG_HiokosiTool (bow drill)
             "fire_stick_a": "G02_FIRE_STICK_A", "fire_stick_b": "G02_FIRE_STICK_B", "fire_flare": "G02_FIRE_FLARE_UP",
             "raft_row": "G17_IKADA_KOGI", "raft_hit": "G17_IKADA_DANGER", "raft_sea": "G17_WAVES_FISH",  # sea crossing (FUN_800a0e34, minigame 0x10)
             "fire_fast": "G02_FIRE_FAST", "fire_take": "G02_FIRE_TAKE",
             "bow_push": "G03_FIRE_BOW_PUSH", "bow_pull": "G03_FIRE_BOW_PULL", "bow_flare": "G03_FIRE_FLARE_UP",
             "bow_fast": "G03_FIRE_FAST", "bow_take": "G03_FIRE_TAKE",
             "cut_ok": "G20_COOKING_CUT_OK", "cut_miss": "G20_COOKING_CUT_MISS",  # Cutting Board (ids 0x160 / 0x161)
             # Grilling (ids 0x162 fire loop, 0x163 catch, 0x164 reverse, 0x167 danger)
             "grill_fire": "G22_COOKING_FIRE01_LP", "grill_catch": "G22_COOKING_CATCH",
             "grill_turn": "G22_COOKING_REVERSE", "grill_danger": "G22_COOKING_DANGER",
             # Carpentry (ids 0x138.. = G10_NOKO_UP ..)
             "carp_saw_up": "G10_NOKO_UP", "carp_saw_down": "G10_NOKO_DOWN", "carp_drop": "G10_SOZAI_DOWN02",
             "carp_hit": "G10_HIT01", "carp_hit_end": "G10_HIT_FINISH", "carp_tie": "G10_THROUGH01"}
# Aidan's item lines, Text/ENG/TextLink.bin section 1 by index: bag full, can't eat raw, empty bottle
ITEM_MESSAGES = (65, 73, 74, 55, 136, 0xa4, 0x9b, 0xa5, 300)  # + "It's too cold to sleep." (bed, fire out)
CLIMB_CLIPS = {# ledges by height (root trans keys): up 10 = 3, up 20 = 5, down 10 = 4, down 20 = 6
               "ledge_up": 3, "ledge_up_high": 5, "ledge_down": 4, "climb_drop": 6,
               # wall: motions the movement dispatcher FUN_8004e66c groups for states 29 / 27: grab (12), the two
               # alternating strokes (13, 14: the Wii swings left and right controller), pull over the top (15, state 25 -> motion 0xe)
               "climb_grab": 12, "climb_l": 13, "climb_r": 14, "climb_top": 15,
               # crouch set played for player states 38-40 by the movement dispatcher FUN_8004e66c: down, hold, up
               "pick_down": 9, "pick_hold": 10, "pick_up": 11,
               # log push (FUN_80043348 sub-states 0x60-0x64, 5 pushes): the two-hand push struggle, clips 28-30
               "push_start": 28, "push": 29, "push_end": 30}  # found with the clip viewer (user)
KIND_LIGHTER = 341
START_TUTORIALS = (4,)  # game start: moving / picking up / food / hydration (reference video 6:00)
ZL_TUTORIAL = 6  # first-person view + Hobo coconut, shown after scene 0002 (reference video 8:00)
# Wii button icons in the game text -> the 3DS controls this port maps them to
TUTORIAL_BUTTONS = {"#ba": "A", "#bj": "the Circle Pad", "#bd": "ZL", "#bg": "START", "#bk": "the C-Stick",
                    "#bl": "the Circle Pad"}
BGM_SOUNDS = {"b_title": "B_TITLE", "b_search": "B_M01_SEARCH", "b_menu01": "B_MENU01", "b_fire01": "B_M02_FIRE01", "b_fire02": "B_M03_FIRE02", "b_cook20": "B_M20_COOKING", "b_cook22": "B_M22_COOKING", "b_carp": "B_M10_DAIKU01", "b_paddle": "B_M17_PADDLE"}  # title, dig minigame, pause menu

def audio():
    """lib_ENG.brsar: every sound is an RSEQ. UI clips are one note on one instrument, so the instrument's DSP-ADPCM
    wave is written as-is with its playback rate/gain; music is rendered offline (tools/rseq.py) to PCM16."""
    import brsar, rseq
    d = read("sound/lib_ENG.brsar")
    r = brsar.Rsar(d)
    by_name = {s["name"]: s for s in r.sounds}
    os.makedirs(os.path.join(OUT, "bgm"), exist_ok=True)
    banks = {}
    def bank(i):
        if i not in banks:
            bm, bw = r.file_data(r.banks[i][1])
            banks[i] = (rseq.Bank(bm), rseq.parse_rwar(bw))
        return banks[i]
    for out, name in UI_SOUNDS.items():
        s = by_name[name]
        start, bank_id = struct.unpack_from(">II", d, s["detail"])  # SeqSoundInfo: data offset, bank id
        seq, _ = r.file_data(s["file"])
        notes = rseq.run_sequence(seq, start)[0]
        assert len(notes) == 1, (name, notes)
        tick, length, key, vel, prg, tvol, pan, transpose, bend = notes[0]
        b, waves = bank(bank_id)
        ip = b.inst(prg, key, vel)
        w = waves[ip["wave"]]
        rate = w.rate * ip["tune"] * 2.0 ** ((key + transpose - ip["key"]) / 12.0)
        gain = (vel / 127.0) ** 2 * (tvol / 127.0) ** 2 * (ip["volume"] / 127.0) ** 2 * (s["volume"] / 127.0) ** 2
        with open(os.path.join(OUT, "snd", out + ".cdsp"), "wb") as f:
            f.write(b"CDSP" + struct.pack("<IIIHHII16hHhhH", w.samples, w.end_nib + 1, int(round(rate)), w.loop,
                                         int(round(gain * 32767)), w.loop_nib, w.end_nib, *w.coef, w.ps, w.yn1,
                                         w.yn2, 0) + w.adpcm)
    # Title-menu ambience (3DS presentation): the game's looping sea clip EV_ALL_SEA from scene 7101's sound bank
    sb = read("Scene/ENG/7101.bin")
    top = {n: (o, sz) for n, o, sz in wiiarc.parse(sb)}
    snd = next(v for k, v in top.items() if k.endswith("Snd.bin"))
    for n, o, sz in wiiarc.parse(sb, snd[0]):
        if n.startswith("EV_ALL_SEA"):
            dsp_to_cdsp(sb, o, os.path.join(OUT, "snd", "amb_sea.cdsp"))
    for out, name in BGM_SOUNDS.items():
        s = by_name[name]
        start, bank_id = struct.unpack_from(">II", d, s["detail"])
        seq, _ = r.file_data(s["file"])
        b, waves = bank(bank_id)
        mix, loop = rseq.render(seq, start, b, waves, s["volume"])
        pcm = rseq.to_pcm16(mix)
        with open(os.path.join(OUT, "bgm", out + ".cpcm"), "wb") as f:  # CPCM: frames, rate, channels, loop flag, loop frame
            f.write(b"CPCM" + struct.pack("<IIHHI", len(pcm), rseq.OUT_RATE, 2, 1, loop or 0) + pcm.tobytes())
        print("bgm %s: %.1f s, loop %s" % (name, len(pcm) / rseq.OUT_RATE, loop))

AREAS = (0, 4)  # converted areas by index (0 Aidan's Island, 4 Rocky Shoreline)
AREA = "area%02d"

def stage_file(n):
    """Stage archive of area index n (index -> file number table 0x802afa50)."""
    import dol
    return "Stage/Area%02d.bin" % dol.Dol(os.path.join(SRC, "..", "sys", "main.dol")).u32(0x802afa50, n + 1)[n]

def area_objects(n):
    """{object name: model entry}, entries between a model and its TPL. Area record 0x802edf70[n]: +0x1c first object
    entry, +0x20 object count, +0x24 0x44-byte records, +8 name."""
    import dol
    d = dol.Dol(os.path.join(SRC, "..", "sys", "main.dol"))
    r = d.u32(d.u32(0x802edf70 + 4 * n)[0], 10)
    return ({d.cstr(d.u32(r[9] + k * 0x44 + 8)[0]): r[7] + k for k in range(r[8])} if n else STAGE_OBJECTS), r[8]

def convert_area(n):
    """romfs:/stage/areaNN*: the stage, sea, collision, climb zones, spawn, event boxes, objects and items of area n."""
    a = read(stage_file(n)); e = wiiarc.parse(a)
    nv, nb, tex = zmb.convert(a[e[0][1]:e[0][1] + e[0][2]], os.path.join(OUT, "stage", AREA % n + ".cmsh"))
    print(AREA % n + " chunks: %d -> %d batches" % chunk_cmsh(os.path.join(OUT, "stage", AREA % n + ".cmsh")))
    nt = tpl_to_t3x(a, e[1][1], os.path.join(OUT, "stage", AREA % n))
    # Free-running texture flipbooks of the stage materials (channel 0 with keys, FUN_801ccee8), e.g. the beach
    # whitewash (material 35: textures 20-31, a frame every 4 ticks at 60/s). 'CTAN', u32 n; n x {u32 frames,
    # u32 tex[frames], u32 end_tick[frames]}: the batch drawn with tex[0] shows tex[i] until end_tick[i].
    zs = zmb.Zmb(a[e[0][1]:e[0][1] + e[0][2]])
    flips = [(fr, keys) for ch, fr, keys in zs.mat_anim.values() if ch == 0 and len(fr) > 1 and len(keys) == len(fr)]
    with open(os.path.join(OUT, "stage", AREA % n + ".tanm"), "wb") as f:
        f.write(b"CTAN" + struct.pack("<I", len(flips)))
        for fr, keys in flips:
            f.write(struct.pack("<I%dI%dI" % (len(fr), len(fr)), len(fr), *fr, *keys))
    print(AREA % n + ": %d tris, %d batches, %d textures" % (nv // 3, nb, nt))
    # stage entry 3 + TPL entry 4: sea-surface layers (ZDRAW_zat*, animated wave/sun textures), first sub-model of
    # stage init FUN_80036014; exported as a rigid model so its texture animation runs
    zmb.convert_skinned(a[e[3][1]:e[3][1] + e[3][2]], os.path.join(OUT, "stage", AREA % n + "_sea.cskn"))
    tpl_to_t3x(a, e[4][1], os.path.join(OUT, "stage", AREA % n + "_sea"))
    # entry 2 = stage layout (stage init FUN_80036014 -> FUN_80066b94): COL_base ground + CHR_/OBJSET_/LIGS markers
    layout = a[e[2][1]:e[2][1] + e[2][2]]
    lz = zmb.Zmb(layout)
    ground = next(nm for nm in lz.node_index if nm.startswith("COL_b"))  # COL_base01 / COL_beach04
    cv, _, _ = zmb.convert(layout, os.path.join(OUT, "stage", AREA % n + "_col.cmsh"), only_node=ground)
    # Ground attribute per collision batch (zmb.convert batches by material id, sorted): the COL_base material ids are
    # surface codes (beach sand 9, grass 4, ...); 'CATR', u32 n, u32 attr[n] in batch order. Footsteps use them.
    lzc = zmb.Zmb(layout)
    attrs = sorted({mat for ni, mat, _ in lzc.corners() if lzc.node_name(lzc.nodes[ni]) == ground})
    with open(os.path.join(OUT, "stage", AREA % n + "_col.atr"), "wb") as f:
        f.write(b"CATR" + struct.pack("<I%dI" % len(attrs), len(attrs), *attrs))
    lz = zmb.Zmb(layout)
    world = lz.world_matrices()
    chr0 = world[lz.node_index["CHR_00" if n == 0 else "CHR_01"]]  # chapter step 0x71 = 1: CHR_01
    # 'CSPN': f32 x, y, z, yaw. Yaw of the marker's +Z axis (column 2 of its rotation).
    import math
    with open(os.path.join(OUT, "stage", AREA % n + "_spawn.bin"), "wb") as f:
        f.write(b"CSPN" + struct.pack("<4f", chr0[0][3], chr0[1][3], chr0[2][3], math.atan2(chr0[0][2], chr0[2][2])))
    print(AREA % n + " collision: %d tris; spawn %s" % (cv // 3, [round(chr0[r][3], 1) for r in range(3)]))
    # Climb zones: the layout's UPDNBOX_ boxes (scalable walls), 'CCLB', u32 n, n x {f32 min[3], max[3]} world space
    boxes = {}
    for ni, _, tri in lz.corners():
        nm = lz.node_name(lz.nodes[ni])
        if nm.startswith("UPDNBOX_"):
            for v in tri:
                q = zmb.xform(world[ni], v[2]); bx = boxes.setdefault(nm, [list(q), list(q)])
                for c in range(3): bx[0][c] = min(bx[0][c], q[c]); bx[1][c] = max(bx[1][c], q[c])
    with open(os.path.join(OUT, "stage", AREA % n + "_climb.bin"), "wb") as f:
        f.write(b"CCLB" + struct.pack("<I", len(boxes)) + b"".join(struct.pack("<6f", *b[0], *b[1]) for b in boxes.values()))
    print(AREA % n, "objects: %d tris, %d batches" % stage_objects(a, e, lz, world, n))
    print(AREA % n, "items placed/kinds:", stage_items(a, e, lz, world, n), "days:", item_days(n))
    if n == 4: print("Lucy's way:", lucy_route(n), "points")
    print(AREA % n, "event boxes:", evboxes(n), "sea scroll:", len(sea_uv_scroll(n)))

def main():
    for sub in ("ui", "stage", "chr", "anim", "snd"):
        os.makedirs(os.path.join(OUT, sub), exist_ok=True)
    os.makedirs(TMP, exist_ok=True)

    print("title sprites:", title_sheet())
    print("common sheet water/dialog:", common_sheet())
    print("tutorial window / item banner:", window_assets())
    print("palm bark:", palm_bark())
    print("no-climb zones:", noclimb_zones())
    print("pointing names:", pointing_names())
    print("pushable log:", stage_log())
    print("dig spots / art:", dig_assets())
    print("camp props:", camp_objects())
    print("fire starting art:", fire_assets())
    print("fire starting 3D scene:", fire_models())
    title_scene()
    sky()
    print("hud images/elements:", hud_assets())
    print("pause layouts/recipes:", pause_assets())
    print("suitcase raft stages:", raft_data())
    print("cutting board:", cook00_assets())
    print("grilling:", cook01_assets())
    print("carpentry:", carp_assets())
    print("sea crossing:", cross_assets())
    print("font glyphs:", font_assets())
    print("konami logo:", konami_logo())
    audio()

    for n in AREAS: convert_area(n)
    # Aidan's climbing motions, Character/chr_mot_12.bin set 0 (picked by root motion, the player state's motion ids
    # are not traced): 37 one step up the wall, 3 pull up over the top, 6 drop down from a ledge
    m12 = read("Character/chr_mot_12.bin"); m12s = wiiarc.parse(m12, wiiarc.parse(m12)[0][1])
    for name, i in CLIMB_CLIPS.items():
        zab.convert(m12[m12s[i][1]:m12s[i][1] + m12s[i][2]], os.path.join(OUT, "anim", name + ".canm"))
    c = read("Character/chr.bin"); e = wiiarc.parse(c)
    print("chr01 verts/tris/bones:", zmb.convert_skinned(c[e[0][1]:e[0][1] + e[0][2]], os.path.join(OUT, "chr", "chr01.cskn"), switch=CHR01_BAG),
          "textures:", tpl_to_t3x(c, e[1][1], os.path.join(OUT, "chr", "chr01"), character=True))

    ms = wiiarc.parse(m12, wiiarc.parse(m12)[1][1])  # set 1 = Lucy, the same clip numbers: stand, run, beckon (motion 0x26)
    for i in (0, 1, 39):
        zab.convert(m12[ms[i][1]:ms[i][1] + ms[i][2]], os.path.join(OUT, "anim", "lucy_%02d.canm" % i))

    blob_shadow()

    s = read("Scene/ENG/0000.bin")
    m00 = find(s, 0, "0000Model00.bin")
    for name, off, size in wiiarc.parse(s, m00[0]):
        base = name.rsplit(".", 1)[0] if "." in name else name
        zab.convert(s[off:off + size], os.path.join(OUT, "anim", base + ".canm"))
    snd = find(s, 0, "0000Snd.bin")
    for name, off, size in wiiarc.parse(s, snd[0]):
        dsp_to_cdsp(s, off, os.path.join(OUT, "snd", name.split(".")[0] + ".cdsp"))
    print("anims:", len(os.listdir(os.path.join(OUT, "anim"))), "sounds:", len(os.listdir(os.path.join(OUT, "snd"))))

    # Scene character kinds (FUN_8010a074 / FUN_801058a4): 0/1 game characters 0/1, 4/5 characters 2/3,
    # 2/3 pets 0/1. shortcut: character N = chr.bin model pair N and pets = Saru01/dog01 is inferred from
    # chr.bin order and the monkey animations in kind-2 slots; confirm against FUN_8006e314 / FUN_8006e324.
    for kind, entry in ((0, 0), (1, 3), (4, 6), (5, 9), (2, 12), (3, 15)):
        zmb.convert_skinned(c[e[entry][1]:e[entry][1] + e[entry][2]], os.path.join(OUT, "chr", "kind%d.cskn" % kind))
        tpl_to_t3x(c, e[entry + 1][1], os.path.join(OUT, "chr", "kind%d" % kind), character=True)

    # Hobo (the monkey, chr.bin entry 12 = kind 2 above). Story 1 loads Character/chr_mot_pet.bin as pet motions
    # (FUN_800682d0) and FUN_8006839c gives pet slot 4 set 000 (bones match Saru01) and slot 5 set 001 (Dog01).
    # shortcut: clip roles picked by shape, not from the pet state machine's motion ids (not traced yet):
    # 000 = 240-frame still pose (idle), 003 = 30-frame limb cycle (walk), 014 = 36-frame bounding cycle (run).
    p = read("Character/chr_mot_pet.bin")
    pet = wiiarc.parse(p, wiiarc.parse(p)[0][1])
    for name, i in (("hobo_idle", 0), ("hobo_walk", 3), ("hobo_run", 14)):
        zab.convert(p[pet[i][1]:pet[i][1] + pet[i][2]], os.path.join(OUT, "anim", name + ".canm"))
    for i in range(len(pet)):  # every clip by number (motion id = clip, FUN_8003e360 returns the id unchanged)
        zab.convert(p[pet[i][1]:pet[i][1] + pet[i][2]], os.path.join(OUT, "anim", "hobo_%02d.canm" % i))

    import scene
    for sid in OPENING_SCENES + INGAME_SCENES + AREA4_SCENES + COOK_SCENES:
        print("scene", sid, "cuts/models/sounds:",
              scene.convert(sid, os.path.join(SRC, "Scene", "ENG"), os.path.join(OUT, "scene", sid), tpl_to_t3x))

def blob_shadow():
    """Character/shadow.tpl (black, soft alpha disc) on a unit quad in the XZ plane -> romfs:/chr/shadow.cmsh, same
    CMSH layout as zmb.convert, one batch blended without alpha test threshold (amb[3] = 0)."""
    tpl_to_t3x(read("Character/shadow.tpl"), 0, os.path.join(OUT, "chr", "shadow"))
    q = [(-1, -1, 0, 0), (1, -1, 1, 0), (1, 1, 1, 1), (-1, -1, 0, 0), (1, 1, 1, 1), (-1, 1, 0, 1)]
    with open(os.path.join(OUT, "chr", "shadow.cmsh"), "wb") as f:
        f.write(zmb.OUT_MAGIC + struct.pack("<III", 1, 1, 1) + b"shadow.tpl".ljust(32, bytes(1)))
        f.write(struct.pack("<III4s4s", 0, 0, 6, bytes([255] * 4), bytes([255, 255, 255, 0])))
        for x, z, u, v in q:
            f.write(zmb.VERT.pack(x, 0, z, u, v, 0, 1, 0, 255, 255, 255, 255))

# Aidan's bag (node chr_01_bag) is a material whose texture channel 52 the game switches (FUN_801d1a04): key 0 =
# TPL image 2 (32x32, fully transparent: no bag), keys 1/2 = images 3/4 (the bag). Gameplay starts after he has
# picked it up, so the gameplay model shows key 1; scene models keep key 0.
# shortcut: which key = which bag size, and when the game switches it, is not traced (callers of FUN_801d1a04).
CHR01_BAG = {52: 1}

# Pause menu (CysPauseMenu / CysPauseItem / CysPauseMake): Game2D/ENG/Game2D.bin layout groups, 640x480 canvas.
# CAE keys (resting key = last): 8/9 position, 6/7 pivot inside the image, 14/15 scale (negative = mirrored),
# 12 draw priority (lower in front), 16 rotation in degrees about the pivot, 24 alpha. Element texture id t = first image of the group's t-th TPL.
PAUSE_SCREENS = {  # sheet name -> groups drawn together
    "p_save": [62, 63, 64, 65, 66, 67, 68, 69],  # Save / Survival: title, message bar, arrows, Back, slot frames, stats
    "p_bg": [0, 3, 4, 5, 8, 7, 2],  # island map (P_BG TPL 0) under its clouds (4, 5 drift across), Current Location +
                                    # area name, Day / time, the button-hint bar
    "p_main": [6, 9, 10, 11, 12, 13, 14],          # MENU title bar + Item/Make/Break/Save/Treasure/Return tabs
    "p_item": [29, 30, 32, 33, 35, 51],                 # ITEM title, bag slots, slot highlight, cursor, icon/count parts
    "p_make": [42, 43, 44, 46, 47, 48, 49, 55],     # MAKE title, category tabs, recipe frames, bag rows, MAKE / Cook button
                                                    # (48 = the Ingredients row, 49 frame 2 = Cook), 55 Cooking Method
    "p_hud": [8, 7, 9, 10, 12, 11, 13, 14],  # touch-screen HUD (always loaded, small): location plate, Day / time digits, and the
                                 # Item / Make / Save tabs as shortcut buttons
}
PAUSE_MAKE_TITLE = 15  # group 6 TPL index of PM_TITLE_MAKE02 ("Make Tools")
PAUSE_BUILD_TITLE = 1  # group 6 TPL index of DA_TITLE_DAIKU (building projects)
PAUSE_FIRE_TITLE = 3   # group 6 TPL index of F_TITLE_FIRE ("Campfire")
PAUSE_KEY_TITLE = 16   # group 6 TPL index of PT_TITLE_TREASU ("Key Items")
PAUSE_COOK_TITLE = 0   # group 6 TPL index of CO_TITLE_COOKIN ("Cooking", CysPauseMakeCook)
CONTEXT_ICONS = (0, 13, 19, 11, 17, 24, 26, 23, 32, 33)  # A, grab hand (pick up), palm (shake), monkey (Hobo), figure (climb),
#                 Zz (sleep: the bed), campfire (the fire), cooking pot (cooking, once built)
HUD_BUTTON_GROUPS = (9, 10, 12)  # touch buttons: Items, Make Tools, Save
PAUSE_TITLE_KEEP = {"P_TITLE_DODAI_1", "P_TITLE_DODAI_2", "P_TITLE_MENU", "P_WAKU01_OFF_01", "P_WAKU01_OFF_02"}
DOL_RECIPES = 0x802b5f08  # 0x20-byte records: u32 category, sub + 1, result kind, s32 ingredient kinds[5] (-1 ends)
RECIPE_COUNT = 74         # records 0..73 are crafting (Make); 74+ are cooking (category 12, no item kind)
# Make categories (group 44 order: harpoon, fishing, lure, bow, arrow, trap, other, toy, medicine, material).
# shortcut: recipe-index ranges per tab are read off the item list (CysPauseMakeCategory's own table not traced).
MAKE_TABS = [list(range(5, 10)), list(range(15, 19)), list(range(39, 45)), list(range(0, 5)), list(range(23, 39)),
             list(range(19, 22)), [10, 11, 12, 13, 14, 22, 45, 46] + list(range(50, 56)), [47, 48, 49],
             [65, 66, 70, 71, 72, 73], list(range(56, 65)) + list(range(67, 70))]

def konami_logo():
    """Boot splash: logo/logo_ENG.tpl image 4 (512 x 128, the KONAMI logo; images 0-3 / 5 are the Wii strap and
    Nunchuk notices) -> ui/konami.t3x."""
    w, h, _, px = list(tpl.images(read("logo/logo_ENG.tpl"), 0))[4]
    png = os.path.join(TMP, "konami.png")
    tpl.write_png(png, w, h, px)
    tex3ds(["-f", "rgba8888", "-z", "auto", png], os.path.join(OUT, "ui", "konami.t3x"))
    return w, h

FONT_SPACE = 6  # shortcut: advance of the blank space glyph (no ink to measure); CysFont's width table not traced

def font_assets():
    """The game's text font: Game2D/ENG/Cmn2D.bin group 0 TPL 0, 224 IA4 glyphs of 20x20 for chars 0x20..0xFF (white,
    tinted when drawn). ui/font.t3x (sprite = char - 0x20) + ui/font.wid (u8 left, u8 width per glyph, from the ink; then u8 drop[224]).
    shortcut: widths are measured from each glyph's alpha, not read from CysFont (FUN_80072eac); upgrade if they differ."""
    d = read("Game2D/ENG/Cmn2D.bin")
    g = wiiarc.parse(d, wiiarc.parse(d)[0][1])
    ims = list(tpl.images(d, g[0][1]))
    t3s = os.path.join(TMP, "font.t3s")
    wid = bytearray()
    with open(t3s, "w") as f:
        f.write("--atlas -f rgba8888 -z auto --border edge\n")
        for i, (w, h, _, px) in enumerate(ims):
            png = os.path.join(TMP, "font_%03d.png" % i)
            tpl.write_png(png, w, h, px)
            f.write(os.path.basename(png) + "\n")
            cols = [x for x in range(w) if any(px[(y * w + x) * 4 + 3] > 64 for y in range(h))]
            wid += bytes((cols[0], cols[-1] - cols[0] + 1)) if cols else bytes((0, FONT_SPACE))
    # descender letters are drawn lifted to fit the 20 px cell; drop each back by its top's distance from a letter of
    # the same top shape (shortcut: measured from the ink, CysFont's own offset table not traced)
    top = lambda c: next(y for y in range(20) for x in range(20) if ims[ord(c) - 0x20][3][(y * 20 + x) * 4 + 3] > 64)
    drop = bytearray(224)
    for c, ref in (("g", "n"), ("p", "n"), ("q", "n"), ("y", "n"), ("j", "i"), ("Q", "O")):
        drop[ord(c) - 0x20] = max(top(ref) - top(c), 0)
    wid += drop
    tex3ds(["-i", t3s], os.path.join(OUT, "ui", "font.t3x"))
    open(os.path.join(OUT, "ui", "font.wid"), "wb").write(wid)
    assert len(wid) == 3 * 224
    return len(ims)

def _half(w, h, px):
    """Box-filter halve (the 640x480 layouts are shown at half size on the 400x240 top screen)."""
    import numpy as np
    if w < 4 or h < 4:
        return w, h, px
    a = np.frombuffer(px, np.uint8).reshape(h, w, 4).astype(np.float32)
    a = a[:h // 2 * 2, :w // 2 * 2].reshape(h // 2, 2, w // 2, 2, 4)
    rgb = (a[..., :3] * a[..., 3:4]).sum(axis=(1, 3)) / np.maximum(a[..., 3:4].sum(axis=(1, 3)), 1e-3)
    al = a[..., 3].mean(axis=(1, 3))
    return w // 2, h // 2, np.concatenate([rgb, al[..., None]], 2).clip(0, 255).astype(np.uint8).tobytes()

def pause_assets():
    """ui/<screen>.t3x + ui/<screen>.lay per PAUSE_SCREENS, ui/p_bg.t3x, ui/p_icons.t3x (item icon per kind, group 35
    TPL 0, 32x32) and item/recipes.bin.
    .lay 'CLAY': u32 n; n x {name[16], s32 image (-1 none), u16 frames, u16 visible, u16 group, u16 key count,
                             f32 x, y, pivot x, pivot y, scale x, scale y, alpha, rotation degrees (key 16),
                             first key's x} (x = last key; one key per 60 Hz frame) in canvas/2 units,
                             drawn in order.
    recipes.bin 'CRCP': u32 n tabs; per tab u32 count, u32 recipe[count]; u32 n recipes; n x {s32 result kind,
                        s32 ingredient[5]}; then u8 stack[414] (item row field 4 >> 24),
                        u8 fullness[414], u8 hydration[414], u8 edible[414] (row fields 8, 9, 11)."""
    import cae, dol
    d = read("Game2D/ENG/Game2D.bin")
    gs = wiiarc.parse(d, wiiarc.parse(d)[0][1])
    def sheet(name, images, fmt="rgba8888"):
        t3s = os.path.join(TMP, name + ".t3s")
        with open(t3s, "w") as f:
            f.write("--atlas -f %s -z auto --border edge\n" % fmt)
            for i, (w, h, px) in enumerate(images):
                png = os.path.join(TMP, "%s_%03d.png" % (name, i))
                tpl.write_png(png, w, h, px)
                f.write(os.path.basename(png) + "\n")
        tex3ds(["-i", t3s], os.path.join(OUT, "ui", name + ".t3x"))
    for name, groups in PAUSE_SCREENS.items():
        images, els = [], []
        for gi in groups:
            g = wiiarc.parse(d, gs[gi][1])
            tpls = [o for _, o, _ in g if d[o:o + 4] == b"WII\0"][0]
            first = []
            for _, to, _ in wiiarc.parse(d, tpls):
                ims = list(tpl.images(d, to)) if gi not in (0, 35) else list(tpl.images(d, to))[:1]  # icons: own sheet; P_BG: the island
                first.append((len(images), len(ims)))
                images += [_half(w, h, px) for w, h, _, px in ims]
            for e in cae.parse(d, [o for _, o, _ in g if d[o:o + 4] == b"CAE_"][0]):
                if gi == 6 and e["name"] not in PAUSE_TITLE_KEEP:
                    continue
                k = e["keys"][-1] if e["keys"] else {}
                img, nf = first[e["tex"]] if e["tex"] < len(first) else (-1, 0)
                els.append((k.get(12, 0), e["name"], img, nf, bool(k), gi, k.get(8, 0) / 2, k.get(9, 0) / 2,
                            k.get(6, 0) / 2, k.get(7, 0) / 2, k.get(14, 1), k.get(15, 1), k.get(24, 255), k.get(16, 0),
                            e["keys"][0].get(8, 0) / 2 if e["keys"] else 0, len(e["keys"])))
        if name == "p_item":  # Campfire (CysPauseFire) / Key Items titles: group 6 TPLs where the bag's PI_TITLE_ITEM sits, hidden
            g6 = wiiarc.parse(d, gs[6][1])
            t6 = wiiarc.parse(d, [o for _, o, _ in g6 if d[o:o + 4] == b"WII\0"][0])
            ti = next(e for e in els if e[1] == "PI_TITLE_ITEM")
            for tname, tix in (("F_TITLE_FIRE", PAUSE_FIRE_TITLE), ("PT_TITLE_TREASU", PAUSE_KEY_TITLE), ("CO_TITLE_COOKIN", PAUSE_COOK_TITLE)):
                w, h, _, px = list(tpl.images(d, t6[tix][1]))[0]
                images.append(_half(w, h, px))
                els.append(ti[:1] + (tname, len(images) - 1, 1, False) + ti[5:8] + (w / 4, h / 4) + ti[10:])
        if name == "p_make":  # the building projects' title (CysPauseDaiku, group 6 DA_TITLE_DAIKU), hidden
            g6 = wiiarc.parse(d, gs[6][1])
            t6 = wiiarc.parse(d, [o for _, o, _ in g6 if d[o:o + 4] == b"WII\0"][0])
            w, h, _, px = list(tpl.images(d, t6[PAUSE_BUILD_TITLE][1]))[0]
            ti = next(e for e in els if e[1] == "PM_TITLE_MAKE")
            images.append(_half(w, h, px))
            els.append(ti[:1] + ("DA_TITLE_DAIKU", len(images) - 1, 1, False) + ti[5:8] + (w / 4, h / 4) + ti[10:])
        if name == "p_make":  # group 42's own title frame 0 is untranslated: the ENG title is group 6 PM_TITLE_MAKE02
            g6 = wiiarc.parse(d, gs[6][1])
            t6 = wiiarc.parse(d, [o for _, o, _ in g6 if d[o:o + 4] == b"WII\0"][0])
            w, h, _, px = list(tpl.images(d, t6[PAUSE_MAKE_TITLE][1]))[0]
            images.append(_half(w, h, px))
            els = [e if e[1] != "PM_TITLE_MAKE" else e[:2] + (len(images) - 1, 1) + e[4:8] + (w / 4, h / 4) + e[10:]
                   for e in els]
        els.sort(key=lambda t: -t[0])  # higher priority value drawn first (behind)
        sheet(name, images)
        with open(os.path.join(OUT, "ui", name + ".lay"), "wb") as f:
            f.write(b"CLAY" + struct.pack("<I", len(els)))
            for _, n, img, nf, vis, gi, *v in els:
                f.write(n.encode("ascii")[:15].ljust(16, b"\0") + struct.pack("<iHHHH9f", img, nf, vis, gi, min(v[9], 65535), *v[:9]))
    g = wiiarc.parse(d, gs[35][1])
    to = wiiarc.parse(d, [o for _, o, _ in g if d[o:o + 4] == b"WII\0"][0])[0][1]
    icons = [_half(w, h, px) for w, h, _, px in tpl.images(d, to)]
    sheet("p_icons", icons, "rgba5551")
    # Touch-screen Menu button: the pause menu's own title bar (group 6: stretched bar, its mirrored right cap, the two
    # plaques and "Menu") composited at their resting keys into one 256 x 64 image (canvas y 113..177)
    import numpy as np
    g6 = wiiarc.parse(d, gs[6][1])
    t6 = [list(tpl.images(d, to))[0] for _, to, _ in wiiarc.parse(d, [o for _, o, _ in g6 if d[o:o + 4] == b"WII\0"][0])]
    els6 = [e for e in cae.parse(d, [o for _, o, _ in g6 if d[o:o + 4] == b"CAE_"][0]) if e["name"] in PAUSE_TITLE_KEEP and e["keys"]]
    canvas = np.zeros((64, 256, 4), np.float32)
    for e in sorted(els6, key=lambda e: -e["keys"][-1].get(12, 0)):  # larger priority value further back
        k = e["keys"][-1]; w, h, _, px = t6[e["tex"]]
        src = np.frombuffer(px, np.uint8).reshape(h, w, 4).astype(np.float32)
        if e["name"] == "P_TITLE_MENU":  # its texture is the lettering on an opaque white card: key the card out (user: white box)
            src[src[..., :3].min(axis=2) > 235, 3] = 0  # shortcut: the Wii blend that hides the card is not traced
        sx, sy = k.get(14, 1), k.get(15, 1)
        x0 = k[8] - k[6] * sx; y0 = k[9] - k[7] * sy - 113
        xs, ys = sorted((x0, x0 + w * sx)), sorted((y0, y0 + h * sy))
        for yy in range(max(0, int(ys[0])), min(64, int(np.ceil(ys[1])))):
            for xx in range(max(0, int(xs[0])), min(256, int(np.ceil(xs[1])))):
                u, v = int((xx + 0.5 - x0) / sx), int((yy + 0.5 - y0) / sy)  # nearest texel (mirrored when scale < 0)
                if 0 <= u < w and 0 <= v < h:
                    s = src[v, u]; a = s[3] / 255
                    canvas[yy, xx, :3] = canvas[yy, xx, :3] * (1 - a) + s[:3] * a
                    canvas[yy, xx, 3] = max(canvas[yy, xx, 3], s[3])
    sheet("btn_menu", [(256, 64, canvas.clip(0, 255).astype(np.uint8).tobytes())])
    # Context icons (Game2D/ENG/Cmn2D.bin group 2 TPLs, the pointer/action icons): A button, grab hand, palm, Hobo.
    # shortcut: which icon goes with which action is read off the art; the CtuSearchIconMng selection is not traced.
    c = read("Game2D/ENG/Cmn2D.bin")
    cg = wiiarc.parse(c, wiiarc.parse(c)[2][1])
    cims = [im for _, to, _ in wiiarc.parse(c, [o for _, o, _ in cg if c[o:o + 4] == b"WII\0"][0]) if c[to:to + 4] == b"\x00\x20\xaf\x30" for im in tpl.images(c, to)]
    sheet("ctx", [(w, h, px) for w, h, _, px in (cims[i] for i in CONTEXT_ICONS)])
    dd = dol.Dol(os.path.join(ROOT, "original_assets", "extracted", "DATA", "sys", "main.dol"))
    out = bytearray(b"CRCP" + struct.pack("<I", len(MAKE_TABS)))
    for t in MAKE_TABS:
        out += struct.pack("<I%dI" % len(t), len(t), *t)
    out += struct.pack("<I", RECIPE_COUNT)
    for r in range(RECIPE_COUNT):
        rec = struct.unpack(">8i", dd.read(DOL_RECIPES + r * 0x20, 0x20))
        out += struct.pack("<6i", rec[2], *rec[3:8])
    stack = [dd.u32(DOL_ITEM_ROWS + k * 0x34 + 16)[0] >> 24 for k in range(414)]
    out += bytes(stack)
    # eating (FUN_8006f6e8 -> FUN_8006e6bc): row field 8 -> fullness, field 9 -> hydration; field 11 = 1 on exactly the
    # items eaten/drunk raw (coconut, fruit, water bottles, medicines; 0 on raw fish, seaweed, empty bottles)
    for f in (8, 9, 11):
        out += bytes(min(max(dd.u32(DOL_ITEM_ROWS + k * 0x34 + f * 4)[0], 0), 255) for k in range(414))
    open(os.path.join(OUT, "item", "recipes.bin"), "wb").write(out)
    cook_data(dd)
    # ui/save.txt: the save screen's strings from the Cmn2D.bin string lists, one per line ('|' = line break):
    # No Data, Day %3d, Select data., %02d %s, Aidan, OK to save data?, OK to overwrite data?, Saving..., Yes, No
    def cstr(anchor, n):
        p = c.index(anchor)
        return [w.decode("latin1") for w in c[p:p + 400].split(b"\0") if w][:n]
    words = cstr(b"No Data\0Day %3d\0", 4) + cstr(b"Aidan\0Lucy\0", 1) + [cstr(b"OK to save data?\0", 4)[i] for i in (0, 1, 3)] + cstr(b"Gorilla\0Yes\0", 3)[1:] \
            + cstr(b"Back\0\0OK\0\0Arrange\0", 2)[::-1] + cstr(b"Shelf\0Close\0", 2)[1:] \
            + [cstr(b"OK to save data?\0", 5)[i] for i in (2, 4)]  # hint bar: OK, Back, Close; then load: ask, Loading.
    with open(os.path.join(OUT, "ui", "save.txt"), "w", encoding="latin1") as f:
        f.write("\n".join(w.replace("\n", "|") for w in words) + "\n")
    return {n: len(g) for n, g in PAUSE_SCREENS.items()}, RECIPE_COUNT, len(icons)

def item_days(n=0):
    """romfs:/item/area00_days.bin: per record of area00.bin u8 {days until it first appears (+0x10), days until it
    comes back once taken (+0x12, 0 = never)} (FUN_800c7324, FUN_800788c8, daily FUN_800c42f4)."""
    import dol
    d = dol.Dol(os.path.join(ROOT, "original_assets", "extracted", "DATA", "sys", "main.dol"))
    count, lst = d.u32(DOL_AREA_EVENTS + 16 * n, 2)
    out = bytearray()
    for r in range(count >> 24):
        rec = d.read(lst + r * 0x18, 0x18)
        if struct.unpack_from(">I", rec, 0xc)[0] <= ITEM_EVENT_SPECIAL: out += bytes((rec[0x10], rec[0x12]))
    c = struct.unpack_from("<I", open(os.path.join(OUT, "item", AREA % n + ".bin"), "rb").read(), 4)[0]
    assert len(out) == 2 * c, "area00.bin skipped a record"
    open(os.path.join(OUT, "item", AREA % n + "_days.bin"), "wb").write(out)
    return c

PROJECTS, SUITCASE_RAFT = 0x802b0188, 10  # building projects: 0x68 B each, u8 stages, then per stage {u32 list, ..} (0xc)

def raft_data():
    """romfs:/item/raft.bin: the suitcase raft (project 10): u32 stages; per stage 4 x {s32 count, s32 kind} (-1 = none).
    ui/raft.txt: its name (TextLink section 7 #10); ui/tut_raft.txt: its tutorial (section 0 #52)."""
    import dol
    d = dol.Dol(os.path.join(ROOT, "original_assets", "extracted", "DATA", "sys", "main.dol"))
    at = PROJECTS + SUITCASE_RAFT * 0x68
    n = d.read(at, 1)[0]
    out = bytearray(struct.pack("<I", n))
    for s in range(n):
        p, end = d.u32(at + 8 + s * 0xc)[0], False
        for k in range(4):
            c, kind = d.read(p + 8 * k, 1)[0], struct.unpack(">i", d.read(p + 8 * k + 4, 4))[0]
            end = end or kind == -1
            out += struct.pack("<2i", 0 if end else c, -1 if end else kind)
    open(os.path.join(OUT, "item", "raft.bin"), "wb").write(out)
    with open(os.path.join(OUT, "ui", "raft.txt"), "w", encoding="latin1") as f:
        f.write(item_names(7)[SUITCASE_RAFT] + "\n")
    with open(os.path.join(OUT, "ui", "tut_raft.txt"), "w", encoding="latin1") as f:
        f.write(text_pages(0, 52)[0].rstrip("\n").replace("#ba", "A").replace("\n", "|") + "\n")
    return n

COOK_LISTS, COOK_COUNTS, COOK_GROUPS = 0x802edf30, 0x802b8638, 0x802ecf40  # FUN_8017cbb8 / FUN_8017f1f8
COOK_FACTORS = 0x802b09a8      # f32 per recipe 74.., FUN_8018e4dc: dish value = sum + sum x stars x factor
COOK_RECIPES = range(74, 155)  # category 12 records: 74-124 named dishes per method, 125-154 the generic ones

def cook_data(dd):
    """item/cook.bin 'CCOK' (LE) for cook.c: u8 category[414] (item row field 0), u8 methods[414] (row byte +0x30:
    0x01 Cutting Board .. 0x20 Deep-Frying, FUN_8017beb0); 6 x {u32 n, u32 recipe[n]} per method (Cook00, 01, 03-06);
    9 x {u32 n, s32 kind[n]} ingredient groups 1000-1008; per recipe 74..154: s32 ingredient[5], s32 dish kind (the
    category 9 item whose row field 3 is the recipe); then f32 star factor per recipe 74..154 (0x802b09a8)."""
    rows = [struct.unpack(">13i", dd.read(DOL_ITEM_ROWS + k * 0x34, 0x34)) for k in range(414)]
    out = bytearray(b"CCOK") + bytes(r[0] & 255 for r in rows) + bytes((r[12] >> 24) & 255 for r in rows)
    for m in range(6):
        n = dd.u32(COOK_COUNTS + 4 * m)[0]
        out += struct.pack("<I%dI" % n, n, *dd.u32(dd.u32(COOK_LISTS + 4 * m)[0], n))
    for g in range(1000, 1009):
        p, ks = dd.u32(COOK_GROUPS + 4 * g)[0], []
        while struct.unpack(">i", dd.read(p + 4 * len(ks), 4))[0] != -1:
            ks.append(dd.u32(p + 4 * len(ks))[0])
        out += struct.pack("<I%di" % len(ks), len(ks), *ks)
    for r in COOK_RECIPES:
        rec = struct.unpack(">8i", dd.read(DOL_RECIPES + r * 0x20, 0x20))
        dish = next(k for k, row in enumerate(rows) if row[0] == 9 and row[3] == r)
        out += struct.pack("<6i", *rec[3:8], dish)
    out += struct.pack("<%df" % len(COOK_RECIPES), *struct.unpack(">%df" % len(COOK_RECIPES),
                                                                  dd.read(COOK_FACTORS, 4 * len(COOK_RECIPES))))
    open(os.path.join(OUT, "item", "cook.bin"), "wb").write(out)
    # romfs:/mg/dish/k<kind>.cskn + _NN.t3x: each dish's model, cook/Cooking_%03d.bin by the recipe's sub (FUN_80153a74)
    os.makedirs(os.path.join(OUT, "mg", "dish"), exist_ok=True)
    for r in COOK_RECIPES:
        rec = struct.unpack(">8i", dd.read(DOL_RECIPES + r * 0x20, 0x20))
        dish = next(k for k, row in enumerate(rows) if row[0] == 9 and row[3] == r)
        fn = os.path.join(SRC, "cook", "Cooking_%03d.bin" % rec[1])
        if not os.path.exists(fn): continue
        b = open(fn, "rb").read(); be = wiiarc.parse(b)
        m = next(e for e in be if b[e[1]:e[1] + 4] == b"ZMB ")
        t = next(e for e in be if b[e[1]:e[1] + 4] == b"\x00\x20\xaf\x30")
        zmb.convert_skinned(b[m[1]:m[1] + m[2]], os.path.join(OUT, "mg", "dish", "k%d.cskn" % dish))
        tpl_to_t3x(b, t[1], os.path.join(OUT, "mg", "dish", "k%d" % dish))

# Stage OBJSET_<name>_NN markers (layout entry 2) -> stage model entry holding that object. Entries 11-38 are the
# object models in this order and each model's TPL sits 28 entries later (39-66; sizes pair up with the models).
# shortcut: the name->entry link is read off each model's drawn node name (OBJ_M_/OBJ_N_<name>), not from the stage
# object table at PTR_DAT_802edf70 used by FUN_80036014.
# Only trees, bushes, palms, vines and their ground shadows: camp, fire and suitcase objects are story/state props.
# shortcut: placed rigidly in their bind pose; the sway ZABs (entries 67-71) are not played yet.
STAGE_OBJECTS = {"bush01": 11, "bush02": 12, "lowyashi01": 13, "lowyashi02": 14, "minitree01": 15, "minitree02": 16,
                 "minitree03": 17, "minitree04": 18, "treewall01": 19, "tuta01": 25, "shadow01": 27,  # rolltree01 (26) is drawn on its own: stage_log()
                 "tree01": 29, "yashi01": 31, "yashi02": 32}
# Ground shadows that follow the sun: model entry + its ZAB (Dummy bones sweep the shadow parts across 200 frames, longest
# at frames 0/199 and shortest at ~100, i.e. sunrise -> noon -> sunset). Drawn animated, not baked (source/sunshadow.c).
BUSH_HULL_SCALE = 0.5  # 3DS: bushes / small trees block within half their hull radius
# user: the small bushes and the bush-height minitrees (~27 tall) are walked through (rustle + PC_ACT_GRASS)
WALKTHROUGH_BUSHES = ("bush01", "bush02", "minitree01", "minitree02", "minitree03", "minitree04")
SUN_SHADOWS = {"treeshdw01": (30, 69), "yashisdw01": (33, 70), "yashisdw02": (34, 71)}

# Item tables in main.dol (CkyEventManager / item manager):
#   0x802c3018  u32[26] item count per category; item id = category * 1000 + sub
#   0x802b0af0  0x34-byte item rows, row[1] = sub + 1; kind = index of the row (FUN_8007b524)
#   0x802d4d18  per-area (count << 24, list) pairs, two per area; first = event list of 0x18-byte records
#               (FUN_800782a4): s8 RANDOMOBJSET_ index (-1 = hung on a placed object), char *object node name,
#               u32 flags, u32 item id, u8 +0x13 type
# Item models (item/item.bin, model + TPL pairs) are named by their first texture: category letter A.. + "_%03d" % (sub+1)
# (6040 Coconut -> G_041). Names: Text/ENG/TextLink.bin section 5, one string per kind.
DOL_ITEM_COUNTS, DOL_ITEM_ROWS, DOL_AREA_EVENTS = 0x802c3018, 0x802b0af0, 0x802d4d18
ITEM_EVENT_SPECIAL = 24999  # FUN_800782a4: ids above this are event triggers, not pick-ups

def item_kind(d, iid):
    """FUN_8007b524: item id -> kind (row index in the 0x802b0af0 table)."""
    cnt = d.u32(DOL_ITEM_COUNTS, 26)
    c, sub = divmod(iid, 1000)
    base = sum(cnt[:c])
    for j in range(cnt[c]):
        if d.u32(DOL_ITEM_ROWS + (base + j) * 0x34 + 4)[0] == sub + 1:
            return base + j
    return base

def text_pages(section, entry):
    """Every page of one TextLink entry: the ZMS keeps one offset table per page (table offsets at +0x40, 8 bytes
    apart; entry k at table + k * 8). item_names() reads page 0 of the same entries (its numbering is entry + 4)."""
    b = read("Text/ENG/TextLink.bin")
    _, o, _ = wiiarc.parse(b)[section]
    pages = []
    for j in range(4):
        tb = o + 0x20 + struct.unpack_from(">I", b, o + 0x40 + j * 8)[0]
        so = o + 0x20 + struct.unpack_from(">I", b, tb + entry * 8)[0]
        t = b[so:b.index(b"\0", so)].decode("latin1")
        if t.strip(): pages.append(t)
    return pages

def item_names(section=5):
    """Text/ENG/TextLink.bin section 5: u32 count at 0x28, then (offset, 0) pairs at 0x60, offsets from 0x20."""
    b = read("Text/ENG/TextLink.bin")
    _, o, _ = wiiarc.parse(b)[section]
    n = struct.unpack_from(">I", b, o + 0x28)[0]
    out = []
    for k in range(n):
        so = o + 0x20 + struct.unpack_from(">I", b, o + 0x60 + k * 8)[0]
        out.append(b[so:b.index(b"\0", so)].decode("latin1"))
    return out

def stage_items(a, e, lz, world, n=0):
    """Area 0 pick-ups -> romfs:/item/k<kind>.cmsh (+ textures), romfs:/item/area00.bin, romfs:/item/names.txt.
    'CITM', u32 n; n x { u16 kind, u8 on_object, u8 pad, f32 x, y, z, lift } (LE); lift = rest height above ground.
    Ground items sit on their RANDOMOBJSET_ marker lifted by 0.9 x the model's half height (FUN_80070338, type 3:
    y += [r2-0x7458] * |bound|). shortcut: |bound| is node 1 +0x74 on the Wii; the model's max |y| stands in for it.
    Items hung on objects (coconuts on palms) take the world position of the object's OBJ_<n> node."""
    import dol, re
    d = dol.Dol(os.path.join(ROOT, "original_assets", "extracted", "DATA", "sys", "main.dol"))
    count, lst = d.u32(DOL_AREA_EVENTS + 16 * n, 2)
    count >>= 24
    ib = read("item/item.bin"); ie = wiiarc.parse(ib)
    by_tex = {}
    for i in range(0, len(ie), 2):
        zm = zmb.Zmb(ib[ie[i][1]:ie[i][1] + ie[i][2]])
        if zm.textures:
            by_tex.setdefault(zm.textures[0].lower()[:5], i)  # "G_041.tga" / "C_001_01.tga" -> "g_041"
    os.makedirs(os.path.join(OUT, "item"), exist_ok=True)
    rand = {int(m.group(1)): world[lz.node_index[nn]] for nn in lz.node_index for m in [re.match(r"RANDOMOBJSET_(\d+)$", nn)] if m}
    models, recs = {}, []
    for r in range(count):
        rec = d.read(lst + r * 0x18, 0x18)
        idx = rec[0] if rec[0] != 0xff else -1
        name_p, _, iid = struct.unpack_from(">III", rec, 4)
        if iid > ITEM_EVENT_SPECIAL:
            continue
        kind = item_kind(d, iid)
        c, sub = divmod(iid, 1000)
        key = "%s_%03d" % (chr(ord("a") + c), sub + 1)
        if key not in by_tex:
            print("item %d (%s): no model" % (iid, key)); continue
        if kind not in models:
            mi = by_tex[key]
            zb = ib[ie[mi][1]:ie[mi][1] + ie[mi][2]]
            zmb.convert(zb, os.path.join(OUT, "item", "k%d.cmsh" % kind))
            tpl_to_t3x(ib, ie[mi + 1][1], os.path.join(OUT, "item", "k%d" % kind))
            zm = zmb.Zmb(zb); w = zm.world_matrices()
            models[kind] = max(abs(zmb.xform(w[ni], v[2])[1]) for ni, _, tri in zm.corners() for v in tri)
        if idx >= 0:
            m = rand[idx]
            pos = (m[0][3], m[1][3] + 0.9 * models[kind], m[2][3])
        else:
            nm = d.cstr(name_p)                       # "<object>_<instance>_<OBJ n>", e.g. yashi01_01_02
            obj, node = nm.rsplit("_", 1)
            inst = world[lz.node_index["OBJSET_" + obj]]
            k = area_objects(n)[0][obj.rsplit("_", 1)[0]]
            zm = zmb.Zmb(a[e[k][1]:e[k][1] + e[k][2]])
            mw = zm.world_matrices()[zm.node_index["OBJ_" + node]]
            wm = zmb.mat_mul(inst, mw)
            pos = (wm[0][3], wm[1][3], wm[2][3])
        recs.append(struct.pack("<HBx4f", kind, idx < 0, *pos, 0.9 * models[kind]))
    with open(os.path.join(OUT, "item", AREA % n + ".bin"), "wb") as f:
        f.write(b"CITM" + struct.pack("<I", len(recs)) + b"".join(recs))
    if n: return len(recs), sorted(models)  # the texts below are not per area
    with open(os.path.join(OUT, "item", "names.txt"), "w", encoding="latin1") as f:
        f.write("\n".join(item_names()) + "\n")
    lines = item_names(1)
    with open(os.path.join(OUT, "ui", "msgs.txt"), "w", encoding="latin1") as f:  # one per line, '|' = line break
        f.write("\n".join(lines[i].replace("\n", "|") for i in ITEM_MESSAGES) + "\n")
    # Gameplay start: the first tutorials, then "You got a bag!" (section 2 #21) and "You got Key Item: %s!" (section 2 #0)
    # with the Lighter's name; tutorials are (section 0 #4 moving / A actions, #6 first-person view), Wii button codes -> 3DS names
    got, tut, names = item_names(2), item_names(0), item_names()
    def clean(t):
        t = t.replace("use #bj to look", "use the C-Stick to look")
        t = t.replace("Point the pointer at", "Point the camera at")  # 3DS: aim with the first-person view, no pointer  # 3DS: first-person look is on the C-Stick
        for code, btn in TUTORIAL_BUTTONS.items():
            t = t.replace(code, btn)
        t = t.replace("#cf", chr(1)).replace("#cz", chr(2))  # highlight on / off (source/font.c draws it green)
        t = re.sub(r"#c.", "", t)  # other colour codes are not used by these lines
        return t.strip("\n").replace("\n", "|")
    # one line per message: tutorial pages joined by chr(12) (window with Next / Confirm), got-item lines start with
    # chr(3) (the blue banner, Cmn2D group 3, with the SYS_ITEMGET jingle)
    out = [chr(12).join(clean(p) for p in text_pages(0, i - 4)) for i in START_TUTORIALS]
    out += [chr(3) + clean(t) for t in (got[21], got[0].replace("%s", names[KIND_LIGHTER]))]  # tutorials first, as in the original
    with open(os.path.join(OUT, "ui", "start.txt"), "w", encoding="latin1") as f:
        f.write("\n".join(out) + "\n")
    with open(os.path.join(OUT, "ui", "tut_push.txt"), "w", encoding="latin1") as f:  # section 0 #12: pushing
        f.write(chr(12).join(clean(p.replace("swing #bl\nand #bk to push the object", "press #ba\nrepeatedly to push it"))
                             for p in text_pages(0, 12 - 4)) + "\n")  # 3DS: mash A instead of the two-hand swing
    with open(os.path.join(OUT, "ui", "tut_zl.txt"), "w", encoding="latin1") as f:
        f.write(chr(12).join(clean(p) for p in text_pages(0, ZL_TUTORIAL - 4)) + "\n")
    with open(os.path.join(OUT, "ui", "tut_sleep.txt"), "w", encoding="latin1") as f:  # section 0 #15: sleeping (after 0006)
        f.write(chr(12).join(clean(p) for p in text_pages(0, 15 - 4)) + "\n")
    for name, num in (("tut_cook", 14), ("tut_campfire", 53)):  # section 0: kitchen area, campfire (reference video 26:20)
        with open(os.path.join(OUT, "ui", name + ".txt"), "w", encoding="latin1") as f:
            f.write(chr(12).join(clean(p) for p in text_pages(0, num - 4)) + "\n")
    # Tree-shaking tutorial (section 0 #5), its Wii controller swing rewritten for the 3DS touch-screen minigame
    tt = tut[5].replace("swing #bl and #bk back and\nforth, as if pushing,", "swipe the stylus left and\nright on the touch screen")
    with open(os.path.join(OUT, "ui", "tut_tree.txt"), "w", encoding="latin1") as f:
        f.write(clean(tt) + "\n")
    return len(recs), sorted(models)

CHUNK_CELLS = 8  # 3DS: the island / tree meshes split into an 8 x 8 grid so off-screen chunks are skipped (render.c)

def chunk_cmsh(path, cells=CHUNK_CELLS):
    """Re-batch a static CMSH (non-indexed, VERT = 36 B, position first) by (material batch, grid cell of each
    triangle's centre) and write <path>.box: 'CBOX', u32 n, n x f32[6] (min xyz, max xyz) per new batch, for frustum
    culling. Same file format, same material order, same triangles: nothing changes on screen."""
    d = open(path, "rb").read()
    ver, ntex, nb = struct.unpack_from("<III", d, 4)
    boff = 16 + ntex * 32; voff = boff + nb * 20; V = 36
    verts = d[voff:]
    nv = len(verts) // V
    P = [struct.unpack_from("<3f", verts, i * V) for i in range(nv)]
    x0, x1 = min(q[0] for q in P), max(q[0] for q in P) + 1e-3
    z0, z1 = min(q[2] for q in P), max(q[2] for q in P) + 1e-3
    out_b, out_v, boxes = [], bytearray(), []
    for b in range(nb):
        tex, first, count = struct.unpack_from("<III", d, boff + b * 20)
        mat = d[boff + b * 20 + 12:boff + b * 20 + 20]
        groups = {}
        for t in range(first, first + count, 3):
            cx = (P[t][0] + P[t + 1][0] + P[t + 2][0]) / 3; cz = (P[t][2] + P[t + 1][2] + P[t + 2][2]) / 3
            key = (int((cx - x0) / (x1 - x0) * cells), int((cz - z0) / (z1 - z0) * cells))
            groups.setdefault(key, []).append(t)
        for key in sorted(groups):
            start = len(out_v) // V
            lo, hi = [1e30] * 3, [-1e30] * 3
            for t in groups[key]:
                out_v += verts[t * V:(t + 3) * V]
                for k in range(3):
                    lo = [min(a, c) for a, c in zip(lo, P[t + k])]; hi = [max(a, c) for a, c in zip(hi, P[t + k])]
            out_b.append(struct.pack("<III", tex, start, len(out_v) // V - start) + mat)
            boxes.append(struct.pack("<6f", *lo, *hi))
    with open(path, "wb") as f:
        f.write(d[:4] + struct.pack("<III", ver, ntex, len(out_b)) + d[16:boff] + b"".join(out_b) + bytes(out_v))
    with open(path + ".box", "wb") as f:
        f.write(b"CBOX" + struct.pack("<I", len(boxes)) + b"".join(boxes))
    return nb, len(out_b)

def stage_objects(a, e, lz, world, n=0):
    """Bake every placed OBJSET instance into romfs:/stage/area00_obj.cmsh (+ area00_obj_NN.t3x), same CMSH layout as
    zmb.convert: each object model's geometry posed by its marker's world matrix, batched per (model, material)."""
    import re
    objs, cnt = area_objects(n)
    models, inst = {}, {}
    for nb in lz.nodes:
        m = re.match(r"OBJSET_(.+)_\d+$", lz.node_name(nb))
        if m and m.group(1) in objs:
            inst.setdefault(m.group(1), []).append(world[lz.node_index[lz.node_name(nb)]])
    names, batches, verts, ntex, cols = [], [], bytearray(), 0, []
    # sun-following shadows: skinned model + ZAB + instance matrices ('CINS', u32 n, n x f32[12] rows of the 3x4)
    for nb in lz.nodes:
        m = re.match(r"OBJSET_(.+)_\d+$", lz.node_name(nb))
        if m and m.group(1) in SUN_SHADOWS:
            inst.setdefault(m.group(1), []).append(world[lz.node_index[lz.node_name(nb)]])
    for name, (k, za) in SUN_SHADOWS.items() if n == 0 else ():
        base = os.path.join(OUT, "stage", "shd_" + name)
        zmb.convert_skinned(a[e[k][1]:e[k][1] + e[k][2]], base + ".cskn")
        tpl_to_t3x(a, e[k + cnt][1], base)
        zab.convert(a[e[za][1]:e[za][1] + e[za][2]], os.path.join(OUT, "anim", "shd_" + name + ".canm"))
        with open(base + ".bin", "wb") as f:
            f.write(b"CINS" + struct.pack("<I", len(inst.get(name, []))))
            for w in inst.get(name, []):
                f.write(struct.pack("<12f", *[w[r][c] for r in range(3) for c in range(4)]))
    for name in (b for b in WALKTHROUGH_BUSHES if b in objs):  # drawn and swayed one by one (source/bush.c), no hull
        k = objs[name]
        zm = zmb.Zmb(a[e[k][1]:e[k][1] + e[k][2]]); mw = zm.world_matrices()
        hull = [zmb.xform(mw[ni], v[2]) for ni, mat, tri in zm.corners() if zm.node_name(zm.nodes[ni]).startswith("OBJCOL_") for v in tri]
        base = os.path.join(OUT, "stage", AREA % n + "_bush_" + name)
        zmb.convert_skinned(a[e[k][1]:e[k][1] + e[k][2]], base + ".cskn", skip=("OBJCOL_", "OBJLINE_", "POINTINGBOX"))
        tpl_to_t3x(a, e[k + cnt][1], base)
        with open(base + ".bin", "wb") as f:  # 'CBSH', u32 n, n x {f32 world[12], f32 touch radius (the hull's)}
            f.write(b"CBSH" + struct.pack("<I", len(inst.get(name, []))))
            for w in inst.get(name, []):
                pts = [zmb.xform(w, q) for q in hull] or [(w[0][3], 0, w[2][3])]
                cx, cz = sum(q[0] for q in pts) / len(pts), sum(q[2] for q in pts) / len(pts)
                r = max(((q[0] - cx) ** 2 + (q[2] - cz) ** 2) ** 0.5 for q in pts)
                f.write(struct.pack("<13f", *[w[rr][c] for rr in range(3) for c in range(4)], r))
    for name in sorted(nm for nm in inst if nm in objs and nm not in WALKTHROUGH_BUSHES):
        k = objs[name]
        zm = zmb.Zmb(a[e[k][1]:e[k][1] + e[k][2]])
        mw = zm.world_matrices()
        by_mat, hull = {}, []
        for ni, mat, tri in zm.corners():
            if zm.node_name(zm.nodes[ni]).startswith("OBJCOL_"):
                hull += [zmb.xform(mw[ni], v[2]) for v in tri]
            if not zm.node_name(zm.nodes[ni]).startswith(("OBJ_M_", "OBJ_N_")):
                continue  # OBJCOL_ hulls, OBJLINE_ / POINTINGBOX interaction helpers: not drawn
            by_mat.setdefault(mat, []).extend((mw[ni], v) for v in tri)
        for mat in sorted(by_mat):
            tex, dif, amb = zm.material(mat)
            first = len(verts) // zmb.VERT.size
            for place in inst[name]:
                for m, v in by_mat[mat]:
                    w = zmb.mat_mul(place, m)
                    verts += zmb.VERT.pack(*zmb.xform(w, v[2]), *v[3], *zmb.rotate(w, v[4]), *v[5])
            batches.append(struct.pack("<III4s4s", ntex + tex if tex < len(zm.textures) else tex, first, len(verts) // zmb.VERT.size - first, dif, amb))
        for place in inst[name] if hull else ():
            # OBJCOL_ hull in world space -> vertical cylinder: centre, horizontal radius, height range
            pts = [zmb.xform(place, p) for p in hull]
            cx, cz = sum(p[0] for p in pts) / len(pts), sum(p[2] for p in pts) / len(pts)
            r = max(((p[0] - cx) ** 2 + (p[2] - cz) ** 2) ** 0.5 for p in pts)
            if name.startswith(("bush", "minitree")):  # leafy hulls: only the inner part blocks (user: snagging)
                r *= BUSH_HULL_SCALE
            cols.append(struct.pack("<5f", cx, cz, r, min(p[1] for p in pts), max(p[1] for p in pts)))
        names += zm.textures
        assert tpl_to_t3x(a, e[k + cnt][1], os.path.join(OUT, "stage", AREA % n + "_obj"), start=ntex) == len(zm.textures), name
        ntex += len(zm.textures)
    with open(os.path.join(OUT, "stage", AREA % n + "_obj.cmsh"), "wb") as f:
        f.write(zmb.OUT_MAGIC + struct.pack("<III", 1, ntex, len(batches)))
        for nm in names:
            f.write(nm.encode("ascii", "replace")[:31].ljust(32, b"\0"))
        f.write(b"".join(batches) + verts)
    print(AREA % n, "obj chunks: %d -> %d batches" % chunk_cmsh(os.path.join(OUT, "stage", AREA % n + "_obj.cmsh")))
    # 'COLC', u32 n, n x {f32 x, z, radius, y_min, y_max}: the placed objects' OBJCOL_ hulls as cylinders.
    # shortcut: the Wii resolves against the hull triangles (collision code not traced); a cylinder fits trunks.
    with open(os.path.join(OUT, "stage", AREA % n + "_objcol.bin"), "wb") as f:
        f.write(b"COLC" + struct.pack("<I", len(cols)) + b"".join(cols))
    return len(verts) // zmb.VERT.size // 3, len(batches)

# Story chapter 0 step 0, mode 0 (FUN_801922b0): 7100-7105 on the ship, then Area00 whose event 0 plays 0000.
# In-game story scenes (chapter 0 steps, FUN_8018cab4): 0004 camp spot, 0010 log falls, 0005 nightfall, 0006 campfire
AREA4_SCENES = ["0400", "0401"]  # chapter step 200 (FUN_80190ca8): landing on the Rocky Shoreline, meeting Lucy
INGAME_SCENES = ["0004", "0010", "0005", "0006", "0007", "0008", "0009"]  # 0007: the suitcase on the beach (step 7),
# 0008 / 0009: at the finished raft by night / by day
# Eating after cooking (FUN_8018e4dc): scene "<area><n>C" with n = {5, 4, 3, 2, 1}[stars - 1] (r2-0x4bbc), +10 with
# Lucy. Area 0 (the beach camp): 0001c "Mmm! This is great!" .. 0005c "Definitely leaves something to be desired."
COOK_SCENES = ["0001c", "0002c", "0003c", "0004c", "0005c"]
OPENING_SCENES = ["7100", "7101", "7102", "7103", "7104", "7105", "0000",
                  "0001", "0002"]  # 0001: the first in-game scene (Aidan finds he is hungry), played after the start messages

def window_assets():
    """ui/win.t3x: 0-2 = the tutorial window's 9-slice (Game2D/ENG/Cond2D.bin 0/10 com_serif_select: fill, edge, corner;
    the CAE grows it from scale 0 to 1 over its 11 keys), 3-4 = the got-item banner (Cmn2D.bin group 3 P_WAKU01_OFF_01
    fade end / _02 middle: slides in from x 1200 to 320 while its height scale goes 0 -> 2 over 21 keys).
    5 = the speech window box (Cond2D 0/5 COM_BER_SERIF).
    ui/buttons.txt: "Next", "Confirm" (the Cmn2D.bin string list after the speaker names)."""
    ims = []
    for path, grp in (("Game2D/ENG/Cond2D.bin", (0, 10)), ("Game2D/ENG/Cmn2D.bin", (3,))):
        d = read(path)
        o = 0
        for i in grp:
            o = wiiarc.parse(d, o)[i][1]
        for e in wiiarc.parse(d, o):
            if d[e[1]:e[1] + 4] == b"WII\0":
                ims += [im for _, to, _ in wiiarc.parse(d, e[1]) if d[to:to + 4] == b"\x00\x20\xaf\x30" for im in tpl.images(d, to)]
    # 5 = the speech window box (Cond2D.bin 0/5 COM_BER_SERIF, 1024 x 128: lines with a speaker name tab)
    d = read("Game2D/ENG/Cond2D.bin")
    for e in wiiarc.parse(d, wiiarc.parse(d, wiiarc.parse(d)[0][1])[5][1]):
        if d[e[1]:e[1] + 4] == b"WII\0":
            ims += [im for _, to, _ in wiiarc.parse(d, e[1]) if d[to:to + 4] == b"\x00\x20\xaf\x30" for im in tpl.images(d, to)][1:2]
    w, h, f, px = crop_alpha(*ims[5])  # the box sits in the middle of a transparent 1024 x 128 canvas
    nw, nh, npx = tpl.resize(w, h, px, w // 2, h // 2)
    ims[5] = (nw, nh, f, npx)  # 512 x 64: fits the atlas, drawn ~320 wide
    assert len(ims) == 6, len(ims)
    t3s = os.path.join(TMP, "win.t3s")
    with open(t3s, "w") as f:
        f.write("--atlas -f rgba8888 -z auto --border edge\n")
        for i, (w, h, _, px) in enumerate(ims):
            png = os.path.join(TMP, "win_%02d.png" % i)
            tpl.write_png(png, w, h, px)
            f.write(os.path.basename(png) + "\n")
    tex3ds(["-i", t3s], os.path.join(OUT, "ui", "win.t3x"))
    c = read("Game2D/ENG/Cmn2D.bin")
    p = c.index(b"Gorilla\0Yes\0No\0\0Next\0\0Confirm\0") + len(b"Gorilla\0Yes\0No\0\0")
    words = [w for w in c[p:p + 16].split(b"\0") if w][:2]  # "Next", "Confirm"
    with open(os.path.join(OUT, "ui", "buttons.txt"), "w", encoding="latin1") as f:
        f.write("\n".join(w.decode("latin1") for w in words) + "\n")
    return len(ims)

def palm_bark():
    """ui/bark.t3x: the palm trunk bark, the top-right quarter of the palm texture yashi.tga (Stage/Area00.bin entry
    59, the TPL of yashi01 = entry 31), for the tree-shaking minigame's close-up of the trunk on the touch screen."""
    a = read("Stage/Area00.bin"); e = wiiarc.parse(a)
    w, h, fmt, px = next(tpl.images(a, e[59][1]))
    x0, y0, cw, ch = w // 2, 0, w // 2, h // 2
    crop = b"".join(bytes(px[((y0 + y) * w + x0) * 4:((y0 + y) * w + x0 + cw) * 4]) for y in range(ch))
    png = os.path.join(TMP, "bark.png")
    tpl.write_png(png, cw, ch, crop)
    tex3ds(["-f", "rgba8888", "-z", "auto", png], os.path.join(OUT, "ui", "bark.t3x"))
    # ui/bark1.t3x: the broadleaf tree's trunk trmiki01.tga (tree01 = entry 29, TPL entry 57 image 1), for the trees
    # that drop twigs
    w, h, fmt, px = list(tpl.images(a, e[57][1]))[1]
    png = os.path.join(TMP, "bark1.png")
    tpl.write_png(png, w, h, px)
    tex3ds(["-f", "rgba8888", "-z", "auto", png], os.path.join(OUT, "ui", "bark1.t3x"))
    return cw, ch

def noclimb_zones():
    """romfs:/stage/area00_noclimb.bin: 'CNCL', u32 n, n x f32 {min xyz, max xyz}: the world bounds of each pushable
    log (OBJSET_rolltree01_*, model entry 26; its push animation is ZAB entry 68). The cliff under it is reached by
    pushing the log down, not by climbing."""
    a = read("Stage/Area00.bin"); e = wiiarc.parse(a)
    lz = zmb.Zmb(a[e[2][1]:e[2][1] + e[2][2]]); w = lz.world_matrices()
    z = zmb.Zmb(a[e[26][1]:e[26][1] + e[26][2]]); mw = z.world_matrices()
    boxes = []
    for nm, i in lz.node_index.items():
        if nm.startswith("OBJSET_rolltree01_"):
            pts = [zmb.xform(zmb.mat_mul(w[i], mw[ni]), v[2]) for ni, _, tri in z.corners() for v in tri]
            boxes.append([min(p[c] for p in pts) for c in range(3)] + [max(p[c] for p in pts) for c in range(3)])
    with open(os.path.join(OUT, "stage", "area00_noclimb.bin"), "wb") as f:
        f.write(b"CNCL" + struct.pack("<I", len(boxes)) + b"".join(struct.pack("<6f", *b) for b in boxes))
    return len(boxes)

def pointing_names():
    """ui/objnames.txt: the first-person pointing labels, English row of the main.dol table 0x802eedd8 (7 per
    language; the stage loader FUN_80066b94 matches each object's Japanese name, table 0x802eedb8, to its index):
    0 Tree, 1 Coconut Tree, 2 ???, 3 Monolith?, 4 Mast, 5 Bamboo, 6 Grimy Mural."""
    from dol import Dol
    d = Dol(os.path.join(SRC, "..", "sys", "main.dol"))
    names = [d.cstr(d.u32(0x802eedd8 + 4 * k)[0]) for k in range(7)]
    with open(os.path.join(OUT, "ui", "objnames.txt"), "w", encoding="latin1") as f:
        f.write("\n".join(names) + "\n")
    return names

def stage_log():
    """The pushable log, drawn on its own so it can roll: romfs:/stage/log.cskn (+ log_NN.t3x; rolltree01 = Area00
    entry 26, TPL entry 54), romfs:/anim/log_roll.canm (entry 68: OBJ_M_rolltree01, 200 frames, the cliff top to the
    beach) and romfs:/stage/log.bin ('CLOG', 12 f32: the OBJSET_rolltree01_01 world matrix, rows of 4)."""
    a = read("Stage/Area00.bin"); e = wiiarc.parse(a)
    zmb.convert_skinned(a[e[26][1]:e[26][1] + e[26][2]], os.path.join(OUT, "stage", "log.cskn"))
    tpl_to_t3x(a, e[26 + 28][1], os.path.join(OUT, "stage", "log"))
    zab.convert(a[e[68][1]:e[68][1] + e[68][2]], os.path.join(OUT, "anim", "log_roll.canm"))
    lz = zmb.Zmb(a[e[2][1]:e[2][1] + e[2][2]]); w = lz.world_matrices()
    m = w[lz.node_index["OBJSET_rolltree01_01"]]
    with open(os.path.join(OUT, "stage", "log.bin"), "wb") as f:
        f.write(b"CLOG" + struct.pack("<12f", *[m[r][c] for r in range(3) for c in range(4)]))
    return [round(m[r][3], 1) for r in range(3)]

def sea_uv_scroll(n=0):
    """romfs:/stage/area00_sea.uvs: per sea batch (convert_skinned order = sorted material ids, sub-passes 1000+) the
    material texture scroll the Wii applies in FUN_801cc1a8: 'CUVS', u32 n; n x {f32 su, sv, u32 nkeys, 4 x {f32 t,
    u, v}}. su / sv (material +0x20 / +0x24) move the offset by speed x 60 Hz ticks each frame; a key table
    (+0x38 count, +0x3c pointer, 16-B keys {t s, u, v, flags}) loops over its time span and replaces the scroll."""
    a = read(stage_file(n)); e = wiiarc.parse(a)
    z = a[e[3][1]:e[3][1] + e[3][2]]
    zm = zmb.Zmb(z)
    u32 = lambda o: struct.unpack_from(">I", z, o)[0]
    f32 = lambda o: struct.unpack_from(">f", z, o)[0]
    ms = u32(0x1c)
    stride = 0x50 if f32(ms + 4) >= 3.0 else 0x38
    def mat_rec(m):
        if m >= zmb.SUB_MATERIAL_BASE:
            return struct.pack("<2fI12f", 0.0, 0.0, 0, *([0.0] * 12))
        b = u32(ms + 8) + m * stride
        su, sv = f32(b + 0x20), f32(b + 0x24)
        nk, kp = (u32(b + 0x38), u32(b + 0x3c)) if stride == 0x50 else (0, 0)
        nk = nk if kp else 0
        keys = [struct.unpack_from(">3f", z, kp + k * 16) for k in range(min(nk, 4))]
        keys += [(0.0, 0.0, 0.0)] * (4 - len(keys))
        return struct.pack("<2fI12f", su, sv, min(nk, 4), *[v for k in keys for v in k])
    mats = sorted({mat for _, mat, _ in zm.corners()})
    with open(os.path.join(OUT, "stage", AREA % n + "_sea.uvs"), "wb") as f:
        f.write(b"CUVS" + struct.pack("<I", len(mats)) + b"".join(mat_rec(m) for m in mats))
    return mats

def dig_assets():
    """Buried-item digging (CMiniGameSearch, minigame/MG_Search.bin).
    romfs:/item/area00_dig.bin: 'CDIG', u32 n; n x {f32 x, y, z, u32 n_items, u32 kind[9], u8 chance[9], u8 pad[3]}:
      the area's search records (second (count << 24, list) pair of 0x802d4d18, 0x38 B each, read by FUN_8007b6b0:
      s8 RANDOMOBJSET_ index, u8 n, u32 item id[10], u8 chance[10]) placed at their RANDOMOBJSET_ markers (the
      type-7 event 25001 records of the event list). Entry 0 (chance 0) is skipped, the rest are the chance table.
    romfs:/ui/dig.t3x: 0 top sand, 1 sand under it, 2 the dig hole, 3 the bag (MG_Search TPL images 2, 3, 7, 18).
    romfs:/ui/tut_dig.txt: the digging tutorial (TextLink section 0 #8)."""
    from dol import Dol
    d = Dol(os.path.join(SRC, "..", "sys", "main.dol"))
    a = read("Stage/Area00.bin"); e = wiiarc.parse(a)
    lz = zmb.Zmb(a[e[2][1]:e[2][1] + e[2][2]]); world = lz.world_matrices()
    v = d.u32(DOL_AREA_EVENTS, 4)
    recs = []
    for k in range(v[2] >> 24):
        r = d.read(v[3] + k * 0x38, 0x38)
        idx, n = struct.unpack(">bB", r[0:2])
        ids = struct.unpack(">10I", r[4:0x2c]); ch = list(r[0x2c:0x36])
        m = world[lz.node_index["RANDOMOBJSET_%02d" % idx]] if "RANDOMOBJSET_%02d" % idx in lz.node_index else world[lz.node_index["RANDOMOBJSET_%d" % idx]]
        kinds = [item_kind(d, ids[j]) for j in range(1, n)][:9]
        chances = ch[1:n][:9]
        kinds += [0] * (9 - len(kinds)); chances += [0] * (9 - len(chances))
        recs.append(struct.pack("<3fI9I9B3x", m[0][3], m[1][3], m[2][3], min(n - 1, 9), *kinds, *chances))
    with open(os.path.join(OUT, "item", "area00_dig.bin"), "wb") as f:
        f.write(b"CDIG" + struct.pack("<I", len(recs)) + b"".join(recs))
    g = read("minigame/MG_Search.bin")
    ims = []
    def walk(off, depth=0):
        if g[off:off + 4] == b"\x00\x20\xaf\x30":
            ims.extend(tpl.images(g, off)); return
        if depth > 4: return
        try: es = wiiarc.parse(g, off) or []
        except Exception: return
        for en in es:
            if en[1] != off: walk(en[1], depth + 1)
    walk(0)
    pick = [ims[2], ims[3], ims[7], ims[18]]
    t3s = os.path.join(TMP, "dig.t3s")
    with open(t3s, "w") as f:
        f.write("--atlas -f rgba8888 -z auto --border edge\n")
        for j, (w, h, fm, px) in enumerate(pick):
            if w > 256:
                w2, h2, px = tpl.resize(w, h, px, w // 2, h // 2); w, h = w2, h2
            png = os.path.join(TMP, "dig_%02d.png" % j)
            tpl.write_png(png, w, h, px)
            f.write(os.path.basename(png) + "\n")
    tex3ds(["-i", t3s], os.path.join(OUT, "ui", "dig.t3x"))
    # romfs:/ui/dig_sand.bin: the top sand (MG_Search image 2 at half size) tiled over the 320 x 240 touch screen as raw
    # RGBA8, rows top-down: the game rubs its alpha away with a soft brush (source/dig.c)
    w, h, fm, px = ims[2]
    w2, h2, px = tpl.resize(w, h, px, w // 2, h // 2)
    raw = bytearray(320 * 240 * 4)
    for y in range(240):
        for x in range(320):
            o = ((y % h2) * w2 + (x % w2)) * 4
            raw[(y * 320 + x) * 4:(y * 320 + x) * 4 + 4] = px[o:o + 4]
    with open(os.path.join(OUT, "ui", "dig_sand.bin"), "wb") as f:
        f.write(raw)
    # romfs:/ui/dig_brush.bin: the dig stamp (MG_Search image 0: dark blobs on white) as 48 x 48 u8, 255 = full stroke
    bw, bh, bf, bpx = ims[0]
    bw2, bh2, bpx = tpl.resize(bw, bh, bpx, 48, 48)
    with open(os.path.join(OUT, "ui", "dig_brush.bin"), "wb") as f:
        f.write(bytes(255 - bpx[i * 4] for i in range(48 * 48)))
    # the dig spot's own model: event item 25001 (category 25 = 'Z', sub 1 -> Z_002), item/item.bin entries 398 / 399
    it = read("item/item.bin"); ie = wiiarc.parse(it)
    zmb.convert(it[ie[398][1]:ie[398][1] + ie[398][2]], os.path.join(OUT, "item", "dig.cmsh"))
    tpl_to_t3x(it, ie[399][1], os.path.join(OUT, "item", "dig"))
    with open(os.path.join(OUT, "ui", "tut_dig.txt"), "w", encoding="latin1") as f:
        pages = text_pages(0, 8 - 4)
        f.write(chr(12).join(p.replace("#ba", "A").replace("\n", "|") for p in pages) + "\n")
    return len(recs)

def lucy_route(n):
    """romfs:/stage/areaNN_route.bin: the layout's path ROOTMOVE_00 from the marker CHR_02 on (f32 x, y, z per point)."""
    a = read(stage_file(n)); e = wiiarc.parse(a)
    lz = zmb.Zmb(a[e[2][1]:e[2][1] + e[2][2]]); W = lz.world_matrices(); ix = lz.node_index["ROOTMOVE_00"]
    left = {tuple(sum(W[ix][r][k] * c[2][k] for k in range(3)) + W[ix][r][3] for r in range(3))
            for ni, _, tri in lz.corners() if ni == ix for c in tri}
    at = [W[lz.node_index["CHR_02"]][r][3] for r in range(3)]; route = []
    while left:  # its points in walking order: always the nearest next
        at = min(left, key=lambda p: sum((p[k] - at[k]) ** 2 for k in range(3))); left.remove(at); route.append(at)
    with open(os.path.join(OUT, "stage", AREA % n + "_route.bin"), "wb") as f:
        for p in route: f.write(struct.pack("<3f", *p))
    return len(route)

def evboxes(n=0):
    """romfs:/stage/area00_evbox.bin: the stage layout's EVBOX_<id> trigger volumes (collision hits of attribute 4,
    type 2 of 0x802c2114, read by FUN_8006e588): 'CEVB', u32 n; n x {u32 id, f32 min[3], f32 max[3]} world-space
    bounds. Story steps test them by id (FUN_8018cab4: 104 scene 0001, 102 scene 0003, 103 scene 0004, 106 scene 0007);
    STGBOX_<nn> (the ways out: first digit = the area they lead to) are stored as 1000 + nn. 000-002 lie on the camp's bed, fire and kitchen rock."""
    import numpy as np
    a = read(stage_file(n)); e = wiiarc.parse(a)
    lz = zmb.Zmb(a[e[2][1]:e[2][1] + e[2][2]]); W = lz.world_matrices()
    box = {}
    for ni, mat, tri in lz.corners():
        nm = lz.node_name(lz.nodes[ni])
        if not nm.startswith(("EVBOX_", "STGBOX_")):
            continue
        m = np.array(W[ni])
        for c in tri:
            p = m[:3, :3] @ np.array(c[2]) + m[:3, 3]
            b = box.setdefault(ni, [p.copy(), p.copy(), int(nm[6:]) if nm[0] == "E" else 1000 + int(nm[7:])])
            b[0] = np.minimum(b[0], p); b[1] = np.maximum(b[1], p)
    with open(os.path.join(OUT, "stage", AREA % n + "_evbox.bin"), "wb") as f:
        f.write(b"CEVB" + struct.pack("<I", len(box)))
        for lo, hi, ident in box.values():
            f.write(struct.pack("<I6f", ident, *lo, *hi))
    return len(box)

def fire_assets():
    """Fire starting (CMiniGameHiokosi, minigame/MG_Hiokosi.bin + Eng/MG_Hiokosi_lang.bin) -> romfs:/ui/fire.t3x:
    0 "Fire Starting" title, 1 "Start fire.", 2 "Fan flame." (lang TPLs, G_F01_TITLE / G_F_ORDER01 / 02),
    3 stone ground, 4 bark, 5 bark (stick), 6 stick end, 7 tinder leaf, 8 / 9 smoke, 10 ember glow, 11 sparks,
    12 power gauge fill, 13 gauge frame, 14 fire icon (G_POWAER_*), 15.. the fire flipbook (every 2nd of 48 frames).
    MG_Hiokosi TPL order: 0-1 bark, 2-49 fire, 50 sparks, 51 stone, 52 hands skin, 53 leaf, 54-55 smoke, 56 dark,
    57 stick end, 58 glow, 59-62 gauge fill, 63-66 icon, 67 gauge frame."""
    def images(path):
        g = read(path); ims = []
        def walk(off, depth=0):
            if g[off:off + 4] == b"\x00\x20\xaf\x30":
                ims.extend(tpl.images(g, off)); return
            if depth > 5: return
            try: es = wiiarc.parse(g, off) or []
            except Exception: return
            for en in es:
                if en[1] != off: walk(en[1], depth + 1)
        walk(0)
        return ims
    mg, lang = images("minigame/MG_Hiokosi.bin"), images("minigame/Eng/MG_Hiokosi_lang.bin")
    pick = lang[:3] + [mg[k] for k in (51, 0, 1, 57, 53, 54, 55, 58, 50, 59, 67, 63)] + mg[2:50:2]
    t3s = os.path.join(TMP, "fire.t3s")
    with open(t3s, "w") as f:
        f.write("--atlas -f rgba8888 -z auto --border edge\n")
        for j, (w, h, fm, px) in enumerate(pick):
            png = os.path.join(TMP, "fire_%02d.png" % j)
            tpl.write_png(png, w, h, px)
            f.write(os.path.basename(png) + "\n")
    tex3ds(["-i", t3s], os.path.join(OUT, "ui", "fire.t3x"))
    return len(pick)

# Fire starting 3D scene (MG_Hiokosi.bin top entries): model entry -> (name, TPL entry with its textures)
FIRE_MODELS = {11: ("board", 0), 12: ("fire", 1), 14: ("seed", 2), 15: ("floor", 3), 16: ("hands", 4), 18: ("fan", 5),
               20: ("smoke1", 6), 21: ("smoke2", 7), 22: ("soot", 8), 23: ("stick", 9), 26: ("flare", 10)}
FIRE_ANIMS = {13: "fire", 17: "hands", 19: "fan", 24: "stick"}  # ZAB track names match those models' nodes

def fire_models():
    """romfs:/mg/fire/<name>.cskn + <name>_NN.t3x + <name>.canm: the fire-starting minigame's own 3D scene (board,
    rock floor, Aidan's hands, the drill, smoke, soot, ember, leaf fan, flames, flare) and romfs:/mg/fire/cam.bin
    {f32 eye[3], f32 target[3]} from its camera model (entry 25, Camera01 / Camera01.Target)."""
    g = read("minigame/MG_Hiokosi.bin"); es = wiiarc.parse(g)
    out = os.path.join(OUT, "mg", "fire"); os.makedirs(out, exist_ok=True)
    for k, (name, t) in FIRE_MODELS.items():
        n, o, sz = es[k]
        zmb.convert_skinned(g[o:o + sz], os.path.join(out, name + ".cskn"))
        tpl_to_t3x(g, es[t][1], os.path.join(out, name))
    for k, name in FIRE_ANIMS.items():
        n, o, sz = es[k]
        zab.convert(g[o:o + sz], os.path.join(out, name + ".canm"))
    n, o, sz = es[25]
    z = zmb.Zmb(g[o:o + sz]); W = z.world_matrices()
    pos = {z.node_name(nb): [W[j][r][3] for r in range(3)] for j, nb in enumerate(z.nodes)}
    with open(os.path.join(out, "cam.bin"), "wb") as f:
        f.write(struct.pack("<6f", *pos["Camera01"], *pos["Camera01.Target"]))
    return len(FIRE_MODELS)

def cook00_assets():
    """Cutting Board (CMiniGameCook00, minigame/MG_Cook00.bin):
    romfs:/mg/cook00/board.cskn + board_NN.t3x (BG_yuka, the rock slab), knife.cskn / knife_NN.t3x / knife_cut.canm
    (knife.zmb + knife_cut01.zab) and cam.bin {f32 eye[3], target[3]}
    (mg20_cam01 / .Target at rest);
    romfs:/ui/cook00.t3x: 0 title "Cutting Board" (lang title_cook00), 1 order "Cut ingredients!" (lang order),
    2 G_F_KANSEI "Completed", 3 G_F_START (MG_common 004/010, 004/000), 4 gauge left cap C04, 5 middle C05,
    6 right cap C06, 7 cursor C01, 8 marker C02, 9 hit flash C03 (gage250 / gage250_c / cut001 TPLs);
    romfs:/mg/cook00/gauge.bin: 3 sizes (250 / 350 / 500) x {f32 left x, mid x, mid scale x, right x, y} at the
    gageNNN.bin layouts' keys (640 x 480 canvas);
    result plate: romfs:/mg/cook00/comp_cam.bin (mg_cookcomp_cam), leaf.cskn (L_001), romfs:/ui/cookres.t3x
    (result_data: 0 box corner, 1 edge, 2 fill, 3 star off, 4 star on; box x 160-480 y 358-382, stars y 410
    x 220 + 50 i, the result_data layout);
    romfs:/mg/cook/k<kind>.t3x: each ingredient's 640 x 480 picture (MG_Cooking/k/<model>.bin, the item model name
    letter + _%03d), halved to 320 x 240 for the touch screen: the Wii cuts this picture into vertical strips."""
    import cae, dol
    g = read("minigame/MG_Cook00.bin"); es = wiiarc.parse(g)
    out = os.path.join(OUT, "mg", "cook00"); os.makedirs(out, exist_ok=True)
    zmb.convert_skinned(g[es[0][1]:es[0][1] + es[0][2]], os.path.join(out, "board.cskn"))
    tpl_to_t3x(g, es[1][1], os.path.join(out, "board"))
    zmb.convert_skinned(g[es[4][1]:es[4][1] + es[4][2]], os.path.join(out, "knife.cskn"))  # knife + knife_cut01
    tpl_to_t3x(g, es[5][1], os.path.join(out, "knife"))
    zab.convert(g[es[6][1]:es[6][1] + es[6][2]], os.path.join(out, "knife_cut.canm"))
    z = zmb.Zmb(g[es[2][1]:es[2][1] + es[2][2]]); W = z.world_matrices()
    pos = {z.node_name(nb): [W[j][r][3] for r in range(3)] for j, nb in enumerate(z.nodes)}
    with open(os.path.join(out, "cam.bin"), "wb") as f:
        f.write(struct.pack("<6f", *pos["mg20_cam01"], *pos["mg20_cam01.Target"]))
    def lay(o):
        sub = wiiarc.parse(g, o)
        t = [x for _, x, _ in sub if g[x:x + 4] == b"WII\0"][0]
        c = [x for _, x, _ in sub if g[x:x + 4] == b"CAE_"][0]
        return [list(tpl.images(g, oo))[0] for _, oo, _ in wiiarc.parse(g, t)], cae.parse(g, c)
    gauge = wiiarc.parse(g, es[9][1])
    bar, _ = lay(gauge[0][1]); mark, _ = lay(gauge[3][1])
    flash, _ = lay(wiiarc.parse(g, es[12][1])[1][1])
    lang = read("minigame/Eng/MG_Cook00_lang.bin"); le = wiiarc.parse(lang)
    def first_tpl(b, o):
        while b[o:o + 4] != b"\x00\x20\xaf\x30":
            o = wiiarc.parse(b, o)[0][1]
        return list(tpl.images(b, o))[0]
    cm = read("minigame/eng/MG_common.bin"); ce = wiiarc.parse(cm, wiiarc.parse(cm)[4][1])
    pick = [first_tpl(lang, le[0][1]), first_tpl(lang, le[1][1]), first_tpl(cm, ce[10][1]), first_tpl(cm, ce[0][1]),
            bar[1], bar[2], bar[3], bar[0], mark[0], flash[0]]
    t3s = os.path.join(TMP, "cook00.t3s")
    with open(t3s, "w") as f:
        f.write("--atlas -f rgba8888 -z auto --border edge\n")
        for j, (w, h, fm, px) in enumerate(pick):
            png = os.path.join(TMP, "cook00_%02d.png" % j)
            tpl.write_png(png, w, h, px)
            f.write(os.path.basename(png) + "\n")
    tex3ds(["-i", t3s], os.path.join(OUT, "ui", "cook00.t3x"))
    with open(os.path.join(out, "gauge.bin"), "wb") as f:
        for k in range(3):
            _, els = lay(gauge[k][1])
            key = {e["name"]: e["keys"][-1] for e in els if e["keys"]}
            f.write(struct.pack("<5f", key["G_CC_CUT_C04"][8], key["G_CC_CUT_C05"][8], key["G_CC_CUT_C05"].get(14, 1),
                                key["G_CC_CUT_C06"][8], key["G_CC_CUT_C05"][9]))
    # romfs:/ui/tut_cut.txt: the minigame's instructions (MG_common text); 3DS wording: a swipe instead of the swing
    raw = read("minigame/eng/MG_common.bin")
    p0 = raw.index(b"1. Swing the #bk to cut the")
    t = raw[p0:raw.index(b"\0", p0)].decode("latin1").rstrip("\n").replace("Swing the #bk", "Swipe across the food")
    with open(os.path.join(OUT, "ui", "tut_cut.txt"), "w", encoding="latin1") as f:
        f.write(t.replace("\n", "|") + "\n")
    # the result plate (cooking_completion): its camera, the leaf L_001 under the dish, result_data name box + stars
    comp = wiiarc.parse(g, es[13][1])
    cz = zmb.Zmb(g[comp[0][1]:comp[0][1] + comp[0][2]]); W = cz.world_matrices()
    cpos = {cz.node_name(nb): [W[j][r][3] for r in range(3)] for j, nb in enumerate(cz.nodes)}
    cn = [n for n in cpos if n.endswith(".Target")][0]
    with open(os.path.join(out, "comp_cam.bin"), "wb") as f:
        f.write(struct.pack("<6f", *cpos[cn[:-7]], *cpos[cn]))
    leaf = wiiarc.parse(g, es[14][1])
    zmb.convert_skinned(g[leaf[0][1]:leaf[0][1] + leaf[0][2]], os.path.join(out, "leaf.cskn"))
    tpl_to_t3x(g, leaf[1][1], os.path.join(out, "leaf"))
    rd = wiiarc.parse(g, comp[1][1])
    rims = [im for _, oo, _ in wiiarc.parse(g, rd[0][1]) for im in tpl.images(g, oo)]
    t3s = os.path.join(TMP, "cookres.t3s")
    with open(t3s, "w") as f:
        f.write("--atlas -f rgba8888 -z auto --border edge\n")
        for j, (w, h, fm, px) in enumerate(rims):
            png = os.path.join(TMP, "cookres_%02d.png" % j)
            tpl.write_png(png, w, h, px)
            f.write(os.path.basename(png) + "\n")
    tex3ds(["-i", t3s], os.path.join(OUT, "ui", "cookres.t3x"))  # 0-2 box corner / edge / fill, 3 star off, 4 star on
    dd = dol.Dol(os.path.join(ROOT, "original_assets", "extracted", "DATA", "sys", "main.dol"))
    kdir = os.path.join(SRC, "minigame", "MG_Cooking", "k")
    os.makedirs(os.path.join(OUT, "mg", "cook"), exist_ok=True)
    n = 0
    for kind in range(414):
        r = struct.unpack(">2i", dd.read(DOL_ITEM_ROWS + kind * 0x34, 8))
        fn = os.path.join(kdir, "%s_%03d.bin" % (chr(65 + r[0]), r[1]))
        if r[0] < 0 or r[0] > 25 or not os.path.exists(fn): continue
        b = open(fn, "rb").read()
        w, h, fm, px = list(tpl.images(b, wiiarc.parse(b)[0][1]))[0]
        w2, h2, px2 = tpl.resize(w, h, px, w // 2, h // 2)
        png = os.path.join(TMP, "k%d.png" % kind)
        tpl.write_png(png, w2, h2, px2)
        tex3ds(["-f", "rgba8888", "-z", "auto", png], os.path.join(OUT, "mg", "cook", "k%d.t3x" % kind))
        n += 1
    return n

# Food pieces for the pan / grill (MG_Cooking/a) by index, and FUN_800da5e8: item kind -> index (the first match wins)
SOZAI = ["1_1", "1_2", "1_3", "1_4", "2_1", "2_2", "2_3", "2_4", "2_5", "2_6", "2_7", "2_8", "2_9", "3_1", "3_2", "3_3",
         "3_4", "3_5", "3_6", "4_1", "4_2", "5_1", "5_2", "6_1", "6_2", "6_3"]
SOZAI_KINDS = [
    (0, [0x126, 0x128, 0x12a, 0x12b, 0x12c, 0x12d, 0x12e, 0x12f, 0x13c, 0x13d, 0x13e, 0x13f, 0x140, 0x131]),
    (1, [0x119, 0x11a, 0x11b, 0x124, 0x125, 0x127, 0x130, 0x132, 0x133, 0x134, *range(0x136, 0x13c)]),
    (2, [0x123, 0x129, 0x135]), (3, range(0xa0, 0xb5)), (4, [0x7f]), (6, [0x80]), (7, [0x93]), (8, range(0x82, 0x86)),
    (9, [0x8c, 0x8d]), (10, range(0x8f, 0x92)), (11, [0x92]), (12, [0x8e]), (13, [0x95, 0x96]), (14, [0x8a, 0x9a]),
    (15, [0x89]), (16, [0x97]), (17, [0x98]), (18, [0x94, 0x99, 0x122]), (19, [0x81, 0x87]), (20, [0x86]),
    (21, [0x7a, 0x88]), (22, [0x8b]), (23, range(0x71, 0x7a)), (24, [0x9f]), (25, range(0x11c, 0x122))]

def cook01_assets():
    """Grilling (CMiniGameCook01, minigame/MG_Cook01.bin):
    romfs:/mg/cook01/{board, flare, scorch, plate}.cskn + _NN.t3x (BG_yuka, Flare_01, base_koge, Plate = the leaf) and
    cam.bin {f32 eye[3], target[3]} (mg22_cam01);
    romfs:/ui/cook01.t3x: 0 title "Grilling", 1 order (lang), 2 the "!" G_F_EX, 3 the Time frame (MG_common 000/0,
    cropped to its art), 4-6 the time bar's three colour pieces (000/4-6);
    romfs:/mg/sozai/<index><a|b|c>.cskn + _NN.t3x: the food pieces raw / cooked / burnt (MG_Cooking/a/<name>.bin) and
    romfs:/mg/sozai/kinds.bin: u8 index per item kind (255 = none);
    romfs:/ui/tut_grill.txt: the instructions in 3DS wording (a swipe for the Wii Remote's grab and twist)."""
    import dol
    g = read("minigame/MG_Cook01.bin"); es = wiiarc.parse(g)
    out = os.path.join(OUT, "mg", "cook01"); os.makedirs(out, exist_ok=True)
    for name, m, t in (("board", 1, 2), ("flare", 3, 4), ("scorch", 5, 6), ("plate", 8, 9)):
        zmb.convert_skinned(g[es[m][1]:es[m][1] + es[m][2]], os.path.join(out, name + ".cskn"))
        tpl_to_t3x(g, es[t][1], os.path.join(out, name))
    z = zmb.Zmb(g[es[0][1]:es[0][1] + es[0][2]]); W = z.world_matrices()
    pos = {z.node_name(nb): [W[j][r][3] for r in range(3)] for j, nb in enumerate(z.nodes)}
    with open(os.path.join(out, "cam.bin"), "wb") as f:
        f.write(struct.pack("<6f", *pos["mg22_cam01"], *pos["mg22_cam01.Target"]))
    def first_tpl(b, o):
        while b[o:o + 4] != b"\x00\x20\xaf\x30":
            o = wiiarc.parse(b, o)[0][1]
        return list(tpl.images(b, o))
    lang = read("minigame/Eng/MG_Cook01_lang.bin"); le = wiiarc.parse(lang)
    cm = read("minigame/eng/MG_common.bin")
    time = first_tpl(cm, wiiarc.parse(cm)[0][1])
    w, h, fm, px = time[0]
    x0, x1 = 113, 401  # the art's columns in the 512 wide image
    frame = (x1 - x0, h, fm, b"".join(bytes(px[(y * w + x0) * 4:(y * w + x1) * 4]) for y in range(h)))
    pick = [first_tpl(lang, le[0][1])[0], first_tpl(lang, le[1][1])[0], first_tpl(g, es[10][1])[0], frame, *time[4:7]]
    t3s = os.path.join(TMP, "cook01.t3s")
    with open(t3s, "w") as f:
        f.write("--atlas -f rgba8888 -z auto --border edge\n")
        for j, (w, h, fm, px) in enumerate(pick):
            png = os.path.join(TMP, "cook01_%02d.png" % j)
            tpl.write_png(png, w, h, px)
            f.write(os.path.basename(png) + "\n")
    tex3ds(["-i", t3s], os.path.join(OUT, "ui", "cook01.t3x"))
    sz = os.path.join(OUT, "mg", "sozai"); os.makedirs(sz, exist_ok=True)
    for k, name in enumerate(SOZAI):
        b = open(os.path.join(SRC, "minigame", "MG_Cooking", "a", name + ".bin"), "rb").read(); be = wiiarc.parse(b)
        for j in range(3):  # raw, cooked, burnt
            zmb.convert_skinned(b[be[j][1]:be[j][1] + be[j][2]], os.path.join(sz, "%d%s.cskn" % (k, "abc"[j])))
            tpl_to_t3x(b, be[3 + j][1], os.path.join(sz, "%d%s" % (k, "abc"[j])))
    kinds = bytearray(b"\xff" * 414)
    for k, ids in SOZAI_KINDS:
        for i in ids:
            if kinds[i] == 255: kinds[i] = k
    dd = dol.Dol(os.path.join(ROOT, "original_assets", "extracted", "DATA", "sys", "main.dol"))
    for i in range(414):  # every food the Grilling method takes (row byte +0x30 bit 1) must have a piece
        r = struct.unpack(">13I", dd.read(DOL_ITEM_ROWS + i * 0x34, 0x34))
        if r[12] >> 24 & 2 and r[0] in (6, 8, 10) and kinds[i] == 255: print("  no grill piece for item", i)
    open(os.path.join(sz, "kinds.bin"), "wb").write(kinds)
    with open(os.path.join(OUT, "ui", "tut_grill.txt"), "w", encoding="latin1") as f:
        f.write("1. Touch a piece of food|and swipe to turn it over.|2. Swipe it again when the|other side is done to take|it off the grill.\n")
    return len(SOZAI)

CARP_JOBS = {9: 0, 6: 1}  # building job (table 0x802d6fa0, 16 B: s8 tool[5], s8 file[5], .., f32 seconds at 12) -> raft stage

def carp_assets():
    """Building minigame (CMiniGameCarpMix, minigame/MG_CarpMix.bin + MG_CarpMix/<tool>/<file>.bin), the suitcase raft's
    two jobs: saw + tie, saw + pegs.
    romfs:/mg/carp/: ground, shade, saw, hammer, peg .cskn + textures, saw_/hammer_ .canm; piece0 / 1, cut.canm and
    groove00..09 (the saw's part file); beam0 / 1, shadow, rope0..7 (the knots once tied), pull (the rope being pulled) +
    pull8..10.canm; plank; job.bin (LE f32 / s32, see carp.c)."""
    import cae, dol
    d = dol.Dol(os.path.join(ROOT, "original_assets", "extracted", "DATA", "sys", "main.dol"))
    out = os.path.join(OUT, "mg", "carp"); os.makedirs(out, exist_ok=True)
    g = read("minigame/MG_CarpMix.bin"); es = wiiarc.parse(g)
    def part(t, f): return open(os.path.join(SRC, "minigame", "MG_CarpMix", "%02d" % t, "%02d.bin" % f), "rb").read()
    def model(b, e, t, name, skip=()):
        zmb.convert_skinned(b[e[1]:e[1] + e[2]], os.path.join(out, name + ".cskn"), skip=skip)
        if t: tpl_to_t3x(b, t[1], os.path.join(out, name))
    def nodes(b, e):
        z = zmb.Zmb(b[e[1]:e[1] + e[2]]); W = z.world_matrices()
        return [(z.node_name(n), [W[j][r][c] for r in range(3) for c in range(4)]) for j, n in enumerate(z.nodes)]
    model(g, es[4], es[6], "ground"); model(g, es[5], es[7], "shade"); model(g, es[9], es[10], "saw")
    model(g, es[25], es[26], "peg"); model(g, es[27], es[28], "hammer")
    for k, n in ((11, "saw_in"), (12, "saw_out"), (13, "saw_cut"), (14, "saw_cutoff"), (29, "hammer_in"), (30, "hammer_out"),
                 (31, "hammer_up"), (32, "hammer_down")):
        zab.convert(g[es[k][1]:es[k][1] + es[k][2]], os.path.join(out, n + ".canm"))
    jobs = {st: struct.unpack(">12bf", d.read(0x802d6fa0 + job * 16, 16)) for job, st in CARP_JOBS.items()}
    assert [jobs[0][:3], jobs[1][:3]] == [(0, 1, -1), (0, 2, -1)] and jobs[0][5] == jobs[1][5]
    job = bytearray()
    for cam in (0, 1, 3):  # saw, bind, hammer (r2-0x51f0)
        n = nodes(g, es[cam])
        job += struct.pack("<6f", *n[1][1][3::4], *n[2][1][3::4])
    job += struct.pack("<2f", jobs[0][12], jobs[1][12])
    # saw: two pieces, the groove in 10 depths, where the blade starts and ends
    b = part(0, jobs[0][5]); q = wiiarc.parse(b); p, x = wiiarc.parse(b, q[0][1]), wiiarc.parse(b, q[1][1])
    model(b, p[0], p[2], "piece0"); model(b, p[1], p[3], "piece1")
    zab.convert(b[p[4][1]:p[4][1] + p[4][2]], os.path.join(out, "cut.canm"))
    n = nodes(b, x[0]); grooves = [nm for nm, _ in n if re.search(r"_x\d\d$", nm)]
    assert len(grooves) == 10, grooves
    for k, nm in enumerate(grooves):
        model(b, x[0], x[1] if k == 0 else None, "groove%02d" % k, skip=tuple(o for o in grooves if o != nm))
    m = dict(n)
    for e in ("_s", "_e"):
        job += struct.pack("<3f", *next(v for nm, v in m.items() if nm.endswith("_x" + e))[3::4])
    # bind: two beams on the pattern's nodes, the knots (node k = where its rope is pulled, k + n = its mark)
    b = part(1, jobs[0][6]); q = wiiarc.parse(b); so, ro = wiiarc.parse(b, q[0][1]), wiiarc.parse(b, q[1][1])
    pat = wiiarc.parse(b, so[-1][1]); pn = nodes(b, pat[0]); beams = len(so) - 1
    assert beams == 2
    for k in range(beams):
        be = wiiarc.parse(b, so[k][1]); model(b, be[0], be[1], "beam%d" % k)
        job += struct.pack("<12f", *pn[k + 1][1])
    model(b, pat[0], pat[1], "shadow")
    rn = nodes(b, ro[0]); ropes = (len(rn) - 1) // 2; assert ropes == 8, ropes
    seq = d.u32(0x802f5530 + 4 * d.read(0x802da834 + jobs[0][6] - 1, 1)[0])[0]
    for k in range(ropes):
        nm = rn[k + 1][0]
        model(b, ro[0], ro[2] if k == 0 else None, "rope%d" % k, skip=tuple(o for o, _ in rn if o != nm and not o.endswith("_m")))
        anim, way = d.read(seq + 2 * k, 2)
        job += struct.pack("<12f3f2i", *rn[k + 1][1], *rn[k + 1 + ropes][1][3::4], anim, way)
    rope = wiiarc.parse(g, es[16][1]); model(g, rope[0], rope[2], "pull")
    for a in sorted({d.read(seq + 2 * k, 1)[0] for k in range(ropes)}):
        e = rope[4 + a]; zab.convert(g[e[1]:e[1] + e[2]], os.path.join(out, "pull%d.canm" % a))
    # pegs: a beam under three planks, one peg in each
    b = part(2, jobs[1][6]); q = wiiarc.parse(b); pn = nodes(b, q[0]); planks = len(q) - 2; assert planks == 3
    be = wiiarc.parse(b, q[1][1]); model(b, be[0], be[1], "under")
    pl = wiiarc.parse(b, q[2][1]); model(b, pl[0], pl[1], "plank"); peg = nodes(b, pl[0])[2]; assert "nail" in peg[0]
    job += struct.pack("<48f", *[v for k in range(4) for v in pn[k + 1][1]]) + struct.pack("<12f", *peg[1])
    row = d.read(0x802da900 + jobs[1][6] - 1, 1)[0]
    job += struct.pack("<2i", *d.read(0x802da8f4 + row * 2, 2))
    open(os.path.join(out, "job.bin"), "wb").write(job)
    # ui/carp.t3x: 0 title, 1-5 orders (lock on, cut, tie, pegs, insert), 6-8 arrow (shaft, head, ring end), 9 target ring,
    # 10 G_F_FAILED
    ims = []
    def walk(b, o, depth=0):
        if b[o:o + 4] == b"\x00\x20\xaf\x30": ims.extend(tpl.images(b, o)); return
        for e in (wiiarc.parse(b, o) or []) if depth < 5 and b[o:o + 4] == b"WII\0" else []:
            walk(b, e[1], depth + 1)
    walk(read("minigame/Eng/MG_CarpMix_lang.bin"), 0)
    assert len(ims) == 6
    walk(g, es[17][1]); walk(g, es[15][1])
    cm = read("minigame/eng/MG_common.bin"); walk(cm, wiiarc.parse(cm, wiiarc.parse(cm)[4][1])[3][1])
    t3s = os.path.join(TMP, "carp.t3s")
    with open(t3s, "w") as f:
        f.write("--atlas -f rgba8888 -z auto --border edge\n")
        for j, (w, h, fm, px) in enumerate(ims[:11]):
            png = os.path.join(TMP, "carp_%02d.png" % j)
            tpl.write_png(png, w, h, px)
            f.write(os.path.basename(png) + "\n")
    tex3ds(["-i", t3s], os.path.join(OUT, "ui", "carp.t3x"))
    with open(os.path.join(OUT, "ui", "tut_carp.txt"), "w", encoding="latin1") as f:
        f.write("1. Touch the ring and hold.|2. Saw: rub back and forth.|3. Tie: pull the way the|arrow points.|4. Pegs: strike downward.\n")
    return len(job), len(ims)

def cross_assets():
    """Sea crossing on the suitcase raft (CMiniGameIkadaTrunk, minigame/MG_IkadaTrunk.bin; variant 0 of 0x802c52e8).
    romfs:/mg/cross/: sea (bed and near shore), land (the goal's shore), fish + anim, raft, paddle, bag, aidan (without
    the bag on his back, textures chr/chr01), row0-5.canm (stroke / hold / change side, for each side), hobo.canm,
    water.cmsh (batch 0 the reflection picture, 1 the glints, additive), cross.bin (LE: camera eye[3], target[3], raft
    nodes Dummy01 Aidan, 06 Hobo, 07 bag [3] each, s32 bone_Lwepon). ui/cross.t3x: 0 title, 1 "Paddle raft.", 2 "Get
    back on course.", 3 gauge, 4 S, 5 G, 6 marker, 7 G_F_SUCCESS, 8 G_F_FAILED. ui/tut_cross.txt."""
    out = os.path.join(OUT, "mg", "cross"); os.makedirs(out, exist_ok=True)
    g = read("minigame/MG_IkadaTrunk.bin"); es = wiiarc.parse(g)
    ent = lambda i: g[es[i][1]:es[i][1] + es[i][2]]
    sub = lambda i, k: (lambda q: g[q[1]:q[1] + q[2]])(wiiarc.parse(g, es[i][1])[k])
    for name, m, t in (("sea", 3, 2), ("land", 5, 4), ("fish", 15, 14), ("raft", 7, 6), ("paddle", 9, 8), ("bag", 18, 17)):
        zmb.convert_skinned(ent(m), os.path.join(out, name + ".cskn"))
        tpl_to_t3x(g, es[t][1], os.path.join(out, name))
    zab.convert(sub(16, 0), os.path.join(out, "fish.canm")); zab.convert(sub(13, 0), os.path.join(out, "hobo.canm"))
    for k in range(6): zab.convert(sub(10, k), os.path.join(out, "row%d.canm" % k))
    c = read("Character/chr.bin"); ce = wiiarc.parse(c); body = c[ce[0][1]:ce[0][1] + ce[0][2]]
    zmb.convert_skinned(body, os.path.join(out, "aidan.cskn"), switch=CHR01_BAG, skip=("chr_01_bag",))
    # shortcut: the Wii ripples a 70 x 200 water grid (CMgIkadaWater); here a flat sheet with its pictures
    tpl_to_t3x(g, es[1][1], os.path.join(out, "water"))
    q = [(-1, -1), (-1, 1), (1, 1), (-1, -1), (1, 1), (1, -1)]
    with open(os.path.join(out, "water.cmsh"), "wb") as f:
        f.write(zmb.OUT_MAGIC + struct.pack("<III", 1, 3, 2) + b"".join((b"water%d.tga" % k).ljust(32, bytes(1)) for k in range(3)))
        f.write(struct.pack("<III4s4s", 0, 0, 6, bytes([255] * 4), bytes([255, 255, 255, 0])))
        f.write(struct.pack("<III4s4s", 2, 6, 6, bytes([255] * 4), bytes([255, 255, 255, 1])))
        for tile in (None, 64.0):
            for x, z in q:
                x, z = x * 180.0, z * 160.0 - 60.0
                u, v = ((x + 180) / 360, (z + 220) / 320) if tile is None else (x / tile, -z / tile)
                f.write(zmb.VERT.pack(x, 0, z, u, v, 0, 1, 0, 255, 255, 255, 255))
    pos = {}
    for i in (0, 7):
        z = zmb.Zmb(ent(i)); W = z.world_matrices()
        pos.update({z.node_name(n): [W[j][r][3] for r in range(3)] for j, n in enumerate(z.nodes)})
    with open(os.path.join(out, "cross.bin"), "wb") as f:
        for n in ("Camera01", "ikadaCam.Target", "Dummy01", "Dummy06", "Dummy07"): f.write(struct.pack("<3f", *pos[n]))
        f.write(struct.pack("<i", zmb.Zmb(body).node_index["bone_Lwepon"]))
    l = read("minigame/ENG/MG_IkadaTrunk_lang.bin"); cm = read("minigame/eng/MG_common.bin")
    def pic(b, *p):
        o = 0
        for i in p: o = wiiarc.parse(b, o)[i][1]
        return next(tpl.images(b, o))
    ims = [pic(l, 0, 0, 0, 0), pic(l, 1, 0, 0, 0), pic(l, 1, 1, 0, 0)] + [pic(l, 2, 0, 0, k) for k in range(4)] + [pic(cm, 4, k, 0, 0) for k in (2, 3)]
    t3s = os.path.join(TMP, "cross.t3s")
    with open(t3s, "w") as f:
        f.write("--atlas -f rgba8888 -z auto --border edge\n")
        for j, (w, h, fm, px) in enumerate(ims):
            tpl.write_png(os.path.join(TMP, "cross_%02d.png" % j), w, h, px)
            f.write("cross_%02d.png\n" % j)
    tex3ds(["-i", t3s], os.path.join(OUT, "ui", "cross.t3x"))
    with open(os.path.join(OUT, "ui", "tut_cross.txt"), "w", encoding="latin1") as f:  # MG_common's text, the swings as swipes
        f.write("1. Swipe down the touch screen|to paddle the raft toward the|goal.|2. The left half paddles the left|oar, and the right half the right.\n")
    return len(ims)

# The camp's story props (Stage/Area00.bin model entries, TPL 28 later), in the order of romfs:/stage/camp.bin
CAMP_OBJECTS = [("basebed", 20), ("basecamp", 21), ("baserock", 22), ("basefire", 23), ("campfirelig", 37),
                ("iland", 24), ("suitcase", 35), ("suitcase02", 38), ("suitcaseraft", 36)]  # + the island on the horizon ("Land, ho!" in scene 0004), always there

def camp_objects():
    """romfs:/stage/camp_<name>.cskn / _NN.t3x and romfs:/stage/camp.bin ('CCMP', u32 n, n x f32 world[12] row-major
    3x4, then n x f32 hull {x, z, radius, y_min, y_max} (radius 0 = none), the model's OBJCOL_ hull as a vertical
    cylinder like stage_objects) for the camp props placed by the layout's OBJSET_<name>_01 markers. The bed, fire pit and kitchen rock are
    parked at y -300 until the story shows them (object state, FUN_8003a25c); the game drops them onto the ground."""
    a = read("Stage/Area00.bin"); e = wiiarc.parse(a)
    lz = zmb.Zmb(a[e[2][1]:e[2][1] + e[2][2]]); W = lz.world_matrices()
    import numpy as np
    mats, hulls = [], []
    for name, k in CAMP_OBJECTS:
        n, o, sz = e[k]
        zmb.convert_skinned(a[o:o + sz], os.path.join(OUT, "stage", "camp_%s.cskn" % name), skip=("OBJCOL_",))
        tpl_to_t3x(a, e[k + 28][1], os.path.join(OUT, "stage", "camp_%s" % name))
        m = W[lz.node_index["OBJSET_%s_01" % name]]
        mats.append([m[r][c] for r in range(3) for c in range(4)])
        zm = zmb.Zmb(a[o:o + sz]); mw = zm.world_matrices()
        pts = [np.array(m)[:3, :3] @ np.array(zmb.xform(mw[ni], v[2])) + np.array(m)[:3, 3]
               for ni, mat, tri in zm.corners() if zm.node_name(zm.nodes[ni]).startswith("OBJCOL_") for v in tri]
        if pts:
            p = np.array(pts); cx, cz = (p[:, 0].min() + p[:, 0].max()) / 2, (p[:, 2].min() + p[:, 2].max()) / 2
            r = float(np.max(np.hypot(p[:, 0] - cx, p[:, 2] - cz)))
            hulls.append((cx, cz, r, p[:, 1].min(), p[:, 1].max()))
        else:
            hulls.append((0, 0, 0, 0, 0))
    with open(os.path.join(OUT, "stage", "camp.bin"), "wb") as f:
        f.write(b"CCMP" + struct.pack("<I", len(mats)) + b"".join(struct.pack("<12f", *m) for m in mats)
                + b"".join(struct.pack("<5f", *h) for h in hulls))
    print("camp hulls", [tuple(round(float(v), 1) for v in h) for h in hulls])
    return len(mats)

if __name__ == "__main__":
    main()
