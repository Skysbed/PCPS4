# Cuts and layers the launcher's sounds from real CC0 recordings (recordings/, see SOURCES.md). No oscillators, no generated noise.
# gen_sounds.py launcher_sounds.h [wav folder]     Key: C sharp (heatsink, wine glass and spring already ring close to it).
import sys, os, wave
import numpy as np
from rec_tools import load, SR
cache = {}
def rec(i):
    if i not in cache: cache[i] = load(i)
    return cache[i]
def speed(x, r):
    """r > 1: faster and higher"""
    n = x.shape[0]; m = int(round(n / r)); out = []
    for c in range(x.shape[1]):
        f = np.fft.rfft(x[:, c]); k = m // 2 + 1; g = np.zeros(k, complex); q = min(k, len(f)); g[:q] = f[:q]; out.append(np.fft.irfft(g, m) * m / n)
    return np.stack(out, 1)
def eq(x, hp=0, lp=0, dips=()):
    n = x.shape[0]; p = 1 << int(np.ceil(np.log2(n + 4800))); f = np.fft.rfftfreq(p, 1 / SR); g = np.ones(len(f))
    if hp: g *= 1 / np.sqrt(1 + (hp / np.maximum(f, 1)) ** 4)
    if lp: g *= 1 / np.sqrt(1 + (f / lp) ** 4)
    for fc, w, db in dips: g *= 10 ** (db / 20 * np.exp(-.5 * (np.log2(np.maximum(f, 1) / fc) / w) ** 2))
    return np.stack([np.fft.irfft(np.fft.rfft(x[:, c], p) * g, p)[:n] for c in range(x.shape[1])], 1)
def take(i, t, n, pre=.003, rate=1.0, hp=0, lp=0, fade=.02, rev=False, mono=False, hit=True, dips=()):
    """n seconds of a recording from t, with its strongest attack at exactly `pre`"""
    x = rec(i); a = int(t * SR)
    if hit:
        s = np.abs(x[max(0, a - 720):a + 1920]).max(1); a = max(0, a - 720) + int(np.argmax(s > .55 * s.max()))
    a = max(0, a - int(pre * SR)); s = x[a:a + int(n * SR * rate) + 64].copy()
    if mono or np.abs(x[:, 0]).mean() > 6 * np.abs(x[:, 1]).mean() or np.abs(x[:, 1]).mean() > 6 * np.abs(x[:, 0]).mean():
        c = int(np.abs(s[:, 1]).sum() > np.abs(s[:, 0]).sum()); s = np.stack([s[:, c]] * 2, 1)
    s = eq(s, hp, lp, dips)
    if rate != 1: s = speed(s, rate)
    s = s[: int(n * SR)]
    if rev: s = s[::-1].copy()
    k = min(len(s) // 2, int(fade * SR)); s[-k:] *= (np.linspace(1, 0, k) ** 1.5)[:, None]
    k = min(len(s) // 2, int(.0015 * SR) if not rev else int(.05 * SR)); s[:k] *= np.linspace(0, 1, k)[:, None]
    return s / (np.abs(s).max() + 1e-9)
def canvas(n): return np.zeros((int(n * SR), 2))
def put(b, s, t, g=1.0, pan=0.0):
    i = int(round(t * SR)); o = 0
    if i < 0: o = -i; i = 0
    m = min(len(s) - o, len(b) - i)
    if m > 0: b[i:i + m] += s[o:o + m] * g * np.array([1 - max(0, pan) * .7, 1 + min(0, pan) * .7])
def ramp(s, pts):
    t = np.arange(len(s)) / SR; return s * np.interp(t, [p[0] for p in pts], [p[1] for p in pts])[:, None]
def room(b, amount):
    """the room is a recording too: the tail of the piano's sound board after the knock"""
    ir = rec(795634)[int(.30 * SR):int(2.6 * SR)].copy(); ir = eq(ir, 160, 7000); ir *= np.exp(-np.arange(len(ir)) / SR / .55)[:, None]; ir /= np.sqrt((ir ** 2).sum(0))
    p = 1 << int(np.ceil(np.log2(len(b) + len(ir)))); w = np.stack([np.fft.irfft(np.fft.rfft(b[:, c], p) * np.fft.rfft(ir[:, c], p), p)[: len(b)] for c in (0, 1)], 1)
    return b + w * amount
def done(b, peak, fade=.02, mono=False, glue=1.0):
    b = b - b.mean(0); b = b / np.abs(b).max() * glue; b = np.tanh(b) / np.tanh(glue); b = b / np.abs(b).max() * 10 ** (peak / 20)
    k = int(fade * SR); b[-k:] *= (np.linspace(1, 0, k) ** 2)[:, None]
    return b.mean(1) if mono else b
C5, E5, Gs5, Cs6 = 554.4, 659.3, 830.6, 1108.7
TAKES = ((98.17, 546.4), (115.81, 543.5), (124.42, 664.3), (140.45, 632.4), (112.46, 543.5))
def tine(f, n, w=0, **k):
    """the heatsink at any note: a bright pluck (another take each time) with the long pure ring of the best one under it"""
    t, p = TAKES[w % len(TAKES)]; a = take(432248, t, n, rate=f / p, mono=True, **k); q = dict(k); q["fade"] = max(.2, k.get("fade", .2)); r = take(432248, 101.61, n, rate=f / 546.4, mono=True, **q)
    m = min(len(a), len(r)); x = a[:m] + r[:m] * .42; return x / np.abs(x).max()
glass = lambda f, n, **k: take(193823, 7.31, n, rate=f / 560.3, **k)
bowl = lambda f, n, **k: take(616335, 0.0, n, rate=f / 155.3, hit=False, **k)
S = {}
# ---- moving: a tiny, high, quiet tick off a real switch; three takes
for i, (t, r) in enumerate(((7.79, 1.30), (13.41, 1.24), (17.83, 1.34))):
    b = canvas(.06); k = take(217482, t, .05, rate=r, hp=1900, lp=6000, fade=.034); k[: int(.0026 * SR)] *= (np.linspace(.35, 1, int(.0026 * SR)))[:, None]   # the sharpest edge taken off
    put(b, k * np.exp(-np.arange(len(k)) / SR / .011)[:, None], 0, 1); S["move%d" % (i + 1)] = done(b, -15.5, .02, True, .6)
b = canvas(.16); put(b, take(544270, 19.43, .15, lp=900, fade=.08), 0); put(b, take(544270, 19.65, .12, lp=700, fade=.06), .0, .5); S["edge"] = done(b, -13, .04, True)
# ---- pages: both halves of a real switch, click ... clack
b = canvas(.22); put(b, take(257958, 2.12, .07, lp=6500, fade=.04), 0, .75); put(b, take(257958, 4.11, .09, lp=6000, fade=.05), .052, 1); put(b, take(544270, 19.43, .12, lp=1300, fade=.06), .052, .45); S["tab"] = done(b, -9.5, .05, True, 1.3)
# ---- opening and closing: a camera button with a breath of glass
b = canvas(.55); put(b, take(553077, 1.01, .16, lp=6500, hp=150, fade=.08), 0, .8); put(b, glass(C5 * 1.4983, .5, fade=.3, hp=350), .01, .55); S["open"] = done(b, -9.5, .2, True, 1.2)
b = canvas(.40); put(b, take(553077, .20, .16, lp=4200, hp=120, fade=.08), 0, .8); put(b, take(544270, 16.18, .12, lp=1600, fade=.06), 0, .5); put(b, glass(C5, .36, fade=.25, hp=350), .006, .20); S["back"] = done(b, -10.5, .15, True, 1.2)
# ---- toggles: the switch itself, and the heatsink answering
b = canvas(.60); put(b, take(257958, 9.62, .09, lp=6500, fade=.05), 0, .85); put(b, tine(Cs6, .56, hp=500, lp=9000, fade=.35), .028, .40); S["on"] = done(b, -10, .25, True, 1.2)
b = canvas(.40); put(b, take(257958, 7.16, .09, lp=4000, fade=.05), 0, .9); put(b, tine(C5, .36, hp=300, lp=2600, fade=.25), .024, .30); S["off"] = done(b, -10.5, .18, True, 1.2)
b = canvas(.95); 
for k, (t, g) in enumerate(((0, .9), (.17, 1.0))): put(b, take(795634, .03, .6, rate=.92 - .07 * k, lp=2600, fade=.4), t, g); put(b, take(544270, 13.19, .12, lp=1800, fade=.06), t, .35)
S["warn"] = done(b, -10, .3, True, 1.2)
b = canvas(1.7)
for k, f in enumerate((C5, E5, Gs5, Cs6)): put(b, tine(f, 1.1, k, hp=300, lp=9500, fade=.6), .105 * k, .55 + .13 * k)
put(b, glass(Cs6, 1.2, fade=.7, hp=500), .315, .22); S["ready"] = done(room(b, .16), -7, .5, True)

# ---- the opening. Picture: liquid until 1.05 s, formed 1.02, name 1.235, through the glass 1.50-2.55
def centre(x, k): m = x.mean(1, keepdims=True); return m * k + x * (1 - k)
def swell(x, p=3.0): return x * (np.linspace(0, 1, len(x)) ** p)[:, None]
b = canvas(4.8); HIT, TING, GONE = 1.02, 1.235, 2.46
w = take(378249, 2.0, 1.25, hit=False, hp=140, fade=.10); put(b, ramp(w, ((0, 0), (.25, .05), (.6, .28), (.9, .75), (1.0, 1), (1.06, 0))), 0, .62)     # waterphone: the metal bends
w = take(49706, .07, .95, rate=.55, hit=False, rev=True, hp=160, lp=9000); put(b, swell(w, 2.6), HIT - len(w) / SR, .75)                          # spring, backwards and slowed: it gathers
w = take(432248, 98.17, .80, rate=C5 / 546.4, rev=True, hp=400, lp=12000); put(b, swell(w, 2.0), HIT - len(w) / SR, .55, .35)                       # heatsink, drawn in
w = take(137259, 4.20, .85, hit=False, hp=2500, lp=14000, rev=True); put(b, swell(w, 3.0), HIT - len(w) / SR, .22, -.4)                           # a breath of salt
put(b, take(795634, .03, 1.5, rate=.60, lp=2600, hp=38, fade=1.1), HIT, 1.0); put(b, take(795634, .03, .8, rate=1.05, lp=6500, hp=110, fade=.5), HIT, .75)   # THUM: a knock on a piano's sound board
put(b, take(544270, 19.43, .2, rate=.75, lp=3500, fade=.1), HIT, .40)
put(b, centre(bowl(69.3, 1.1, fade=.8, lp=900, hp=50), .8), HIT, .22)
def hum(f, n, lp): x = rec(616335)[int(.9 * SR):int((.9 + n * f / 155.3 + .1) * SR)]; x = centre(speed(eq(x, 40, lp), f / 155.3)[: int(n * SR)], .9); return x / np.abs(x).max()
for f, g, lp in ((69.3, .34, 1400), (138.6, .62, 2200), (207.9, .26, 2400), (277.2, .12, 2600)):                                                                        # HUM: the bowl after its strike, only the ring, swelling in
    h = hum(f, 1.35, lp); put(b, ramp(h, ((0, 0), (.14, .75), (.30, 1), (.62, .62), (1.0, .22), (1.35, 0))), TING - .06, g)
w = take(558826, 0.0, 1.9, hit=False, hp=75, fade=.7); put(b, w, GONE - .83, 1.25)                                                                # the whole whoosh; its own peak lands as you pass through
for t, st, g, p in ((7.50, 1.50, 1.5, -.6), (4.20, 1.58, 1.4, .6), (.10, 1.72, .9, 0)):                                                             # salt, all around
    w = take(137259, t, GONE - st + .06, hit=False, hp=2200, lp=15000, fade=.08); put(b, swell(w, 2.4), st, g, p)
w = take(49706, .25, .80, hit=False, rev=True, rate=1.0, hp=500, lp=9000); put(b, swell(w, 2.4), GONE - len(w) / SR, .80, .2)
w = take(432248, 101.61, .7, rate=Gs5 / 546, rev=True, hp=600); put(b, swell(w, 2.2), GONE - len(w) / SR, .55, -.2)
put(b, centre(bowl(138.6, 2.0, fade=1.6, hp=70), .9) * np.array([.88, 1.0]), 2.48, .50); put(b, take(795634, .03, 1.3, rate=.78, lp=2200, hp=45, fade=.9), 2.48, .55)          # arrived
put(b, glass(C5, 2.1, hp=300, fade=1.4), 2.50, .34, -.25); put(b, tine(Gs5, 2.0, hp=400, lp=9000, fade=1.3), 2.53, .26, .3); put(b, tine(Cs6, 1.8, hp=600, fade=1.2), 2.60, .14, -.2)
S["intro"] = done(room(b, .13), -2.5, 1.0, False, 1.2)
# ---- starting a game: the page click-clack, slower and muffled
def soft(x, ms): k = int(ms / 1000 * SR); x = x.copy(); x[:k] *= (np.linspace(.15, 1, k))[:, None]; return x
b = canvas(1.3); put(b, soft(take(257958, 2.12, .08, rate=.86, lp=3000, hp=140, fade=.05), 2), 0, .5); put(b, soft(take(257958, 4.11, .10, rate=.74, lp=2300, hp=110, fade=.06), 2), .13, .75); put(b, soft(take(544270, 19.65, .24, rate=.66, lp=700, fade=.15), 4), .13, .8)
S["launch"] = done(room(b, .10), -13, .4, False, .8)

out = ["/* Generated by gen_sounds.py from CC0 recordings (recordings/SOURCES.md). 48 kHz, 16 bit. */", "typedef struct { const short *pcm; int frames, stereo; } Sound;", "enum { " + ", ".join("SND_" + k.upper() for k in S) + ", NSOUNDS };"]
pcm = {k: np.round(np.clip(x, -1, 1) * 32767).astype(np.int16) for k, x in S.items()}
for k, d in pcm.items(): out.append("static const short snd_%s[%d] = {%s};" % (k, d.size, ",".join(map(str, d.reshape(-1).tolist()))))
out.append("static const Sound sounds[NSOUNDS] = { " + ", ".join("{ snd_%s, %d, %d }" % (k, d.shape[0], d.ndim == 2) for k, d in pcm.items()) + " };")
open(sys.argv[1], "w").write("\n".join(out) + "\n")
if len(sys.argv) > 2:
    os.makedirs(sys.argv[2], exist_ok=True)
    for k, d in pcm.items():
        with wave.open(os.path.join(sys.argv[2], k + ".wav"), "wb") as w: w.setnchannels(d.ndim); w.setsampwidth(2); w.setframerate(SR); w.writeframes(d.tobytes())
for k, x in S.items():
    m = x if x.ndim == 1 else x.mean(1); e = np.abs(m); a = int(np.argmax(e > .5 * e.max())); f = np.abs(np.fft.rfft(m * np.hanning(len(m)))); q = np.fft.rfftfreq(len(m), 1 / SR)
    print("%-7s %5.0f ms  peak %5.1f  rms %6.1f  attack at %5.1f ms  start %6.1f dB  centroid %5.0f Hz" % (k, len(m) / 48, 20 * np.log10(e.max()), 20 * np.log10(np.sqrt((m ** 2).mean())), a / 48, 20 * np.log10(e[:24].max() + 1e-9), (f * q).sum() / f.sum()))
