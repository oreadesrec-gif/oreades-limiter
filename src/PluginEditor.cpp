#include "PluginEditor.h"

using namespace ui;

namespace
{
float toDb (float reduction) { return -juce::Decibels::gainToDecibels (juce::jmax (0.001f, 1.0f - reduction)); }
}

//==============================================================================
ReliefView::ReliefView (LimiterProcessor& p) : processor (p)
{
    re.resize (kSize); im.resize (kSize); window.resize (kSize);
    for (int i = 0; i < kSize; ++i) window[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / kSize);
    level.fill (-120.0f);
    taken.fill (0.0f);
    setInterceptsMouseClicks (false, false);
    setOpaque (true);
}

void ReliefView::refresh()
{
    float chunk[2048];
    int got, total = 0;
    while ((got = processor.readScope (chunk, 2048)) > 0)
    {
        for (int i = 0; i < got; ++i) { history[(size_t) writePos] = chunk[i]; writePos = (writePos + 1) % kSize; }
        total += got;
    }

    wideNow = toDb (processor.engine.takeWideReduction());
    wideShown = juce::jmax (wideNow, wideShown * 0.86f);
    clipNow = toDb (processor.engine.takeClipReduction());
    mostSelective = 0.0f;
    int where = 0; float most = 0.0f; bool side = false;
    for (int b = 0; b < limiter::Engine::kBands; ++b)
    {
        // In stereo the middle and the sides of a band lose the same.
        const float m = toDb (processor.engine.takeBandReduction (b)), s = toDb (processor.engine.takeSideReduction (b));
        mostSelective = juce::jmax (mostSelective, m, s);
        if (juce::jmax (m, s) > most) { most = juce::jmax (m, s); where = b; side = s > m; }
        bands[(size_t) b] = juce::jmax (m, bands[(size_t) b] * 0.86f);
        sides[(size_t) b] = juce::jmax (s, sides[(size_t) b] * 0.86f);
    }

    // Nothing plays: the landscape stands still, and costs nothing.
    silent = total > 0 ? 0 : juce::jmin (silent + 1, 1000);
    if (silent > 8) { lastPush = 0.0; return; }

    if (total > 0)
    {
        for (int i = 0; i < kSize; ++i)
        {
            re[(size_t) i] = history[(size_t) ((writePos + i) % kSize)] * window[(size_t) i];
            im[(size_t) i] = 0.0f;
        }
        fft.forward (re.data(), im.data());
        const double rate = juce::jmax (1.0, processor.getSampleRate());
        for (int p = 0; p < kPoints; ++p)
        {
            // power in a sixth of an octave, tilted so that music looks level
            const double hz = Relief::kLow * std::pow ((double) Relief::kHigh / Relief::kLow, (double) p / (kPoints - 1));
            const double lo = hz * 0.944 * kSize / rate, hi = hz * 1.059 * kSize / rate;
            double power = 0.0;
            int count = 0;
            for (int k = juce::jmax (1, (int) std::floor (lo)); k <= juce::jmin (kSize / 2 - 1, (int) std::ceil (hi)); ++k, ++count)
                power += (double) re[(size_t) k] * re[(size_t) k] + (double) im[(size_t) k] * im[(size_t) k];
            if (count > 0) power *= juce::jmax (1.0, hi - lo) / count;
            const float now = (float) (10.0 * std::log10 (power * 16.0 / ((double) kSize * kSize) + 1.0e-12));
            auto& l = level[(size_t) p];
            l = now > l ? l + 0.6f * (now - l) : juce::jmax (now, l - 2.0f);
        }
    }

    // The crest in front: height from the level, and above it what is taken there.
    Relief::Line height;
    constexpr int nb = limiter::Engine::kBands;
    int band = 0;
    for (int p = 0; p < kPoints; ++p)
    {
        const float a = level[(size_t) juce::jmax (0, p - 1)], b = level[(size_t) p], c = level[(size_t) juce::jmin (kPoints - 1, p + 1)];
        height[(size_t) p] = 0.88f * std::pow (juce::jlimit (0.0f, 1.0f, (0.25f * a + 0.5f * b + 0.25f * c + 66.0f) / 60.0f), 1.6f);
        const float hz = Relief::kLow * std::pow (Relief::kHigh / Relief::kLow, (float) p / (float) (kPoints - 1));
        while (band < nb - 2 && processor.engine.bandCentre (band + 1) < hz) ++band;
        const float f0 = processor.engine.bandCentre (band), f1 = processor.engine.bandCentre (band + 1);
        const float t = juce::jlimit (0.0f, 1.0f, std::log (juce::jmax (hz, 1.0f) / f0) / std::log (f1 / f0));
        const auto cut = [this] (int i) { return juce::jmax (bands[(size_t) i], sides[(size_t) i]); };
        taken[(size_t) p] = cut (band) + (cut (band + 1) - cut (band)) * t + wideShown;
    }

    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    if (lastPush <= 0.0) lastPush = now;
    if (now - lastPush >= kEvery)
    {
        relief.push (height, taken);
        lastPush = juce::jmax (lastPush + kEvery, now - kEvery);
    }
    else relief.setFront (height, taken);
    step = juce::jlimit (0.0, 1.0, (now - lastPush) / kEvery);

    if (most > 0.3f && (markHold <= 0 || most > markDb))
    {
        const float target = Relief::place (processor.engine.bandCentre (where));
        markX = markDb > 0.0f && std::abs (target - markX) < 0.05f ? markX + 0.3f * (target - markX) : target;
        markDb = most; markHz = processor.engine.bandCentre (where); markSide = side;
        markHold = 24;
    }
    else if (--markHold < -12) markDb = 0.0f;
    repaint();
}

void ReliefView::paint (juce::Graphics& g)
{
    const float w = (float) getWidth(), h = (float) getHeight(), groundY = h - (float) kFoot;
    const float scale = juce::jlimit (1.0f, 1.5f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const int pw = juce::roundToInt (w * scale), ph = juce::roundToInt (h * scale);
    if (picture.getWidth() != pw || picture.getHeight() != ph) picture = juce::Image (juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType());
    relief.draw (picture, isMorning() ? Relief::morning() : Relief::dusk(), (float) step, groundY * 0.585f * scale, (groundY + 14.0f) * scale, scale);
    g.drawImage (picture, getLocalBounds().toFloat());

    // the ground rises to meet the foot of the mountains
    const auto earth = groundColour();
    g.setGradientFill (juce::ColourGradient (earth.withAlpha (0.0f), 0.0f, groundY - 70.0f, earth, 0.0f, groundY + 16.0f, false));
    g.fillRect (0.0f, groundY - 70.0f, w, h - groundY + 70.0f);

    g.setFont (font (12.0f, 500));
    g.setColour (ground().dim);
    for (float hz : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
    {
        const float x = Relief::place (hz) * w;
        if (x < 20.0f || x > w - 30.0f) continue;
        g.drawText (hz < 1000.0f ? juce::String ((int) hz) : juce::String ((int) (hz / 1000.0f)) + " k", juce::Rectangle<float> (x - 25.0f, groundY + 8.0f, 50.0f, 16.0f), juce::Justification::centred);
    }

    if (markDb > 0.0f)
    {
        const bool split = processor.state.getRawParameterValue ("midside")->load() > 0.5f;
        juce::String t = number (-markDb) + " dB at " + (markHz < 1000.0f ? juce::String (juce::roundToInt (markHz / 10.0f) * 10) + " Hz" : number (markHz / 1000.0f) + " kHz");
        if (split) t << (markSide ? ", side" : ", mid");
        const auto f = font (13.0f, 600);
        const float tw = widthOf (f, t) + 20.0f, x = juce::jlimit (28.0f, w - tw - 180.0f, markX * w - tw * 0.5f), y = juce::jmax (158.0f, groundY * 0.585f - 88.0f);
        const float alpha = juce::jlimit (0.0f, 1.0f, 1.0f + (float) markHold / 12.0f);
        g.setColour (sky().bg.withMultipliedAlpha (alpha));
        g.fillRoundedRectangle (x, y, tw, 24.0f, 12.0f);
        g.setColour (sky().cut.withMultipliedAlpha (alpha));
        g.setFont (f);
        g.drawText (t, juce::Rectangle<float> (x, y, tw, 24.0f), juce::Justification::centred);
    }
}

//==============================================================================
Readings::Readings (LimiterProcessor& p) : processor (p)
{
    setTooltip ("Click to reset the readings. Integrated loudness and loudness range are those of everything played since the last reset.");
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void Readings::refresh (float takenDb, float clipDb)
{
    taken = juce::jmax (takenDb, taken * 0.90f);
    clip = juce::jmax (clipDb, clip * 0.90f);
    if (++since % 3 == 0) repaint();     // ten times a second: figures one can read
}

void Readings::mouseUp (const juce::MouseEvent&)
{
    peakMax = -100.0f;
    processor.loudness.requestReset();
}

void Readings::paint (juce::Graphics& g)
{
    const auto& ink = sky();
    const juce::String none = utf8 ("\xe2\x80\x93");
    const auto shown = [&] (float v, const char* unit) { return v <= -70.0f ? none : number (v) + " " + unit; };
    const float integrated = processor.loudness.integrated;
    const auto huge = font (60.0f, 300);
    const auto main = integrated <= -70.0f ? none : number (integrated);
    g.setColour (ink.text);
    g.setFont (huge);
    g.drawText (main, juce::Rectangle<float> (0.0f, 0.0f, 200.0f, 62.0f), juce::Justification::centredLeft);
    g.setColour (ink.dim);
    g.setFont (font (13.0f, 500));
    g.drawText ("LUFS integrated", juce::Rectangle<float> (3.0f, 64.0f, 180.0f, 18.0f), juce::Justification::centredLeft);

    struct One { const char* name; juce::String value; juce::Colour colour; };
    std::vector<One> all { { "Short-term", shown (processor.loudness.shortTerm, "LUFS"), ink.text }, { "Range", shown (processor.loudness.range, "LU"), ink.text },
                           { "True peak", shown (peakMax, "dBTP"), ink.text } };
    if (processor.riding()) all.push_back ({ "Raised", "+" + number (processor.rider.gain()) + " dB", ink.raised });
    if (processor.state.getRawParameterValue ("style")->load() < 0.5f)
    {
        all.push_back ({ "Peaks", number (-clip) + " dB", ink.clipped });
        all.push_back ({ "Level", number (-taken) + " dB", ink.wide });
    }
    else
    {
        all.push_back ({ "Taken", number (-taken) + " dB", ink.cut });
        if (processor.state.getRawParameterValue ("clip")->load() > 0.0f) all.push_back ({ "Clipped", number (-clip) + " dB", ink.clipped });
    }
    const float each = juce::jmin (112.0f, ((float) getWidth() - 196.0f) / (float) all.size());
    float x = 196.0f;
    for (const auto& one : all)
    {
        g.setColour (one.colour);
        g.setFont (font (17.0f, 600));
        g.drawText (one.value, juce::Rectangle<float> (x, 38.0f, each, 22.0f), juce::Justification::centredLeft);
        g.setColour (ink.dim);
        g.setFont (font (13.0f, 500));
        g.drawText (one.name, juce::Rectangle<float> (x, 64.0f, each, 18.0f), juce::Justification::centredLeft);
        x += each;
    }
}

//==============================================================================
PeakView::PeakView (LimiterProcessor& p)
    : processor (p), link (*p.state.getParameter ("ceiling"), [this] (float v) { ceiling = v; pill.setText ("Ceiling  " + number (v), juce::dontSendNotification); place(); repaint(); })
{
    setTooltip ("The peaks that come out, and the true peak they never pass. Drag the ceiling up or down, turn the wheel over it, or double-click it to type.");
    pill.setJustificationType (juce::Justification::centred);
    pill.setFont (font (13.5f, 600));
    pill.setEditable (false, true);
    pill.addMouseListener (this, false);
    pill.setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    pill.setTitle ("Ceiling");
    pill.onEditorShow = [this]
    {
        if (auto* e = pill.getCurrentTextEditor()) { e->setText (juce::String (ceiling, 1), false); e->setJustification (juce::Justification::centred); e->selectAll(); }
    };
    pill.onTextChange = [this]
    {
        const auto t = pill.getText().replace (utf8 ("\xe2\x88\x92"), "-").replaceCharacter (',', '.').retainCharacters ("0123456789.");
        if (t.isNotEmpty()) link.setValueAsCompleteGesture (juce::jlimit (-6.0f, 0.0f, -std::abs (t.getFloatValue())));
        link.sendInitialUpdate();
    };
    addAndMakeVisible (pill);
    link.sendInitialUpdate();
}

void PeakView::lookAndFeelChanged()
{
    const auto& ink = sky();
    pill.setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);
    const auto on = isMorning() ? juce::Colour (0xfff3efe6) : juce::Colour (0xff1a2236);
    for (auto id : { juce::Label::textColourId, juce::Label::textWhenEditingColourId }) pill.setColour (id, on);
    pill.setColour (juce::Label::outlineWhenEditingColourId, juce::Colours::transparentBlack);
    juce::ignoreUnused (ink);
}

float PeakView::yFor (float dB) const { return juce::jmap (juce::jlimit (kLow, 0.0f, dB), kLow, 0.0f, (float) getHeight() - 6.0f, 14.0f); }
void PeakView::place() { pill.setBounds (getWidth() - 36 - 108, juce::roundToInt (yFor (ceiling)) - 14, 104, 28); }
void PeakView::resized() { place(); }

float PeakView::refresh()
{
    float top = -100.0f;
    for (int c = 0; c < 2; ++c)
    {
        const float now = juce::Decibels::gainToDecibels (processor.takeOutputPeak (c));
        shown[c] = juce::jmax (now, shown[c] - 0.7f);
        top = juce::jmax (top, now);
    }
    repaint();
    return top;
}

void PeakView::mouseDown (const juce::MouseEvent& e) { if (e.getNumberOfClicks() == 1) { startedAt = ceiling; link.beginGesture(); } }
void PeakView::mouseDrag (const juce::MouseEvent& e)
{
    const float perPixel = -kLow / ((float) getHeight() - 20.0f) * (e.mods.isShiftDown() ? 0.2f : 1.0f);
    link.setValueAsPartOfGesture (juce::jlimit (-6.0f, 0.0f, startedAt - (float) e.getDistanceFromDragStartY() * perPixel));
}
void PeakView::mouseUp (const juce::MouseEvent& e) { if (e.getNumberOfClicks() <= 1) link.endGesture(); }
void PeakView::mouseDoubleClick (const juce::MouseEvent&) { pill.showEditor(); }
void PeakView::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
    if (std::abs (wheel.deltaY) > 0.0f) link.setValueAsCompleteGesture (juce::jlimit (-6.0f, 0.0f, ceiling + (wheel.deltaY > 0.0f ? 0.1f : -0.1f)));
}

void PeakView::paint (juce::Graphics& g)
{
    const auto& ink = sky();
    const float x = (float) getWidth() - 24.0f, bottom = (float) getHeight() - 6.0f;
    const auto bar = isMorning() ? juce::Colour (0xff1f4351) : juce::Colour (0xffffd9bd);
    for (int c = 0; c < 2; ++c)
    {
        const float left = x + (float) c * 12.0f - 1.0f, top = yFor (shown[c]);
        g.setColour (ink.line);
        g.fillRoundedRectangle (left, 8.0f, 8.0f, bottom - 8.0f, 4.0f);
        if (shown[c] <= kLow) continue;
        g.setGradientFill (juce::ColourGradient (bar, 0.0f, 14.0f, bar.withAlpha (0.30f), 0.0f, bottom, false));
        g.fillRoundedRectangle (left, top, 8.0f, bottom - top, 4.0f);
    }
    g.setColour (ink.text);
    const float y = yFor (ceiling);
    g.fillRect (x - 12.0f, y - 1.0f, 34.0f, 2.0f);
    g.fillRoundedRectangle (pill.getBounds().toFloat(), 14.0f);
}

//==============================================================================
HistoryView::HistoryView()
{
    setTooltip ("The last minute. From the top: what was taken, in violet off the peaks, in yellow off the whole signal, in orange by the bands. At the bottom, the peaks that came out. The green line is the gain given to quiet passages.");
}

void HistoryView::add (const Moment& m, double now)
{
    gathered.selective = juce::jmax (gathered.selective, m.selective);
    gathered.wide = juce::jmax (gathered.wide, m.wide);
    gathered.clip = juce::jmax (gathered.clip, m.clip);
    gathered.out = juce::jmax (gathered.out, m.out);
    gathered.raised = m.raised;
    if (last <= 0.0 || now - last > 1.0) last = now - 1.01 * kEvery;   // it starts, or starts again: the time between is not drawn
    if (now - last < kEvery) return;
    for (; now - last >= kEvery; last += kEvery) { moments[(size_t) pos] = gathered; pos = (pos + 1) % kPoints; }
    gathered = {};
    repaint();
}

const HistoryView::Moment& HistoryView::ago (double seconds) const
{
    return moments[(size_t) ((pos + kPoints - 1 - juce::jlimit (0, kPoints - 1, (int) (seconds / kEvery))) % kPoints)];
}

void HistoryView::paint (juce::Graphics& g)
{
    const auto& ink = ground();
    const float w = (float) getWidth(), h = (float) getHeight();
    const float scale = juce::jlimit (1.0f, 2.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const int pw = juce::jmax (1, juce::roundToInt (w * scale)), ph = juce::jmax (1, juce::roundToInt (h * scale));
    if (picture.getWidth() != pw || picture.getHeight() != ph) picture = juce::Image (juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType());

    // Written pixel by pixel: ten times lighter than as many small rectangles.
    juce::Path gain;
    {
        const auto field = ground().bg.overlaidWith (ink.field);
        const auto solid = [&field] (juce::Colour c) { return field.overlaidWith (c).getPixelARGB(); };
        const auto back = solid ({}), peak = solid (ink.dim.withMultipliedAlpha (0.35f)), violet = solid (ink.clipped), orange = solid (ink.cut), yellow = solid (ink.wide);
        juce::Image::BitmapData to (picture, juce::Image::BitmapData::writeOnly);
        bool drawing = false;
        for (int x = 0; x < pw; ++x)
        {
            // every moment under this column counts: a short peak must not fall between two
            const int from = x * kPoints / pw, end = juce::jmax (from + 1, (x + 1) * kPoints / pw);
            Moment m;
            for (int i = from; i < end; ++i)
            {
                const auto& n = moments[(size_t) ((pos + i) % kPoints)];
                m.selective = juce::jmax (m.selective, n.selective); m.wide = juce::jmax (m.wide, n.wide); m.clip = juce::jmax (m.clip, n.clip);
                m.out = juce::jmax (m.out, n.out); m.raised = n.raised;
            }
            const auto deep = [ph] (float dB) { return juce::roundToInt ((float) ph * juce::jlimit (0.0f, 1.0f, dB / kDeep)); };
            const int a = deep (m.clip), b = deep (m.clip + m.selective), c = deep (m.clip + m.selective + m.wide);
            const int top = ph - juce::roundToInt ((float) ph * 0.8f * juce::jlimit (0.0f, 1.0f, (m.out + 40.0f) / 40.0f));
            for (int y = 0; y < ph; ++y)
                reinterpret_cast<juce::PixelARGB*> (to.getPixelPointer (x, y))->set (y < a ? violet : y < b ? orange : y < c ? yellow : y >= top ? peak : back);
            if (riding && m.out > -99.0f)
            {
                const float px = (float) x / scale, y = h - 2.0f - (h - 4.0f) * juce::jlimit (0.0f, 1.0f, m.raised / kRaise);
                if (drawing) gain.lineTo (px, y); else gain.startNewSubPath (px, y);
                drawing = true;
            }
            else drawing = false;
        }
    }
    juce::Graphics::ScopedSaveState clipped (g);
    juce::Path frame;
    frame.addRoundedRectangle (getLocalBounds().toFloat(), 6.0f);
    g.reduceClipRegion (frame);
    g.drawImage (picture, getLocalBounds().toFloat());
    g.setColour (ink.raised);  g.strokePath (gain, juce::PathStrokeType (1.6f));

    if (pointed < 0.0f) return;
    const double seconds = juce::jlimit (0.0, kSpan, (1.0 - (double) pointed / w) * kSpan);
    const auto& m = ago (seconds);
    juce::String text = juce::String (juce::roundToInt (seconds)) + " s ago: ";
    if (m.out <= -99.0f) text << "nothing";
    else
    {
        text << number (-(m.selective + m.wide)) << " dB";
        if (m.clip > 0.05f) text << ", clip " << number (-m.clip) << " dB";
        if (riding) text << ", raised " << number (m.raised) << " dB";
        text << ", peak " << number (m.out) << " dB";
    }
    const auto f = font (12.0f, 600);
    const float tw = widthOf (f, text) + 18.0f, tx = pointed + 10.0f + tw > w ? pointed - 10.0f - tw : pointed + 10.0f;
    g.setColour (ink.text);
    g.fillRect (pointed, 0.0f, 1.0f, h);
    g.setColour (ink.bg.withAlpha (0.92f));
    g.fillRoundedRectangle (tx, h * 0.5f - 11.0f, tw, 22.0f, 11.0f);
    g.setColour (ink.text);
    g.setFont (f);
    g.drawText (text, juce::Rectangle<float> (tx, h * 0.5f - 11.0f, tw, 22.0f), juce::Justification::centred);
}

//==============================================================================
LimiterEditor::LimiterEditor (LimiterProcessor& p)
    : AudioProcessorEditor (p), processor (p), relief (p), readings (p), peaks (p),
      listen ({ "Master", "Original", "Delta" }, { "The final result", "The input signal, without the gain or the limiter", "Only what the limiter removes" }, true),
      slots ({ "A", "B" }, { "The first set of settings", "The second set of settings, to compare. It starts as a copy of the first." }, true),
      style ({ "Transparent", "Selective" },
             { "Takes each peak down with a short pulse shaped to hide under the music, and leaves the level alone. Where the music hides too little, a slow gain takes a part of the work.",
               "Only the bands that make a peak are lowered. The rest keeps its level, and the balance between the frequencies moves with the peaks." }),
      styleLink (*p.state.getParameter ("style"), [this] (float v) { showStyle (juce::roundToInt (v)); }),
      release ({ "Steady", "Short", "Fitted" },
               { "Holds the gain for as long as the sound is held, so that it does not breathe with the beats of a chord (organ, strings, choir). The steadiest, and the least loud: on a dense passage it takes about 1 to 1.5 LU more.",
                 "After a short, isolated peak the gain comes back in a few milliseconds. A held note keeps its slow release.",
                 "After a short, isolated peak the reduction ends with the peak: the gain comes back the way it went down. A held note keeps its slow release." }),
      releaseLink (*p.state.getParameter ("return"), [this] (float v) { release.setIndex (juce::roundToInt (v)); })
{
    setLookAndFeel (&groundLook);
    addAndMakeVisible (relief);
    addAndMakeVisible (history);
    for (auto* c : std::initializer_list<juce::Component*> { &readings, &peaks, &listen, &slots, &presets, &equal, &light })
    {
        c->setLookAndFeel (&skyLook);
        addAndMakeVisible (c);
    }

    // --- in the sky
    listen.setIndex (processor.listen);
    listen.onChange = [this] { processor.listen = listen.index(); };
    slots.setIndex (processor.slot);
    slots.onChange = [this] { if (slots.index() != processor.slot) processor.switchSlot(); };
    equal.setButtonText ("Equal loudness");
    equal.setTooltip ("Master and original at the same loudness, to compare without being fooled by level: the louder of the two is turned down. Loudness is read over the last few seconds. No effect on an offline render.");
    equal.setToggleState (processor.equalLevel, juce::dontSendNotification);
    equal.onClick = [this] { processor.equalLevel = equal.getToggleState(); };
    presets.getProperties().set ("quiet", true);
    presets.setTooltip ("Places to start from, and your own. A preset sets the character of the limiter and leaves the gain, the ceiling and the levels of the piece as they are.");
    presets.onClick = [this] { choosePreset(); };
    light.onClick = [this] { setMorning (! isMorning()); };

    // --- on the ground: the settings that matter most of the time
    gainLink = std::make_unique<Attachment> (processor.state, "gain", gain.slider);
    raiseLink = std::make_unique<Attachment> (processor.state, "liftmax", raise.slider);
    smoothnessLink = std::make_unique<Attachment> (processor.state, "smooth", smoothness.slider);
    selectivityLink = std::make_unique<Attachment> (processor.state, "selectivity", selectivity.slider);
    gain.showFigure (1);
    raise.showFigure (1);
    smoothness.showFigure (0);
    selectivity.showFigure (0);
    gain.slider.setTooltip ("Gain applied before the limiter.");
    raise.slider.setTooltip ("A slow gain ahead of the limiter that raises the quiet passages, by this much at most, and leaves the loud ones untouched. Which passages are quiet is set in Advanced.");
    smoothness.slider.setTooltip ("How far what the limiter adds stays under what the ear can hear behind the music. 0%: just under it, the level moves the least. 100%: far under it, and the slow gain does more of the work.");
    selectivity.slider.setTooltip ("0%: a wideband limiter. 100%: the bands that make a peak take all the reduction they can, 6 dB at most each.");
    for (auto* f : { &gain, &raise, &smoothness, &selectivity }) addAndMakeVisible (f);
    style.onChange = [this] { styleLink.setValueAsCompleteGesture ((float) style.index()); };
    addAndMakeVisible (style);
    liftOn.setTitle ("Raise quiet passages");
    liftOn.getProperties().set ("leaf", true);
    liftOn.setTooltip ("Switches the raising of quiet passages. It changes the latency: do it while stopped.");
    liftLink = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (processor.state, "lift", liftOn);
    addAndMakeVisible (liftOn);
    advancedButton.onClick = [this] { showAdvanced (! processor.advanced); };
    addAndMakeVisible (advancedButton);

    // --- the rest
    const auto fine = [this] (Fine& f, const char* id, const char* before, const char* after, int decimals, int textWidth, const char* tip)
    {
        f.slider.setSliderStyle (juce::Slider::LinearHorizontal);
        f.slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, textWidth, 20);
        f.slider.setTitle (juce::String (before));
        f.slider.setTooltip (tip);
        f.link = std::make_unique<Attachment> (processor.state, id, f.slider);
        if (decimals >= 0)
            f.slider.textFromValueFunction = [b = juce::String (before), a = juce::String (after), decimals] (double v)
            {
                return b + " " + number ((float) v, decimals) + a;
            };
        f.slider.updateText();
        addChildComponent (f.slider);
    };
    fine (lift[0], "liftbelow", "under", " LUFS", 0, 108, "The loudness under which a passage is quiet. Louder ones are never touched. A place to start: 3 LU under the integrated loudness, once the music has played.");
    fine (lift[1], "liftstrength", "strength", "%", 0, 108, "How much of the distance to that loudness is made up.");
    fine (lift[2], "liftfloor", "room", " LUFS", 0, 108, "The loudness under which there is only the room, or the end of a reverberation. The gain is held there instead of rising.");
    fine (lift[3], "liftahead", "ahead", " s", 1, 108, "How far ahead the gain knows the music, to be back down before a loud passage. It is a latency, told to the host. The longer, the slower the moves.");
    for (auto& l : lift) l.slider.getProperties().set ("leaf", true);
    fine (clip, "clip", "depth", " dB", 1, 100, "Transparent: up to this much of each peak is shaved rather than turned down, as long as the music hides it. The level moves less. Selective: clips the highest short peaks before the limiter, by this depth at most and never below the ceiling. At 0 dB nothing more is clipped.");
    fine (softness, "clipsoft", "softness", "%", 0, 100, "Selective style only. 0%: hard clip. Higher, the corner becomes a curve that starts under the clip level, with fewer high harmonics. The peak ends at the same height.");
    fine (spared, "msbias", "", "", -1, 80, "In Mid/Side, protects the mid or the side: at 100% the bands leave it alone and the other part takes the reduction. Double-click: neutral.");

    midSide.setButtonText ("Mid/Side");
    midSide.setTooltip ("The mid and the side of each band each lose their own share of a peak, instead of going down together. A peak made by the mid leaves the side untouched. No effect at 0% selectivity.");
    midSideLink = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (processor.state, "midside", midSide);
    addChildComponent (midSide);
    releaseName.setText ("Release", juce::dontSendNotification);
    releaseName.setFont (font (13.5f, 500));
    releaseName.setBorderSize ({ 0, 0, 0, 0 });
    addChildComponent (releaseName);
    addChildComponent (release);
    release.onChange = [this] { releaseLink.setValueAsCompleteGesture ((float) release.index()); };
    releaseLink.sendInitialUpdate();
    styleLink.sendInitialUpdate();

    sendLookAndFeelChange();   // the sliders made their figures before they had this look
    setResizable (true, true);
    setSize (1080, kSimple + (processor.advanced ? kAdvanced : 0));
    showAdvanced (processor.advanced);
    startTimerHz (30);
}

LimiterEditor::~LimiterEditor()
{
    stopTimer();
    for (auto* c : getChildren()) c->setLookAndFeel (nullptr);
    setLookAndFeel (nullptr);
}

void LimiterEditor::setMorning (bool m)
{
    ui::setMorning (m);
    skyLook.refresh();
    groundLook.refresh();
    sendLookAndFeelChange();
    repaint();
}

/** The window grows by the height of the panel, so that the landscape keeps its size. */
void LimiterEditor::showAdvanced (bool on)
{
    const bool change = on != processor.advanced;
    processor.advanced = on;
    const int extra = on ? kAdvanced : 0;
    advancedButton.setButtonText (on ? "Close" : "Advanced");
    for (auto* c : std::initializer_list<juce::Component*> { &lift[0].slider, &lift[1].slider, &lift[2].slider, &lift[3].slider, &clip.slider, &softness.slider,
                                                             &spared.slider, &midSide, &releaseName, &release }) c->setVisible (on);
    const int height = getHeight() + (change ? (on ? kAdvanced : -kAdvanced) : 0);
    setResizeLimits (980, 570 + extra, 2000, 1300 + extra);
    setSize (getWidth(), height);
    resized();
    repaint();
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
    menu.setLookAndFeel (&groundLook);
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
    naming->setLookAndFeel (&groundLook);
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
    relief.refresh();
    const float peak = peaks.refresh();
    readings.notePeak (peak);
    history.set (processor.riding());
    if (relief.playing()) history.add ({ relief.selectiveDb(), relief.wideDb(), relief.clipDb(), processor.riding() ? processor.rider.gain() : 0.0f, peak }, juce::Time::getMillisecondCounterHiRes() * 0.001);
    readings.refresh (relief.selectiveDb() + relief.wideDb(), relief.clipDb());
    if (slots.index() != processor.slot) slots.setIndex (processor.slot);

    // What has no effect just now is dimmed.
    const auto value = [this] (const char* id) { return processor.state.getRawParameterValue (id)->load(); };
    const bool raising = value ("lift") > 0.5f;
    if (raise.slider.isEnabled() != raising) { raise.slider.setEnabled (raising); raise.repaint(); }
    for (auto& l : lift) l.slider.setEnabled (raising);
    softness.slider.setEnabled (value ("clip") > 0.0f && value ("style") > 0.5f);
    spared.slider.setEnabled (value ("midside") > 0.5f && value ("style") > 0.5f);
}

/** Each style has its own setting in the first row, and the release and the mid/side only act in the second. */
void LimiterEditor::showStyle (int index)
{
    style.setIndex (index);
    const bool bands = index == 1;
    smoothness.setVisible (! bands);
    selectivity.setVisible (bands);
    for (auto* c : std::initializer_list<juce::Component*> { &releaseName, &release, &midSide }) c->setEnabled (bands);
    releaseName.setAlpha (bands ? 1.0f : 0.45f);
    release.repaint();
    repaint();
}

void LimiterEditor::paint (juce::Graphics& g)
{
    g.fillAll (groundColour());
    if (! processor.advanced) return;
    drawCard (g, cards[0], "1", "Raise quiet passages");
    drawCard (g, cards[1], "2", "Clip short peaks");
    drawCard (g, cards[2], "3", style.index() == 1 ? "Limiter" : "Limiter, Selective style only");
}

void LimiterEditor::paintOverChildren (juce::Graphics& g)
{
    const auto title = juce::Rectangle<float> (28.0f, 10.0f, 300.0f, 40.0f);
    g.setColour (sky().text);
    g.setFont (font (20.0f, 600));
    g.drawText ("Oreades", title, juce::Justification::centredLeft);
    g.setColour (sky().dim);
    const float x = widthOf (font (20.0f, 600), "Oreades ") + 1.0f;
    g.setFont (font (20.0f, 400));
    g.drawText ("Limiter", title.withTrimmedLeft (x), juce::Justification::centredLeft);
}

void LimiterEditor::resized()
{
    constexpr int side = 28;
    auto r = getLocalBounds();
    const auto middle = [] (juce::Rectangle<int> a, int height) { return a.withSizeKeepingCentre (a.getWidth(), height); };

    if (processor.advanced)
    {
        auto panel = r.removeFromBottom (kAdvanced).reduced (side, 0).withTrimmedBottom (18);
        const int gap = 12, width = panel.getWidth() - 2 * gap;
        cards[0] = panel.removeFromLeft (width * 42 / 100);
        panel.removeFromLeft (gap);
        cards[1] = panel.removeFromLeft (width * 23 / 100);
        panel.removeFromLeft (gap);
        cards[2] = panel;
        const auto inside = [] (juce::Rectangle<int> c) { return c.reduced (kCardPad, 0).withTrimmedTop (kCardHead + 8).withTrimmedBottom (8); };
        const auto row = [] (juce::Rectangle<int>& a) { auto t = a.removeFromTop (26); a.removeFromTop (10); return t; };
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
        auto t = row (c);
        releaseName.setBounds (t.removeFromLeft (62).withTrimmedLeft (2));
        release.setBounds (t);
        t = row (c);
        midSide.setBounds (t.removeFromLeft (99));
        t.removeFromLeft (8);
        spared.slider.setBounds (t);
    }

    auto controls = r.removeFromBottom (kControls).reduced (side, 0).withTrimmedBottom (18);
    advancedButton.setBounds (controls.removeFromRight (112).withSizeKeepingCentre (112, 36).translated (0, 8));
    controls.removeFromRight (30);
    const int gap = 44, each = (controls.getWidth() - 2 * gap) * 36 / 100;
    gain.setBounds (controls.removeFromLeft (each));
    controls.removeFromLeft (gap);
    raise.setBounds (controls.removeFromLeft (each));
    controls.removeFromLeft (gap);
    smoothness.setBounds (controls);
    selectivity.setBounds (controls);
    style.setBounds (controls.getX() - 2, controls.getY() - 5, juce::jmin (218, controls.getWidth() + 2), 26);
    liftOn.setBounds (raise.getRight() - 34, raise.getY() - 1, 34, 20);
    r.removeFromBottom (16);
    history.setBounds (r.removeFromBottom (kHistory).reduced (side, 0));

    relief.setBounds (r);

    auto sky = r.reduced (side, 0);
    auto head = sky.removeFromTop (62);
    light.setBounds (middle (head.removeFromRight (30), 30).translated (4, 0));
    head.removeFromRight (10);
    equal.setBounds (middle (head.removeFromRight (148), 28));
    head.removeFromRight (12);
    presets.setBounds (middle (head.removeFromRight (84), 30));
    head.removeFromRight (6);
    const int ab = slots.idealWidth(), words = listen.idealWidth();
    slots.setBounds (middle (head.removeFromRight (ab), 40));
    head.removeFromLeft (190);
    listen.setBounds (middle (head.withSizeKeepingCentre (words, 40), 40));

    peaks.setBounds (sky.removeFromRight (150).withTrimmedTop (4).withTrimmedBottom (ReliefView::kFoot + 40));
    readings.setBounds (sky.removeFromTop (88));
}
