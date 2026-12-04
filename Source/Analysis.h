#pragma once
// AutoSaturate LEARN: what the sound is, and the drive that adds the right amount of harmonics to it.
//
// The solver plays the captured audio through the real engine (same tone, ANALOG, LOW PROTECT, oversampling) and
// measures the added non-linear energy exactly: the same circuit played at a tiny level is linear, so
// (output - tiny-level output scaled back up) is only what the circuit added. It bisects the drive until that hits
// the target for this source and AMOUNT, then backs off if the transients would lose more than the crest limit.

#include <juce_data_structures/juce_data_structures.h>
#include <atomic>
#include <vector>
#include "Features.h"

namespace asat
{
struct SourceFeatures
{
    float peakDb = -100, rmsDb = -100, crestDb = 0, lowFrac = 0, centroidHz = 0, onsetsPerSec = 0, width = 0, loudDb = -100;
    float hiFrac = 0;     // energy above 3 kHz
    float envDepthDb = 0; // 90th vs 10th percentile of the 10 ms level (deep = hits with gaps, e.g. a kick)
    float hitShareAbove = 0; // share of the energy above 150 Hz that is hits, not held notes (HPSS; drum loops ~0.7+)
};

struct Learned
{
    bool  valid = false;
    int   source = mix;
    SourceFeatures f;
    float refDb = -12.0f;        // peak-envelope level the drive is referenced to (dBFS)
    float driveDb = 0.0f;        // base drive (what AUTO chose, or the manual drive it was solved for)
    float matchDb = 0.0f;        // output gain that matches loudness
    float addedDb = -100.0f;     // added non-linear energy achieved (dB)
    float crestLossDb = 0.0f;    // transient loss at that drive
    float harmonics[8] {};       // H2..H8 of a tone at the reference level (dB vs the fundamental), [0..1] unused
    float targetDb = -40.0f;     // what it aimed for
    bool  fromFollow = false;    // a follow re-check (glides up slowly), not saved

    juce::ValueTree toTree() const;
    static Learned fromTree (const juce::ValueTree& t);
};

struct SolveRequest
{
    int tone = tape; bool analog = false; float amount = 0.35f; bool lowProtect = false;
    bool manualDrive = false; float manualDb = 0.0f; int os = 2;
    int engine = 2; bool highEnd = false;   // 1 = the 1.0 engine (old sessions)
    float guessDb = 1000.0f;   // a previous answer (narrows the search), 1000 = none
};

// Features + source type of interleaved audio.
SourceFeatures measureFeatures (const std::vector<float>& interleaved, int ch, double fs);
int classify (const SourceFeatures& f, int engine = 2);   // engine 1 = 1.0's rules exactly (old sessions)

// The full LEARN: features (unless `known` is given), source type, drive, match gain, harmonics.
Learned solve (const std::vector<float>& interleaved, int ch, double fs, const SolveRequest& r,
               const Learned* known = nullptr, const std::atomic<bool>* cancel = nullptr);

// Mono render through the engine's wet path (no mix / match), for the solver and the tests.
std::vector<float> renderWet (const std::vector<float>& mono, double fs, const Engine::Settings& s);
// Added non-linear energy (dB) of `s` on `mono`, exactly (tiny-level reference).
float addedEnergyDb (const std::vector<float>& mono, double fs, Engine::Settings s, float* crestLoss = nullptr);
} // namespace asat
