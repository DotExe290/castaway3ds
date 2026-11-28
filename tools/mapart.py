"""Offline minimap art for the 3DS bottom screen, built only from game data.

detailed_map(): the Wii area map (Game2D/areaNN.tpl, flat colours) with each colour region given the matching
in-game surface texture as grain, a relief shade from a per-region height, shoreline foam and deeper water away
from land. The original shapes and palette are kept; this is a 3DS presentation layer, not Wii behaviour.
frame(): the status display's vine wreath with a clean bevelled rim and a hole for the map, plus an inner shadow.
"""
import numpy as np

# Wii map palette (most common CMPR colours) -> region, and a relative height for the relief shade
REGIONS = [  # (name, rgb, height)
    ("sea", (76, 211, 244), 0.00),
    ("shallow", (170, 217, 230), 0.12),
    ("sand", (236, 197, 150), 0.30),
    ("grass", (117, 160, 76), 0.50),
    ("rock", (134, 152, 159), 0.80),
    ("cliff", (74, 103, 111), 1.00),
]
MATCH = 30.0  # colour distance within which a pixel belongs to a region; others (paths, trees) keep their colour


def _blur(a, r):
    k = np.exp(-0.5 * (np.arange(-2 * r, 2 * r + 1) / r) ** 2)
    k /= k.sum()
    for axis in (0, 1):
        a = np.apply_along_axis(lambda v: np.convolve(np.pad(v, 2 * r, mode="edge"), k, "valid"), axis, a)
    return a


def _tile(tex, w, h, scale):
    """Luminance detail of a game texture tiled over w x h at the given scale, mean 0, std 1."""
    tw, th, tpx = tex
    t = np.frombuffer(tpx, np.uint8).reshape(th, tw, 4)[..., :3].astype(np.float32).mean(axis=2)
    ys = (np.arange(h) / scale).astype(int) % th
    xs = (np.arange(w) / scale).astype(int) % tw
    d = t[ys][:, xs]
    return (d - d.mean()) / (d.std() + 1e-6)


def detailed_map(w, h, rgba, textures):
    """textures: {region: (w, h, rgba bytes)} for sand, grass, rock, water."""
    img = np.frombuffer(rgba, np.uint8).reshape(h, w, 4).astype(np.float32)
    rgb = img[..., :3]
    dist = np.stack([np.linalg.norm(rgb - np.array(c, np.float32), axis=2) for _, c, _ in REGIONS])
    region = np.where(dist.min(0) < MATCH, dist.argmin(0), -1)
    names = [n for n, _, _ in REGIONS]
    out = rgb.copy()
    # surface grain from the matching game texture (scaled so one texel ~ one map pixel or finer)
    grain = {"sea": ("water", 0.06), "shallow": ("water", 0.07), "sand": ("sand", 0.10),
             "grass": ("grass", 0.14), "rock": ("rock", 0.14), "cliff": ("rock", 0.12)}
    for i, n in enumerate(names):
        tex, amount = grain[n]
        mask = region == i
        if mask.any():
            out[mask] *= (1.0 + amount * _tile(textures[tex], w, h, 0.5))[mask][:, None]
    # relief: blurred height field lit from the top-left
    height = np.zeros((h, w), np.float32)
    for i, (_, _, hh) in enumerate(REGIONS):
        height[region == i] = hh
    height[region < 0] = 0.5
    hb = _blur(height, 3)
    gy, gx = np.gradient(hb)
    shade = np.clip(1.0 - (gx + gy) * 9.0, 0.7, 1.25)
    out *= shade[..., None]
    # water: deeper blue further from land, foam on the shoreline
    land = ~np.isin(region, [0, 1])
    near = land.copy()
    depth = np.zeros((h, w), np.float32)
    for step in range(1, 25):
        grown = near | np.roll(near, 1, 0) | np.roll(near, -1, 0) | np.roll(near, 1, 1) | np.roll(near, -1, 1)
        depth[grown & ~near] = step
        near = grown
    depth[~near] = 24
    water = ~land
    deep = np.clip(depth / 24.0, 0, 1)[..., None]
    out[water] = (out * (1 - 0.35 * deep) + np.array([20, 70, 140], np.float32) * 0.35 * deep)[water]
    shore = water & (depth <= 2) & (depth > 0)
    out[shore] = out[shore] * 0.55 + 255 * 0.45
    out = np.clip(out, 0, 255).astype(np.uint8)
    return np.dstack([out, img[..., 3].astype(np.uint8)]).tobytes()


def frame(w, h, rgba, scale, hole_r, rim_w):
    """Wreath art scaled about its opaque centre; a bevelled rim (wreath colours) covers its inner vines from
    hole_r to hole_r + rim_w; inside hole_r a soft inner shadow over the map. Returns (size, rgba bytes)."""
    src = np.frombuffer(rgba, np.uint8).reshape(h, w, 4).astype(np.float32)
    ys, xs = np.nonzero(src[..., 3] > 128)
    cx, cy = (xs.min() + xs.max() + 1) / 2, (ys.min() + ys.max() + 1) / 2
    size = int(max(w, h) * scale)
    jj, ii = np.mgrid[0:size, 0:size].astype(np.float32)
    sx = (ii + 0.5 - size / 2) / scale + cx - 0.5
    sy = (jj + 0.5 - size / 2) / scale + cy - 0.5
    x0, y0 = np.floor(sx).astype(int), np.floor(sy).astype(int)
    fx, fy = (sx - x0)[..., None], (sy - y0)[..., None]
    def tap(x, y):
        ok = (x >= 0) & (x < w) & (y >= 0) & (y < h)
        v = src[np.clip(y, 0, h - 1), np.clip(x, 0, w - 1)]
        return v * ok[..., None]
    out = (tap(x0, y0) * (1 - fx) + tap(x0 + 1, y0) * fx) * (1 - fy) + (tap(x0, y0 + 1) * (1 - fx) + tap(x0 + 1, y0 + 1) * fx) * fy
    r = np.hypot(ii + 0.5 - size / 2, jj + 0.5 - size / 2)
    vine = src[src[..., 3] > 200][:, :3]
    dark, light = np.percentile(vine, 15, axis=0), np.percentile(vine, 85, axis=0)
    # rim: bevel from light (outer-top) to dark (inner), opaque, anti-aliased edges
    t = np.clip((r - hole_r) / rim_w, 0, 1)
    ang = np.arctan2(jj + 0.5 - size / 2, ii + 0.5 - size / 2)
    lit = 0.5 + 0.5 * np.cos(ang + 2.35)  # light from the top-left
    rim_rgb = dark + (light - dark) * np.clip(0.35 + 0.45 * lit[..., None] + 0.2 * (1 - np.abs(2 * t[..., None] - 1)), 0, 1)
    rim_a = np.clip(r - hole_r + 0.5, 0, 1) * np.clip(hole_r + rim_w - r + 0.5, 0, 1)
    out[..., :3] = out[..., :3] * (1 - rim_a[..., None]) + rim_rgb * rim_a[..., None]
    out[..., 3] = np.maximum(out[..., 3] * (r > hole_r + rim_w - 0.5), rim_a * 255)
    # inner shadow over the map edge
    inside = r <= hole_r
    sh = np.clip(1 - (hole_r - r) / 6.0, 0, 1) ** 2 * 110 * inside
    out[inside, :3] = 0
    out[inside, 3] = sh[inside]
    return size, np.clip(out, 0, 255).astype(np.uint8).tobytes()



def corner_badge(w, h, rgba, scale, panel_r, panel_rgba):
    """Quarter of the wreath art centred on the image's top-left corner (bottom-right quadrant shows), with a
    translucent panel inside panel_r for the label. Returns (size, rgba bytes)."""
    full, data = frame_art(w, h, rgba, scale)
    c = full // 2
    q = data[c:, c:].copy()
    size = q.shape[0]
    jj, ii = np.mgrid[0:size, 0:size].astype(np.float32)
    r = np.hypot(ii + 0.5, jj + 0.5)
    pa = np.clip(panel_r - r + 0.5, 0, 1)[..., None] * (panel_rgba[3] / 255.0)
    under = q[..., 3:4] / 255.0
    rgb = q[..., :3] * under + np.array(panel_rgba[:3], np.float32) * pa * (1 - under)
    a = under + pa * (1 - under)
    rgb = np.where(a > 0, rgb / np.maximum(a, 1e-6), 0)
    out = np.dstack([rgb, a * 255])
    return size, np.clip(out, 0, 255).astype(np.uint8).tobytes()


def frame_art(w, h, rgba, scale):
    """Wreath art bilinearly scaled about its opaque centre: (size, float array size x size x 4)."""
    src = np.frombuffer(rgba, np.uint8).reshape(h, w, 4).astype(np.float32)
    ys, xs = np.nonzero(src[..., 3] > 128)
    cx, cy = (xs.min() + xs.max() + 1) / 2, (ys.min() + ys.max() + 1) / 2
    size = int(max(w, h) * scale) // 2 * 2
    jj, ii = np.mgrid[0:size, 0:size].astype(np.float32)
    sx = (ii + 0.5 - size / 2) / scale + cx - 0.5
    sy = (jj + 0.5 - size / 2) / scale + cy - 0.5
    x0, y0 = np.floor(sx).astype(int), np.floor(sy).astype(int)
    fx, fy = (sx - x0)[..., None], (sy - y0)[..., None]
    def tap(x, y):
        ok = (x >= 0) & (x < w) & (y >= 0) & (y < h)
        return src[np.clip(y, 0, h - 1), np.clip(x, 0, w - 1)] * ok[..., None]
    return size, (tap(x0, y0) * (1 - fx) + tap(x0 + 1, y0) * fx) * (1 - fy) + (tap(x0, y0 + 1) * (1 - fx) + tap(x0 + 1, y0 + 1) * fx) * fy


def corner_tab(w, h, panel_rgba, vine_rgb, leaf_rgb):
    """Slim top-left tab: translucent panel with a rounded bottom-right corner, edged by two twisted vine strands
    along the bottom and up the right side, with two small leaves (wreath style, drawn procedurally)."""
    jj, ii = np.mgrid[0:h, 0:w].astype(np.float32) + 0.5
    rad = 7.0
    # panel: distance outside a rounded rectangle [0, w-3] x [0, h-3] (rounded bottom-right only)
    cx, cy = np.clip(ii, 0, w - 3 - rad), np.clip(jj, 0, h - 3 - rad)
    d_round = np.hypot(np.maximum(ii - (w - 3 - rad), 0), np.maximum(jj - (h - 3 - rad), 0)) - rad
    inside = np.clip(0.5 - d_round, 0, 1) * (ii < w - 3) * (jj < h - 3) + 0
    inside = np.clip(0.5 - d_round, 0, 1)
    out = np.zeros((h, w, 4), np.float32)
    out[..., :3] = panel_rgba[:3]
    out[..., 3] = inside * panel_rgba[3]
    # vine path along the panel edge: bottom edge then the rounded corner then up the right edge
    t = np.linspace(0, 1, 400)
    L1, L2, L3 = w - 3 - rad, np.pi * rad / 2, h - 3 - rad
    total = L1 + L2 + L3
    pts = []
    for u in t * total:
        if u < L1: x, y, nx, ny = u, h - 3, 0, 1
        elif u < L1 + L2:
            a = (u - L1) / rad
            x, y = (w - 3 - rad) + rad * np.sin(a), (h - 3 - rad) + rad * np.cos(a)
            nx, ny = np.sin(a), np.cos(a)
        else: x, y, nx, ny = w - 3, (h - 3 - rad) - (u - L1 - L2), 1, 0
        pts.append((x, y, nx, ny, u))
    for phase, col in ((0.0, vine_rgb), (np.pi, tuple(int(c * 0.8) for c in vine_rgb))):
        sx = np.array([p[0] + p[2] * 1.4 * np.sin(p[4] / 3.2 + phase) for p in pts])
        sy = np.array([p[1] + p[3] * 1.4 * np.sin(p[4] / 3.2 + phase) for p in pts])
        d = np.min(np.hypot(ii[..., None] - sx, jj[..., None] - sy), axis=2)
        a = np.clip(1.35 - d, 0, 1)
        out[..., :3] = out[..., :3] * (1 - a[..., None]) + np.array(col, np.float32) * a[..., None]
        out[..., 3] = np.maximum(out[..., 3], a * 255)
    for lx, ly, ang in ((w * 0.35, h - 3, -0.6), (w - 3, h * 0.25, 0.9)):  # leaves
        c, s_ = np.cos(ang), np.sin(ang)
        u = (ii - lx) * c + (jj - ly) * s_
        v = -(ii - lx) * s_ + (jj - ly) * c
        a = np.clip(1.0 - ((u / 3.6) ** 2 + (v / 1.6) ** 2), 0, 1) * 1.8
        a = np.clip(a, 0, 1)
        out[..., :3] = out[..., :3] * (1 - a[..., None]) + np.array(leaf_rgb, np.float32) * a[..., None]
        out[..., 3] = np.maximum(out[..., 3], a * 255)
    return np.clip(out, 0, 255).astype(np.uint8).tobytes()

def _paint(out, a, rgb):
    out[..., :3] = out[..., :3] * (1 - a[..., None]) + np.array(rgb, np.float32) * a[..., None]
    out[..., 3] = np.maximum(out[..., 3], a * 255)


def round_button(size, panel_rgba, vine_rgb, leaf_rgb, glyph):
    """Round touch button in the wreath style: translucent brown disc ringed by two twisted vine strands with two
    leaves, and a glyph in the middle. glyph: "bag" (satchel with flap and strap). 3DS presentation art."""
    jj, ii = np.mgrid[0:size, 0:size].astype(np.float32) + 0.5
    c = size / 2.0
    r = np.hypot(ii - c, jj - c)
    R = c - 2.5
    out = np.zeros((size, size, 4), np.float32)
    out[..., :3] = panel_rgba[:3]
    out[..., 3] = np.clip(R - r + 0.5, 0, 1) * panel_rgba[3]
    ang = np.arctan2(jj - c, ii - c)
    for phase, col in ((0.0, vine_rgb), (np.pi, tuple(int(v * 0.8) for v in vine_rgb))):
        t = np.linspace(-np.pi, np.pi, 360)
        rr = R + 1.3 * np.sin(t * 9 + phase)
        sx, sy = c + rr * np.cos(t), c + rr * np.sin(t)
        d = np.min(np.hypot(ii[..., None] - sx, jj[..., None] - sy), axis=2)
        _paint(out, np.clip(1.35 - d, 0, 1), col)
    for la in (-2.4, 0.7):  # leaves on the ring
        lx, ly, cs, sn = c + R * np.cos(la), c + R * np.sin(la), np.cos(la + 1.2), np.sin(la + 1.2)
        u = (ii - lx) * cs + (jj - ly) * sn
        v = -(ii - lx) * sn + (jj - ly) * cs
        _paint(out, np.clip((1.0 - ((u / 4.0) ** 2 + (v / 1.8) ** 2)) * 1.8, 0, 1), leaf_rgb)
    if glyph == "bag":
        k = size / 36.0
        x, y = (ii - c) / k, (jj - c) / k
        # body: rounded box widening slightly towards the bottom
        hw = 8.5 + (y - 1.0) * 0.12
        body = np.clip(np.minimum(hw - np.abs(x), np.minimum(y + 4.0, 9.0 - y)) + 0.5, 0, 1)
        corner = np.clip(3.0 - np.hypot(np.maximum(np.abs(x) - (hw - 3.0), 0), np.maximum(y - 6.0, 0)) + 0.5, 0, 1)
        body = body * np.where((np.abs(x) > hw - 3.0) & (y > 6.0), corner, 1.0)
        _paint(out, body, (0xc8, 0x8a, 0x48))
        _paint(out, body * np.clip(y / 9.0, 0, 1) * 0.35, (0x6a, 0x40, 0x1c))      # shade towards the bottom
        flap = np.clip(np.minimum(hw + 0.6 - np.abs(x), np.minimum(y + 4.6, 1.2 - y - np.abs(x) * 0.18)) + 0.5, 0, 1)
        _paint(out, flap, (0x9a, 0x62, 0x30))
        _paint(out, np.clip(1.6 - np.hypot(x, y - 1.2), 0, 1), (0xf0, 0xd0, 0x70))  # buckle
        loop = np.clip(1.2 - np.abs(np.hypot(x, (y + 4.5) * 1.25) - 5.0), 0, 1) * (y < -4.3)  # strap handle
        _paint(out, loop, (0x6a, 0x40, 0x1c))
    return np.clip(out, 0, 255).astype(np.uint8).tobytes()


if __name__ == "__main__":
    b = np.frombuffer(round_button(36, (0x4a, 0x3c, 0x26, 190), (0x7a, 0x5a, 0x2a), (0x5a, 0xa0, 0x30), "bag"), np.uint8)
    b = b.reshape(36, 36, 4)
    assert b[0, 0, 3] == 0 and b[18, 18, 3] == 255  # transparent corner, opaque glyph centre
    # self-check: a flat sand square stays sand-coloured within the grain amount; frame hole is transparent at centre
    flat = bytes((236, 197, 150, 255)) * (16 * 16)
    tex = (4, 4, bytes(range(64)))
    m = np.frombuffer(detailed_map(16, 16, flat, {"sand": tex, "grass": tex, "rock": tex, "water": tex}), np.uint8)
    assert abs(int(m.reshape(16, 16, 4)[8, 8, 0]) - 236) < 60
    ring = bytes((200, 180, 120, 255)) * (8 * 8)
    s, f = frame(8, 8, ring, 4.0, 12, 2)
    assert np.frombuffer(f, np.uint8).reshape(s, s, 4)[s // 2, s // 2, 3] == 0
    print("mapart self-check ok")
