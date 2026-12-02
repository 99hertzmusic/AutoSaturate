# AutoSaturate

The saturator that picks its own drive and always matches the level. Audio effect: VST3 and AU (`aufx ASat Hz99`) on macOS, VST3 on Windows. Built with [JUCE](https://juce.com) 8.

- **AUTO DRIVE:** LEARN listens to ~3 s, works out what the sound is (drums, kick, bass, sub, vocal, mix, loud master, instrument) and solves for the drive that adds a set amount of harmonics for that source at the chosen AMOUNT, backing off if the transients would lose too much. It plays the real engine offline to do it, so what it measures is what you hear. After LEARN the drive follows the sound: louder parts get less drive at once, quieter parts at most +3 dB, and a re-check every 4 s (only when the sound changes) moves it by at most 0.5 dB/s, within 4 dB of LEARN.
- **MATCH:** output loudness = input loudness (solved at LEARN, then a slow K-weighted tracker, 1 dB/s), plus a peak-safe ceiling (soft above -0.5 dBFS, never over 0).
- **Tones:** TAPE (Jiles-Atherton hysteresis, record/playback emphasis, head bump, level-dependent HF loss), TUBE (12AX7 triode on a load line, cathode bias that shifts with the signal, grid conduction, supply sag), CONSOLE (input transformer + class-A transistor stage + push-pull output), TRANSFORMER (core flux model: the lows saturate first), CLIP (soft-knee clipper). ANALOG on = the stateful circuits + L/R tolerance, drift and noise that rides the signal; off = each circuit's static curve.
- MIX, LOW PROTECT (below 100 Hz stays clean), manual DRIVE, FLUTTER, oversampling (AUTO / off / 2x / 4x, constant latency of 57 samples at any setting).

Free vs upgrade lives in `Source/Features.h`, with the per-source targets and the default-AMOUNT ceilings. Licence product id `autosaturate` (not on the server allowlist yet).

Copyright (c) 2026 99 Hertz Limited

## Licence

AutoSaturate is free software: you can redistribute it and/or modify it under the terms of the GNU Affero General Public License version 3 (AGPLv3). See [LICENSE](LICENSE).

Third-party parts:

- **JUCE** 8.0.13, used under its AGPLv3 open-source licence. Not included in this repo; CMake downloads it at build time.
- **TweetNaCl** (`Source/Licence/tweetnacl.c`, `tweetnacl.h`), public domain.
- **Barlow Condensed** and **Share Tech Mono** fonts (`Resources/Fonts/`), SIL Open Font License 1.1.
- The circuit models are written from the published equations (Koren triode model; Jiles-Atherton 1986; transformer magnetising current). No third-party DSP code.

## Building

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target AutoSaturate_VST3 AutoSaturate_AU
```

Tests: `-DAUTOSAT_BUILD_TEST=ON`, then `AUTOSAT_SOURCES=<folder> AutoSaturateTest <outdir> [harm,robust,alias,auto,dyn,match,state,gate,alloc,editor,ui]` (everything by default; UI snapshots to `<outdir>`; the source folder holds the benchmark WAVs, which aren't in the repo).
`-DAUTOSAT_BENCH_ONLY=ON` builds `AutoSaturateBench` (harmonics, LEARN per source, CPU, flatness) for fast DSP tuning.
Benchmark against other plugins: `scripts/bench/bench.py <sources> <out>` then `scripts/bench/report.py <out>` (pedalboard venv).
