#include "PluginEditor.h"

using namespace ui;

namespace
{
constexpr float kLow = 20.0f, kHigh = 20000.0f;
constexpr float kCutRange = 6.0f;    // dB of reduction across the graph
float toDb (float reduction) { return -juce::Decibels::gainToDecibels (juce::jmax (0.001f, 1.0f - reduction)); }
}

//==============================================================================
LimiterLook::LimiterLook()
{
    setDefaultSansSerifTypeface (font (14.0f).getTypefacePtr());
    setColour (juce::Slider::textBoxTextColourId, text);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::TextEditor::highlightColourId, music.withAlpha (0.4f));
    setColour (juce::TextEditor::backgroundColourId, field);
    setColour (juce::TextEditor::textColourId, text);
    setColour (juce::TextEditor::focusedOutlineColourId, music);
    setColour (juce::CaretComponent::caretColourId, text);
    setColour (juce::TooltipWindow::backgroundColourId, field);
    setColour (juce::TooltipWindow::textColourId, text);
    setColour (juce::TooltipWindow::outlineColourId, line);
}

void LimiterLook::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float start, float end, juce::Slider& s)
{
    const auto area = juce::Rectangle<int> (x, y, w, h).toFloat().reduced (5.0f);
    const float r = juce::jmin (area.getWidth(), area.getHeight()) * 0.5f;
    const auto c = area.getCentre();
    const float angle = start + pos * (end - start);
    const bool hot = s.isMouseOverOrDragging() || s.hasKeyboardFocus (true);

    g.setColour (hot ? field.brighter (0.12f) : field.brighter (0.05f));
    g.fillEllipse (juce::Rectangle<float> (r * 1.5f, r * 1.5f).withCentre (c));

    const juce::PathStrokeType stroke (3.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    juce::Path track, value;
    track.addCentredArc (c.x, c.y, r - 2, r - 2, 0, start, end, true);
    g.setColour (line);
    g.strokePath (track, stroke);
    if (pos > 0.001f)
    {
        value.addCentredArc (c.x, c.y, r - 2, r - 2, 0, start, angle, true);
        g.setColour (music.brighter (0.25f));
        g.strokePath (value, stroke);
    }
    g.setColour (text);
    g.drawLine ({ c.getPointOnCircumference (r * 0.42f, angle), c.getPointOnCircumference (r * 0.68f, angle) }, 2.5f);
}

void LimiterLook::drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float, float, juce::Slider::SliderStyle, juce::Slider& s)
{
    const float alpha = s.isEnabled() ? 1.0f : 0.35f, mid = (float) y + (float) h * 0.5f;
    const bool hot = s.isEnabled() && (s.isMouseOverOrDragging() || s.hasKeyboardFocus (true));
    g.setColour ((hot ? line.brighter (0.2f) : line).withMultipliedAlpha (alpha));
    g.fillRoundedRectangle ((float) x, mid - 1.5f, (float) w, 3.0f, 1.5f);
    // filled from zero: from the left, or from the middle when the setting goes both ways
    const float zero = s.getMinimum() < 0.0 ? (float) x + (float) w * 0.5f : (float) x;
    g.setColour (music.brighter (0.25f).withMultipliedAlpha (alpha));
    g.fillRoundedRectangle (juce::jmin (zero, pos), mid - 1.5f, std::abs (pos - zero), 3.0f, 1.5f);
    g.setColour (text.withMultipliedAlpha (alpha));
    g.fillEllipse (juce::Rectangle<float> (hot ? 11.0f : 9.0f, hot ? 11.0f : 9.0f).withCentre ({ pos, mid }));
}

juce::Slider::SliderLayout LimiterLook::getSliderLayout (juce::Slider& s)
{
    auto b = s.getLocalBounds();
    juce::Slider::SliderLayout l;
    if (! s.isRotary())
    {
        l.textBoxBounds = b.removeFromRight (s.getTextBoxWidth());
        l.sliderBounds = b.reduced (7, 0);
        return l;
    }
    l.sliderBounds = b.removeFromLeft (b.getHeight());
    b.removeFromLeft (14);
    l.textBoxBounds = b.withSizeKeepingCentre (b.getWidth(), 34).translated (0, 2);
    return l;
}

juce::Label* LimiterLook::createSliderTextBox (juce::Slider& s)
{
    auto* l = LookAndFeel_V4::createSliderTextBox (s);
    l->setFont (s.isRotary() ? font (22.0f, 500) : font (12.5f, 500));
    l->setJustificationType (juce::Justification::centredLeft);
    l->setBorderSize ({ 0, 0, 0, 0 });
    l->setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);
    return l;
}

void LimiterLook::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool over, bool)
{
    auto r = b.getLocalBounds().toFloat();
    auto pill = r.removeFromRight (34.0f).withSizeKeepingCentre (32.0f, 18.0f);
    const bool on = b.getToggleState();
    g.setColour (on ? wide : (over ? line.brighter (0.2f) : line));
    g.fillRoundedRectangle (pill, 9.0f);
    g.setColour (on ? bg : dim);
    g.fillEllipse (juce::Rectangle<float> (12.0f, 12.0f).withCentre ({ on ? pill.getRight() - 9.0f : pill.getX() + 9.0f, pill.getCentreY() }));
    g.setColour (on || over ? text : dim);
    g.setFont (font (13.0f, 500));
    g.drawText (b.getButtonText(), r.withTrimmedRight (8.0f), juce::Justification::centredRight);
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
    g.drawText ("12 s", legend, juce::Justification::centredRight);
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
    const char* names[] { "Long", "Short", "Fitted" };
    const char* tips[] { "As up to version 0.5: after every peak the gain waits 20 ms, then comes back in 60 to 180 ms.",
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
    setResizeLimits (960, 566, 1800, 1200);
    setSize (1080, 666);
    startTimerHz (30);
}

LimiterEditor::~LimiterEditor()
{
    stopTimer();
    for (auto& k : knobs) k.slider.setLookAndFeel (nullptr);
    softness.slider.setLookAndFeel (nullptr);
    spared.slider.setLookAndFeel (nullptr);
    setLookAndFeel (nullptr);
}

void LimiterEditor::refresh()
{
    spectrum.refresh();
    history.add (spectrum.selectiveDb(), spectrum.wideDb(), spectrum.clipDb());
    meters.refresh();
    // The small settings only act with what they belong to.
    softness.slider.setEnabled (processor.state.getRawParameterValue ("clip")->load() > 0.0f);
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
    r.removeFromBottom (4);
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
