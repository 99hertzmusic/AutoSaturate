#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <atomic>
#include <vector>
#include "Features.h"
#include "Engine.h"
#include "Analysis.h"
#include "Licence/Licence.h"

// AutoSaturate: the saturator that picks its own drive and always matches the level.
//  Free: AUTO DRIVE (LEARN + follow), AMOUNT, MATCH, ORIGINAL, oversampling, TAPE + TUBE (clean static curves), HIGH END.
//  Upgrade (key or 7-day trial): CONSOLE / TRANSFORMER / CLIP, ANALOG (the circuit models), MIX, LOW PROTECT,
//  manual DRIVE, FLUTTER. The split itself lives in Features.h (asat::gate).
class AutoSaturateAudioProcessor : public juce::AudioProcessor
{
public:
    AutoSaturateAudioProcessor();
    ~AutoSaturateAudioProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    void reset() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "AutoSaturate"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState apvts;

    // ── Licence ─────────────────────────────────────────────────────────────
    hz::Licence licence { asat::licenceProduct };
    hz::LicenceInfo licenceInfo;                 // message thread
    std::atomic<bool> upgraded { false };        // audio + worker threads read this
    std::atomic<int> licenceVersion { 0 };       // bumps on every change, so open editors can follow
    void setLicenceInfo (const hz::LicenceInfo& i) { licenceInfo = i; upgraded.store (i.unlocked()); ++licenceVersion; }
    std::unique_ptr<hz::LicenceWatcher> licenceWatcher;
    bool usesUpgradeSettings() const;            // settings kept in the session that play as free

    // ── What actually runs, after the free / upgrade gate and AUTO are resolved ──
    struct Effective
    {
        int tone = asat::tape, os = 2, osChoice = 0;
        bool analog = false, lowProtect = false, manualDrive = false, match = true, original = false, flutter = false;
        bool highEnd = false;
        int engine = asat::currentEngine;
        float amount = 0.35f, manualDb = 0.0f, mix = 1.0f;
    };
    Effective resolve (bool up) const;
    Effective resolve() const { return resolve (upgraded.load()); }

    // ── Engine version: 1 = AutoSaturate 1.0 exactly (sessions saved by 1.0), 2 = 1.1 (new instances) ──
    // Saved in the session as a property of the state ("engine"); a state without it came from 1.0.
    int getEngine() const { return engineVersion.load(); }
    void setEngine (int v);                      // message thread: switches + re-learns (UI: oversampling menu)

    // ── Learning ────────────────────────────────────────────────────────────
    enum Phase { capturing = 0, analysing, following };
    void requestLearn();                         // LEARN key (message thread)
    int   getPhase() const               { return phase.load(); }
    float getLearnProgress() const       { return learnProgress.load(); }
    bool  hasHeardSignal() const         { return heardSignal.load(); }
    asat::Learned getLearned() const;            // copy (not on the audio thread)
    int   learnedVersion() const         { return sharedVersion.load(); }

    // ── Meters for the editor ─────────────────────────────────────────────
    std::atomic<float> mInRms { 0 }, mOutRms { 0 }, mInPeak { 0 }, mOutPeak { 0 };
    std::atomic<float> mDriveDb { -100 }, mMatchDb { 0 }, mEngage { 0 };
    static constexpr int scopeSize = 4096;
    std::array<std::atomic<float>, scopeSize> scopeIn, scopeOut;   // mono, base rate
    std::atomic<int> scopeWrite { 0 };
    double getRate() const { return sr; }

    // ── Test hooks ─────────────────────────────────────────────────────────
    void setLearnedForTest (const asat::Learned& l);
    bool runWorkerNow();                        // tests: do any pending solve on this thread (returns true if it did)
    bool manualWorker = false;                  // tests: no background thread (call runWorkerNow)
    std::atomic<int> solveCount { 0 };
    float currentBaseDriveDb() const { return baseDrive; }

private:
    juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    friend class SatWorker;
    void workerTick();
    void captureLearning (const juce::AudioBuffer<float>& buffer, int numCh, int n);
    asat::SolveRequest requestFor (const Effective& e) const;
    juce::String settingsKey (const Effective& e) const;

    std::atomic<float>* pTone = nullptr; std::atomic<float>* pAmount = nullptr; std::atomic<float>* pMatch = nullptr;
    std::atomic<float>* pMix = nullptr; std::atomic<float>* pLowProtect = nullptr; std::atomic<float>* pDriveAuto = nullptr;
    std::atomic<float>* pDrive = nullptr; std::atomic<float>* pAnalog = nullptr; std::atomic<float>* pOs = nullptr;
    std::atomic<float>* pOriginal = nullptr; std::atomic<float>* pFlutter = nullptr; std::atomic<float>* pHighEnd = nullptr;
    std::atomic<int> engineVersion { asat::currentEngine };

    double sr = 44100.0;
    int maxBlock = 512;

    // Learned: `shared` is the truth (guarded by lock); the audio thread works from `L`.
    mutable juce::SpinLock learnLock;
    asat::Learned shared;
    std::atomic<int> sharedVersion { 1 };
    asat::Learned L;
    int localVersion = 0;
    asat::Learned learnedAtLearn;                // what LEARN chose (follow stays near it), worker thread
    asat::SourceFeatures lastFollowFeatures; bool followFeaturesValid = false;

    // Capture (audio thread fills, worker copies). Never reallocated on the audio thread.
    std::vector<float> capture;
    std::atomic<size_t> captureFrames { 0 };
    std::atomic<bool> captureReset { true }, captureReady { false };
    std::atomic<int> phase { capturing }, gen { 0 };
    int captureGen = 0;
    std::atomic<float> learnProgress { 0.0f };
    std::atomic<bool> heardSignal { false };
    uint64_t activeFrames = 0;

    // Worker side
    std::vector<float> learnAudio;
    juce::String solvedKey, pendingKey; double pendingSince = 0.0;
    std::atomic<bool> cancelSolve { false };
    std::unique_ptr<juce::Thread> worker;

    // DSP
    asat::Engine engine;
    std::vector<asat::DelayLine> dryDelay;
    juce::AudioBuffer<float> dryBuf;
    float baseDrive = 0.0f, refDb = -12.0f, matchLearned = 0.0f, driveAt0 = 0.0f;   // glide towards L
    bool  glideInit = false;
    float matchCur = 0.0f;
    double pDry = 0.0, pOut = 0.0; float estSeconds = 0.0f; float matchCoef = 0.999f;
    asat::Biquad kDry[2], kOut[2], kDryHp[2], kOutHp[2];
    float engage = 0.0f, engageStep = 0.001f;
    float switchGain = 1.0f, switchStep = 0.001f; bool switching = false;
    float origFade = 0.0f, mixCur = 1.0f;
    Effective running; bool runningInit = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AutoSaturateAudioProcessor)
};
