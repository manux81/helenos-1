"""Compose demo2.xm, an original piece for the sound system of HelenOS.

Everything is made here: instruments are calculated and notes are written by
this program. Usage: compose.py demo2.xm
"""
import struct, sys
import numpy as np

rng = np.random.default_rng(7)
R = 33452                       # note C-5 with relative note +24
ROWS = 64

def norm(x, peak=0.9):
    return x / np.abs(x).max() * peak

def spectrum_loop(parts, n):
    """Sum of sines which fit the loop exactly: (cycles, amplitude, phase)."""
    s = np.zeros(n // 2 + 1, complex)
    for k, a, p in parts:
        k = int(round(k))
        if 0 < k < len(s) - 1:
            s[k] += a * np.exp(1j * p)
    return np.fft.irfft(s, n)

def lowpass(x, hz, rate=R, order=2):
    f = np.fft.rfftfreq(len(x), 1 / rate)
    return np.fft.irfft(np.fft.rfft(x) / np.sqrt(1 + (f / hz) ** (2 * order)), len(x))

def highpass(x, hz, rate=R, order=2):
    f = np.fft.rfftfreq(len(x), 1 / rate)
    g = (f / hz) ** order
    return np.fft.irfft(np.fft.rfft(x) * g / np.sqrt(1 + g * g), len(x))

def hz(note):                   # MIDI number
    return 440 * 2 ** ((note - 69) / 12)

class Sample:
    def __init__(self, name, data, rel, volume=64, pan=128, loop=None):
        self.name, self.rel, self.volume, self.pan = name, rel, volume, pan
        self.data = np.clip(np.round(data * 32767), -32768, 32767).astype('<i2')
        self.loop = loop        # (start, length) or None

samples = []
def add(*a, **k):
    samples.append(Sample(*a, **k))
    return len(samples)         # instrument number

# --- drums -------------------------------------------------------------------
def t(sec, rate=R):
    return np.arange(int(sec * rate)) / rate

x = t(.42)
kick = np.sin(2 * np.pi * (48 * x + 150 / 32 * (1 - np.exp(-32 * x)) + 9 * (1 - np.exp(-240 * x)) * .4)) * np.exp(-6.5 * x)
kick = np.tanh(2.1 * kick) * np.minimum(1, (0.42 - x) / .05)
kick[:90] += rng.normal(size=90) * .25 * np.linspace(1, 0, 90)
KICK = add('kick', norm(kick, .98), 24)

x = t(.34)
noise = highpass(rng.normal(size=len(x)), 1400)
claps = sum(np.where(x >= d, np.exp(-(x - d) * r), 0) for d, r in ((0, 190), (.011, 190), (.023, 190), (.034, 17)))
snare = .8 * norm(lowpass(noise, 13000) * claps) + .55 * np.sin(2 * np.pi * (185 * x + 5 * (1 - np.exp(-50 * x)))) * np.exp(-22 * x)
SNARE = add('snare', norm(snare, .95), 24)

def hat(sec, decay):
    x = t(sec)
    metal = sum(np.sign(np.sin(2 * np.pi * f * x + i)) for i, f in enumerate((3170, 4297, 5391, 6573, 7812, 8911)))
    return norm(highpass(metal + 2.5 * rng.normal(size=len(x)), 7500, order=4) * np.exp(-decay * x))
HAT = add('hat', hat(.07, 60), 24, 64, 150)
OPEN = add('open hat', hat(.3, 11), 24, 60, 96)

x = t(1.9, R)
crash = highpass(rng.normal(size=len(x)), 3500) * np.exp(-2.6 * x) + .3 * hat(1.9, 2.5)
CRASH = add('crash', norm(crash * np.minimum(1, (1.9 - x) / .2)), 24, 46)

x = t(.5)
tom = np.sin(2 * np.pi * (110 * x + 60 / 14 * (1 - np.exp(-14 * x)))) * np.exp(-6 * x)
TOM = add('tom', norm(np.tanh(1.6 * tom) * np.minimum(1, (.5 - x) / .05)), 24, 56)

# --- noise which rises, and a low boom ---------------------------------------
n = int(3.5 * 22050)
x = np.arange(n) / 22050
out = np.zeros(n); raw = rng.normal(size=n); a = b = 0.
for i in range(n):              # filter which opens
    f = 2 * np.sin(np.pi * min(300 * 2 ** (x[i] / 3.5 * 4.8), 7000) / 22050 / 1.0)
    a += f * b; h = raw[i] - a - .35 * b; b += f * h; out[i] = b
RISE = add('rise', norm(out * (x / 3.5) ** 1.6 * np.minimum(1, (3.5 - x) / .01)), 17, 50)

x = np.arange(int(2.6 * 11025)) / 11025
boom = np.tanh(2.5 * np.sin(2 * np.pi * (34 * x + 70 / 5 * (1 - np.exp(-5 * x)))) * np.exp(-1.7 * x)) * np.minimum(1, (2.6 - x) / .3)
BOOM = add('boom', norm(boom, .95), 5, 64)

# --- tones: recorded at some note, loops are periodic ----------------------------
# The pattern note 49 (C-4) plays a sample at 8363 Hz * 2^(rel/12). A loop with
# k cycles in n samples has the right pitch for exactly one rate, so lengths are
# chosen for rel = 24, that is 33452 Hz, and the note C-4 is MIDI 60.
def cycles(midi, n):
    return hz(midi) * n / R

def saw_tone(midi, n, voices, bright, drive=0., seed=0):
    r = np.random.default_rng(seed)
    parts = []
    base = cycles(midi, n)
    for cents, amp in voices:
        f = base * 2 ** (cents / 1200)
        ph = r.uniform(0, 2 * np.pi)
        h = 1
        while h * f < n * .47:
            a = amp / h / np.sqrt(1 + (h * hz(midi) / bright) ** 4)
            parts.append((h * f, a, ph * h - np.pi / 2))
            h += 1
    y = norm(spectrum_loop(parts, n))
    return norm(np.tanh(drive * y)) if drive else y

def with_attack(loop, before, envelope):
    """Something with an envelope, and the loop after it."""
    n = len(loop)
    k = int(np.ceil(before / n)) * n
    y = np.tile(loop, k // n + 1)
    e = envelope(np.arange(k + n) / R)
    return y * e, (k, n)

# Bass: a saw and its octave, 65 Hz fits 8192 samples nearly exactly
N = 8192
def tuned(midi, n):
    """Length of a loop near n with a whole number of cycles."""
    k = round(cycles(midi, n))
    return int(round(k * R / hz(midi)))
n = tuned(36, 4096)
bass = .75 * saw_tone(36, n, ((0, 1),), 700, 1.6) + .45 * saw_tone(36, n, ((1200, 1),), 1100, 0, 1)
y, loop = with_attack(norm(bass), .0, lambda s: 1)
x = t(.45)
k = len(x) // n * n
pluck_bass = np.concatenate([norm(.6 * saw_tone(36, n, ((0, 1),), 2600, 1.8) + .5 * bass)] * (k // n)) 
w = np.exp(-9 * np.arange(k) / R)
y = np.concatenate([pluck_bass * w + np.tile(norm(bass), k // n) * (1 - w), norm(bass)])
y[:40] *= np.linspace(0, 1, 40)
BASS = add('bass', norm(y, .92), 24 + 24, 60, 128, (k, n))

# Arpeggio: a bright pluck
x = t(.75)
def pluck(midi, x, seed):
    y = np.zeros(len(x)); r = np.random.default_rng(seed)
    for cents, amp in ((-6, .8), (5, .8), (1200, .25)):
        f = hz(midi) * 2 ** (cents / 1200); ph = r.uniform(0, 6.28)
        for h in range(1, int(15000 / f)):
            y += amp / h * np.sin(2 * np.pi * h * f * x + ph * h) * np.exp(-x * (3.2 + .55 * h))
    return y
y = pluck(72, x, 3); y[:25] *= np.linspace(0, 1, 25); y *= np.minimum(1, (.75 - x) / .1)
PLUCK = add('pluck', norm(y), 24 - 12, 46, 128)

# Bell with overtones of metal
x = t(1.6)
bell = sum(a * np.sin(2 * np.pi * hz(84) * r * x) * np.exp(-d * x) for r, a, d in
    ((1, 1, 2.2), (2.01, .5, 3), (3.01, .35, 4.5), (4.2, .25, 6), (5.43, .18, 8), (6.8, .1, 11)))
bell[:20] *= np.linspace(0, 1, 20)
BELL = add('bell', norm(bell * np.minimum(1, (1.6 - x) / .2)), 24 - 24, 44)

# Lead: seven detuned saws and vibrato, the loop is one period of the vibrato
def lead(midi, seconds, seed):
    n = int(seconds * R); x = np.arange(n) / R; r = np.random.default_rng(seed)
    y = np.zeros(n)
    for c in (-17, -11, -5, 0, 6, 11, 18):
        k = round(hz(midi) * 2 ** (c / 1200) * seconds)
        depth = hz(midi) * .0045 * seconds
        ph = 2 * np.pi * (k * x / seconds) + depth / 5 * np.sin(2 * np.pi * 5 * x / seconds) * 1.0 + r.uniform(0, 6.28)
        for h in range(1, int(12000 / hz(midi))):
            y += np.sin(h * ph) / h / np.sqrt(1 + (h * hz(midi) / 9000) ** 4)
    return norm(y)
L = lead(72, 1.0, 11)
L = np.concatenate([L, L])
L[:600] *= np.linspace(0, 1, 600) ** .5
LEAD = add('lead', L * .95, 24 - 12, 44, 128, (len(L) // 2, len(L) // 2))

# Pads: whole chords, different for each speaker, so that they are wide
PAD_RATE = 8363 * 2 ** (16 / 12)
def pad(chord, seed, seconds=2.2):
    n = int(seconds * PAD_RATE); r = np.random.default_rng(seed); parts = []
    for m in chord:
        for c in (-13, -6, 4, 12):
            f = hz(m) * 2 ** ((c + r.uniform(-2, 2)) / 1200); ph = r.uniform(0, 6.28)
            h = 1
            while h * f < PAD_RATE * .46:
                parts.append((h * f * seconds, 1 / h ** 1.05 / np.sqrt(1 + (h * f / 3400) ** 2.6), ph * h)); h += 1
    # The bass has the lowest tones for itself
    parts = [(k, a * min(1, (k / seconds / 170) ** 2), p) for k, a, p in parts]
    return norm(spectrum_loop(parts, n))
CHORDS = { 'Am': (45, 57, 60, 64, 71), 'F': (41, 53, 60, 64, 69), 'C': (48, 55, 60, 64, 67),
    'G': (43, 55, 59, 62, 69), 'Dm': (50, 57, 60, 65, 69), 'E': (40, 52, 59, 64, 68) }
PAD = {}
for i, (name, chord) in enumerate(CHORDS.items()):
    left = pad(chord, 20 + i); right = pad(chord, 50 + i)
    PAD[name] = (add('pad ' + name + ' left', left, 16, 52, 0, (0, len(left))),
        add('pad ' + name + ' right', right, 16, 52, 255, (0, len(right))))

# --- patterns -------------------------------------------------------------------
KI, SN, HA, OP, BA, PL, PH, AR, E1, E2, LE, L2, L3, FX, BE, B2 = range(16)
CHANNELS = 16
C4 = 49                         # MIDI 60

class Pattern:
    def __init__(self):
        self.cells = {}
    def put(self, row, channel, midi=None, instr=0, volume=None, effect=None):
        if not 0 <= row < ROWS: return
        c = self.cells.setdefault((row, channel), [0, 0, 0, 0, 0])
        if midi is not None: c[0] = 97 if midi == 'off' else midi - 60 + C4
        if instr: c[1] = instr
        if volume is not None: c[2] = 0x10 + max(0, min(64, int(volume)))
        if effect: c[3], c[4] = effect
    def data(self):
        out = bytearray()
        for r in range(ROWS):
            for ch in range(CHANNELS):
                c = self.cells.get((r, ch))
                if not c: out.append(0x80); continue
                mask = sum(1 << i for i, v in enumerate(c) if v)
                out.append(0x80 | mask); out += bytes(v for v in c if v)
        return struct.pack('<IBHH', 9, 0, ROWS, len(out)) + out

ROOT = { 'Am': 33, 'F': 29, 'C': 36, 'G': 31, 'Dm': 38, 'E': 28 }
ARP = { 'Am': (69, 72, 76, 81), 'F': (65, 69, 72, 77), 'C': (67, 72, 76, 79), 'G': (67, 71, 74, 79),
    'Dm': (69, 74, 77, 81), 'E': (68, 71, 76, 80) }
A = ('Am', 'F', 'C', 'G')
B = ('F', 'G', 'Am', 'E')
FIG = (0, 2, 1, 3, 2, 1, 3, 2, 0, 2, 1, 3, 1, 2, 3, 1)

# Melodies: (row, MIDI note), the next note ends the previous one
HOOK = ((0, 76), (6, 74), (8, 72), (12, 74), (16, 72), (22, 69), (24, 72), (28, 76), (32, 79), (38, 76), (40, 74),
    (44, 72), (48, 74), (54, 71), (56, 74), (60, 76))
HOOK2 = ((0, 81), (6, 79), (8, 77), (12, 76), (16, 79), (22, 77), (24, 76), (28, 74), (32, 76), (36, 77), (38, 76), (40, 72),
    (44, 69), (48, 71), (52, 74), (56, 76), (60, 80))
SOFT = ((0, 76), (8, 72), (16, 77), (24, 72), (32, 79), (40, 76), (48, 74), (56, 71))

def pattern(chords, pads=0, pump=False, drums=0, bass=0, arp=0, melody=None, harmony=False, bells=None,
        rise=False, hit=False, fill=False, fade=0, swell=False):
    p = Pattern()
    # Loops of the last pattern end here
    for ch in (BA, LE, L2, L3):
        p.put(0, ch, 'off')
    for bar, name in enumerate(chords):
        s = bar * 16
        if pads:
            for ch, i in zip((PL, PH), PAD[name]):
                p.put(s, ch, 60, i, pads)
                for r in range(16):
                    v = pads
                    if pump: v = pads * (.18, .5, .8, 1)[r % 4]
                    if swell: v = pads * (.15 + .85 * (s + r) / 63)
                    if fade: v = pads * max(0, 1 - (s + r) / 62)
                    if pump or swell or fade: p.put(s + r, ch, volume=max(v, 1))
        if drums:
            for r in range(0, 16, 4):
                if not (fill and bar == 3 and r >= 8): p.put(s + r, KI, 60, KICK, 56)
            if drums > 1:
                for r in (4, 12): p.put(s + r, SN, 60, SNARE, 60)
                for r in range(16): 
                    if r % 4 != 2: p.put(s + r, HA, 60, HAT, (60, 26, 0, 36)[r % 4])
                for r in range(2, 16, 4): p.put(s + r, OP, 60, OPEN, 52)
                if bar % 2: p.put(s + 14, KI, 60, KICK, 44); p.put(s + 15, SN, 60, SNARE, 18)
            else:
                for r in range(2, 16, 4): p.put(s + r, HA, 60, HAT, 48)
        if bass:
            root = ROOT[name]
            if bass == 1:
                p.put(s, BA, root, BASS, 32)
            else:
                steps = ((1, 0), (2, 0), (3, 12), (5, 0), (6, 0), (7, 12), (9, 0), (10, 0), (11, 12), (13, 0), (14, 12), (15, 7))
                p.put(s, BA, 'off')
                for r, up in steps: p.put(s + r, BA, root + up, BASS, 44 if r % 4 == 2 else 34)
        if arp:
            for r in range(16):
                m = ARP[name][FIG[r]] + (12 if arp > 1 and r % 8 == 7 else 0)
                level = (1, .6, .8, .55)[r % 4] * (56 if arp > 1 else 44)
                p.put(s + r, AR, m, PLUCK, level, (8, 78))
                # Echoes, each on another side
                p.put(s + r + 3, E1, m, PLUCK, level * .5, (8, 225))
                p.put(s + r + 6, E2, m, PLUCK, level * .27, (8, 25))
    if melody:
        for r, m in melody:
            p.put(r, LE, m, LEAD, 52, (8, 118))
            p.put(r + 3, L2, m, LEAD, 21, (8, 215))
            if harmony: p.put(r, L3, m - 12, LEAD, 24, (8, 150))
    if bells:
        for r, m in bells:
            p.put(r, BE, m + 12, BELL, 50, (8, 92))
            p.put(r + 3, B2, m + 12, BELL, 24, (8, 205))
            p.put(r + 6, B2, m + 12, BELL, 12, (8, 40))
    if rise: p.put(ROWS - 29, FX, 60, RISE, 46)
    if hit:
        p.put(0, FX, 60, BOOM, 50); p.put(0, SN, 60, CRASH, 60) if drums < 2 else p.put(0, OP, 60, CRASH, 60)
    if fill:
        for i, r in enumerate((56, 57, 58, 59, 60, 61, 62, 63)):
            p.put(r, SN, 60, SNARE, 24 + 5 * i)
        for r, m in ((56, 67), (58, 64), (60, 60), (62, 55)): p.put(r, FX if not rise else KI, m, TOM, 54)
    return p

song = [
    pattern(A, pads=38, bells=SOFT, swell=True),
    pattern(A, pads=40, arp=1, bells=SOFT, bass=1),
    pattern(B, pads=42, arp=1, bass=1, drums=1, rise=True, fill=True),
    pattern(A, pads=46, pump=True, drums=2, bass=2, arp=2, hit=True),
    pattern(A, pads=46, pump=True, drums=2, bass=2, arp=2, melody=HOOK),
    pattern(B, pads=46, pump=True, drums=2, bass=2, arp=2, melody=HOOK2, fill=True),
    pattern(A, pads=44, bells=SOFT, arp=1, hit=True),
    pattern(B, pads=46, arp=1, bells=SOFT, bass=1, drums=1, rise=True, fill=True),
    pattern(A, pads=48, pump=True, drums=2, bass=2, arp=2, melody=HOOK, harmony=True, hit=True),
    pattern(B, pads=48, pump=True, drums=2, bass=2, arp=2, melody=HOOK2, harmony=True),
    pattern(A, pads=42, arp=1, bells=SOFT, hit=True, fade=1),
]
song[-1].put(48, AR, 'off')

def write(path, bpm=124, speed=6):
    order = bytes(range(len(song)))
    o = bytearray(b'Extended Module: ' + b'HelenOS sound demo'.ljust(20) + b'\x1a' + b'compose.py'.ljust(20))
    o += struct.pack('<HIHHHHHHHH', 0x104, 276, len(song), 0, CHANNELS, len(song), len(samples), 0, speed, bpm)
    o += order.ljust(256, b'\0')
    for p in song: o += p.data()
    for s in samples:
        name = s.name.encode()
        o += struct.pack('<I22sBH', 263, name, 0, 1)
        o += struct.pack('<I96s48s48s14BHH', 40, bytes(96), bytes(48), bytes(48), *([0] * 14), 0, 0)
        o += bytes(263 - 29 - 4 - 96 - 96 - 14 - 4)
        start, size = s.loop or (0, 0)
        o += struct.pack('<IIIBbBBbB22s', 2 * len(s.data), 2 * start, 2 * size, s.volume, 0, 16 | (1 if s.loop else 0), s.pan, s.rel, 0, name)
        d = np.diff(s.data.astype(int), prepend=0)
        o += (d & 0xffff).astype('<u2').tobytes()
    open(path, 'wb').write(o)
    print(len(o), 'bytes,', len(samples), 'samples,', len(song) * ROWS * speed * 2.5 / bpm, 's')
write(sys.argv[1])
