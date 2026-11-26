"""CAE_WII 2D layout animation (select/*.bin title groups), big-endian.

Header: 'CAE_WII\\0', u16 element count, u16 0, u32 element-table offset.
Element (0x20 B): name[16], u16 texture index, u16, u16, u16, u16, u16, u32 animation-block offset.
Animation block (16 B): u32 0, u32 60, u32 key count, u32 keys offset.
Keys: (f32 id, f32 value) pairs; id 21 ends a key. Ids identified from the data:
  6/7 half width/height, 8/9 centre x/y on a 640x480 canvas, 14/15 scale x/y, 24 alpha (0..255).
  4, 12, 16 also appear (12 on every first key); their meaning is not yet traced in code.
shortcut: id meanings are inferred by matching texture sizes/positions; confirm against the CAE player in main.dol.
"""
import struct

def parse(buf, base):
    assert buf[base:base + 8] == b"CAE_WII\0", "not CAE"
    count, = struct.unpack_from(">H", buf, base + 8)
    table, = struct.unpack_from(">I", buf, base + 12)
    elems = []
    for i in range(count):
        eb = base + table + i * 0x20
        name = buf[eb:eb + 16].split(b"\0")[0].decode("ascii", "replace")
        tex, = struct.unpack_from(">H", buf, eb + 16)
        aoff, = struct.unpack_from(">I", buf, eb + 28)
        _, rate, nkeys, koff = struct.unpack_from(">4I", buf, base + aoff)
        keys, cur, p = [], {}, base + koff
        while len(keys) < nkeys:
            k, v = struct.unpack_from(">ff", buf, p); p += 8
            if not (k == k) or int(k) == 0:  # stream ends with a zero pair (count can exceed the stored keys)
                break
            cur[int(k)] = v
            if int(k) == 21:
                keys.append(dict(cur))  # values persist unless overridden
        elems.append({"name": name, "tex": tex, "rate": rate, "keys": keys})
    return elems
