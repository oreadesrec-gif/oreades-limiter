#include "PluginEditor.h"

using namespace ui;

namespace
{
constexpr float kLow = 20.0f, kHigh = 20000.0f;
constexpr float kCutRange = 6.0f;    // dB of reduction across the graph
float toDb (float reduction) { return -juce::Decibels::gainToDecibels (juce::jmax (0.001f, 1.0f - reduction)); }
}

//==============================================================================
SpectrumView::SpectrumView (LimiterProcessor& p) : processor (p)
{
    re.resize (kSize); im.resize (kSize); window.resize (kSize);
    for (int i = 0; i < kSize; ++i) window[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / kSize);
    level.fill (-120.0f);
}

float SpectrumView::xFor (float hz) const { return (float) getWidth() * std::log (hz / kLow) / std::log (kHigh / kLow); }

void SpectrumView::refresh()
{
    float chunk[2048];
    int got, total = 0;
    while ((got = processor.readScope (chunk, 2048)) > 0)
    {
        for (int i = 0; i < got; ++i) { history[(size_t) writePos] = chunk[i]; writePos = (writePos + 1) % kSize; }
        total += got;
    }

    if (total > 0)
    {
        for (int i = 0; i < kSize; ++i)
        {
            re[(size_t) i] = history[(size_t) ((writePos + i) % kSize)] * window[(size_t) i];
            im[(size_t) i] = 0.0f;
        }
        fft.forward (re.data(), im.data());
    }
    const double rate = juce::jmax (1.0, processor.getSampleRate());
    for (int p = 0; p < kPoints; ++p)
    {
        float now = -120.0f;
        if (total > 0)
        {
            // power in a sixth of an octave, tilted so that music looks level
            const double hz = kLow * std::pow ((double) kHigh / kLow, (double) p / (kPoints - 1));
            const double lo = hz * 0.944 * kSize / rate, hi = hz * 1.059 * kSize / rate;
            double power = 0.0;
            int k = juce::jmax (1, (int) std::floor (lo));
            const int last = juce::jmin (kSize / 2 - 1, (int) std::ceil (hi));
            int count = 0;
            for (; k <= last; ++k, ++count) power += (double) re[(size_t) k] * re[(size_t) k] + (double) im[(size_t) k] * im[(size_t) k];
            if (count > 0) power *= juce::jmax (1.0, hi - lo) / count;
            now = (float) (10.0 * std::log10 (power * 16.0 / ((double) kSize * kSize) + 1.0e-12));
        }
        auto& l = level[(size_t) p];
        l = now > l ? l + 0.6f * (now - l) : juce::jmax (now, l - 1.3f);
    }

    wideNow = toDb (processor.engine.takeWideReduction());
    wideShown = juce::jmax (wideNow, wideShown * 0.86f);
    clipNow = toDb (processor.engine.takeClipReduction());
    mostSelective = 0.0f;
    for (int b = 0; b < limiter::Engine::kBands; ++b)
    {
        // In stereo the middle and the sides of a band lose the same.
        const float m = toDb (processor.engine.takeBandReduction (b)), s = toDb (processor.engine.takeSideReduction (b));
        mostSelective = juce::jmax (mostSelective, m, s);
        bands[(size_t) b] = juce::jmax (m, bands[(size_t) b] * 0.86f);
        sides[(size_t) b] = juce::jmax (s, sides[(size_t) b] * 0.86f);
    }
    repaint();
}

void SpectrumView::paint (juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat();
    const float w = area.getWidth(), h = area.getHeight() - 20.0f;
    g.setColour (field);
    g.fillRoundedRectangle (area, 6.0f);
    juce::Path clip;
    clip.addRoundedRectangle (area, 6.0f);
    g.saveState();
    g.reduceClipRegion (clip);

    g.setFont (font (11.0f));
    for (float hz : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
    {
        const float x = xFor (hz);
        g.setColour (line.withAlpha (0.6f));
        g.drawVerticalLine (juce::roundToInt (x), 0.0f, h);
        g.setColour (dim);
        g.drawText (hz < 1000.0f ? juce::String ((int) hz) : juce::String ((int) (hz / 1000.0f)) + " k",
                    juce::Rectangle<float> (x - 20, h + 3, 40, 14), juce::Justification::centred);
    }
    for (int db : { 1, 2, 3, 4, 5 })
    {
        const float y = h * (float) db / kCutRange;
        g.setColour (line.withAlpha (0.6f));
        g.drawHorizontalLine (juce::roundToInt (y), 0.0f, w);
        g.setColour (dim);
        g.drawText (number ((float) -db, 0), juce::Rectangle<float> (w - 34, y - 15, 28, 14), juce::Justification::centredRight);
    }

    // the music
    juce::Path wave;
    for (int p = 0; p < kPoints; ++p)
    {
        const float x = w * (float) p / (kPoints - 1);
        const float y = juce::jmap (juce::jlimit (-78.0f, 0.0f, level[(size_t) p]), -78.0f, 0.0f, h, h * 0.12f);
        p == 0 ? wave.startNewSubPath (x, y) : wave.lineTo (x, y);
    }
    auto body = wave;
    body.lineTo (w, h);
    body.lineTo (0, h);
    body.closeSubPath();
    g.setColour (music.withAlpha (0.22f));
    g.fillPath (body);
    g.setColour (music.withAlpha (0.9f));
    g.strokePath (wave, juce::PathStrokeType (1.4f));

    // what is taken from it, hanging from the top
    constexpr int nb = limiter::Engine::kBands;
    const bool split = processor.state.getRawParameterValue ("midside")->load() > 0.5f;
    const auto sideAt = [this] (int b) { return sides[(size_t) juce::jlimit (0, nb - 1, b)] + wideShown; };
    const auto midAt = [this] (int b) { return bands[(size_t) juce::jlimit (0, nb - 1, b)] + wideShown; };
    const auto cutAt = [&] (int b) { return juce::jmax (midAt (b), sideAt (b)); };
    float most = 0.0f; int where = 0;
    for (int b = 0; b < nb; ++b) if (cutAt (b) > most) { most = cutAt (b); where = b; }

    if (most > 0.02f)
    {
        const auto yFor = [h] (float db) { return h * juce::jmin (db, kCutRange) / kCutRange; };
        const auto trace = [&] (auto&& at)
        {
            juce::Path curve;
            curve.startNewSubPath (0.0f, yFor (at (0)));
            float lastX = 0.0f, lastY = yFor (at (0));
            for (int b = 0; b <= nb; ++b)
            {
                const float x = b == nb ? w : xFor (processor.engine.bandCentre (b)), y = yFor (at (b)), mid = 0.5f * (x + lastX);
                curve.cubicTo (mid, lastY, mid, y, x, y);
                lastX = x; lastY = y;
            }
            return curve;
        };
        // In mid/side: the middle filled, the sides as a line of their own.
        const auto curve = split ? trace (midAt) : trace (cutAt);
        auto fill = curve;
        fill.lineTo (w, 0); fill.lineTo (0, 0); fill.closeSubPath();
        g.setColour (cut.withAlpha (0.24f));
        g.fillPath (fill);
        g.setColour (cut);
        g.strokePath (curve, juce::PathStrokeType (2.0f));
        if (split)
        {
            g.setColour (text.withAlpha (0.85f));
            g.strokePath (trace (sideAt), juce::PathStrokeType (1.5f));
        }
        if (wideShown > 0.02f)
        {
            const float y = yFor (wideShown);
            const float dash[] { 4.0f, 4.0f };
            g.setColour (wide);
            g.drawDashedLine ({ 0.0f, y, w, y }, dash, 2, 1.2f);
        }
        if (most > 0.1f)
        {
            const float hz = processor.engine.bandCentre (where);
            const bool local = most - wideShown > 0.1f;
            juce::String label = number (-most) + " dB";
            if (local) label << "  " << (hz < 1000.0f ? juce::String (juce::roundToInt (hz / 10.0f) * 10) + " Hz" : number (hz / 1000.0f) + " kHz");
            if (local && split) label << (sideAt (where) > midAt (where) ? "  Side" : "  Mid");
            const float x = juce::jlimit (6.0f, w - 190.0f, local ? xFor (hz) - 80.0f : w * 0.5f - 80.0f);
            g.setColour (text);
            g.setFont (font (14.0f, 600));
            g.drawText (label, juce::Rectangle<float> (x, juce::jmin (yFor (most) + 7.0f, h - 24.0f), 180, 18), juce::Justification::centred);
        }
    }
    if (split)
    {
        g.setFont (font (11.5f, 500));
        auto legend = juce::Rectangle<float> (10.0f, h - 20.0f, 200.0f, 15.0f);
        g.setColour (cut);
        g.drawText ("Mid", legend.removeFromLeft (34.0f), juce::Justification::centredLeft);
        g.setColour (text.withAlpha (0.85f));
        g.drawText ("Side", legend, juce::Justification::centredLeft);
    }
    g.restoreState();
}

//==============================================================================
void HistoryView::add (const Moment& m)
{
    moments[(size_t) pos] = m;
    pos = (pos + 1) % kPoints;
    if (isVisible()) repaint();
}

void HistoryView::paint (juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat();
    g.setColour (field);
    g.fillRoundedRectangle (area, 8.0f);
    const float w = area.getWidth(), h = area.getHeight();
    const float raisedLane = riding ? h * 0.22f : 0.0f, takenLane = h * 0.30f, outTop = raisedLane + takenLane, bottom = h - 20.0f;
    const auto at = [this] (int i) -> const Moment& { return moments[(size_t) ((pos + i) % kPoints)]; };
    const auto xFor = [w] (int i) { return w * (float) i / (float) (kPoints - 1); };
    const auto shape = [&] (float zero, const std::function<float (const Moment&)>& y, juce::Colour c, float fillAlpha)
    {
        juce::Path p;
        for (int i = 0; i < kPoints; ++i) { if (i == 0) p.startNewSubPath (0.0f, y (at (0))); else p.lineTo (xFor (i), y (at (i))); }
        auto body = p;
        body.lineTo (w, zero);
        body.lineTo (0.0f, zero);
        body.closeSubPath();
        g.setColour (c.withAlpha (fillAlpha));
        g.fillPath (body);
        g.setColour (c);
        g.strokePath (p, juce::PathStrokeType (1.3f));
    };
    juce::Path rounded;
    rounded.addRoundedRectangle (area, 8.0f);
    g.saveState();
    g.reduceClipRegion (rounded);

    // seconds
    g.setFont (font (11.0f));
    for (int s = 5; s <= 15; s += 5)
    {
        const float x = w * (1.0f - (float) s / 20.0f);
        g.setColour (line.withAlpha (0.6f));
        g.fillRect (x, 0.0f, 1.0f, bottom);
        g.setColour (dim);
        g.drawText (utf8 ("\xe2\x88\x92") + juce::String (s) + " s", juce::Rectangle<float> (x - 25.0f, bottom + 2.0f, 50.0f, 15.0f), juce::Justification::centred);
    }

    // what comes out: peaks, from -48 dB up to 0
    constexpr float low = -48.0f;
    const auto outY = [&] (float dB) { return juce::jmap (juce::jlimit (low, 0.0f, dB), low, 0.0f, bottom, outTop + 14.0f); };
    shape (bottom, [&] (const Moment& m) { return outY (m.out); }, music, 0.30f);
    g.setColour (cut.withAlpha (0.8f));
    g.fillRect (0.0f, outY (ceiling), w, 1.0f);

    // what is taken, hanging from the top of its lane, 6 dB deep
    g.setColour (bg.withAlpha (0.45f));
    g.fillRect (0.0f, raisedLane, w, takenLane);
    const auto takenY = [&] (float dB) { return raisedLane + (takenLane - 6.0f) * juce::jmin (dB, 6.0f) / 6.0f; };
    shape (raisedLane, [&] (const Moment& m) { return takenY (m.selective); }, cut, 0.35f);
    shape (raisedLane, [&] (const Moment& m) { return takenY (m.wide); }, wide, 0.35f);
    shape (raisedLane, [&] (const Moment& m) { return takenY (m.clip); }, clipped, 0.35f);

    // what is raised, standing on the floor of its lane, 12 dB high
    if (riding) shape (raisedLane - 1.0f, [&] (const Moment& m) { return raisedLane - 1.0f - (raisedLane - 8.0f) * juce::jmin (m.raised, 12.0f) / 12.0f; }, raised, 0.30f);

    // each lane says what it is, and how much there is of it now
    const auto& now = at (kPoints - 1);
    g.setFont (font (12.0f, 600));
    const auto label = [&] (float y, const juce::String& t, juce::Colour c, float x = 12.0f)
    {
        const float width = juce::GlyphArrangement::getStringWidth (font (12.0f, 600), t) + 10.0f;
        g.setColour (bg.withAlpha (0.65f));
        g.fillRoundedRectangle (x - 5.0f, y, width, 17.0f, 4.0f);
        g.setColour (c);
        g.drawText (t, juce::Rectangle<float> (x, y, width, 17.0f), juce::Justification::centredLeft);
        return x + width + 6.0f;
    };
    if (riding) label (6.0f, "Raised  +" + juce::String (now.raised, 1) + " dB", raised);
    {
        const float y = raisedLane + takenLane - 22.0f;
        float x = label (y, "Taken by the bands", cut);
        x = label (y, "wideband", wide, x);
        label (y, "clip", clipped, x);
    }
    label (bottom - 21.0f, "Output peaks", music.brighter (0.4f));
    g.restoreState();
}

//==============================================================================
MeterView::MeterView (LimiterProcessor& p) : processor (p)
{
    setTooltip ("Click to reset the readings. Integrated loudness and loudness range are those of everything played since the last reset.");
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

float MeterView::refresh()
{
    float top = -100.0f;
    for (int c = 0; c < 2; ++c)
    {
        const float now = juce::Decibels::gainToDecibels (processor.takeOutputPeak (c));
        shown[c] = juce::jmax (now, shown[c] - 0.7f);
        peakMax = juce::jmax (peakMax, now);
        top = juce::jmax (top, now);
    }
    repaint();
    return top;
}

void MeterView::mouseUp (const juce::MouseEvent&)
{
    peakMax = -100.0f;
    processor.loudness.requestReset();
}

void MeterView::paint (juce::Graphics& g)
{
    auto area = getLocalBounds();
    auto bars = area.removeFromLeft (44).toFloat();
    area.removeFromLeft (18);
    constexpr float low = -48.0f;
    for (int c = 0; c < 2; ++c)
    {
        auto bar = bars.removeFromLeft (18.0f);
        bars.removeFromLeft (6.0f);
        g.setColour (field);
        g.fillRoundedRectangle (bar, 3.0f);
        const float level = juce::jlimit (0.0f, 1.0f, (shown[c] - low) / -low);
        if (level > 0.0f)
        {
            g.setColour (music);
            g.fillRoundedRectangle (bar.removeFromBottom (bar.getHeight() * level), 3.0f);
        }
    }
    const float ceiling = processor.state.getRawParameterValue ("ceiling")->load();
    g.setColour (cut);
    g.fillRect (0.0f, (float) getHeight() * (ceiling / low), 42.0f, 2.0f);

    const auto show = [&] (const juce::String& name, float value, const juce::String& unit, bool big)
    {
        g.setColour (dim);
        g.setFont (font (12.0f));
        g.drawText (name, area.removeFromTop (16), juce::Justification::centredLeft);
        auto row = area.removeFromTop (big ? 38 : 26);
        const auto f = font (big ? 31.0f : 19.0f, 500);
        const auto shownText = value <= -70.0f ? utf8 ("\xe2\x80\x93") : number (value);
        g.setColour (text);
        g.setFont (f);
        const int width = juce::roundToInt (juce::GlyphArrangement::getStringWidth (f, shownText)) + 4;
        g.drawText (shownText, row, juce::Justification::centredLeft);
        g.setColour (dim);
        g.setFont (font (11.5f));
        g.drawText (unit, row.withTrimmedLeft (width + 3).withTrimmedTop (big ? 9 : 3), juce::Justification::centredLeft);
        area.removeFromTop (juce::jmin (16, getHeight() / 26));
    };
    show ("Integrated", processor.loudness.integrated, "LUFS", true);
    show ("Short-term", processor.loudness.shortTerm, "LUFS", false);
    show ("Momentary", processor.loudness.momentary, "LUFS", false);
    show ("Loudness range", processor.loudness.range, "LU", false);
    show ("True peak max", peakMax, "dBTP", false);
}

//==============================================================================
LimiterEditor::LimiterEditor (LimiterProcessor& p)
    : AudioProcessorEditor (p), processor (p), spectrum (p), meters (p),
      listen ({ "Master", "Original", "Delta" }, { "The final result", "The input signal, without the gain or the limiter", "Only what the limiter removes" }),
      slots ({ "A", "B" }, { "The first set of settings", "The second set of settings, to compare. It starts as a copy of the first." }),
      graph ({ "Time", "Frequency" }, { "The last twenty seconds: what is raised, what is taken, what comes out", "The spectrum entering the limiter, and what is taken from each band" }),
      release ({ "Steady", "Short", "Fitted" },
               { "Holds the gain for as long as the sound is held, so that it does not breathe with the beats of a chord (organ, strings, choir). The steadiest, and the least loud: on a dense passage it takes about 1 to 1.5 LU more.",
                 "After a short, isolated peak the gain comes back in a few milliseconds. A held note keeps its slow release.",
                 "After a short, isolated peak the reduction ends with the peak: the gain comes back the way it went down. A held note keeps its slow release." }),
      releaseLink (*p.state.getParameter ("return"), [this] (float v) { release.setIndex (juce::roundToInt (v)); })
{
    setLookAndFeel (&look);
    for (auto* c : std::initializer_list<juce::Component*> { &history, &meters, &listen, &slots, &graph }) addAndMakeVisible (c);
    addChildComponent (spectrum);

    listen.setChosenColours ({ text, wide, cut });
    listen.setIndex (processor.listen);
    listen.onChange = [this] { processor.listen = listen.index(); };
    slots.setIndex (processor.slot);
    slots.onChange = [this] { if (slots.index() != processor.slot) processor.switchSlot(); };
    graph.onChange = [this] { showFrequency (graph.index() == 1); };

    equal.setButtonText ("Equal loudness");
    equal.setTooltip ("Master and original at the same loudness, to compare without being fooled by level: the louder of the two is turned down. Loudness is read over the last few seconds. No effect on an offline render.");
    equal.setToggleState (processor.equalLevel, juce::dontSendNotification);
    equal.onClick = [this] { processor.equalLevel = equal.getToggleState(); };
    addAndMakeVisible (equal);

    presets.setTooltip ("Places to start from, and your own. A preset sets the character of the limiter and leaves the gain, the ceiling and the levels of the piece as they are.");
    presets.onClick = [this] { choosePreset(); };
    advancedButton.onClick = [this] { showAdvanced (! processor.advanced); };
    addAndMakeVisible (presets);
    addAndMakeVisible (advancedButton);

    // --- the three that matter most of the time
    const char* ids[] { "gain", "ceiling", "liftmax" };
    const char* names[] { "Gain", "Ceiling", "Raise quiet passages" };
    const char* hints[] { "Drive into the ceiling", "Maximum true peak", "At most; loud ones untouched" };
    const char* tips[] { "Gain applied before the limiter.", "The true peak the output never passes.",
                         "A slow gain ahead of the limiter that raises the quiet passages, by this much at most, and leaves the loud ones untouched. Which passages are quiet is set in Advanced." };
    for (size_t i = 0; i < knobs.size(); ++i)
    {
        auto& k = knobs[i];
        k.slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        k.slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 110, 34);
        k.slider.setWantsKeyboardFocus (true);
        k.slider.setTitle (names[i]);
        k.slider.setTooltip (tips[i]);
        k.slider.setLookAndFeel (&look);
        k.link = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (processor.state, ids[i], k.slider);
        k.name.setText (names[i], juce::dontSendNotification);
        k.name.setFont (font (15.0f, 600));
        k.name.setColour (juce::Label::textColourId, text);
        k.hint.setText (hints[i], juce::dontSendNotification);
        k.hint.setFont (font (12.5f));
        k.hint.setColour (juce::Label::textColourId, dim);
        for (auto* l : { &k.name, &k.hint })
        {
            l->setBorderSize ({ 0, 0, 0, 0 });
            l->setInterceptsMouseClicks (false, false);
        }
        addAndMakeVisible (k.slider);
        addAndMakeVisible (k.name);
        addAndMakeVisible (k.hint);
    }
    liftOn.setTitle ("Raise quiet passages");
    liftOn.setTooltip ("Switches the raising of quiet passages. It changes the latency: do it while stopped.");
    liftLink = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (processor.state, "lift", liftOn);
    addAndMakeVisible (liftOn);

    // --- the rest
    const auto fine = [this] (Fine& f, const char* id, const char* before, const char* after, int decimals, int textWidth, const char* tip)
    {
        f.slider.setSliderStyle (juce::Slider::LinearHorizontal);
        f.slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, textWidth, 20);
        f.slider.setTitle (juce::String (before));
        f.slider.setTooltip (tip);
        f.slider.setLookAndFeel (&look);
        f.link = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (processor.state, id, f.slider);
        if (decimals >= 0)
            f.slider.textFromValueFunction = [b = juce::String (before), a = juce::String (after), decimals] (double v)
            {
                return b + " " + (decimals > 0 ? juce::String (std::abs (v) < 0.05 ? 0.0 : v, decimals) : juce::String (juce::roundToInt (v))) + a;
            };
        f.slider.updateText();
        addChildComponent (f.slider);
    };
    fine (lift[0], "liftbelow", "under", " LUFS", 0, 104, "The loudness under which a passage is quiet. Louder ones are never touched. A place to start: 3 LU under Integrated, once the music has played.");
    fine (lift[1], "liftstrength", "strength", "%", 0, 104, "How much of the distance to that loudness is made up.");
    fine (lift[2], "liftfloor", "room", " LUFS", 0, 104, "The loudness under which there is only the room, or the end of a reverberation. The gain is held there instead of rising.");
    fine (lift[3], "liftahead", "ahead", " s", 1, 104, "How far ahead the gain knows the music, to be back down before a loud passage. It is a latency, told to the host. The longer, the slower the moves.");
    fine (clip, "clip", "depth", " dB", 1, 96, "Clips the top of short peaks before the limiter, by this depth at most and never below the ceiling. A peak that lasts (a held low note, a voice) is left to the limiter: clipping it would chop whatever sits on it. At 0 dB nothing is clipped.");
    fine (softness, "clipsoft", "softness", "%", 0, 96, "0%: hard clip. Higher, the corner becomes a curve that starts under the clip level, with fewer high harmonics. The peak ends at the same height.");
    fine (selectivity, "selectivity", "selectivity", "%", 0, 104, "0%: a wideband limiter. 100%: the bands that make a peak take all the reduction they can, 6 dB at most each.");
    fine (spared, "msbias", "", "", -1, 80, "In Mid/Side, protects the mid or the side: at 100% the bands leave it alone and the other part takes the reduction. Double-click: neutral.");

    midSide.setButtonText ("Mid/Side");
    midSide.setTooltip ("The mid and the side of each band each lose their own share of a peak, instead of going down together. A peak made by the mid leaves the side untouched. No effect at 0% selectivity.");
    midSideLink = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (processor.state, "midside", midSide);
    addChildComponent (midSide);
    releaseName.setText ("Release", juce::dontSendNotification);
    releaseName.setFont (font (12.5f, 500));
    releaseName.setColour (juce::Label::textColourId, text);
    releaseName.setBorderSize ({ 0, 0, 0, 0 });
    addChildComponent (releaseName);
    addChildComponent (release);
    release.onChange = [this] { releaseLink.setValueAsCompleteGesture ((float) release.index()); };
    releaseLink.sendInitialUpdate();

    setResizable (true, true);
    setSize (1080, kSimple + (processor.advanced ? kAdvanced : 0));
    showAdvanced (processor.advanced);
    startTimerHz (30);
}

LimiterEditor::~LimiterEditor()
{
    stopTimer();
    for (auto& k : knobs) k.slider.setLookAndFeel (nullptr);
    for (auto* f : { &clip, &softness, &selectivity, &spared, &lift[0], &lift[1], &lift[2], &lift[3] }) f->slider.setLookAndFeel (nullptr);
    setLookAndFeel (nullptr);
}

/** The window grows by the height of the panel, so that the graph keeps its size. */
void LimiterEditor::showAdvanced (bool on)
{
    const bool change = on != processor.advanced;
    processor.advanced = on;
    const int extra = on ? kAdvanced : 0;
    advancedButton.setButtonText (on ? "Hide advanced" : "Advanced");
    for (auto* c : std::initializer_list<juce::Component*> { &lift[0].slider, &lift[1].slider, &lift[2].slider, &lift[3].slider, &clip.slider, &softness.slider,
                                                             &selectivity.slider, &spared.slider, &midSide, &releaseName, &release }) c->setVisible (on);
    const int height = getHeight() + (change ? (on ? kAdvanced : -kAdvanced) : 0);
    setResizeLimits (980, 480 + extra, 1900, 1200 + extra);
    setSize (getWidth(), height);
    resized();
    repaint();
}

void LimiterEditor::showFrequency (bool on)
{
    graph.setIndex (on ? 1 : 0);
    spectrum.setVisible (on);
    history.setVisible (! on);
}

void LimiterEditor::choosePreset()
{
    juce::PopupMenu menu, mine;
    menu.addSectionHeader ("Places to start from");
    const auto& names = LimiterProcessor::presetNames();
    for (int i = 0; i < names.size(); ++i) menu.addItem (1 + i, names[i]);
    auto files = LimiterProcessor::presetFolder().findChildFiles (juce::File::findFiles, false, "*.xml");
    files.sort();
    if (! files.isEmpty())
    {
        menu.addSectionHeader ("Yours");
        for (int i = 0; i < files.size(); ++i) menu.addItem (1000 + i, files[i].getFileNameWithoutExtension());
    }
    menu.addSeparator();
    menu.addItem (500, "Save as...");
    menu.addItem (501, juce::String ("Copy ") + (processor.slot == 0 ? "A to B" : "B to A"));
    menu.setLookAndFeel (&look);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (presets), [safe = juce::Component::SafePointer<LimiterEditor> (this), files] (int chosen)
    {
        if (safe == nullptr || chosen == 0) return;
        if (chosen == 500) safe->savePreset();
        else if (chosen == 501) safe->processor.copyToOtherSlot();
        else if (chosen >= 1000) safe->processor.loadPreset (files[chosen - 1000]);
        else safe->processor.loadPreset (chosen - 1);
    });
}

void LimiterEditor::savePreset()
{
    naming = std::make_unique<juce::AlertWindow> ("Save a preset", "The character of the limiter is saved. The gain, the ceiling and the levels of the piece are not.", juce::MessageBoxIconType::NoIcon, this);
    naming->setLookAndFeel (&look);
    naming->addTextEditor ("name", "My preset");
    naming->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
    naming->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    naming->enterModalState (true, juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<LimiterEditor> (this)] (int result)
    {
        if (safe == nullptr || safe->naming == nullptr) return;
        const auto name = juce::File::createLegalFileName (safe->naming->getTextEditorContents ("name").trim());
        safe->naming->setLookAndFeel (nullptr);
        safe->naming->setVisible (false);
        if (result == 1 && name.isNotEmpty()) safe->processor.savePreset (LimiterProcessor::presetFolder().getChildFile (name + ".xml"));
    }), false);
}

void LimiterEditor::refresh()
{
    spectrum.refresh();
    const auto value = [this] (const char* id) { return processor.state.getRawParameterValue (id)->load(); };
    history.set (processor.riding(), value ("ceiling"));
    history.add ({ spectrum.selectiveDb(), spectrum.wideDb(), spectrum.clipDb(), processor.riding() ? processor.rider.gain() : 0.0f, meters.refresh() });
    if (slots.index() != processor.slot) slots.setIndex (processor.slot);

    // What has no effect just now is dimmed.
    const bool raising = value ("lift") > 0.5f;
    knobs[2].slider.setAlpha (raising ? 1.0f : 0.4f);
    for (auto& l : lift) l.slider.setEnabled (raising);
    softness.slider.setEnabled (value ("clip") > 0.0f);
    spared.slider.setEnabled (value ("midside") > 0.5f);
}

void LimiterEditor::paint (juce::Graphics& g)
{
    g.fillAll (bg);
    g.setColour (text);
    g.setFont (font (18.0f, 600));
    g.drawText ("Oreades Limiter", getLocalBounds().reduced (22, 0).removeFromTop (58), juce::Justification::centredLeft);
    if (! processor.advanced) return;
    drawCard (g, cards[0], "1", "Raise quiet passages");
    drawCard (g, cards[1], "2", "Clip short peaks");
    drawCard (g, cards[2], "3", "Limiter");
}

void LimiterEditor::resized()
{
    auto r = getLocalBounds().reduced (22, 0);
    auto head = r.removeFromTop (58);
    const auto middle = [] (juce::Rectangle<int> a, int height) { return a.withSizeKeepingCentre (a.getWidth(), height); };
    equal.setBounds (middle (head.removeFromRight (142), 28));
    head.removeFromRight (14);
    presets.setBounds (middle (head.removeFromRight (84), 28));
    head.removeFromRight (8);
    slots.setBounds (middle (head.removeFromRight (72), 28));
    listen.setBounds (getLocalBounds().removeFromTop (58).withSizeKeepingCentre (264, 32).translated (-60, 0));

    r.removeFromBottom (16);
    if (processor.advanced)
    {
        auto panel = r.removeFromBottom (kAdvanced - 12);
        r.removeFromBottom (12);
        const int gap = 12, width = panel.getWidth() - 2 * gap;
        cards[0] = panel.removeFromLeft (width * 42 / 100);
        panel.removeFromLeft (gap);
        cards[1] = panel.removeFromLeft (width * 23 / 100);
        panel.removeFromLeft (gap);
        cards[2] = panel;
        const auto inside = [] (juce::Rectangle<int> c) { return c.reduced (kCardPad, 0).withTrimmedTop (kCardHead).withTrimmedBottom (8); };
        const auto row = [] (juce::Rectangle<int>& a) { auto t = a.removeFromTop (24); a.removeFromTop (6); return t; };

        auto a = inside (cards[0]);
        for (size_t i = 0; i < 4; i += 2)
        {
            auto t = row (a);
            lift[i].slider.setBounds (t.removeFromLeft (t.getWidth() / 2 - 6));
            t.removeFromLeft (12);
            lift[i + 1].slider.setBounds (t);
        }
        auto b = inside (cards[1]);
        clip.slider.setBounds (row (b));
        softness.slider.setBounds (row (b));
        auto c = inside (cards[2]);
        selectivity.slider.setBounds (row (c));
        auto t = row (c);
        releaseName.setBounds (t.removeFromLeft (60));
        release.setBounds (t);
        t = row (c);
        midSide.setBounds (t.removeFromLeft (100));
        t.removeFromLeft (8);
        spared.slider.setBounds (t);
    }

    auto controls = r.removeFromBottom (96);
    r.removeFromBottom (14);
    const int column = controls.getWidth() / 3;
    for (size_t i = 0; i < knobs.size(); ++i)
    {
        auto& k = knobs[i];
        auto cell = controls.removeFromLeft (column);
        k.slider.setBounds (cell);
        auto side = cell.withTrimmedLeft (cell.getHeight() + 14);
        auto top = side.removeFromTop (24);
        if (i == 2) liftOn.setBounds (top.withLeft (top.getX() + 160).withWidth (40));
        k.name.setBounds (top);
        k.hint.setBounds (side.removeFromBottom (20));
    }

    auto under = r.removeFromBottom (28);
    r.removeFromBottom (10);
    graph.setBounds (under.removeFromLeft (176));
    advancedButton.setBounds (under.removeFromRight (124));

    auto right = r.removeFromRight (178);
    r.removeFromRight (20);
    meters.setBounds (right);
    history.setBounds (r);
    spectrum.setBounds (r);
}
