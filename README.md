# AutoSaturate

The saturator that picks its own drive and always matches the level. Audio effect: VST3 and AU (`aufx ASat Hz99`) on macOS, VST3 on Windows. Built with [JUCE](https://juce.com) 8.

- **AUTO DRIVE:** LEARN listens to ~3 s, works out what the sound is (drums, kick, bass, sub, vocal, mix, loud master, instrument) and solves for the drive that adds a set amount of harmonics for that source at the chosen AMOUNT, backing off if the transients would lose too much. It plays the real engine offline to do it, so what it measures is what you hear. After LEARN the drive follows the sound: louder parts get less drive at once, quieter parts at most +3 dB, and a re-check every 4 s (only when the sound changes) moves it by at most 0.5 dB/s, within 4 dB of LEARN.
- **MATCH:** output loudness = input loudness (solved at LEARN, then a slow K-weighted tracker, 1 dB/s), plus a peak-safe ceiling (soft above -0.5 dBFS, never over 0).
- **Tones:** TAPE (Jiles-Atherton hysteresis, record/playback emphasis, head bump, level-dependent HF loss), TUBE (12AX7 triode on a load line, cathode bias that shifts with the signal, grid conduction, supply sag), CONSOLE (input transformer + class-A transistor stage + push-pull output), TRANSFORMER (core flux model: the lows saturate first), CLIP (soft-knee clipper). ANALOG on = the stateful circuits + L/R tolerance, drift and noise that rides the signal; off = each circuit's static curve.
- MIX, LOW PROTECT (below 100 Hz stays clean), manual DRIVE, FLUTTER, oversampling (AUTO / off / 2x / 4x, constant latency of 57 samples at any setting).
- **1.1 engine** (new instances; `Source/Engine.h`): TUBE is two stages, the 12AX7 triode into a push-pull pentode-style power stage (Models.h `Pentode`: 3/2-power plate current, plate knee, per-half grid blocking, supply sag). There are no stage controls: AMOUNT sets how hard the power stage is hit (low = triode-led 2nd, high = the pentode's 3rd leads on loud hits). The lows are eased into the power stage. AUTO now follows the section's level (120 ms) and lets single hits keep their drive within a 6 dB window, so louder hits crunch more, the way hardware does, while a real jump in level is still caught. The tone EQs no longer darken the top. TUBE runs 4x on AUTO oversampling.
- **HIGH END** (free): the top is driven harder into the circuit (+7 dB shelf at 4.2 kHz before, the same back after) and lifted by up to 1.6 dB above 8 kHz with AMOUNT, so it comes out open and saturated, level-matched.
- **1.0 sessions**: a state without an `engine` property was saved by 1.0 and keeps engine 1, bit for bit (tested against a frozen copy of the 1.0 DSP in `Test/Legacy10`, and end to end with `scripts/bench/legacy_check.py`). The oversampling menu has an ENGINE section to move a session on to 1.1 (it re-learns).
- **Ceilings** (`Features.h`): unchanged in 1.1. 1.1 TUBE aims 1.5 dB higher than 1.0 (`toneTargetOffsetDb2`), still under every ceiling on every test source.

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
Sales-page video: `scripts/video/make_sources.py <src>` (99 Hertz pack audio), then `AutoSaturateTest demo <render dir> <src>` drives the real editor offscreen and writes `frames.mp4` (1920x1080, 30 fps), `audio.wav` (the plugin's own output) and `timeline.txt`.
`-DAUTOSAT_BENCH_ONLY=ON` builds `AutoSaturateBench` (harmonics, LEARN per source, CPU, flatness) for fast DSP tuning.
Benchmark against other plugins: `scripts/bench/bench.py <sources> <out>` then `scripts/bench/report.py <out>` (pedalboard venv).
