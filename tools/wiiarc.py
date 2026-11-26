"""Reader for Castaway's 'WII\0' container (big-endian).
Header: magic 'WII\0', f32 version, u32 count, u32 named; then count*(u32 off, u32 size);
if named, count*16-byte names follow the table. Archives nest."""
import struct, sys

def parse(buf, base=0):
    """Return list of (name, offset, size) for a WII container at buf[base:], or None."""
    if buf[base:base+4] != b"WII\0":
        return None
    count, named = struct.unpack_from(">II", buf, base + 8)
    table = [struct.unpack_from(">II", buf, base + 16 + i * 8) for i in range(count)]
    names_at = base + 16 + count * 8
    out = []
    for i, (off, size) in enumerate(table):
        name = buf[names_at + i*16: names_at + i*16 + 16].split(b"\0")[0].decode("ascii", "replace") if named else "%03d" % i
        out.append((name, base + off, size))
    return out

def walk(buf, base=0, depth=0, path=""):
    for name, off, size in parse(buf, base) or []:
        magic = buf[off:off+4]
        print("%s%s  off=0x%x size=0x%x magic=%r" % ("  " * depth, path + name, off, size, magic))
        if magic == b"WII\0":
            walk(buf, off, depth + 1, path + name + "/")

if __name__ == "__main__":
    data = open(sys.argv[1], "rb").read()
    assert parse(data) is not None, "not a WII container"
    walk(data)
