"""Wii TPL decoder (big-endian) for the three formats Castaway uses: RGB5A3 (5), RGBA8 (6), CMPR (14).
Returns (width, height, rgba bytes). Standard GX tile layouts."""
import struct, zlib

def _rgb5a3(v):
    if v & 0x8000:
        r, g, b = (v >> 10) & 31, (v >> 5) & 31, v & 31
        return (r << 3 | r >> 2, g << 3 | g >> 2, b << 3 | b >> 2, 255)
    a, r, g, b = (v >> 12) & 7, (v >> 8) & 15, (v >> 4) & 15, v & 15
    return (r * 17, g * 17, b * 17, a << 5 | a << 2 | a >> 1)

def _565(v):
    r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
    return (r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2)

def decode(buf, off, w, h, fmt):
    out = bytearray(w * h * 4)
    def put(x, y, px):
        if x < w and y < h:
            i = (y * w + x) * 4
            out[i:i + 4] = bytes(px)
    p = off
    if fmt == 2:  # IA4, 8x4 tiles of bytes: high nibble alpha, low nibble intensity (the Cmn2D font glyphs)
        for ty in range(0, h, 4):
            for tx in range(0, w, 8):
                for y in range(4):
                    for x in range(8):
                        v = buf[p]; p += 1
                        a, i = (v >> 4) * 17, (v & 15) * 17
                        put(tx + x, ty + y, (i, i, i, a))
    elif fmt == 5:  # RGB5A3, 4x4 tiles of u16
        for ty in range(0, h, 4):
            for tx in range(0, w, 4):
                for y in range(4):
                    for x in range(4):
                        put(tx + x, ty + y, _rgb5a3(struct.unpack_from(">H", buf, p)[0])); p += 2
    elif fmt == 6:  # RGBA8, 4x4 tiles: 32 bytes AR then 32 bytes GB
        for ty in range(0, h, 4):
            for tx in range(0, w, 4):
                for i in range(16):
                    a, r = buf[p + i * 2], buf[p + i * 2 + 1]
                    g, b = buf[p + 32 + i * 2], buf[p + 32 + i * 2 + 1]
                    put(tx + (i & 3), ty + (i >> 2), (r, g, b, a))
                p += 64
    elif fmt == 14:  # CMPR: 8x8 tiles of four 4x4 DXT1 blocks
        for ty in range(0, h, 8):
            for tx in range(0, w, 8):
                for sub in range(4):
                    c0, c1, bits = struct.unpack_from(">HHI", buf, p); p += 8
                    a, b = _565(c0), _565(c1)
                    if c0 > c1:
                        pal = [a + (255,), b + (255,),
                               tuple((2 * a[k] + b[k]) // 3 for k in range(3)) + (255,),
                               tuple((a[k] + 2 * b[k]) // 3 for k in range(3)) + (255,)]
                    else:
                        pal = [a + (255,), b + (255,), tuple((a[k] + b[k]) // 2 for k in range(3)) + (255,), (0, 0, 0, 0)]
                    bx, by = tx + (sub & 1) * 4, ty + (sub >> 1) * 4
                    for i in range(16):
                        put(bx + (i & 3), by + (i >> 2), pal[(bits >> (30 - i * 2)) & 3])
    else:
        raise ValueError("unsupported TPL format %d" % fmt)
    return out

def images(buf, base=0):
    """Yield (width, height, fmt, rgba) for each image in a TPL at buf[base:]."""
    assert buf[base:base + 4] == b"\x00\x20\xaf\x30", "not a TPL"
    n, table = struct.unpack_from(">II", buf, base + 4)
    for i in range(n):
        img, _pal = struct.unpack_from(">II", buf, base + table + i * 8)
        h, w, fmt, data = struct.unpack_from(">HHII", buf, base + img)
        yield w, h, fmt, decode(buf, base + data, w, h, fmt)

def downscale(w, h, rgba, limit):
    """Box-filter halve until both sides <= limit (3DS texture budget, CLAUDE.md)."""
    while w > limit or h > limit:
        nw, nh = max(w // 2, 1), max(h // 2, 1)
        out = bytearray(nw * nh * 4)
        for y in range(nh):
            for x in range(nw):
                for c in range(4):
                    s = 0
                    for dy in (0, 1):
                        for dx in (0, 1):
                            s += rgba[((min(y * 2 + dy, h - 1)) * w + min(x * 2 + dx, w - 1)) * 4 + c]
                    out[(y * nw + x) * 4 + c] = s // 4
        w, h, rgba = nw, nh, out
    return w, h, rgba

def bleed(w, h, rgba, passes=4):
    """Copy colour from visible neighbours into fully transparent texels so bilinear filtering and block
    compression do not pull black into decal edges (the 3DS samples differently from GX)."""
    px = bytearray(rgba)
    for _ in range(passes):
        src = bytes(px)
        for y in range(h):
            for x in range(w):
                i = (y * w + x) * 4
                if src[i + 3]:
                    continue
                acc, n = [0, 0, 0], 0
                for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                    xx, yy = x + dx, y + dy
                    if 0 <= xx < w and 0 <= yy < h and src[(yy * w + xx) * 4 + 3]:
                        j = (yy * w + xx) * 4
                        acc = [acc[k] + src[j + k] for k in range(3)]; n += 1
                if n:
                    px[i:i + 3] = bytes(a // n for a in acc)
                    px[i + 3] = 1  # mark as filled for the next pass; reset below
        # only originally transparent texels were touched; keep their alpha at 0
    for i in range(3, len(px), 4):
        if rgba[i] == 0:
            px[i] = 0
    return px

def resize(w, h, rgba, nw, nh):
    """Area-average resample to an arbitrary size (UI art for the 400x240 / 320x240 screens)."""
    out = bytearray(nw * nh * 4)
    for y in range(nh):
        y0, y1 = y * h // nh, max((y + 1) * h // nh, y * h // nh + 1)
        for x in range(nw):
            x0, x1 = x * w // nw, max((x + 1) * w // nw, x * w // nw + 1)
            n = (y1 - y0) * (x1 - x0)
            for c in range(4):
                out[(y * nw + x) * 4 + c] = sum(rgba[(yy * w + xx) * 4 + c] for yy in range(y0, y1) for xx in range(x0, x1)) // n
    return nw, nh, out

def write_png(path, w, h, rgba):
    raw = b"".join(b"\0" + bytes(rgba[y * w * 4:(y + 1) * w * 4]) for y in range(h))
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))

if __name__ == "__main__":
    # self-check: RGB5A3 opaque white and a 4x4 RGBA8 tile round-trip
    assert _rgb5a3(0xFFFF) == (255, 255, 255, 255) and _rgb5a3(0x7000) == (0, 0, 0, 255)
    tile = bytes([255, 10] * 16 + [20, 30] * 16)
    assert decode(tile, 0, 4, 4, 6)[:4] == bytes([10, 20, 30, 255])
    print("tpl self-check ok")
