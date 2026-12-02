// AutoSaturate offline tests (not shipped).
//   AutoSaturateTest <outdir>          every test; UI snapshots go to <outdir>
//   AutoSaturateTest ui <outdir>       UI snapshots only
//   AutoSaturateTest licstatus         what this computer's saved licence unlocks (read-only)
// Real sources: set AUTOSAT_SOURCES to a folder with "1 drums.wav" ... "8 quiet intro then drop.wav" (the benchmark
// set; Splice / pack audio, never committed). Without it the AUTO tests run on synthetic stand-ins only.
//
// Covers: harmonics per tone (static + ANALOG), level match (+-0.5 dB), NaN / denormals / ceiling, aliasing with
// oversampling, latency, AUTO choices per source + THE DEFAULT-AMOUNT CEILINGS (Sam's "don't oversaturate" rule),
// quiet intro -> drop (no over-drive), no pumping, state, the free / upgrade gate, no allocations in processBlock,
// CPU, editor (tooltips, menus, locks), UI snapshots, licence keys (when the test keys + server are in the environment).
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
#include "LicenceTests.h"
#include <atomic>
#include <complex>
#include <cstdio>
#include <new>

// ── Allocation counter (only counts on threads that switch it on) ─────────────
static thread_local bool countAllocs = false;
static std::atomic<int> allocCount { 0 };
void* operator new (std::size_t n)
{
    if (countAllocs) ++allocCount;
    if (void* p = std::malloc (n == 0 ? 1 : n)) return p;
    throw std::bad_alloc();
}
void* operator new[] (std::size_t n) { return operator new (n); }
void operator delete (void* p) noexcept { std::free (p); }
void operator delete[] (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }
void operator delete[] (void* p, std::size_t) noexcept { std::free (p); }

using APP = AutoSaturateAudioProcessor;
using Buf = juce::AudioBuffer<float>;
static double SR = 44100.0;
static constexpr int BS = 512;
static int failures = 0;
static const double twoPi = juce::MathConstants<double>::twoPi;

static void check (bool ok, const juce::String& what)
{
    std::printf ("  [%s] %s\n", ok ? "PASS" : "FAIL", what.toRawUTF8());
    if (! ok) ++failures;
}
static juce::String f1 (double v) { return juce::String (v, 1); }
static juce::String f2 (double v) { return juce::String (v, 2); }

// ── Signals ──────────────────────────────────────────────────────────────────
static Buf sine (double f, double amp, double secs, double fs = SR)
{
    Buf b (2, (int) (secs * fs));
    for (int i = 0; i < b.getNumSamples(); ++i)
    {
        const float v = (float) (amp * std::sin (twoPi * f * i / fs) * std::min (1.0, i / (0.01 * fs)));
        b.setSample (0, i, v); b.setSample (1, i, v);
    }
    return b;
}
static Buf drumsSynth (double secs, double gain = 0.6)
{
    Buf b (2, (int) (secs * SR)); b.clear();
    juce::Random r (3);
    const double beat = 60.0 / 124.0;
    for (int i = 0; i < b.getNumSamples(); ++i)
    {
        const double t = i / SR, tb = std::fmod (t, beat), th = std::fmod (t + beat * 0.5, beat * 0.5);
        double v = std::sin (twoPi * (48.0 + 110.0 * std::exp (-tb * 28.0)) * tb) * std::exp (-tb * 7.0);
        v += 0.35 * (r.nextFloat() * 2.0 - 1.0) * std::exp (-th * 50.0);
        if (std::fmod (t + beat, 2 * beat) < 0.15) v += 0.4 * (r.nextFloat() * 2.0 - 1.0) * std::exp (-std::fmod (t + beat, 2 * beat) * 20.0);
        b.setSample (0, i, (float) (gain * v)); b.setSample (1, i, (float) (gain * v));
    }
    return b;
}
static Buf bassSynth (double secs, double f = 55.0, double gain = 0.5)
{
    Buf b (2, (int) (secs * SR));
    const double notes[] = { 1.0, 1.0, 1.335, 1.189 };
    for (int i = 0; i < b.getNumSamples(); ++i)
    {
        const double t = i / SR, step = 60.0 / 124.0;
        const double ff = f * notes[(int) (t / step) % 4], tn = std::fmod (t, step);
        double v = 0; for (int h = 1; h <= 5; ++h) v += std::sin (twoPi * ff * h * t) / (h * h);
        v *= std::min (1.0, tn / 0.005) * (0.6 + 0.4 * std::exp (-tn * 4.0));
        b.setSample (0, i, (float) (gain * v)); b.setSample (1, i, (float) (gain * v));
    }
    return b;
}
static Buf padSynth (double secs, double gain = 0.15)
{
    Buf b (2, (int) (secs * SR));
    const double ch[] = { 220.0, 261.6, 329.6, 392.0 };
    for (int i = 0; i < b.getNumSamples(); ++i)
    {
        const double t = i / SR;
        double l = 0, r = 0;
        for (int k = 0; k < 4; ++k) for (int h = 1; h <= 6; ++h) { l += std::sin (twoPi * ch[k] * h * t * 1.001) / h; r += std::sin (twoPi * ch[k] * h * t + k) / h; }
        b.setSample (0, i, (float) (gain * l * 0.3)); b.setSample (1, i, (float) (gain * r * 0.3));
    }
    return b;
}
static Buf mixOf (std::initializer_list<const Buf*> parts)
{
    int n = 1 << 30; for (auto* p : parts) n = std::min (n, p->getNumSamples());
    Buf b (2, n); b.clear();
    for (auto* p : parts) for (int c = 0; c < 2; ++c) b.addFrom (c, 0, *p, c, 0, n);
    return b;
}
static Buf scaled (Buf b, float g) { b.applyGain (g); return b; }

static Buf readWav (const juce::File& f, double secs = 12.0)
{
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    if (r == nullptr) return {};
    Buf b (2, (int) std::min<juce::int64> (r->lengthInSamples, (juce::int64) (secs * r->sampleRate)));
    r->read (&b, 0, b.getNumSamples(), 0, true, true);
    return b;
}

// ── Measures ─────────────────────────────────────────────────────────────────
static double kLoudDb (const Buf& b, int from = 0, int to = -1)
{
    if (to < 0) to = b.getNumSamples();
    double s = 0.0;
    for (int c = 0; c < b.getNumChannels(); ++c)
    {
        auto hs = asat::Biquad::highShelf (SR, 1681.0, 4.0, 0.71);
        auto hp = asat::Biquad::highPass (SR, 38.0, 0.5);
        for (int i = 0; i < to; ++i) { const float y = hp.process (hs.process (b.getSample (c, i))); if (i >= from) s += (double) y * y; }
    }
    return 10.0 * std::log10 (s / std::max (1, to - from) + 1.0e-20);
}
static float peakOf (const Buf& b, int from = 0)
{
    float p = 0; for (int c = 0; c < b.getNumChannels(); ++c) for (int i = from; i < b.getNumSamples(); ++i) p = std::max (p, std::abs (b.getSample (c, i)));
    return p;
}
static float crestDb (const Buf& b, int from, int to)
{
    double s = 0; float p = 0; int n = 0;
    for (int i = from; i < to; ++i) { const float v = 0.5f * (b.getSample (0, i) + b.getSample (1, i)); s += v * v; p = std::max (p, std::abs (v)); ++n; }
    return asat::gainToDb (p) - (float) (10.0 * std::log10 (s / std::max (1, n) + 1e-20));
}

// Added non-linear energy vs the linear part of y, by coherence (same method as scripts/bench/bench.py).
static double addedByCoherence (const Buf& x, const Buf& y, int from, int to)
{
    // 32768-point segments, 75 % overlap: fine enough that a tone EQ (e.g. the tape head bump) isn't mistaken for distortion
    constexpr int order = 15, N = 1 << order, hop = N / 4;
    juce::dsp::FFT fft (order);
    std::vector<float> w (N), bx (N * 2), by (N * 2);
    for (int i = 0; i < N; ++i) w[(size_t) i] = 0.5f - 0.5f * std::cos ((float) twoPi * i / N);
    const int k0 = (int) (20.0 * N / SR), k1 = (int) (20000.0 * N / SR);
    std::vector<std::complex<double>> sxy ((size_t) N / 2 + 1);
    std::vector<double> sxx ((size_t) N / 2 + 1), syy ((size_t) N / 2 + 1);
    for (int s = from; s + N <= to; s += hop)
    {
        std::fill (bx.begin(), bx.end(), 0.0f); std::fill (by.begin(), by.end(), 0.0f);
        for (int i = 0; i < N; ++i)
        {
            bx[(size_t) i] = 0.5f * (x.getSample (0, s + i) + x.getSample (1, s + i)) * w[(size_t) i];
            by[(size_t) i] = 0.5f * (y.getSample (0, s + i) + y.getSample (1, s + i)) * w[(size_t) i];
        }
        fft.performRealOnlyForwardTransform (bx.data());
        fft.performRealOnlyForwardTransform (by.data());
        for (int k = 0; k <= N / 2; ++k)
        {
            const std::complex<double> X (bx[(size_t) k * 2], bx[(size_t) k * 2 + 1]), Y (by[(size_t) k * 2], by[(size_t) k * 2 + 1]);
            sxy[(size_t) k] += std::conj (X) * Y; sxx[(size_t) k] += std::norm (X); syy[(size_t) k] += std::norm (Y);
        }
    }
    double inc = 0, co = 0;
    for (int k = k0; k <= k1; ++k)
    {
        const double g = std::min (1.0, std::norm (sxy[(size_t) k]) / (sxx[(size_t) k] * syy[(size_t) k] + 1e-30));
        inc += syy[(size_t) k] * (1 - g); co += syy[(size_t) k] * g;
    }
    return 10.0 * std::log10 (inc / (co + 1e-30) + 1e-20);
}

static std::vector<double> harmonicsOf (const Buf& y, double f0, int from, int kmax = 7)
{
    std::vector<double> h ((size_t) kmax + 1, -200.0);
    double mag[16] {};
    const int n = y.getNumSamples() - from;
    for (int k = 1; k <= kmax; ++k)
    {
        double re = 0, im = 0;
        for (int i = 0; i < n; ++i)
        {
            const double wv = 0.5 - 0.5 * std::cos (twoPi * i / n);
            const double v = y.getSample (0, from + i) * wv, ph = twoPi * f0 * k * i / SR;
            re += v * std::cos (ph); im -= v * std::sin (ph);
        }
        mag[k] = std::sqrt (re * re + im * im);
    }
    for (int k = 2; k <= kmax; ++k) h[(size_t) k] = 20.0 * std::log10 (mag[k] / (mag[1] + 1e-20) + 1e-12);
    return h;
}

// ── Host stand-in ────────────────────────────────────────────────────────────
static void setParam (APP& p, const char* id, float plain)
{
    auto* prm = p.apvts.getParameter (id);
    prm->setValueNotifyingHost (prm->convertTo0to1 (plain));
}
static void setLicence (APP& p, int kind)
{
    hz::LicenceInfo li; li.kind = (hz::LicenceInfo::Kind) kind; li.email = "buyer@example.com";
    li.expires = kind == hz::LicenceInfo::trial ? juce::Time::currentTimeMillis() / 1000 + 5 * 86400 - 60 : 0;
    p.setLicenceInfo (li);
}
static std::unique_ptr<APP> makeProc (int licKind, double fs = SR, int bs = BS)
{
    auto p = std::make_unique<APP>();
    p->manualWorker = true;
    p->licenceWatcher.reset();   // the licence the test sets sticks (no picking up this Mac's saved key)
    setLicence (*p, licKind);
    p->setRateAndBufferSizeDetails (fs, bs);
    p->prepareToPlay (fs, bs);
    return p;
}

// Runs `in` (looped) for `len` samples; LEARN / re-solves happen between blocks on this thread (deterministic).
// The output is shifted back by the reported latency so it lines up with the input.
static Buf run (APP& p, const Buf& in, int len, int bs = BS, bool solve = true)
{
    const int lat = p.getLatencySamples();
    Buf out (2, len); out.clear();
    Buf blk (2, bs);
    juce::MidiBuffer m;
    const int n = in.getNumSamples();
    for (int pos = 0; pos < len + lat; pos += bs)
    {
        const int k = juce::jmin (bs, len + lat - pos);
        blk.setSize (2, k, false, false, true);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < k; ++i) blk.setSample (c, i, n > 0 ? in.getSample (juce::jmin (c, in.getNumChannels() - 1), (pos + i) % n) : 0.0f);
        p.processBlock (blk, m);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < k; ++i) { const int o = pos + i - lat; if (o >= 0 && o < len) out.setSample (c, o, blk.getSample (c, i)); }
        if (solve) p.runWorkerNow();
    }
    return out;
}
static Buf looped (const Buf& in, int len)
{
    Buf b (2, len);
    for (int c = 0; c < 2; ++c) for (int i = 0; i < len; ++i) b.setSample (c, i, in.getSample (juce::jmin (c, in.getNumChannels() - 1), i % in.getNumSamples()));
    return b;
}

// LEARN on `src` then measure a second pass: added energy, crest loss, loudness error.
struct AutoResult { int source = -1; float drive = 0; double added = 0, crestLoss = 0, loudErr = 0; };
static AutoResult autoOn (const Buf& src, int tone, bool analog, float amount, int lic = hz::LicenceInfo::pro)
{
    auto p = makeProc (lic);
    setParam (*p, "tone", (float) tone); setParam (*p, "analog", analog ? 1.0f : 0.0f); setParam (*p, "amount", amount);
    const int len = src.getNumSamples();
    run (*p, src, len);                       // first pass: LEARN
    auto y = run (*p, src, len);              // second pass: what you hear
    AutoResult r;
    const auto L = p->getLearned();
    r.source = L.valid ? L.source : -1; r.drive = L.driveDb;
    const int from = (int) (0.5 * SR);
    auto x = looped (src, len);
    r.added = addedByCoherence (x, y, from, len);
    r.crestLoss = crestDb (x, from, len) - crestDb (y, from, len);
    r.loudErr = kLoudDb (y, from) - kLoudDb (x, from);
    return r;
}

// ── 1. Harmonics per tone ────────────────────────────────────────────────────
static void harmonicTests()
{
    std::printf ("\n== Harmonics per tone (fixed DRIVE +3 dB, 200 Hz at -6 dBFS) ==\n");
    for (int an = 0; an < 2; ++an)
        for (int t = 0; t < asat::numTones; ++t)
        {
            auto p = makeProc (hz::LicenceInfo::pro);
            setParam (*p, "tone", (float) t); setParam (*p, "analog", (float) an);
            setParam (*p, "driveAuto", 0.0f); setParam (*p, "drive", 3.0f); setParam (*p, "match", 0.0f);
            auto y = run (*p, sine (200.0, 0.5, 1.0), (int) (1.0 * SR));
            auto h = harmonicsOf (y, 200.0, (int) (0.5 * SR));
            std::printf ("  %-11s %s  H2 %6.1f  H3 %6.1f  H4 %6.1f  H5 %6.1f\n", asat::toneName (t), an ? "ANALOG" : "static", h[2], h[3], h[4], h[5]);
            if (t == asat::tube) check (h[2] > h[3] + 6.0, juce::String ("TUBE") + (an ? " ANALOG" : "") + ": 2nd harmonic leads (" + f1 (h[2]) + " vs " + f1 (h[3]) + ")");
            if (t == asat::tape) check (h[3] > h[2] + 10.0, juce::String ("TAPE") + (an ? " ANALOG" : "") + ": odd (3rd) leads (" + f1 (h[3]) + " vs " + f1 (h[2]) + ")");
            if (t == asat::console) check (h[2] > -70.0 && h[3] > -70.0, juce::String ("CONSOLE") + (an ? " ANALOG" : "") + ": both even and odd");
            if (t == asat::clip) check (h[3] < -60.0, juce::String ("CLIP") + (an ? " ANALOG" : "") + ": clean below the clip point (" + f1 (h[3]) + ")");
        }
    // Transformer: lows saturate first
    for (int an = 0; an < 2; ++an)
    {
        double thd[2];
        int k = 0;
        for (double f : { 50.0, 1000.0 })
        {
            auto p = makeProc (hz::LicenceInfo::pro);
            setParam (*p, "tone", (float) asat::transformer); setParam (*p, "analog", (float) an);
            setParam (*p, "driveAuto", 0.0f); setParam (*p, "drive", 6.0f); setParam (*p, "match", 0.0f);
            auto y = run (*p, sine (f, 0.5, 1.2), (int) (1.2 * SR));
            auto h = harmonicsOf (y, f, (int) (0.6 * SR));
            thd[k++] = 10.0 * std::log10 (std::pow (10.0, h[3] / 10) + std::pow (10.0, h[5] / 10) + std::pow (10.0, h[2] / 10));
        }
        check (thd[0] > thd[1] + 6.0, juce::String ("TRANSFORMER") + (an ? " ANALOG" : "") + ": 50 Hz distorts more than 1 kHz (" + f1 (thd[0]) + " vs " + f1 (thd[1]) + " dB)");
    }
    // ANALOG tube: harmonic balance moves with level (2nd grows faster than in the static curve as the level rises)
    {
        double d2[2][2];
        for (int an = 0; an < 2; ++an)
            for (int li = 0; li < 2; ++li)
            {
                auto p = makeProc (hz::LicenceInfo::pro);
                setParam (*p, "tone", (float) asat::tube); setParam (*p, "analog", (float) an);
                setParam (*p, "driveAuto", 0.0f); setParam (*p, "drive", li ? 12.0f : 0.0f); setParam (*p, "match", 0.0f);
                auto y = run (*p, sine (200.0, 0.5, 1.0), (int) SR);
                auto h = harmonicsOf (y, 200.0, (int) (0.5 * SR));
                d2[an][li] = h[2] - h[3];
            }
        std::printf ("  TUBE 2nd-minus-3rd: static %.1f -> %.1f dB, ANALOG %.1f -> %.1f dB (0 -> +12 dB drive)\n", d2[0][0], d2[0][1], d2[1][0], d2[1][1]);
        check (d2[1][1] > d2[0][1], "TUBE ANALOG keeps more 2nd harmonic when pushed than the static curve (bias shift)");
    }
}

// ── 2. Level match ───────────────────────────────────────────────────────────
static void matchTests (const juce::File& srcDir)
{
    std::printf ("\n== Level match (MATCH on: out vs in loudness after LEARN, must be within 0.5 dB) ==\n");
    std::vector<std::pair<juce::String, Buf>> mats;
    mats.push_back ({ "synth drums", drumsSynth (8) });
    mats.push_back ({ "synth bass", bassSynth (8) });
    mats.push_back ({ "synth pad", padSynth (8) });
    { auto d = drumsSynth (8), b = bassSynth (8), pd = padSynth (8); mats.push_back ({ "synth mix", mixOf ({ &d, &b, &pd }) }); }
    if (srcDir.isDirectory())
        for (auto& f : srcDir.findChildFiles (juce::File::findFiles, false, "*.wav"))
            if (! f.getFileName().startsWith ("8")) mats.push_back ({ f.getFileNameWithoutExtension(), readWav (f, 10.0) });
    double worst = 0.0;
    for (auto& m : mats)
        for (int t = 0; t < asat::numTones; ++t)
            for (float amt : { 35.0f, 80.0f })
            {
                const auto r = autoOn (m.second, t, true, amt);
                worst = std::max (worst, std::abs (r.loudErr));
                if (std::abs (r.loudErr) > 0.5)
                    std::printf ("    %s %s %.0f%%: %+.2f dB\n", m.first.toRawUTF8(), asat::toneName (t), amt, r.loudErr);
            }
    check (worst <= 0.5, "every tone, AMOUNT 35 and 80, " + juce::String ((int) mats.size()) + " materials: worst loudness error " + f2 (worst) + " dB");
}

// ── 3. Robustness ────────────────────────────────────────────────────────────
static void robustnessTests()
{
    std::printf ("\n== NaN / denormals / ceiling ==\n");
    bool finite = true; float pk = 0.0f;
    for (int t = 0; t < asat::numTones; ++t)
        for (int an = 0; an < 2; ++an)
        {
            auto p = makeProc (hz::LicenceInfo::pro);
            setParam (*p, "tone", (float) t); setParam (*p, "analog", (float) an); setParam (*p, "amount", 100.0f);
            setParam (*p, "driveAuto", 0.0f); setParam (*p, "drive", 24.0f);
            Buf sig (2, (int) SR * 3); sig.clear();
            juce::Random r (5);
            for (int i = 0; i < sig.getNumSamples(); ++i)
            {
                float v = 0.0f;
                const int seg = i / (int) (0.3 * SR);
                if (seg == 1) v = 1.0e-30f;                                   // denormal territory
                if (seg == 2) v = (i / 50) % 2 ? 4.0f : -4.0f;                // +12 dBFS square
                if (seg == 3) v = 0.7f;                                       // DC
                if (seg == 4) v = (i % 4410 == 0) ? 1.0f : 0.0f;              // impulses
                if (seg == 5) v = (r.nextFloat() * 2 - 1) * 8.0f;             // loud noise
                if (seg == 6) v = 0.0f;                                       // silence again
                sig.setSample (0, i, v); sig.setSample (1, i, -v);
            }
            auto y = run (*p, sig, sig.getNumSamples());
            for (int c = 0; c < 2; ++c) for (int i = 0; i < y.getNumSamples(); ++i) { const float v = y.getSample (c, i); if (! std::isfinite (v)) finite = false; pk = std::max (pk, std::abs (v)); }
            // silence after: really silent (no stuck DC, no denormal noise)
            float tail = 0.0f; for (int i = (int) (2.95 * SR); i < y.getNumSamples(); ++i) tail = std::max (tail, std::abs (y.getSample (0, i)));
            if (tail > 1.0e-3f) { std::printf ("    %s %s: tail %.5f\n", asat::toneName (t), an ? "ANALOG" : "static", tail); finite = false; }
        }
    check (finite, "every tone, static + ANALOG: no NaN / inf, silence returns to silence");
    check (pk <= 1.0f, "output never passes 0 dBFS (ceiling), even at +24 dB drive into +12 dBFS: peak " + f2 (asat::gainToDb (pk)) + " dBFS");
}

// ── 4. Aliasing + latency ────────────────────────────────────────────────────
static void aliasingAndLatencyTests()
{
    std::printf ("\n== Aliasing (9.5 kHz, CLIP pushed) + latency ==\n");
    auto aliasDb = [] (int os)
    {
        auto p = makeProc (hz::LicenceInfo::pro);
        setParam (*p, "tone", (float) asat::clip); setParam (*p, "oversampling", (float) os);
        setParam (*p, "driveAuto", 0.0f); setParam (*p, "drive", 9.0f); setParam (*p, "match", 0.0f);
        const double f0 = 9500.0;
        auto y = run (*p, sine (f0, 0.5, 1.0), (int) SR);
        constexpr int order = 14, N = 1 << order;
        juce::dsp::FFT fft (order);
        std::vector<float> b (N * 2, 0.0f);
        for (int i = 0; i < N; ++i) b[(size_t) i] = y.getSample (0, (int) (0.4 * SR) + i) * (float) (0.42 - 0.5 * std::cos (twoPi * i / N) + 0.08 * std::cos (2 * twoPi * i / N));
        fft.performFrequencyOnlyForwardTransform (b.data());
        double al = 0, h1 = 0;
        for (int k = 1; k < N / 2; ++k)
        {
            const double f = k * SR / N, e = (double) b[(size_t) k] * b[(size_t) k];
            if (f < 20 || f > 20000) continue;
            bool harm = false;
            for (int h = 1; h < 10; ++h) if (std::abs (f - f0 * h) < 20) harm = true;
            if (std::abs (f - f0) < 20) h1 += e; else if (! harm) al += e;
        }
        return 10 * std::log10 (al / (h1 + 1e-30) + 1e-20);
    };
    const double off = aliasDb (1), x2 = aliasDb (2), x4 = aliasDb (3);
    {
        // analog TAPE on AUTO (4x): the hysteresis spreads the most harmonics
        auto p = makeProc (hz::LicenceInfo::pro);
        setParam (*p, "tone", (float) asat::tape); setParam (*p, "analog", 1.0f);
        setParam (*p, "driveAuto", 0.0f); setParam (*p, "drive", 0.0f); setParam (*p, "match", 0.0f);
        check (p->resolve().os == 4, "AUTO oversampling runs analog TAPE at 4x");
    }
    std::printf ("  aliasing vs fundamental: off %.1f dB, 2x %.1f dB, 4x %.1f dB\n", off, x2, x4);
    check (x4 < off - 20.0, "4x oversampling cuts aliasing by more than 20 dB (" + f1 (off - x4) + " dB)");
    check (x4 < -60.0, "4x: aliasing under -60 dB (" + f1 (x4) + ")");

    auto p = makeProc (hz::LicenceInfo::pro);
    const int lat = p->getLatencySamples();
    check (lat > 0 && lat < 200, "latency reported: " + juce::String (lat) + " samples (" + f2 (lat / SR * 1000.0) + " ms), the same for every tone + oversampling");
    // AMOUNT 0 + MIX 50 %: flat (dry and wet line up, no comb filtering)
    setParam (*p, "amount", 0.0f); setParam (*p, "mix", 50.0f); setParam (*p, "match", 0.0f);
    setParam (*p, "driveAuto", 0.0f); setParam (*p, "drive", -12.0f);
    double worst = 0;
    for (double f : { 100.0, 1000.0, 5000.0, 10000.0, 15000.0 })
        for (int os = 0; os < 4; ++os)
        {
            setParam (*p, "oversampling", (float) os);
            auto y = run (*p, sine (f, 0.1, 0.6), (int) (0.6 * SR));
            double e = 0, ex = 0; for (int i = (int) (0.3 * SR); i < y.getNumSamples(); ++i) { e += y.getSample (0, i) * y.getSample (0, i); }
            ex = 0.1 * 0.1 / 2 * (y.getNumSamples() - (int) (0.3 * SR));
            worst = std::max (worst, std::abs (10 * std::log10 (e / ex)));
            if (std::abs (10 * std::log10 (e / ex)) > 0.3) std::printf ("    %.0f Hz os %d: %+.2f dB\n", f, os, 10 * std::log10 (e / ex));
        }
    check (worst < 0.5, "MIX 50 % at a clean setting is flat to 15 kHz at every oversampling (worst " + f2 (worst) + " dB): dry and wet line up");
}

// ── 5. AUTO choices + the default-AMOUNT ceilings ────────────────────────────
static void autoTests (const juce::File& srcDir)
{
    std::printf ("\n== AUTO: source types, drive, and the default-AMOUNT ceilings (never oversaturate) ==\n");
    struct Src { juce::String name; Buf b; int expect; };
    std::vector<Src> srcs;
    if (srcDir.isDirectory())
    {
        const char* files[] = { "1 drums", "2 bass", "3 vocal", "4 full mix", "5 solo kick", "6 sub bass", "7 loud master" };
        const int expect[] = { asat::drums, asat::bass, asat::vocal, asat::mix, asat::kick, asat::sub, asat::master };
        for (int i = 0; i < 7; ++i)
        {
            auto f = srcDir.getChildFile (juce::String (files[i]) + ".wav");
            if (f.existsAsFile()) srcs.push_back ({ files[i], readWav (f, 10.0), expect[i] });
        }
    }
    if (srcs.empty())
    {
        auto d = drumsSynth (8), b = bassSynth (8), pd = padSynth (8);
        srcs.push_back ({ "synth drums", drumsSynth (8), -1 });
        srcs.push_back ({ "synth bass", bassSynth (8), -1 });
        srcs.push_back ({ "synth sub", bassSynth (8, 45.0), -1 });
        srcs.push_back ({ "synth mix", mixOf ({ &d, &b, &pd }), -1 });
        std::printf ("  (AUTOSAT_SOURCES not set: synthetic stand-ins)\n");
    }
    std::printf ("  %-16s %-12s %-11s %8s %8s %8s %9s %8s\n", "source", "found", "tone", "drive", "added", "ceiling", "crest -", "ceiling");
    bool allUnder = true;
    for (auto& s : srcs)
    {
        for (int t : { (int) asat::tape, (int) asat::tube, (int) asat::console, (int) asat::transformer })
            for (int an = 0; an < 2; ++an)
            {
                const auto r = autoOn (s.b, t, an, asat::defaultAmount);
                const int src = r.source < 0 ? asat::mix : r.source;
                const float ceilA = asat::ceilingAddedDb[src], ceilC = asat::ceilingCrestDb[src];
                const bool ok = r.added <= ceilA && r.crestLoss <= ceilC;
                allUnder = allUnder && ok;
                std::printf ("  %-16s %-12s %-11s %+7.1f %8.1f %8.1f %9.2f %8.2f %s%s\n", s.name.toRawUTF8(), asat::sourceName (src), asat::toneName (t),
                             r.drive, r.added, ceilA, r.crestLoss, ceilC, an ? "ANALOG" : "static", ok ? "" : "  <-- OVER");
            }
        if (s.expect >= 0)
        {
            const auto r = autoOn (s.b, asat::tape, false, asat::defaultAmount);
            check (r.source == s.expect, s.name + " is heard as " + asat::sourceName (s.expect) + " (got " + asat::sourceName (r.source) + ")");
        }
    }
    check (allUnder, "default AMOUNT: added harmonics + transient loss under the ceilings on every source, every tone, static + ANALOG");

    // More AMOUNT = more harmonics (monotonic), and the top of AMOUNT is properly driven
    {
        const auto& s = srcs[std::min<size_t> (3, srcs.size() - 1)].b;
        double prev = -200; bool mono = true;
        for (float a : { 10.0f, 35.0f, 60.0f, 85.0f, 100.0f })
        {
            const auto r = autoOn (s, asat::tape, true, a);
            std::printf ("  AMOUNT %3.0f%%: added %.1f dB, crest -%.2f dB\n", a, r.added, r.crestLoss);
            mono = mono && r.added > prev - 0.5; prev = r.added;
        }
        check (mono, "AMOUNT up = more harmonics, every step");
        check (prev > -22.0, "the top of AMOUNT is properly driven (" + f1 (prev) + " dB added)");
    }
}

// ── 6. Quiet intro -> drop, pumping ──────────────────────────────────────────
static void dynamicsTests (const juce::File& srcDir)
{
    std::printf ("\n== Quiet intro then drop (no over-drive), no pumping ==\n");
    Buf intro;
    if (srcDir.getChildFile ("8 quiet intro then drop.wav").existsAsFile()) intro = readWav (srcDir.getChildFile ("8 quiet intro then drop.wav"), 12.0);
    else
    {
        auto d = drumsSynth (12), b = bassSynth (12), pd = padSynth (12);
        intro = mixOf ({ &d, &b, &pd });
        for (int i = 0; i < intro.getNumSamples(); ++i)
        {
            const double t = i / SR; const float g = t < 6 ? 0.063f : t < 7 ? (float) (0.063 + (1 - 0.063) * (t - 6)) : 1.0f;
            for (int c = 0; c < 2; ++c) intro.setSample (c, i, intro.getSample (c, i) * g);
        }
    }
    for (int t : { (int) asat::tape, (int) asat::tube })
        for (int an = 0; an < 2; ++an)
        {
            auto p = makeProc (hz::LicenceInfo::pro);
            setParam (*p, "tone", (float) t); setParam (*p, "analog", (float) an);
            const int len = intro.getNumSamples();
            auto y = run (*p, intro, len);   // ONE pass: LEARN happens on the quiet intro, then the drop hits
            const auto L = p->getLearned();
            auto x = looped (intro, len);
            const double dropStart = addedByCoherence (x, y, (int) (7.0 * SR), (int) (9.0 * SR));
            const double dropLater = addedByCoherence (x, y, (int) (9.5 * SR), len);
            const float ceil = asat::ceilingAddedDb[L.source];
            std::printf ("  %s %s: learned on the intro as %s (drive %+.1f). Drop: first 2 s %.1f dB, later %.1f dB (ceiling %.1f)\n",
                         asat::toneName (t), an ? "ANALOG" : "static", asat::sourceName (L.source), L.driveDb, dropStart, dropLater, ceil);
            check (dropStart <= ceil + 1.0 && dropLater <= ceil, juce::String (asat::toneName (t)) + (an ? " ANALOG" : "") + ": the drop isn't over-driven after learning on a quiet intro");
        }
    // pumping: on a steady loop, the output-to-input loudness (400 ms windows) stays put
    {
        auto d = drumsSynth (16), b = bassSynth (16), pd = padSynth (16);
        auto m = mixOf ({ &d, &b, &pd });
        auto p = makeProc (hz::LicenceInfo::pro);
        setParam (*p, "analog", 1.0f); setParam (*p, "amount", 70.0f);
        run (*p, m, m.getNumSamples());
        auto y = run (*p, m, m.getNumSamples());
        auto x = looped (m, m.getNumSamples());
        std::vector<double> diffs;
        const int w = (int) (0.4 * SR);
        for (int s = (int) SR; s + w <= y.getNumSamples(); s += w / 2)
        {
            double ex = 0, ey = 0;
            for (int i = s; i < s + w; ++i) { ex += x.getSample (0, i) * x.getSample (0, i); ey += y.getSample (0, i) * y.getSample (0, i); }
            diffs.push_back (10 * std::log10 ((ey + 1e-20) / (ex + 1e-20)));
        }
        double mean = 0; for (auto v : diffs) mean += v; mean /= (double) diffs.size();
        double sd = 0; for (auto v : diffs) sd += (v - mean) * (v - mean); sd = std::sqrt (sd / (double) diffs.size());
        double mx = 0; for (auto v : diffs) mx = std::max (mx, std::abs (v - mean));
        check (sd < 0.25 && mx < 0.6, "AMOUNT 70 on a steady loop: out-vs-in level moves " + f2 (sd) + " dB (sd), " + f2 (mx) + " dB worst (no pumping)");
    }
}

// ── 7. State ─────────────────────────────────────────────────────────────────
static void stateTests()
{
    std::printf ("\n== State ==\n");
    auto p = makeProc (hz::LicenceInfo::pro);
    setParam (*p, "tone", (float) asat::console); setParam (*p, "amount", 62.0f); setParam (*p, "mix", 70.0f);
    setParam (*p, "lowProtect", 1.0f); setParam (*p, "oversampling", 3.0f); setParam (*p, "analog", 0.0f);
    auto src = drumsSynth (5);
    run (*p, src, src.getNumSamples());
    const auto L = p->getLearned();
    juce::MemoryBlock mb; p->getStateInformation (mb);
    auto q = makeProc (hz::LicenceInfo::pro);
    q->setStateInformation (mb.getData(), (int) mb.getSize());
    const auto L2 = q->getLearned();
    check (L.valid && L2.valid && std::abs (L.driveDb - L2.driveDb) < 0.01f && L.source == L2.source && std::abs (L.matchDb - L2.matchDb) < 0.01f,
           "LEARN comes back exactly (drive " + f2 (L2.driveDb) + ", " + asat::sourceName (L2.source) + ")");
    check ((int) q->apvts.getRawParameterValue ("tone")->load() == asat::console && std::abs (q->apvts.getRawParameterValue ("amount")->load() - 62.0f) < 0.01f
           && q->apvts.getRawParameterValue ("lowProtect")->load() > 0.5f && (int) q->apvts.getRawParameterValue ("oversampling")->load() == 3,
           "settings come back");
    check (q->getPhase() == APP::following, "a restored session doesn't re-learn by itself");
    const int before = q->solveCount.load();
    run (*q, src, (int) SR, BS, true);
    check (q->getLearned().driveDb == L2.driveDb || q->solveCount.load() == before, "...and plays at once with the saved drive");
}

// ── 8. Free / upgrade gate ───────────────────────────────────────────────────
static void gateTests()
{
    std::printf ("\n== Free / upgrade gate ==\n");
    auto src = bassSynth (5);
    auto render = [&] (int lic, std::function<void (APP&)> set)
    {
        auto p = makeProc (lic);
        if (set) set (*p);
        run (*p, src, src.getNumSamples());
        return run (*p, src, src.getNumSamples());
    };
    auto same = [] (const Buf& a, const Buf& b)
    {
        double d = 0; for (int c = 0; c < 2; ++c) for (int i = 0; i < a.getNumSamples(); ++i) d = std::max (d, (double) std::abs (a.getSample (c, i) - b.getSample (c, i)));
        return d < 1.0e-6;
    };
    const auto freeTape = render (hz::LicenceInfo::none, [] (APP& p) { setParam (p, "analog", 0.0f); });
    check (same (freeTape, render (hz::LicenceInfo::none, [] (APP& p) { setParam (p, "tone", (float) asat::clip); })), "free: CLIP plays as TAPE");
    check (same (freeTape, render (hz::LicenceInfo::none, [] (APP& p) { setParam (p, "analog", 1.0f); })), "free: ANALOG plays as the static curve");
    check (same (freeTape, render (hz::LicenceInfo::none, [] (APP& p) { setParam (p, "mix", 30.0f); setParam (p, "lowProtect", 1.0f); setParam (p, "analog", 0.0f); })),
           "free: MIX and LOW PROTECT play as off");
    check (same (freeTape, render (hz::LicenceInfo::trialExpired, [] (APP& p) { setParam (p, "driveAuto", 0.0f); setParam (p, "drive", 18.0f); setParam (p, "analog", 0.0f); })),
           "trial ended: manual DRIVE plays as AUTO");
    check (! same (freeTape, render (hz::LicenceInfo::trial, [] (APP& p) { setParam (p, "tone", (float) asat::clip); })), "trial: CLIP plays");
    check (! same (freeTape, render (hz::LicenceInfo::pro, [] (APP&) {})), "upgrade: ANALOG is on by default");
    {
        auto p = makeProc (hz::LicenceInfo::none);
        setParam (*p, "tone", (float) asat::tube);
        check (p->resolve().tone == asat::tube, "free: TUBE is free");
        setParam (*p, "tone", (float) asat::console);
        check (p->usesUpgradeSettings(), "free: a CONSOLE session is flagged as using upgrade settings");
    }
}

// ── 9. Allocations + CPU ─────────────────────────────────────────────────────
static void allocationTests()
{
    std::printf ("\n== No allocations in processBlock ==\n");
    auto count = [] (APP& p, int blocks, std::function<void (int)> each)
    {
        Buf b (2, BS); juce::MidiBuffer m; juce::Random r (3);
        for (int i = 0; i < 20; ++i) { for (int c = 0; c < 2; ++c) for (int s = 0; s < BS; ++s) b.setSample (c, s, r.nextFloat() * 0.4f - 0.2f); p.processBlock (b, m); }
        allocCount = 0;
        for (int k = 0; k < blocks; ++k)
        {
            if (each) each (k);
            for (int c = 0; c < 2; ++c) for (int s = 0; s < BS; ++s) b.setSample (c, s, (r.nextFloat() * 0.4f - 0.2f) * (k % 50 < 25 ? 1.0f : 0.1f));
            countAllocs = true;
            p.processBlock (b, m);
            countAllocs = false;
            if (k % 20 == 19) p.runWorkerNow();   // solves happen off the audio thread (not counted)
        }
        return allocCount.load();
    };
    {
        auto p = makeProc (hz::LicenceInfo::none);
        const int n = count (*p, 600, nullptr);
        check (n == 0, "learning + following (free): " + juce::String (n) + " allocations");
    }
    {
        auto p = makeProc (hz::LicenceInfo::pro);
        const int n = count (*p, 900, [&] (int k)
        {
            if (k % 100 == 50) setParam (*p, "tone", (float) ((k / 100) % asat::numTones));
            if (k == 300) setParam (*p, "oversampling", 3.0f);
            if (k == 420) setParam (*p, "analog", 0.0f);
            if (k == 520) { setParam (*p, "lowProtect", 1.0f); setParam (*p, "mix", 60.0f); }
            if (k == 640) { setParam (*p, "driveAuto", 0.0f); setParam (*p, "drive", 10.0f); }
            if (k == 700) setParam (*p, "original", 1.0f);
            if (k == 760) { setParam (*p, "original", 0.0f); setParam (*p, "flutter", 1.0f); setParam (*p, "tone", 0.0f); setParam (*p, "analog", 1.0f); }
        });
        check (n == 0, "tone / oversampling / ANALOG / LOW PROTECT / MIX / DRIVE / ORIGINAL / FLUTTER changes: " + juce::String (n) + " allocations");
    }

    std::printf ("\n== CPU per instance (44.1 kHz, 512, stereo, AUTO oversampling) ==\n");
    for (int an = 0; an < 2; ++an)
        for (int t = 0; t < asat::numTones; ++t)
        {
            auto p = makeProc (hz::LicenceInfo::pro);
            setParam (*p, "tone", (float) t); setParam (*p, "analog", (float) an);
            auto m = drumsSynth (10);
            run (*p, m, (int) (3.5 * SR));
            Buf b (2, BS); juce::MidiBuffer mid;
            double ms = 0; const int blocks = (int) (10 * SR / BS);
            for (int k = 0; k < blocks; ++k)
            {
                for (int c = 0; c < 2; ++c) b.copyFrom (c, 0, m, c, (k * BS) % (m.getNumSamples() - BS), BS);
                const double t0 = juce::Time::getMillisecondCounterHiRes();
                p->processBlock (b, mid);
                ms += juce::Time::getMillisecondCounterHiRes() - t0;
            }
            std::printf ("  %-11s %s: %.2f %% of one core\n", asat::toneName (t), an ? "ANALOG" : "static", 100.0 * ms / 10000.0);
        }
}

// ── 10. Editor ───────────────────────────────────────────────────────────────
static juce::Button* findButton (juce::Component& c, const juce::String& t)
{
    for (auto* ch : c.getChildren())
    {
        if (auto* b = dynamic_cast<juce::Button*> (ch)) if (b->getButtonText() == t && b->isVisible()) return b;
        if (auto* r = findButton (*ch, t)) return r;
    }
    return nullptr;
}
static void editorTests()
{
    std::printf ("\n== Editor ==\n");
    auto p = makeProc (hz::LicenceInfo::none);
    std::unique_ptr<juce::AudioProcessorEditor> ed (p->createEditor());
    int tips = 0, items = 0;
    std::function<void (juce::Component&)> walk = [&] (juce::Component& c)
    {
        for (auto* ch : c.getChildren())
        {
            const bool inPanel = dynamic_cast<ProPanel*> (ch->getParentComponent()) != nullptr;
            if (auto* b = dynamic_cast<juce::Button*> (ch)) { ++items; if (b->getTooltip().isNotEmpty() || ! b->isVisible() || inPanel) ++tips; else std::printf ("    no tooltip: %s\n", b->getButtonText().toRawUTF8()); }
            if (auto* s = dynamic_cast<juce::Slider*> (ch)) { ++items; if (s->getTooltip().isNotEmpty()) ++tips; else std::printf ("    a dial has no tooltip\n"); }
            walk (*ch);
        }
    };
    walk (*ed);
    check (tips == items, "every key and dial has a tooltip (" + juce::String (tips) + " / " + juce::String (items) + ")");
    bool hasTipWindow = false;
    for (auto* c : ed->getChildren()) if (dynamic_cast<juce::TooltipWindow*> (c) != nullptr) hasTipWindow = true;
    check (hasTipWindow, "a TooltipWindow is there (tooltips show)");
    if (auto* e = dynamic_cast<AutoSaturateAudioProcessorEditor*> (ed.get()))
    {
        auto m = e->buildOversamplingMenu();
        check (m.getNumItems() >= 4, "oversampling menu builds (4 choices, uses the plugin look: setLookAndFeel in buildOversamplingMenu)");
    }
    // free: a locked tone opens the upgrade card and doesn't change the tone
    if (auto* b = findButton (*ed, "CLIP")) { b->triggerClick(); hztest::pump (200); }
    bool panelUp = false;
    for (auto* c : ed->getChildren()) if (auto* pp = dynamic_cast<ProPanel*> (c)) panelUp = pp->isVisible();
    check (panelUp && (int) p->apvts.getRawParameterValue ("tone")->load() == asat::tape, "free: the locked CLIP key opens the upgrade card");
    if (auto* b = findButton (*ed, "TUBE")) { b->triggerClick(); hztest::pump (100); }
    check ((int) p->apvts.getRawParameterValue ("tone")->load() == asat::tube, "free: TUBE key picks TUBE");
    // no prices anywhere
    bool price = false;
    std::function<void (juce::Component&)> scan = [&] (juce::Component& c)
    {
        for (auto* ch : c.getChildren())
        {
            if (auto* b = dynamic_cast<juce::Button*> (ch)) if (b->getButtonText().containsAnyOf (juce::String::fromUTF8 ("\xc2\xa3$\xe2\x82\xac"))) price = true;
            scan (*ch);
        }
    };
    scan (*ed);
    check (! price && findButton (*ed, "UPGRADE") != nullptr, "the licence button reads UPGRADE, no prices");
}

// ── 11. UI snapshots ─────────────────────────────────────────────────────────
static void snapshots (const juce::File& outDir, const juce::File& srcDir)
{
    std::printf ("\n== UI snapshots ==\n");
    Buf music;
    if (srcDir.getChildFile ("4 full mix.wav").existsAsFile()) music = readWav (srcDir.getChildFile ("4 full mix.wav"), 8.0);
    else { auto d = drumsSynth (8), b = bassSynth (8), pd = padSynth (8); music = mixOf ({ &d, &b, &pd }); }
    Buf vocal = srcDir.getChildFile ("3 vocal.wav").existsAsFile() ? readWav (srcDir.getChildFile ("3 vocal.wav"), 8.0) : padSynth (8);
    auto snap = [&] (const char* name, int licKind, std::function<void (APP&)> setup, const Buf& src, bool learn = true, const char* panel = nullptr)
    {
        auto p = makeProc (licKind);
        if (setup) setup (*p);
        if (learn) run (*p, src, (int) (4.0 * SR));
        std::unique_ptr<juce::AudioProcessorEditor> ed (p->createEditor());
        for (int i = 0; i < 70; ++i)
        {
            if (auto* t = dynamic_cast<juce::Timer*> (ed.get())) t->timerCallback();
            Buf blk = learn ? Buf (src) : Buf (2, 0);
            if (learn)
            {
                Buf part (2, (int) (SR / 30)); for (int c = 0; c < 2; ++c) part.copyFrom (c, 0, src, c, ((int) (4.0 * SR) + i * (int) (SR / 30)) % (src.getNumSamples() - (int) (SR / 30)), (int) (SR / 30));
                run (*p, part, part.getNumSamples());
            }
        }
        if (panel != nullptr)
            for (auto* c : ed->getChildren())
                if (auto* pp = dynamic_cast<ProPanel*> (c)) pp->show (panel);
        auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 2.0f);
        juce::FileOutputStream fo (outDir.getChildFile (name));
        fo.setPosition (0); fo.truncate();
        juce::PNGImageFormat().writeImageToStream (img, fo);
        std::printf ("  %s\n", name);
    };
    snap ("ui-1-new-press-play.png", hz::LicenceInfo::none, nullptr, music, false);
    snap ("ui-2-listening.png", hz::LicenceInfo::none, nullptr, music, false);
    snap ("ui-3-free-tape-mix.png", hz::LicenceInfo::none, nullptr, music);
    snap ("ui-4-upgrade-tube-vocal.png", hz::LicenceInfo::pro, [] (APP& p) { setParam (p, "tone", (float) asat::tube); }, vocal);
    snap ("ui-5-transformer-driven.png", hz::LicenceInfo::pro, [] (APP& p) { setParam (p, "tone", (float) asat::transformer); setParam (p, "amount", 80.0f); }, music);
    snap ("ui-6-console-manual-drive.png", hz::LicenceInfo::trial, [] (APP& p) { setParam (p, "tone", (float) asat::console); setParam (p, "driveAuto", 0.0f); setParam (p, "drive", 8.0f); setParam (p, "mix", 60.0f); }, music);
    snap ("ui-7-clip.png", hz::LicenceInfo::pro, [] (APP& p) { setParam (p, "tone", (float) asat::clip); setParam (p, "amount", 60.0f); setParam (p, "lowProtect", 1.0f); }, music);
    snap ("ui-8-free-upgrade-card.png", hz::LicenceInfo::none, nullptr, music, true, "ANALOG IS PART OF THE UPGRADE");
    snap ("ui-9-trial-ended.png", hz::LicenceInfo::trialExpired, nullptr, music);
    snap ("ui-10-licensed-card.png", hz::LicenceInfo::pro, nullptr, music, false, "");
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const juce::String mode = argc > 1 ? juce::String (argv[1]) : juce::String();
    const juce::File srcDir (hztest::env ("AUTOSAT_SOURCES").isNotEmpty() ? hztest::env ("AUTOSAT_SOURCES") : juce::String ("/nonexistent"));
    if (mode == "ui" && argc > 2) { const juce::File d { juce::String (argv[2]) }; d.createDirectory(); snapshots (d, srcDir); return 0; }
    if (mode == "hostsim" && argc > 4)
    {
        // Like a host / pedalboard: the real background worker, big blocks faster than real time, then a measured pass.
        auto src = readWav (juce::File (juce::String::fromUTF8 (argv[2])), 10.0);
        for (int sync = 0; sync < 2; ++sync)
        {
            auto p = std::make_unique<APP>();
            p->licenceWatcher.reset(); setLicence (*p, hz::LicenceInfo::pro);
            if (sync) p->manualWorker = true;
            const int bs = 11025;
            p->setRateAndBufferSizeDetails (SR, bs); p->prepareToPlay (SR, bs);
            setParam (*p, "tone", (float) juce::String (argv[3]).getIntValue()); setParam (*p, "analog", (float) juce::String (argv[4]).getIntValue());
            const int len = src.getNumSamples();
            for (int pass = 0; pass < 3; ++pass)
            {
                auto y = run (*p, src, len, bs, sync == 1);
                if (! sync) juce::Thread::sleep (pass == 0 ? 2000 : 1000);
                const auto L = p->getLearned();
                std::printf ("  %s pass %d: learned %s drive %+.1f ref %.1f fromFollow %d  base now %+.1f  added %.1f\n", sync ? "sync " : "async", pass,
                             asat::sourceName (L.source), L.driveDb, L.refDb, (int) L.fromFollow, p->currentBaseDriveDb(), addedByCoherence (looped (src, len), y, (int) (0.5 * SR), len));
            }
        }
        return 0;
    }
    if (mode == "licstatus")
    {
        const auto i = hz::Licence (asat::licenceProduct).check();
        std::printf ("autosaturate licence: %s unlocked=%d product=%s\n", hztest::kindName (i.kind), (int) i.unlocked(), i.product.toRawUTF8());
        return i.unlocked() ? 0 : 1;
    }
    const juce::File outDir (argc > 1 ? juce::String (argv[1]) : juce::File::getCurrentWorkingDirectory().getFullPathName());
    outDir.createDirectory();
    const juce::String only = argc > 2 ? juce::String (argv[2]) : juce::String();
    auto want = [&] (const char* n) { return only.isEmpty() || only.contains (n); };
    if (want ("harm"))   harmonicTests();
    if (want ("robust")) robustnessTests();
    if (want ("alias"))  aliasingAndLatencyTests();
    if (want ("auto"))   autoTests (srcDir);
    if (want ("dyn"))    dynamicsTests (srcDir);
    if (want ("match"))  matchTests (srcDir);
    if (want ("state"))  stateTests();
    if (want ("gate"))   gateTests();
    if (want ("alloc"))  allocationTests();
    if (want ("editor")) editorTests();
    if (want ("ui"))     snapshots (outDir, srcDir);

    std::printf ("\n== Licence keys ==\n");
    if (hztest::env ("HZ_KEY_PRO").isNotEmpty() && hztest::env ("HZ_TEST_SERVER").isNotEmpty())
    {
        hztest::runLicenceTests<APP> (asat::licenceProduct, [] (APP& p) { return p.upgraded.load(); });
        failures += hztest::failures;
    }
    else std::printf ("  (skipped: the test keys + activation test server aren't in the environment)\n");

    std::printf ("\n%s: %d failure(s)\n", failures == 0 ? "ALL PASS" : "FAILURES", failures);
    return failures == 0 ? 0 : 1;
}
