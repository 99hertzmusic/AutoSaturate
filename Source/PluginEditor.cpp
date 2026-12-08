// AutoSaturate – UI (99Hertz hardware look: brushed panel, knurled dials, lit keys, LED screens, a VU meter)
#include "PluginEditor.h"
#include "BinaryData.h"
#include <cmath>

#if JucePlugin_Build_Standalone
 #include <juce_audio_utils/juce_audio_utils.h>
 #include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>
#endif

using APP = AutoSaturateAudioProcessor;

namespace Pal
{
    static const juce::Colour panelTop  { 0xff202124 };
    static const juce::Colour panelBot  { 0xff141517 };
    static const juce::Colour screen    { 0xff060707 };
    static const juce::Colour silk      { 0xffe4e5e7 };
    static const juce::Colour silkMid   { 0xffb4b7bc };
    static const juce::Colour silkLo    { 0xff7d8086 };
    static const juce::Colour lampOff   { 0xff3a3b3f };
    static const juce::Colour accent    { 0xffe8743b };   // AutoSaturate hot copper
    static const juce::Colour warn      { 0xffff5a3c };   // trial ended / errors
    static const juce::Colour level     { 0xfff4f1e6 };
}

// ── Fonts (embedded, OFL: Barlow Condensed + Share Tech Mono) ────────────────
namespace Fonts
{
    static juce::Typeface::Ptr load (const char* data, int size) { return juce::Typeface::createSystemTypefaceFor (data, (size_t) size); }
    static juce::Typeface::Ptr bold()  { static auto t = load (BinaryData::BarlowCondensedBold_ttf,     BinaryData::BarlowCondensedBold_ttfSize);     return t; }
    static juce::Typeface::Ptr semi()  { static auto t = load (BinaryData::BarlowCondensedSemiBold_ttf, BinaryData::BarlowCondensedSemiBold_ttfSize); return t; }
    static juce::Typeface::Ptr med()   { static auto t = load (BinaryData::BarlowCondensedMedium_ttf,   BinaryData::BarlowCondensedMedium_ttfSize);   return t; }
    static juce::Typeface::Ptr mono()  { static auto t = load (BinaryData::ShareTechMonoRegular_ttf,    BinaryData::ShareTechMonoRegular_ttfSize);    return t; }
    static juce::Font make (juce::Typeface::Ptr t, float size, float spacing = 0.0f)
    {
        return juce::Font (juce::FontOptions (t).withPointHeight (size).withKerningFactor (spacing));
    }
    static juce::Font silkBold (float s, float sp = 0.2f)  { return make (bold(), s, sp); }
    static juce::Font silkSemi (float s, float sp = 0.16f) { return make (semi(), s, sp); }
    static juce::Font silkMed  (float s, float sp = 0.14f) { return make (med(), s, sp); }
    static juce::Font led      (float s, float sp = 0.06f) { return make (mono(), s, sp); }
}

static float textWidth (const juce::Font& f, const juce::String& t)
{
    juce::GlyphArrangement ga; ga.addLineOfText (f, t, 0, 0);
    return ga.getBoundingBox (0, -1, true).getWidth();
}

static void glowText (juce::Graphics& g, const juce::String& t, juce::Rectangle<float> r, juce::Justification j, juce::Colour c)
{
    g.setColour (c.withAlpha (0.18f));
    for (auto d : { juce::Point<float> (-1.0f, 0.0f), { 1.0f, 0.0f }, { 0.0f, -1.0f }, { 0.0f, 1.0f } })
        g.drawText (t, r.translated (d.x, d.y), j, false);
    g.setColour (c);
    g.drawText (t, r, j, false);
}

static void glowPath (juce::Graphics& g, const juce::Path& p, juce::Colour c, float w)
{
    g.setColour (c.withAlpha (0.12f)); g.strokePath (p, juce::PathStrokeType (w * 4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (c.withAlpha (0.25f)); g.strokePath (p, juce::PathStrokeType (w * 2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (c);                   g.strokePath (p, juce::PathStrokeType (w,        juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

static void drawScreen (juce::Graphics& g, juce::Rectangle<float> r, float rad = 5.0f)
{
    g.setColour (juce::Colours::white.withAlpha (0.09f));
    g.fillRoundedRectangle (r.translated (0, 1.0f), rad);
    g.setColour (Pal::screen);
    g.fillRoundedRectangle (r, rad);
    g.setGradientFill (juce::ColourGradient (juce::Colours::black, 0, r.getY(), juce::Colours::transparentBlack, 0, r.getY() + 10.0f, false));
    g.fillRoundedRectangle (r, rad);
    g.setColour (juce::Colours::black);
    g.drawRoundedRectangle (r, rad, 1.0f);
}

static void drawScrew (juce::Graphics& g, juce::Point<float> c, float angle)
{
    const float R = 7.0f;
    juce::ColourGradient gr (juce::Colour (0xff7a7c81), c.x - 1.5f, c.y - 2.5f, juce::Colour (0xff1c1d1f), c.x + R, c.y + R, true);
    gr.addColour (0.6, juce::Colour (0xff3b3c40));
    g.setColour (juce::Colours::black.withAlpha (0.8f));
    g.fillEllipse (c.x - R, c.y - R + 1.0f, 2 * R, 2 * R);
    g.setGradientFill (gr);
    g.fillEllipse (c.x - R, c.y - R, 2 * R, 2 * R);
    juce::Path slot;
    slot.addRoundedRectangle (-5.0f, -1.0f, 10.0f, 2.0f, 1.0f);
    g.setColour (juce::Colour (0xff101012));
    g.fillPath (slot, juce::AffineTransform::rotation (angle).translated (c));
}

static void padlock (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c)
{
    auto body = r.removeFromBottom (r.getHeight() * 0.58f);
    juce::Path shackle;
    shackle.addCentredArc (body.getCentreX(), body.getY(), body.getWidth() * 0.3f, r.getHeight() * 0.85f, 0,
                           -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, true);
    g.setColour (c);
    g.strokePath (shackle, juce::PathStrokeType (1.4f));
    g.fillRoundedRectangle (body, 1.5f);
}

static constexpr float dialStart = juce::MathConstants<float>::pi * 1.25f, dialEnd = juce::MathConstants<float>::pi * 2.75f;

// ── LookAndFeel: knurled dials + hardware keys ───────────────────────────────
class HardwareLookAndFeel : public juce::LookAndFeel_V4
{
public:
    HardwareLookAndFeel()
    {
        setColourScheme (juce::LookAndFeel_V4::getDarkColourScheme());
        setColour (juce::PopupMenu::backgroundColourId, Pal::panelTop);
        setColour (juce::PopupMenu::textColourId, Pal::silk);
        setColour (juce::PopupMenu::headerTextColourId, Pal::silkLo);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, Pal::accent.withAlpha (0.22f));
        setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
        setColour (juce::TooltipWindow::backgroundColourId, juce::Colour (0xf0101113));
        setColour (juce::TooltipWindow::textColourId, Pal::silk);
        setColour (juce::TooltipWindow::outlineColourId, Pal::accent.withAlpha (0.5f));
    }
    juce::Font getPopupMenuFont() override { return Fonts::silkSemi (15.0f, 0.06f); }
    juce::Rectangle<int> getTooltipBounds (const juce::String& text, juce::Point<int> pos, juce::Rectangle<int> parent) override
    {
        const auto f = Fonts::silkMed (14.0f, 0.02f);
        const int w = juce::jmin (360, (int) textWidth (f, text) + 22);
        const int lines = (int) std::ceil ((textWidth (f, text) + 22) / 360.0f);
        const int h = 10 + 17 * juce::jmax (1, lines);
        return juce::Rectangle<int> (pos.x > parent.getCentreX() ? pos.x - (w + 12) : pos.x + 24,
                                     pos.y > parent.getCentreY() ? pos.y - (h + 6) : pos.y + 6, w, h).constrainedWithin (parent);
    }
    void drawTooltip (juce::Graphics& g, const juce::String& text, int w, int h) override
    {
        g.setColour (findColour (juce::TooltipWindow::backgroundColourId)); g.fillRoundedRectangle (0, 0, (float) w, (float) h, 5.0f);
        g.setColour (findColour (juce::TooltipWindow::outlineColourId)); g.drawRoundedRectangle (0.5f, 0.5f, w - 1.0f, h - 1.0f, 5.0f, 1.0f);
        g.setColour (Pal::silk); g.setFont (Fonts::silkMed (14.0f, 0.02f));
        g.drawFittedText (text, juce::Rectangle<int> (11, 5, w - 22, h - 10), juce::Justification::centredLeft, 4);
    }

    const juce::Image& knobBody (int D)
    {
        auto& img = bodies[D];
        if (img.isValid()) return img;
        const float sc = 2.0f;
        img = juce::Image (juce::Image::ARGB, (int) (D * sc), (int) (D * sc) + (int) (D * 0.2f * sc), true);
        juce::Graphics g (img);
        g.addTransform (juce::AffineTransform::scale (sc));
        const float R = D * 0.5f;
        const juce::Point<float> c (R, R);
        const float rs = R * 0.705f, rc = R * 0.564f;
        for (int i = 0; i < 6; ++i)
        {
            g.setColour (juce::Colours::black.withAlpha (0.10f));
            const float e = rs + i * 1.2f;
            g.fillEllipse (c.x - e, c.y - e + R * 0.14f, 2 * e, 2 * e);
        }
        juce::Path skirt; skirt.addEllipse (c.x - rs, c.y - rs, 2 * rs, 2 * rs);
        g.setColour (juce::Colour (0xff0d0d0f)); g.fillPath (skirt);
        g.setColour (juce::Colour (0xff303135));
        for (int k = 0; k < 60; ++k)
        {
            juce::Path w;
            const float a0 = k * juce::MathConstants<float>::twoPi / 60.0f, a1 = a0 + juce::MathConstants<float>::twoPi / 120.0f;
            w.addPieSegment (c.x - rs, c.y - rs, 2 * rs, 2 * rs, a0, a1, 0.0f);
            g.fillPath (w);
        }
        g.setColour (juce::Colour (0xff050506)); g.drawEllipse (c.x - rs, c.y - rs, 2 * rs, 2 * rs, 1.0f);
        juce::ColourGradient sh (juce::Colours::white.withAlpha (0.16f), 0, c.y - rs, juce::Colours::black.withAlpha (0.42f), 0, c.y + rs, false);
        sh.addColour (0.38, juce::Colours::transparentWhite);
        g.setGradientFill (sh); g.fillPath (skirt);
        juce::ColourGradient cg (juce::Colour (0xff404145), c.x, c.y - rc * 0.48f, juce::Colour (0xff17181a), c.x, c.y + rc * 1.1f, true);
        cg.addColour (0.52, juce::Colour (0xff26272a));
        g.setGradientFill (cg);
        g.fillEllipse (c.x - rc, c.y - rc, 2 * rc, 2 * rc);
        g.setColour (juce::Colours::white.withAlpha (0.2f));
        g.drawEllipse (c.x - rc + 0.5f, c.y - rc + 0.5f, 2 * rc - 1.0f, 2 * rc - 1.0f, 0.6f);
        g.setColour (juce::Colour (0xff08080a));
        g.drawEllipse (c.x - rc, c.y - rc, 2 * rc, 2 * rc, 1.0f);
        return img;
    }

    void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                           float startAngle, float endAngle, juce::Slider& s) override
    {
        const int D = juce::jmin (w, h);
        const float R = D * 0.5f;
        const juce::Point<float> c ((float) x + w * 0.5f, (float) y + R);
        const auto& props = s.getProperties();
        if (props.contains ("displayPos")) pos = (float) props["displayPos"];
        const int steps = (int) props.getWithDefault ("steps", 0);
        const bool locked = (bool) props.getWithDefault ("locked", false);
        const float angle = startAngle + juce::jlimit (0.0f, 1.0f, pos) * (endAngle - startAngle);
        if (locked) g.beginTransparencyLayer (0.55f);

        const int ticks = steps > 1 ? steps - 1 : 10;
        for (int k = 0; k <= ticks; ++k)
        {
            const float a = startAngle + k * (endAngle - startAngle) / ticks;
            const float sx = std::sin (a), sy = -std::cos (a);
            const bool strong = steps > 1 || k == 0 || k == ticks;
            g.setColour (juce::Colour (0xffd4d6da).withAlpha (strong ? 0.9f : 0.55f));
            g.drawLine (c.x + sx * R * 0.86f, c.y + sy * R * 0.86f, c.x + sx * R * 0.99f, c.y + sy * R * 0.99f, steps > 1 ? 1.6f : 1.3f);
        }
        {
            juce::Path arc;
            arc.addCentredArc (c.x, c.y, R * 0.79f, R * 0.79f, 0, startAngle, angle, true);
            g.setColour (Pal::accent.withAlpha (0.25f));
            g.strokePath (arc, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (Pal::accent);
            g.strokePath (arc, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        const auto& body = knobBody (D);
        g.drawImage (body, juce::Rectangle<float> (c.x - R, c.y - R, (float) D, (float) body.getHeight() / 2.0f));

        const float rc = R * 0.564f;
        const float sx = std::sin (angle), sy = -std::cos (angle);
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.drawLine (c.x + sx * rc * 0.2f, c.y + sy * rc * 0.2f + 1.0f, c.x + sx * rc * 0.88f, c.y + sy * rc * 0.88f + 1.0f, D * 0.045f);
        g.setColour (juce::Colour (0xfff4f4f1));
        g.drawLine (c.x + sx * rc * 0.2f, c.y + sy * rc * 0.2f, c.x + sx * rc * 0.88f, c.y + sy * rc * 0.88f, D * 0.045f);
        if (locked)
        {
            g.endTransparencyLayer();
            // padlock badge on the cap
            auto badge = juce::Rectangle<float> (c.x - 9.0f, c.y - 10.0f, 18.0f, 20.0f);
            g.setColour (juce::Colour (0xff17181a).withAlpha (0.85f));
            g.fillEllipse (c.x - 11.0f, c.y - 11.0f, 22.0f, 22.0f);
            padlock (g, badge.reduced (3.5f, 3.0f), Pal::silk);
        }
    }

    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down) override
    {
        if (b.getProperties().contains ("pill"))
        {
            auto r = b.getLocalBounds().toFloat().reduced (0.5f);
            const bool warnCol = (bool) b.getProperties()["warn"];
            const auto c = warnCol ? Pal::warn : Pal::accent;
            g.setColour (c.withAlpha (over ? 0.22f : 0.12f));
            g.fillRoundedRectangle (r, r.getHeight() / 2);
            g.setColour (c.withAlpha (0.7f));
            g.drawRoundedRectangle (r, r.getHeight() / 2, 1.0f);
            return;
        }
        auto r = b.getLocalBounds().toFloat().reduced (1.0f).withTrimmedBottom (3.0f);
        const bool on = b.getToggleState() || down;
        if (on) r.translate (0.0f, 2.0f);
        const float rad = 6.0f;
        g.setColour (juce::Colours::black);
        g.fillRoundedRectangle (r.translated (0.0f, on ? 1.0f : 3.0f), rad);
        g.setGradientFill (juce::ColourGradient (juce::Colour (over ? 0xff34353a : 0xff2e2f33), 0, r.getY(),
                                                 juce::Colour (0xff1c1d20), 0, r.getBottom(), false));
        g.fillRoundedRectangle (r, rad);
        g.setColour (juce::Colours::white.withAlpha (0.13f));
        g.drawLine (r.getX() + rad, r.getY() + 1.0f, r.getRight() - rad, r.getY() + 1.0f, 1.0f);
        g.setColour (juce::Colour (0xff050506));
        g.drawRoundedRectangle (r, rad, 1.0f);
    }

    void drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool down) override
    {
        if (b.getProperties().contains ("pill"))
        {
            const bool warnCol = (bool) b.getProperties()["warn"];
            g.setFont (Fonts::led (11.5f, 0.1f));
            g.setColour (warnCol ? Pal::warn : Pal::accent);
            g.drawText (b.getButtonText(), b.getLocalBounds(), juce::Justification::centred);
            return;
        }
        const bool locked = (bool) b.getProperties().getWithDefault ("locked", false);
        const bool on  = b.getToggleState() && ! locked;
        const bool lockedOn = locked && (bool) b.getProperties().getWithDefault ("lockedOn", false);   // locked, but on (e.g. TRUE PEAK in free)
        const bool lit = on || ((bool) b.getProperties().getWithDefault ("lit", false) && ! locked) || lockedOn;
        auto r = b.getLocalBounds().toFloat().reduced (1.0f).withTrimmedBottom (3.0f);
        if (on || down) r.translate (0.0f, 2.0f);
        const bool small = r.getHeight() < 34.0f;

        const float lw = small ? 20.0f : 30.0f, lh = small ? 3.0f : 4.0f;
        auto lamp = juce::Rectangle<float> (r.getCentreX() - lw / 2, r.getY() + (small ? 6.0f : 9.0f), lw, lh);
        if (lit)
        {
            g.setColour (Pal::accent.withAlpha (lockedOn ? 0.12f : 0.25f));
            g.fillRoundedRectangle (lamp.expanded (3.0f, 2.5f), 3.0f);
            g.setColour (Pal::accent.withAlpha (lockedOn ? 0.6f : 1.0f));
        }
        else g.setColour (Pal::lampOff);
        g.fillRoundedRectangle (lamp, lh / 2);

        if (locked)
            padlock (g, { r.getRight() - 17.0f, r.getY() + 6.0f, 9.0f, 11.0f }, Pal::silkLo);
        g.setFont (Fonts::silkSemi (small ? 12.0f : 14.5f, 0.14f));
        g.setColour (on ? juce::Colour (0xfff2f2ef) : Pal::silkMid.withAlpha (b.isEnabled() ? 1.0f : 0.5f));
        g.drawText (b.getButtonText(), r.withTrimmedTop (lamp.getBottom() - r.getY()), juce::Justification::centred);
    }

private:
    std::map<int, juce::Image> bodies;
};

// ── ProPanel ──────────────────────────────────────────────────────────────────
static void styleBox (juce::TextEditor& t, const juce::String& placeholder)
{
    t.setColour (juce::TextEditor::backgroundColourId, Pal::screen);
    t.setColour (juce::TextEditor::textColourId, Pal::accent);
    t.setColour (juce::TextEditor::outlineColourId, Pal::lampOff);
    t.setColour (juce::TextEditor::focusedOutlineColourId, Pal::accent);
    t.setColour (juce::CaretComponent::caretColourId, Pal::accent);
    t.setFont (Fonts::led (15.0f, 0.02f));
    t.setTextToShowWhenEmpty (placeholder, Pal::silkLo);
    t.setIndents (10, 10);
    t.setSelectAllWhenFocused (true);
}

ProPanel::ProPanel (AutoSaturateAudioProcessor& p) : proc (p)
{
    styleBox (emailBox, "you@email.com");
    styleBox (keyBox, "99HZ-...");
    subscribe.setColour (juce::ToggleButton::textColourId, Pal::silkMid);
    subscribe.setColour (juce::ToggleButton::tickColourId, Pal::accent);
    subscribe.setColour (juce::ToggleButton::tickDisabledColourId, Pal::silkLo);
    for (auto* c : std::initializer_list<juce::Component*> { &emailBox, &keyBox, &subscribe, &trialButton, &unlockButton, &buyButton, &closeButton,
                                                             &activateButton, &moveButton })
        addAndMakeVisible (c);
    activateButton.getProperties().set ("lit", true);
    buyButton.getProperties().set ("lit", true);
    trialButton.getProperties().set ("lit", true);

    closeButton.onClick = [this] { setVisible (false); };
    buyButton.onClick = []
    {
        juce::URL (asat::buyUrl).launchInDefaultBrowser();
    };
    // UNLOCK: a trial key is saved at once; a pro key activates this computer first (needs the internet once).
    unlockButton.onClick = [this]
    {
        busy = true; message = "ACTIVATING..."; messageIsError = false; refresh();
        juce::Component::SafePointer<ProPanel> safe (this);
        proc.licence.unlock (keyBox.getText(), [safe] (hz::LicenceInfo info, juce::String error)
        {
            if (safe == nullptr) return;
            if (error.isEmpty() && info.unlocked()) safe->keyBox.clear();
            safe->licenceResult (error, info.kind == hz::LicenceInfo::pro ? "UPGRADE UNLOCKED. THANK YOU!" : "UPGRADE TRIAL UNLOCKED");
        });
    };
    activateButton.onClick = [this]
    {
        busy = true; message = "ACTIVATING..."; messageIsError = false; refresh();
        juce::Component::SafePointer<ProPanel> safe (this);
        proc.licence.activate ([safe] (hz::LicenceInfo, juce::String error)
        {
            if (safe != nullptr) safe->licenceResult (error, "ACTIVATED. THANK YOU!");
        });
    };
    moveButton.onClick = [this]
    {
        busy = true; message = "MOVING..."; messageIsError = false; refresh();
        juce::Component::SafePointer<ProPanel> safe (this);
        proc.licence.deactivate ([safe] (hz::LicenceInfo, juce::String error)
        {
            if (safe != nullptr) safe->licenceResult (error, "DONE. PASTE YOUR KEY ON THE OTHER COMPUTER");
        });
    };
    trialButton.onClick = [this]
    {
        const auto email = emailBox.getText().trim();
        if (! email.containsChar ('@') || ! email.fromFirstOccurrenceOf ("@", false, false).containsChar ('.'))
        {
            message = "ENTER YOUR EMAIL TO START THE TRIAL"; messageIsError = true; refresh(); return;
        }
        busy = true; message = "STARTING YOUR TRIAL..."; messageIsError = false; refresh();
        juce::Component::SafePointer<ProPanel> safe (this);
        proc.licence.requestTrial (email, subscribe.getToggleState(), [safe] (hz::LicenceInfo info, juce::String error)
        {
            if (safe == nullptr) return;
            safe->busy = false;
            if (info.unlocked())
            {
                safe->proc.setLicenceInfo (info);
                safe->message = "UPGRADE UNLOCKED FOR 7 DAYS. YOUR KEY IS ON ITS WAY BY EMAIL.";
                safe->messageIsError = false;
                if (safe->onLicenceChanged) safe->onLicenceChanged();
            }
            else { safe->message = error.toUpperCase(); safe->messageIsError = true; }
            safe->refresh();
        });
    };
}

// After any licence request: re-read what's saved (the truth for this instance), then say how it went.
void ProPanel::licenceResult (const juce::String& error, const juce::String& okMessage)
{
    busy = false;
    proc.setLicenceInfo (proc.licence.check());
    message = error.isNotEmpty() ? error.toUpperCase() : okMessage;
    messageIsError = error.isNotEmpty();
    if (onLicenceChanged) onLicenceChanged();
    refresh();
}

void ProPanel::setMessage (const juce::String& text, bool isError)
{
    message = text; messageIsError = isError;
    refresh();
}

void ProPanel::licenceChanged()
{
    if (isVisible()) refresh();
}

void ProPanel::show (const juce::String& why)
{
    reason = why; message = {}; messageIsError = false;
    refresh();
    setVisible (true);
    toFront (true);
}

juce::Rectangle<int> ProPanel::card() const { return getLocalBounds().withSizeKeepingCentre (600, 456); }

void ProPanel::refresh()
{
    const auto k = proc.licenceInfo.kind;
    const bool canTrial = k == hz::LicenceInfo::none || k == hz::LicenceInfo::invalid;
    const bool isPro = k == hz::LicenceInfo::pro;
    const bool needsAct = k == hz::LicenceInfo::needsActivation;
    emailBox.setVisible (canTrial); subscribe.setVisible (canTrial); trialButton.setVisible (canTrial);
    keyBox.setVisible (! isPro && ! needsAct); unlockButton.setVisible (! isPro && ! needsAct); buyButton.setVisible (! isPro && ! needsAct);
    activateButton.setVisible (needsAct); moveButton.setVisible (isPro);
    for (auto* b : { &trialButton, &unlockButton, &activateButton, &moveButton }) b->setEnabled (! busy);
    getProperties().set ("hzMessage", message);
    trialButton.setButtonText (busy ? "STARTING..." : "START 7-DAY FREE TRIAL");
    resized();
    repaint();
}

void ProPanel::resized()
{
    const auto c = card();
    const int x = c.getX() + 36, w = c.getWidth() - 72;
    emailBox.setBounds (x, c.getY() + 222, w - 232, 38);
    trialButton.setBounds (x + w - 220, c.getY() + 218, 220, 46);
    subscribe.setBounds (x - 4, c.getY() + 264, 260, 24);
    keyBox.setBounds (x, c.getY() + 320, w - 232, 38);
    unlockButton.setBounds (x + w - 220, c.getY() + 316, 220, 46);
    buyButton.setBounds (x, c.getBottom() - 62, 220, 46);
    closeButton.setBounds (x + w - 120, c.getBottom() - 62, 120, 46);
    activateButton.setBounds (x, c.getY() + 218, 280, 46);
    moveButton.setBounds (x, c.getBottom() - 62, 270, 46);
}

void ProPanel::mouseDown (const juce::MouseEvent& e)
{
    if (! card().contains (e.getPosition())) setVisible (false);
}

void ProPanel::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::black.withAlpha (0.62f));
    const auto c = card().toFloat();
    g.setColour (juce::Colours::black.withAlpha (0.6f));
    g.fillRoundedRectangle (c.translated (0, 8.0f).expanded (4.0f), 12.0f);
    g.setGradientFill (juce::ColourGradient (Pal::panelTop.brighter (0.04f), 0, c.getY(), Pal::panelBot, 0, c.getBottom(), false));
    g.fillRoundedRectangle (c, 10.0f);
    g.setColour (juce::Colours::white.withAlpha (0.12f));
    g.drawRoundedRectangle (c.reduced (0.5f), 10.0f, 1.0f);

    const float x = c.getX() + 36.0f, w = c.getWidth() - 72.0f;
    g.setFont (Fonts::silkSemi (12.0f, 0.34f));
    g.setColour (juce::Colour (0xffa9adb3));
    g.drawText ("99HERTZ", juce::Rectangle<float> (x, c.getY() + 24.0f, w, 14.0f), juce::Justification::centredLeft);
    const auto titleFont = Fonts::silkBold (28.0f, 0.06f);
    g.setFont (titleFont);
    g.setColour (Pal::silk);
    g.drawText ("AUTOSATURATE", juce::Rectangle<float> (x, c.getY() + 38.0f, w, 34.0f), juce::Justification::centredLeft);
    if (! proc.licenceInfo.isProKey())
    {
        g.setColour (Pal::accent);
        g.drawText ("UPGRADE", juce::Rectangle<float> (x + textWidth (titleFont, "AUTOSATURATE") + 9.0f, c.getY() + 38.0f, 160.0f, 34.0f), juce::Justification::centredLeft);
    }

    const auto k = proc.licenceInfo.kind;
    juce::String sub = reason;
    if (k == hz::LicenceInfo::trial)             sub = "TRIAL: " + proc.licenceInfo.daysLeftText();
    else if (k == hz::LicenceInfo::trialExpired) sub = "YOUR FREE TRIAL HAS ENDED";
    else if (proc.licenceInfo.isProKey())        sub = proc.licenceInfo.licensedText();
    else if (sub.isEmpty())                      sub = "TRY EVERY UPGRADE FEATURE FREE FOR 7 DAYS";
    g.setFont (Fonts::led (14.0f, 0.08f));
    glowText (g, sub, { x, c.getY() + 78.0f, w, 18.0f }, juce::Justification::centredLeft, k == hz::LicenceInfo::trialExpired ? Pal::warn : Pal::accent);

    const char* feats[] = { "ANALOG: the full circuit models (bias, hysteresis, drift, L/R tolerance)",
                            "Console, Transformer and Clip tones",
                            "MIX, LOW PROTECT (clean, mono-safe sub) and manual DRIVE",
                            "Tape FLUTTER" };
    g.setFont (Fonts::silkMed (16.0f, 0.03f));
    for (int i = 0; i < 4; ++i)
    {
        const float y = c.getY() + 106.0f + i * 22.0f;
        g.setColour (Pal::accent);
        g.fillEllipse (x + 1.0f, y + 7.0f, 6.0f, 6.0f);
        g.setColour (Pal::silk);
        g.drawText (feats[i], juce::Rectangle<float> (x + 16.0f, y, w - 16.0f, 20.0f), juce::Justification::centredLeft);
    }

    g.setFont (Fonts::silkSemi (12.5f, 0.16f));
    g.setColour (Pal::silkMid);
    if (k == hz::LicenceInfo::none || k == hz::LicenceInfo::invalid)
        g.drawText ("NO CARD NEEDED. AFTER 7 DAYS IT GOES BACK TO FREE.", juce::Rectangle<float> (x, c.getY() + 200.0f, w, 14.0f), juce::Justification::centredLeft);
    if (k == hz::LicenceInfo::needsActivation)
        g.drawText ("YOUR KEY IS SAVED. ONE CLICK TO ACTIVATE THIS COMPUTER.", juce::Rectangle<float> (x, c.getY() + 200.0f, w, 14.0f), juce::Justification::centredLeft);
    if (! proc.licenceInfo.isProKey())
        g.drawText ("ALREADY BOUGHT IT? PASTE YOUR KEY", juce::Rectangle<float> (x, c.getY() + 302.0f, w, 14.0f), juce::Justification::centredLeft);

    if (message.isNotEmpty())
    {
        const bool longMsg = message.length() > 70;   // e.g. the server's "already in use on <computer>" message
        g.setFont (Fonts::led (longMsg ? 11.5f : 13.0f, 0.04f));
        g.setColour (messageIsError ? Pal::warn : Pal::accent);
        g.drawFittedText (message, juce::Rectangle<int> ((int) x, (int) c.getBottom() - (longMsg ? 93 : 86), (int) w, longMsg ? 30 : 18),
                          juce::Justification::centredLeft, longMsg ? 2 : 1);
    }
}
// ── ParamKey ──────────────────────────────────────────────────────────────────
ParamKey::ParamKey (juce::RangedAudioParameter& p, const juce::String& label)
    : juce::TextButton (label), attachment (p, [this] (float v) { value = v > 0.5f; })
{
    attachment.sendInitialUpdate();
}

void ParamKey::clicked()
{
    if (locked) { if (onLockedClick) onLockedClick(); return; }
    attachment.setValueAsCompleteGesture (value ? 0.0f : 1.0f);
    value = ! value;
    showValue (value);
}

void ParamKey::showValue (bool on)
{
    if (getToggleState() != on) setToggleState (on, juce::dontSendNotification);
    if ((bool) getProperties().getWithDefault ("lockedOn", false) != (locked && on))
    {
        getProperties().set ("lockedOn", locked && on);
        repaint();
    }
}

void ParamKey::setLocked (bool l)
{
    if (locked == l) return;
    locked = l;
    getProperties().set ("locked", l);
    setMouseCursor (l ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    repaint();
}

// ── Formatting ────────────────────────────────────────────────────────────────
static const juce::String dot = juce::String::fromUTF8 (" \xc2\xb7 ");
static const juce::String ellipsis = juce::String::fromUTF8 ("\xe2\x80\xa6");

static juce::String dbText (float v, int decimals = 1)
{
    if (std::abs (v) < 0.05f) v = 0.0f;
    return (v > 0.0f ? "+" : v < 0.0f ? juce::String::fromUTF8 ("\xe2\x88\x92") : juce::String()) + juce::String (std::abs (v), decimals) + " dB";
}

static juce::String amountWord (float pct)
{
    if (pct < 0.5f)  return "OFF";
    if (pct < 15.0f) return "BARELY THERE";
    if (pct < 30.0f) return "A TOUCH";
    if (pct < 45.0f) return "SUBTLE WARMTH";
    if (pct < 60.0f) return "WARM";
    if (pct < 75.0f) return "RICH";
    if (pct < 90.0f) return "DRIVEN";
    return "HEAVY";
}

static juce::String toneWord (int t)
{
    switch (t)
    {
        case asat::tape:        return "TAPE";
        case asat::tube:        return "TUBE";
        case asat::console:     return "CONSOLE";
        case asat::transformer: return "TRANSFORMER";
        default:                return "CLIP";
    }
}

static juce::String toneTip (int t)
{
    switch (t)
    {
        case asat::tape:        return "Tape: soft, rounded peaks, odd harmonics, a little low-end bump and a smoother top. Glues drums and mixes.";
        case asat::tube:        return "Tube: one triode stage. Mostly 2nd harmonic: thicker and warmer, adds weight to vocals, bass and keys.";
        case asat::console:     return "Console: a class-A transistor channel with an input transformer. Odd and even harmonics, forward and punchy.";
        case asat::transformer: return "Transformer: iron that fills up in the lows first. Thickens the bottom end, keeps the top clean.";
        default:                return "Clip: an oversampled soft-knee clipper. Shaves peaks for loudness, the most transparent until pushed.";
    }
}

// ── SatDisplay ────────────────────────────────────────────────────────────────
SatDisplay::SatDisplay (AutoSaturateAudioProcessor& p) : proc (p)
{
    const int N = 1 << 11;
    win.resize ((size_t) N); bufIn.resize ((size_t) N * 2); bufOut.resize ((size_t) N * 2); bufAdd.resize ((size_t) N * 2);
    for (int i = 0; i < N; ++i) win[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * i / N);
    specIn.fill (-100.0f); specOut.fill (-100.0f); specAdd.fill (-100.0f); harm.fill (-90.0f);
}

void SatDisplay::tick()
{
    const float dt = 1.0f / 30.0f;
    // VU ballistics: a damped needle (~300 ms to 99 %), driven by the block RMS in VU (0 VU = -18 dBFS RMS)
    auto needle = [dt] (float& pos, float& vel, float targetDb)
    {
        const float t = juce::jlimit (-22.0f, 5.0f, targetDb);
        const float w = 2.0f * juce::MathConstants<float>::pi * 2.1f, z = 0.82f;
        for (int k = 0; k < 4; ++k)
        {
            const float h = dt / 4.0f;
            const float acc = w * w * (t - pos) - 2.0f * z * w * vel;
            vel += acc * h; pos += vel * h;
        }
    };
    const float inDb = asat::gainToDb (proc.mInRms.load() + 1.0e-7f) + 18.0f;
    const float outDb = asat::gainToDb (proc.mOutRms.load() + 1.0e-7f) + 18.0f;
    needle (vuIn, vuInVel, inDb);
    needle (vuOut, vuOutVel, outDb);
    const float k = 1.0f - std::exp (-dt / 1.5f);
    if (inDb - 18.0f > -60.0f) { inDbS += k * ((inDb - 18.0f) - inDbS); outDbS += k * ((outDb - 18.0f) - outDbS); }

    // spectrum of the last 2048 samples in + out (same window), log bands, smoothed
    const int N = 1 << 11, S = AutoSaturateAudioProcessor::scopeSize;
    const int w = proc.scopeWrite.load();
    std::fill (bufIn.begin(), bufIn.end(), 0.0f); std::fill (bufOut.begin(), bufOut.end(), 0.0f); std::fill (bufAdd.begin(), bufAdd.end(), 0.0f);
    double ao = 0.0, aa = 0.0;
    for (int i = 0; i < N; ++i)
    {
        const int idx = (w - N + i + S * 2) % S;
        const float a = proc.scopeIn[(size_t) idx].load (std::memory_order_relaxed), o = proc.scopeOut[(size_t) idx].load (std::memory_order_relaxed);
        bufIn[(size_t) i]  = a * win[(size_t) i];
        bufOut[(size_t) i] = o * win[(size_t) i];
        ao += (double) a * o; aa += (double) a * a;
    }
    // dry and out are lined up: out minus (the input at the same level) is what AutoSaturate adds, not MATCH's level trim
    const float gfit = aa > 1.0e-12 ? (float) (ao / aa) : 1.0f;
    for (int i = 0; i < N; ++i) bufAdd[(size_t) i] = bufOut[(size_t) i] - gfit * bufIn[(size_t) i];
    fft.performFrequencyOnlyForwardTransform (bufIn.data());
    fft.performFrequencyOnlyForwardTransform (bufOut.data());
    fft.performFrequencyOnlyForwardTransform (bufAdd.data());
    const double fs = proc.getRate();
    for (int b = 0; b < bands; ++b)
    {
        const double f0 = 30.0 * std::pow (18000.0 / 30.0, (double) b / bands), f1 = 30.0 * std::pow (18000.0 / 30.0, (double) (b + 1) / bands);
        const int i0 = juce::jlimit (1, N / 2, (int) (f0 / fs * N)), i1 = juce::jlimit (i0 + 1, N / 2 + 1, (int) (f1 / fs * N) + 1);
        float a = 0, o = 0, d = 0;
        for (int i = i0; i < i1; ++i) { a += bufIn[(size_t) i] * bufIn[(size_t) i]; o += bufOut[(size_t) i] * bufOut[(size_t) i]; d += bufAdd[(size_t) i] * bufAdd[(size_t) i]; }
        const float dd = 10.0f * std::log10 (d / (float) (i1 - i0) + 1.0e-12f) - 54.0f;
        specAdd[(size_t) b] += 0.3f * ((active ? juce::jmax (-100.0f, dd) : -100.0f) - specAdd[(size_t) b]);
        const float da = 10.0f * std::log10 (a / (float) (i1 - i0) + 1.0e-12f) - 54.0f;
        const float dout = 10.0f * std::log10 (o / (float) (i1 - i0) + 1.0e-12f) - 54.0f;
        specIn[(size_t) b] += 0.35f * (juce::jmax (-100.0f, da) - specIn[(size_t) b]);
        specOut[(size_t) b] += 0.35f * (juce::jmax (-100.0f, dout) - specOut[(size_t) b]);
    }

    // harmonic bars: what LEARN measured at the reference level, moved by the live drive (H_k grows (k-1) dB per dB)
    const float driveNow = proc.mDriveDb.load();
    const bool playing = proc.mInRms.load() > 1.0e-4f && active;
    driveShown += 0.2f * ((active && driveNow > -99.0f ? driveNow : driveShown) - driveShown);
    for (int h = 2; h <= 7; ++h)
    {
        float t = -90.0f;
        if (playing && learned.valid)
        {
            // the bars were measured at the loudest moments, where the circuit got driveDb + refDb - probe level
            const float probeDb = juce::jmax (learned.refDb, learned.f.peakDb - 1.0f);
            const float driveAtProbe = learned.driveDb + juce::jlimit (-40.0f, 3.0f, learned.refDb - probeDb);
            t = juce::jlimit (-90.0f, 0.0f, learned.harmonics[h] + (float) (h - 1) * juce::jlimit (-12.0f, 12.0f, driveNow - driveAtProbe) * 0.5f);
        }
        harm[(size_t) h] += (t > harm[(size_t) h] ? 0.35f : 0.08f) * (t - harm[(size_t) h]);
    }
    // circuit glow: how much it's adding (AUTO target / achieved), only while sound plays
    const float add = learned.valid ? juce::jlimit (0.0f, 1.0f, (learned.addedDb + 60.0f) / 48.0f) : 0.0f;
    const float g = playing ? add * juce::jlimit (0.0f, 1.0f, (outDb + 24.0f) / 24.0f) : 0.0f;
    glow += (g > glow ? 0.25f : 0.05f) * (g - glow);
    flicker = 0.97f + 0.03f * rng.nextFloat();
    if (playing) reel += 0.06f;
    repaint();
}

juce::String SatDisplay::getTooltip()
{
    const auto p = lastMouse;
    if (vuArea().contains (p))
        return "VU meter: the white needle is what comes out, the dim one is what goes in. With MATCH on they sit together: louder never fools you.";
    if (circuitArea().contains (p))
        return "The circuit glows with how hard it's working. The drive is what AUTO chose (or your DRIVE). It moves slowly with the sound: no pumping.";
    return "The sound (grey) and, in copper, exactly what AutoSaturate adds to it. The bars are the harmonics: 2nd = warm and thick, 3rd = edge and presence, higher = grit.";
}

void SatDisplay::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    drawScreen (g, r, 6.0f);
    paintVu (g, vuArea().toFloat().reduced (14.0f, 12.0f));
    g.setColour (juce::Colours::white.withAlpha (0.06f));
    g.fillRect ((float) vuArea().getRight(), 14.0f, 1.0f, r.getHeight() - 28.0f);
    g.fillRect ((float) circuitArea().getX(), 14.0f, 1.0f, r.getHeight() - 28.0f);
    paintSpectrum (g, specArea().toFloat().reduced (16.0f, 14.0f));
    paintCircuit (g, circuitArea().toFloat().reduced (14.0f, 12.0f));
}

void SatDisplay::paintVu (juce::Graphics& g, juce::Rectangle<float> r)
{
    g.setFont (Fonts::led (11.5f, 0.14f));
    glowText (g, "VU", r.removeFromTop (14.0f), juce::Justification::centredLeft, Pal::accent.withAlpha (0.75f));
    auto face = r.removeFromTop (r.getHeight() - 40.0f);
    // warm backlit face
    juce::ColourGradient bg (Pal::accent.withAlpha (0.10f + 0.10f * glow), face.getCentreX(), face.getBottom(),
                             juce::Colours::transparentBlack, face.getCentreX(), face.getY(), true);
    g.setGradientFill (bg); g.fillRoundedRectangle (face, 6.0f);
    const juce::Point<float> pivot (face.getCentreX(), face.getBottom() + 6.0f);
    const float R = juce::jmin (face.getWidth() * 0.5f - 4.0f, face.getHeight() - 4.0f);
    auto angleOf = [] (float vu) { const float t = juce::jlimit (0.0f, 1.0f, (vu + 20.0f) / 23.0f); return -0.78f + 1.56f * std::pow (t, 1.35f); };
    juce::Path arc;
    arc.addCentredArc (pivot.x, pivot.y, R * 0.86f, R * 0.86f, 0, angleOf (-20.0f), angleOf (0.0f), true);
    g.setColour (Pal::silk.withAlpha (0.55f)); g.strokePath (arc, juce::PathStrokeType (1.4f));
    juce::Path red; red.addCentredArc (pivot.x, pivot.y, R * 0.86f, R * 0.86f, 0, angleOf (0.0f), angleOf (3.0f), true);
    g.setColour (Pal::warn.withAlpha (0.85f)); g.strokePath (red, juce::PathStrokeType (3.0f));
    g.setFont (Fonts::led (10.0f, 0.02f));
    for (float m : { -20.0f, -10.0f, -7.0f, -5.0f, -3.0f, -1.0f, 0.0f, 1.0f, 2.0f, 3.0f })
    {
        const float a = angleOf (m), sx = std::sin (a), sy = -std::cos (a);
        g.setColour (m >= 0.0f ? Pal::warn : Pal::silkMid);
        g.drawLine (pivot.x + sx * R * 0.80f, pivot.y + sy * R * 0.80f, pivot.x + sx * R * 0.92f, pivot.y + sy * R * 0.92f, 1.2f);
        if (m == -20.0f || m == -10.0f || m == -5.0f || m == 0.0f || m == 3.0f)
            g.drawText (juce::String ((int) m), juce::Rectangle<float> (pivot.x + sx * R * 1.0f - 14.0f, pivot.y + sy * R * 1.0f - 8.0f, 28.0f, 12.0f), juce::Justification::centred);
    }
    auto drawNeedle = [&] (float vu, juce::Colour c, float w)
    {
        const float a = angleOf (vu), sx = std::sin (a), sy = -std::cos (a);
        juce::Path n; n.startNewSubPath (pivot.x + sx * R * 0.12f, pivot.y + sy * R * 0.12f); n.lineTo (pivot.x + sx * R * 0.93f, pivot.y + sy * R * 0.93f);
        g.setColour (juce::Colours::black.withAlpha (0.4f));
        g.strokePath (n, juce::PathStrokeType (w + 1.5f), juce::AffineTransform::translation (1.0f, 2.0f));
        g.setColour (c); g.strokePath (n, juce::PathStrokeType (w, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    };
    drawNeedle (vuIn, Pal::silkLo.withAlpha (0.7f), 1.4f);
    drawNeedle (vuOut, Pal::level, 1.8f);
    g.setColour (juce::Colour (0xff1a1b1d)); g.fillEllipse (pivot.x - 9.0f, pivot.y - 9.0f, 18.0f, 18.0f);
    // readout
    auto rd = r.withTrimmedTop (8.0f);
    g.setFont (Fonts::led (11.0f, 0.1f));
    glowText (g, "OUT vs IN", rd.removeFromLeft (rd.getWidth() * 0.5f), juce::Justification::centredLeft, Pal::accent.withAlpha (0.7f));
    g.setFont (Fonts::led (17.0f, 0.04f));
    glowText (g, dbText (outVsInDb()), rd, juce::Justification::centredRight, Pal::accent);
}

void SatDisplay::paintSpectrum (juce::Graphics& g, juce::Rectangle<float> r)
{
    g.setFont (Fonts::led (11.5f, 0.14f));
    auto head = r.removeFromTop (14.0f);
    glowText (g, "WHAT IT ADDS", head, juce::Justification::centredLeft, Pal::accent.withAlpha (0.75f));
    r.removeFromTop (6.0f);
    auto bars = r.removeFromRight (128.0f);
    r.removeFromRight (14.0f);
    auto lab = r.removeFromBottom (14.0f);

    // grid
    g.setFont (Fonts::led (9.5f, 0.02f));
    auto xOf = [&] (float f) { return r.getX() + r.getWidth() * (float) (std::log (f / 30.0) / std::log (18000.0 / 30.0)); };
    for (float f : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
    {
        g.setColour (juce::Colours::white.withAlpha (0.05f)); g.drawVerticalLine ((int) xOf (f), r.getY(), r.getBottom());
        g.setColour (Pal::silkLo.withAlpha (0.8f));
        g.drawText (f >= 1000.0f ? juce::String ((int) (f / 1000)) + "k" : juce::String ((int) f), juce::Rectangle<float> (xOf (f) - 14.0f, lab.getY(), 28.0f, 12.0f), juce::Justification::centred);
    }
    auto yOf = [&] (float db) { return r.getBottom() - r.getHeight() * juce::jlimit (0.0f, 1.0f, (db + 90.0f) / 84.0f); };
    juce::Path pin, pout, add;
    pin.startNewSubPath (r.getX(), r.getBottom());
    for (int b = 0; b < bands; ++b)
    {
        const float x = r.getX() + r.getWidth() * (b + 0.5f) / bands;
        pin.lineTo (x, yOf (specIn[(size_t) b]));
    }
    pin.lineTo (r.getRight(), r.getBottom()); pin.closeSubPath();
    g.setColour (Pal::silk.withAlpha (0.10f)); g.fillPath (pin);
    g.setColour (Pal::silk.withAlpha (0.28f)); g.strokePath (pin, juce::PathStrokeType (1.0f));
    // what AutoSaturate adds (output minus input), as its own glowing copper spectrum
    {
        juce::Path pa;
        pa.startNewSubPath (r.getX(), r.getBottom());
        for (int b = 0; b < bands; ++b) pa.lineTo (r.getX() + r.getWidth() * (b + 0.5f) / bands, yOf (specAdd[(size_t) b]));
        pa.lineTo (r.getRight(), r.getBottom()); pa.closeSubPath();
        juce::ColourGradient cg (Pal::accent.withAlpha (0.55f), 0, r.getY() + r.getHeight() * 0.3f, Pal::accent.withAlpha (0.08f), 0, r.getBottom(), false);
        g.setGradientFill (cg); g.fillPath (pa);
        juce::Path top; top.startNewSubPath (r.getX(), yOf (specAdd[0]));
        for (int b = 1; b < bands; ++b) top.lineTo (r.getX() + r.getWidth() * (b + 0.5f) / bands, yOf (specAdd[(size_t) b]));
        glowPath (g, top, Pal::accent, 1.3f);
    }
    pout.startNewSubPath (r.getX(), yOf (specOut[0]));
    for (int b = 1; b < bands; ++b) pout.lineTo (r.getX() + r.getWidth() * (b + 0.5f) / bands, yOf (specOut[(size_t) b]));
    g.setColour (Pal::silk.withAlpha (0.45f)); g.strokePath (pout, juce::PathStrokeType (1.0f));

    // harmonic bars H2..H7
    g.setFont (Fonts::led (10.0f, 0.02f));
    const float bw = bars.getWidth() / 6.0f;
    auto bb = bars.withTrimmedBottom (16.0f);
    for (int h = 2; h <= 7; ++h)
    {
        const float lv = juce::jlimit (0.0f, 1.0f, (harm[(size_t) h] + 80.0f) / 70.0f);
        auto col = juce::Rectangle<float> (bars.getX() + (h - 2) * bw + 3.0f, bb.getY(), bw - 6.0f, bb.getHeight());
        g.setColour (juce::Colours::white.withAlpha (0.04f)); g.fillRoundedRectangle (col, 2.0f);
        auto fill = col.withTop (col.getBottom() - col.getHeight() * lv);
        const auto c = (h == 2) ? Pal::accent.brighter (0.25f) : (h == 3 ? Pal::accent : Pal::accent.darker (0.3f + 0.1f * h));
        g.setColour (c.withAlpha (0.25f)); g.fillRoundedRectangle (fill.expanded (2.0f, 1.0f), 3.0f);
        g.setColour (c); g.fillRoundedRectangle (fill, 2.0f);
        g.setColour (Pal::silkMid);
        g.drawText (juce::String (h), juce::Rectangle<float> (col.getX(), bars.getBottom() - 13.0f, col.getWidth(), 12.0f), juce::Justification::centred);
    }
}

void SatDisplay::paintCircuit (juce::Graphics& g, juce::Rectangle<float> r)
{
    g.setFont (Fonts::led (11.5f, 0.14f));
    glowText (g, toneWord (eff.tone) + (eff.analog ? "  ANALOG" : ""), r.removeFromTop (14.0f), juce::Justification::centredLeft, Pal::accent.withAlpha (0.75f));
    auto info = r.removeFromBottom (52.0f);
    auto art = r.reduced (8.0f, 6.0f);
    const float gl = glow * flicker;
    const auto c = Pal::accent;
    const auto cx = art.getCentreX(), cy = art.getCentreY();
    // soft halo behind everything
    juce::ColourGradient halo (c.withAlpha (0.05f + 0.35f * gl), cx, cy, juce::Colours::transparentBlack, cx, cy - art.getHeight() * 0.62f, true);
    g.setGradientFill (halo); g.fillEllipse (art.withSizeKeepingCentre (art.getWidth() * 1.1f, art.getHeight() * 1.1f));
    const auto line = Pal::silkLo.withAlpha (0.75f);

    if (eff.tone == asat::tube)
    {
        auto glass = juce::Rectangle<float> (cx - 30.0f, art.getY() + 6.0f, 60.0f, art.getHeight() - 20.0f);
        juce::Path env; env.addRoundedRectangle (glass.getX(), glass.getY(), glass.getWidth(), glass.getHeight(), 28.0f, 28.0f, true, true, false, false);
        g.setColour (juce::Colours::white.withAlpha (0.05f)); g.fillPath (env);
        g.setColour (line); g.strokePath (env, juce::PathStrokeType (1.2f));
        auto plate = glass.reduced (15.0f, 26.0f).withTrimmedBottom (8.0f);
        g.setColour (Pal::silkLo.withAlpha (0.5f)); g.drawRect (plate, 1.0f);
        juce::Path fil; fil.startNewSubPath (cx - 5.0f, plate.getBottom() - 4.0f);
        for (int k = 0; k < 6; ++k) fil.lineTo (cx + (k % 2 ? 5.0f : -5.0f), plate.getBottom() - 4.0f - (k + 1) * (plate.getHeight() - 8.0f) / 6.0f);
        glowPath (g, fil, c.withAlpha (0.25f + 0.75f * gl), 1.4f);
        g.setColour (Pal::lampOff); g.fillRect (glass.getX() - 4.0f, glass.getBottom(), glass.getWidth() + 8.0f, 10.0f);
        for (int k = 0; k < 4; ++k) g.fillRect (glass.getX() + 8.0f + k * 13.0f, glass.getBottom() + 10.0f, 2.0f, 6.0f);
    }
    else if (eff.tone == asat::tape)
    {
        for (int side = 0; side < 2; ++side)
        {
            const float rx = cx + (side ? 34.0f : -34.0f), ry = cy - 6.0f, rr = 28.0f;
            g.setColour (juce::Colours::white.withAlpha (0.04f)); g.fillEllipse (rx - rr, ry - rr, 2 * rr, 2 * rr);
            g.setColour (line); g.drawEllipse (rx - rr, ry - rr, 2 * rr, 2 * rr, 1.2f);
            g.setColour (c.withAlpha (0.2f + 0.6f * gl)); g.drawEllipse (rx - rr * 0.62f, ry - rr * 0.62f, rr * 1.24f, rr * 1.24f, 2.0f);
            for (int k = 0; k < 3; ++k)
            {
                const float a = reel * (side ? 1.0f : 1.06f) + k * juce::MathConstants<float>::twoPi / 3.0f;
                g.setColour (Pal::silkMid);
                g.drawLine (rx + std::cos (a) * 5.0f, ry + std::sin (a) * 5.0f, rx + std::cos (a) * rr * 0.55f, ry + std::sin (a) * rr * 0.55f, 2.0f);
            }
            g.setColour (Pal::silk); g.fillEllipse (rx - 3.0f, ry - 3.0f, 6.0f, 6.0f);
        }
        // tape path across the head, the head glows
        juce::Path tp; tp.startNewSubPath (cx - 34.0f, cy + 22.0f); tp.quadraticTo (cx, cy + 40.0f, cx + 34.0f, cy + 22.0f);
        g.setColour (Pal::silkLo); g.strokePath (tp, juce::PathStrokeType (1.4f));
        auto head = juce::Rectangle<float> (cx - 9.0f, cy + 30.0f, 18.0f, 10.0f);
        g.setColour (c.withAlpha (0.25f + 0.75f * gl)); g.fillRoundedRectangle (head, 2.0f);
        g.setColour (c.withAlpha (0.15f * gl)); g.fillRoundedRectangle (head.expanded (6.0f, 4.0f), 5.0f);
    }
    else if (eff.tone == asat::console || eff.tone == asat::transformer)
    {
        // a transformer: core + two windings; the core glows as it fills (console: plus the transistor dot)
        auto core = juce::Rectangle<float> (cx - 42.0f, cy - 36.0f, 84.0f, 72.0f);
        g.setColour (c.withAlpha (0.12f + 0.55f * gl)); g.drawRoundedRectangle (core, 4.0f, 9.0f);
        g.setColour (line); g.drawRoundedRectangle (core.expanded (4.5f), 6.0f, 1.0f); g.drawRoundedRectangle (core.reduced (4.5f), 2.0f, 1.0f);
        for (int side = 0; side < 2; ++side)
        {
            const float x = side ? core.getRight() - 4.5f : core.getX() + 4.5f;
            for (int k = 0; k < 7; ++k)
            {
                const float y = core.getY() + 16.0f + k * 6.5f;
                g.setColour (Pal::silkMid.withAlpha (0.9f));
                g.drawLine (x - 9.0f, y, x + 9.0f, y + 3.0f, 1.6f);
            }
        }
        if (eff.tone == asat::console)
        {
            g.setColour (c.withAlpha (0.3f + 0.7f * gl)); g.fillEllipse (cx - 6.0f, cy - 6.0f, 12.0f, 12.0f);
            g.setColour (c.withAlpha (0.12f * gl)); g.fillEllipse (cx - 14.0f, cy - 14.0f, 28.0f, 28.0f);
        }
    }
    else
    {
        // clip: a sine with its tops shaved, the shaved part glows
        juce::Path s, cut;
        const float w = art.getWidth() - 10.0f, h = art.getHeight() * 0.32f, x0 = art.getX() + 5.0f;
        const float lim = 0.55f + 0.4f * (1.0f - gl);
        for (int i = 0; i <= 80; ++i)
        {
            const float t = i / 80.0f, v = std::sin (t * juce::MathConstants<float>::twoPi * 1.5f);
            const float y = cy - h * juce::jlimit (-lim, lim, v);
            if (i == 0) s.startNewSubPath (x0 + w * t, y); else s.lineTo (x0 + w * t, y);
        }
        g.setColour (line); g.drawHorizontalLine ((int) (cy - h * lim), x0, x0 + w); g.drawHorizontalLine ((int) (cy + h * lim), x0, x0 + w);
        glowPath (g, s, c.withAlpha (0.35f + 0.65f * gl), 1.6f);
    }

    // drive readout
    g.setFont (Fonts::led (11.0f, 0.1f));
    auto top = info.removeFromTop (16.0f);
    glowText (g, eff.manualDrive ? "DRIVE" : "AUTO DRIVE", top, juce::Justification::centredLeft, Pal::accent.withAlpha (0.7f));
    if (learned.valid && ! eff.manualDrive)
        glowText (g, "HEARD: " + juce::String (asat::sourceName (learned.source)), top, juce::Justification::centredRight, Pal::accent.withAlpha (0.7f));
    g.setFont (Fonts::led (24.0f, 0.04f));
    juce::String d = "--";
    if (active) d = dbText (shownDrive());
    else if (learning) d = juce::String (juce::roundToInt (learnProgress * 100.0f)) + "%";
    glowText (g, d, info, juce::Justification::centredLeft, Pal::accent);
}

// ── Editor ────────────────────────────────────────────────────────────────────
static juce::RangedAudioParameter& P (AutoSaturateAudioProcessor& p, const char* id) { return *p.apvts.getParameter (id); }

static constexpr int W = 1040, H = 660, padX = 44;

static void setupDial (Dial& d, double dflt, const juce::String& tip)
{
    d.setSliderStyle (juce::Slider::RotaryVerticalDrag);
    d.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    d.setRotaryParameters (dialStart, dialEnd, true);
    d.setDoubleClickReturnValue (true, dflt);
    d.setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    d.setMouseDragSensitivity (260);
    d.setTooltip (tip);
}

AutoSaturateAudioProcessorEditor::AutoSaturateAudioProcessorEditor (AutoSaturateAudioProcessor& p)
    : AudioProcessorEditor (&p), proc (p), display (p),
      analogKey (P (p, "analog"), "ANALOG"), flutterKey (P (p, "flutter"), "FLUTTER"), autoKey (P (p, "driveAuto"), "AUTO"),
      matchKey (P (p, "match"), "MATCH"), lowKey (P (p, "lowProtect"), "LOW PROTECT"), originalKey (P (p, "original"), "ORIGINAL"),
      highKey (P (p, "highEnd"), "HIGH END"),
      proPanel (p)
{
    laf.reset (new HardwareLookAndFeel());
    setLookAndFeel (laf.get());

    learnButton.setTooltip ("Listen again: press, then play. AutoSaturate hears about 3 seconds and picks the drive for this sound. After that it keeps following the sound, slowly. With DRIVE set by hand, LEARN switches AUTO back on.");
    learnButton.onClick = [this]
    {
        // 1.1.2 (Sam, 8 Dec: "you can't press learn again"): with DRIVE set by hand, LEARN did nothing you could see
        // (the learned drive isn't used and the screen doesn't show listening). Now LEARN hands the drive back to AUTO.
        if (proc.resolve().manualDrive)
            if (auto* prm = proc.apvts.getParameter ("driveAuto"))
            { prm->beginChangeGesture(); prm->setValueNotifyingHost (1.0f); prm->endChangeGesture(); }
        proc.requestLearn();
    };
    addAndMakeVisible (learnButton);
    addAndMakeVisible (display);

    for (int t = 0; t < asat::numTones; ++t)
    {
        auto* b = toneKeys.add (new juce::TextButton (toneWord (t)));
        b->setTooltip (toneTip (t));
        b->onClick = [this, t]
        {
            if (! asat::gate::toneAllowed (t, proc.upgraded.load())) { openPro (toneWord (t) + " IS PART OF THE UPGRADE"); return; }
            auto* prm = proc.apvts.getParameter ("tone");
            prm->beginChangeGesture(); prm->setValueNotifyingHost (prm->convertTo0to1 ((float) t)); prm->endChangeGesture();
        };
        addAndMakeVisible (b);
    }
    analogKey.setTooltip ("ANALOG: the full circuit, not just its curve. Bias that shifts as you play, tape and iron hysteresis, a little drift, left and right slightly different (subtly wide), noise that rides the signal. Off = a clean, static, matched curve.");
    analogKey.onLockedClick = [this] { openPro ("ANALOG IS PART OF THE UPGRADE"); };
    flutterKey.setTooltip ("Tape flutter: a very slight wow and flutter, like a real machine. TAPE with ANALOG on only.");
    flutterKey.onLockedClick = [this] { openPro ("FLUTTER IS PART OF THE UPGRADE"); };
    autoKey.setTooltip ("AUTO DRIVE: AutoSaturate picks the drive for this sound and keeps it there as the sound changes. Off = set DRIVE yourself.");
    autoKey.onLockedClick = [this] { openPro ("SETTING THE DRIVE BY HAND IS PART OF THE UPGRADE"); };
    matchKey.setTooltip ("MATCH: what comes out is as loud as what goes in, so you hear the colour, not 'louder'. Bypass to compare fairly.");
    lowKey.setTooltip ("LOW PROTECT: everything under 100 Hz passes clean, so the sub stays tight and mono-safe on kick and bass.");
    lowKey.onLockedClick = [this] { openPro ("LOW PROTECT IS PART OF THE UPGRADE"); };
    originalKey.setTooltip ("ORIGINAL: hear the sound without AutoSaturate (same level, same timing). Click again to hear it back.");
    highKey.setTooltip ("HIGH END: an open, saturated top. The highs are driven harder into the circuit and lifted after it, so they come out airy and a little crunchy rather than just brighter. Follows AMOUNT; the level stays matched.");
    highKey.onLockedClick = [this] { openPro ("HIGH END IS PART OF THE UPGRADE"); };
    for (auto* k : { &analogKey, &flutterKey, &autoKey, &matchKey, &lowKey, &originalKey, &highKey }) addAndMakeVisible (k);

    setupDial (amount, asat::defaultAmount, "AMOUNT: how much AutoSaturate adds. The default is subtle warmth you notice on an A/B. Turn it up for rich, then driven. Double-click for the default.");
    amount.setMouseDragSensitivity (320);
    setupDial (drive, 0.0, "DRIVE: how hard the circuit is hit, in dB (AUTO off). Double-click for 0 dB.");
    setupDial (mix, 100.0, "MIX: blend the saturated sound with the original (parallel saturation). Double-click for 100 %.");
    drive.onLockedClick = [this] { openPro ("SETTING THE DRIVE BY HAND IS PART OF THE UPGRADE"); };
    mix.onLockedClick = [this] { openPro ("MIX IS PART OF THE UPGRADE"); };
    for (auto* d : { &amount, &drive, &mix }) addAndMakeVisible (d);
    amountAtt = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, "amount", amount);
    driveAtt  = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, "drive", drive);
    mixAtt    = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, "mix", mix);

    osButton.setTooltip ("Oversampling: runs the circuit at 2x or 4x the sample rate so the harmonics don't fold back as harsh aliasing. AUTO picks per tone. Also here: the ENGINE (sessions made with 1.0 keep the 1.0 sound until you switch).");
    osButton.onClick = [this] { showOversamplingMenu(); };
    addAndMakeVisible (osButton);

    licenceButton.getProperties().set ("pill", true);
    licenceButton.onClick = [this] { openPro ({}); };
    licenceButton.setTooltip ("Free: AUTO DRIVE, AMOUNT, MATCH, TAPE, TUBE and HIGH END. The upgrade adds ANALOG, CONSOLE, TRANSFORMER, CLIP, MIX, LOW PROTECT and manual DRIVE.");
    addAndMakeVisible (licenceButton);
    proPanel.onLicenceChanged = [this] { updateLocks(); repaint(); };

    addChildComponent (proPanel);   // last, so it sits on top
    setSize (W, H);
    updateLocks();
    timerCallback();
    startTimerHz (30);
}

AutoSaturateAudioProcessorEditor::~AutoSaturateAudioProcessorEditor()
{
    setLookAndFeel (nullptr);
}

juce::PopupMenu AutoSaturateAudioProcessorEditor::buildOversamplingMenu()
{
    juce::PopupMenu m;
    m.setLookAndFeel (&getLookAndFeel());
    const int cur = juce::roundToInt (proc.apvts.getRawParameterValue ("oversampling")->load());
    const auto eff = proc.resolve();
    const int autoOs = asat::autoOversampling (eff.tone, proc.getRate(), eff.analog, eff.engine);
    m.addSectionHeader ("OVERSAMPLING");
    m.addItem (1, "AUTO (" + (autoOs == 1 ? juce::String ("OFF") : juce::String (autoOs) + "x") + " FOR THIS TONE)", true, cur == 0);
    m.addItem (2, "OFF (LIGHTEST ON CPU)", true, cur == 1);
    m.addItem (3, "2x", true, cur == 2);
    m.addItem (4, "4x (CLEANEST)", true, cur == 3);
    // Sessions saved with 1.0 keep the 1.0 engine (they sound exactly as they did); this is where to move them on.
    const int eng = proc.getEngine();
    m.addSectionHeader ("ENGINE");
    m.addItem (11, "1.1: REALER (TWO-STAGE TUBE, HIT BY HIT)", true, eng >= 2);
    m.addItem (12, "1.0: AS OLD SESSIONS WERE MADE", true, eng == 1);
    return m;
}

void AutoSaturateAudioProcessorEditor::showOversamplingMenu()
{
    auto m = buildOversamplingMenu();
    juce::Component::SafePointer<AutoSaturateAudioProcessorEditor> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&osButton), [safe] (int r)
    {
        if (safe == nullptr || r == 0) return;
        if (r >= 11) { safe->proc.setEngine (r == 11 ? 2 : 1); return; }
        auto* prm = safe->proc.apvts.getParameter ("oversampling");
        prm->beginChangeGesture(); prm->setValueNotifyingHost (prm->convertTo0to1 ((float) (r - 1))); prm->endChangeGesture();
    });
}

void AutoSaturateAudioProcessorEditor::resized()
{
    ledArea = { 330, 30, 470, 66 };
    learnButton.setBounds (W - padX - 120, 36, 120, 54);
    display.setBounds (padX, 118, W - 2 * padX, 268);

    secTone   = { padX, 404, 330, 236 };
    secAmount = { 396, 404, 230, 236 };
    secDrive  = { 646, 404, 150, 236 };
    secOut    = { 816, 404, W - padX - 816, 236 };

    const int kw = (secTone.getWidth() - 2 * 8) / 3;
    for (int t = 0; t < 3; ++t) toneKeys[t]->setBounds (secTone.getX() + t * (kw + 8), 436, kw, 46);
    const int kw2 = (secTone.getWidth() - 8) / 2;
    toneKeys[3]->setBounds (secTone.getX(), 488, kw2, 46);
    toneKeys[4]->setBounds (secTone.getX() + kw2 + 8, 488, kw2, 46);
    analogKey.setBounds (secTone.getX(), 548, kw, 46);
    flutterKey.setBounds (secTone.getX() + kw + 8, 548, kw, 46);
    highKey.setBounds (secTone.getX() + 2 * (kw + 8), 548, kw, 46);

    amount.setBounds (secAmount.getCentreX() - 66, 438, 132, 132);
    drive.setBounds (secDrive.getCentreX() - 34, 440, 68, 68);
    autoKey.setBounds (secDrive.getX() + 10, 548, secDrive.getWidth() - 20, 46);

    mix.setBounds (secOut.getX(), 440, 58, 58);
    matchKey.setBounds (secOut.getX() + 72, 436, secOut.getWidth() - 72, 42);
    lowKey.setBounds (secOut.getX(), 520, secOut.getWidth(), 38);
    originalKey.setBounds (secOut.getX(), 562, secOut.getWidth(), 38);
    osButton.setBounds (secOut.getX(), 608, secOut.getWidth(), 22);
    osButton.getProperties().set ("pill", true);

    proPanel.setBounds (getLocalBounds());
    renderBackground();
    updateLocks();
}

void AutoSaturateAudioProcessorEditor::renderBackground()
{
    const float sc = 2.0f;
    background = juce::Image (juce::Image::ARGB, (int) (W * sc), (int) (H * sc), true);
    juce::Graphics g (background);
    g.addTransform (juce::AffineTransform::scale (sc));

    auto panel = juce::Rectangle<float> (0, 0, (float) W, (float) H);
    g.setColour (juce::Colour (0xff0a0a0b)); g.fillAll();
    g.setGradientFill (juce::ColourGradient (Pal::panelTop, 0, 0, Pal::panelBot, 0, (float) H, false));
    g.fillRoundedRectangle (panel, 10.0f);
    g.setColour (juce::Colours::white.withAlpha (0.022f));
    for (int x = 0; x < W; x += 3) g.fillRect ((float) x, 0.0f, 1.0f, (float) H);
    g.setColour (juce::Colours::white.withAlpha (0.10f));
    g.drawLine (10.0f, 0.5f, W - 10.0f, 0.5f, 1.0f);
    g.setColour (juce::Colours::black.withAlpha (0.7f));
    g.drawLine (10.0f, H - 1.0f, W - 10.0f, H - 1.0f, 2.0f);

    drawScrew (g, { 19.0f, 19.0f }, 0.49f);
    drawScrew (g, { W - 19.0f, 19.0f }, -0.91f);
    drawScrew (g, { 19.0f, H - 19.0f }, 1.29f);
    drawScrew (g, { W - 19.0f, H - 19.0f }, -0.21f);

    g.setFont (Fonts::silkSemi (12.0f, 0.34f));
    g.setColour (juce::Colour (0xffa9adb3));
    g.drawText ("99HERTZ", padX, 34, 240, 16, juce::Justification::centredLeft);
    const auto logo = Fonts::silkBold (31.0f, 0.06f);
    g.setFont (logo);
    g.setColour (Pal::silk);
    g.drawText ("AUTO", padX, 50, 240, 36, juce::Justification::centredLeft);
    g.setColour (Pal::accent);
    g.drawText ("SATURATE", padX + (int) textWidth (logo, "AUTO") + 2, 50, 240, 36, juce::Justification::centredLeft);

    g.setColour (juce::Colours::white.withAlpha (0.16f));
    g.fillRect ((float) padX, 110.0f, (float) (W - 2 * padX), 1.0f);
    g.fillRect ((float) padX, 396.0f, (float) (W - 2 * padX), 1.0f);
    g.setColour (juce::Colours::white.withAlpha (0.10f));
    for (auto x : { secAmount.getX() - 11, secDrive.getX() - 10, secOut.getX() - 10 })
        g.fillRect ((float) x - 0.5f, 412.0f, 1.0f, 212.0f);
}

void AutoSaturateAudioProcessorEditor::updateLocks()
{
    using namespace asat::gate;
    const bool up = proc.upgraded.load();
    for (int t = 0; t < asat::numTones; ++t)
    {
        const bool lk = ! toneAllowed (t, up);
        if ((bool) toneKeys[t]->getProperties()["locked"] != lk)
        {
            toneKeys[t]->getProperties().set ("locked", lk);
            toneKeys[t]->setMouseCursor (lk ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
            toneKeys[t]->repaint();
        }
    }
    analogKey.setLocked (upgradeAnalog && ! up);
    flutterKey.setLocked (upgradeFlutter && ! up);
    highKey.setLocked (upgradeHighEnd && ! up);
    autoKey.setLocked (upgradeManualDrive && ! up);
    lowKey.setLocked (upgradeLowProtect && ! up);
    drive.locked = upgradeManualDrive && ! up;
    mix.locked = upgradeMix && ! up;
    drive.getProperties().set ("locked", drive.locked);
    mix.getProperties().set ("locked", mix.locked);

    const auto& li = proc.licenceInfo;
    const auto t = li.buttonText();
    const bool warnCol = li.kind == hz::LicenceInfo::trialExpired || li.kind == hz::LicenceInfo::needsActivation;
    if (licenceButton.getButtonText() != t || (bool) licenceButton.getProperties()["warn"] != warnCol || licenceButton.getWidth() == 0)
    {
        licenceButton.setButtonText (t);
        licenceButton.getProperties().set ("warn", warnCol);
        const int w = (int) std::ceil (textWidth (Fonts::led (11.5f, 0.1f), t)) + 24;
        licenceButton.setBounds (padX, 88, w, 20);
        licenceButton.repaint();
    }
}

void AutoSaturateAudioProcessorEditor::timerCallback()
{
    if (const int v = proc.licenceVersion.load(); v != seenLicenceVersion)
    {
        seenLicenceVersion = v;
        proPanel.licenceChanged();
        updateLocks();
        repaint();
    }
    const bool up = proc.upgraded.load();
    const auto e = proc.resolve();
    const auto L = proc.getLearned();
    const int phase = proc.getPhase();
    const bool learning = phase != AutoSaturateAudioProcessor::following && ! e.manualDrive;
    const bool active = proc.mEngage.load() > 0.0f;

    display.eff = e; display.learned = L; display.active = active;
    display.learning = learning; display.learnProgress = proc.getLearnProgress();
    display.tick();

    for (int t = 0; t < asat::numTones; ++t)
    {
        const bool on = t == e.tone;
        if (toneKeys[t]->getToggleState() != on) toneKeys[t]->setToggleState (on, juce::dontSendNotification);
    }
    analogKey.showValue (proc.apvts.getRawParameterValue ("analog")->load() > 0.5f && (up || ! asat::gate::upgradeAnalog));
    flutterKey.showValue (e.flutter);
    flutterKey.setEnabled (e.tone == asat::tape);
    autoKey.showValue (! e.manualDrive);
    matchKey.showValue (e.match);
    lowKey.showValue (e.lowProtect);
    originalKey.showValue (e.original);
    highKey.showValue (e.highEnd);
    drive.setEnabled (e.manualDrive || drive.locked);
    const bool ll = learning;
    if ((bool) learnButton.getProperties()["lit"] != ll) { learnButton.getProperties().set ("lit", ll); learnButton.repaint(); }
    const auto osT = "OVERSAMPLE " + (e.osChoice == 0 ? juce::String ("AUTO ") : juce::String()) + (e.os == 1 ? juce::String ("OFF") : juce::String (e.os) + "x");
    if (osButton.getButtonText() != osT) osButton.setButtonText (osT);

    // ── LED ──
    ledProgress = -1.0f; ledWarn = false;
    ledRightLabel = "LEVEL";
    ledRightText = e.match ? "MATCHED" : dbText (display.outVsInDb());
    const float pct = proc.apvts.getRawParameterValue ("amount")->load();
    if (e.original)
    {
        ledLabel = "ORIGINAL"; ledText = "THE SOUND WITHOUT AUTOSATURATE";
    }
    else if (learning && ! proc.hasHeardSignal())
    {
        ledLabel = "LEARNING"; ledText = "PRESS PLAY: AUTOSATURATE LISTENS"; ledProgress = 0.0f;
    }
    else if (learning)
    {
        ledLabel = "LEARNING"; ledProgress = proc.getLearnProgress();
        ledText = phase == AutoSaturateAudioProcessor::analysing ? "PICKING THE DRIVE" + ellipsis
                                                                  : "LISTENING" + ellipsis + " " + juce::String (juce::roundToInt (ledProgress * 100.0f)) + "%";
    }
    else if (e.manualDrive)
    {
        ledLabel = "DRIVE " + dbText (e.manualDb);
        ledText = toneWord (e.tone) + dot + amountWord (pct) + (e.mix < 0.995f ? dot + "MIX " + juce::String (juce::roundToInt (e.mix * 100.0f)) : juce::String());
    }
    else
    {
        ledLabel = "AUTO" + dot + asat::sourceName (L.source) + (e.engine < 2 ? dot + "1.0 ENGINE" : juce::String());
        ledText = toneWord (e.tone) + dot + amountWord (pct) + (pct >= 0.5f ? dot + "DRIVE " + dbText (display.shownDrive()) : juce::String());
    }
    repaint (ledArea.expanded (12));
    repaint (secAmount);
}

void AutoSaturateAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.drawImage (background, getLocalBounds().toFloat());
    const bool up = proc.upgraded.load();
    {
        auto r = ledArea.toFloat();
        drawScreen (g, r);
        auto in = r.reduced (20.0f, 11.0f);
        auto right = in.removeFromRight (104.0f);
        const auto col = ledWarn ? Pal::warn : Pal::accent;
        g.setFont (Fonts::led (12.0f, 0.14f));
        glowText (g, ledLabel, in.removeFromTop (16.0f), juce::Justification::centredLeft, Pal::accent.withAlpha (0.75f));
        float fs = 21.0f;
        while (fs > 11.0f && textWidth (Fonts::led (fs, 0.04f), ledText) > in.getWidth() - 6.0f) fs -= 1.0f;
        g.setFont (Fonts::led (fs, 0.04f));
        glowText (g, ledText, in.withTrimmedBottom (ledProgress >= 0.0f ? 6.0f : 0.0f), juce::Justification::centredLeft, col);
        if (ledProgress >= 0.0f)
        {
            auto bar = juce::Rectangle<float> (in.getX(), in.getBottom() - 3.0f, in.getWidth() - 10.0f, 3.0f);
            g.setColour (Pal::accent.withAlpha (0.12f)); g.fillRect (bar);
            g.setColour (Pal::accent); g.fillRect (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, ledProgress)));
        }
        g.setFont (Fonts::led (12.0f, 0.14f));
        glowText (g, ledRightLabel, right.removeFromTop (16.0f), juce::Justification::centredRight, Pal::accent.withAlpha (0.75f));
        g.setFont (Fonts::led (18.0f, 0.04f));
        glowText (g, ledRightText, right, juce::Justification::centredRight, Pal::accent);
    }

    const auto e = proc.resolve();
    auto title = [&] (juce::Rectangle<int> s, const juce::String& t, bool on, bool lockedSection)
    {
        auto r = s.toFloat().withHeight (20.0f).translated (0.0f, 6.0f);
        if (on) { g.setColour (Pal::accent.withAlpha (0.3f)); g.fillEllipse (r.getX() - 2.5f, r.getCentreY() - 6.0f, 12.0f, 12.0f); }
        g.setColour (on ? Pal::accent : Pal::lampOff);
        g.fillEllipse (r.getX() + 1.0f, r.getCentreY() - 3.5f, 7.0f, 7.0f);
        const auto f = Fonts::silkBold (16.0f, 0.22f);
        g.setFont (f);
        g.setColour (Pal::silk);
        g.drawText (t, r.withTrimmedLeft (17.0f), juce::Justification::centredLeft);
        if (lockedSection)
            padlock (g, { r.getX() + 17.0f + textWidth (f, t) + 8.0f, r.getY() + 3.0f, 10.0f, 13.0f }, Pal::silkLo);
    };
    const bool active = proc.mEngage.load() > 0.0f;
    title (secTone, "TONE", active, false);
    title (secAmount, "AMOUNT", active && e.amount > 0.0f, false);
    title (secDrive, "DRIVE", e.manualDrive, ! up && asat::gate::upgradeManualDrive);
    title (secOut, "OUTPUT", e.match, false);

    auto under = [&] (const juce::Slider& s, const juce::String& name, const juce::String& value, float nameSize)
    {
        const auto sb = s.getBounds();
        auto cell = juce::Rectangle<float> ((float) sb.getCentreX() - 70.0f, (float) sb.getBottom() + 4.0f, 140.0f, 16.0f);
        g.setFont (Fonts::silkSemi (nameSize, 0.16f));
        g.setColour (Pal::silk);
        g.drawText (name, cell, juce::Justification::centred);
        g.setFont (Fonts::led (nameSize, 0.04f));
        g.setColour (Pal::accent);
        g.drawText (value, cell.translated (0, nameSize + 4.0f), juce::Justification::centred);
    };
    const float pct = proc.apvts.getRawParameterValue ("amount")->load();
    under (amount, amountWord (pct), juce::String (juce::roundToInt (pct)) + " %", 14.0f);
    under (drive, e.manualDrive ? "DRIVE" : "AUTO", e.manualDrive ? dbText (e.manualDb) : dbText (display.shownDrive()), 12.5f);
    {
        const auto sb = mix.getBounds();
        auto cell = juce::Rectangle<float> ((float) sb.getX() - 10.0f, (float) sb.getBottom() + 2.0f, (float) sb.getWidth() + 20.0f, 14.0f);
        g.setFont (Fonts::silkSemi (12.0f, 0.16f)); g.setColour (Pal::silk);
        g.drawText ("MIX", cell, juce::Justification::centred);
    }
    if (! up)
    {
        g.setFont (Fonts::silkMed (12.0f, 0.06f));
        g.setColour (Pal::silkLo);
        g.drawText ("Free: AUTO DRIVE, AMOUNT, MATCH, TAPE + TUBE, HIGH END. Click a padlock to see the upgrade.",
                    juce::Rectangle<int> (padX, H - 22, 700, 14), juce::Justification::centredLeft);
    }
}
