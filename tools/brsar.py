"""NW4R sound archive (RSAR, big-endian) reader: sound names/types and the bytes of each sound's file.

Header +0x10 SYMB off/size, +0x18 INFO off/size, +0x20 FILE off/size. Inside SYMB/INFO, offsets are relative
to block+8. A DataRef is {u8 ref_type, u8 data_type, u16 pad, u32 value}. INFO+8 holds refs to the sound,
bank, player, file and group tables; each table is {u32 count, DataRef[count]}.
SoundInfo: +0 name index, +4 file id, +8 player id, +0xc 3D-param ref, +0x14 volume, +0x15 player priority,
+0x16 type (1 SEQ, 2 STRM, 3 WAVE), +0x17 remote filter, +0x18 detail ref.
"""
import struct
import sys

SEQ, STRM, WAVE = 1, 2, 3


class Rsar:
    def __init__(self, d):
        assert d[:4] == b"RSAR", d[:4]
        self.d = d
        u32 = lambda o: struct.unpack_from(">I", d, o)[0]
        self.u32 = u32
        self.symb, self.info = u32(0x10) + 8, u32(0x18) + 8
        st = self.symb + u32(self.symb)
        cstr = lambda o: d[o:d.index(b"\0", o)].decode("ascii", "replace")
        self.strings = [cstr(self.symb + u32(st + 4 + i * 4)) for i in range(u32(st))]
        self.sounds = [self._sound(o) for o in self._table(0)]
        self.banks = [(self._name(u32(o)), u32(o + 4)) for o in self._table(1)]
        self.files = [self._file(o) for o in self._table(3)]
        self.groups = [self._group(o) for o in self._table(4)]

    def _name(self, i):
        return self.strings[i] if 0 <= i < len(self.strings) else None

    def _table(self, k):
        t = self.info + self.u32(self.info + k * 8 + 4)
        return [self.info + self.u32(t + 4 + i * 8 + 4) for i in range(self.u32(t))]

    def _sound(self, o):
        u32, d = self.u32, self.d
        return {"name": self._name(u32(o)), "file": u32(o + 4), "player": u32(o + 8), "volume": d[o + 0x14],
                "type": d[o + 0x16], "detail": self.info + u32(o + 0x1c)}

    def _file(self, o):
        u32 = self.u32
        pt = self.info + u32(o + 0x18)  # DataRef at +0x14, value at +0x18
        pos = [self.info + u32(pt + 4 + i * 8 + 4) for i in range(u32(pt))]
        return {"size": u32(o), "wave_size": u32(o + 4), "pos": [(u32(p), u32(p + 4)) for p in pos]}

    def _group(self, o):
        u32 = self.u32
        it = self.info + u32(o + 0x24)  # DataRef at +0x20
        items = [self.info + u32(it + 4 + i * 8 + 4) for i in range(u32(it))]
        return {"name": self._name(u32(o)), "off": u32(o + 0x10), "size": u32(o + 0x14),
                "wave_off": u32(o + 0x18), "wave_size": u32(o + 0x1c),
                "items": [struct.unpack_from(">5I", self.d, p) for p in items]}

    def file_data(self, fid):
        """(main bytes, wave-archive bytes) of file fid from the first group that holds it."""
        for gid, idx in self.files[fid]["pos"]:
            g = self.groups[gid]
            f, off, size, woff, wsize = g["items"][idx]
            assert f == fid
            return (self.d[g["off"] + off:g["off"] + off + size],
                    self.d[g["wave_off"] + woff:g["wave_off"] + woff + wsize])
        return None, None


if __name__ == "__main__":
    r = Rsar(open(sys.argv[1], "rb").read())
    pat = sys.argv[2] if len(sys.argv) > 2 else ""
    print(len(r.sounds), "sounds", len(r.banks), "banks", len(r.files), "files", len(r.groups), "groups")
    for i, s in enumerate(r.sounds):
        if pat.lower() in (s["name"] or "").lower():
            print(i, s["name"], "type", s["type"], "file", s["file"], "vol", s["volume"])
