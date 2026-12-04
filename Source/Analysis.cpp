#include "Analysis.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <numeric>

namespace asat
{
// ── Learned <-> session ───────────────────────────────────────────────────────
juce::ValueTree Learned::toTree() const
{
    juce::ValueTree t ("Learned");
    t.setProperty ("valid", valid, nullptr);
    t.setProperty ("source", source, nullptr);
    t.setProperty ("refDb", refDb, nullptr);
    t.setProperty ("driveDb", driveDb, nullptr);
    t.setProperty ("matchDb", matchDb, nullptr);
    t.setProperty ("addedDb", addedDb, nullptr);
    t.setProperty ("crestLossDb", crestLossDb, nullptr);
    t.setProperty ("targetDb", targetDb, nullptr);
    juce::String h;
    for (int i = 2; i < 8; ++i) h << juce::String (harmonics[i], 2) << (i < 7 ? "," : "");
    t.setProperty ("harmonics", h, nullptr);
    t.setProperty ("f", juce::String (f.peakDb, 2) + "," + juce::String (f.rmsDb, 2) + "," + juce::String (f.crestDb, 2) + ","
                         + juce::String (f.lowFrac, 4) + "," + juce::String (f.centroidHz, 1) + "," + juce::String (f.onsetsPerSec, 2) + ","
                         + juce::String (f.width, 3) + "," + juce::String (f.loudDb, 2), nullptr);
    return t;
}

Learned Learned::fromTree (const juce::ValueTree& t)
{
    Learned l;
    if (! t.isValid()) return l;
    l.valid       = (bool) t.getProperty ("valid", false);
    l.source      = juce::jlimit (0, numSources - 1, (int) t.getProperty ("source", (int) mix));
    l.refDb       = juce::jlimit (-80.0f, 6.0f, (float) t.getProperty ("refDb", -12.0f));
    l.driveDb     = juce::jlimit (-30.0f, 36.0f, (float) t.getProperty ("driveDb", 0.0f));
    l.matchDb     = juce::jlimit (-24.0f, 24.0f, (float) t.getProperty ("matchDb", 0.0f));
    l.addedDb     = (float) t.getProperty ("addedDb", -100.0f);
    l.crestLossDb = (float) t.getProperty ("crestLossDb", 0.0f);
    l.targetDb    = (float) t.getProperty ("targetDb", -40.0f);
    auto h = juce::StringArray::fromTokens (t.getProperty ("harmonics").toString(), ",", "");
    for (int i = 0; i < 6 && i < h.size(); ++i) l.harmonics[i + 2] = h[i].getFloatValue();
    auto f = juce::StringArray::fromTokens (t.getProperty ("f").toString(), ",", "");
    if (f.size() == 8)
    {
        l.f.peakDb = f[0].getFloatValue(); l.f.rmsDb = f[1].getFloatValue(); l.f.crestDb = f[2].getFloatValue();
        l.f.lowFrac = f[3].getFloatValue(); l.f.centroidHz = f[4].getFloatValue(); l.f.onsetsPerSec = f[5].getFloatValue();
        l.f.width = f[6].getFloatValue(); l.f.loudDb = f[7].getFloatValue();
    }
    return l;
}

// ── Helpers ───────────────────────────────────────────────────────────────────
static std::vector<float> mid (const std::vector<float>& x, int ch)
{
    const size_t n = x.size() / (size_t) std::max (1, ch);
    std::vector<float> m (n);
    for (size_t i = 0; i < n; ++i)
    {
        float s = 0.0f;
        for (int c = 0; c < ch; ++c) s += x[i * (size_t) ch + (size_t) c];
        m[i] = s / (float) ch;
    }
    return m;
}

// Approximate K-weighting (BS.1770 pre-filter + RLB high-pass), as biquads.
static double kWeightedDb (const std::vector<float>& x, double fs, size_t from = 0)
{
    auto hs = Biquad::highShelf (fs, 1681.0, 4.0, 0.71);
    auto hp = Biquad::highPass (fs, 38.0, 0.5);
    double s = 0.0; size_t n = 0;
    for (size_t i = 0; i < x.size(); ++i)
    {
        const float y = hp.process (hs.process (x[i]));
        if (i >= from) { s += (double) y * y; ++n; }
    }
    return 10.0 * std::log10 (s / (double) std::max<size_t> (1, n) + 1.0e-20);
}

static float crestOf (const std::vector<float>& x, size_t from)
{
    double s = 0.0; float pk = 0.0f;
    for (size_t i = from; i < x.size(); ++i) { s += (double) x[i] * x[i]; pk = std::max (pk, std::abs (x[i])); }
    const double rms = std::sqrt (s / (double) std::max<size_t> (1, x.size() - from));
    return 20.0f * std::log10 ((pk + 1.0e-9f) / (float) (rms + 1.0e-12));
}

// Share of the energy above `aboveHz` that is percussive: harmonic / percussive split by median filters on the
// spectrogram (held notes are smooth across time, hits are smooth across frequency). Ported from AutoFind 1.1.1.
// Above 150 Hz on purpose: a kick's long low body reads as "held" and hides that a full drum loop is all hits.
static float hitShareAbove (const std::vector<float>& x, double rate, double aboveHz = 150.0)
{
    const int order = 10, N = 1 << order, hop = N / 2, bins = N / 2;
    const int frames = (int) x.size() / hop - 3;
    if (frames < 20) return 0.0f;
    const int F = std::min (frames, (int) (20.0 * rate / hop));
    juce::dsp::FFT fft (order);
    std::vector<float> win ((size_t) N), buf ((size_t) N * 2);
    for (int i = 0; i < N; ++i) win[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2.0 * kPi * i / N));
    const int b0 = std::max (1, (int) std::ceil (aboveHz * N / rate)), b1 = std::min (bins - 1, (int) (16000.0 * N / rate));
    std::vector<float> S ((size_t) F * bins);
    for (int f = 0; f < F; ++f)
    {
        std::fill (buf.begin(), buf.end(), 0.0f);
        for (int i = 0; i < N && f * hop + i < (int) x.size(); ++i) buf[(size_t) i] = x[(size_t) (f * hop + i)] * win[(size_t) i];
        fft.performFrequencyOnlyForwardTransform (buf.data(), true);
        std::copy (buf.begin(), buf.begin() + bins, S.begin() + (size_t) f * bins);
    }
    const int kh = 8, kp = 8;
    float tmp[17];
    double pE = 0, tE = 0;
    for (int f = 0; f < F; ++f)
        for (int b = b0; b <= b1; ++b)
        {
            int n = 0;
            for (int d = -kh; d <= kh; ++d) tmp[n++] = S[(size_t) std::clamp (f + d, 0, F - 1) * bins + (size_t) b];
            std::nth_element (tmp, tmp + n / 2, tmp + n);
            const double H = tmp[n / 2];
            n = 0;
            for (int d = -kp; d <= kp; ++d) tmp[n++] = S[(size_t) f * bins + (size_t) std::clamp (b + d, 1, bins - 1)];
            std::nth_element (tmp, tmp + n / 2, tmp + n);
            const double P = tmp[n / 2];
            const double X = S[(size_t) f * bins + (size_t) b], e = X * X;
            tE += e;
            if (H * H + P * P > 0) pE += e * (P * P) / (H * H + P * P);
        }
    return tE > 0 ? (float) (pE / tE) : 0.0f;
}

// ── Features ──────────────────────────────────────────────────────────────────
SourceFeatures measureFeatures (const std::vector<float>& x, int ch, double fs)
{
    SourceFeatures f;
    const auto m = mid (x, ch);
    const size_t n = m.size();
    if (n < 1024) return f;

    // peak + active RMS (50 ms blocks within 40 dB of the loudest)
    const size_t blk = (size_t) (0.05 * fs);
    std::vector<double> bms;
    float pk = 0.0f;
    for (size_t i = 0; i < n; ++i)
        for (int c = 0; c < ch; ++c) pk = std::max (pk, std::abs (x[i * (size_t) ch + (size_t) c]));
    for (size_t s = 0; s + blk <= n; s += blk)
    {
        double e = 0.0; for (size_t i = s; i < s + blk; ++i) e += (double) m[i] * m[i];
        bms.push_back (e / (double) blk);
    }
    const double mx = bms.empty() ? 0.0 : *std::max_element (bms.begin(), bms.end());
    double act = 0.0; int na = 0;
    for (auto e : bms) if (e > mx * 1.0e-4) { act += e; ++na; }
    const double rms = std::sqrt (act / std::max (1, na));
    {
        const size_t b10 = (size_t) (0.01 * fs);
        std::vector<float> lv;
        for (size_t s = 0; s + b10 <= n; s += b10)
        {
            double e = 0.0; for (size_t i = s; i < s + b10; ++i) e += (double) m[i] * m[i];
            const double r = std::sqrt (e / (double) b10);
            if (r > dbToGain (silenceDb)) lv.push_back (gainToDb ((float) r));
        }
        if (lv.size() > 10)
        {
            std::sort (lv.begin(), lv.end());
            f.envDepthDb = lv[(size_t) (lv.size() * 0.9)] - lv[(size_t) (lv.size() * 0.1)];
        }
    }
    f.peakDb = gainToDb (pk);
    f.rmsDb = gainToDb ((float) rms);
    // crest on the mid signal (peak of the mid vs its active RMS)
    float pkm = 0.0f; for (auto v : m) pkm = std::max (pkm, std::abs (v));
    f.crestDb = gainToDb (pkm) - f.rmsDb;

    // low fraction (< 150 Hz, LR4), width
    {
        auto a = Biquad::lowPass (fs, 150.0), b = a;
        double lo = 0.0, all = 0.0;
        for (size_t i = 0; i < n; ++i) { const float l = b.process (a.process (m[i])); lo += (double) l * l; all += (double) m[i] * m[i]; }
        f.lowFrac = (float) (lo / (all + 1.0e-20));
        auto h1 = Biquad::highPass (fs, 3000.0), h2 = h1;
        double hi = 0.0;
        for (size_t i = 0; i < n; ++i) { const float v = h2.process (h1.process (m[i])); hi += (double) v * v; }
        f.hiFrac = (float) (hi / (all + 1.0e-20));
        if (ch > 1)
        {
            double ss = 0.0, mm = 0.0;
            for (size_t i = 0; i < n; ++i)
            {
                const float L = x[i * (size_t) ch], R = x[i * (size_t) ch + 1];
                mm += 0.25 * (L + R) * (L + R); ss += 0.25 * (L - R) * (L - R);
            }
            f.width = (float) (ss / (mm + ss + 1.0e-20));
        }
    }
    // centroid + onsets (2048 FFT, hop 512)
    {
        constexpr int order = 11, N = 1 << order, hop = 512;
        juce::dsp::FFT fft (order);
        std::vector<float> buf ((size_t) N * 2), prev ((size_t) N / 2 + 1, 0.0f), win ((size_t) N);
        for (int i = 0; i < N; ++i) win[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * (float) kPi * i / N);
        double cNum = 0.0, cDen = 0.0;
        std::vector<float> flux;
        for (size_t s = 0; s + (size_t) N <= n; s += hop)
        {
            std::fill (buf.begin(), buf.end(), 0.0f);
            for (int i = 0; i < N; ++i) buf[(size_t) i] = m[s + (size_t) i] * win[(size_t) i];
            fft.performFrequencyOnlyForwardTransform (buf.data());
            double fl = 0.0;
            for (int k = 1; k <= N / 2; ++k)
            {
                const float mag = buf[(size_t) k];
                const double fr = k * fs / N;
                cNum += fr * mag * mag; cDen += (double) mag * mag;
                const float lm = std::log1p (mag * 100.0f);
                fl += std::max (0.0f, lm - prev[(size_t) k]);
                prev[(size_t) k] = lm;
            }
            flux.push_back ((float) fl);
        }
        f.centroidHz = (float) (cNum / (cDen + 1.0e-20));
        // onsets: flux peaks above a moving median
        int onsets = 0;
        const int W = 8;
        for (size_t i = 1; i + 1 < flux.size(); ++i)
        {
            std::vector<float> w;
            for (int k = -W; k <= W; ++k) { const long j = (long) i + k; if (j >= 0 && j < (long) flux.size()) w.push_back (flux[(size_t) j]); }
            std::nth_element (w.begin(), w.begin() + (long) w.size() / 2, w.end());
            const float med = w[w.size() / 2];
            if (flux[i] > flux[i - 1] && flux[i] >= flux[i + 1] && flux[i] > med * 1.8f + 1.0f) ++onsets;
        }
        f.onsetsPerSec = (float) (onsets / (n / fs));
    }
    f.loudDb = (float) kWeightedDb (m, fs);
    f.hitShareAbove = hitShareAbove (m, fs);
    return f;
}

int classify (const SourceFeatures& f, int engine)
{
    const bool broadband = f.hiFrac > 0.004f && f.lowFrac > 0.08f;   // lows and highs together: a mix
    // Full drum loops (1.1.1): a kick's low body put them under BASS / MIX / LOUD MASTER. Above 150 Hz a drum loop is
    // nearly all hits, and its level drops between them (mixes and masters stay under ~15 dB of depth).
    // Tuned on 150 Splice drum loops 45 -> 116 (the rest are mostly kick-only loops -> KICK / SUB, and builds),
    // House Drums Vol 1 8/12 -> 12/12; 35 cuts of Sam's own tracks, bass, vocal and synth loops: 1 more call (a reese bass).
    if (engine >= 2 && f.hitShareAbove >= 0.55f && f.envDepthDb >= 20.0f && f.onsetsPerSec >= 1.5f && f.hiFrac > 0.004f)            return drums;
    if (engine >= 2 && f.lowFrac < 0.2f && f.hitShareAbove >= 0.65f && f.envDepthDb >= 20.0f && f.onsetsPerSec >= 2.0f)             return drums;   // snare / clap builds
    if (broadband && f.crestDb < 10.5f && f.loudDb > -12.0f)                               return master;
    if (broadband && f.lowFrac < 0.85f && f.envDepthDb < 30.0f)                            return mix;
    if (f.lowFrac > 0.40f && f.envDepthDb >= 12.0f && f.onsetsPerSec <= 4.5f && f.hiFrac < 0.004f) return kick;   // hits with gaps, a few a second
    if (f.lowFrac > 0.60f && f.centroidHz < 125.0f && f.hiFrac < 0.002f)                   return sub;
    if (f.lowFrac > 0.40f)                                                                  return bass;
    if (f.crestDb > 12.0f && f.onsetsPerSec >= 2.5f && f.hiFrac > 0.05f)                    return drums;
    if (f.lowFrac < 0.10f && f.centroidHz > 500.0f && f.centroidHz < 3500.0f && f.hiFrac < 0.15f) return vocal;
    if (broadband)                                                                          return mix;
    return instrument;
}

// ── Rendering + measuring ─────────────────────────────────────────────────────
std::vector<float> renderWet (const std::vector<float>& mono, double fs, const Engine::Settings& s)
{
    Engine e;
    constexpr int bs = 1024;
    e.prepare (fs, bs, 1);
    const int lat = e.latency();
    const size_t n = mono.size();
    std::vector<float> out (n, 0.0f);
    std::vector<float> blk ((size_t) bs);
    float* p[1] = { blk.data() };
    for (size_t pos = 0; pos < n + (size_t) lat; pos += bs)
    {
        const int k = (int) std::min<size_t> (bs, n + (size_t) lat - pos);
        for (int i = 0; i < k; ++i) blk[(size_t) i] = pos + (size_t) i < n ? mono[pos + (size_t) i] : 0.0f;
        e.process (p, k, s);
        for (int i = 0; i < k; ++i)
        {
            const long o = (long) (pos + (size_t) i) - lat;
            if (o >= 0 && o < (long) n) out[(size_t) o] = blk[(size_t) i];
        }
    }
    return out;
}

// crestLoss is judged against what went in (`dry`), so a tone EQ that thickens the lows counts too: what you hear.
static float addedFrom (const std::vector<float>& y, const std::vector<float>& lin, size_t from, float* crestLoss, const std::vector<float>* dry = nullptr)
{
    // what the circuit added beyond a plain level change: take the best-fitting gain of the clean signal out first
    double yl = 0.0, ll = 0.0;
    for (size_t i = from; i < y.size(); ++i) { yl += (double) y[i] * lin[i]; ll += (double) lin[i] * lin[i]; }
    const double g = ll > 0.0 ? yl / ll : 1.0;
    double r = 0.0, l = 0.0;
    for (size_t i = from; i < y.size(); ++i) { const double d = (double) y[i] - g * lin[i]; r += d * d; l += g * g * lin[i] * lin[i]; }
    if (crestLoss != nullptr) *crestLoss = crestOf (dry != nullptr ? *dry : lin, from) - crestOf (y, from);
    return (float) (10.0 * std::log10 ((r + 1.0e-24) / (l + 1.0e-20)));
}

float addedEnergyDb (const std::vector<float>& mono, double fs, Engine::Settings s, float* crestLoss)
{
    s.drift = s.noise = s.flutter = false; s.tolerance = false;
    const auto y = renderWet (mono, fs, s);
    auto sl = s; sl.probeScale = 1.0e-3f;
    const auto lin = renderWet (mono, fs, sl);
    return addedFrom (y, lin, (size_t) (0.05 * fs), crestLoss);
}

// Peak envelope the engine follows (same attack / release), 90th percentile of the active part.
// Engine 2 follows the section's level (120 ms attack), so its reference is measured the same way.
static float referenceLevel (const std::vector<float>& x, int ch, double fs, int engine)
{
    const float atk = (float) std::exp (-1.0 / ((engine >= 2 ? 0.12 : 0.001) * fs)), rel = (float) std::exp (-1.0 / (1.5 * fs));
    const size_t n = x.size() / (size_t) ch;
    float env = 0.0f;
    std::vector<float> v;
    const size_t hop = (size_t) (0.01 * fs);
    for (size_t i = 0; i < n; ++i)
    {
        float a = 0.0f;
        for (int c = 0; c < ch; ++c) a = std::max (a, std::abs (x[i * (size_t) ch + (size_t) c]));
        env = a > env ? a + atk * (env - a) : a + rel * (env - a);
        if (i % hop == 0 && env > dbToGain (silenceDb)) v.push_back (gainToDb (env));
    }
    if (v.empty()) return -30.0f;
    std::sort (v.begin(), v.end());
    return v[(size_t) ((v.size() - 1) * 0.9)];
}

// Harmonics of a steady tone at the reference level through the chosen settings (for the display).
static void probeHarmonics (double fs, const Engine::Settings& s, int source, float refDb, float* h)
{
    const double f0 = (source == bass || source == sub || source == kick) ? 110.0 : 220.0;
    const size_t n = (size_t) (0.3 * fs), skip = (size_t) (0.15 * fs);
    std::vector<float> x (n);
    const float a = dbToGain (refDb);
    for (size_t i = 0; i < n; ++i) x[i] = a * (float) std::sin (2 * kPi * f0 * (double) i / fs);
    auto ss = s; ss.drift = ss.noise = ss.flutter = false; ss.tolerance = false;
    const auto y = renderWet (x, fs, ss);
    double mag[9] {};
    for (int k = 1; k <= 8; ++k)
    {
        double re = 0, im = 0;
        for (size_t i = skip; i < n; ++i) { const double ph = 2 * kPi * f0 * k * (double) i / fs; re += y[i] * std::sin (ph); im += y[i] * std::cos (ph); }
        mag[k] = std::sqrt (re * re + im * im);
    }
    for (int k = 0; k < 8; ++k) h[k] = 0.0f;
    for (int k = 2; k <= 7; ++k) h[k] = (float) (20.0 * std::log10 (mag[k] / (mag[1] + 1.0e-20) + 1.0e-9));
}

Learned solve (const std::vector<float>& x, int ch, double fs, const SolveRequest& r, const Learned* known, const std::atomic<bool>* cancel)
{
    Learned L;
    if (known != nullptr) { L.f = known->f; L.source = known->source; }
    else { L.f = measureFeatures (x, ch, fs); L.source = classify (L.f, r.engine); }
    if (L.f.peakDb < silenceDb) return L;

    // the loudest 3 s
    auto m = mid (x, ch);
    const size_t want = (size_t) (learnSeconds * fs);   // the whole LEARN capture (crest is judged on all of it)
    size_t from = 0;
    if (m.size() > want)
    {
        double best = -1.0; const size_t hop = (size_t) (0.25 * fs);
        for (size_t s = 0; s + want <= m.size(); s += hop)
        {
            double e = 0.0; for (size_t i = s; i < s + want; i += 4) e += (double) m[i] * m[i];
            if (e > best) { best = e; from = s; }
        }
        m = std::vector<float> (m.begin() + (long) from, m.begin() + (long) (from + want));
    }
    L.refDb = referenceLevel (x, ch, fs, r.engine);

    auto tgt = targetFor (L.source, r.amount, r.engine);
    if (r.amount > 0.005f) tgt.addedDb += (r.engine >= 2 ? toneTargetOffsetDb2 : toneTargetOffsetDb)[juce::jlimit (0, numTones - 1, r.tone)];
    // 1.1.1: full drum loops now read as DRUMS (they used to land on MIX / BASS, 3-5 dB gentler). On a drum loop the kick
    // carries most of the energy, so an overall target lets the hats and snare get gritty: HG-2's default sits at -38 dB
    // on the same loop. Engine 2 aims 3 dB lower on drums.
    if (r.engine >= 2 && L.source == drums) tgt.addedDb -= 3.0f;
    L.targetDb = tgt.addedDb;
    Engine::Settings s;
    s.tone = r.tone; s.analog = r.analog; s.lowProtect = r.lowProtect; s.os = r.os;
    s.follow = ! r.manualDrive; s.followRefDb = L.refDb;
    s.eqDepth = eqDepthFor (r.amount, r.engine);
    s.drift = s.noise = s.flutter = false; s.tolerance = false;
    s.engine = r.engine; s.highEnd = r.highEnd; s.amount = r.amount;
    // 1.1.1 (engine 2): TAPE's drive is solved on the static curve, then ANALOG runs at that drive. The hysteresis
    // loop breathes with the level, which the added-energy measure counts as distortion, so with ANALOG on AUTO
    // stopped ~7 dB early (Sam's TAPE 67 %: drive +0.2 dB, WHAT IT ADDS empty, "HG-2 is fatter").
    const bool solveStatic = r.engine >= 2 && r.tone == tape && r.analog && L.source != sub;   // a sub stays clean (its rule)
    if (solveStatic) s.analog = false;

    const size_t settle = (size_t) (0.05 * fs);
    auto sl = s; sl.probeScale = 1.0e-3f;
    const auto lin = renderWet (m, fs, sl);
    auto measure = [&] (float d, float* crest) { s.driveDb = d; return addedFrom (renderWet (m, fs, s), lin, settle, crest, &m); };

    float drive;
    if (r.manualDrive) drive = r.manualDb;
    else if (r.amount < 0.005f) drive = -30.0f;
    else
    {
        float lo = -30.0f, hi = 36.0f;
        int iters = 10;
        if (r.guessDb < 100.0f)
        {
            // a previous answer: check a +-6 dB bracket around it first (7 steps instead of 10)
            const float a0 = juce::jlimit (-30.0f, 36.0f, r.guessDb - 6.0f), b0 = juce::jlimit (-30.0f, 36.0f, r.guessDb + 6.0f);
            if (measure (a0, nullptr) <= tgt.addedDb && measure (b0, nullptr) > tgt.addedDb) { lo = a0; hi = b0; iters = 6; }
        }
        for (int it = 0; it < iters; ++it)
        {
            if (cancel != nullptr && cancel->load()) return {};
            const float midD = 0.5f * (lo + hi);
            if (measure (midD, nullptr) > tgt.addedDb) hi = midD; else lo = midD;
        }
        drive = lo;
        float cl = 0.0f; measure (drive, &cl);
        if (cl > tgt.crestDb)
        {
            float a = -30.0f, b = drive;
            for (int it = 0; it < 8; ++it)
            {
                if (cancel != nullptr && cancel->load()) return {};
                const float midD = 0.5f * (a + b);
                float c2 = 0.0f; measure (midD, &c2);
                if (c2 > tgt.crestDb) b = midD; else a = midD;
            }
            drive = a;
        }
    }
    float cl = 0.0f;
    s.driveDb = drive;
    if (solveStatic) s.analog = true;   // report what you actually hear
    const auto y = renderWet (m, fs, s);
    L.addedDb = addedFrom (y, lin, settle, &cl, &m);
    L.crestLossDb = cl;
    L.driveDb = drive;
    L.matchDb = juce::jlimit (-24.0f, 24.0f, (float) (kWeightedDb (m, fs, settle) - kWeightedDb (y, fs, settle)));
    probeHarmonics (fs, s, L.source, juce::jmax (L.refDb, L.f.peakDb - 1.0f), L.harmonics);   // the bars show the loudest moments
    L.valid = true;
    return L;
}
} // namespace asat
