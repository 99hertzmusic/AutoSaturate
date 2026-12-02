#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_dsp/juce_dsp.h>
#include "PluginProcessor.h"

class HardwareLookAndFeel;

// One lamp key bound to a bool parameter. A locked key opens the upgrade panel instead.
class ParamKey : public juce::TextButton
{
public:
    ParamKey (juce::RangedAudioParameter& param, const juce::String& label);
    void setLocked (bool l);
    void showValue (bool on);                         // the value that actually runs
    std::function<void()> onLockedClick;
    bool locked = false;
private:
    void clicked() override;
    juce::ParameterAttachment attachment;
    bool value = false;
};

// Dial that can be padlocked: a click on a locked dial opens the upgrade panel instead of turning it.
class Dial : public juce::Slider
{
public:
    bool locked = false;
    std::function<void()> onLockedClick;
    void mouseDown (const juce::MouseEvent& e) override        { if (locked) { if (onLockedClick) onLockedClick(); return; } Slider::mouseDown (e); }
    void mouseDrag (const juce::MouseEvent& e) override        { if (! locked) Slider::mouseDrag (e); }
    void mouseUp (const juce::MouseEvent& e) override          { if (! locked) Slider::mouseUp (e); }
    void mouseDoubleClick (const juce::MouseEvent& e) override { if (! locked) Slider::mouseDoubleClick (e); }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override { if (! locked) Slider::mouseWheelMove (e, w); }
};

// Upgrade panel: what the upgrade adds, start the 7-day trial, paste a key, or get it.
class ProPanel : public juce::Component
{
public:
    explicit ProPanel (AutoSaturateAudioProcessor& p);
    void show (const juce::String& reason);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent& e) override;   // click outside the card closes it
    void licenceChanged();
    std::function<void()> onLicenceChanged;
    void setMessage (const juce::String& text, bool isError);
private:
    void refresh();
    void licenceResult (const juce::String& error, const juce::String& okMessage);
    juce::Rectangle<int> card() const;
    AutoSaturateAudioProcessor& proc;
    juce::String reason, message;
    bool messageIsError = false, busy = false;
    juce::TextEditor emailBox, keyBox;
    juce::ToggleButton subscribe { "Send me tips and offers" };
    juce::TextButton trialButton { "START 7-DAY FREE TRIAL" }, unlockButton { "UNLOCK" },
                     buyButton { "GET THE UPGRADE" }, closeButton { "CLOSE" },
                     activateButton { "ACTIVATE THIS COMPUTER" }, moveButton { "MOVE TO ANOTHER COMPUTER" };
};

// The one big screen: VU meter (in + out needles) | the sound with the harmonics being added glowing on top,
// harmonic bars | the circuit, glowing with the drive.
class SatDisplay : public juce::Component, public juce::TooltipClient
{
public:
    explicit SatDisplay (AutoSaturateAudioProcessor& p);
    void paint (juce::Graphics&) override;
    juce::String getTooltip() override;
    void mouseMove (const juce::MouseEvent&) override { lastMouse = getMouseXYRelative(); }
    void tick();                                  // 30 Hz: meters, spectrum, ballistics
    juce::Rectangle<int> vuArea() const      { return { 0, 0, 250, getHeight() }; }
    juce::Rectangle<int> circuitArea() const { return { getWidth() - 210, 0, 210, getHeight() }; }
    juce::Rectangle<int> specArea() const    { return { 250, 0, getWidth() - 460, getHeight() }; }

    // what the screen shows (set by the editor)
    AutoSaturateAudioProcessor::Effective eff;
    asat::Learned learned;
    bool active = false, learning = false;
    float learnProgress = 0.0f;
private:
    void paintVu (juce::Graphics&, juce::Rectangle<float>);
    void paintSpectrum (juce::Graphics&, juce::Rectangle<float>);
    void paintCircuit (juce::Graphics&, juce::Rectangle<float>);
    AutoSaturateAudioProcessor& proc;
    juce::dsp::FFT fft { 11 };
    std::vector<float> win, bufIn, bufOut, bufAdd;
    static constexpr int bands = 96;
    std::array<float, bands> specIn {}, specOut {}, specAdd {};   // smoothed dB per band (specAdd: output minus input)
    std::array<float, 8> harm {};                      // smoothed H2..H7 (dB)
    float vuIn = 0, vuOut = 0, vuInVel = 0, vuOutVel = 0;   // needle positions (VU dB) + velocities
    float inDbS = -100, outDbS = -100;                // slow loudness for "OUT vs IN"
    float glow = 0.0f, reel = 0.0f, driveShown = 0.0f, flicker = 0.0f;
    juce::Point<int> lastMouse;
    juce::Random rng { 7 };
public:
    float outVsInDb() const { return (inDbS > -60.0f && outDbS > -60.0f) ? outDbS - inDbS : 0.0f; }
    float shownDrive() const { return driveShown; }
};

class AutoSaturateAudioProcessorEditor : public juce::AudioProcessorEditor,
                                         public juce::Timer   // public: the tests tick it
{
public:
    explicit AutoSaturateAudioProcessorEditor (AutoSaturateAudioProcessor&);
    ~AutoSaturateAudioProcessorEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void timerCallback() override;
    void openPro (const juce::String& reason) { proPanel.show (reason); }
    juce::PopupMenu buildOversamplingMenu();   // tests build it without showing it

private:
    void renderBackground();
    void updateLocks();
    void showOversamplingMenu();

    AutoSaturateAudioProcessor& proc;
    std::unique_ptr<HardwareLookAndFeel> laf;
    juce::TooltipWindow tooltips { this, 500 };

    juce::TextButton learnButton { "LEARN" };
    SatDisplay display;
    juce::OwnedArray<juce::TextButton> toneKeys;
    ParamKey analogKey, flutterKey, autoKey, matchKey, lowKey, originalKey, highKey;
    Dial amount, drive, mix;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> amountAtt, driveAtt, mixAtt;
    juce::TextButton osButton;
    juce::TextButton licenceButton;
    ProPanel proPanel;

    juce::Image background;
    juce::Rectangle<int> ledArea, secTone, secAmount, secDrive, secOut;
    juce::String ledLabel, ledText, ledRightLabel, ledRightText;
    bool ledWarn = false;
    float ledProgress = -1.0f;
    int seenLicenceVersion = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AutoSaturateAudioProcessorEditor)
};
