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
void HistoryView::add (float s, float w, float c)
{
    selective[(size_t) pos] = s;
    wide[(size_t) pos] = w;
    clip[(size_t) pos] = c;
    pos = (pos + 1) % kPoints;
    repaint();
}

void HistoryView::paint (juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat();
    g.setColour (field);
    g.fillRoundedRectangle (area, 6.0f);
    const float w = area.getWidth(), h = area.getHeight();
    const auto draw = [&] (const std::array<float, kPoints>& data, juce::Colour c)
    {
        juce::Path p;
        p.startNewSubPath (0, 0);
        for (int i = 0; i < kPoints; ++i)
            p.lineTo (w * (float) i / (kPoints - 1), h * juce::jmin (4.0f, data[(size_t) ((pos + i) % kPoints)]) / 4.0f);
        p.lineTo (w, 0);
        p.closeSubPath();
        g.setColour (c.withAlpha (0.3f));
        g.fillPath (p);
        g.setColour (c);
        g.strokePath (p, juce::PathStrokeType (1.2f));
    };
    draw (selective, cut);
    draw (wide, ui::wide);
    draw (clip, clipped);
    g.setFont (font (11.5f, 500));
    auto legend = getLocalBounds().reduced (10, 5).removeFromBottom (15);
    g.setColour (cut);
    g.drawText ("Targeted bands", legend.removeFromLeft (112), juce::Justification::centredLeft);
    g.setColour (ui::wide);
    g.drawText ("Wideband", legend.removeFromLeft (76), juce::Justification::centredLeft);
    g.setColour (clipped);
    g.drawText ("Clip", legend.removeFromLeft (70), juce::Justification::centredLeft);
    g.setColour (dim);
    g.drawText ("12 s", legend.removeFromRight (40), juce::Justification::centredRight);
    if (raisedDb >= 0.0f)
    {
        g.setColour (raised);
        g.drawText ("Raised " + juce::String (raisedDb, 1) + " dB", legend, juce::Justification::centredLeft);
    }
}

//==============================================================================
MeterView::MeterView (LimiterProcessor& p) : processor (p)
{
    setTooltip ("Click to reset the readings. Integrated loudness and loudness range are those of everything played since the last reset.");
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void MeterView::refresh()
{
    for (int c = 0; c < 2; ++c)
    {
        const float now = juce::Decibels::gainToDecibels (processor.takeOutputPeak (c));
        shown[c] = juce::jmax (now, shown[c] - 0.7f);
        peakMax = juce::jmax (peakMax, now);
    }
    repaint();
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
ListenSwitch::ListenSwitch (LimiterProcessor& p) : processor (p)
{
    const char* names[] { "Master", "Original", "Delta" };
    const char* tips[] { "The final result",
                         "The input signal, without the gain or the limiter",
                         "Only what the limiter removes" };
    for (int i = 0; i < 3; ++i)
    {
        auto* b = choices.add (new Choice (names[i]));
        b->setTooltip (utf8 (tips[i]));
        b->setClickingTogglesState (true);
        b->setRadioGroupId (1);
        b->setToggleState (i == processor.listen, juce::dontSendNotification);
        b->onClick = [this, i, b] { if (b->getToggleState()) { processor.listen = i; if (onChange) onChange(); } };
        addAndMakeVisible (b);
    }
}

void ListenSwitch::paint (juce::Graphics& g)
{
    g.setColour (field);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 6.0f);
}

void ListenSwitch::resized()
{
    auto r = getLocalBounds().reduced (3);
    const int w = r.getWidth() / 3;
    for (auto* b : choices) b->setBounds (r.removeFromLeft (w));
}

void ListenSwitch::Choice::paintButton (juce::Graphics& g, bool over, bool)
{
    const bool on = getToggleState();
    const auto colour = getName() == "Master" ? ui::text : getName() == "Delta" ? cut : wide;
    if (on)
    {
        g.setColour (colour);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 4.0f);
    }
    g.setColour (on ? bg : over ? ui::text : dim);
    g.setFont (font (13.5f, on ? 600 : 500));
    g.drawText (getName(), getLocalBounds(), juce::Justification::centred);
}

//==============================================================================
ReturnSwitch::ReturnSwitch (LimiterProcessor& p)
    : link (*p.state.getParameter ("return"), [this] (float v)
            {
                for (int i = 0; i < choices.size(); ++i) choices[i]->setToggleState (i == juce::roundToInt (v), juce::dontSendNotification);
            })
{
    const char* names[] { "Steady", "Short", "Fitted" };
    const char* tips[] { "Holds the gain for as long as the sound is held, so that it does not breathe with the beats of a chord (organ, strings, choir). The steadiest, and the least loud: on a dense passage it takes about 1 to 1.5 LU more.",
                         "After a short, isolated peak the gain comes back in a few milliseconds. A held note keeps its slow release.",
                         "After a short, isolated peak the reduction ends with the peak: the gain comes back the way it went down. A held note keeps its slow release." };
    for (int i = 0; i < 3; ++i)
    {
        auto* b = choices.add (new Choice (utf8 (names[i])));
        b->setTooltip (utf8 (tips[i]));
        b->setClickingTogglesState (true);
        b->setRadioGroupId (2);
        b->onClick = [this, i, b] { if (b->getToggleState()) link.setValueAsCompleteGesture ((float) i); };
        addAndMakeVisible (b);
    }
    link.sendInitialUpdate();
}

void ReturnSwitch::paint (juce::Graphics& g)
{
    g.setColour (field);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 5.0f);
}

void ReturnSwitch::resized()
{
    auto r = getLocalBounds().reduced (2);
    const int w = r.getWidth() / juce::jmax (1, choices.size());
    for (auto* b : choices) b->setBounds (r.removeFromLeft (w));
}

void ReturnSwitch::Choice::paintButton (juce::Graphics& g, bool over, bool)
{
    const bool on = getToggleState();
    if (on)
    {
        g.setColour (line.brighter (0.25f));
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 3.5f);
    }
    g.setColour (on || over ? ui::text : dim);
    g.setFont (font (12.5f, on ? 600 : 500));
    g.drawText (getName(), getLocalBounds(), juce::Justification::centred);
}

//==============================================================================
LimiterEditor::LimiterEditor (LimiterProcessor& p)
    : AudioProcessorEditor (p), processor (p), spectrum (p), meters (p), listen (p), returnStyle (p)
{
    setLookAndFeel (&look);
    addAndMakeVisible (spectrum);
    addAndMakeVisible (history);
    addAndMakeVisible (meters);
    addAndMakeVisible (listen);

    equal.setButtonText ("Equal loudness");
    equal.setTooltip ("Master and original at the same loudness, to compare without being fooled by level: the louder of the two is turned down. Loudness is read over the last few seconds. No effect on an offline render.");
    equal.setToggleState (processor.equalLevel, juce::dontSendNotification);
    equal.onClick = [this] { processor.equalLevel = equal.getToggleState(); repaint(); };
    addAndMakeVisible (equal);
    listen.onChange = [this] { repaint(); };

    midSide.setButtonText ("Mid/Side");
    midSide.setTooltip ("The mid and the side of each band each lose their own share of a peak, instead of going down together. A peak made by the mid leaves the side untouched. The slider next to it protects one or the other. No effect at 0% selectivity.");
    midSideLink = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (processor.state, "midside", midSide);
    midSide.onStateChange = [this] { spectrum.repaint(); };
    addAndMakeVisible (midSide);

    const auto fine = [this] (Fine& f, const char* id, const char* title, const char* tip, int textWidth)
    {
        f.slider.setSliderStyle (juce::Slider::LinearHorizontal);
        f.slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, textWidth, 20);
        f.slider.setTitle (utf8 (title));
        f.slider.setTooltip (utf8 (tip));
        f.slider.setLookAndFeel (&look);
        f.link = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (processor.state, id, f.slider);
        addAndMakeVisible (f.slider);
    };
    fine (softness, "clipsoft", "Clip softness",
          "0%: hard clip. Higher, the corner becomes a curve that starts under the clip level, with fewer high harmonics. The peak ends at the same height.", 46);
    fine (spared, "msbias", "Mid/Side protect",
          "In Mid/Side, protects the mid or the side: at 100% the bands leave it alone and the other part takes the reduction. Double-click: neutral.", 80);
    {
        const char* liftIds[] { "liftmax", "liftbelow", "liftstrength", "liftfloor", "liftahead" };
        const char* liftNames[] { "Raise up to", "Raise under", "Raise strength", "Room level", "Look-ahead" };
        const char* liftTips[] { "Up to: the most a passage is raised.",
                                 "Under: the loudness under which a passage is quiet. Louder ones are never touched. A place to start: 3 LU under Integrated, once the music has played.",
                                 "Strength: how much of the distance to that loudness is made up.",
                                 "Room: the loudness under which there is only the room, or the end of a reverberation. The gain is held there instead of rising.",
                                 "Look-ahead: how far ahead the gain knows the music, to be back down before a loud passage. It is a latency, told to the host. The longer, the slower the moves." };
        const char* before[] { "up to ", "under ", "strength ", "room ", "ahead " };
        const char* after[] { " dB", " LUFS", "%", " LUFS", " s" };
        for (size_t i = 0; i < lift.size(); ++i)
        {
            fine (lift[i], liftIds[i], liftNames[i], liftTips[i], 100);
            const int decimals = i == 0 || i == 4 ? 1 : 0;
            lift[i].slider.textFromValueFunction = [b = juce::String (before[i]), a = juce::String (after[i]), decimals] (double v)
            {
                return b + (decimals > 0 ? juce::String (v, decimals) : juce::String (juce::roundToInt (v))) + a;
            };
            lift[i].slider.updateText();
        }
        liftOn.setButtonText ("Raise quiet passages");
        liftOn.setTooltip ("A slow gain ahead of the limiter that raises the quiet passages and leaves the loud ones untouched. Switching it changes the latency: do it while stopped.");
        liftLink = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (processor.state, "lift", liftOn);
        addAndMakeVisible (liftOn);
    }
    softnessName.setText ("Softness", juce::dontSendNotification);
    returnName.setText ("Release", juce::dontSendNotification);
    for (auto* l : { &softnessName, &returnName })
    {
        l->setFont (font (12.5f, 500));
        l->setColour (juce::Label::textColourId, dim);
        l->setBorderSize ({ 0, 0, 0, 0 });
        l->setInterceptsMouseClicks (false, false);
        addAndMakeVisible (l);
    }
    addAndMakeVisible (returnStyle);

    const char* ids[] { "gain", "clip", "ceiling", "selectivity" };
    const char* names[] { "Gain", "Clip", "Ceiling", "Selectivity" };
    const char* hints[] { "Drive into the ceiling", "Short peaks only", "Maximum true peak", "Wideband to targeted" };
    const char* tips[] { "", "Clips the top of short peaks before the limiter, by this depth at most and never below the ceiling. A peak that lasts (a held low note, a voice) is left to the limiter: clipping it would chop whatever sits on it. At 0 dB nothing is clipped.", "", "" };
    for (size_t i = 0; i < knobs.size(); ++i)
    {
        auto& k = knobs[i];
        k.slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        k.slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 110, 34);
        k.slider.setWantsKeyboardFocus (true);
        k.slider.setTitle (utf8 (names[i]));
        k.slider.setTooltip (utf8 (tips[i]));
        k.slider.setLookAndFeel (&look);
        k.link = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (processor.state, ids[i], k.slider);
        k.name.setText (utf8 (names[i]), juce::dontSendNotification);
        k.name.setFont (font (14.0f, 600));
        k.name.setColour (juce::Label::textColourId, text);
        k.hint.setText (utf8 (hints[i]), juce::dontSendNotification);
        k.hint.setFont (font (12.0f));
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

    setResizable (true, true);
    setResizeLimits (960, 600, 1800, 1200);
    setSize (1080, 700);
    startTimerHz (30);
}

LimiterEditor::~LimiterEditor()
{
    stopTimer();
    for (auto& k : knobs) k.slider.setLookAndFeel (nullptr);
    softness.slider.setLookAndFeel (nullptr);
    spared.slider.setLookAndFeel (nullptr);
    for (auto& l : lift) l.slider.setLookAndFeel (nullptr);
    setLookAndFeel (nullptr);
}

void LimiterEditor::refresh()
{
    spectrum.refresh();
    history.add (spectrum.selectiveDb(), spectrum.wideDb(), spectrum.clipDb());
    meters.refresh();
    // The small settings only act with what they belong to.
    softness.slider.setEnabled (processor.state.getRawParameterValue ("clip")->load() > 0.0f);
    const bool raising = processor.state.getRawParameterValue ("lift")->load() > 0.5f;
    for (auto& l : lift) l.slider.setEnabled (raising);
    history.setRaised (processor.riding() ? processor.rider.gain() : -1.0f);
    spared.slider.setEnabled (processor.state.getRawParameterValue ("midside")->load() > 0.5f);
}

void LimiterEditor::paint (juce::Graphics& g)
{
    g.fillAll (bg);
    auto head = getLocalBounds().reduced (22, 0).removeFromTop (60);
    g.setColour (text);
    g.setFont (font (18.0f, 600));
    g.drawText ("Oreades Limiter", head, juce::Justification::centredLeft);
}

void LimiterEditor::resized()
{
    auto r = getLocalBounds().reduced (22, 0);
    auto head = r.removeFromTop (60);
    equal.setBounds (head.removeFromRight (140).withSizeKeepingCentre (140, 28));
    listen.setBounds (getLocalBounds().removeFromTop (60).withSizeKeepingCentre (270, 34));

    auto foot = r.removeFromBottom (150);
    {
        auto raise = r.removeFromBottom (24);
        liftOn.setBounds (raise.removeFromLeft (172));
        raise.removeFromLeft (8);
        const int each = raise.getWidth() / (int) lift.size();
        for (auto& l : lift) l.slider.setBounds (raise.removeFromLeft (each).withTrimmedRight (6));
    }
    r.removeFromBottom (10);
    const int column = foot.getWidth() / (int) knobs.size();
    foot.removeFromTop (14);
    auto lower = foot.withTop (foot.getY() + 88 + 10).withHeight (22);   // under the knobs
    for (size_t i = 0; i < knobs.size(); ++i)
    {
        auto& k = knobs[i];
        auto cell = foot.removeFromLeft (column).withHeight (88);
        k.slider.setBounds (cell);
        auto side = cell.withTrimmedLeft (cell.getHeight() + 14);
        k.name.setBounds (side.removeFromTop (22));
        k.hint.setBounds (side.removeFromBottom (18));

        auto under = lower.removeFromLeft (column).withTrimmedRight (10);
        if (i == 1)        // clipper
        {
            softnessName.setBounds (under.removeFromLeft (58));
            softness.slider.setBounds (under);
        }
        else if (i == 2)   // ceiling: how the limiter lets go
        {
            returnName.setBounds (under.removeFromLeft (54));
            returnStyle.setBounds (under.withSizeKeepingCentre (juce::jmin (under.getWidth(), 186), 22).withX (under.getX()));
        }
        else if (i == 3)   // selectivity
        {
            midSide.setBounds (under.removeFromLeft (98));
            under.removeFromLeft (6);
            spared.slider.setBounds (under);
        }
    }

    auto right = r.removeFromRight (178);
    r.removeFromRight (20);
    meters.setBounds (right);
    history.setBounds (r.removeFromBottom (66));
    r.removeFromBottom (10);
    spectrum.setBounds (r);
}
