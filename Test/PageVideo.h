// AutoSaturate sales-page video (Sam, 2 Dec 2026): 1920x1080 30 fps, the real editor full frame + one caption line.
// Included by Test/Main.cpp (uses its makeProc / setParam / readWav). Run:
//   AutoSaturateTest demo <outdir> <sources dir with mix.wav, drums.wav, bass.wav>
// (scripts/video/make_sources.py builds those from 99 Hertz pack audio.) Every step is a real action on the real
// editor (offscreen); the audio is the processor's own output for the same frames, split at each event so a change
// lands on the sample it happens at. LEARN solves run on this thread between blocks (deterministic).
// Writes <outdir>/frames.mp4, audio.wav (32-bit float, unnormalised) and timeline.txt.
// The licence is the full version with no email set, so nothing personal is on screen.
#pragma once
#include "BinaryData.h"
#include <map>
#include <set>

namespace pagevid
{
    static juce::Path arrow()
    {
        juce::Path p;
        p.startNewSubPath (0, 0); p.lineTo (0, 21); p.lineTo (5, 16); p.lineTo (9, 25); p.lineTo (12.5f, 23.5f);
        p.lineTo (8.5f, 15); p.lineTo (15, 15); p.closeSubPath();
        return p;
    }
    static void drawCursor (juce::Graphics& g, juce::Point<float> pos, float pressAmt, juce::Colour accent, float ring)
    {
        if (ring >= 0.0f && ring < 1.0f)
        {
            const float r = 10.0f + 26.0f * ring;
            g.setColour (accent.withAlpha (0.75f * (1.0f - ring)));
            g.drawEllipse (pos.x - r, pos.y - r, r * 2, r * 2, 3.0f);
        }
        auto p = arrow();
        p.applyTransform (juce::AffineTransform::scale (1.45f * (1.0f - 0.12f * pressAmt)).translated (pos));
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.fillPath (p, juce::AffineTransform::translation (2, 3));
        g.setColour (juce::Colours::white);
        g.fillPath (p);
        g.setColour (juce::Colours::black);
        g.strokePath (p, juce::PathStrokeType (1.6f));
    }
    static float ease (float x) { x = juce::jlimit (0.0f, 1.0f, x); return x * x * (3.0f - 2.0f * x); }
    static void findAll (juce::Component& root, const juce::String& text, juce::Array<juce::TextButton*>& out)
    {
        for (auto* c : root.getChildren())
        {
            if (auto* b = dynamic_cast<juce::TextButton*> (c)) if (b->getButtonText() == text) out.add (b);
            findAll (*c, text, out);
        }
    }

    struct Ev
    {
        double t;
        std::function<void()> act;
        std::function<juce::Point<int>()> at;   // where the cursor goes (editor coords), or null
        bool click = true;                      // false = the cursor only points
        juce::Button* press = nullptr;          // drawn pressed around the click
        juce::String caption;
    };
}

// p3d (5 Dec 2026): the same take for the Blender 3D promo, as AutoDrumsTest promo3d does it: clean faceplate frames at 3x
// (cursor + click rings painted on, no caption, no PLAYING line), about 3.4 s more after the bass for the end card, and
// layout.json (raised parts with the spans they're on screen, clicks, captions) for the 3D buttons and knobs.
static void pageVideo (const juce::File& dir, const juce::File& srcDir, bool p3d = false)
{
    using namespace pagevid;
    std::printf (p3d ? "\n== promo3d take ==\n" : "\n== page video (1920x1080) ==\n");
    dir.createDirectory();
    int VW = 1920, VH = 1080;
    constexpr int fps = 30;
    const double sr = SR;
    const int spf = (int) std::lround (sr / fps);
    const juce::Colour accent (0xffe8743b), silk (0xffe4e5e7);
    const auto med = juce::Typeface::createSystemTypefaceFor (BinaryData::BarlowCondensedMedium_ttf, (size_t) BinaryData::BarlowCondensedMedium_ttfSize);
    auto font = [med] (float size) { return juce::Font (juce::FontOptions (med).withHeight (size)).withExtraKerningFactor (0.04f); };

    // the three sources (99 Hertz pack audio, see scripts/video/make_sources.py)
    struct Src { const char* file; const char* shown; Buf b; };
    Src srcs[] = { { "mix.wav", "TECH HOUSE MIX", {} }, { "drums.wav", "DRUM LOOP", {} }, { "bass.wav", "BASS LOOP", {} } };
    for (auto& s : srcs)
    {
        s.b = readWav (srcDir.getChildFile (s.file), 60.0);
        if (s.b.getNumSamples() == 0) { check (false, juce::String ("page video: missing ") + s.file + " in " + srcDir.getFullPathName()); return; }
    }

    auto p = makeProc (hz::LicenceInfo::pro, sr, spf);
    { hz::LicenceInfo li; li.kind = hz::LicenceInfo::pro; p->setLicenceInfo (li); }   // full version, no email anywhere
    std::unique_ptr<juce::AudioProcessorEditor> edp (p->createEditor());
    auto* ed = dynamic_cast<AutoSaturateAudioProcessorEditor*> (edp.get());
    auto btn = [ed] (const juce::String& t) -> juce::TextButton*
    {
        juce::Array<juce::TextButton*> a; findAll (*ed, t, a);
        return a.isEmpty() ? nullptr : a[0];
    };
    auto* learnB = btn ("LEARN"); auto* tapeB = btn ("TAPE"); auto* tubeB = btn ("TUBE"); auto* origB = btn ("ORIGINAL"); auto* highB = btn ("HIGH END");
    juce::Slider* amountDial = nullptr;
    for (auto* c : ed->getChildren())
        if (auto* s = dynamic_cast<juce::Slider*> (c))
            if (amountDial == nullptr || s->getWidth() > amountDial->getWidth()) amountDial = s;   // AMOUNT is the big dial
    check (learnB && tapeB && tubeB && origB && highB && amountDial, "page video: found every control");
    if (! (learnB && tapeB && tubeB && origB && highB && amountDial)) return;

    auto centreOf = [ed] (juce::Component* c) { return ed->getLocalArea (c, c->getLocalBounds()).getCentre(); };
    const juce::Point<int> ledPt (893, 333), levelPt (796, 76);   // HEARD: <source> on the screen / the LED's LEVEL MATCHED

    // ── Story v2 (Sam, 4 Dec: "turn it down at first, it's not obvious what it's doing"; the TTS vocal is out):
    //    mix with AMOUNT at 0 (clean) -> AUTO DRIVE learns -> AMOUNT slowly up to 70 % so you hear it grow -> ORIGINAL A/B
    //    at that strong setting (same level) -> TUBE -> HIGH END -> a drum loop and a bass, LEARN each time.
    //    Changes land on the mix's bar lines (130 BPM).
    const double bpm = 130.0, bar = 4.0 * 60.0 / bpm, td = 0.6;
    auto B = [=] (double b) { return td + b * bar; };
    int cur = -1; int pos = 0;            // playing source, read position
    juce::String playing;
    auto play = [&] (int s) { cur = s; pos = 0; playing = srcs[s].shown; };
    auto click = [] (juce::Button* b) { if (b != nullptr && b->onClick) b->onClick(); };
    const float amountFrom = 0.0f, amountTo = 70.0f;   // 4 Dec retune: 70 % ~ HG-2 with IN on (Sam liked 67 %); 90 % is now heavier
    const double dragAt = B (4.0), dragLen = 3.0 * bar;
    const float dragPx = p3d ? 120.0f * 3.0f / 1.46f : 120.0f;
    setParam (*p, "amount", amountFrom);

    std::vector<Ev> ev;
    ev.push_back ({ 0.0, nullptr, nullptr, false, nullptr, "A mix with no saturation. Press play." });
    ev.push_back ({ td, [&] { play (0); }, nullptr, false, nullptr, {} });
    ev.push_back ({ td + 1.0, nullptr, [&] { return centreOf (learnB); }, false, nullptr, "AUTO DRIVE listens to it first." });
    ev.push_back ({ B (2.6), nullptr, [&] { return centreOf (amountDial); }, false, nullptr, "AMOUNT is at 0. This is the plain mix." });
    ev.push_back ({ dragAt, nullptr, [&] { return centreOf (amountDial); }, true, nullptr, "Now turn AMOUNT up. Listen to it get thicker." });
    ev.push_back ({ B (7.0) + 0.2, nullptr, nullptr, false, nullptr, "70 %. Thicker, more detail, and no louder." });
    ev.push_back ({ B (8.0) - 0.02, [&] { setParam (*p, "original", 1.0f); }, [&] { return centreOf (origB); }, true, origB, "ORIGINAL: without it. Thinner." });
    ev.push_back ({ B (9.0) - 0.02, [&] { setParam (*p, "original", 0.0f); }, [&] { return centreOf (origB); }, true, origB, "With it. Same level, only the sound changes." });
    ev.push_back ({ B (10.0) - 0.02, [&] { setParam (*p, "original", 1.0f); }, [&] { return centreOf (origB); }, true, origB, "Without..." });
    ev.push_back ({ B (11.0) - 0.02, [&] { setParam (*p, "original", 0.0f); }, [&] { return centreOf (origB); }, true, origB, "...with." });
    ev.push_back ({ B (11.5), nullptr, [&] { return levelPt; }, false, nullptr, {} });
    ev.push_back ({ B (12.0) - 0.02, [&] { click (tubeB); }, [&] { return centreOf (tubeB); }, true, tubeB, "TUBE: more bite." });
    ev.push_back ({ B (13.5) - 0.02, [&] { setParam (*p, "highEnd", 1.0f); }, [&] { return centreOf (highB); }, true, highB, "HIGH END: the top opens up." });
    ev.push_back ({ B (15.0) - 0.02, [&] { play (1); }, nullptr, false, nullptr, "Now a drum loop. Press LEARN." });
    ev.push_back ({ B (15.0) + 0.3, [&] { click (learnB); }, [&] { return centreOf (learnB); }, true, learnB, {} });
    // The "it hears ..." captions land when LEARN has actually finished; the next source starts on the bar line after
    // the drums are learned + 2 s, and the video ends 4 s after the bass is learned.
    int waiting = -1;   // 1 = drums LEARN running, 2 = bass LEARN running
    double endT = 70.0, stopAt = 66.0;
    auto sortRest = [&] (size_t from) { std::sort (ev.begin() + (long) from, ev.end(), [] (const Ev& a, const Ev& b) { return a.t < b.t; }); };
    ev.back().act = [&] { click (learnB); waiting = 1; };
    auto heard = [&] (double now, size_t nextIdx)
    {
        if (waiting == 1)
        {
            ev.push_back ({ now, nullptr, [&] { return ledPt; }, false, nullptr, "It hears drums and sets the drive." });
            const double v = B (std::ceil (((now + 2.5) - td) / bar));
            ev.push_back ({ v - 0.02, [&] { play (2); }, nullptr, false, nullptr, "Now a bass. LEARN again." });
            ev.push_back ({ v + 0.3, [&] { click (learnB); waiting = 2; }, [&] { return centreOf (learnB); }, true, learnB, {} });
        }
        else
        {
            ev.push_back ({ now, nullptr, [&] { return ledPt; }, false, nullptr, "It hears a bass. Same level, more weight." });
            endT = now + (p3d ? 4.0 + 3.4 : 4.0);
            stopAt = now + 4.0;
        }
        waiting = -1;
        sortRest (nextIdx);
    };
    std::sort (ev.begin(), ev.end(), [] (const Ev& a, const Ev& b) { return a.t < b.t; });

    auto mp4 = dir.getChildFile ("frames.mp4");
    mp4.deleteFile();
    if (p3d) { VW = ed->getWidth() * 3; VH = ed->getHeight() * 3; }
    const juce::String cmd = "/opt/homebrew/bin/ffmpeg -loglevel error -y -f rawvideo -pix_fmt bgra -s " + juce::String (VW) + "x" + juce::String (VH)
                             + " -r 30 -i - -c:v libx264 -crf " + (p3d ? "10" : "12") + " -preset medium -pix_fmt yuv420p \"" + mp4.getFullPathName() + "\"";
    FILE* pipe = popen (cmd.toRawUTF8(), "w");
    const int maxFrames = 70 * fps;
    Buf all (2, maxFrames * spf), dryAll (2, maxFrames * spf);
    all.clear(); dryAll.clear();
    const float sc = p3d ? 3.0f : 1.46f;   // 1040x660 -> 1518x964 (the same frame as the AutoChop / AutoDrums videos)
    const int ew = juce::roundToInt (ed->getWidth() * sc), eh = juce::roundToInt (ed->getHeight() * sc);
    const int ex = p3d ? 0 : (VW - ew) / 2, ey = p3d ? 0 : 22;
    struct PartSeen { juce::String kind, name; juce::Rectangle<int> rect; double from = -1.0; juce::Array<juce::var> spans; };
    std::map<juce::String, PartSeen> partSeen;   // p3d: every raised part (button, knob) and when it's on screen
    auto sampleParts = [&] (double t)
    {
        std::set<juce::String> now;
        std::function<void (juce::Component&)> walk = [&] (juce::Component& c)
        {
            for (auto* ch : c.getChildren())
            {
                if (! ch->isVisible()) continue;
                const auto r = ed->getLocalArea (ch->getParentComponent(), ch->getBounds());
                juce::String kind, name;
                if (auto* b = dynamic_cast<juce::Button*> (ch); b != nullptr && r.getWidth() >= 16 && r.getHeight() >= 16)
                { kind = b->getProperties().contains ("pill") ? "pill" : "button"; name = b->getButtonText(); }
                else if (auto* sl = dynamic_cast<juce::Slider*> (ch); sl != nullptr && sl->isRotary()) { kind = "knob"; name = sl->getName(); }
                else { walk (*ch); continue; }
                const auto key = kind + "|" + name + "|" + r.toString();
                now.insert (key);
                auto& pv = partSeen[key];
                if (pv.kind.isEmpty()) { pv.kind = kind; pv.name = name; pv.rect = r; }
                if (pv.from < 0.0) pv.from = t;
            }
        };
        walk (*ed);
        for (auto& [key, pv] : partSeen)
            if (pv.from >= 0.0 && now.count (key) == 0) { pv.spans.add (juce::var (juce::Array<juce::var> { pv.from, t })); pv.from = -1.0; }
    };
    auto toFrame = [&] (juce::Point<int> e) { return juce::Point<float> (ex + e.x * sc, ey + e.y * sc); };
    juce::Image frame (juce::Image::ARGB, VW, VH, true);
    size_t next = 0;
    juce::String caption, prevCaption, timeline;
    double captionAt = -10.0;
    const juce::Point<float> restPt ((float) VW * 0.5f, (float) VH * 0.62f);

    auto cursorAt = [&] (double t, float& pressAmt, float& ring)
    {
        pressAmt = 0.0f; ring = -1.0f;
        juce::Point<float> from = restPt; double fromT = -1.0;
        for (auto& e : ev)
        {
            if (! e.at) continue;
            auto pt = toFrame (e.at());
            if (e.t <= t)
            {
                if (e.t != dragAt) from = pt;
                else   // AMOUNT: press on the dial and drag up
                {
                    const float k = ease ((float) ((t - dragAt) / dragLen));
                    from = pt + juce::Point<float> (0.0f, -dragPx * k);
                    if (t < dragAt + dragLen + 0.1) pressAmt = 1.0f;
                }
                fromT = e.t;
                if (e.click && t - e.t < 0.45) ring = (float) ((t - e.t) / 0.45);
                if (e.click && t - e.t < 0.12) pressAmt = 1.0f;
                continue;
            }
            const double start = fromT < 0 ? 0.2 : juce::jmax (fromT + 0.08, e.t - (e.click ? 0.3 : 0.5));
            if (t < start) return from;
            if (e.click && e.t - t < 0.06) pressAmt = 1.0f;
            return from + (pt - from) * ease ((float) ((t - start) / (e.t - (e.click ? 0.06 : 0.0) - start)));
        }
        return from;
    };

    int frames = 0;
    for (int f = 0; f < maxFrames && (double) f / fps < endT; ++f, frames = f)
    {
        const double t0 = (double) f / fps, t1 = (double) (f + 1) / fps;
        if (t0 >= dragAt && t0 <= dragAt + dragLen + 0.05)
            setParam (*p, "amount", amountFrom + (amountTo - amountFrom) * ease ((float) ((t0 - dragAt) / dragLen)));
        else if (t0 > dragAt + dragLen + 0.05 && t0 < dragAt + dragLen + 0.1) setParam (*p, "amount", amountTo);
        int done = 0;
        while (done < spf)
        {
            const double tNow = t0 + done / sr;
            if (next < ev.size() && ev[next].t <= tNow + 1e-9)
            {
                auto& e = ev[next++];
                if (e.act) e.act();
                if (e.caption.isNotEmpty()) { prevCaption = caption; caption = e.caption; captionAt = e.t; }
                timeline << juce::String (e.t, 2) << " s  " << (e.caption.isNotEmpty() ? e.caption : juce::String ("  (") + (e.at ? (e.click ? "click" : "point") : "audio") + ")") << "\n";
                continue;
            }
            int n = spf - done;
            if (next < ev.size() && ev[next].t < t1) n = juce::jlimit (1, spf - done, (int) std::ceil ((ev[next].t - tNow) * sr));
            Buf b (2, n); b.clear();
            if (cur >= 0)
            {
                const auto& s = srcs[cur].b;
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < n; ++i) b.setSample (c, i, s.getSample (juce::jmin (c, s.getNumChannels() - 1), (pos + i) % s.getNumSamples()));
                pos = (pos + n) % s.getNumSamples();
            }
            for (int c = 0; c < 2; ++c) dryAll.copyFrom (c, f * spf + done, b, c, 0, n);
            juce::MidiBuffer m;
            p->processBlock (b, m);
            p->runWorkerNow();
            if (waiting > 0 && p->getPhase() == AutoSaturateAudioProcessor::following) heard (tNow + n / sr, next);
            for (int c = 0; c < 2; ++c) all.copyFrom (c, f * spf + done, b, c, 0, n);
            done += n;
        }
        for (auto& e : ev) if (e.press != nullptr)
        {
            if (t0 > e.t - 0.07 && t0 < e.t + 0.12) e.press->setState (juce::Button::buttonDown);
            else if (t0 >= e.t + 0.12 && t0 < e.t + 0.2) e.press->setState (juce::Button::buttonNormal);
        }
        ed->timerCallback();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (1);
        if (p3d) sampleParts (t0);
        {
            juce::Graphics g (frame);
            g.fillAll (juce::Colour (0xff0e0f11));
            g.drawImageAt (ed->createComponentSnapshot (ed->getLocalBounds(), true, sc), ex, ey);
            const juce::Rectangle<int> capArea (0, ey + eh + 8, VW, VH - (ey + eh + 8) - 6);
            const float k = juce::jlimit (0.0f, 1.0f, (float) ((t0 - captionAt) / 0.25));
            g.setFont (font (36.0f));
            if (! p3d && k < 1.0f && prevCaption.isNotEmpty()) { g.setColour (silk.withAlpha (1.0f - k)); g.drawText (prevCaption, capArea, juce::Justification::centred); }
            g.setColour (silk.withAlpha (p3d ? 0.0f : k));
            g.drawText (caption, capArea, juce::Justification::centred);
            if (playing.isNotEmpty() && ! p3d)   // what's playing through it, small, under the left edge of the plugin
            {
                g.setFont (font (22.0f));
                g.setColour (accent.withAlpha (0.85f));
                g.fillEllipse ((float) ex + 6.0f, (float) capArea.getCentreY() - 5.0f, 10.0f, 10.0f);
                g.setColour (silk.withAlpha (0.55f));
                g.drawText ("PLAYING: " + playing, juce::Rectangle<int> (ex + 24, capArea.getY(), 400, capArea.getHeight()), juce::Justification::centredLeft);
            }
            float pressAmt, ring;
            const auto cp = cursorAt (t0, pressAmt, ring);
            if (p3d) g.addTransform (juce::AffineTransform::scale (sc / 1.46f, sc / 1.46f, cp.x, cp.y));   // cursor sized for the 3x faceplate
            drawCursor (g, cp, pressAmt, accent, ring);
        }
        juce::Image::BitmapData bd (frame, juce::Image::BitmapData::readOnly);
        for (int y = 0; y < VH; ++y) fwrite (bd.getLinePointer (y), 4, (size_t) VW, pipe);
        if (f % (fps * 5) == 0)
        {
            const auto L = p->getLearned();
            std::printf ("  %5.1f s  phase %d  learned %s  drive %+.1f  amount %.0f\n", t0, p->getPhase(), L.valid ? asat::sourceName (L.source) : "-", L.driveDb,
                         p->apvts.getRawParameterValue ("amount")->load());
        }
    }
    pclose (pipe);
    all.setSize (2, frames * spf, true);
    const double seconds = (double) frames / fps;
    {
        auto wav = dir.getChildFile ("audio.wav");
        wav.deleteFile();
        std::unique_ptr<juce::OutputStream> os (wav.createOutputStream());
        juce::WavAudioFormat fmt;   // 32-bit float: the finish script sets the level
        auto w = fmt.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (sr).withNumChannels (2).withBitsPerSample (32));
        if (w) w->writeFromAudioSampleBuffer (all, 0, all.getNumSamples());
    }
    {   // what went in (for checking; not part of the video)
        auto wav = dir.getChildFile ("input.wav");
        wav.deleteFile();
        std::unique_ptr<juce::OutputStream> os (wav.createOutputStream());
        juce::WavAudioFormat fmt;
        auto w = fmt.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (sr).withNumChannels (2).withBitsPerSample (32));
        if (w) w->writeFromAudioSampleBuffer (dryAll, 0, all.getNumSamples());
    }
    if (p3d)
    {   // layout.json for Blender: editor px (1x), times in seconds from the take's start
        auto rectVar = [] (juce::Rectangle<int> r) { juce::Array<juce::var> a { r.getX(), r.getY(), r.getWidth(), r.getHeight() }; return juce::var (a); };
        juce::Array<juce::var> parts, clicks, caps;
        for (auto& [key, pv] : partSeen)
        {
            if (pv.from >= 0.0) pv.spans.add (juce::var (juce::Array<juce::var> { pv.from, seconds }));
            juce::DynamicObject::Ptr o = new juce::DynamicObject();
            o->setProperty ("kind", pv.kind); o->setProperty ("name", pv.name); o->setProperty ("rect", rectVar (pv.rect)); o->setProperty ("vis", pv.spans);
            parts.add (juce::var (o.get()));
        }
        for (auto& e : ev)
        {
            if (e.at && e.click)
            {
                juce::DynamicObject::Ptr o = new juce::DynamicObject(); auto pt = e.at();
                o->setProperty ("t", e.t); o->setProperty ("x", pt.x); o->setProperty ("y", pt.y);
                if (e.t == dragAt) o->setProperty ("dur", dragLen);
                clicks.add (juce::var (o.get()));
            }
            if (e.caption.isNotEmpty()) { juce::DynamicObject::Ptr o = new juce::DynamicObject(); o->setProperty ("t", e.t); o->setProperty ("text", e.caption); caps.add (juce::var (o.get())); }
        }
        juce::DynamicObject::Ptr Lj = new juce::DynamicObject();
        Lj->setProperty ("editor", juce::Array<juce::var> { ed->getWidth(), ed->getHeight() });
        Lj->setProperty ("scale", sc); Lj->setProperty ("fps", fps); Lj->setProperty ("seconds", seconds); Lj->setProperty ("bpm", bpm);
        Lj->setProperty ("bar", bar); Lj->setProperty ("stopAt", stopAt);
        Lj->setProperty ("parts", parts); Lj->setProperty ("clicks", clicks); Lj->setProperty ("captions", caps);
        dir.getChildFile ("layout.json").replaceWithText (juce::JSON::toString (juce::var (Lj.get())));
    }
    const auto L = p->getLearned();
    timeline << "sources: mix / drums / bass; last LEARN heard " << (L.valid ? asat::sourceName (L.source) : "-") << "\n";
    dir.getChildFile ("timeline.txt").replaceWithText (timeline);
    std::printf ("%s", timeline.toRawUTF8());
    const float peak = all.getMagnitude (0, all.getNumSamples());
    check (mp4.getSize() > 100000 && peak > 0.05f, "page video: frames + audio written (peak " + juce::String (peak, 2) + ", " + juce::String (seconds, 1) + " s)");
    edp = nullptr;
}
