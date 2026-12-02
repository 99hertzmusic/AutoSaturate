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

# ── What runs: producer "warmth" settings in each pro plugin (+ a pushed setting for the level sweeps) ──────────────
def asat(tone, analog=True, amount=35.0, **kw):
    p = dict(tone=tone, amount=amount, analog=analog, match_level=True, auto_drive=True, oversampling="Auto")
    p.update(kw)
    return ("asat", ASAT, p)

PROCESSORS = {
    # AutoSaturate (AUTO, default AMOUNT unless stated)
    "AutoSaturate TAPE (AUTO, ANALOG)":        asat("Tape"),
    "AutoSaturate TUBE (AUTO, ANALOG)":        asat("Tube"),
    "AutoSaturate CONSOLE (AUTO, ANALOG)":     asat("Console"),
    "AutoSaturate TRANSFORMER (AUTO, ANALOG)": asat("Transformer"),
    "AutoSaturate CLIP (AUTO)":                asat("Clip"),
    "AutoSaturate TAPE (AUTO, free, static)":   asat("Tape", analog=False),
    "AutoSaturate TUBE (AUTO, free, static)":   asat("Tube", analog=False),
    # References
    "Decapitator A drive 4 (auto-gain)": ("ref", VST + "Soundtoys/Decapitator.vst3", dict(style="A", drive=4.0, autogain=True)),
    "Decapitator A drive 2 (auto-gain)": ("ref", VST + "Soundtoys/Decapitator.vst3", dict(style="A", drive=2.0, autogain=True)),
    # (styles E / N / T left the audio unprocessed in this offline host, so they aren't in the tables)
    "Saturn 2 Warm Tape 20%":            ("ref", VST + "FabFilter Saturn 2.vst3", dict(band_1_style="Warm Tape", band_1_drive=20.0)),
    "Saturn 2 Warm Tube 20%":            ("ref", VST + "FabFilter Saturn 2.vst3", dict(band_1_style="Warm Tube", band_1_drive=20.0)),
    "HG-2 default":                      ("ref", AU + "Black Box Analog Design HG-2.component", dict()),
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
AB_SET = ["AutoSaturate TAPE (AUTO, ANALOG)", "AutoSaturate TUBE (AUTO, ANALOG)", "AutoSaturate TAPE (AUTO, free, static)",
          "Decapitator A drive 4 (auto-gain)", "Saturn 2 Warm Tape 20%", "Saturn 2 Warm Tube 20%", "HG-2 default",
          "Radiator input +6", "Tape Cassette 2 sat +6 (no noise)", "RC-20 Distort Tape only", "Inflator 50% curve 0"]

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
            print("  %-26s added %6.1f  crest %+5.2f  low %+5.2f  top %+5.2f  loud err %+5.2f  +loud@peak %+5.2f  cpu %.2f%%" % (
                sname, mm["added_db"], mm["crest_change_db"], mm["low_change_db"], mm["top_change_db"], mm["loudness_error_db"],
                mm["loudness_gain_at_same_peak_db"], mm["cpu_pct"]), flush=True)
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
        json.dump(results, open(res_path, "w"), indent=1, default=float)
    print("saved", res_path)

if __name__ == "__main__":
    main()
