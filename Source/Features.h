#pragma once
// AutoSaturate: source types, how much AUTO adds for each, and THE FREE / UPGRADE SPLIT.
// Everything about what is free and what needs the upgrade lives in this file. To move a feature, flip its flag
// below: the processor (audio), the editor (padlocks) and the tests all read it.
//
// Parameter order is saved in sessions and automation: never reorder or insert, only append.

#include "Engine.h"

namespace asat
{
inline constexpr double learnSeconds  = 3.0;    // seconds of real (non-silent) audio LEARN listens to
inline constexpr double followSeconds = 4.0;    // after LEARN, the drive is re-checked on every 4 s of playing
inline constexpr float  silenceDb     = -50.0f; // quieter than this isn't "playing"
inline constexpr float  defaultAmount = 35.0f;  // %
inline constexpr float  followGlideDbPerSec = 0.5f;   // how fast a re-check may move the drive (no pumping)
inline constexpr float  followRangeDb = 4.0f;          // a re-check stays within this of what LEARN chose

enum Source { drums = 0, kick, bass, sub, vocal, mix, master, instrument, numSources };

inline const char* sourceName (int s)
{
    static const char* n[] = { "DRUMS", "KICK", "BASS", "SUB BASS", "VOCAL", "MIX", "LOUD MASTER", "INSTRUMENT" };
    return n[s >= 0 && s < numSources ? s : numSources - 1];
}

// What AUTO aims for at the default AMOUNT, per source:
//   addedDb  = added non-linear energy vs the clean signal (dB), i.e. how much "harmonics" you get.
//   crestDb  = the most it may take off the transients (crest factor loss, dB). If hitting addedDb would cost more
//              than this, AUTO backs the drive off until it doesn't.
// Calibrated against what producers set for "warmth" (not "dirt") in pro saturators, see the benchmark README.
// Rule (Sam, 2 Dec): at the default AMOUNT it is just audible on a matched A/B, never gritty. If in doubt, gentler.
struct Target { float addedDb, crestDb; };
inline constexpr Target defaultTarget[numSources] = {
    { -33.0f, 1.1f },   // DRUMS
    { -34.0f, 1.0f },   // KICK
    { -35.0f, 1.0f },   // BASS
    { -40.0f, 0.5f },   // SUB BASS: harmonics of a sub are grit, keep it clean
    { -36.0f, 1.0f },   // VOCAL
    { -38.0f, 0.9f },   // MIX
    { -41.0f, 0.6f },   // LOUD MASTER: already squashed, add very little
    { -35.0f, 1.0f },   // INSTRUMENT
};

// The hard ceilings the default AMOUNT must never pass (tests fail above these), measured like the benchmark measures
// the reference saturators (coherence, whole sound). Set at about the gentlest "warmth" reference settings on each
// source, and 6-10 dB under a typical multiband saturator's default tape / tube setting. Crest: about the transient
// loss of a clean loudness enhancer at half effect (0.9 - 1.45 dB). Numbers: scripts/bench (run it locally).
inline constexpr float ceilingAddedDb[numSources] = { -31.0f, -32.0f, -32.0f, -36.0f, -32.0f, -35.0f, -34.0f, -32.0f };
inline constexpr float ceilingCrestDb[numSources] = { 1.5f, 1.5f, 1.4f, 0.8f, 1.4f, 1.3f, 1.0f, 1.4f };

// Per tone: tape adds its harmonics more gently than the measure suggests (hysteresis, soft knee), so it aims a little
// higher to be heard at the same AMOUNT. The ceilings above still apply (the tests check every tone).
inline constexpr float toneTargetOffsetDb[numTones] = { 3.0f, 0.0f, 0.0f, 0.0f, 0.0f };
// 1.1 (engine 2): TUBE aims 1.5 dB higher (1.0 was judged a touch too polite; still under every ceiling). The extra
// comes in as 3rd harmonic on the louder hits rather than more of the same everywhere.
inline constexpr float toneTargetOffsetDb2[numTones] = { 3.0f, 1.5f, 0.0f, 0.0f, 0.0f };
inline constexpr int currentEngine = 2;   // new instances; sessions saved by 1.0 keep engine 1

// AMOUNT (0..1) -> target. 0 = nothing, the default = the table above, the top = properly driven.
// 1.1.1 (engine 2), Sam 4 Dec: "the top just smashes it into distortion, and the default isn't noticeable like HG-2".
// Measured: HG-2 default adds about what our default adds (-36 vs -38 dB on a mix); what makes it obvious is density
// (crest -0.6 dB) and a broad presence lift (+0.7 dB 2-12 kHz). So above the default AMOUNT, engine 2 now grows the
// character (tone EQ + density) and lets the distortion rise only to a driven-but-musical -24 dB, not the old -12.
// 1.1.1 retune (Sam, 4 Dec, A/B vs his HG-2 with saturation IN + AIR on): "HG-2 is still better, louder, fatter and
// brighter". Measured: HG-2 IN on adds -15..-20 dB on a mix (most of it 120 Hz-1 kHz), our 67 % added -29. The
// HG-2 reference above was IN off. So AMOUNT now rises fast above the default (square-root curve) to -16 at the top:
// 67 % lands about where HG-2 IN on sits. The default stays the gentle IN-off match.
inline constexpr float maxAddedDb2 = -16.0f;
inline Target targetFor (int source, float amount, int engine = 2)
{
    const auto d = defaultTarget[juce::jlimit (0, numSources - 1, source)];
    const float a = juce::jlimit (0.0f, 1.0f, amount), a0 = defaultAmount / 100.0f;
    Target t;
    if (engine >= 2 && a > a0)
    {
        const float r = (a - a0) / (1.0f - a0);
        t.addedDb = juce::jmax (d.addedDb, d.addedDb + (maxAddedDb2 - d.addedDb) * std::sqrt (r));
        t.crestDb = d.crestDb * (1.0f + 4.0f * r);
        return t;
    }
    if (a <= a0) t.addedDb = d.addedDb - 30.0f * (1.0f - a / a0);
    else if (a <= 0.7f) t.addedDb = d.addedDb + 9.0f * (a - a0) / (0.7f - a0);
    else t.addedDb = (d.addedDb + 9.0f) + (-12.0f - (d.addedDb + 9.0f)) * (a - 0.7f) / 0.3f;
    t.crestDb = d.crestDb * (a <= a0 ? juce::jmax (0.2f, a / a0) : 1.0f + 7.0f * (a - a0) / (1.0f - a0));
    return t;
}

// Tone EQ depth for an AMOUNT: engine 1 stops at the default; engine 2 keeps growing to the top (about 2.9x the default).
inline float eqDepthFor (float amount, int engine)
{
    const float d = juce::jmax (0.0f, amount) / (defaultAmount / 100.0f);
    return engine >= 2 ? juce::jlimit (0.0f, 100.0f / defaultAmount, d) : juce::jlimit (0.0f, 1.0f, d);
}
// Engine 2 density (a clean, slow "glue" on the peaks over the section's level): 0 at AMOUNT 0, ratio ~1.1 at the
// default (crest about -0.5 dB, HG-2 default is -0.4..-0.7), ~1.5 at the top.
inline float densityFor (float amount, int engine) { return engine >= 2 ? 0.30f * juce::jlimit (0.0f, 1.0f, amount) : 0.0f; }

// ── THE FREE / UPGRADE SPLIT ──────────────────────────────────────────────────
// true = needs the upgrade (licence key or 7-day trial). false = free.
// Always free: AUTO DRIVE + LEARN, AMOUNT, MATCH, ORIGINAL (A/B), oversampling, the meters, TAPE + TUBE, HIGH END.
namespace gate
{
    inline constexpr bool upgradeTone[numTones] = {
        false,  // TAPE
        false,  // TUBE
        true,   // CONSOLE
        true,   // TRANSFORMER
        true    // CLIP
    };
    inline constexpr bool upgradeMix        = true;   // free: 100 %
    inline constexpr bool upgradeLowProtect = true;   // free: off
    inline constexpr bool upgradeManualDrive= true;   // free: AUTO
    inline constexpr bool upgradeAnalog     = true;   // free: off (the clean static curve)
    inline constexpr bool upgradeFlutter    = true;   // free: off
    inline constexpr bool upgradeHighEnd    = false;  // HIGH END is free (1.1): it's the open top everyone asked for

    inline bool toneAllowed (int t, bool up)    { return up || ! upgradeTone[t >= 0 && t < numTones ? t : 0]; }
    inline int  effectiveTone (int t, bool up)  { return toneAllowed (t, up) ? t : (int) tape; }
}

inline constexpr const char* licenceProduct = "autosaturate";   // NOT on the server's product allowlist yet
inline constexpr const char* buyUrl = "https://99hertz.com/autosaturate?utm_source=plugin&utm_medium=autosaturate&utm_campaign=upgrade";
} // namespace asat
