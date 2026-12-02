#!/usr/bin/env python3
"""Sources for the sales-page video (AutoSaturateTest demo <outdir> <this out dir>). 99 Hertz pack audio only:
  mix.wav   = House Drums Volume 1 "Full Loop 1 - 128" (resampled to 130 BPM) + Deep Minimal Tech House One-Shots & Loops
              Vol. 1 "BASS LOOP - CLASSIC - Am - 130 BPM - BUMP" + "SYNTH LOOP - KELP - Am - 130 BPM - LIGHTNESS", 4 bars
  bass.wav  = that bass loop on its own
  vocal.wav = take-me-higher, our own VocalMaker vocal (AutoChop/Test/vocals)
Usage: make_sources.py <out dir>   (needs soundfile, numpy, scipy, pyloudnorm). Audio is never committed."""
import os, sys
import numpy as np, soundfile as sf, pyloudnorm as pyln
from scipy.signal import resample_poly

SR = 44100
PRODUCTS = os.path.expanduser("~/Desktop/Business/Products/")
HD = PRODUCTS + "House Drums Volume 1/Loops/Full Loops/"
DM = PRODUCTS + "Deep Minimal Tech House One-Shots & Loops Vol. 1/Loops/"
VOCAL = os.path.expanduser("~/Desktop/Business/Plugins/AutoChop/Test/vocals/take-me-higher_128bpm.wav")

def load(p):
    x, sr = sf.read(p, always_2d=True)
    assert sr == SR, p
    return x[:, :2] if x.shape[1] > 1 else np.repeat(x, 2, 1)

def peak_to(x, db=-1.0):
    return x * 10 ** ((db - 20 * np.log10(np.abs(x).max())) / 20)

out = sys.argv[1]
os.makedirs(out, exist_ok=True)
m = pyln.Meter(SR)
loud = lambda x, l: x * 10 ** ((l - m.integrated_loudness(x)) / 20)
drums = resample_poly(load(HD + "Full Loop 1 - 128.wav"), 64, 65, axis=0)   # 128 -> 130 BPM
bass = load(DM + "Bass Loops/BASS LOOP - CLASSIC - Am - 130 BPM - BUMP.wav")
synth = load(DM + "Synth Loops/SYNTH LOOP - KELP - Am - 130 BPM - LIGHTNESS.wav")
n = len(bass)
drums = np.tile(drums, (3, 1))[:n]
drums = np.pad(drums, ((0, n - len(drums)), (0, 0)))
synth = np.tile(synth, (2, 1))[:n]
mix = peak_to(loud(drums, -17) + loud(bass, -20) + loud(synth, -22))
for name, x in (("mix", mix), ("bass", peak_to(bass)), ("vocal", peak_to(load(VOCAL)))):
    sf.write(os.path.join(out, name + ".wav"), x.astype(np.float32), SR, subtype="FLOAT")
    print(name, f"{len(x) / SR:.2f} s", f"{m.integrated_loudness(x):.1f} LUFS")
