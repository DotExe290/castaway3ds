"""Scene/ENG/AAss.bin + .TSB -> romfs/scene/AAss/ (little-endian), per the Wii CttScene code (see docs/asset_map.md).

scene.csc layout ('CSCN', LE):
  u32 nslots, u32 ncuts, u32 first_cut
  slots: nslots x {s32 kind, u32 nanims}          kind: -1 prop (slot_NN.cskn), 0..5 character, 0x7f external
  u32 cut_offset[ncuts]
  cut: s32 next_cut, f32 duration, u32 ntracks, then tracks:
    u32 type, s32 parent (track index in this cut, -1 none), then by type:
    Root/Cam/Mdl (0/4/1): [Mdl: s32 slot] u32 nseg; seg: f32 t0, t1, u32 interp, s32 bone, u32 nkeys,
        [Mdl: s32 anim, u32 loop, u32 blend, u32 force, u32 start_frame, u32 nexpr, nexpr x 40-B expression],
        keys nkeys x 8 f32 (t, pos xyz, quat xyzw)
    Fade (5): u32 n; {f32 t0, t1, u32 type, u32 enabled}
    Snd (6): s32 clip, u32 n; {f32 t0, t1, u32 mode, u32 volume, u32 ramp}
    Msg (3): u32 n; {f32 t0, t1, u32 mode, u32 speaker, u32 len, char text[len rounded up to 4]}
    Eff (2) / Light (7): no data (not ported yet)
"""
import os, re, struct
import wiiarc, zmb, zab

def be(fmt, b, o):
    return struct.unpack_from(">" + fmt, b, o)

def track_parents(tracks):
    """Track entry bytes: a = first child index, b = next sibling index (0 = end; index 0 is the root)."""
    parent = [-1] * len(tracks)
    for i, t in enumerate(tracks):
        c = t["a"]
        while c and c < len(tracks) and parent[c] == -1:
            parent[c] = i
            c = tracks[c]["b"]
    return parent

def transform(b, data, count_off, anim_rec_base=None):
    """Segments of a Root/Cam/Mdl track (FUN_8010d00c / FUN_8010d03c)."""
    nseg = b[data + count_off]
    segs_off, = be("I", b, data + 4)
    out = bytearray(struct.pack("<I", nseg))
    for s in range(nseg):
        so = segs_off + s * 20
        nk, ko, t0, t1 = be("IIff", b, so)
        interp, bone = b[so + 16], b[so + 17]
        out += struct.pack("<ffIiI", t0, t1, interp, -1 if bone == 0xff else bone, nk)
        if anim_rec_base is not None:  # FUN_80109084 record: +5 anim, +7 loop, +8 blend, +9 force, +0xa start
            r = anim_rec_base + s * 20
            anim = struct.unpack_from(">b", b, r + 5)[0]
            out += struct.pack("<iIIII", 0 if anim == -1 else anim, b[r + 7], b[r + 8], b[r + 9], be("H", b, r + 0xa)[0])
            # Expressions (FUN_8010985c), only when track data +0 bit0: record +0 offset, +4 count; 40-B entries
            # {f32 t0, t1, eye period, mouth period, eye delay, mouth delay; u8 eye seq[5] @0x18, mouth seq[7] @0x1d,
            #  eye count @0x24, mouth count @0x25}
            eo, en = be("I", b, r)[0], b[r + 4]
            if not (be("I", b, data)[0] & 1):
                en = 0
            out += struct.pack("<I", en)
            for e in range(en):
                eb = eo + e * 40
                out += struct.pack("<6f", *be("6f", b, eb)) + b[eb + 24:eb + 40]
        for k in range(nk):
            out += struct.pack("<8f", *be("8f", b, ko + k * 32))
    return out

def convert(scene_id, src_dir, out_dir, tex_fn):
    tsbb = open(os.path.join(src_dir, scene_id + ".TSB"), "rb").read()
    binb = open(os.path.join(src_dir, scene_id + ".bin"), "rb").read()
    assert tsbb[:4] == b"TSB\0"
    ver, = be("f", tsbb, 4)
    sub = 0x10
    cut_off, model_off = be("II", tsbb, sub)
    ncut, nmodel = be("HH", tsbb, sub + 8)
    first_cut = tsbb[sub + 0xf]
    os.makedirs(out_dir, exist_ok=True)

    top = {n: (o, s) for n, o, s in wiiarc.parse(binb)}
    model_bin = next(v for k, v in top.items() if k.endswith("Model.bin"))
    model_entries = wiiarc.parse(binb, model_bin[0])
    slots = bytearray()
    for i in range(nmodel):
        kind = struct.unpack_from(">b", tsbb, model_off + i * 4)[0]
        nanims = 0
        if i < len(model_entries):
            ents = wiiarc.parse(binb, model_entries[i][1])
            # props carry ZMB + TPL first; characters only animations (TSB >= 1.03, r2-0x5f28)
            first = 2 if (kind == -1 or ver < 1.03) else 0
            if kind == -1:
                z = ents[0]
                zmb.convert_skinned(binb[z[1]:z[1] + z[2]], os.path.join(out_dir, "slot_%02d.cskn" % i))
                # models with eye/mouth sub-materials (scene-local costumes such as tuxedo Aidan) keep lossless skins
                faces = bool(zmb.Zmb(binb[z[1]:z[1] + z[2]]).sub_materials)
                tex_fn(binb, ents[1][1], os.path.join(out_dir, "slot_%02d" % i), character=faces)
            for a, (n, o, s) in enumerate(ents[first:]):
                if binb[o:o + 4] == b"ZAB ":
                    zab.convert(binb[o:o + s], os.path.join(out_dir, "slot_%02d_%02d.canm" % (i, a)))
                    nanims += 1
        slots += struct.pack("<iI", kind, nanims)

    snd = next((v for k, v in top.items() if k.endswith("Snd.bin")), None)
    nsnd = 0
    if snd:
        from convert import dsp_to_cdsp
        for c, (n, o, s) in enumerate(wiiarc.parse(binb, snd[0])):
            dsp_to_cdsp(binb, o, os.path.join(out_dir, "snd_%02d.cdsp" % c))
            nsnd += 1

    cuts = []
    for c in range(ncut):
        coff, cnt = be("IB", tsbb, cut_off + c * 8)
        tracks = []
        for t in range(cnt):
            toff, a, bb, typ, _ = be("IBBBB", tsbb, coff + t * 8)
            tracks.append({"off": toff, "a": a, "b": bb, "type": typ})
        parents = track_parents(tracks)
        body, next_cut, duration = bytearray(), -1, 0.0
        for t, tr in enumerate(tracks):
            data, typ = tr["off"], tr["type"]
            body += struct.pack("<Ii", typ, parents[t])
            if typ == 0:  # Root: count at +0xa, next cut s16 at +8
                next_cut, = be("h", tsbb, data + 8)
                body += transform(tsbb, data, 0xa)
                segs, = be("I", tsbb, data + 4)
                duration, = be("f", tsbb, segs + (tsbb[data + 0xa] - 1) * 20 + 12)
            elif typ == 4:  # Cam: count at +8
                body += transform(tsbb, data, 8)
            elif typ == 1:  # Mdl: count at +0xc, slot s8 at +0xe, anim records at tsb + data[8]
                body += struct.pack("<i", struct.unpack_from(">b", tsbb, data + 0xe)[0])
                body += transform(tsbb, data, 0xc, anim_rec_base=be("I", tsbb, data + 8)[0])
            elif typ in (3, 5, 6):  # Msg / Fade / Snd: list at tsb + data[4], count at data+8
                lo, = be("I", tsbb, data + 4)
                n = tsbb[data + 8]
                if typ == 5:
                    body += struct.pack("<I", n)
                    for k in range(n):
                        e = lo + k * 12
                        body += struct.pack("<ffII", *be("ff", tsbb, e), tsbb[e + 8], tsbb[e + 9])
                elif typ == 6:  # clip index comes from the first entry (FUN_8010c93c)
                    clip = struct.unpack_from(">b", tsbb, lo + 9)[0] if n else -1
                    body += struct.pack("<iI", clip, n)
                    for k in range(n):
                        e = lo + k * 12
                        body += struct.pack("<ffIII", *be("ff", tsbb, e), tsbb[e + 8], tsbb[e + 10], tsbb[e + 11])
                else:
                    body += struct.pack("<I", n)
                    for k in range(n):
                        e = lo + k * 16
                        t0, t1, to = be("ffI", tsbb, e)
                        text = tsbb[to:].split(b"\0")[0] if to else b""
                        text = re.sub(rb"#[a-z]{2}", b"", text)  # control codes such as '#ss'
                        text = text.decode("latin-1").encode("utf-8")
                        pad = text + b"\0" * (4 - len(text) % 4)
                        body += struct.pack("<ffIII", t0, t1, tsbb[e + 13], tsbb[e + 12], len(pad)) + pad
        cuts.append(struct.pack("<ifI", next_cut, duration, len(tracks)) + body)

    head = b"CSCN" + struct.pack("<III", nmodel, ncut, first_cut) + slots
    table_size = 4 * ncut
    offs, pos = [], len(head) + table_size
    for c in cuts:
        offs.append(pos)
        pos += len(c)
    with open(os.path.join(out_dir, "scene.csc"), "wb") as f:
        f.write(head + struct.pack("<%dI" % ncut, *offs) + b"".join(cuts))
    return ncut, nmodel, nsnd
