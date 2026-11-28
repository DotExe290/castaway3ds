"""Print a converted romfs/scene/<id>/scene.csc timeline: per cut, Snd clip starts, Msg lines and Mdl expression
entries (layout in tools/scene.py). Usage: csc_dump.py romfs/scene/7100/scene.csc"""
import struct
import sys


def dump(path):
    d = open(path, "rb").read()
    assert d[:4] == b"CSCN"
    nslots, ncuts, first = struct.unpack_from("<IIi", d, 4)
    p = 16 + nslots * 8
    cut_off = struct.unpack_from("<%dI" % ncuts, d, p)
    for c, co in enumerate(cut_off):
        nxt, dur, nt = struct.unpack_from("<ifI", d, co)
        q = co + 12
        print("cut %d -> %d  %.2fs  %d tracks" % (c, nxt, dur, nt))
        for ti in range(nt):
            typ, parent = struct.unpack_from("<Ii", d, q)
            q += 8
            if typ in (0, 1, 4):
                slot = None
                if typ == 1:
                    slot, = struct.unpack_from("<i", d, q)
                    q += 4
                nseg, = struct.unpack_from("<I", d, q)
                q += 4
                for s in range(nseg):
                    t0, t1, interp, bone, nk = struct.unpack_from("<ffIiI", d, q)
                    q += 20
                    if typ == 1:
                        anim, loop, blend, force, start, nexpr = struct.unpack_from("<6I", d, q)
                        q += 24
                        for e in range(nexpr):
                            et0, et1 = struct.unpack_from("<ff", d, q + e * 40)
                            ex = d[q + e * 40:q + e * 40 + 40]
                            print("   t%d mdl slot %d seg %.2f-%.2f anim %d  expr %.2f-%.2f eye%s mouth%s n%d/%d" % (
                                ti, slot, t0, t1, anim, et0, et1, list(ex[0x18:0x1d]), list(ex[0x1d:0x24]), ex[0x24], ex[0x25]))
                        q += nexpr * 40
                    q += nk * 32
            elif typ == 5:
                n, = struct.unpack_from("<I", d, q)
                q += 4 + n * 16
            elif typ == 6:
                clip, n = struct.unpack_from("<iI", d, q)
                q += 8
                for e in range(n):
                    t0, t1, mode, vol, ramp = struct.unpack_from("<ffIII", d, q)
                    q += 20
                    print("   t%d snd clip %d  %.2f-%.2f mode %d vol %d ramp %d" % (ti, clip, t0, t1, mode, vol, ramp))
            elif typ == 3:
                n, = struct.unpack_from("<I", d, q)
                q += 4
                for e in range(n):
                    t0, t1, mode, spk, ln = struct.unpack_from("<ffIII", d, q)
                    q += 20
                    txt = d[q:q + ln].split(b"\0")[0].decode("latin-1").replace("\n", " / ")
                    q += (ln + 3) & ~3
                    print("   t%d msg %.2f-%.2f mode %d spk %d  %s" % (ti, t0, t1, mode, spk, txt[:60]))


if __name__ == "__main__":
    dump(sys.argv[1])
