"""NW4R sequenced sound (RSEQ + RBNK + RWAR) -> offline-rendered PCM, and one-shot note -> DSP-ADPCM clip.

All Wii data is big-endian. Formats (offsets checked against lib_ENG.brsar):
  RWAR  TABL block: {u32 n, n x (DataRef to RWAV relative to the DATA block, u32 size)}.
  RWAV  INFO+8 WaveInfo: u8 format (2 = DSP-ADPCM), u8 loop, u8 channels, u8 rate_hi, u16 rate, u16 pad,
        u32 loop_start (nibble address), u32 end (nibble address), u32 channel-table offset (relative to INFO+8)
        -> u32 ch_info_off[channels] -> ChannelInfo {u32 data_off (relative to DATA+8), u32 adpcm_off, ...},
        AdpcmInfo {s16 coef[16], u16 gain, u16 pred_scale, s16 yn1, s16 yn2, u16 loop_ps, s16 loop_yn1, loop_yn2}.
  RBNK  DATA+8: {u32 n, DataRef[n]} per program; DataRef type 1 InstParam, 2 RangeTable {u8 n, u8 key[n], align 4,
        DataRef[n]}, 3 IndexTable {u8 min, u8 max, u16 pad, DataRef[]}. InstParam: s32 wave, u8 attack, decay,
        sustain, release, hold, location, note_off_type, alt_assign, original_key, volume, pan, surround, f32 tune.
  RSEQ  DATA block: u32 at +8 = offset of the command stream; LABL lists entry points. Commands below.
"""
import math
import struct

import numpy as np

OUT_RATE = 32000          # AX output rate on the Wii
TICK_MS = 3.0             # shortcut: envelope update period (AX frame, 3 ms); NW4R tables not traced in main.dol yet
be32 = lambda b, o: struct.unpack_from(">I", b, o)[0]


def nib_to_sample(n):
    return (n // 16) * 14 + max(n % 16 - 2, 0)


def decode_adpcm(data, coef, n, yn1=0, yn2=0):
    """Nintendo DSP-ADPCM -> float32 [-1, 1)."""
    out = np.empty(n, np.float32)
    i = 0
    for f in range(0, len(data), 8):
        ps = data[f]
        scale, ci = 1 << (ps & 15), (ps >> 4) * 2
        c1, c2 = coef[ci], coef[ci + 1]
        for b in data[f + 1:f + 8]:
            for nib in (b >> 4, b & 15):
                if i >= n:
                    return out
                s = nib - 16 if nib >= 8 else nib
                v = (s * scale * 2048 + 1024 + c1 * yn1 + c2 * yn2) >> 11
                v = max(-32768, min(32767, v))
                yn2, yn1 = yn1, v
                out[i] = v / 32768.0
                i += 1
    return out


class Wave:
    def __init__(self, rwav):
        assert rwav[:4] == b"RWAV", rwav[:4]
        info, data = be32(rwav, 0x10) + 8, be32(rwav, 0x18) + 8
        self.format, self.loop, self.channels = rwav[info], rwav[info + 1], rwav[info + 2]
        self.rate = (rwav[info + 3] << 16) | struct.unpack_from(">H", rwav, info + 4)[0]
        self.loop_nib, self.end_nib = be32(rwav, info + 8), be32(rwav, info + 12)
        assert self.format == 2, "only DSP-ADPCM waves seen so far"
        ct = info + be32(rwav, info + 16)
        ch = info + be32(rwav, ct)  # table = u32 offset per channel (no count); channel 0, every wave checked is mono
        self.data_off = data + be32(rwav, ch)
        ad = info + be32(rwav, ch + 4)
        self.coef = struct.unpack_from(">16h", rwav, ad)
        self.ps, self.yn1, self.yn2 = struct.unpack_from(">Hhh", rwav, ad + 0x22)
        self.samples = nib_to_sample(self.end_nib) + 1
        self.loop_start = nib_to_sample(self.loop_nib)
        self.adpcm = rwav[self.data_off:self.data_off + (self.end_nib + 2) // 2]
        self._pcm = None

    @property
    def pcm(self):
        if self._pcm is None:
            self._pcm = decode_adpcm(self.adpcm, self.coef, self.samples, self.yn1, self.yn2)
        return self._pcm


def parse_rwar(b):
    assert b[:4] == b"RWAR"
    tabl, data = be32(b, 0x10), be32(b, 0x18)
    n = be32(b, tabl + 8)
    waves = []
    for i in range(n):
        off, size = be32(b, tabl + 12 + i * 12 + 4), be32(b, tabl + 12 + i * 12 + 8)
        waves.append(Wave(b[data + off:data + off + size]))
    return waves


class Bank:
    def __init__(self, b):
        assert b[:4] == b"RBNK"
        self.b, self.base = b, be32(b, 0x10) + 8
        self.n = be32(b, self.base)

    def _ref(self, o):
        return self.b[o + 1], self.base + be32(self.b, o + 4)

    def inst(self, prg, key, vel):
        """InstParam dict for program/key (RangeTable/IndexTable resolved), or None."""
        if prg >= self.n:
            return None
        t, o = self._ref(self.base + 4 + prg * 8)
        for _ in range(4):
            if t == 1:
                b = self.b
                return {"wave": struct.unpack_from(">i", b, o)[0], "attack": b[o + 4], "decay": b[o + 5],
                        "sustain": b[o + 6], "release": b[o + 7], "key": b[o + 12], "volume": b[o + 13],
                        "pan": b[o + 14], "tune": struct.unpack_from(">f", b, o + 16)[0]}
            if t == 2:
                n = self.b[o]
                keys = self.b[o + 1:o + 1 + n]
                k = next((i for i, kk in enumerate(keys) if key <= kk), n - 1)
                t, o = self._ref(o + ((1 + n + 3) & ~3) + k * 8)
            elif t == 3:
                lo, hi = self.b[o], self.b[o + 1]
                if not lo <= key <= hi:
                    return None
                t, o = self._ref(o + 4 + (key - lo) * 8)
            else:
                return None
        return None


# --- envelope (shortcut: DS-style rates, NW4R's own tables not yet located in main.dol) -----------------------
ENV_SILENT = -92544.0  # level units of 1/1280 dB (-72.3 dB)


def release_rate(r):
    if r >= 127:
        return 65535.0
    if r == 126:
        return 15360.0
    if r < 50:
        return r * 2 + 1.0
    return 7680.0 / (126 - r)


def attack_samples(a):
    """Attack ramp length; 127 = immediate (every instrument checked uses 127)."""
    return 0 if a >= 127 else int(OUT_RATE * (127 - a) * 0.004)


def level_to_amp(level):
    return np.power(10.0, level / (1280.0 * 20.0))


def sustain_level(s):
    return 0.0 if s >= 127 else ENV_SILENT * (1.0 - s / 127.0) ** 2


# --- sequence interpreter ------------------------------------------------------------------------------------
def varlen(b, p):
    v = 0
    while True:
        c = b[p]
        p += 1
        v = (v << 7) | (c & 0x7f)
        if not c & 0x80:
            return v, p


class Track:
    def __init__(self, pc):
        self.pc, self.wait, self.done = pc, 0, False
        self.prg, self.vol, self.vol2, self.pan, self.transpose = 0, 127, 127, 64, 0
        self.bend, self.bend_range, self.note_wait = 0, 2, True
        self.stack, self.loops, self.seen = [], [], {}


def run_sequence(seq, start, max_ticks=48 * 4 * 400):
    """Interpret RSEQ from command offset start. Returns (notes, tempo map, loop_tick, end_tick); notes are
    (tick, length_ticks, key, velocity, program, volume, pan, transpose, bend semitones)."""
    data = be32(seq, 0x10)
    cmd0 = data + be32(seq, data + 8)
    b = seq
    tracks = {0: Track(cmd0 + start)}
    notes, tempo_changes = [], [(0, 120)]
    timebase = [48]
    loop_tick = end_tick = None
    tick = 0
    while tick < max_ticks:
        active = False
        for ti in sorted(tracks):
            t = tracks[ti]
            if t.done:
                continue
            active = True
            while t.wait <= 0 and not t.done:
                t.seen.setdefault(t.pc, tick)
                c = b[t.pc]
                t.pc += 1
                if c < 0x80:
                    vel = b[t.pc]
                    length, t.pc = varlen(b, t.pc + 1)
                    notes.append((tick, length, c, vel, t.prg, t.vol * t.vol2 / 127.0, t.pan, t.transpose,
                                  t.bend / 127.0 * t.bend_range))
                    if t.note_wait:
                        t.wait = length
                elif c == 0x80:
                    t.wait, t.pc = varlen(b, t.pc)
                elif c == 0x81:
                    t.prg, t.pc = varlen(b, t.pc)
                elif c == 0x88:
                    n, off = b[t.pc], int.from_bytes(b[t.pc + 1:t.pc + 4], "big")
                    t.pc += 4
                    nt = Track(cmd0 + off)
                    tracks[n] = nt
                elif c == 0x89:
                    dest = cmd0 + int.from_bytes(b[t.pc:t.pc + 3], "big")
                    if dest in t.seen:  # backwards jump = song loop
                        if loop_tick is None:
                            loop_tick, end_tick = t.seen[dest], tick
                        t.done = True
                    else:
                        t.pc = dest
                elif c == 0x8a:
                    t.stack.append(t.pc + 3)
                    t.pc = cmd0 + int.from_bytes(b[t.pc:t.pc + 3], "big")
                elif c == 0xfd:
                    t.pc = t.stack.pop()
                elif c == 0xd4:  # loop start, count (0 = infinite)
                    t.loops.append([t.pc + 1, b[t.pc]])
                    t.pc += 1
                elif c == 0xfc:
                    lp = t.loops[-1]
                    if lp[1] == 0:  # infinite loop = song loop
                        if loop_tick is None:
                            loop_tick, end_tick = t.seen.get(lp[0], 0), tick
                        t.done = True
                    else:
                        lp[1] -= 1
                        if lp[1] > 0:
                            t.pc = lp[0]
                        else:
                            t.loops.pop()
                elif c == 0xff:
                    t.done = True
                elif c == 0xfe:
                    t.pc += 2
                elif c == 0xb0:
                    timebase[0] = b[t.pc]
                    t.pc += 1
                elif c == 0xc0:
                    t.pan = b[t.pc]; t.pc += 1
                elif c == 0xc1:
                    t.vol = b[t.pc]; t.pc += 1
                elif c == 0xc3:
                    t.transpose = struct.unpack_from(">b", b, t.pc)[0]; t.pc += 1
                elif c == 0xc4:
                    t.bend = struct.unpack_from(">b", b, t.pc)[0]; t.pc += 1
                elif c == 0xc5:
                    t.bend_range = b[t.pc]; t.pc += 1
                elif c == 0xc7:
                    t.note_wait = b[t.pc] != 0; t.pc += 1
                elif c == 0xd5:
                    t.vol2 = b[t.pc]; t.pc += 1
                elif 0xb1 <= c <= 0xdf:
                    t.pc += 1  # shortcut: per-track effects (mod/porta/fx send/filters/env overrides) not rendered
                elif c == 0xe1:
                    tempo_changes.append((tick, struct.unpack_from(">h", b, t.pc)[0]))
                    t.pc += 2
                elif c in (0xe0, 0xe3):
                    t.pc += 2
                else:
                    raise ValueError("RSEQ command 0x%02x at 0x%x" % (c, t.pc - 1))
            t.wait -= 1
        if not active:
            break
        tick += 1
    if end_tick is None:
        end_tick = tick
    return notes, tempo_changes, timebase[0], loop_tick, end_tick


def tick_times(tempo_changes, timebase, n):
    """Seconds at each tick 0..n (tempo in BPM, timebase ticks per quarter note)."""
    t = np.zeros(n + 1)
    ch = sorted(tempo_changes)
    k, bpm = 0, ch[0][1]
    acc = 0.0
    for i in range(n + 1):
        while k + 1 < len(ch) and ch[k + 1][0] <= i:
            k += 1
            bpm = ch[k][1]
        t[i] = acc
        acc += 60.0 / (bpm * timebase)
    return t


def render(seq, start, bank, waves, volume=127):
    """Mix the sequence to stereo float32 at OUT_RATE. Returns (pcm[N,2], loop_start_sample or None)."""
    notes, tempos, tb, loop_tick, end_tick = run_sequence(seq, start)
    times = tick_times(tempos, tb, end_tick + 48 * 64)
    total = int(times[end_tick] * OUT_RATE)
    tail = OUT_RATE * 4
    mix = np.zeros((total + tail, 2), np.float32)
    for tick, length, key, vel, prg, tvol, pan, transpose, bend in notes:
        if tick >= end_tick:
            continue
        ip = bank.inst(prg, key, vel)
        if not ip or not 0 <= ip["wave"] < len(waves):
            continue
        w = waves[ip["wave"]]
        step = w.rate / OUT_RATE * ip["tune"] * 2.0 ** ((key + transpose + bend - ip["key"]) / 12.0)
        s0 = int(times[tick] * OUT_RATE)
        off = int((times[min(tick + length, len(times) - 1)] - times[tick]) * OUT_RATE)
        rel_rate = release_rate(ip["release"])
        rel_len = int(-ENV_SILENT / rel_rate * TICK_MS / 1000.0 * OUT_RATE) + 1
        n = off + rel_len if w.loop else min(off + rel_len, int((w.samples - 1) / step))
        n = min(n, len(mix) - s0)
        if n <= 0:
            continue
        pos = np.arange(n) * step
        if w.loop and w.samples > w.loop_start + 1:
            span = w.samples - w.loop_start
            pos = np.where(pos >= w.loop_start, w.loop_start + np.mod(pos - w.loop_start, span), pos)
        i0 = np.minimum(pos.astype(np.int64), w.samples - 1)
        i1 = np.minimum(i0 + 1, w.samples - 1)
        fr = (pos - i0).astype(np.float32)
        x = w.pcm[i0] * (1 - fr) + w.pcm[i1] * fr
        env = np.full(n, level_to_amp(sustain_level(ip["sustain"])), np.float32)
        a = attack_samples(ip["attack"])
        if a:
            env[:a] *= np.linspace(0, 1, min(a, n), dtype=np.float32)[:len(env[:a])]
        if off < n:
            r = np.arange(n - off) * (rel_rate * 1000.0 / TICK_MS / OUT_RATE)
            env[off:] *= level_to_amp(-r).astype(np.float32)
        amp = (vel / 127.0) ** 2 * (tvol / 127.0) ** 2 * (ip["volume"] / 127.0) ** 2 * (volume / 127.0) ** 2
        p = min(max((pan - 64 + ip["pan"] - 64) / 63.0, -1.0), 1.0)
        ang = (p + 1) * math.pi / 4
        x = x * env * amp
        mix[s0:s0 + n, 0] += x * math.cos(ang)
        mix[s0:s0 + n, 1] += x * math.sin(ang)
    loop = int(times[loop_tick] * OUT_RATE) if loop_tick is not None else None
    if loop is not None:  # fold the ring-out past the loop end back onto the loop start for a seamless wrap
        mix[loop:loop + tail] += mix[total:total + tail]
    return mix[:total], loop


def to_pcm16(mix):
    peak = float(np.max(np.abs(mix))) if mix.size else 0.0
    if peak > 1.0:
        mix = mix / peak
    return (np.clip(mix, -1, 1) * 32767).astype("<i2")
