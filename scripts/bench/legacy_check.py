#!/usr/bin/env python3
"""1.0 sessions in 1.1, end to end through the real plugin binaries (pedalboard):
    python legacy_check.py save   <plugin 1.0> <wav> <out dir>   LEARN in 1.0 (per tone), save each session's state
    python legacy_check.py render <plugin>     <wav> <out dir> <tag>   restore each saved state, render 3.5 s
    python legacy_check.py compare <out dir>                     max difference 1.0 vs 1.1 per session
Run save + render with 1.0 and render with 1.1 in separate processes (same bundle id). 3.5 s stays inside the first
follow window, so no background re-check can land at a different moment in the two runs."""
import os, sys, time, glob
import numpy as np, soundfile as sf
from pedalboard import load_plugin
SR = 44100
SETS = {"tape-analog": dict(tone="Tape", analog=True), "tube-analog": dict(tone="Tube", analog=True),
        "tube-static": dict(tone="Tube", analog=False), "console-80": dict(tone="Console", amount=80.0),
        "clip-lowprotect": dict(tone="Clip", low_protect=True, mix=70.0)}

def chunks(p, x, sleep=0.01):
    hop = SR // 4; out = []
    for s in range(0, x.shape[1], hop):
        out.append(p(x[:, s:s + hop], SR, reset=False)); time.sleep(sleep)
    return np.concatenate(out, axis=1)

def main():
    mode = sys.argv[1]
    if mode == "compare":
        d = sys.argv[2]
        for f in sorted(glob.glob(os.path.join(d, "*-1.0.wav"))):
            a, _ = sf.read(f); b, _ = sf.read(f.replace("-1.0.wav", "-1.1.wav"))
            print("%-18s max |1.0 - 1.1| = %.3g   (peak %.3f)" % (os.path.basename(f)[:-8], np.abs(a - b).max(), np.abs(a).max()))
        return
    path, wav, out = sys.argv[2], sys.argv[3], sys.argv[4]
    x, _ = sf.read(wav, always_2d=True); x = np.ascontiguousarray(x[:, :2].T.astype(np.float32))
    os.makedirs(out, exist_ok=True)
    for name, params in SETS.items():
        if mode == "save":
            p = load_plugin(path)
            for k, v in params.items(): setattr(p, k, v)
            chunks(p, x[:, : 6 * SR]); time.sleep(2.0)
            open(os.path.join(out, name + ".state"), "wb").write(p.raw_state)
            print("saved", name, len(p.raw_state), "bytes")
        else:
            p = load_plugin(path)
            p.raw_state = open(os.path.join(out, name + ".state"), "rb").read()
            y = chunks(p, x[:, : int(3.5 * SR)], 0.0)
            # 64-bit float WAV: bit-exact comparison
            sf.write(os.path.join(out, f"{name}-{sys.argv[5]}.wav"), y.T.astype(np.float64), SR, subtype="DOUBLE")
            print("rendered", name, sys.argv[5])

if __name__ == "__main__":
    main()
