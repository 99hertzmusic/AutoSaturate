#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <cmath>

using namespace asat;

static constexpr double maxCaptureSeconds = 8.0;

// Background thread: solves the drive when a capture is ready or a setting changed.
class SatWorker : public juce::Thread
{
public:
    explicit SatWorker (AutoSaturateAudioProcessor& p) : juce::Thread ("AutoSaturate learn"), proc (p) {}
    void run() override
    {
        while (! threadShouldExit())
        {
            wake.wait (100);
            if (! threadShouldExit() && ! proc.manualWorker) proc.workerTick();
        }
    }
    juce::WaitableEvent wake;
private:
    AutoSaturateAudioProcessor& proc;
};

AutoSaturateAudioProcessor::AutoSaturateAudioProcessor()
    : AudioProcessor (BusesProperties()
          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "AutoSaturateState", createParameterLayout())
{
    pTone       = apvts.getRawParameterValue ("tone");
    pAmount     = apvts.getRawParameterValue ("amount");
    pMatch      = apvts.getRawParameterValue ("match");
    pMix        = apvts.getRawParameterValue ("mix");
    pLowProtect = apvts.getRawParameterValue ("lowProtect");
    pDriveAuto  = apvts.getRawParameterValue ("driveAuto");
    pDrive      = apvts.getRawParameterValue ("drive");
    pAnalog     = apvts.getRawParameterValue ("analog");
    pOs         = apvts.getRawParameterValue ("oversampling");
    pOriginal   = apvts.getRawParameterValue ("original");
    pFlutter    = apvts.getRawParameterValue ("flutter");
    pHighEnd    = apvts.getRawParameterValue ("highEnd");
    apvts.state.setProperty ("engine", asat::currentEngine, nullptr);
    for (auto& a : scopeIn) a.store (0.0f);
    for (auto& a : scopeOut) a.store (0.0f);

    setLicenceInfo (licence.check());
    licenceWatcher = std::make_unique<hz::LicenceWatcher> (licence, licenceInfo, [this] (const hz::LicenceInfo& i) { setLicenceInfo (i); });
    worker = std::make_unique<SatWorker> (*this);
    worker->startThread (juce::Thread::Priority::low);
}

AutoSaturateAudioProcessor::~AutoSaturateAudioProcessor()
{
    cancelSolve.store (true);
    worker->signalThreadShouldExit();
    static_cast<SatWorker*> (worker.get())->wake.signal();
    worker->stopThread (10000);
}

juce::AudioProcessorValueTreeState::ParameterLayout AutoSaturateAudioProcessor::createParameterLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout l;
    auto id = [] (const char* s) { return ParameterID { s, 1 }; };
    auto pct = AudioParameterFloatAttributes().withLabel ("%").withStringFromValueFunction ([] (float v, int) { return String (roundToInt (v)); });

    l.add (std::make_unique<AudioParameterChoice> (id ("tone"), "Tone", StringArray { "Tape", "Tube", "Console", "Transformer", "Clip" }, 0));
    l.add (std::make_unique<AudioParameterFloat> (id ("amount"), "Amount", NormalisableRange<float> (0.0f, 100.0f, 0.1f), asat::defaultAmount, pct));
    l.add (std::make_unique<AudioParameterBool> (id ("match"), "Match level", true));
    l.add (std::make_unique<AudioParameterFloat> (id ("mix"), "Mix", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f, pct));
    l.add (std::make_unique<AudioParameterBool> (id ("lowProtect"), "Low protect", false));
    l.add (std::make_unique<AudioParameterBool> (id ("driveAuto"), "Auto drive", true));
    l.add (std::make_unique<AudioParameterFloat> (id ("drive"), "Drive", NormalisableRange<float> (-12.0f, 24.0f, 0.1f), 0.0f,
               AudioParameterFloatAttributes().withLabel ("dB")
                   .withStringFromValueFunction ([] (float v, int) { return (v > 0.04f ? "+" : "") + String (v, 1); })));
    l.add (std::make_unique<AudioParameterBool> (id ("analog"), "Analog", true));
    l.add (std::make_unique<AudioParameterChoice> (id ("oversampling"), "Oversampling", StringArray { "Auto", "Off", "2x", "4x" }, 0));
    l.add (std::make_unique<AudioParameterBool> (id ("original"), "Original", false));
    l.add (std::make_unique<AudioParameterBool> (id ("flutter"), "Flutter", false));
    l.add (std::make_unique<AudioParameterBool> (id ("highEnd"), "High end", false));   // 1.1 (appended)
    return l;
}

bool AutoSaturateAudioProcessor::usesUpgradeSettings() const
{
    using namespace asat::gate;
    const int t = juce::jlimit (0, numTones - 1, (int) pTone->load());
    return upgradeTone[t]
        || (upgradeMix && pMix->load() < 99.95f)
        || (upgradeLowProtect && pLowProtect->load() > 0.5f)
        || (upgradeManualDrive && pDriveAuto->load() < 0.5f)
        || (upgradeFlutter && pFlutter->load() > 0.5f);
}

// ── Resolve: free / upgrade gate + AUTO -> what runs ──────────────────────────
AutoSaturateAudioProcessor::Effective AutoSaturateAudioProcessor::resolve (bool up) const
{
    using namespace asat::gate;
    Effective e;
    e.tone        = effectiveTone (juce::jlimit (0, numTones - 1, (int) pTone->load()), up);
    e.amount      = juce::jlimit (0.0f, 1.0f, pAmount->load() / 100.0f);
    e.match       = pMatch->load() > 0.5f;
    e.mix         = (up || ! upgradeMix) ? juce::jlimit (0.0f, 1.0f, pMix->load() / 100.0f) : 1.0f;
    e.lowProtect  = (up || ! upgradeLowProtect) && pLowProtect->load() > 0.5f;
    e.manualDrive = (up || ! upgradeManualDrive) && pDriveAuto->load() < 0.5f;
    e.manualDb    = pDrive->load();
    e.analog      = (up || ! upgradeAnalog) && pAnalog->load() > 0.5f;
    e.flutter     = (up || ! upgradeFlutter) && pFlutter->load() > 0.5f && e.tone == asat::tape && e.analog;
    e.original    = pOriginal->load() > 0.5f;
    e.highEnd     = (up || ! upgradeHighEnd) && pHighEnd->load() > 0.5f;
    e.engine      = engineVersion.load();
    e.osChoice    = juce::jlimit (0, 3, (int) pOs->load());
    e.os          = e.osChoice == 0 ? asat::autoOversampling (e.tone, sr, e.analog, e.engine) : e.osChoice == 1 ? 1 : e.osChoice == 2 ? 2 : 4;
    return e;
}

asat::SolveRequest AutoSaturateAudioProcessor::requestFor (const Effective& e) const
{
    asat::SolveRequest r;
    r.tone = e.tone; r.analog = e.analog; r.amount = e.amount; r.lowProtect = e.lowProtect;
    r.manualDrive = e.manualDrive; r.manualDb = e.manualDb; r.os = e.os;
    r.engine = e.engine; r.highEnd = e.highEnd;
    return r;
}

juce::String AutoSaturateAudioProcessor::settingsKey (const Effective& e) const
{
    return juce::String (e.tone) + "|" + juce::String ((int) e.analog) + "|" + juce::String (juce::roundToInt (e.amount * 200.0f)) + "|"
         + juce::String ((int) e.lowProtect) + "|" + juce::String ((int) e.manualDrive) + "|"
         + (e.manualDrive ? juce::String (juce::roundToInt (e.manualDb * 10.0f)) : juce::String()) + "|" + juce::String (e.os)
         + "|e" + juce::String (e.engine) + (e.highEnd ? "h" : "");
}

// ── Lifecycle ─────────────────────────────────────────────────────────────────
void AutoSaturateAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    const bool rateChanged = std::abs (sampleRate - sr) > 0.5 || capture.empty();
    sr = sampleRate;
    maxBlock = juce::jmax (1, samplesPerBlock);
    if (rateChanged || capture.size() != (size_t) (maxCaptureSeconds * sr) * 2)
    {
        capture.assign ((size_t) (maxCaptureSeconds * sr) * 2, 0.0f);
        captureReset.store (true);
    }
    engine.prepare (sr, maxBlock, 2);
    setLatencySamples (engine.latency());
    dryDelay.assign (2, {});
    for (auto& d : dryDelay) d.prepare (engine.latency());
    dryBuf.setSize (2, maxBlock, false, false, true);
    for (int c = 0; c < 2; ++c)
    {
        kDry[c] = asat::Biquad::highShelf (sr, 1681.0, 4.0, 0.71);   // BS.1770 K-weighting: shelf + RLB high-pass
        kOut[c] = kDry[c];
        kDryHp[c] = asat::Biquad::highPass (sr, 38.0, 0.5);
        kOutHp[c] = kDryHp[c];
    }
    matchCoef = (float) std::exp (-1.0 / (3.0 * sr));
    engageStep = (float) (1.0 / (1.0 * sr));
    switchStep = (float) (1.0 / (0.015 * sr));
    {
        const juce::SpinLock::ScopedLockType lk (learnLock);
        L = shared; localVersion = sharedVersion.load();
    }
    reset();
}

void AutoSaturateAudioProcessor::reset()
{
    engine.reset();
    for (auto& d : dryDelay) d.reset();
    for (int c = 0; c < 2; ++c) { kDry[c].reset(); kOut[c].reset(); kDryHp[c].reset(); kOutHp[c].reset(); }
    pDry = pOut = 0.0; estSeconds = 0.0f;
    glideInit = false;
    engage = L.valid ? 1.0f : 0.0f;
    switchGain = 1.0f; switching = false; runningInit = false;
    origFade = pOriginal != nullptr && pOriginal->load() > 0.5f ? 1.0f : 0.0f;
    mixCur = 1.0f;
}

bool AutoSaturateAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo()) return false;
    return layouts.getMainInputChannelSet() == out;
}

// ── Learning ──────────────────────────────────────────────────────────────────
void AutoSaturateAudioProcessor::requestLearn()
{
    cancelSolve.store (true);
    gen.fetch_add (1);
    captureReset.store (true);
    captureReady.store (false);
    learnProgress.store (0.0f);
    heardSignal.store (false);
    phase.store (capturing);
    static_cast<SatWorker*> (worker.get())->wake.signal();
}

asat::Learned AutoSaturateAudioProcessor::getLearned() const
{
    const juce::SpinLock::ScopedLockType lk (learnLock);
    return shared;
}

void AutoSaturateAudioProcessor::setLearnedForTest (const asat::Learned& l)
{
    const juce::SpinLock::ScopedLockType lk (learnLock);
    shared = l; learnedAtLearn = l;
    sharedVersion.fetch_add (1);
    gen.fetch_add (1);
    phase.store (l.valid ? following : capturing);
    captureReset.store (true);
}

// Audio thread: first LEARN needs learnSeconds of real audio; after that it keeps a rolling followSeconds window.
void AutoSaturateAudioProcessor::captureLearning (const juce::AudioBuffer<float>& buffer, int numCh, int n)
{
    if (capture.empty() || captureReady.load()) return;
    const int ph = phase.load();
    if (ph == analysing) return;
    if (captureReset.exchange (false))
    {
        captureFrames.store (0); activeFrames = 0;
        if (ph == capturing) { heardSignal.store (false); learnProgress.store (0.0f); }
    }
    const size_t cap = capture.size() / 2;
    size_t frames = captureFrames.load();
    const float gate = asat::dbToGain (asat::silenceDb);
    bool heard = heardSignal.load();
    for (int i = 0; i < n && frames < cap; ++i)
    {
        const float l = buffer.getSample (0, i), r = buffer.getSample (numCh > 1 ? 1 : 0, i);
        const float a = std::max (std::abs (l), std::abs (r));
        if (a <= gate && (frames == 0 || ph == following)) continue;   // skip silence before (and, when following, inside)
        heard = true;
        capture[frames * 2] = l; capture[frames * 2 + 1] = r;
        ++frames;
        if (a > gate) ++activeFrames;
    }
    captureFrames.store (frames);
    if (ph == capturing) heardSignal.store (heard);
    const double need = (ph == capturing ? asat::learnSeconds : asat::followSeconds) * sr;
    if (ph == capturing) learnProgress.store ((float) juce::jlimit (0.0, 1.0, (double) activeFrames / need));
    if ((double) activeFrames >= need || frames >= cap)
    {
        captureGen = gen.load();
        captureReady.store (true);
        if (ph == capturing) { phase.store (analysing); learnProgress.store (1.0f); }
        if (! manualWorker) static_cast<SatWorker*> (worker.get())->wake.signal();
    }
}

bool AutoSaturateAudioProcessor::runWorkerNow()
{
    const int before = solveCount.load();
    workerTick();
    return solveCount.load() != before;
}

void AutoSaturateAudioProcessor::workerTick()
{
    cancelSolve.store (false);
    const Effective e = resolve();
    const auto req = requestFor (e);
    const juce::String key = settingsKey (e);

    if (captureReady.load())
    {
        const int myGen = captureGen;
        const bool firstLearn = phase.load() == analysing;
        const size_t frames = juce::jmin (captureFrames.load(), capture.size() / 2);
        std::vector<float> audio (capture.begin(), capture.begin() + (std::ptrdiff_t) (frames * 2));
        captureFrames.store (0); activeFrames = 0;
        captureReady.store (false);
        if (firstLearn)
        {
            auto l = asat::solve (audio, 2, sr, req, nullptr, &cancelSolve);
            if (gen.load() != myGen || cancelSolve.load()) return;
            learnAudio = std::move (audio);
            lastFollowFeatures = l.f; followFeaturesValid = true;
            const juce::SpinLock::ScopedLockType lk (learnLock);
            shared = l; learnedAtLearn = l;
            sharedVersion.fetch_add (1);
            phase.store (following);
            solvedKey = key; pendingKey = {};
            ++solveCount;
            return;
        }
        // follow: re-check on the latest window, keep the source type LEARN found, stay near what LEARN chose
        if (learnedAtLearn.valid && ! e.manualDrive)
        {
            auto feat = asat::measureFeatures (audio, 2, sr);
            if (feat.peakDb < asat::silenceDb) return;
            // only re-check when the sound has changed (louder / quieter, more or less low end or top end)
            const auto& prevF = lastFollowFeatures;
            const bool changed = ! followFeaturesValid || std::abs (feat.loudDb - prevF.loudDb) > 1.5f || std::abs (feat.lowFrac - prevF.lowFrac) > 0.08f
                               || std::abs (std::log ((feat.hiFrac + 1.0e-4f) / (prevF.hiFrac + 1.0e-4f))) > 0.4f || std::abs (feat.crestDb - prevF.crestDb) > 1.5f;
            if (! changed) return;
            lastFollowFeatures = feat; followFeaturesValid = true;
            asat::Learned known; known.f = feat; known.source = learnedAtLearn.source;
            auto rq = req; rq.guessDb = learnedAtLearn.driveDb + (feat.peakDb - learnedAtLearn.f.peakDb) * -1.0f;
            auto l = asat::solve (audio, 2, sr, rq, &known, &cancelSolve);
            if (gen.load() != myGen || cancelSolve.load() || ! l.valid) return;
            // compare like for like: at input level `env` the circuit gets driveDb + refDb - env, so driveDb + refDb
            const float was = learnedAtLearn.driveDb + learnedAtLearn.refDb, now = l.driveDb + l.refDb;
            l.driveDb = was + juce::jlimit (-asat::followRangeDb, asat::followRangeDb, now - was) - l.refDb;
            const juce::SpinLock::ScopedLockType lk (learnLock);
            l.source = learnedAtLearn.source;
            l.fromFollow = true;
            shared = l;
            sharedVersion.fetch_add (1);
            ++solveCount;
        }
        return;
    }

    // Settings changed after a LEARN: re-solve on what LEARN heard (once they've been still for 0.2 s).
    if (phase.load() == following && ! learnAudio.empty() && key != solvedKey)
    {
        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        if (key != pendingKey) { pendingKey = key; pendingSince = now; if (! manualWorker) return; }
        if (! manualWorker && now - pendingSince < 0.2) return;
        asat::Learned known;
        { const juce::SpinLock::ScopedLockType lk (learnLock); known = learnedAtLearn; }
        auto l = asat::solve (learnAudio, 2, sr, req, known.valid ? &known : nullptr, &cancelSolve);
        if (cancelSolve.load() || ! l.valid) return;
        const juce::SpinLock::ScopedLockType lk (learnLock);
        shared = l; learnedAtLearn = l;
        sharedVersion.fetch_add (1);
        solvedKey = key; pendingKey = {};
        ++solveCount;
    }
}

// ── Audio ─────────────────────────────────────────────────────────────────────
void AutoSaturateAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    const int numCh = juce::jmin (2, getTotalNumInputChannels(), getTotalNumOutputChannels(), buffer.getNumChannels());
    for (int c = numCh; c < buffer.getNumChannels(); ++c) buffer.clear (c, 0, n);
    if (numCh <= 0 || n <= 0) return;

    if (n > maxBlock)   // host sent more than it promised: do it in pieces
    {
        juce::MidiBuffer m;
        for (int pos = 0; pos < n; pos += maxBlock)
        {
            const int k = juce::jmin (maxBlock, n - pos);
            juce::AudioBuffer<float> sub (buffer.getArrayOfWritePointers(), numCh, pos, k);
            processBlock (sub, m);
        }
        return;
    }

    captureLearning (buffer, numCh, n);
    if (sharedVersion.load() != localVersion)
    {
        const juce::SpinLock::ScopedTryLockType lk (learnLock);
        if (lk.isLocked()) { L = shared; localVersion = sharedVersion.load(); }
    }

    const Effective e = resolve();
    const float blockSecs = (float) (n / sr);

    // Glide the learned values (a re-check never jumps; a new LEARN or a settings change moves at once, behind a fade).
    if (! glideInit && L.valid) { driveAt0 = L.driveDb + L.refDb; refDb = L.refDb; baseDrive = L.driveDb; matchLearned = L.matchDb; matchCur = L.matchDb; glideInit = true; }
    const bool settingsChanged = runningInit && (e.tone != running.tone || e.os != running.os || e.analog != running.analog
                                                 || e.lowProtect != running.lowProtect || e.flutter != running.flutter
                                                 || e.highEnd != running.highEnd || e.engine != running.engine);
    if (! runningInit) { running = e; runningInit = true; }
    if (settingsChanged && ! switching) switching = true;
    if (L.valid)
    {
        // What sets the sound is the drive the circuit gets at a given level: driveDb + refDb (see Engine). Glide that;
        // the reference itself only bounds the follower, so it can move at once. Downwards (cleaner) is quicker than up.
        const float step = asat::followGlideDbPerSec * blockSecs;
        const float t0 = L.driveDb + L.refDb;
        const bool jump = std::abs (t0 - driveAt0) > asat::followRangeDb * 2.0f || e.manualDrive;
        if (jump) driveAt0 = t0;
        else driveAt0 += juce::jlimit (-step * 20.0f, step * (L.fromFollow ? 1.0f : 20.0f), t0 - driveAt0);   // a follow re-check creeps up at 0.5 dB/s
        refDb = L.refDb;
        baseDrive = driveAt0 - refDb;
        matchLearned += jump ? (L.matchDb - matchLearned) : juce::jlimit (-step * 2.0f, step * 2.0f, L.matchDb - matchLearned);
    }

    // Dry, lined up with the wet path
    for (int c = 0; c < 2; ++c)
    {
        const float* in = buffer.getReadPointer (juce::jmin (c, numCh - 1));
        float* d = dryBuf.getWritePointer (c);
        for (int i = 0; i < n; ++i) d[i] = dryDelay[(size_t) c].process (in[i]);
    }
    float inPk = 0.0f, inSq = 0.0f;
    for (int c = 0; c < numCh; ++c)
        for (int i = 0; i < n; ++i) { const float v = dryBuf.getSample (c, i); inPk = std::max (inPk, std::abs (v)); inSq += v * v; }

    // Wet
    asat::Engine::Settings s;
    s.tone = running.tone; s.analog = running.analog; s.os = running.os; s.lowProtect = running.lowProtect; s.flutter = running.flutter;
    s.engine = running.engine; s.highEnd = running.highEnd; s.amount = e.amount;
    s.follow = ! e.manualDrive; s.driveDb = e.manualDrive ? e.manualDb : baseDrive; s.followRefDb = refDb;
    s.eqDepth = asat::eqDepthFor (e.amount, running.engine);
    s.density = asat::densityFor (e.amount, running.engine);
    if (e.amount < 0.005f && ! e.manualDrive) s.driveDb = -30.0f;
    const bool active = L.valid || e.manualDrive;
    float* io[2] = { buffer.getWritePointer (0), buffer.getWritePointer (numCh > 1 ? 1 : 0) };
    if (numCh < 2) { io[1] = dryBuf.getWritePointer (1); std::copy (buffer.getReadPointer (0), buffer.getReadPointer (0) + n, io[1]); }
    engine.process (io, n, s);
    mDriveDb.store (active ? engine.lastDriveDb() : -100.0f);

    // Mix, engage / switch fades, match, original, ceiling
    const float matchTarget = e.match ? (estSeconds > 2.0f ? (float) (10.0 * std::log10 ((pDry + 1.0e-12) / (pOut + 1.0e-12))) : matchLearned) : 0.0f;
    const float mStep = 1.0f * blockSecs;   // 1 dB/s
    matchCur += juce::jlimit (-mStep, mStep, juce::jlimit (-12.0f, 12.0f, matchTarget) - matchCur);
    if (! e.match) matchCur = 0.0f;
    const float mG = asat::dbToGain (matchCur);
    const float mixT = e.mix;
    float outPk = 0.0f, outSq = 0.0f;
    const float gate = asat::dbToGain (-60.0f);
    int sw = scopeWrite.load();
    for (int i = 0; i < n; ++i)
    {
        if (active && engage < 1.0f) engage = std::min (1.0f, engage + engageStep);
        if (switching)
        {
            switchGain -= switchStep;
            if (switchGain <= 0.0f)
            {
                switchGain = 0.0f; switching = false; running = e;   // the new settings run from the next block
            }
        }
        else if (switchGain < 1.0f) switchGain = std::min (1.0f, switchGain + switchStep);
        mixCur += 0.002f * (mixT - mixCur);
        const float wAmt = (active ? engage : 0.0f) * switchGain * mixCur;
        const float of = e.original ? 1.0f : 0.0f;
        origFade += (of - origFade) * 0.003f;
        float monoIn = 0.0f, monoOut = 0.0f;
        double kd = 0.0, ko = 0.0;
        for (int c = 0; c < numCh; ++c)
        {
            const float dry = dryBuf.getSample (c, i);
            float y = dry + (io[c][i] - dry) * wAmt;
            // live loudness estimate (K-weighted-ish, 3 s) before the match gain
            const float a = kDryHp[c].process (kDry[c].process (dry)), b = kOutHp[c].process (kOut[c].process (y));
            kd += (double) a * a; ko += (double) b * b;
            y *= 1.0f + (mG - 1.0f) * wAmt;           // match only scales what the wet part changed
            y = y + (dry - y) * origFade;
            const float ay = std::abs (y), t = 0.944f;   // peak-safe ceiling: soft above -0.5 dBFS, never past 0 dBFS
            if (ay > t) y = std::copysign (t + (1.0f - t) * std::tanh ((ay - t) / (1.0f - t)), y);
            io[c][i] = y;
            outPk = std::max (outPk, ay); outSq += y * y;
            monoIn += dry; monoOut += y;
        }
        if (std::sqrt (kd) > gate)
        {
            pDry = matchCoef * pDry + (1.0 - matchCoef) * kd;
            pOut = matchCoef * pOut + (1.0 - matchCoef) * ko;
            estSeconds += (float) (1.0 / sr);
        }
        scopeIn[(size_t) sw].store (monoIn / (float) numCh, std::memory_order_relaxed);
        scopeOut[(size_t) sw].store (monoOut / (float) numCh, std::memory_order_relaxed);
        if (++sw >= scopeSize) sw = 0;
    }
    if (settingsChanged || switching) { estSeconds = 0.0f; pDry = pOut = 0.0; }
    scopeWrite.store (sw);
    if (! switching && switchGain >= 1.0f) running = e;
    mInPeak.store (inPk); mOutPeak.store (outPk);
    mInRms.store (std::sqrt (inSq / (float) (n * numCh)));
    mOutRms.store (std::sqrt (outSq / (float) (n * numCh)));
    mMatchDb.store (matchCur);
    mEngage.store (active ? engage : 0.0f);
}

// ── State ─────────────────────────────────────────────────────────────────────
void AutoSaturateAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("engine", engineVersion.load(), nullptr);
    state.removeChild (state.getChildWithName ("Learned"), nullptr);
    state.appendChild (getLearned().toTree(), nullptr);
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, destData);
}

void AutoSaturateAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));
    if (! xml || ! xml->hasTagName (apvts.state.getType())) return;
    auto tree = juce::ValueTree::fromXml (*xml);
    const auto learnedTree = tree.getChildWithName ("Learned");
    const auto l = asat::Learned::fromTree (learnedTree);
    tree.removeChild (learnedTree, nullptr);
    // No "engine" in the state = saved by 1.0: it keeps the 1.0 engine, so it sounds exactly as it did.
    const int eng = juce::jlimit (1, asat::currentEngine, (int) tree.getProperty ("engine", 1));
    tree.setProperty ("engine", eng, nullptr);
    engineVersion.store (eng);
    apvts.replaceState (tree);

    // A saved, learned session comes back exactly as it was: it never re-learns by itself (it does keep following).
    const juce::SpinLock::ScopedLockType lk (learnLock);
    shared = l; learnedAtLearn = l;
    sharedVersion.fetch_add (1);
    gen.fetch_add (1);
    cancelSolve.store (true);
    solvedKey = settingsKey (resolve()); pendingKey = {};
    if (l.valid) { phase.store (following); learnProgress.store (1.0f); }
    else         { phase.store (capturing); }
    captureReset.store (true);
    captureReady.store (false);
}

void AutoSaturateAudioProcessor::setEngine (int v)
{
    v = juce::jlimit (1, asat::currentEngine, v);
    if (v == engineVersion.load()) return;
    engineVersion.store (v);
    apvts.state.setProperty ("engine", v, nullptr);
    updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
    requestLearn();   // the engines follow the level differently: hear the sound again
}

juce::AudioProcessorEditor* AutoSaturateAudioProcessor::createEditor() { return new AutoSaturateAudioProcessorEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new AutoSaturateAudioProcessor(); }
