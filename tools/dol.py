"""Read main.dol by Wii virtual address (DOL header: 7 text + 11 data sections, offsets/addresses/sizes, BE)."""
import struct

class Dol:
    def __init__(self, path):
        self.b = open(path, "rb").read()
        off = struct.unpack_from(">18I", self.b, 0)
        addr = struct.unpack_from(">18I", self.b, 0x48)
        size = struct.unpack_from(">18I", self.b, 0x90)
        self.sec = [(a, o, s) for a, o, s in zip(addr, off, size) if s]

    def read(self, va, n):
        for a, o, s in self.sec:
            if a <= va and va + n <= a + s:
                return self.b[o + va - a:o + va - a + n]
        raise ValueError("0x%08x not in a DOL section" % va)

    def u32(self, va, n=1):
        return struct.unpack(">%dI" % n, self.read(va, 4 * n))

    def cstr(self, va):
        d = self.read(va, 64)
        return d[:d.index(b"\0")].decode("shift_jis", "replace")
