#pragma once
// AutoSaturate engine: the wet path (drive -> oversampled circuit -> undo drive -> tone EQ), stereo.
// The processor wraps it with the dry path, MIX, MATCH, the ceiling and the meters; the LEARN solver runs the same
// engine offline (mono, deterministic) to choose the drive, so what it measures is exactly what plays.
//
// Latency is constant whatever the oversampling: every path is padded to the 4x path's latency.
//
// Two engines live here. Engine 1 is AutoSaturate 1.0, kept bit-for-bit so 1.0 sessions sound exactly as they did.
// Engine 2 (1.1, every new instance) is "realer":
//  - TUBE is two stages: the 12AX7 triode feeding a pentode-style power stage (Models.h). AMOUNT sets how hard the
//    second stage is hit: low AMOUNT = triode-led smooth 2nd harmonic, high AMOUNT = the pentode's firmer, odd crunch.
//    The lows are eased into the second stage (frequency-dependent drive: kick and sub stay tight).
//  - AUTO follows the program level, not every hit: hits inside a 6 dB window of the section's level keep their own
//    drive, so louder hits crunch more (like hardware), while a real jump in level (quiet intro -> drop) is still caught.
//  - The tone EQs no longer darken the top (1.0 cut 8-16 kHz by 0.2-1 dB); TUBE gets a slight open top.
// HIGH END (both engines, off by default): the top is driven harder into the circuit and lifted after it, so it comes
// out open and saturated rather than just brighter.

#include <juce_dsp/juce_dsp.h>
#include "Models.h"

namespace asat
{
enum Tone { tape = 0, tube, console, transformer, clip, numTones };

inline const char* toneName (int t)
{
    static const char* n[] = { "TAPE", "TUBE", "CONSOLE", "TRANSFORMER", "CLIP" };
    return n[t >= 0 && t < numTones ? t : 0];
}

// AUTO oversampling: what each tone needs at 44.1 / 48 kHz (halved at 88.2 / 96k, none above). CLIP and the analog
// tape (hysteresis + record pre-emphasis spread a lot of high harmonics) need 4x to keep aliasing under -50 dB.
inline int autoOversampling (int tone, double fs, bool analog = false, int engine = 1)
{
    // 1.1 TUBE: the power stage's knee spreads high harmonics too (and HIGH END drives the top into it): 4x as well
    const int base = (tone == clip || (tone == tape && analog) || (tone == tube && engine >= 2)) ? 4 : 2;
    if (fs > 100000.0) return 1;
    if (fs > 50000.0) return std::max (1, base / 2);
    return base;
}

// What the circuit needs from the settings besides the tone (engine 2 / HIGH END).
struct ToneOpts
{
    int engine = 2;
    bool highEnd = false;
    double stage2 = 0.8;   // engine 2 TUBE: how hard the pentode stage is hit (from AMOUNT)
};

// How hard engine 2's pentode stage is hit at an AMOUNT (0..1). The triode runs at half scale in engine 2, so AUTO's
// drive lands more on the power stage: at the default, a warm 2nd with the 3rd coming in on the louder hits; at the
// top, the pentode leads (3rd about level with the 2nd on loud hits, like a driven valve unit).
inline double tubeStage2Drive (float amount)
{
    const double a = juce::jlimit (0.0f, 1.0f, amount), a0 = 0.35;
    if (a <= a0) return 1.2 + 8.0 * std::pow (a, 1.25);
    // 1.1.1: above the default the power stage is pushed more gently (the top was all pentode crunch)
    return 1.2 + 8.0 * std::pow (a0, 1.25) + 7.0 * (a - a0) / (1.0 - a0);   // retune: 3 -> 7 (HG-2 IN on: H3 ~ H2)
}
inline float tubeStage1Scale = 0.5f;
// 1.1.1 (Sam: "HG-2 is clearer in the hi / hi-mids"): the power stage is hit 40 % less hard and keeps more even
// harmonic, so a loud hit is H2 -34 / H3 -38 / H7 -82 (HG-2: -36 / -40 / -69) instead of H3 -24 / H7 -50 (the
// odd, high-order fizz in the hi-mids). AUTO still sets the overall amount. (bench: AutoSaturateBench tubeh)
inline double tubeStage2Mul = 0.6;
inline constexpr float tubeInputCal = 0.25f;   // engine 2 TUBE: input level calibration (-12 dB), undone after

// One channel of one tone's circuit at the oversampled rate (pre-emphasis, the model, de-emphasis).
class ToneChannel
{
public:
    void prepare (double osFs)
    {
        fs = osFs;
        tri.prepare (fs);
        tri2.prepare (fs);
        pen.prepare (fs);
        lfPre  = Biquad::lowShelf (fs, 90.0, -5.0, 0.6);    // engine 2 TUBE: lows eased into the pentode stage...
        lfPost = Biquad::lowShelf (fs, 90.0, 5.0, 0.6);     // ...and given back after it
        hePre  = Biquad::highShelf (fs, 4200.0, 7.0, 0.6);  // HIGH END: the top hits the circuit harder...
        hePost = Biquad::highShelf (fs, 4200.0, -7.0, 0.6); // ...and is brought back level after it
        hePreT  = Biquad::highShelf (fs, 4200.0, 3.0, 0.6); // TAPE already has its record pre-emphasis: a gentler push
        hePostT = Biquad::highShelf (fs, 4200.0, -3.0, 0.6);
        tapeM.prepare (fs);
        cls.prepare (fs);
        inXfmr.G = 1.5;  inXfmr.prepare (fs, 3.0, 1.6);
        xfmr.G = 3.0;    xfmr.prepare (fs, 6.0, 0.75);
        tapePre  = Biquad::highShelf (fs, 3500.0, 6.0, 0.6);
        tapePost = Biquad::highShelf (fs, 3500.0, -6.0, 0.6);
        xfPre    = Biquad::lowShelf (fs, 110.0, 8.0, 0.6);
        xfPost   = Biquad::lowShelf (fs, 110.0, -8.0, 0.6);
        hfDet = Biquad::highPass (fs, 5000.0);
        hfEnv.set (fs, 8.0);
        hfLoss.set (fs, 9000.0);
        reset();
    }
    void reset()
    {
        tri.reset(); tri2.reset(); pen.reset(); tapeM.reset(); cls.reset(); inXfmr.reset(); xfmr.reset();
        lfPre.reset(); lfPost.reset(); hePre.reset(); hePost.reset(); hePreT.reset(); hePostT.reset();
        tapePre.reset(); tapePost.reset(); xfPre.reset(); xfPost.reset(); hfDet.reset();
        hfEnv.reset(); hfLoss.reset(); hfCount = 0;
    }

    void resetHighEnd() { hePre.reset(); hePost.reset(); hePreT.reset(); hePostT.reset(); }

    inline float process (float u, int tone, const AnalogState& a, const ToneOpts& o)
    {
        if (! o.highEnd) return processTone (u, tone, a, o);
        if (tone == tape) return hePostT.process (processTone (hePreT.process (u), tone, a, o));
        return hePost.process (processTone (hePre.process (u), tone, a, o));
    }

private:
    inline float processTone (float u, int tone, const AnalogState& a, const ToneOpts& o)
    {
        switch (tone)
        {
            case tape:
            {
                const float p = tapePre.process (u + (a.on ? 0.01f * a.bias : 0.0f));
                float y = tapePost.process (tapeM.process (p, a));
                if (a.on)
                {
                    // self-erasure: hot highs lose top end (level-dependent frequency response). Quiet = flat.
                    const float e = hfEnv.process (std::abs (hfDet.process (p)));
                    const float loss = std::min (1.0f, 2.5f * e);
                    const float lp = hfLoss.process (y);
                    y += (lp - y) * loss;
                }
                return y;
            }
            case tube:
            {
                if (o.engine < 2) return tri.process (u, a);
                // triode (warm 2nd, at half scale) -> push-pull power stage (the odd crunch near its knee).
                // ANALOG: both stages' bias, grid blocking and sag move with the playing; off: their static curves.
                // Calibrated so that at 0 dB DRIVE the crunch comes in near 0 dBFS, like a hardware unit at unity.
                const float y1 = lfPre.process (tri2.process (u * (tubeInputCal * tubeStage1Scale), a) / tubeStage1Scale);
                return lfPost.process (pen.process (y1, o.stage2, a.on)) * (1.0f / tubeInputCal);
            }
            case console:
            {
                const float t = a.on ? inXfmr.process (u, a, 0.02) : u;
                return cls.process (t, a);
            }
            case transformer:
            {
                if (a.on)
                {
                    const float t = xfmr.process (u, a, 0.03);
                    return oddSoft (t * 0.5f, 2.0f) * 2.0f;
                }
                const float p = xfPre.process (u);
                return xfPost.process (oddSoft (p * 0.5f, 2.0f) * 2.0f);
            }
            case clip:
            default:
            {
                if (! a.on) return softClip (u, 0.85f);
                const float b = 0.02f * a.bias;
                return softClip (u + b, 0.85f) - softClip (b, 0.85f);
            }
        }
    }

    double fs = 88200.0;
    Triode tri; TriodeHiRes tri2; Pentode pen; TapeHysteresis tapeM; ClassAStage cls; TransformerCore inXfmr, xfmr;
    Biquad tapePre, tapePost, xfPre, xfPost, hfDet, lfPre, lfPost, hePre, hePost, hePreT, hePostT;
    OnePoleLP hfEnv, hfLoss;
    int hfCount = 0;
};

// Integer delay line (pre-allocated).
struct DelayLine
{
    std::vector<float> buf; int pos = 0, len = 0; float fill = 0.0f;
    void prepare (int samples, float initial = 0.0f) { fill = initial; len = std::max (1, samples + 1); buf.assign ((size_t) len, fill); pos = 0; delay = samples; }
    void reset() { std::fill (buf.begin(), buf.end(), fill); pos = 0; }
    inline float process (float x)
    {
        if (delay == 0) return x;
        buf[(size_t) pos] = x;
        int r = pos - delay; if (r < 0) r += len;
        const float y = buf[(size_t) r];
        if (++pos >= len) pos = 0;
        return y;
    }
    int delay = 0;
};

class Engine
{
public:
    struct Settings
    {
        int   tone = tape;
        bool  analog = false;
        float driveDb = 0.0f;       // base drive
        bool  follow = true;        // AUTO: the drive follows the level around followRefDb
        float followRefDb = -12.0f; // learned reference level (peak envelope, dBFS)
        bool  lowProtect = false;
        int   os = 2;               // 1, 2 or 4
        float eqDepth = 1.0f;       // tone EQ depth (0 at AMOUNT 0)
        float probeScale = 1.0f;    // solver: scales the signal into the circuit and back out (tiny = linear reference)
        bool  drift = true, noise = true, flutter = false;
        bool  tolerance = true;     // L/R component tolerance (ANALOG); the solver measures without it
        int   engine = 2;           // 1 = AutoSaturate 1.0 exactly (old sessions), 2 = 1.1
        bool  highEnd = false;      // HIGH END
        float amount = 0.35f;       // AMOUNT 0..1 (engine 2 TUBE: how hard the second stage is hit)
        float density = 0.0f;       // 1.1.1 engine 2: peak glue (dB of gain reduction per dB over the section level)
    };

    // Engine 2's AUTO: hits up to this far over the section's level keep their drive (louder hits crunch more).
    static constexpr float hitWindowDb = 6.0f;

    static constexpr float lowProtectHz = 100.0f;

    void prepare (double sampleRate, int maxBlock, int channels)
    {
        fs = sampleRate; numCh = juce::jlimit (1, 2, channels); maxN = std::max (1, maxBlock);
        os2 = std::make_unique<juce::dsp::Oversampling<float>> ((size_t) numCh, 1, juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, true);
        // 4x: two linear-phase half-band stages. (The default 4x second stage isn't constant-delay, which would comb
        // with the dry signal at MIX < 100 %.) The wide second stage is fine: what it lets through folds above 22 kHz
        // at 2x, where the first stage removes it.
        os4 = std::make_unique<juce::dsp::Oversampling<float>> ((size_t) numCh);
        os4->addOversamplingStage (juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, 0.05f, -90.0f, 0.06f, -75.0f);
        os4->addOversamplingStage (juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, 0.25f, -90.0f, 0.25f, -80.0f);
        os2->initProcessing ((size_t) maxN);
        os4->initProcessing ((size_t) maxN);
        // whole-sample latency per path: a fractional part is made up with a short delay at the oversampled rate
        const double l2 = os2->getLatencyInSamples(), l4 = os4->getLatencyInSamples();
        upPad[1] = (int) std::lround ((std::ceil (l2 - 1.0e-6) - l2) * 2.0);
        upPad[2] = (int) std::lround ((std::ceil (l4 - 1.0e-6) - l4) * 4.0);
        lat[0] = 0; lat[1] = (int) std::ceil (l2 - 1.0e-6); lat[2] = (int) std::ceil (l4 - 1.0e-6);
        totalLatency = lat[2] + flutterBase;
        for (int c = 0; c < 2; ++c)
        {
            for (int k = 0; k < 3; ++k) { ch[c][k].prepare (fs * (1 << k)); pad[c][k].prepare (totalLatency - flutterBase - lat[k]); upDelay[c][k].prepare (upPad[k]); }
            lowDelay[c].prepare (totalLatency);
            lp1[c] = Biquad::lowPass (fs, lowProtectHz); lp2[c] = lp1[c];
            dc[c].set (fs, 6.0);
            emPre[c] = Biquad::highShelf (fs, 3000.0, -hiGuardDb, 0.6); emPost[c] = Biquad::highShelf (fs, 3000.0, hiGuardDb, 0.6);
            flut[c].assign (64, 0.0f);
        }
        for (int k = 0; k < 3; ++k) gainHist[k].prepare (lat[k], 1.0f);   // gains start at unity (never 1/0)
        work.setSize (numCh, maxN, false, false, true);
        lowBuf.setSize (numCh, maxN, false, false, true);
        gainBuf.assign ((size_t) maxN, 1.0f);
        envAtk = (float) std::exp (-1.0 / (0.001 * fs));
        envRel = (float) std::exp (-1.0 / (1.5 * fs));
        envSlowAtk = (float) std::exp (-1.0 / (0.12 * fs));
        gSmooth = (float) std::exp (-1.0 / (0.005 * fs));
        driftK = (float) (1.0 - std::exp (-64.0 / (4.0 * fs)));
        noiseEnvK = (float) (1.0 - std::exp (-1.0 / (0.05 * fs)));
        dAtk = (float) std::exp (-1.0 / (0.025 * fs)); dRel = (float) std::exp (-1.0 / (0.250 * fs));
        dRefK = (float) (1.0 - std::exp (-1.0 / (1.0 * fs)));
        lastTone = -1; lastEq = -1.0f; lastEqKey = -1;
        reset();
    }

    void reset()
    {
        if (os2) os2->reset();
        if (os4) os4->reset();
        for (int c = 0; c < 2; ++c)
        {
            for (int k = 0; k < 3; ++k) { ch[c][k].reset(); pad[c][k].reset(); upDelay[c][k].reset(); }
            lowDelay[c].reset(); lp1[c].reset(); lp2[c].reset(); dc[c].reset(); emPre[c].reset(); emPost[c].reset();
            for (auto& b : post[c]) b.reset();
            std::fill (flut[c].begin(), flut[c].end(), 0.0f); flutPos[c] = 0;
            driftState[c] = 0.0f; driftTarget[c] = 0.0f; nEnv[c] = 0.0f;
        }
        for (auto& g : gainHist) g.reset();
        env = 0.0f; envSlow = 0.0f; gCur = -1.0f; dEnv = 0.0f; dRef = 0.0f; driftCount = 0; lastHighEnd = false; flutPhase = 0.0; rng = juce::Random (12345);
    }

    int latency() const { return totalLatency; }
    int pathLatency (int os) const { return lat[os >= 4 ? 2 : os >= 2 ? 1 : 0]; }
    float lastDriveDb() const { return lastDrive; }

    // io: input in, wet out (delayed by latency()). n <= maxBlock.
    void process (float* const* io, int n, const Settings& s)
    {
        const int k = s.os >= 4 ? 2 : s.os >= 2 ? 1 : 0;
        updatePostEq (s);
        if (s.highEnd != lastHighEnd)
        {
            lastHighEnd = s.highEnd;
            for (auto& cc : ch) for (auto& t : cc) t.resetHighEnd();
        }
        ToneOpts opts;
        opts.engine = s.engine; opts.highEnd = s.highEnd; opts.stage2 = tubeStage2Drive (s.amount) * tubeStage2Mul;
        const bool e2 = s.engine >= 2;
        // 1.1.1 high guard (engine 2, not with HIGH END, which drives the top on purpose): HG-2 keeps its highs clean
        // (-32..-38 dB added above 2 kHz on drums, ours was -22..-27) and puts the grit in the low-mids. A -8 dB shelf
        // from ~3 kHz before the circuit and its exact inverse after (RBJ shelves at +-g are reciprocal) does the same.
        const bool hiGuard = e2 && ! s.highEnd;
        if (hiGuard != lastHiGuard)
        {
            lastHiGuard = hiGuard;
            for (int c = 0; c < 2; ++c) { emPre[c].reset(); emPost[c].reset(); }
        }
        const bool tol = s.analog && s.tolerance;
        const float tolDb[2] = { tol ? 0.18f : 0.0f, tol ? -0.18f : 0.0f };   // L/R component tolerance

        // 1. low protect split + drive (base rate)
        float driveMax = -100.0f;
        for (int i = 0; i < n; ++i)
        {
            float a = 0.0f;
            for (int c = 0; c < numCh; ++c) a = std::max (a, std::abs (io[c][i]));
            env = a > env ? a + envAtk * (env - a) : a + envRel * (env - a);
            float dDb = s.driveDb;
            envSlow = a > envSlow ? a + envSlowAtk * (envSlow - a) : a + envRel * (envSlow - a);   // (kept warm in both engines)
            if (e2)
            {
                // engine 2: follow the section's level (120 ms attack); single hits only get pulled back past the window
                if (s.follow)
                    dDb += juce::jlimit (-40.0f, 3.0f, std::min (s.followRefDb - gainToDb (envSlow + 1.0e-6f),
                                                                  s.followRefDb + hitWindowDb - gainToDb (env + 1.0e-6f)));
            }
            else if (s.follow)
                dDb += juce::jlimit (-40.0f, 3.0f, s.followRefDb - gainToDb (env + 1.0e-6f));   // louder = less drive (at once), quieter = at most +3 dB
            const float gT = dbToGain (dDb);
            gCur = gCur < 0.0f ? gT : gT + gSmooth * (gCur - gT);
            gainBuf[(size_t) i] = gCur;
            driveMax = std::max (driveMax, gainToDb (gCur));
        }
        lastDrive = driveMax;

        for (int c = 0; c < numCh; ++c)
        {
            float* w = work.getWritePointer (c);
            float* lo = lowBuf.getWritePointer (c);
            for (int i = 0; i < n; ++i)
            {
                float x = io[c][i];
                if (s.lowProtect) { const float l = lp2[c].process (lp1[c].process (x)); lo[i] = l; x -= l; }
                else { lp2[c].process (lp1[c].process (x)); lo[i] = 0.0f; }   // keep the filters warm
                if (hiGuard) x = emPre[c].process (x);   // 1.1.1: the highs go into the circuit quieter (undone after)
                w[i] = x * gainBuf[(size_t) i] * dbToGainFast (tolDb[c]) * s.probeScale;
            }
        }

        // 2. drift + per-channel analog state (updated every 64 samples)
        AnalogState st[2];
        for (int c = 0; c < 2; ++c)
        {
            st[c].on = s.analog;
            const float t = tol ? (c == 0 ? 0.5f : -0.5f) : 0.0f;
            st[c].bias = s.analog ? t + (s.drift ? driftState[c] : 0.0f) : 0.0f;
            st[c].memory = tol ? (c == 0 ? 1.06f : 0.94f) : 1.0f;
        }
        driftCount += n;
        if (s.analog && s.drift)
            while (driftCount >= 64)
            {
                driftCount -= 64;
                for (int c = 0; c < 2; ++c)
                {
                    if (rng.nextInt (4000) == 0) driftTarget[c] = rng.nextFloat() * 1.2f - 0.6f;   // wanders every ~5 s
                    driftState[c] += driftK * (driftTarget[c] - driftState[c]);
                }
            }

        // 3. oversampled circuit
        juce::dsp::AudioBlock<float> blk (work.getArrayOfWritePointers(), (size_t) numCh, (size_t) n);
        if (k == 0)
        {
            for (int c = 0; c < numCh; ++c)
            {
                float* w = work.getWritePointer (c);
                for (int i = 0; i < n; ++i) w[i] = ch[c][0].process (w[i], s.tone, st[c], opts);
            }
        }
        else
        {
            auto& ov = k == 1 ? *os2 : *os4;
            auto up = ov.processSamplesUp (blk);
            for (int c = 0; c < numCh; ++c)
            {
                float* u = up.getChannelPointer ((size_t) c);
                const int m = (int) up.getNumSamples();
                for (int i = 0; i < m; ++i) u[i] = upDelay[c][k].process (ch[c][k].process (u[i], s.tone, st[c], opts));
            }
            ov.processSamplesDown (blk);
        }

        // 4. undo the drive (delayed to line up with the path), pad to constant latency, tone EQ, add the lows back
        const float inv = 1.0f / s.probeScale;
        for (int i = 0; i < n; ++i) gainBuf[(size_t) i] = 1.0f / gainHist[k].process (gainBuf[(size_t) i]);
        for (int c = 0; c < numCh; ++c)
        {
            float* w = work.getWritePointer (c);
            const float* lo = lowBuf.getReadPointer (c);
            const float untol = 1.0f / dbToGainFast (tolDb[c]);
            for (int i = 0; i < n; ++i)
            {
                float y = pad[c][k].process (w[i] * gainBuf[(size_t) i] * inv * untol);
                y = dc[c].process (y);
                if (hiGuard) y = emPost[c].process (y);
                y = flutterTap (c, y, s.flutter && s.analog && s.tone == tape);
                y += lowDelay[c].process (lo[i]);
                for (int b = 0; b < numPost; ++b) y = post[c][(size_t) b].process (y);
                if (s.analog && s.noise)
                {
                    nEnv[c] += noiseEnvK * (std::abs (y) - nEnv[c]);   // noise that rides the signal, -74 dB under it
                    y += (rng.nextFloat() - 0.5f) * 3.46f * nEnv[c] * 2.0e-4f;
                }
                io[c][i] = y;
            }
        }

        // 5. density (1.1.1, engine 2): peaks over the section's level are eased down a little, stereo-linked and
        //    slow enough to keep the click of a hit and not buzz (25 ms attack, 250 ms release), so the sound gets thicker / glued
        //    the way a valve unit does, without more distortion. MATCH makes the level up.
        if (s.density > 0.0f)
        {
            for (int i = 0; i < n; ++i)
            {
                float a = 0.0f;
                for (int c = 0; c < numCh; ++c) a = std::max (a, io[c][i] * io[c][i]);
                dEnv = a > dEnv ? a + dAtk * (dEnv - a) : a + dRel * (dEnv - a);
                dRef += dRefK * (dEnv - dRef);
                const float over = 10.0f * std::log10 ((dEnv + 1.0e-12f) / (dRef + 1.0e-12f));
                const float g = over > 0.0f ? dbToGain (-s.density * over) : 1.0f;
                for (int c = 0; c < numCh; ++c) io[c][i] *= g;
            }
        }
        else { dEnv = 0.0f; dRef = 0.0f; }
    }

private:
    static float dbToGainFast (float db) { return db == 0.0f ? 1.0f : dbToGain (db); }

    // Wow + flutter (tape, ANALOG + FLUTTER): a tiny fractional delay wobble around flutterBase samples.
    inline float flutterTap (int c, float x, bool on)
    {
        auto& b = flut[c]; int& p = flutPos[c];
        b[(size_t) p] = x;
        float d = (float) flutterBase;
        if (on)
        {
            if (c == 0) flutPhase += 1.0 / fs;
            const double t = flutPhase;
            d += (float) (0.35 * std::sin (2 * kPi * 0.55 * t) + 0.08 * std::sin (2 * kPi * 6.3 * t + c * 0.7));
        }
        const int di = (int) d; const float fr = d - (float) di;
        int r0 = p - di, r1 = r0 - 1;
        if (r0 < 0) r0 += 64;
        if (r1 < 0) r1 += 64;
        const float y = b[(size_t) r0] + (b[(size_t) r1] - b[(size_t) r0]) * fr;
        if (++p >= 64) p = 0;
        return y;
    }

    void updatePostEq (const Settings& s)
    {
        const int key = s.engine * 2 + (s.highEnd ? 1 : 0);
        if (s.tone == lastTone && key == lastEqKey && std::abs (s.eqDepth - lastEq) < 0.01f) return;
        lastTone = s.tone; lastEq = s.eqDepth; lastEqKey = key;
        const float d = juce::jlimit (0.0f, s.engine >= 2 ? 3.0f : 1.0f, s.eqDepth);
        std::array<Biquad, numPost> q;
        for (auto& b : q) b.setIdentity();
        if (s.highEnd)   // the open top: a gentle lift above ~8 kHz, as much as the tone's AMOUNT depth
            q[3] = Biquad::highShelf (fs, 8000.0, 1.6 * d, 0.55);
        if (s.engine >= 2)
        {
            // 1.1: no darkening. Tape keeps its head bump; its highs still soften a little when they're hot (that's in the
            // circuit), but no fixed cut on top of that. Tube gets a slight open top; transformer is flat up top.
            switch (s.tone)
            {
                case tape:        q[0] = Biquad::peak (fs, 55.0, 1.0, 1.1 * d); q[1] = Biquad::peak (fs, 130.0, 1.4, -0.5 * d);
                                  q[2] = Biquad::highShelf (fs, 3000.0, 0.9 * d, 0.5);   // retune: 10 k +0.5d -> 3 k +0.9d (driven tape came out 3 dB darker than HG-2 above 2 kHz)
                                  if (! s.highEnd) q[3] = Biquad::peak (fs, 5500.0, 0.6, 0.45 * d); break;   // 1.1.1: a little presence
                // 1.1.1: + a broad presence lift from ~2.5 kHz (HG-2 default: +0.7 dB across 2-12 kHz), growing with AMOUNT
                // HG-2 shape: a broad presence bump (2-12 kHz, most at 5-8 kHz) that's flat again by 15 kHz, not more air
                case tube:        q[0] = Biquad::lowShelf (fs, 90.0, 0.3 * d); q[1] = Biquad::highShelf (fs, 10000.0, 0.3 * std::min (d, 1.0f), 0.6);
                                  q[2] = Biquad::peak (fs, 6000.0, 0.55, 0.75 * d); break;
                case console:     q[0] = Biquad::highShelf (fs, 14000.0, 0.6 * d); q[1] = Biquad::lowShelf (fs, 40.0, -0.4 * d); break;
                case transformer: q[0] = Biquad::lowShelf (fs, 70.0, 0.5 * d); break;
                default: break;
            }
            for (int c = 0; c < 2; ++c)
                for (int b = 0; b < numPost; ++b) post[c][(size_t) b].copyCoefs (q[(size_t) b]);
            return;
        }
        switch (s.tone)
        {
            case tape:        q[0] = Biquad::peak (fs, 55.0, 1.0, 1.1 * d); q[1] = Biquad::peak (fs, 130.0, 1.4, -0.5 * d);
                              q[2] = Biquad::highShelf (fs, 15000.0, -1.5 * d, 0.5); break;   // head bump + dip, HF loss
            case tube:        q[0] = Biquad::lowShelf (fs, 90.0, 0.4 * d); q[1] = Biquad::highShelf (fs, 10000.0, -0.6 * d); break;
            case console:     q[0] = Biquad::highShelf (fs, 14000.0, 0.6 * d); q[1] = Biquad::lowShelf (fs, 40.0, -0.4 * d); break;
            case transformer: q[0] = Biquad::lowShelf (fs, 70.0, 0.5 * d); q[1] = Biquad::highShelf (fs, 16000.0, -0.4 * d); break;
            default: break;
        }
        for (int c = 0; c < 2; ++c)
            for (int b = 0; b < numPost; ++b) post[c][(size_t) b].copyCoefs (q[(size_t) b]);
    }

    static constexpr int numPost = 4, flutterBase = 2;
    double fs = 44100.0;
    int numCh = 2, maxN = 512, totalLatency = 0;
    int lat[3] = { 0, 0, 0 };
    std::unique_ptr<juce::dsp::Oversampling<float>> os2, os4;
    ToneChannel ch[2][3];
    DelayLine pad[2][3], lowDelay[2], gainHist[3], upDelay[2][3];
    int upPad[3] = { 0, 0, 0 };
    Biquad lp1[2], lp2[2];
    std::array<Biquad, numPost> post[2];
    DcBlock dc[2];
    std::vector<float> flut[2]; int flutPos[2] = { 0, 0 }; double flutPhase = 0.0;
    juce::AudioBuffer<float> work, lowBuf;
    std::vector<float> gainBuf;
    float env = 0.0f, envAtk = 0.0f, envRel = 0.0f, gSmooth = 0.0f, gCur = -1.0f, lastDrive = 0.0f;
    float envSlow = 0.0f, envSlowAtk = 0.0f; bool lastHighEnd = false; int lastEqKey = -1;
    float driftState[2] = {}, driftTarget[2] = {}, driftK = 0.0f, nEnv[2] = {}, noiseEnvK = 0.0f;
    int driftCount = 0, lastTone = -1; float lastEq = -1.0f;
    juce::Random rng { 12345 };
    float dEnv = 0.0f, dRef = 0.0f, dAtk = 0.0f, dRel = 0.0f, dRefK = 0.0f;
    static constexpr double hiGuardDb = 4.0;   // retune: 8 -> 4 (HG-2 IN on adds -20 dB up top, 8 dB left it dull)
    Biquad emPre[2], emPost[2]; bool lastHiGuard = false;
};
} // namespace asat
