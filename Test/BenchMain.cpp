#include <cstdlib>
// AutoSaturate DSP bench (fast iteration on the models + the LEARN solver; not shipped).
//   AutoSaturateBench learn <wav>...          source type, chosen drive, added energy, crest loss, match, per tone
//   AutoSaturateBench harm                    harmonics per tone vs level (sine 100 Hz / 1 kHz), static + analog
//   AutoSaturateBench cpu                     engine CPU per tone, per oversampling
#include <juce_audio_formats/juce_audio_formats.h>
#include "../Source/Analysis.h"
#include <cstdio>
#include <complex>

using namespace asat;

static std::vector<float> readInterleaved (const juce::File& f, double& fs)
{
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    if (r == nullptr) return {};
    fs = r->sampleRate;
    juce::AudioBuffer<float> b (2, (int) r->lengthInSamples);
    r->read (&b, 0, b.getNumSamples(), 0, true, true);
    std::vector<float> x ((size_t) b.getNumSamples() * 2);
    for (int i = 0; i < b.getNumSamples(); ++i) { x[(size_t) i * 2] = b.getSample (0, i); x[(size_t) i * 2 + 1] = b.getSample (1, i); }
    return x;
}

static int cohOrder = 13;
static double coherenceAdded (const std::vector<float>& x, const std::vector<float>& y, size_t from)
{
    const int order = cohOrder, N = 1 << order, hop = N / 4;
    juce::dsp::FFT fft (order);
    std::vector<float> w (N), bx (N * 2), by (N * 2);
    for (int i = 0; i < N; ++i) w[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * (float) kPi * i / N);
    std::vector<std::complex<double>> sxy ((size_t) N / 2 + 1); std::vector<double> sxx ((size_t) N / 2 + 1), syy ((size_t) N / 2 + 1);
    for (size_t s = from; s + N <= x.size(); s += hop)
    {
        std::fill (bx.begin(), bx.end(), 0.0f); std::fill (by.begin(), by.end(), 0.0f);
        for (int i = 0; i < N; ++i) { bx[(size_t) i] = x[s + (size_t) i] * w[(size_t) i]; by[(size_t) i] = y[s + (size_t) i] * w[(size_t) i]; }
        fft.performRealOnlyForwardTransform (bx.data()); fft.performRealOnlyForwardTransform (by.data());
        for (int k = 0; k <= N / 2; ++k)
        {
            const std::complex<double> X (bx[(size_t) k * 2], bx[(size_t) k * 2 + 1]), Y (by[(size_t) k * 2], by[(size_t) k * 2 + 1]);
            sxy[(size_t) k] += std::conj (X) * Y; sxx[(size_t) k] += std::norm (X); syy[(size_t) k] += std::norm (Y);
        }
    }
    double inc = 0, co = 0;
    for (int k = (int) (20.0 * N / 44100); k <= (int) (20000.0 * N / 44100); ++k)
    {
        const double g = std::min (1.0, std::norm (sxy[(size_t) k]) / (sxx[(size_t) k] * syy[(size_t) k] + 1e-30));
        inc += syy[(size_t) k] * (1 - g); co += syy[(size_t) k] * g;
    }
    return 10 * std::log10 (inc / (co + 1e-30) + 1e-20);
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const juce::String mode = argc > 1 ? juce::String (argv[1]) : "harm";
    if (mode == "tubeh")   // engine 2 TUBE harmonics H2..H9 of 200 Hz at -18/-9/-3 dBFS, drive 0 and +6; env S1 S2 IMB AMT
    {
        if (auto* v = std::getenv ("S1"))  tubeStage1Scale = (float) std::atof (v);
        if (auto* v = std::getenv ("S2"))  tubeStage2Mul = std::atof (v);
        if (auto* v = std::getenv ("IMB")) Pentode::imb = std::atof (v);
        const float amt = std::getenv ("AMT") ? (float) std::atof (std::getenv ("AMT")) : 0.35f;
        const double fs = 44100; const int n = (int) fs;
        for (float drv : { 0.0f, 6.0f })
            for (float lvl : { -18.0f, -9.0f, -3.0f })
            {
                Engine e; e.prepare (fs, 1024, 1);
                Engine::Settings s; s.tone = tube; s.engine = 2; s.follow = false; s.driveDb = drv; s.os = 4; s.eqDepth = 0; s.amount = amt;
                s.analog = false; s.drift = s.noise = false; s.tolerance = false;
                std::vector<float> x ((size_t) n);
                for (int i = 0; i < n; ++i) x[(size_t) i] = dbToGain (lvl) * (float) std::sin (2 * kPi * 200.0 * i / fs);
                for (int p = 0; p < n; p += 1024) { float* io[1] = { x.data() + p }; e.process (io, std::min (1024, n - p), s); }
                const int N = 16384; juce::dsp::FFT fft (14); std::vector<float> b ((size_t) N * 2, 0.0f);
                for (int i = 0; i < N; ++i) b[(size_t) i] = x[(size_t) (n - N + i)] * (0.5f - 0.5f * std::cos (2.0f * (float) kPi * i / N));
                fft.performFrequencyOnlyForwardTransform (b.data());
                auto H = [&] (int h) { const int k = (int) std::lround (h * 200.0 * N / fs); float m = 0; for (int d = -3; d <= 3; ++d) m = std::max (m, b[(size_t) (k + d)]); return m; };
                std::printf ("drive %+2.0f  %4.0f dBFS:", drv, lvl);
                double hi = 0; for (int h = 2; h <= 15; ++h) { const double r = H (h) / H (1); if (h <= 9) std::printf (" %5.0f", 20 * std::log10 (r + 1e-12)); if (h >= 5) hi += r * r; }
                std::printf ("  | H5+ %5.1f\n", 10 * std::log10 (hi + 1e-20));
            }
        return 0;
    }
    if (mode == "classify")   // one line per file: source + features (no solve). Files from argv, or "@list.txt"
    {
        juce::StringArray files;
        for (int a = 2; a < argc; ++a)
        {
            const juce::String s = juce::String::fromUTF8 (argv[a]);
            if (s.startsWith ("@")) files.addLines (juce::File (s.substring (1)).loadFileAsString());
            else files.add (s);
        }
        files.removeEmptyStrings();
        for (auto& path : files)
        {
            double fs = 44100; auto x = readInterleaved (juce::File (path), fs);
            if (x.empty()) continue;
            size_t start = 0; while (start * 2 < x.size() && std::abs (x[start * 2]) < 0.003f) ++start;
            std::vector<float> cap (x.begin() + (long) start * 2, x.begin() + (long) std::min (x.size(), (start + (size_t) (learnSeconds * fs)) * 2));
            if (cap.size() < 2000) continue;
            auto f = measureFeatures (cap, 2, fs);
            std::printf ("%-11s crest %5.1f low %.2f hi %.4f depth %4.0f cen %5.0f ons %4.1f perc %.2f | %s\n", sourceName (classify (f)), f.crestDb, f.lowFrac, f.hiFrac,
                         f.envDepthDb, f.centroidHz, f.onsetsPerSec, f.hitShareAbove, juce::File (path).getFileName().toRawUTF8());
        }
        return 0;
    }
    if (mode == "learn")
    {
        for (int a = 2; a < argc; ++a)
        {
            double fs = 44100; auto x = readInterleaved (juce::File (juce::String::fromUTF8 (argv[a])), fs);
            // first 3 s of non-silence = what LEARN hears
            size_t start = 0; while (start * 2 < x.size() && std::abs (x[start * 2]) < 0.003f) ++start;
            std::vector<float> cap (x.begin() + (long) start * 2, x.begin() + (long) std::min (x.size(), (start + (size_t) (learnSeconds * fs)) * 2));
            auto f = measureFeatures (cap, 2, fs);
            const int src = classify (f);
            std::printf ("\n%s\n  %s  crest %.1f  low %.2f  hi %.4f  depth %.0f  centroid %.0f  onsets %.1f/s  width %.2f  loud %.1f  peak %.1f\n",
                         juce::File (argv[a]).getFileName().toRawUTF8(), sourceName (src), f.crestDb, f.lowFrac, f.hiFrac, f.envDepthDb, f.centroidHz, f.onsetsPerSec, f.width, f.loudDb, f.peakDb);
            for (int an = 0; an < 2; ++an)
                for (int t = 0; t < numTones; ++t)
                {
                    SolveRequest r; r.tone = t; r.analog = an; r.amount = (std::getenv ("AMT") ? (float) std::atof (std::getenv ("AMT")) : defaultAmount) / 100.0f; r.os = autoOversampling (t, fs, an);   // env AMT = AMOUNT %
                    const double t0 = juce::Time::getMillisecondCounterHiRes();
                    auto L = solve (cap, 2, fs, r);
                    const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
                    std::printf ("  %-11s %s drive %+5.1f dB  ref %5.1f  added %5.1f (target %5.1f)  crest %+.2f  match %+4.1f  H2 %4.0f H3 %4.0f  [%4.0f ms]\n",
                                 toneName (t), an ? "ANALOG" : "static", L.driveDb, L.refDb, L.addedDb, L.targetDb, L.crestLossDb, L.matchDb, L.harmonics[2], L.harmonics[3], ms);
                }
        }
        return 0;
    }
    if (mode == "cmp")
    {
        if (auto* o = std::getenv ("COH_ORDER")) cohOrder = std::atoi (o);
        for (int a = 2; a < argc; ++a)
        {
            double fs = 44100; auto x = readInterleaved (juce::File (juce::String::fromUTF8 (argv[a])), fs);
            std::vector<float> cap (x.begin(), x.begin() + (long) std::min (x.size(), (size_t) (learnSeconds * fs) * 2));
            std::vector<float> mono (x.size() / 2); for (size_t i = 0; i < mono.size(); ++i) mono[i] = 0.5f * (x[i * 2] + x[i * 2 + 1]);
            std::vector<float> capMono (mono.begin(), mono.begin() + (long) (cap.size() / 2));
            std::printf ("%s\n", juce::File (argv[a]).getFileName().toRawUTF8());
            for (int t : { (int) tape, (int) tube, (int) console })
            {
                SolveRequest r; r.tone = t; r.amount = defaultAmount / 100.0f; r.os = autoOversampling (t, fs);
                auto L = solve (cap, 2, fs, r);
                Engine::Settings s; s.tone = t; s.os = r.os; s.driveDb = L.driveDb; s.followRefDb = L.refDb; s.eqDepth = 1; s.drift = s.noise = false; s.tolerance = false;
                auto sl = s; sl.probeScale = 1.0e-3f;
                for (int which = 0; which < 2; ++which)
                {
                    const auto& in = which ? mono : capMono;
                    auto y = renderWet (in, fs, s), lin = renderWet (in, fs, sl);
                    double rr = 0, ll = 0; for (size_t i = 2205; i < y.size(); ++i) { rr += (y[i] - lin[i]) * (y[i] - lin[i]); ll += lin[i] * lin[i]; }
                    auto s0 = sl; s0.eqDepth = 0; auto lin0 = renderWet (in, fs, s0);
                    auto s1 = sl; s1.follow = false; auto linNoFollow = renderWet (in, fs, s1);
                    std::printf ("  %-8s %s: solver says %.1f | eps %.1f  coherence(x,y) %.1f  coherence(lin,y) %.1f  coh(x,lin) %.1f  coh(x,lin no EQ) %.1f  coh(x,lin no follow) %.1f\n", toneName (t), which ? "whole file " : "LEARN audio",
                                 L.addedDb, 10 * std::log10 (rr / ll), coherenceAdded (in, y, 2205), coherenceAdded (lin, y, 2205), coherenceAdded (in, lin, 2205), coherenceAdded (in, lin0, 2205), coherenceAdded (in, linNoFollow, 2205));
                }
            }
        }
        return 0;
    }
    if (mode == "flat")
    {
        { juce::dsp::Oversampling<float> o2 (2, 1, juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, true), o4 (2);
          o4.addOversamplingStage (juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, 0.05f, -90.0f, 0.06f, -75.0f);
          o4.addOversamplingStage (juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, 0.25f, -90.0f, 0.25f, -80.0f);
          o2.initProcessing (512); o4.initProcessing (512);
          std::printf ("latency 2x %.4f  4x %.4f\n", o2.getLatencyInSamples(), o4.getLatencyInSamples());
          for (auto* o : { &o2, &o4 })
          {
              // true delay at 1 / 5 / 10 / 15 kHz from the phase of a sine through up+down
              for (double f0 : { 1000.0, 5000.0, 10000.0, 15000.0 })
              {
                  o->reset();
                  juce::AudioBuffer<float> b (2, 512); std::vector<float> y; int pos = 0;
                  for (int k = 0; k < 40; ++k)
                  {
                      for (int i = 0; i < 512; ++i) { const float v = (float) std::sin (2 * kPi * f0 * (pos + i) / 44100.0); b.setSample (0, i, v); b.setSample (1, i, v); }
                      juce::dsp::AudioBlock<float> blk (b);
                      o->processSamplesUp (blk); o->processSamplesDown (blk);
                      for (int i = 0; i < 512; ++i) y.push_back (b.getSample (0, i));
                      pos += 512;
                  }
                  double re = 0, im = 0; for (size_t i = y.size() / 2; i < y.size(); ++i) { const double ph = 2 * kPi * f0 * (double) i / 44100.0; re += y[i] * std::cos (ph); im += y[i] * std::sin (ph); }
                  double phs = std::atan2 (re, im);   // y = sin(w(t - d)) -> phase = -w d
                  double d = -phs / (2 * kPi * f0 / 44100.0);
                  const double period = 44100.0 / f0;
                  while (d < o->getLatencyInSamples() - period / 2) d += period;
                  while (d > o->getLatencyInSamples() + period / 2) d -= period;
                  std::printf ("  %s %5.0f Hz: delay %.3f samples, gain %+.3f dB\n", o == &o2 ? "2x" : "4x", f0, d, 20 * std::log10 (std::sqrt (re * re + im * im) / (y.size() / 4.0)));
              }
          } }
        const double fs = 44100;
        for (int an = 0; an < 2; ++an)
            for (int t = 0; t < numTones; ++t)
                for (int os : { 1, 2, 4 })
                {
                    std::printf ("%-11s %s %dx:", toneName (t), an ? "ANALOG" : "static", os);
                    for (double f0 : { 1000.0, 10000.0, 15000.0 })
                    {
                        Engine::Settings s; s.tone = t; s.analog = an; s.follow = false; s.driveDb = -12; s.os = os; s.drift = s.noise = false; s.eqDepth = 0; s.tolerance = false;
                        const size_t n = (size_t) (0.4 * fs);
                        std::vector<float> x (n); for (size_t i = 0; i < n; ++i) x[i] = 0.1f * (float) std::sin (2 * kPi * f0 * (double) i / fs);
                        auto y = renderWet (x, fs, s);
                        double re = 0, im = 0, rx = 0; for (size_t i = n / 2; i < n; ++i) { const double ph = 2 * kPi * f0 * (double) i / fs; re += y[i] * std::cos (ph); im += y[i] * std::sin (ph); rx += x[i] * std::sin (ph); }
                        const double g = std::sqrt (re * re + im * im) / std::abs (rx);
                        const double phase = std::atan2 (re, im) * 180.0 / kPi;
                        std::printf ("  %5.0f Hz %+.2f dB %+6.1f deg", f0, 20 * std::log10 (g), phase);
                    }
                    std::printf ("\n");
                }
        return 0;
    }
    if (mode == "cpu")
    {
        const double fs = 44100; const int bs = 512, secs = 10;
        juce::Random rnd (1);
        juce::AudioBuffer<float> b (2, bs);
        for (int an = 0; an < 2; ++an)
            for (int t = 0; t < numTones; ++t)
                for (int os : { 1, 2, 4 })
                {
                    Engine e; e.prepare (fs, bs, 2);
                    Engine::Settings s; s.tone = t; s.analog = an; s.os = os; s.driveDb = 6; s.followRefDb = -6;
                    double ms = 0;
                    for (int k = 0; k < (int) (secs * fs / bs); ++k)
                    {
                        for (int c = 0; c < 2; ++c) for (int i = 0; i < bs; ++i) b.setSample (c, i, 0.3f * std::sin (0.05f * (k * bs + i)) + 0.05f * (rnd.nextFloat() - 0.5f));
                        const double t0 = juce::Time::getMillisecondCounterHiRes();
                        e.process (b.getArrayOfWritePointers(), bs, s);
                        ms += juce::Time::getMillisecondCounterHiRes() - t0;
                    }
                    std::printf ("%-11s %s %dx: %.2f %% of one core\n", toneName (t), an ? "ANALOG" : "static", os, 100.0 * ms / (secs * 1000.0));
                }
        return 0;
    }
    if (mode == "dbg")
    {
        const double fs = 44100;
        const int levels[] = { -12, -6, -15, -3, -9, -18, -6, -12, 0, -9, -15, -3, -6, -12, -9, 0 };
        const int hop = (int) fs / 4; std::vector<float> x ((size_t) hop * 16, 0.0f);
        for (int h = 0; h < 16; ++h) for (int i = 0; i < hop; ++i) { const double t = i / fs; x[(size_t) (h * hop + i)] = (float) (std::sin (2 * kPi * 220 * t) * std::exp (-t * 9) * std::min (1.0, t / 0.002) * std::pow (10.0, levels[h] / 20.0)); }
        for (int eng : { 1, 2 }) for (int an = 0; an < 2; ++an) for (int fol = 0; fol < 2; ++fol)
        {
            std::printf ("e%d %s follow %d:", eng, an ? "ANALOG" : "static", fol);
            for (float d : { -30.0f, -20.0f, -10.0f, 0.0f, 10.0f })
            {
                Engine::Settings s; s.tone = tube; s.analog = an; s.follow = fol; s.followRefDb = -10.5f; s.driveDb = d; s.os = 4; s.engine = eng; s.amount = 0.35f;
                float cl = 0; const float a = addedEnergyDb (x, fs, s, &cl);
                std::printf ("  %+3.0f: %6.1f", d, a);
            }
            std::printf ("\n");
        }
        return 0;
    }
    if (mode == "profile")
    {
        // 1 kHz (and 100 Hz) at -18..+6 dBFS, fixed drive 0 dB, like scripts/bench: H2 / H3 per AMOUNT, engine 1 vs 2
        const double fs = 44100;
        const int tone = argc > 2 ? juce::String (argv[2]).getIntValue() : (int) tube;
        const bool he = argc > 3 && juce::String (argv[3]) == "he";
        for (int eng : { 1, 2 })
            for (int an = 0; an < 2; ++an)
                for (float amt : { 0.2f, 0.35f, 0.6f, 0.8f, 1.0f })
                {
                    if (eng == 1 && amt != 0.35f) continue;
                    std::printf ("e%d %s amt %3.0f%%:", eng, an ? "ANALOG" : "static", amt * 100);
                    for (double f0 : { 1000.0 })
                        for (float lvl : { -18.0f, -12.0f, -6.0f, 0.0f, 6.0f })
                        {
                            Engine::Settings s; s.tone = tone; s.analog = an; s.follow = false; s.driveDb = 0; s.os = autoOversampling (tone, fs, an, eng);
                            s.drift = s.noise = false; s.tolerance = false; s.engine = eng; s.amount = amt; s.highEnd = he; s.eqDepth = 1;
                            const size_t n = (size_t) (0.6 * fs), skip = (size_t) (0.3 * fs);
                            std::vector<float> x (n);
                            const float a = dbToGain (lvl);
                            for (size_t i = 0; i < n; ++i) x[i] = a * (float) std::sin (2 * kPi * f0 * (double) i / fs);
                            auto y = renderWet (x, fs, s);
                            double h[6] {};
                            for (int k = 1; k < 6; ++k) { double re = 0, im = 0; for (size_t i = skip; i < n; ++i) { const double ph = 2 * kPi * f0 * k * (double) i / fs; re += y[i] * std::sin (ph); im += y[i] * std::cos (ph); } h[k] = std::sqrt (re * re + im * im); }
                            std::printf (" |%+3.0f: %4.0f/%4.0f (%+3.0f)", lvl, 20 * std::log10 (h[2] / h[1] + 1e-9), 20 * std::log10 (h[3] / h[1] + 1e-9), 20 * std::log10 (h[2] / h[3] + 1e-9));
                        }
                    std::printf ("\n");
                }
        return 0;
    }
    // harm: one tone per level through the wet path (drive 0, no follow)
    const double fs = 44100;
    for (int an = 0; an < 2; ++an)
        for (int t = 0; t < numTones; ++t)
            for (double f0 : { 100.0, 1000.0 })
            {
                std::printf ("%-11s %s %4.0f Hz:", toneName (t), an ? "ANALOG" : "static", f0);
                for (float lvl : { -24.0f, -12.0f, -6.0f, 0.0f, 6.0f })
                {
                    Engine::Settings s; s.tone = t; s.analog = an; s.follow = false; s.driveDb = lvl; s.os = autoOversampling (t, fs, an); s.drift = s.noise = false;
                    const size_t n = (size_t) (0.6 * fs), skip = (size_t) (0.3 * fs);
                    std::vector<float> x (n);
                    for (size_t i = 0; i < n; ++i) x[i] = 0.5f * (float) std::sin (2 * kPi * f0 * (double) i / fs);
                    auto y = renderWet (x, fs, s);
                    double h[6] {};
                    for (int k = 1; k < 6; ++k) { double re = 0, im = 0; for (size_t i = skip; i < n; ++i) { const double ph = 2 * kPi * f0 * k * (double) i / fs; re += y[i] * std::sin (ph); im += y[i] * std::cos (ph); } h[k] = std::sqrt (re * re + im * im) / ((double) (n - skip) / 2); }
                    std::printf (" | %+3.0fdB g%+4.1f H2%4.0f H3%4.0f", lvl, 20 * std::log10 (h[1] / 0.5), 20 * std::log10 (h[2] / h[1] + 1e-9), 20 * std::log10 (h[3] / h[1] + 1e-9));
                }
                std::printf ("\n");
            }
    return 0;
}
