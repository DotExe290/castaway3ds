"""TSB scene script (big-endian), per CttScene init FUN_8010708c and cut builder FUN_8010b5b4.

Header: 'TSB\\0', f32 version; sub-header at +0x10:
  +0 u32 cut-table offset, +4 u32 model-list offset, +8 u16 cut count, +0xa u16 model count,
  +0xc u16 sound-bank count, +0xe u8 scene-sound flag, +0x10 colour block offset, +0x14 u32 offset.
Cut table entry (8 B): u32 offset, u8 track count.
Track entry (8 B): u32 offset, u8 a, u8 b, u8 type, u8 c.
Track types: 0 Root, 1 Mdl, 2 Eff, 3 Msg, 4 Cam, 5 Fade, 6 Snd, 7 Light.
"""
import struct

TYPES = ["Root", "Mdl", "Eff", "Msg", "Cam", "Fade", "Snd", "Light"]

def parse(buf):
    assert buf[:4] == b"TSB\0", "not TSB"
    u32 = lambda o: struct.unpack_from(">I", buf, o)[0]
    sub = 0x10
    cut_off, model_off = u32(sub), u32(sub + 4)
    ncut, nmodel, nsnd = struct.unpack_from(">HHH", buf, sub + 8)
    cuts = []
    for c in range(ncut):
        off, cnt = struct.unpack_from(">IB", buf, cut_off + c * 8)
        tracks = []
        for t in range(cnt):
            toff, a, b, typ, d = struct.unpack_from(">IBBBB", buf, off + t * 8)
            tracks.append({"off": toff, "a": a, "b": b, "type": typ, "c": d})
        cuts.append(tracks)
    return {"version": struct.unpack_from(">f", buf, 4)[0], "cuts": cuts, "nmodel": nmodel, "model_off": model_off}

if __name__ == "__main__":
    import sys, collections
    for path in sys.argv[1:]:
        t = parse(open(path, "rb").read())
        c = collections.Counter(TYPES[tr["type"]] for cut in t["cuts"] for tr in cut)
        print(path, "cuts", len(t["cuts"]), "models", t["nmodel"], dict(c))
