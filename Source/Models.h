#pragma once
// AutoSaturate: the circuit models.
//
// Every model runs at the oversampled rate on a "driven" signal u (1.0 = a hot signal for that circuit) and returns
// a signal whose small-signal gain is 1, so the drive can be undone after it without changing the clean level.
//
// Two ways to run each tone:
//  - static (ANALOG off): a memoryless curve taken from the circuit's quiescent transfer. L and R identical, nothing
//    moves over time. Clean, predictable, perfectly matched.
//  - analog (ANALOG on): the stateful circuit. Bias that shifts with the signal (tube cathode, grid conduction,
//    transistor coupling caps), magnetic hysteresis (tape: Jiles-Atherton; transformer: core flux with a play-operator
//    memory), level-dependent frequency response (transformer low end, tape high end), slight supply sag, plus
//    per-channel component tolerance and slow drift (set by the engine).
//
// Written from the published circuit equations (Koren triode model; Jiles & Atherton 1986, solved with RK2 as
// described in Chowdhury, "Real-time physical modelling for analog tape machines", DAFx 2019; transformer
// magnetising-current model from standard circuit theory). No third-party code.

#include <array>
#include <cmath>
#include <vector>
#include <algorithm>

namespace asat
{
inline constexpr double kPi = 3.14159265358979323846;

inline float dbToGain (float db) { return std::pow (10.0f, db * 0.05f); }
inline float gainToDb (float g)  { return 20.0f * std::log10 (std::max (g, 1.0e-12f)); }

// ── Filters ───────────────────────────────────────────────────────────────────
struct Biquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double z1 = 0, z2 = 0;
    inline float process (float xf)
    {
        const double x = xf;
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return (float) y;
    }
    void reset() { z1 = z2 = 0; }
    void setIdentity() { b0 = 1; b1 = b2 = a1 = a2 = 0; }

    // RBJ cookbook.
    static Biquad make (int type, double fs, double f, double q, double gainDb)
    {
        Biquad b;
        f = std::min (f, fs * 0.45);
        const double A = std::pow (10.0, gainDb / 40.0), w = 2 * kPi * f / fs, cw = std::cos (w), sw = std::sin (w);
        const double al = sw / (2 * q);
        double B0 = 1, B1 = 0, B2 = 0, A0 = 1, A1 = 0, A2 = 0;
        switch (type)
        {
            case 0: // low pass
                B0 = (1 - cw) / 2; B1 = 1 - cw; B2 = (1 - cw) / 2; A0 = 1 + al; A1 = -2 * cw; A2 = 1 - al; break;
            case 1: // high pass
                B0 = (1 + cw) / 2; B1 = -(1 + cw); B2 = (1 + cw) / 2; A0 = 1 + al; A1 = -2 * cw; A2 = 1 - al; break;
            case 2: // peak
                B0 = 1 + al * A; B1 = -2 * cw; B2 = 1 - al * A; A0 = 1 + al / A; A1 = -2 * cw; A2 = 1 - al / A; break;
            case 3: // low shelf
            {
                const double s = 2 * std::sqrt (A) * al;
                B0 = A * ((A + 1) - (A - 1) * cw + s); B1 = 2 * A * ((A - 1) - (A + 1) * cw); B2 = A * ((A + 1) - (A - 1) * cw - s);
                A0 = (A + 1) + (A - 1) * cw + s; A1 = -2 * ((A - 1) + (A + 1) * cw); A2 = (A + 1) + (A - 1) * cw - s; break;
            }
            case 4: // high shelf
            {
                const double s = 2 * std::sqrt (A) * al;
                B0 = A * ((A + 1) + (A - 1) * cw + s); B1 = -2 * A * ((A - 1) + (A + 1) * cw); B2 = A * ((A + 1) + (A - 1) * cw - s);
                A0 = (A + 1) - (A - 1) * cw + s; A1 = 2 * ((A - 1) - (A + 1) * cw); A2 = (A + 1) - (A - 1) * cw - s; break;
            }
            default: break;
        }
        b.b0 = B0 / A0; b.b1 = B1 / A0; b.b2 = B2 / A0; b.a1 = A1 / A0; b.a2 = A2 / A0;
        return b;
    }
    static Biquad lowPass (double fs, double f, double q = 0.7071)       { return make (0, fs, f, q, 0); }
    static Biquad highPass (double fs, double f, double q = 0.7071)      { return make (1, fs, f, q, 0); }
    static Biquad peak (double fs, double f, double q, double db)        { return make (2, fs, f, q, db); }
    static Biquad lowShelf (double fs, double f, double db, double q = 0.7071)  { return make (3, fs, f, q, db); }
    static Biquad highShelf (double fs, double f, double db, double q = 0.7071) { return make (4, fs, f, q, db); }
    void copyCoefs (const Biquad& o) { b0 = o.b0; b1 = o.b1; b2 = o.b2; a1 = o.a1; a2 = o.a2; }
};

struct OnePoleLP
{
    float a = 0.0f, z = 0.0f;
    void set (double fs, double f) { a = (float) std::exp (-2 * kPi * std::min (f, fs * 0.49) / fs); }
    inline float process (float x) { z = x + a * (z - x); return z; }
    void reset() { z = 0.0f; }
};

struct DcBlock
{
    float r = 0.9995f, x1 = 0.0f, y1 = 0.0f;
    void set (double fs, double f) { r = (float) (1.0 - 2 * kPi * f / fs); }
    inline float process (float x) { const float y = x - x1 + r * y1; x1 = x; y1 = y; return y; }
    void reset() { x1 = y1 = 0.0f; }
};

// Langevin function L(x) = coth(x) - 1/x and its derivative (series near 0).
inline double langevin (double x)
{
    if (std::abs (x) < 1.0e-3) return x / 3.0 - x * x * x / 45.0;
    return 1.0 / std::tanh (x) - 1.0 / x;
}
inline double langevinD (double x)
{
    if (std::abs (x) < 1.0e-3) return 1.0 / 3.0 - x * x / 15.0;
    const double s = std::sinh (x);
    return 1.0 / (x * x) - 1.0 / (s * s);
}

// Per-sample analog behaviour the engine hands to a model (tolerance + drift, already combined per channel).
struct AnalogState
{
    bool  on = false;      // false = static curve
    float bias = 0.0f;     // small operating-point offset (tolerance + drift), roughly -1..1 (scaled per model)
    float memory = 1.0f;   // hysteresis memory amount (1 = as designed)
};

// ── TUBE: one 12AX7-style triode gain stage (Koren model on a resistive load line) ─────────────────────────────
// Table: plate voltage as a function of grid-cathode voltage, solved at prepare. Dynamics: cathode bias that follows
// the average plate current (level-dependent bias, more 2nd harmonic and a little compression when pushed), grid
// conduction that charges the coupling cap (blocking after loud hits), and a little supply sag.
// T = the table's sample type: float in the 1.0 engine (kept exactly), double in 1.1 (it runs the stage at smaller
// signal levels, where float tables around the bias point would add quantisation noise).
template <typename T>
class TriodeT
{
public:
    void prepare (double fs)
    {
        dt = 1.0 / fs;
        static const Tables shared = buildTables();   // same for every instance and rate: built once
        vpTab = &shared.vp; ipTab = &shared.ip;
        // Quiescent point with the cathode resistor: vk = Ip * Rk, vgk = -vk.
        double q = 1.0;
        for (int i = 0; i < 60; ++i) q = 0.5 * q + 0.5 * ipAt (-q) * Rk;
        vk0 = q; vp0 = vpAt (-vk0); ip0 = ipAt (-vk0);
        const double h = 1.0e-3;
        g0 = (vpAt (-vk0 - h) - vpAt (-vk0 + h)) / (2 * h);   // inverting stage: falling plate for rising grid
        // Static curve normalisation (memoryless): y = (vp0 - vp(u*s - vk0)) / (g0 * s)
        kCath = 1.0 - std::exp (-dt / 0.060);     // cathode bypass, ~60 ms
        kGrid = 1.0 - std::exp (-dt / 0.025);     // coupling cap discharge through the grid resistor, ~25 ms
        kSag  = 1.0 - std::exp (-dt / 0.040);
        reset();
    }
    void reset() { vk = vk0; vc = 0.0; sag = 0.0; }

    inline float process (float u, const AnalogState& a)
    {
        double vin = u * gridScale;
        if (! a.on)
        {
            const double vgk = softGridRel (vin - vk0);
            return (float) ((vp0 - vpAt (vgk)) / (g0 * gridScale));
        }
        // grid: coupling cap charge (only builds up when the grid conducts), soft grid limiting
        const double vg = vin - vc;
        const double vgkRaw = vg - vk + a.bias * 0.04;
        const double vgk = softGridRel (vgkRaw);
        if (vgkRaw > 0.0) vc += 0.6 * kGrid * vgkRaw;   // charges fast while conducting
        vc -= kGrid * vc;
        const double ip = ipAt (vgk);
        vk += kCath * (ip * Rk - vk);                     // cathode follows average current
        sag += kSag * ((ip - ip0) * 12.0e3 - sag);        // supply droop (12 k supply resistance)
        const double vp = vpAt (vgk);
        const double out = (vp0 - vp) * (1.0 - sag / Bplus);
        return (float) (out / (g0 * gridScale));
    }

    double gridScale = 1.6;   // volts on the grid for u = 1

private:
    // 12AX7 Koren parameters
    static constexpr double mu = 100.0, ex = 1.4, kg1 = 1060.0, kp = 600.0, kvb = 300.0;
    static constexpr double Bplus = 250.0, Rp = 100.0e3, Rk = 1.5e3;
    static constexpr int N = 2048;
    static constexpr double vMin = -8.0, vMax = 2.0;
    struct Tables { std::array<T, N + 1> vp {}, ip {}; };
    const std::array<T, N + 1>* vpTab = nullptr;
    const std::array<T, N + 1>* ipTab = nullptr;
    double dt = 1.0 / 88200, vk0 = 1.0, vp0 = 170.0, ip0 = 0.0008, g0 = 60.0;
    double kCath = 0.0, kGrid = 0.0, kSag = 0.0;
    double vk = 1.0, vc = 0.0, sag = 0.0;

    static double koren (double vgk, double vp)
    {
        if (vp <= 0.0) return 0.0;
        const double e1 = vp / kp * std::log1p (std::exp (kp * (1.0 / mu + vgk / std::sqrt (kvb + vp * vp))));
        return e1 > 0.0 ? std::pow (e1, ex) / kg1 * 2.0 : 0.0;   // (2x: positive-part form, Ip in A)
    }
    static Tables buildTables()
    {
        Tables t;
        for (int i = 0; i <= N; ++i)
        {
            const double vgk = vMin + (vMax - vMin) * i / N;
            // vp = B+ - Rp * Ip(vgk, vp): bisection (monotone)
            double lo = 0.0, hi = Bplus;
            for (int k = 0; k < 60; ++k)
            {
                const double m = 0.5 * (lo + hi);
                if (m - (Bplus - Rp * koren (vgk, m)) > 0.0) hi = m; else lo = m;
            }
            const double vp = 0.5 * (lo + hi);
            t.vp[(size_t) i] = (T) vp;
            t.ip[(size_t) i] = (T) ((Bplus - vp) / Rp);
        }
        return t;
    }
    inline double lookup (const std::array<T, N + 1>& t, double v) const
    {
        double x = (v - vMin) / (vMax - vMin) * N;
        x = std::clamp (x, 0.0, (double) N - 1.0e-6);
        const int i = (int) x; const double f = x - i;
        return t[(size_t) i] + (t[(size_t) i + 1] - t[(size_t) i]) * f;
    }
    double vpAt (double vgk) const { return lookup (*vpTab, vgk); }
    double ipAt (double vgk) const { return lookup (*ipTab, vgk); }
    // grid conduction: the source resistance limits how far positive the grid can go (soft)
    static double softGridRel (double vgk) { return vgk <= 0.0 ? vgk : vgk / (1.0 + vgk * 2.5); }
};
using Triode = TriodeT<float>;          // 1.0 engine
using TriodeHiRes = TriodeT<double>;    // 1.1 engine

// ── TUBE, 1.1 engine, second stage: a push-pull pentode-style power stage (normalised units) ────────────────────────
// Each half: plate current on a 3/2-power law above cutoff, and a plate that can't swing below its knee. Two halves in
// push-pull (one slightly stronger than the other, like any real matched pair) cancel most of the even harmonics, so
// this stage brings the odd "crunch" that rises steeply as the knee is reached, while the triode before it brings the
// warm 2nd. With `dyn` on (ANALOG) it also has the hit-by-hit behaviour of the real thing:
//   - grid conduction: a loud peak charges that half's coupling cap, so for ~0.1 s after a hit the stage idles colder
//     (a touch thinner and grittier on the next quiet notes, then it recovers),
//   - supply sag: sustained current pulls the supply down (30 ms), the knee comes closer and loud passages compress
//     and crunch a little more, recovering in ~180 ms.
// No UI of its own: the engine sets how hard it's hit from AMOUNT. Written from the textbook pentode / load-line /
// push-pull picture (Child's 3/2 law, plate knee), no third-party code.
class Pentode
{
public:
    void prepare (double fs)
    {
        static const Tables shared = buildTables();
        t = &shared;
        const double dt = 1.0 / fs;
        kChg = 1.0 - std::exp (-dt / 0.0008);   // grid current charges the coupling cap (fast)
        kDis = 1.0 - std::exp (-dt / 0.095);    // and it leaks away through the grid resistor
        kSagA = 1.0 - std::exp (-dt / 0.030);
        kSagR = 1.0 - std::exp (-dt / 0.180);
        ip0 = ipAt (vb);
        const double h = 1.0e-3;
        g0 = (plate (1.0 - R * ipAt (vb - h)) - plate (1.0 - R * ipAt (vb + h))) / (2 * h);   // per half, through the knee
        qB = 1.0; qVp = plate (1.0 - R * ip0);
        reset();
    }
    void reset() { vcA = vcB = 0.0; sag = 0.0; }

    // v: unit small-signal gain in and out. k: how hard the grids are hit (volts per unit).
    inline float process (float v, double k, bool dyn)
    {
        double ga = vb + k * v, gb = vb - k * v;
        double B = 1.0;
        if (dyn)
        {
            ga -= vcA; gb -= vcB;
            if (ga > 0.0) vcA += kChg * ga * 0.35;
            if (gb > 0.0) vcB += kChg * gb * 0.35;
            vcA -= kDis * vcA; vcB -= kDis * vcB;
            B = 1.0 - 0.18 * sag;
        }
        const double ia = ipAt (gridLimit (ga)), ib = ipAt (gridLimit (gb));
        if (dyn)
        {
            const double d = std::max (0.0, (0.5 * (ia + ib) - ip0) / ip0);
            sag += (d > sag ? kSagA : kSagR) * (d - sag);
        }
        const double vpa = plate (B - R * ia), vpb = plate (B - R * ib);
        if (std::abs (B - qB) > 1.0e-12) { qB = B; qVp = plate (B - R * ip0); }   // the resting plate at this supply
        const double vq = qVp;
        // output transformer: the difference of the two plates (A slightly stronger: a little even harmonic stays).
        // Referenced to the resting plate, so silence in is exactly silence out (no DC for the drive-undo to blow up).
        const double out = (1.0 + imb) * (vq - vpa) - (1.0 - imb) * (vq - vpb);
        return (float) (out / (2.0 * g0 * k));
    }

private:
    // normalised: supply 1, cutoff at vg = -3, bias at -1.15, the knee reached near vg = -0.35
    static constexpr double vb = -1.15, Vco = 3.0, R = 0.205, Vk = 0.11, W = 0.07;
public:
    static inline double imb = 0.2;    // A/B imbalance: how much even harmonic the push-pull keeps (1.1.1: 0.06 -> 0.2)
private:
    static constexpr int N = 2048;
    static constexpr double gMin = -6.0, gMax = 1.5, kMin = -10.0, kMax = 10.0;
    struct Tables { std::array<double, N + 1> ip {}, kn {}; };
    const Tables* t = nullptr;
    double kChg = 0, kDis = 0, kSagA = 0, kSagR = 0, ip0 = 1, g0 = 1, vcA = 0, vcB = 0, sag = 0, qB = 1, qVp = 0;

    static Tables buildTables()
    {
        Tables r;
        for (int i = 0; i <= N; ++i)
        {
            const double vg = gMin + (gMax - gMin) * i / N;
            const double s = std::log1p (std::exp (4.0 * (vg + Vco))) / 4.0;   // smooth cutoff
            r.ip[(size_t) i] = std::pow (s, 1.5);
            const double x = kMin + (kMax - kMin) * i / N;
            r.kn[(size_t) i] = x > 30.0 ? x : std::log1p (std::exp (x));
        }
        return r;
    }
    static inline double gridLimit (double vg) { return vg <= 0.0 ? vg : vg / (1.0 + vg * 1.5); }   // grid conduction
    static inline double lerp (const std::array<double, N + 1>& a, double x)
    {
        x = std::clamp (x, 0.0, (double) N - 1.0e-6);
        const int i = (int) x; const double f = x - i;
        return a[(size_t) i] + (a[(size_t) i + 1] - a[(size_t) i]) * f;
    }
    inline double ipAt (double vg) const
    {
        if (vg > gMax) { const double s = gMax + Vco; return std::pow (s, 1.5) + 1.5 * std::sqrt (s) * (vg - gMax); }
        return lerp (t->ip, (vg - gMin) / (gMax - gMin) * N);
    }
    inline double plate (double vp) const   // the plate can't go under its knee
    {
        const double x = (vp - Vk) / W;
        if (x >= kMax) return vp;
        if (x <= kMin) return Vk;
        return Vk + W * lerp (t->kn, (x - kMin) / (kMax - kMin) * N);
    }
};

// ── TAPE: Jiles-Atherton magnetisation (normalised units, RK2) ─────────────────────────────────────────────────────
class TapeHysteresis
{
public:
    void prepare (double fs)
    {
        T = 1.0 / fs;
        envK = 1.0 - std::exp (-1.0 / (0.02 * fs));
        reset();
        calibrate (fs);
        reset();
    }
    void reset() { M = 0.0; Hp = 0.0; env = 0.0; cEff = 1.0; }

    inline float process (float u, const AnalogState& st)
    {
        const double H = u * hScale;
        if (! st.on)
        {
            // static: the anhysteretic curve (no loop, no memory)
            return (float) (Ms * langevin ((H) / a) / chiStatic);
        }
        // Hysteresis is rate-independent: integrate dM/dH over the step in H (RK2), so M lines up with H (no lag).
        const double dH = H - Hp;
        env += envK * (std::abs (H) - env);
        const double lv = std::min (1.0, env / (0.6 * a));
        cEff = 1.0 - (1.0 - c) * lv * lv * std::max (0.2, (double) st.memory);   // AC bias: quiet stays reversible
        if (dH != 0.0)
        {
            const double delta = dH > 0.0 ? 1.0 : -1.0;
            const double k1 = dMdH (M, Hp, delta) * dH;
            const double k2 = dMdH (M + 0.5 * k1, Hp + 0.5 * dH, delta) * dH;
            double Mn = M + k2;
            if (! std::isfinite (Mn)) Mn = 0.0;
            M = std::clamp (Mn, -Ms, Ms);
        }
        Hp = H;
        return (float) (M / chi0);
    }

    double hScale = 1.0;
    // J-A parameters (normalised: Ms = 1)
    double Ms = 1.0, a = 0.55, alpha = 0.02, k = 0.12, c = 0.7;   // at full level 30 % irreversible; quiet signals stay reversible

private:
    double T = 1.0 / 88200, M = 0.0, Hp = 0.0;
    double chi0 = 1.0, chiStatic = 1.0, env = 0.0, envK = 0.001, cEff = 1.0;

    inline double dMdH (double m, double H, double delta) const
    {
        const double He = H + alpha * m;
        const double x = He / a;
        const double Man = Ms * langevin (x);
        const double dMan = Ms / a * langevinD (x);
        const double diff = Man - m;
        const double dM = (delta * diff > 0.0) ? 1.0 : 0.0;
        double denomIrr = delta * k - alpha * diff;   // Jiles-Atherton: dMirr/dH = (Man - M) / (delta k - alpha (Man - M))
        if (std::abs (denomIrr) < 1.0e-6) denomIrr = denomIrr < 0 ? -1.0e-6 : 1.0e-6;
        const double ce = cEff;
        const double num = (1.0 - ce) * dM * diff / denomIrr + ce * dMan;
        double den = 1.0 - ce * alpha * dMan;
        if (den < 1.0e-3) den = 1.0e-3;
        return num / den;
    }
    void calibrate (double fs)
    {
        chiStatic = Ms / (3.0 * a) * hScale;
        // small-signal gain of the loop model: a quiet 200 Hz sine, fundamental by correlation
        AnalogState s; s.on = true;
        const double f = 200.0, amp = 0.02;
        const int n = (int) (fs * 0.2), skip = (int) (fs * 0.1);
        double re = 0, im = 0, in = 0;
        chi0 = 1.0;
        for (int i = 0; i < n; ++i)
        {
            const double x = amp * std::sin (2 * kPi * f * i / fs);
            const double y = process ((float) x, s);
            if (i >= skip) { re += y * std::sin (2 * kPi * f * i / fs); im += y * std::cos (2 * kPi * f * i / fs); in += x * std::sin (2 * kPi * f * i / fs); }
        }
        const double g = std::sqrt (re * re + im * im) / std::max (1.0e-12, std::abs (in));
        chi0 = g > 1.0e-6 ? g : 1.0;
    }
};

// ── Transformer core: magnetising current through the source resistance (implicit trapezoidal) ─────────────────────
// dPhi/dt = v - Rs * Im(Phi);  core voltage = v - Rs * Im(Phi).  Low frequencies build up flux, so they saturate
// first; highs pass clean. With memory on, Im sees the flux through a play operator (a small hysteresis loop).
class TransformerCore
{
public:
    void prepare (double fs, double cornerHz, double phiSatAt50Hz)
    {
        dt = 1.0 / fs;
        fenvK = 1.0 - std::exp (-1.0 / (0.02 * fs));
        w = 2 * kPi * cornerHz;                     // Rs/L, the linear low cut
        phiS = phiSatAt50Hz / (2 * kPi * 50.0);     // flux of a u = phiSatAt50Hz sine at 50 Hz
        reset();
    }
    void reset() { phi = 0.0; vPrev = 0.0; imPrev = 0.0; play = 0.0; fenv = 0.0; }

    inline float process (float v, const AnalogState& st, double memWidth)
    {
        // Rs*Im(phi) = w * phi * (1 + G * (phi/phiS)^2): the magnetising current rises steeply as the core fills
        fenv += fenvK * (std::abs (phi) - fenv);
        const double lvl = std::min (1.0, fenv / phiS);
        const double pw = st.on ? memWidth * st.memory * phiS * lvl * lvl : 0.0;   // the loop only opens when the core is working
        // play operator (memory) on the flux seen by the magnetising current
        auto playOf = [&] (double p) { return pw <= 0.0 ? p : std::clamp (play, p - pw, p + pw); };
        double p = phi;
        for (int it = 0; it < 3; ++it)
        {
            const double ph = playOf (p);
            const double r = ph / phiS, r2 = r * r;
            const double im = w * ph * (1.0 + G * r2);
            const double dim = w * (1.0 + 3.0 * G * r2);
            const double g = p - phi - 0.5 * dt * (v + vPrev - im - imPrev);
            const double gd = 1.0 + 0.5 * dt * dim;
            p -= g / gd;
        }
        const double ph = playOf (p);
        play = ph;
        const double r = ph / phiS;
        const double im = w * ph * (1.0 + G * r * r);
        phi = std::isfinite (p) ? p : 0.0;
        vPrev = v; imPrev = std::isfinite (im) ? im : 0.0;
        return (float) (v - imPrev);
    }

    double G = 2.25;
private:
    double dt = 1.0 / 88200, w = 2 * kPi * 5.0, phiS = 0.01;
    double phi = 0.0, vPrev = 0.0, imPrev = 0.0, play = 0.0, fenv = 0.0, fenvK = 0.001;
};

// Static curves (memoryless, unit slope at 0) ─────────────────────────────────────────────────────────────────────
inline float softClip (float x, float knee)   // linear to `knee`, quadratic knee, flat at 1
{
    const float ax = std::abs (x);
    if (ax <= knee) return x;
    const float k2 = 2.0f - knee;   // ends at 1 when ax = k2
    if (ax >= k2) return std::copysign (1.0f, x);
    const float d = ax - knee;
    return std::copysign (knee + d - d * d / (4.0f * (1.0f - knee)), x);
}
inline float oddSoft (float x, float p)   // x / (1 + |x|^p)^(1/p)
{
    return x / std::pow (1.0f + std::pow (std::abs (x), p), 1.0f / p);
}

// ── CONSOLE: class-A common-emitter stage (exponential, degenerated) + coupling cap + push-pull output ───────────────
class ClassAStage
{
public:
    void prepare (double fs)
    {
        // table: collector current deviation vs input, solving v = Vt*ln(Ic/Is) + Re*Ic (normalised). Built once.
        static const std::array<float, N + 1> shared = []
        {
            std::array<float, N + 1> t {};
            for (int i = 0; i <= N; ++i) t[(size_t) i] = (float) solve (vMin + (vMax - vMin) * i / N);
            return t;
        }();
        tab = &shared;
        y0 = solve (0.0);
        const double h = 1.0e-3;
        g0 = (solve (h) - solve (-h)) / (2 * h);
        hp = Biquad::highPass (fs, 7.0, 0.5);
        reset();
    }
    void reset() { hp.reset(); }
    inline float process (float u, const AnalogState& st)
    {
        const double b = st.on ? st.bias * 0.03 : 0.0;
        const double y = (lookup (u * scale + b) - y0) / (g0 * scale);
        double z = st.on ? hp.process ((float) y) : y;     // coupling cap: bias shifts after asymmetric clipping
        return oddSoft ((float) z * 0.85f, 2.6f) / 0.85f;   // push-pull output: symmetric, odd
    }
    double scale = 0.9;
private:
    static constexpr int N = 1024;
    static constexpr double vMin = -6.0, vMax = 6.0;
    const std::array<float, N + 1>* tab = nullptr;
    double y0 = 0.0, g0 = 1.0;
    Biquad hp;
    // Normalised: Ic in units of the bias current; cutoff at Ic=0, saturation (Vce -> 0) at Ic = 2.6 (soft)
    static double solve (double v)
    {
        // v drives the base around the bias point; Ic = exp((v - Re*(Ic-1)) / nVt) with Re*1 = 2 (degeneration)
        double ic = 1.0;
        for (int k = 0; k < 40; ++k)
        {
            const double f = std::log (std::max (ic, 1.0e-9)) * 0.45 + 2.0 * (ic - 1.0) - v;
            const double fd = 0.45 / std::max (ic, 1.0e-9) + 2.0;
            ic = std::max (1.0e-9, ic - f / fd);
        }
        const double sat = 2.6;
        return ic < sat ? ic : sat + (ic - sat) / (1.0 + (ic - sat) * 3.0);
    }
    inline double lookup (double v) const
    {
        double x = (v - vMin) / (vMax - vMin) * N;
        x = std::clamp (x, 0.0, (double) N - 1.0e-6);
        const int i = (int) x; const double f = x - i;
        return (*tab)[(size_t) i] + ((*tab)[(size_t) i + 1] - (*tab)[(size_t) i]) * f;
    }
};
} // namespace asat
