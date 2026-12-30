#include "PluginEditor.h"

using namespace ui;

namespace
{
float toDb (float reduction) { return -juce::Decibels::gainToDecibels (juce::jmax (0.001f, 1.0f - reduction)); }
}

//==============================================================================
ReliefView::ReliefView (LimiterProcessor& p) : processor (p)
{
    const auto hann = [] (int i, int n) { return 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) n); };
    for (int i = 0; i < kSize; ++i) window[(size_t) i] = hann (i, kSize);
    for (int i = 0; i < kLong; ++i) longWindow[(size_t) i] = hann (i, kLong);
    level.fill (-120.0f);
    taken.fill (0.0f);
    setOpaque (true);
}

void ReliefView::listen (const float* x, int n)
{
    const int wanted = juce::jmax (1, juce::roundToInt (processor.getSampleRate() / 48000.0));
    if (wanted != factor)
    {
        factor = wanted;
        phase = 0;
        narrow.assign (factor > 1 ? (size_t) (48 * factor) : 0, 0.0f);
        tail.assign (2 * narrow.size(), 0.0f);
        float sum = 0.0f;
        for (size_t i = 0; i < narrow.size(); ++i)
        {
            const float d = (float) i - 0.5f * (float) (narrow.size() - 1), a = juce::MathConstants<float>::twoPi * 0.4583f / (float) factor;   // 22 kHz
            sum += narrow[i] = std::sin (a * d) / d * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * ((float) i + 0.5f) / (float) narrow.size()));
        }
        for (auto& v : narrow) v /= sum;
    }
    const auto keep = [this] (float v) { history[(size_t) writePos] = v; writePos = (writePos + 1) % kLong; };
    if (factor == 1) { for (int i = 0; i < n; ++i) keep (x[i]); return; }
    const int taps = (int) narrow.size();
    for (int i = 0; i < n; ++i)
    {
        phase = (phase + 1) % taps;
        tail[(size_t) phase] = tail[(size_t) (phase + taps)] = x[i];
        if (phase % factor != 0) continue;
        const float* from = tail.data() + phase + 1;
        float v = 0.0f;
        for (int k = 0; k < taps; ++k) v += from[k] * narrow[(size_t) k];
        keep (v);
    }
}

/** The power in each sixth of an octave, from two transforms: a long one, which tells the low notes
    apart, and one half as long above them, which follows the music more closely. */
void ReliefView::analyse()
{
    const double rate = juce::jmax (1.0, processor.getSampleRate() / factor);
    Relief::Line low {};
    for (const bool slow : { true, false })
    {
        const int size = slow ? kLong : kSize;
        const auto& shape = slow ? longWindow : window;
        for (int i = 0; i < size; ++i)
        {
            re[(size_t) i] = history[(size_t) ((writePos + kLong - size + i) % kLong)] * shape[(size_t) i];
            im[(size_t) i] = 0.0f;
        }
        (slow ? longFft : fft).forward (re.data(), im.data());
        const int half = size / 2;
        const double bin = rate / size;   // a note is no narrower than that
        double sum = 0.0;
        for (int k = 0; k < half; ++k)   // all the power up to the edge between this bin and the next
        {
            sum += (double) re[(size_t) k] * re[(size_t) k] + (double) im[(size_t) k] * im[(size_t) k];
            sums[(size_t) k] = (float) (sum * 16.0 / 1.5 / ((double) size * size));   // a full-scale sine reads 0 dB
        }
        const auto upTo = [&] (double hz)
        {
            const double at = juce::jlimit (0.0, half - 1.001, hz * size / rate - 0.5);
            const auto k = (size_t) at;
            return sums[k] + (sums[k + 1] - sums[k]) * (float) (at - (double) k);
        };
        for (int p = 0; p < kPoints; ++p)
        {
            const float hz = Relief::frequencyAt ((float) p / (float) (kPoints - 1));
            const float mix = juce::jlimit (0.0f, 1.0f, std::log2 (hz / 140.0f));   // from the long one to the other between 140 and 280 Hz
            if (slow ? mix >= 1.0f : mix <= 0.0f) continue;
            const float now = 10.0f * std::log10 (juce::jmax (0.0f, upTo (juce::jmax (hz * 1.059, hz + bin)) - upTo (juce::jmin (hz * 0.944, hz - bin))) + 1.0e-12f);
            if (slow) { low[(size_t) p] = now; if (mix > 0.0f) continue; }
            const float both = slow ? now : mix < 1.0f ? low[(size_t) p] + mix * (now - low[(size_t) p]) : now;
            auto& l = level[(size_t) p];
            l = both > l ? l + 0.6f * (both - l) : juce::jmax (both, l - 2.0f);
        }
    }
}

void ReliefView::refresh()
{
    float chunk[2048];
    int got, total = 0;
    while ((got = processor.readScope (chunk, 2048)) > 0) { listen (chunk, got); total += got; }

    wideShown = juce::jmax (toDb (processor.engine.takeWideReduction()), wideShown * 0.86f);
    int where = 0; float most = 0.0f; bool side = false;
    for (int b = 0; b < limiter::Engine::kBands; ++b)
    {
        // In stereo the middle and the sides of a band lose the same.
        const float m = toDb (processor.engine.takeBandReduction (b)), s = toDb (processor.engine.takeSideReduction (b));
        if (juce::jmax (m, s) > most) { most = juce::jmax (m, s); where = b; side = s > m; }
        bands[(size_t) b] = juce::jmax (m, bands[(size_t) b] * 0.86f);
        sides[(size_t) b] = juce::jmax (s, sides[(size_t) b] * 0.86f);
    }

    // Nothing plays: the landscape stands still, and costs nothing.
    silent = total > 0 ? 0 : juce::jmin (silent + 1, 1000);
    if (silent > 8) { lastPush = 0.0; return; }
    if (total > 0) analyse();

    // The crest in front: height from the level, and above it what is taken there.
    Relief::Line height;
    constexpr int nb = limiter::Engine::kBands;
    int band = 0;
    for (int p = 0; p < kPoints; ++p)
    {
        const float a = level[(size_t) juce::jmax (0, p - 1)], b = level[(size_t) p], c = level[(size_t) juce::jmin (kPoints - 1, p + 1)];
        height[(size_t) p] = 0.88f * std::pow (juce::jlimit (0.0f, 1.0f, (0.25f * a + 0.5f * b + 0.25f * c + 66.0f) / 60.0f), 1.6f);
        const float hz = Relief::frequencyAt ((float) p / (float) (kPoints - 1));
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
    const float horizonY = juce::jmax (groundY * 0.585f, (kClear + 0.4f * groundY) / 1.4f);   // the furthest crests stay under the figures
    relief.draw (picture, isMorning() ? Relief::morning() : Relief::dusk(), (float) step, horizonY * scale, (groundY + 14.0f) * scale, scale);
    g.drawImage (picture, getLocalBounds().toFloat());

    // the ground rises to meet the foot of the mountains
    const auto earth = groundColour();
    g.setGradientFill (juce::ColourGradient (earth.withAlpha (0.0f), 0.0f, groundY - 70.0f, earth, 0.0f, groundY + 16.0f, false));
    g.fillRect (0.0f, groundY - 70.0f, w, h - groundY + 70.0f);

    const auto named = [] (float hz) { return hz < 1000.0f ? juce::String (juce::roundToInt (hz)) : juce::String (juce::roundToInt (hz / 1000.0f)) + "k"; };
    const float airY = groundY * 0.56f;
    for (float hz : { 20.0f, 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f, 20000.0f })
    {
        const float x = std::round (Relief::place (hz) * w);
        const auto line = ground().text.withAlpha (0.16f);
        g.setGradientFill (juce::ColourGradient (line.withAlpha (0.0f), 0.0f, airY, line, 0.0f, groundY, false));
        g.fillRect (x, airY, 1.0f, groundY + 4.0f - airY);
        const bool end = hz < 21.0f || hz > 19999.0f;
        g.setFont (font (12.5f, end ? 600 : 500));
        g.setColour (end ? ground().text : ground().dim);
        g.drawText (named (hz) + (end ? "Hz" : ""), juce::Rectangle<float> (x - 27.0f, groundY + 9.0f, 54.0f, 16.0f), juce::Justification::centred);
    }

    if (pointed.x >= 0.0f)
    {
        const float hz = Relief::frequencyAt (pointed.x / w);
        if (hz >= 19.0f && hz <= 21000.0f)
        {
            const int p = juce::jlimit (0, kPoints - 1, juce::roundToInt (pointed.x / w * (float) (kPoints - 1)));
            const float loud = level[(size_t) p];
            const auto t = (hz < 1000.0f ? juce::String (juce::roundToInt (hz)) + " Hz" : juce::String (hz / 1000.0f, hz < 10000.0f ? 2 : 1) + " kHz") + (loud > -90.0f ? "   " + number (loud, 0) + " dB" : juce::String());
            const auto f = font (13.0f, 600);
            const float tw = widthOf (f, t) + 20.0f, tx = juce::jlimit (4.0f, w - tw - 4.0f, pointed.x - tw * 0.5f), ty = juce::jlimit (airY, groundY - 26.0f, pointed.y - 34.0f);
            g.setColour (sky().text.withAlpha (0.55f));
            g.fillRect (pointed.x, airY, 1.0f, groundY + 4.0f - airY);
            g.setColour (sky().bg.withAlpha (0.85f));
            g.fillRoundedRectangle (tx, ty, tw, 24.0f, 12.0f);
            g.setColour (sky().text);
            g.setFont (f);
            g.drawText (t, juce::Rectangle<float> (tx, ty, tw, 24.0f), juce::Justification::centred);
        }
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

void Readings::mouseUp (const juce::MouseEvent&)
{
    peakMax = -100.0f;
    processor.loudness.requestReset();
    processor.trace.forget();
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
    const std::vector<One> all { { "Short-term", shown (processor.loudness.shortTerm, "LUFS"), ink.text }, { "Range", shown (processor.loudness.range, "LU"), ink.text },
                           { "True peak", shown (peakMax, "dBTP"), ink.text } };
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
namespace { constexpr int kSpans[] { 10, 30, 60 }; }

ReductionView::ReductionView (LimiterProcessor& p)
    : processor (p), span ({ "10 s", "30 s", "60 s" }, { "Shows the last 10 seconds", "Shows the last 30 seconds", "Shows the last minute" }, true)
{
    setTooltip ("What the limiter and the clipper take, to the same scale, over the last seconds. Behind the limiter, the peaks that come out. Click to start the maximums again.");
    addAndMakeVisible (span);
    for (int i = 0; i < 3; ++i) if (processor.seconds >= kSpans[i]) span.setIndex (i);
    span.onChange = [this] { processor.seconds = kSpans[span.index()]; repaint(); };
}

void ReductionView::resized() { const int w = span.idealWidth(); span.setBounds (getWidth() - kFigures - w + 13, -4, w, 26); }
void ReductionView::mouseUp (const juce::MouseEvent&) { processor.trace.forget(); repaint(); }

float ReductionView::deepFor (float limiterDb, float clipperDb, float clipperShare)
{
    for (float deep : { 3.0f, 6.0f, 12.0f }) if (limiterDb <= 0.95f * deep && clipperDb <= 0.95f * deep * clipperShare) return deep;
    return 24.0f;
}

ReductionView::Lanes ReductionView::lanes() const
{
    constexpr float gap = 8.0f, foot = 16.0f, strip = 22.0f, rise = 32.0f;
    Lanes l;
    float y = (float) kHead, room = (float) (getHeight() - kHead) - foot - gap;
    const bool clipping = processor.state.getRawParameterValue ("clip")->load() > 0.0f, riding = processor.riding();
    if (riding) room -= rise + gap;
    l.clipper.height = clipping ? std::round (room * 0.36f) : strip;
    l.limiter = { y, room - l.clipper.height, 6.0f };
    l.clipper.y = y + l.limiter.height + gap;
    if (riding) l.raised = { l.clipper.y + l.clipper.height + gap, rise, 12.0f };
    const float share = l.clipper.height / l.limiter.height;
    l.limiter.deep = deepFor (deepLimiter, clipping ? deepClipper : 0.0f, share);
    l.clipper.deep = l.limiter.deep * share;
    return l;
}

void ReductionView::refresh()
{
    const auto& trace = processor.trace;
    const auto written = (int64_t) trace.written();
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001, before = shownEnd;
    shownEnd += (now - lastTime) / limiter::Trace::kEvery;
    lastTime = now;
    shownEnd = juce::jlimit ((double) juce::jmax ((int64_t) 0, written - 15), (double) written, shownEnd);

    // the meters: up at once, down gently; the figures: the most of the last moments, ten times a second
    float limiterNew = 0.0f, clipperNew = 0.0f, limiterHeld = 0.0f, clipperHeld = 0.0f;
    for (int64_t i = juce::jmax (seen, written - 100); i < written; ++i) { const auto m = trace.at (i); limiterNew = juce::jmax (limiterNew, m.limiter); clipperNew = juce::jmax (clipperNew, m.clipper); raisedNow = m.raised; }
    const bool still = seen == written;
    seen = written;
    limiterNow = juce::jmax (limiterNew, limiterNow * 0.80f - 0.01f, 0.0f);
    clipperNow = juce::jmax (clipperNew, clipperNow * 0.80f - 0.01f, 0.0f);
    if (++turn % 3 == 0)
    {
        for (int64_t i = written - 50; i < written; ++i) { const auto m = trace.at (i); limiterHeld = juce::jmax (limiterHeld, m.limiter); clipperHeld = juce::jmax (clipperHeld, m.clipper); }
        limiterFigure = limiterHeld;
        clipperFigure = clipperHeld;
    }
    if (still && shownEnd == before && turn % 15 != 0) return;   // nothing plays: nothing moves
    repaint();
}

void ReductionView::paint (juce::Graphics& g)
{
    const auto& ink = ground();
    const auto& trace = processor.trace;
    const auto area = plot();
    const float w = area.getWidth(), h = area.getHeight();
    const float scale = juce::jlimit (1.0f, 2.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const int pw = juce::jmax (1, juce::roundToInt (w * scale)), ph = juce::jmax (1, juce::roundToInt (h * scale));
    if (picture.getWidth() != pw || picture.getHeight() != ph) picture = juce::Image (juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType());

    // What each column shows. The columns are tied to the slices, not to the window: they scroll without shimmering.
    const double per = processor.seconds / limiter::Trace::kEvery / pw;
    const auto endColumn = (int64_t) std::floor (shownEnd / per);
    std::vector<limiter::Trace::Moment> columns ((size_t) pw);
    deepLimiter = deepClipper = 0.0f;
    for (int x = 0; x < pw; ++x)
    {
        const auto column = endColumn - (pw - x);
        const auto from = (int64_t) std::floor ((double) column * per), end = juce::jmax (from + 1, (int64_t) std::floor ((double) (column + 1) * per));
        auto& m = columns[(size_t) x];
        for (auto i = from; i < end; ++i)
        {
            const auto n = trace.at (i);
            m.limiter = juce::jmax (m.limiter, n.limiter); m.whole = juce::jmax (m.whole, n.whole); m.clipper = juce::jmax (m.clipper, n.clipper);
            m.out = juce::jmax (m.out, n.out); m.raised = n.raised;
        }
        deepLimiter = juce::jmax (deepLimiter, m.limiter);
        deepClipper = juce::jmax (deepClipper, m.clipper);
    }
    const auto l = lanes();
    const bool clipping = processor.state.getRawParameterValue ("clip")->load() > 0.0f, riding = l.raised.height > 0.0f, banded = processor.state.getRawParameterValue ("style")->load() > 0.5f;

    // Written pixel by pixel: ten times lighter than as many small rectangles.
    const auto field = ink.bg.overlaidWith (ink.field);
    {
        const auto over = [&field] (juce::Colour c, float alpha) { return field.overlaidWith (c.withMultipliedAlpha (alpha)).getPixelARGB(); };
        const auto none = ink.bg.getPixelARGB(), back = field.getPixelARGB(), music = over (ink.text, 0.11f);
        juce::Image::BitmapData to (picture, juce::Image::BitmapData::writeOnly);
        const auto at = [&to] (int x, int y) { return reinterpret_cast<juce::PixelARGB*> (to.getPixelPointer (x, y)); };
        for (int y = 0; y < ph; ++y) for (int x = 0; x < pw; ++x) at (x, y)->set (none);
        const auto px = [&] (float y) { return juce::jlimit (0, ph, juce::roundToInt ((y - area.getY()) * scale)); };
        const int edge = juce::jmax (1, juce::roundToInt (1.5f * scale));

        // One lane: `deep` hangs from its top, `inner` of it in a fuller colour, with a clear edge that goes from one column to the next.
        const auto hang = [&] (const Lane& lane, juce::Colour colour, auto deepAt, auto innerAt, auto backAt)
        {
            const int top = px (lane.y), bottom = px (lane.y + lane.height);
            const auto soft = over (colour, 0.42f), full = over (colour, 0.80f), line = over (colour.brighter (0.25f), 1.0f);
            const auto pixels = [&] (float dB) { return top + juce::jlimit (0, bottom - top, juce::roundToInt (dB / lane.deep * (float) (bottom - top))); };
            int last = -1;
            for (int x = 0; x < pw; ++x)
            {
                const auto& m = columns[(size_t) x];
                const int d = pixels (deepAt (m)), i = pixels (innerAt (m)), behind = backAt (m, top, bottom);
                for (int y = top; y < bottom; ++y) at (x, y)->set (y < i ? full : y < d ? soft : y >= behind ? music : back);
                if (last < 0) last = d;
                if (d > top || last > top) for (int y = juce::jmax (top, juce::jmin (d, last) - edge); y < juce::jmin (bottom, juce::jmax (d, last)); ++y) at (x, y)->set (line);
                last = d;
            }
        };
        hang (l.limiter, ink.cut, [] (const auto& m) { return m.limiter; }, [] (const auto& m) { return m.whole; },
              [] (const auto& m, int top, int bottom) { return bottom - juce::roundToInt ((float) (bottom - top) * 0.72f * juce::jlimit (0.0f, 1.0f, (m.out + 42.0f) / 42.0f)); });
        hang (l.clipper, ink.clipped, [] (const auto& m) { return m.clipper; }, [] (const auto&) { return 0.0f; }, [] (const auto&, int, int bottom) { return bottom; });
        if (riding)
        {
            const int top = px (l.raised.y), bottom = px (l.raised.y + l.raised.height);
            const auto soft = over (ink.raised, 0.34f), line = over (ink.raised, 1.0f);
            for (int x = 0; x < pw; ++x)
            {
                const auto& m = columns[(size_t) x];
                const int y0 = bottom - juce::roundToInt ((float) (bottom - top) * juce::jlimit (0.0f, 1.0f, m.raised / l.raised.deep));
                for (int y = top; y < bottom; ++y) at (x, y)->set (y >= y0 && y0 < bottom ? (y < y0 + edge ? line : soft) : back);
            }
        }
    }
    g.drawImage (picture, area);

    const float side = area.getRight();
    if (pointed.x >= 0.0f && pointed.x < w && pointed.y >= area.getY())
    {
        // the moment under the mouse, in the place of the title
        const auto& m = columns[(size_t) juce::jlimit (0, pw - 1, (int) (pointed.x * scale))];
        const auto f = font (13.0f, 600);
        g.setFont (f);
        float x = 0.0f;
        const auto say = [&] (juce::Colour c, const juce::String& t, float gap) { g.setColour (c); g.drawText (t, juce::Rectangle<float> (x, 0.0f, 260.0f, 18.0f), juce::Justification::centredLeft); x += widthOf (f, t) + gap; };
        say (ink.dim, number ((1.0f - pointed.x / w) * (float) processor.seconds) + " s ago", 16.0f);
        if (m.out <= -99.0f) say (ink.dim, "nothing", 0.0f);
        else
        {
            say (ink.cut, "Limiter " + number (-m.limiter) + " dB", 6.0f);
            if (m.limiter > 0.05f && ! banded) say (ink.dim, "(whole signal " + number (-m.whole) + ")", 16.0f); else x += 10.0f;
            if (clipping || m.clipper > 0.05f) say (ink.clipped, "Clipper " + number (-m.clipper) + " dB", 16.0f);
            if (riding) say (ink.raised, "Raised +" + number (m.raised) + " dB", 16.0f);
            say (ink.text, "Peak " + number (m.out) + " dBTP", 0.0f);
        }
        g.setColour (ink.text.withAlpha (0.7f));
        g.fillRect (pointed.x, area.getY(), 1.0f, (riding ? l.raised.y + l.raised.height : l.clipper.y + l.clipper.height) - area.getY());
    }
    else
    {
        // the title, and what the two tints of the limiter are
        g.setFont (font (13.0f, 600));
        g.setColour (ink.text);
        g.drawText ("Reduction", juce::Rectangle<float> (0.0f, 0.0f, 90.0f, 18.0f), juce::Justification::centredLeft);
        float x = 92.0f;
        for (const auto& [tint, words] : { std::pair<float, const char*> { 0.80f, "whole signal" }, { 0.42f, banded ? "one band at most" : "peaks only" } })
        {
            g.setColour (field.overlaidWith (ink.cut.withMultipliedAlpha (tint)));
            g.fillRoundedRectangle (x, 4.0f, 10.0f, 10.0f, 2.5f);
            g.setColour (ink.dim);
            g.setFont (font (12.5f, 500));
            g.drawText (words, juce::Rectangle<float> (x + 15.0f, 0.0f, 120.0f, 18.0f), juce::Justification::centredLeft);
            x += 15.0f + widthOf (font (12.5f, 500), words) + 18.0f;
        }
    }

    // seconds, and dB
    const int every = processor.seconds <= 10 ? 2 : processor.seconds <= 30 ? 5 : 10;
    const float foot = area.getBottom() - 14.0f;
    g.setFont (font (11.5f, 500));
    for (int s = every; s < processor.seconds; s += every)
    {
        const float at = std::round (side - w * (float) s / (float) processor.seconds);
        g.setColour (ink.line.withMultipliedAlpha (0.45f));
        g.fillRect (at, l.limiter.y, 1.0f, l.limiter.height);
        g.fillRect (at, l.clipper.y, 1.0f, l.clipper.height);
        g.setColour (ink.dim);
        g.drawText (number ((float) -s, 0) + " s", juce::Rectangle<float> (at - 24.0f, foot, 48.0f, 14.0f), juce::Justification::centred);
    }
    g.setColour (ink.dim);
    g.drawText ("now", juce::Rectangle<float> (side - 40.0f, foot, 40.0f, 14.0f), juce::Justification::centredRight);
    const float step = l.limiter.deep <= 3.0f ? 1.0f : l.limiter.deep <= 6.0f ? 2.0f : l.limiter.deep <= 12.0f ? 3.0f : 6.0f;
    const auto scaled = [&] (const Lane& lane)
    {
        for (float dB = 0.0f; dB < lane.deep - 0.2f * step; dB += step)
        {
            const float y = lane.y + lane.height * dB / lane.deep;
            g.setColour (ink.line.withMultipliedAlpha (0.55f));
            if (dB > 0.0f) g.fillRect (0.0f, std::round (y), w, 1.0f);
            g.setColour (ink.dim);
            g.drawText (number (-dB, 0), juce::Rectangle<float> (side + 20.0f, juce::jmax (lane.y - 1.0f, y - 7.0f), 24.0f, 14.0f), juce::Justification::centredLeft);
        }
    };
    scaled (l.limiter);
    if (clipping) scaled (l.clipper);

    // the deepest moments, named
    const auto name = [&] (const Lane& lane, auto deepAt, float least)
    {
        std::vector<bool> free ((size_t) pw, true);
        const int around = juce::roundToInt (64.0f * scale), margin = juce::roundToInt (20.0f * scale);
        const auto f = font (12.0f, 600);
        g.setFont (f);
        for (int n = 0; n < 6; ++n)
        {
            int best = -1; float most = least;
            for (int c = margin; c < pw - margin; ++c) if (free[(size_t) c] && deepAt (columns[(size_t) c]) > most) { most = deepAt (columns[(size_t) c]); best = c; }
            if (best < 0) return;
            for (int c = juce::jmax (0, best - around); c < juce::jmin (pw, best + around); ++c) free[(size_t) c] = false;
            const float y = juce::jmin (lane.y + lane.height * most / lane.deep + 1.0f, lane.y + lane.height - 16.0f);
            const auto text = number (-most);
            const float tw = widthOf (f, text) + 8.0f;
            const juce::Rectangle<float> box ((float) best / scale - tw * 0.5f, y, tw, 15.0f);
            g.setColour (field.withAlpha (0.72f));
            g.fillRoundedRectangle (box, 4.0f);
            g.setColour (ink.text);
            g.drawText (text, box, juce::Justification::centred);
        }
    };
    name (l.limiter, [] (const auto& m) { return m.limiter; }, juce::jmax (0.25f, 0.45f * deepLimiter));
    if (clipping) name (l.clipper, [] (const auto& m) { return m.clipper; }, juce::jmax (0.25f, 0.45f * deepClipper));

    // on the right: the meters to the scale of the lanes, and the figures
    const auto meter = [&] (const Lane& lane, juce::Colour colour, float now, float most)
    {
        g.setColour (field);
        g.fillRoundedRectangle (side + 6.0f, lane.y, 8.0f, lane.height, 3.0f);
        const float deep = lane.height * juce::jlimit (0.0f, 1.0f, now / lane.deep), mark = lane.y + lane.height * juce::jlimit (0.0f, 1.0f, most / lane.deep);
        g.setColour (colour);
        if (deep >= 1.0f) g.fillRoundedRectangle (side + 6.0f, lane.y, 8.0f, deep, juce::jmin (3.0f, deep * 0.5f));
        if (most > 0.05f) g.fillRect (side + 5.0f, juce::jmin (mark, lane.y + lane.height - 2.0f), 10.0f, 2.0f);
    };
    const float left = side + 52.0f, room = (float) getWidth() - left;
    const auto figures = [&] (const Lane& lane, const char* title, juce::Colour colour, float now, float most, float size)
    {
        g.setColour (colour);
        g.setFont (font (13.0f, 600));
        g.drawText (title, juce::Rectangle<float> (left, lane.y - 2.0f, room, 16.0f), juce::Justification::centredLeft);
        g.setColour (ink.text);
        g.setFont (font (size, 300));
        const auto text = number (-now);
        g.drawText (text, juce::Rectangle<float> (left - 1.0f, lane.y + 14.0f, room, size + 2.0f), juce::Justification::centredLeft);
        g.setFont (font (12.5f, 500));
        g.setColour (ink.dim);
        g.drawText ("dB", juce::Rectangle<float> (left + widthOf (font (size, 300), text) + 5.0f, lane.y + 14.0f, 24.0f, size * 1.12f), juce::Justification::bottomLeft);
        const auto top = "max " + number (-most);
        if (lane.height >= size + 34.0f) g.drawText (top, juce::Rectangle<float> (left, lane.y + 18.0f + size, room, 16.0f), juce::Justification::centredLeft);
        else g.drawText (top, juce::Rectangle<float> (left, lane.y - 2.0f, room, 16.0f), juce::Justification::centredRight);
    };
    meter (l.limiter, ink.cut, limiterNow, trace.mostLimiter);
    figures (l.limiter, "Limiter", ink.cut, limiterFigure, trace.mostLimiter, 34.0f);
    if (clipping)
    {
        meter (l.clipper, ink.clipped, clipperNow, trace.mostClipper);
        figures (l.clipper, "Clipper", ink.clipped, clipperFigure, trace.mostClipper, 24.0f);
    }
    else
    {
        g.setFont (font (13.0f, 600));
        g.setColour (ink.clipped.withMultipliedAlpha (0.6f));
        g.drawText ("Clipper", juce::Rectangle<float> (left, l.clipper.y, room, l.clipper.height), juce::Justification::centredLeft);
        g.setColour (ink.dim);
        g.drawText ("off", juce::Rectangle<float> (left, l.clipper.y, room, l.clipper.height), juce::Justification::centredRight);
    }
    if (riding)
    {
        g.setFont (font (13.0f, 600));
        g.setColour (ink.raised);
        g.drawText ("Raised", juce::Rectangle<float> (left, l.raised.y, room, l.raised.height), juce::Justification::centredLeft);
        g.setColour (ink.text);
        g.drawText ("+" + number (raisedNow) + " dB", juce::Rectangle<float> (left, l.raised.y, room, l.raised.height), juce::Justification::centredRight);
    }
}

//==============================================================================
LimiterEditor::LimiterEditor (LimiterProcessor& p)
    : AudioProcessorEditor (p), processor (p), relief (p), readings (p), peaks (p), reductions (p),
      listen ({ "Master", "Original", "Delta" }, { "The final result", "The input signal, without the gain or the limiter", "Only what the limiter removes" }, true),
      slots ({ "A", "B" }, { "The first set of settings", "The second set of settings, to compare. It starts as a copy of the first." }, true),
      style ({ "Transparent", "Selective" },
             { "Takes each peak down with a short pulse shaped to hide under the music, and moves the level as little as it can. Where the music hides too little, a smooth gain takes a part of the work: Attack and Release are its times.",
               "Only the bands that make a peak are lowered. The rest keeps its level, and the balance between the frequencies moves with the peaks." }),
      styleLink (*p.state.getParameter ("style"), [this] (float v) { showStyle (juce::roundToInt (v)); }),
      grain ({ "Off", "Vintage", "Modern" },
             { "No tape: the music goes to the limiter as it is.",
               "The music goes through a tape machine before the limiter. This one is in the manner of a tube recorder of the early sixties: it saturates early, softens the highs over 10 kHz and rounds the low end a little. Not transparent, by design. It changes the latency: do it while stopped.",
               "In the manner of a transistor recorder of the late seventies: nearly flat, and clean until it is recorded hot. It changes the latency: do it while stopped." }),
      grainLink (*p.state.getParameter ("grain"), [this] (float v) { grain.setIndex (juce::roundToInt (v)); showGrain(); }),
      phase ({ "Off", "Gentle", "Full" },
             { "Nothing is moved: what passes under the ceiling comes out as it came in, to the bit.",
               "Ahead of the clip and the limiter, a filter found for this piece moves some frequencies by a fraction of a millisecond, so that the peaks stand less high and the limiter has less to do. No level changes at any frequency. From 500 Hz up, no two frequencies move apart by more than 0.56 ms, the lowest average threshold of hearing in a published test (Liski et al., 2021). It changes the latency: do it while stopped.",
               "The same, with delays of up to a few milliseconds in the low end: the limiter has less still to do. These reach the published thresholds of hearing, so judge it by ear on sharp attacks." }),
      phaseLink (*p.state.getParameter ("phase"), [this] (float v) { phase.setIndex (juce::roundToInt (v)); showPhase(); }),
      release ({ "Steady", "Short", "Fitted" },
               { "Holds the gain for as long as the sound is held, so that it does not breathe with the beats of a chord (organ, strings, choir). The steadiest, and the least loud: on a dense passage it takes about 1 to 1.5 LU more.",
                 "After a short, isolated peak the gain comes back in a few milliseconds. A held note keeps its slow release.",
                 "After a short, isolated peak the reduction ends with the peak: the gain comes back the way it went down. A held note keeps its slow release." }),
      releaseLink (*p.state.getParameter ("return"), [this] (float v) { release.setIndex (juce::roundToInt (v)); })
{
    setLookAndFeel (&groundLook);
    addAndMakeVisible (relief);
    addAndMakeVisible (reductions);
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
    smoothness.slider.setTooltip ("How far what the limiter adds stays under what the ear can hear behind the music. 0%: just under it, the level moves the least. 100%: far under it, and the level moves more.");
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
    fine (attack, "attack", "attack", " ms", 0, 104, "Over how long the level comes down before a peak, in the part of the work the pulses leave to it. Short: the level moves less. Long: it moves more smoothly.");
    fine (letGo, "release", "release", " ms", 0, 104, "How fast the level comes back after a peak. Short: the level stays up, and moves more often. Long: it moves less often, and stays down longer.");
    fine (spared, "msbias", "", "", -1, 80, "In Mid/Side, protects the mid or the side: at 100% the bands leave it alone and the other part takes the reduction. Double-click: neutral.");

    fine (grainLevel, "grainlevel", "level", "", -1, 104, "How hot the tape is: how far over 320 nWb/m a peak at full scale is recorded. This makes most of the character. The figure on the right is where the peaks of this music really are.");
    grainLevel.slider.textFromValueFunction = [] (double v) { return juce::String (v > 0.05 ? "level +" : "level ") + number ((float) v, 1) + " dB"; };
    grainLevel.slider.updateText();
    flutter.setButtonText ("Flutter");
    flutter.setTooltip ("The speed of the tape drifts, as it did. It can be heard on held notes, the piano above all.");
    flutterLink = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (processor.state, "flutter", flutter);
    addChildComponent (flutter);
    grain.onChange = [this] { grainLink.setValueAsCompleteGesture ((float) grain.index()); };
    addChildComponent (grain);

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
    phase.onChange = [this] { phaseLink.setValueAsCompleteGesture ((float) phase.index()); };
    addChildComponent (phase);
    learnButton.setTooltip ("Press it, play the loudest passages or the whole piece, press it again: the filters are found for this music and saved with the session. Set the gain and the ceiling first.");
    learnButton.onClick = [this]
    {
        if (processor.learner.state() == PhaseLearner::listening) processor.learner.finish();
        else processor.learner.start();
        showPhase();
    };
    addChildComponent (learnButton);
    for (auto* l : { &grainStatus, &phaseStatus })
    {
        l->setFont (font (13.5f, 400));
        l->setBorderSize ({ 0, 0, 0, 0 });
        l->setMinimumHorizontalScale (0.8f);
        l->setInterceptsMouseClicks (false, false);
        addChildComponent (l);
    }
    grainLink.sendInitialUpdate();
    phaseLink.sendInitialUpdate();
    styleLink.sendInitialUpdate();

    sendLookAndFeelChange();   // the sliders made their figures before they had this look
    setResizable (true, true);
    // As it was left. The first time, as tall as it reads best, if the screen has the room.
    int high = kUsual;
    if (auto* screen = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()) high = juce::jlimit (kLeast, kUsual, screen->userArea.getHeight() - 140);
    const auto wanted = processor.windowSize.isOrigin() ? juce::Point<int> (1080, high) : processor.windowSize;
    const int base = juce::jlimit (kLeast, 1300, wanted.y), whole = base + (processor.advanced ? kAdvanced : 0), fits = processor.advanced ? roomFor (whole) : whole;
    given = whole - fits;
    setSize (juce::jlimit (980, 2000, wanted.x), fits);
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

int LimiterEditor::roomFor (int height) const
{
    auto* screen = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
    return screen == nullptr ? height : juce::jmin (height, juce::jmax (kLeast + kAdvanced, screen->userArea.getHeight() - 70));   // the window of the host around it
}

/** The window grows by the height of the panel, so that the landscape keeps its size, as far as the screen allows. */
void LimiterEditor::showAdvanced (bool on)
{
    const bool change = on != processor.advanced;
    processor.advanced = on;
    const int extra = on ? kAdvanced : 0;
    advancedButton.setButtonText (on ? "Close" : "Advanced");
    for (auto* c : std::initializer_list<juce::Component*> { &lift[0].slider, &lift[1].slider, &lift[2].slider, &lift[3].slider, &clip.slider, &softness.slider,
                                                             &spared.slider, &attack.slider, &letGo.slider, &midSide, &releaseName, &release, &grain, &grainLevel.slider, &flutter, &grainStatus, &phase, &learnButton, &phaseStatus }) c->setVisible (on);
    showStyle (style.index());
    int height = getHeight();
    if (change && on) { const int whole = height + kAdvanced; height = roomFor (whole); given = whole - height; }
    else if (change) { height += given - kAdvanced; given = 0; }
    setResizeLimits (980, kLeast + extra, 2000, 1300 + extra);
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
    readings.refresh();
    reductions.refresh();
    if (slots.index() != processor.slot) slots.setIndex (processor.slot);

    // What has no effect just now is dimmed.
    const auto value = [this] (const char* id) { return processor.state.getRawParameterValue (id)->load(); };
    const bool raising = value ("lift") > 0.5f;
    if (raise.slider.isEnabled() != raising) { raise.slider.setEnabled (raising); raise.repaint(); }
    for (auto& l : lift) l.slider.setEnabled (raising);
    softness.slider.setEnabled (value ("clip") > 0.0f && value ("style") > 0.5f);
    spared.slider.setEnabled (value ("midside") > 0.5f && value ("style") > 0.5f);
    onTape = juce::jmax (juce::Decibels::gainToDecibels (processor.tape.takePeak(), -100.0f), onTape - 0.1f);   // three decibels a second
    if (processor.advanced) { showGrain(); showPhase(); }
}

/** How hot the tape really is with this music. */
void LimiterEditor::showGrain()
{
    const bool on = grain.index() > 0;
    grainLevel.slider.setEnabled (on);
    flutter.setEnabled (on);
    grainStatus.setText (! on ? juce::String ("A tape machine ahead of the limiter.")
                         : onTape < -40.0f ? juce::String ("The peaks on the tape are shown here.")
                         : "peaks on the tape " + juce::String (onTape > 0.05f ? "+" : "") + number (onTape, 1) + " dB", juce::dontSendNotification);
    grainStatus.setColour (juce::Label::textColourId, ground().dim);
}

/** Where the phase filter stands: to be learned, being learned, or what it does for this piece. */
void LimiterEditor::showPhase()
{
    const int strength = phase.index(), state = processor.learner.state();
    juce::String text, action = "Learn";
    if (state == PhaseLearner::listening)
    {
        const float heard = processor.learner.heard();
        text = heard > 0.0f ? "Listening: " + juce::String (heard, 1) + " s near the ceiling so far. Stop when the loudest has played." : juce::String ("Listening: play the loudest passages, or the whole piece.");
        action = "Stop";
    }
    else if (state == PhaseLearner::working) text = "Looking for the filters... " + juce::String (juce::roundToInt (100.0f * processor.learner.progress())) + "%";
    else if (strength == 0) text = processor.phaseKnown (1) ? "Off. The filters of this piece are kept." : "Rebuilds the peaks ahead of the limiter, without changing any level.";
    else if (! processor.phaseKnown (strength)) text = "To be found for this piece: press Learn and play its loudest passages.";
    else if (const auto found = processor.phaseFound (strength); found.shape.flat()) text = "Nothing to gain on this piece: it is left as it is.";
    else text = "The peaks press " + juce::String (juce::roundToInt (100.0 * (1.0 - found.pressing))) + "% less on the ceiling.";
    phaseStatus.setText (text, juce::dontSendNotification);
    phaseStatus.setColour (juce::Label::textColourId, ground().dim);
    learnButton.setButtonText (action);
    learnButton.setEnabled (state != PhaseLearner::working);
}

/** Each style has its own settings, in the first row and in the panel. */
void LimiterEditor::showStyle (int index)
{
    style.setIndex (index);
    const bool bands = index == 1;
    smoothness.setVisible (! bands);
    selectivity.setVisible (bands);
    for (auto* c : std::initializer_list<juce::Component*> { &releaseName, &release, &midSide, &spared.slider }) c->setVisible (bands && processor.advanced);
    for (auto* c : { &attack.slider, &letGo.slider }) c->setVisible (! bands && processor.advanced);
    repaint();
}

void LimiterEditor::paint (juce::Graphics& g)
{
    g.fillAll (groundColour());
    if (! processor.advanced) return;
    g.setColour (ground().field);
    for (const auto& c : { grainCard, phaseCard }) g.fillRoundedRectangle (c.toFloat(), 10.0f);
    g.setColour (ground().text);
    g.setFont (font (14.5f, 600));
    g.drawText ("Grain", grainCard.withTrimmedLeft (kCardPad), juce::Justification::centredLeft);
    g.drawText ("Phase", phaseCard.withTrimmedLeft (kCardPad), juce::Justification::centredLeft);
    drawCard (g, cards[0], "1", "Raise quiet passages");
    drawCard (g, cards[1], "2", "Clip short peaks");
    drawCard (g, cards[2], "3", "Limiter");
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
    processor.windowSize = { getWidth(), getHeight() - (processor.advanced ? kAdvanced - given : 0) };
    const auto middle = [] (juce::Rectangle<int> a, int height) { return a.withSizeKeepingCentre (a.getWidth(), height); };

    if (processor.advanced)
    {
        auto panel = r.removeFromBottom (kAdvanced).reduced (side, 0).withTrimmedBottom (18);
        const int gap = 12, width = panel.getWidth() - 2 * gap;
        grainCard = panel.removeFromTop (42);
        panel.removeFromTop (gap);
        phaseCard = panel.removeFromTop (42);
        panel.removeFromTop (gap);
        {
            auto p = grainCard.reduced (kCardPad, 8).withTrimmedLeft (62);
            grain.setBounds (p.removeFromLeft (226));
            p.removeFromLeft (16);
            grainStatus.setBounds (p.removeFromRight (228));
            p.removeFromRight (16);
            flutter.setBounds (p.removeFromRight (92));
            p.removeFromRight (16);
            grainLevel.slider.setBounds (p);
        }
        {
            auto p = phaseCard.reduced (kCardPad, 8).withTrimmedLeft (62);
            phase.setBounds (p.removeFromLeft (226));
            p.removeFromLeft (16);
            learnButton.setBounds (p.removeFromRight (84));
            p.removeFromRight (12);
            phaseStatus.setBounds (p);
        }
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
        {
            auto d = c;
            attack.slider.setBounds (row (d));
            letGo.slider.setBounds (row (d));
        }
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
    r.removeFromBottom (18);
    reductions.setBounds (r.removeFromBottom (juce::jlimit (196, 420, juce::roundToInt ((float) (getHeight() - (processor.advanced ? kAdvanced : 0)) * 0.31f))).reduced (side, 0));
    r.removeFromBottom (4);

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
