"""ZAB animation -> little-endian 'CANM', per the Wii loader FUN_801c6828 and samplers FUN_801d3078/3218/33cc.

ZAB (BE): +0xc u32 track count, +0x10 u32 length in frames; tracks at +0x30, stride 0x40:
  name[0x30] (matched to ZMB node names), +0x34 u32 channel count, +0x3c u32 channel-table offset.
Channel (16 B): u32 type (0 translate, 1 rotate, 2 scale), u32 key size (16/20/16), u32 key count, u32 keys offset.
Key: u32 frame, then xyz (or quaternion xyzw, PSMTXQuat 0x802147f8 order). Frames -> seconds / 60.0 (r2-0x4188).
Output: 'CANM', f32 length_seconds, u32 ntracks; per track {name[48], u32 count[3], u32 offset[3]}
(offsets from file start; channel order T, R, S); keys as f32 {t, x, y, z[, w]}.
"""
import struct

FPS = 60.0

def convert(zab, out_path):
    u32 = lambda o: struct.unpack_from(">I", zab, o)[0]
    ntracks, frames = u32(0xc), u32(0x10)
    head = b"CANM" + struct.pack("<fI", frames / FPS, ntracks)
    keys_base = len(head) + ntracks * (48 + 24)
    keys, tracks = bytearray(), []
    for t in range(ntracks):
        tb = 0x30 + t * 0x40
        counts, offs = [0, 0, 0], [0, 0, 0]
        for c in range(u32(tb + 0x34)):
            cb = u32(tb + 0x3c) + c * 16
            kind, ksize, kcount, koff = (u32(cb + i * 4) for i in range(4))
            nf = 4 if kind == 1 else 3
            assert ksize == 4 + nf * 4, "unexpected ZAB key size"
            counts[kind], offs[kind] = kcount, keys_base + len(keys)
            for k in range(kcount):
                kb = koff + k * ksize
                keys += struct.pack("<f%df" % nf, u32(kb) / FPS, *struct.unpack_from(">%df" % nf, zab, kb + 4))
        tracks.append(zab[tb:tb + 0x30].split(b"\0")[0][:47].ljust(48, b"\0") + struct.pack("<6I", *counts, *offs))
    with open(out_path, "wb") as f:
        f.write(head + b"".join(tracks) + keys)
    return ntracks, frames
