#!/usr/bin/env python3
"""AutoSaturate benchmark: the same sources and test signals through AutoSaturate and the pro saturators, one
measurement code path for all of them.

    python bench.py <sources dir> <out dir> [--only NAME,...] [--skip-ab]

Needs pedalboard, numpy, scipy, soundfile, pyloudnorm. Hosts AUs / VST3s that are installed on this Mac.
Renders are cached in <out>/cache (delete it to re-render). Tables go to <out>/benchmark.md + benchmark.json,
A/B listening files (equal loudness) to <out>/A-B audio.
"""
import json, os, sys, time, glob, hashlib
import numpy as np, soundfile as sf, pyloudnorm as pyln
from scipy import signal
from pedalboard import load_plugin

SR = 44100
AU = "/Library/Audio/Plug-Ins/Components/"
VST = "/Library/Audio/Plug-Ins/VST3/"
ASAT = os.path.expanduser("~/Library/Audio/Plug-Ins/VST3/AutoSaturate.vst3")
# A second build to compare against the installed one (e.g. 1.0 installed vs a 1.1 build). Run them in separate
# processes (--only "AutoSaturate 1.0" / --only "AutoSaturate 1.1"): two bundles with the same id can't share a host.
ASAT_NEW = os.environ.get("ASAT_NEW", ASAT)

# ── What runs: producer "warmth" settings in each pro plugin (+ a pushed setting for the level sweeps) ──────────────
def asat(tone, analog=True, amount=35.0, path=None, **kw):
    p = dict(tone=tone, amount=amount, analog=analog, match_level=True, auto_drive=True, oversampling="Auto")
    p.update(kw)
    return ("asat", path or ASAT, p)

def asat11(tone, analog=True, amount=35.0, **kw):
    return asat(tone, analog, amount, path=ASAT_NEW, **kw)

PROCESSORS = {
    # AutoSaturate (AUTO, default AMOUNT unless stated)
    "AutoSaturate TAPE (AUTO, ANALOG)":        asat("Tape"),
    "AutoSaturate TUBE (AUTO, ANALOG)":        asat("Tube"),
    "AutoSaturate CONSOLE (AUTO, ANALOG)":     asat("Console"),
    "AutoSaturate TRANSFORMER (AUTO, ANALOG)": asat("Transformer"),
    "AutoSaturate CLIP (AUTO)":                asat("Clip"),
    "AutoSaturate TAPE (AUTO, free, static)":   asat("Tape", analog=False),
    "AutoSaturate TUBE (AUTO, free, static)":   asat("Tube", analog=False),
    # 1.0 (the installed build) vs 1.1 (ASAT_NEW), for the 1.1 review
    "AutoSaturate 1.0 TAPE":                   asat("Tape"),
    "AutoSaturate 1.0 TUBE":                   asat("Tube"),
    "AutoSaturate 1.1 TAPE":                   asat11("Tape"),
    "AutoSaturate 1.1 TUBE":                   asat11("Tube"),
    "AutoSaturate 1.1 TUBE + HIGH END":        asat11("Tube", high_end=True),
    "AutoSaturate 1.1 TAPE + HIGH END":        asat11("Tape", high_end=True),
    "AutoSaturate 1.1 TUBE free (static)":     asat11("Tube", analog=False),
    "AutoSaturate 1.1 TAPE free (static)":     asat11("Tape", analog=False),
    "AutoSaturate 1.1 TUBE AMOUNT 60":         asat11("Tube", amount=60.0),
    "AutoSaturate 1.1 TUBE AMOUNT 80 + HIGH END": asat11("Tube", amount=80.0, high_end=True),
    "AutoSaturate 1.1 TAPE AMOUNT 70":         asat11("Tape", amount=70.0),
    "AutoSaturate 1.0 TUBE AMOUNT 80":         asat("Tube", amount=80.0),
    # References
    "Decapitator A drive 4 (auto-gain)": ("ref", VST + "Soundtoys/Decapitator.vst3", dict(style="A", drive=4.0, autogain=True)),
    "Decapitator A drive 2 (auto-gain)": ("ref", VST + "Soundtoys/Decapitator.vst3", dict(style="A", drive=2.0, autogain=True)),
    # (styles E / N / T left the audio unprocessed in this offline host, so they aren't in the tables)
    "Saturn 2 Warm Tape 20%":            ("ref", VST + "FabFilter Saturn 2.vst3", dict(band_1_style="Warm Tape", band_1_drive=20.0)),
    "Saturn 2 Warm Tube 20%":            ("ref", VST + "FabFilter Saturn 2.vst3", dict(band_1_style="Warm Tube", band_1_drive=20.0)),
    "HG-2 default":                      ("ref", AU + "Black Box Analog Design HG-2.component", dict()),
    "HG-2 default + air on":             ("ref", AU + "Black Box Analog Design HG-2.component", dict(air_in=True)),
    "Radiator input +6":                 ("ref", AU + "Radiator.component", dict(input=6.0, noise=False)),
    "Tape Cassette 2 sat +6 (no noise)": ("ref", AU + "Tape Cassette 2.component", dict(saturation=6.0, noise=-80.0, wow=1.0, flutter=1.0, auto_gain=True)),
    "RC-20 Distort Tape only":           ("ref", AU + "RC-20 Retro Color v2.component",
                                          dict(noise_amount=0.0, wobble_amount=0.0, digital_amount=0.0, space_amount=0.0, loss_amount=0.0,
                                               echo_amount=0.0, distort_type="Tape", distort_amount=25.0, magnitude=100.0)),
    "Inflator 50% curve 0":              ("ref", AU + "Oxford Inflator.component", dict(effect=50.0, curve=0.0, clip_0db=True, band_split=False)),
    "Inflator 100% curve 0":             ("ref", AU + "Oxford Inflator.component", dict(effect=100.0, curve=0.0, clip_0db=True, band_split=False)),
    "Inflator 100% curve 0 band split":  ("ref", AU + "Oxford Inflator.component", dict(effect=100.0, curve=0.0, clip_0db=True, band_split=True)),
}
# Which of them go in the A/B folders (one per product + ours)
AB_SET_10 = ["AutoSaturate TAPE (AUTO, ANALOG)", "AutoSaturate TUBE (AUTO, ANALOG)", "AutoSaturate TAPE (AUTO, free, static)",
          "Decapitator A drive 4 (auto-gain)", "Saturn 2 Warm Tape 20%", "Saturn 2 Warm Tube 20%", "HG-2 default",
          "Radiator input +6", "Tape Cassette 2 sat +6 (no noise)", "RC-20 Distort Tape only", "Inflator 50% curve 0"]
# 1.1 review: the file number is the position here (0 = original)
AB_SET = ["AutoSaturate 1.0 TAPE", "AutoSaturate 1.0 TUBE", "AutoSaturate 1.1 TAPE", "AutoSaturate 1.1 TUBE",
          "AutoSaturate 1.1 TUBE + HIGH END", "HG-2 default", "AutoSaturate 1.1 TUBE AMOUNT 60",
          "AutoSaturate 1.1 TUBE AMOUNT 80 + HIGH END", "AutoSaturate 1.1 TAPE AMOUNT 70", "AutoSaturate 1.0 TUBE AMOUNT 80",
          "AutoSaturate 1.1 TUBE free (static)", "AutoSaturate 1.1 TAPE + HIGH END", "HG-2 default + air on"]
if os.environ.get("AB_SET") == "1.0": AB_SET = AB_SET_10

_plugins = {}
def plugin(path):
    if path not in _plugins:
        _plugins[path] = load_plugin(path)
    return _plugins[path]

def configure(kind, path, params):
    # AutoSaturate: a fresh instance for every render, so every render is a new LEARN (reset() keeps what it learned)
    p = load_plugin(path) if kind == "asat" else plugin(path)
    for k, v in params.items():
        if hasattr(p, k):
            setattr(p, k, v)
        else:
            raise KeyError(f"{os.path.basename(path)} has no parameter {k}")
    return p

def run(name, x, sr=SR, learn=True, fixed=False):
    """x: (n, 2) float32. AutoSaturate: plays the clip once to LEARN (in real-time-ish chunks so its background
    solver keeps up), then renders it again (what you hear after LEARN). fixed=True (test signals): AutoSaturate runs
    a fixed manual DRIVE of 0 dB instead of AUTO, so level sweeps show the circuit, not AUTO undoing the level.
    Returns (y, cpu_seconds)."""
    kind, path, params = PROCESSORS[name]
    if kind == "asat" and fixed:
        params = dict(params, auto_drive=False, drive_db=0.0)
        learn = False
    p = configure(kind, path, params)
    xt = np.ascontiguousarray(x.T.astype(np.float32))
    if kind == "asat" and learn:
        hop = int(0.25 * sr)
        for s in range(0, xt.shape[1], hop):
            p(xt[:, s:s + hop], sr, reset=False)
            time.sleep(0.02)
        time.sleep(2.0)
        # an unmeasured warm-up pass (LEARN's background solve has certainly landed; follow has seen the sound)
        for s in range(0, xt.shape[1], hop):
            p(xt[:, s:s + hop], sr, reset=False)
            time.sleep(0.01)
        time.sleep(1.0)
        # the measured pass, in chunks too (follow re-checks run in the background)
        out = []
        t0 = time.process_time()
        for s in range(0, xt.shape[1], hop):
            out.append(p(xt[:, s:s + hop], sr, reset=False))
            time.sleep(0.005)
        cpu = time.process_time() - t0
        y = np.concatenate(out, axis=1)
    else:
        p.reset()
        p(xt[:, : int(0.5 * sr)], sr, reset=True)   # warm up
        t0 = time.process_time()
        y = p(xt, sr, reset=True)
        cpu = time.process_time() - t0
    return align(x, y.T.astype(np.float64)), cpu

def align(x, y):
    """Remove the plugin's latency (cross-correlation of the mid signals, up to 50 ms)."""
    a = x.mean(axis=1); b = y.mean(axis=1)
    n = min(len(a), int(4 * SR))
    c = signal.correlate(b[:n], a[:n], mode="full", method="fft")
    mid = n - 1
    lag = int(np.argmax(np.abs(c[mid: mid + int(0.05 * SR)])))
    out = np.zeros_like(x)
    m = len(y) - lag
    out[:m] = y[lag:lag + m][: len(out)]
    return out

# ── Measures ───────────────────────────────────────────────────────────────────
meter = pyln.Meter(SR)
def lufs(x): return meter.integrated_loudness(x)
def db(v): return 20 * np.log10(max(v, 1e-12))
def crest(x):
    m = x.mean(axis=1)
    blk = int(0.05 * SR); e = np.array([np.mean(m[i:i + blk] ** 2) for i in range(0, len(m) - blk, blk)])
    act = e[e > e.max() * 1e-4]
    return db(np.abs(m).max()) - 10 * np.log10(act.mean() + 1e-20)

def added_db(x, y):
    """Added non-linear (+ noise) energy vs the coherent (linear) part of the output, 20 Hz-20 kHz, dB.
    Level-independent: auto-gain or not doesn't matter. 32768-point segments, 75 % overlap: fine enough that a
    plugin's tone EQ (bumps, dips) isn't mistaken for distortion."""
    a = x.mean(axis=1); b = y.mean(axis=1)
    kw = dict(nperseg=32768, noverlap=24576)
    f, pxy = signal.csd(a, b, SR, **kw)
    _, pxx = signal.welch(a, SR, **kw)
    _, pyy = signal.welch(b, SR, **kw)
    band = (f >= 20) & (f <= 20000)
    coh = np.abs(pxy) ** 2 / (pxx * pyy + 1e-30)
    coh = np.clip(coh, 0, 1)
    inc = np.sum((pyy * (1 - coh))[band]); co = np.sum((pyy * coh)[band])
    return 10 * np.log10(inc / (co + 1e-30) + 1e-20)

def band_db(x, lo, hi):
    sos = signal.butter(4, [lo, hi] if lo > 0 else hi, btype="bandpass" if lo > 0 else "lowpass", fs=SR, output="sos")
    v = signal.sosfilt(sos, x.mean(axis=1))
    return 10 * np.log10(np.mean(v ** 2) + 1e-20)

def side_low_db(y):
    sos = signal.butter(4, 120, btype="lowpass", fs=SR, output="sos")
    s = signal.sosfilt(sos, (y[:, 0] - y[:, 1]) / 2); m = signal.sosfilt(sos, (y[:, 0] + y[:, 1]) / 2)
    return 10 * np.log10((np.mean(s ** 2) + 1e-20) / (np.mean(m ** 2) + 1e-20))

def linear_residual(a, b, n=8192):
    """b minus its best linear (LTI) prediction from a (Wiener FIR from the whole clip): what the plugin added."""
    f, pxy = signal.csd(a, b, SR, nperseg=n)
    _, pxx = signal.welch(a, SR, nperseg=n)
    H = pxy / (pxx + 1e-30)
    h = np.fft.irfft(H, n)
    h = np.roll(h, n // 2) * np.hanning(n)
    lin = signal.fftconvolve(a, h)[n // 2: n // 2 + len(a)]
    return b - lin, lin

def program_dependence(x, y):
    """Hit-by-hit behaviour: what was added, per 46 ms frame, against that frame's level.
    slope = dB of added (relative to the frame) per dB of input level, over the loudest 18 dB of frames: ~0 = every
    hit gets the same colour (a static, level-normalised sound), >0 = louder hits crunch more (like driven hardware).
    spread = how much the added level moves frame to frame (sd, dB), at the same input level removed (residual sd)."""
    a = x.mean(axis=1); b = y.mean(axis=1)
    r, lin = linear_residual(a, b)
    fr = 2048; L = []; D = []
    for s in range(SR // 2, len(a) - fr, fr // 2):
        ex = np.mean(a[s:s + fr] ** 2); er = np.mean(r[s:s + fr] ** 2); el = np.mean(lin[s:s + fr] ** 2)
        if ex <= 0 or el <= 0: continue
        L.append(10 * np.log10(ex)); D.append(10 * np.log10(er / el + 1e-20))
    L = np.array(L); D = np.array(D)
    m = L > L.max() - 18
    if m.sum() < 8: return dict(pd_slope=None, pd_spread=None)
    k, c = np.polyfit(L[m], D[m], 1)
    res = D[m] - (k * L[m] + c)
    return dict(pd_slope=float(k), pd_spread=float(np.std(res)))

def music_measures(x, y, cpu, secs):
    lx, ly = lufs(x), lufs(y)
    g = 10 ** ((lx - ly) / 20)   # loudness-matched copy for the tonal measures
    ym = y * g
    pk = np.abs(y).max(); pkx = np.abs(x).max()
    yp = y * (pkx / max(pk, 1e-9))   # matched peak (the Inflator question: louder at the same peak?)
    return dict(
        added_db=added_db(x, y),
        crest_change_db=crest(ym) - crest(x),
        low_change_db=band_db(ym, 0, 100) - band_db(x, 0, 100),
        top_change_db=band_db(ym, 8000, 16000) - band_db(x, 8000, 16000),
        loudness_error_db=ly - lx,
        loudness_gain_at_same_peak_db=lufs(yp) - lx,
        low_side_db=side_low_db(ym),
        cpu_pct=100.0 * cpu / secs,
        **program_dependence(x, y),
    )

# ── Test signals ──────────────────────────────────────────────────────────────
def tone(freqs_amps, secs=1.5):
    t = np.arange(int(secs * SR)) / SR
    m = sum(a * np.sin(2 * np.pi * f * t) for f, a in freqs_amps)
    fade = np.minimum(1, t / 0.02)
    return np.stack([m * fade, m * fade], axis=1)

def harmonics(y, f0, n=7):
    m = y.mean(axis=1)[int(0.7 * SR):]
    w = np.hanning(len(m)); spec = np.abs(np.fft.rfft(m * w)); fr = np.fft.rfftfreq(len(m), 1 / SR)
    def amp(f):
        i = int(round(f / fr[1])); return spec[max(0, i - 3): i + 4].max()
    h1 = amp(f0)
    return [db(amp(f0 * k) / h1) if f0 * k < 20000 else None for k in range(2, n + 1)]

def thd_db(y, f0):
    hs = [h for h in harmonics(y, f0, 10) if h is not None]
    return 10 * np.log10(sum(10 ** (h / 10) for h in hs) + 1e-20)

def imd_db(y):
    """SMPTE-style: 60 Hz + 7 kHz (4:1). Sidebands at 7 kHz +-60, +-120 vs the 7 kHz tone."""
    m = y.mean(axis=1)[int(0.7 * SR):]
    w = np.hanning(len(m)); spec = np.abs(np.fft.rfft(m * w)); fr = np.fft.rfftfreq(len(m), 1 / SR)
    def amp(f):
        i = int(round(f / fr[1])); return spec[max(0, i - 2): i + 3].max()
    c = amp(7000); sb = sum(amp(7000 + d) ** 2 for d in (-120, -60, 60, 120))
    return 10 * np.log10(sb / (c ** 2) + 1e-20)

def alias_db(y, f0):
    """Energy that isn't a harmonic of f0 (in 20 Hz - 20 kHz), vs the fundamental: aliasing."""
    m = y.mean(axis=1)[int(0.7 * SR):]
    w = np.blackman(len(m)); spec = np.abs(np.fft.rfft(m * w)) ** 2; fr = np.fft.rfftfreq(len(m), 1 / SR)
    mask = (fr > 20) & (fr < 20000)
    for k in range(1, 40):
        if f0 * k > 22050: break
        mask &= np.abs(fr - f0 * k) > 15
    h1 = spec[np.abs(fr - f0) < 15].sum()
    return 10 * np.log10(spec[mask].sum() / h1 + 1e-20)

def burst_recovery(name):
    """1 kHz at -20 dBFS, a 300 ms burst 14 dB hotter, then -20 dBFS again. H2 / H3 of the quiet tone in 20 ms windows
    just after the burst vs before it: how far the colour moves after a loud hit and how long it takes to come back
    (bias shift / blocking / sag recovery). A static curve: 0 dB, 0 ms."""
    t = np.arange(int(2.6 * SR)) / SR
    env = np.where((t >= 1.2) & (t < 1.5), 10 ** (14 / 20), 1.0) * 10 ** (-20 / 20)
    env = np.convolve(env, np.ones(44) / 44, mode="same")
    m = np.sin(2 * np.pi * 1000 * t) * env * np.minimum(1, t / 0.02)
    y, _ = run(name, np.stack([m, m], 1), fixed=True)
    v = y.mean(1)
    def hh(s0):
        seg = v[s0:s0 + 882] * np.hanning(882)
        n = np.arange(882) / SR
        amp = lambda f: abs(np.sum(seg * np.exp(-2j * np.pi * f * n)))
        a1 = amp(1000); return db(amp(2000) / a1), db(amp(3000) / a1)
    h2b, h3b = hh(int(1.0 * SR))
    after = []
    for k in range(40):
        s0 = int(1.52 * SR) + k * 441
        h2, h3 = hh(s0); after.append((k * 10, h2 - h2b, h3 - h3b))
    dev2 = max(abs(a[1]) for a in after); dev3 = max(abs(a[2]) for a in after)
    rec = 0
    for ms, d2, d3 in after:
        if abs(d2) > 1.0 or abs(d3) > 1.0: rec = ms + 10
    return dict(h2_before=h2b, h3_before=h3b, h2_shift=dev2, h3_shift=dev3, recover_ms=rec)

HIT_LEVELS = [-12, -6, -15, -3, -9, -18, -6, -12, 0, -9, -15, -3, -6, -12, -9, 0, -18, -6, -3, -12, -15, -9, -6, 0,
              -12, -3, -18, -9, -6, -15, 0, -12]
def hits_test(name):
    """Hit by hit: 32 decaying 220 Hz hits (0 to -18 dBFS, shuffled, 4 per second) through the plugin as it really runs
    (AutoSaturate: AUTO after LEARN on this clip). H2 / H3 of each hit's first 40 ms vs the hit's level.
    Slope (dB per dB of hit level): a fixed analog unit gives about +1 (H2) and +2 (H3): louder hits are dirtier.
    About 0 = every hit comes out with the same colour whatever its level (a level-normalised, 'static' sound)."""
    hop = SR // 4; n = hop * len(HIT_LEVELS) + SR
    t = np.arange(hop) / SR
    hit = np.sin(2 * np.pi * 220 * t) * np.exp(-t * 9.0) * np.minimum(1, t / 0.002)
    m = np.zeros(n)
    for i, L in enumerate(HIT_LEVELS): m[i * hop:(i + 1) * hop] += hit * 10 ** (L / 20)
    y, _ = run(name, np.stack([m, m], 1))
    v = y.mean(1); w = np.hanning(1764); tt = np.arange(1764) / SR
    pts = []
    for i, L in enumerate(HIT_LEVELS):
        seg = v[i * hop + 88: i * hop + 88 + 1764] * w
        amp = lambda f: abs(np.sum(seg * np.exp(-2j * np.pi * f * tt)))
        a1 = amp(220); pts.append((L, db(amp(440) / a1), db(amp(660) / a1)))
    P = np.array(pts)
    k2 = np.polyfit(P[:, 0], P[:, 1], 1)[0]; k3 = np.polyfit(P[:, 0], P[:, 2], 1)[0]
    lo = P[P[:, 0] <= -15]; hi = P[P[:, 0] >= -3]
    return dict(h2_slope=float(k2), h3_slope=float(k3), h2_quiet=float(lo[:, 1].mean()), h2_loud=float(hi[:, 1].mean()),
                h3_quiet=float(lo[:, 2].mean()), h3_loud=float(hi[:, 2].mean()))

def response_vs_level(name, kind):
    """Pink noise at -30 and -10 dBFS RMS-ish: the transfer magnitude in bands, change from quiet to loud (dB)."""
    rng = np.random.default_rng(1)
    w = rng.standard_normal(int(4 * SR)); f = np.fft.rfftfreq(len(w), 1 / SR); W = np.fft.rfft(w); W[1:] /= np.sqrt(f[1:]); W[0] = 0
    pink = np.fft.irfft(W, len(w)); pink /= np.sqrt(np.mean(pink ** 2))
    out = {}
    for lvl in (-30, -10):
        x = np.stack([pink, pink], 1) * 10 ** (lvl / 20)
        y, _ = run(name, x, fixed=True)
        a = x.mean(1); b = y.mean(1)
        fr, pxy = signal.csd(a, b, SR, nperseg=8192); _, pxx = signal.welch(a, SR, nperseg=8192)
        H = np.abs(pxy) / (pxx + 1e-30)
        def at(f0): return 20 * np.log10(np.mean(H[(fr > f0 / 1.12) & (fr < f0 * 1.12)]) + 1e-12)
        ref = at(1000)
        out[lvl] = {fq: at(fq) - ref for fq in (40, 100, 5000, 12000)}
    return {fq: out[-10][fq] - out[-30][fq] for fq in out[-10]}

# ── Main ─────────────────────────────────────────────────────────────────────
def main():
    src_dir, out_dir = sys.argv[1], sys.argv[2]
    only = None
    if "--only" in sys.argv: only = sys.argv[sys.argv.index("--only") + 1].split(",")
    skip_ab = "--skip-ab" in sys.argv
    if "--hits-only" in sys.argv:
        res_path = os.path.join(out_dir, "benchmark.json")
        results = json.load(open(res_path)) if os.path.exists(res_path) else {}
        for name in [n for n in PROCESSORS if only is None or any(o in n for o in only)]:
            r = results.setdefault(name, {}); r["hits"] = hits_test(name); r["burst"] = burst_recovery(name)
            print(name, {k: round(v, 2) for k, v in r["hits"].items()}, {k: round(v, 1) for k, v in r["burst"].items()}, flush=True)
        json.dump(results, open(res_path, "w"), indent=1, default=float)
        return
    os.makedirs(out_dir, exist_ok=True)
    res_path = os.path.join(out_dir, "benchmark.json")
    results = json.load(open(res_path)) if os.path.exists(res_path) else {}
    sources = sorted(glob.glob(os.path.join(src_dir, "*.wav")))
    names = [n for n in PROCESSORS if only is None or any(o in n for o in only)]
    ab_dir = os.path.join(out_dir, "A-B audio")
    for name in names:
        kind, path, _ = PROCESSORS[name]
        if not os.path.exists(path):
            print("missing:", name); continue
        print("==", name, flush=True)
        r = results.setdefault(name, {})
        r["music"] = {}
        for s in sources:
            sname = os.path.splitext(os.path.basename(s))[0]
            if kind != "asat" and sname.startswith("8"): continue   # the quiet-intro test is for AUTO only
            x, sr = sf.read(s, always_2d=True); x = x[:, :2].astype(np.float64)
            y, cpu = run(name, x)
            mm = music_measures(x, y, cpu, len(x) / SR)
            r["music"][sname] = mm
            print("  %-26s added %6.1f  crest %+5.2f  low %+5.2f  top %+5.2f  loud err %+5.2f  +loud@peak %+5.2f  pd %s/%s  cpu %.2f%%" % (
                sname, mm["added_db"], mm["crest_change_db"], mm["low_change_db"], mm["top_change_db"], mm["loudness_error_db"],
                mm["loudness_gain_at_same_peak_db"], None if mm["pd_slope"] is None else round(mm["pd_slope"], 2),
                None if mm["pd_spread"] is None else round(mm["pd_spread"], 2), mm["cpu_pct"]), flush=True)
            if not skip_ab and name in AB_SET:
                d = os.path.join(ab_dir, sname); os.makedirs(d, exist_ok=True)
                L = lufs(x)
                seg = slice(int(2 * SR), int(10 * SR))
                if not os.path.exists(os.path.join(d, "0 - original.wav")):
                    sf.write(os.path.join(d, "0 - original.wav"), x[seg], SR, subtype="PCM_24")
                ym = y * 10 ** ((L - lufs(y)) / 20)
                if np.abs(ym).max() > 0.999: ym *= 0.999 / np.abs(ym).max()   # (only ever a hair; noted in the README)
                idx = AB_SET.index(name) + 1
                sf.write(os.path.join(d, f"{idx} - {name}.wav"), ym[seg], SR, subtype="PCM_24")
        # test signals: each processor as set; AutoSaturate at a fixed 0 dB manual drive (see run())
        h = {}
        for f0 in (100, 1000):
            for lvl in (-18, -12, -6, 0):
                y, _ = run(name, tone([(f0, 10 ** (lvl / 20))]), fixed=True)
                h[f"{f0}Hz {lvl}dB"] = harmonics(y, f0)
        r["harmonics"] = h
        steps = {}
        for f0 in (50, 100, 200, 500, 1000, 2000, 5000, 10000):
            y, _ = run(name, tone([(f0, 0.5)]), fixed=True)
            steps[str(f0)] = thd_db(y, f0)
        r["thd_vs_freq"] = steps
        y, _ = run(name, tone([(60, 0.4), (7000, 0.1)]), fixed=True); r["imd_db"] = imd_db(y)
        y, _ = run(name, tone([(9500, 0.7)]), fixed=True); r["alias_db"] = alias_db(y, 9500)
        # stereo decorrelation: identical L and R in (the full mix, mono), side vs mid out
        mx, _ = sf.read(os.path.join(src_dir, "4 full mix.wav"), always_2d=True)
        mono = np.repeat(mx[:, :2].mean(1, keepdims=True), 2, 1)
        y, _ = run(name, mono)
        r["stereo_side_db"] = 10 * np.log10(np.mean((y[:, 0] - y[:, 1]) ** 2) / (np.mean((y[:, 0] + y[:, 1]) ** 2) + 1e-30) + 1e-20)
        r["response_vs_level"] = response_vs_level(name, kind)
        r["burst"] = burst_recovery(name)
        r["hits"] = hits_test(name)
        print("  hits:", {k: round(v, 2) for k, v in r["hits"].items()}, " burst:", {k: round(v, 1) for k, v in r["burst"].items()}, flush=True)
        json.dump(results, open(res_path, "w"), indent=1, default=float)
    print("saved", res_path)

if __name__ == "__main__":
    main()
