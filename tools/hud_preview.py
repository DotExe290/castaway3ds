"""Touch-screen HUD preview: composites the converted Wii art (build/assets/*.png, romfs/ui/*.lay) into 320x240 PNGs
the way source/hud.c + pause.c draw them, so layout changes can be reviewed without running the game.
Run: python tools/hud_preview.py  ->  preview/hud_solo.png, hud_duo.png, hud_solo_night.png, hud_duo_night.png
Layout constants below mirror source/hud.c; keep them in step."""
import os, struct, zlib
import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
A = os.path.join(ROOT, "build", "assets")
SS = 4  # supersampling (stands in for the GPU's linear filtering)

# ---- layout (source/hud.c) ----
STATUS_SCALE = 0.8
HUD_OX, HUD_OY = 8.0 - 42.0, 6.0 - 189.0
SLOT_H = 76.0
INFO_Y = 155.0
BTN_Y, BTN_W, BTN_H = 192.0, 74.0, 44.0
BTN_X = lambda i: 6.0 + i * (BTN_W + 4.0)
MM_CX, MM_CY, MM_MASK, MM_BORDER, MM_SHADOW = 254.0, 62.0, 112.0, 3.0, 2.0
OX = 40.0  # pause canvas centred on the 400-wide top screen
WIN_CORNER = 24.0 * 0.625


def read_png(path):
    d = open(path, "rb").read()
    p, w, h, idat = 8, 0, 0, b""
    while p < len(d):
        n, t = struct.unpack(">I4s", d[p:p + 8])
        if t == b"IHDR": w, h = struct.unpack(">II", d[p + 8:p + 16])
        if t == b"IDAT": idat += d[p + 8:p + 8 + n]
        p += 12 + n
    raw = zlib.decompress(idat)
    rows, bpp, prev = [], 4, bytearray(w * 4)
    for y in range(h):
        f = raw[y * (w * 4 + 1)]; line = bytearray(raw[y * (w * 4 + 1) + 1:(y + 1) * (w * 4 + 1)])
        for x in range(w * 4):
            a = line[x - bpp] if x >= bpp else 0; b = prev[x]; c = prev[x - bpp] if x >= bpp else 0
            if f == 1: line[x] = (line[x] + a) & 255
            elif f == 2: line[x] = (line[x] + b) & 255
            elif f == 3: line[x] = (line[x] + (a + b) // 2) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(bytes(line)); prev = line
    return np.frombuffer(b"".join(rows), np.uint8).reshape(h, w, 4).astype(np.float32)


def write_png(path, img):
    img = np.clip(img, 0, 255).astype(np.uint8); h, w = img.shape[:2]
    raw = b"".join(b"\0" + img[y].tobytes() for y in range(h))
    ch = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + ch(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
                           + ch(b"IDAT", zlib.compress(raw, 6)) + ch(b"IEND", b""))


_cache = {}
def png(name):
    if name not in _cache: _cache[name] = read_png(os.path.join(A, name))
    return _cache[name]


class Canvas:
    def __init__(self):
        self.c = np.zeros((240 * SS, 320 * SS, 4), np.float32); self.c[..., 3] = 255

    def blit(self, img, x, y, w, h, tint=None, rot=0, u0=0.0, v0=0.0, u1=1.0, v1=1.0):
        """img region (u0..u1, v0..v1) drawn into the box (x, y, w, h) in screen px; rot in quarter turns clockwise."""
        if w < 0: img = img[:, ::-1]; u0, u1 = 1 - u1, 1 - u0; x += w; w = -w
        ih, iw = img.shape[:2]
        sub = img[int(v0 * ih):max(int(v0 * ih) + 1, int(round(v1 * ih))), int(u0 * iw):max(int(u0 * iw) + 1, int(round(u1 * iw)))]
        sub = np.rot90(sub, -rot)
        X0, Y0, X1, Y1 = [int(round(t * SS)) for t in (x, y, x + w, y + h)]
        if X1 <= X0 or Y1 <= Y0: return
        sh, sw = sub.shape[:2]
        ys = np.clip(((np.arange(Y0, Y1) + 0.5 - Y0) / (Y1 - Y0) * sh).astype(int), 0, sh - 1)
        xs = np.clip(((np.arange(X0, X1) + 0.5 - X0) / (X1 - X0) * sw).astype(int), 0, sw - 1)
        src = sub[ys][:, xs].copy()
        if tint is not None: src[..., :3] *= np.array(tint[:3], np.float32); src[..., 3] *= tint[3]
        cy0, cx0 = max(Y0, 0), max(X0, 0); cy1, cx1 = min(Y1, self.c.shape[0]), min(X1, self.c.shape[1])
        if cy1 <= cy0 or cx1 <= cx0: return
        src = src[cy0 - Y0:cy1 - Y0, cx0 - X0:cx1 - X0]; a = src[..., 3:] / 255
        dst = self.c[cy0:cy1, cx0:cx1]; dst[..., :3] = src[..., :3] * a + dst[..., :3] * (1 - a)

    def rect(self, x, y, w, h, rgba):
        X0, Y0, X1, Y1 = [int(round(t * SS)) for t in (x, y, x + w, y + h)]
        a = rgba[3] / 255; d = self.c[max(Y0, 0):Y1, max(X0, 0):X1]
        d[..., :3] = np.array(rgba[:3], np.float32) * a + d[..., :3] * (1 - a)

    def out(self):
        h, w = 240, 320
        return self.c.reshape(h, SS, w, SS, 4).mean(axis=(1, 3))


def load_hud_lay():
    d = open(os.path.join(ROOT, "romfs", "ui", "hud.lay"), "rb").read(); n = struct.unpack_from("<I", d, 4)[0]
    return [struct.unpack_from("<I4f", d, 8 + i * 20) for i in range(n)]


def load_pause_lay(name):
    d = open(os.path.join(ROOT, "romfs", "ui", name + ".lay"), "rb").read(); n = struct.unpack_from("<I", d, 4)[0]
    out = []
    for i in range(n):
        o = 8 + i * 64
        nm = d[o:o + 16].split(b"\0")[0].decode()
        img, nf, vis, gi, keys = struct.unpack_from("<iHHHH", d, o + 16)
        x, y, px, py, sx, sy, a, rot, x0 = struct.unpack_from("<9f", d, o + 28)
        out.append(dict(name=nm, img=img, frames=nf, vis=vis, group=gi, x=x, y=y, px=px, py=py, sx=sx, sy=sy, a=a))
    return out


E = dict(HP_EMPTY=0, HP_FILL=1, DRINK_OFF=2, DRINK_ON=3, EAT_OFF=4, EAT_ON=5, VIT_OFF=6, VIT_ON=7, RING=8, RING_SMALL=9,
         VINE=10, DRINK_N=11, EAT_N=15, VIT_N=19, HP_N=23, FACE_M=27, FACE_S=28)


def draw_status(cv, el, st, face, dy):
    """st = (hydration, fullness, stamina, strength)"""
    s = STATUS_SCALE
    def box(i): cx, cy, hw, hh = el[i][1:]; return ((cx - hw + HUD_OX) * s, (cy - hh + HUD_OY) * s + dy, 2 * hw * s, 2 * hh * s)
    def draw(i, frame=0, **k):
        x, y, w, h = box(i); cv.blit(png("hud_%02d.png" % (el[i][0] + frame)), x, y, w, h, **k)
    shown = lambda v: int(v) + (1 if v != int(v) and v > 0 else 0)
    for i in (E["RING"], E["VINE"], E["RING_SMALL"], E["FACE_S"]): draw(i)
    draw(E["FACE_M"], face)
    hp = shown(st[3]); draw(E["HP_EMPTY"])
    x, y, w, h = box(E["HP_FILL"]); fw = hp * 0.94 + 22
    cv.blit(png("hud_%02d.png" % el[E["HP_FILL"]][0]), x, y, w * fw / 128, h, u1=fw / 128)
    for off, on, v in ((E["VIT_OFF"], E["VIT_ON"], st[2]), (E["EAT_OFF"], E["EAT_ON"], st[1]), (E["DRINK_OFF"], E["DRINK_ON"], st[0])):
        draw(off); x, y, w, h = box(on); fh = min(48, shown(v) * 0.32 + 8)
        cv.blit(png("hud_%02d.png" % el[on][0]), x, y + h * (1 - fh / 48), w, h * fh / 48, v0=1 - fh / 48)
    for first, v in ((E["DRINK_N"], st[0]), (E["EAT_N"], st[1]), (E["VIT_N"], st[2]), (E["HP_N"], hp)):
        v = shown(v); dg = (v // 100 % 10, v // 10 % 10, v % 10); sh = (dg[0] != 0, v > 9, True)
        for k in range(3):
            if sh[k]: draw(first + k, dg[k])
        draw(first + 3)


def draw_minimap(cv, px=0.0, pz=0.0, yaw=0.0):
    u0 = (82 - 64) / 512 + px / 2600; v0 = (284 - 64) / 512 + pz / 2600
    x, y, b = MM_CX - MM_MASK / 2, MM_CY - MM_MASK / 2, MM_BORDER
    for i in range(3):
        g = MM_SHADOW - 1 + i
        cv.rect(x - b + MM_SHADOW - g, y - b + MM_SHADOW - g, MM_MASK + 2 * (b + g), MM_MASK + 2 * (b + g), (0, 0, 0, 26))
    cv.rect(x - b, y - b, MM_MASK + 2 * b, MM_MASK + 2 * b, (0x4a, 0x3c, 0x26, 255))
    cv.blit(png("minimap_00.png"), x, y, MM_MASK, MM_MASK, u0=u0, v0=v0, u1=u0 + 0.25, v1=v0 + 0.25)
    mk = png("mmicons_00.png"); cv.blit(mk, MM_CX - mk.shape[1] / 2, MM_CY - mk.shape[0] / 2, mk.shape[1], mk.shape[0])


def win_box(cv, x, y, w, h):
    fill, edge, cor = png("win_00.png"), png("win_01.png"), png("win_02.png")
    c = WIN_CORNER; iw, ih = w - 2 * c, h - 2 * c
    cv.blit(fill, x + c, y + c, iw, ih)
    cv.blit(cor, x, y, c, c, rot=0); cv.blit(cor, x + w - c, y, c, c, rot=1)
    cv.blit(cor, x + w - c, y + h - c, c, c, rot=2); cv.blit(cor, x, y + h - c, c, c, rot=3)
    cv.blit(edge, x + c, y, iw, c, rot=0); cv.blit(edge, x + w - c, y + c, c, ih, rot=1)
    cv.blit(edge, x + c, y + h - c, iw, c, rot=2); cv.blit(edge, x, y + c, c, ih, rot=3)


def pause_el(cv, e, frame, dx, dy):
    im = png("p_hud_%03d.png" % (e["img"] + frame))
    h, w = im.shape[:2]
    l = OX + e["x"] - e["px"] * e["sx"] + (w * e["sx"] if e["sx"] < 0 else 0) + dx
    t = e["y"] - e["py"] * e["sy"] + dy
    cv.blit(im, l, t, w * e["sx"], h * e["sy"], tint=(1, 1, 1, e["a"] / 255))


def pause_info(cv, lay, lx, ly, ddx, ddy, day, hh, mm):
    for e in lay:
        if e["group"] == 8 and e["vis"]: pause_el(cv, e, 0, lx - OX, ly - 96)
    c = (0x1c, 0x14, 0x0c, 150) if not NIGHT[0] else (255, 255, 255, 70)  # Day row backing (pause.c pause_hud_info)
    w, h, x, y = 102, 19, ddx - 4, ddy - 2
    cv.rect(x + h / 2, y, w - h, h, c)
    for k in range(int(h * SS)):  # round ends
        r = h / 2; t = (k + 0.5) / SS - r; half = (r * r - t * t) ** 0.5
        cv.rect(x + r - half, y + r + t - 0.5 / SS, half, 1 / SS, c); cv.rect(x + w - r, y + r + t - 0.5 / SS, half, 1 / SS, c)
    dx, dy = ddx - OX - 19, ddy - 185
    t = [e for e in lay if e["group"] == 7 and e["name"] == "P_TIME_0"]
    for e in lay:
        if e["group"] == 7 and e["name"] in ("P_DATE", "P_COLON"): pause_el(cv, e, 0, dx, dy)
    def digits(v, xmin, xmax):
        d = sorted([e for e in t if xmin <= e["x"] < xmax], key=lambda e: e["x"])
        for i, e in enumerate(d):
            dv = (100, 10, 1)[i + 3 - len(d)]
            if v >= dv or i == len(d) - 1: pause_el(cv, e, v // dv % 10, dx, dy)
    digits(day, 0, 70); digits(hh, 70, 90)
    mins = sorted([e for e in t if e["x"] >= 95], key=lambda e: e["x"])
    if len(mins) == 2: pause_el(cv, mins[0], mm // 10, dx, dy); pause_el(cv, mins[1], mm % 10, dx, dy)


ICON_S, NAME_S = 0.8, 0.8  # tab icon / name scale inside the 44 px buttons
MENU_ICON_GROUP = 14       # which pause tab's icon stands for Menu (11 Rest, 13 Key Items, 14 Back)
MENU_RGB = (90, 200, 230)  # game-font tint for "Menu", matched to the tab names' blue


def font_text(cv, s, cx, y, scale, rgb):
    wid = open(os.path.join(ROOT, "romfs", "ui", "font.wid"), "rb").read()
    adv = lambda ch: (wid[(ord(ch) - 32) * 2 + 1] + 1) * scale
    x = cx - sum(adv(ch) for ch in s) / 2
    for ch in s:
        i = ord(ch) - 32
        if ch != " ":
            g = png("font_%03d.png" % i)
            cv.blit(g, x - wid[i * 2] * scale, y + wid[448 + i] * scale, g.shape[1] * scale, g.shape[0] * scale, tint=(rgb[0] / 255, rgb[1] / 255, rgb[2] / 255, 1))
        x += adv(ch)


def tab_art(cv, icon, name, cx, y):
    """icon over its name, both scaled to sit inside the button frame"""
    cv.blit(icon, cx - icon.shape[1] * ICON_S / 2, y + 5, icon.shape[1] * ICON_S, icon.shape[0] * ICON_S)
    if name is None: return
    ns = min(66 / name.shape[1], NAME_S)
    cv.blit(name, cx - name.shape[1] * ns / 2, y + 6 + icon.shape[0] * ICON_S, name.shape[1] * ns, name.shape[0] * ns)


def tab(cv, lay, t, cx, y):
    grp = (9, 10, 12)[t]
    g = [e for e in lay if e["group"] == grp]
    tab_art(cv, png("p_hud_%03d.png" % g[0]["img"]), png("p_hud_%03d.png" % g[1]["img"]), cx, y)


def menu_tab(cv, lay, cx, y, group=None):
    g = [e for e in lay if e["group"] == (group or MENU_ICON_GROUP)]
    icon = png("p_hud_%03d.png" % g[0]["img"])
    tab_art(cv, icon, None, cx, y)
    font_text(cv, "Menu", cx, y + 6 + icon.shape[0] * ICON_S, 0.55, MENU_RGB)


NIGHT = [False]

def render(lucy, night):
    NIGHT[0] = night
    cv = Canvas(); el = load_hud_lay(); lay = load_pause_lay("p_hud")
    sand = png("common_00.png"); k = 0.75 if night else 0.0
    tint = (1 - k * 0.98, 1 - k * 0.96, 1 - k * 0.88, 1)
    for yy in range(0, 240, sand.shape[0]):
        for xx in range(0, 320, sand.shape[1]): cv.blit(sand, xx, yy, sand.shape[1], sand.shape[0], tint=tint)
    draw_status(cv, el, (72, 55, 80, 85), 0, 0)
    if lucy: draw_status(cv, el, (60, 48, 70, 77), 1, SLOT_H)
    draw_minimap(cv)
    pause_info(cv, lay, 6, INFO_Y, 200, INFO_Y + 16, 2, 14, 20)
    for i in range(4):
        x = BTN_X(i); win_box(cv, x, BTN_Y, BTN_W, BTN_H)
        if i < 3: tab(cv, lay, i, x + BTN_W / 2, BTN_Y)
        else: menu_tab(cv, lay, x + BTN_W / 2, BTN_Y)
    return cv.out()


if __name__ == "__main__":
    os.makedirs(os.path.join(ROOT, "preview"), exist_ok=True)
    for lucy in (False, True):
        for night in (False, True):
            n = "hud_%s%s.png" % ("duo" if lucy else "solo", "_night" if night else "")
            write_png(os.path.join(ROOT, "preview", n), render(lucy, night)); print(n)
    # Menu icon candidates: Rest, Key Items, Back
    cv = Canvas(); cv.rect(0, 0, 320, 240, (60, 50, 40, 255)); lay = load_pause_lay("p_hud")
    for i, g in enumerate((11, 13, 14)):
        win_box(cv, 6 + i * 78, 4, BTN_W, BTN_H); menu_tab(cv, lay, 6 + i * 78 + BTN_W / 2, 4, g)
    write_png(os.path.join(ROOT, "preview", "menu_options.png"), cv.out()[:52, :240])
