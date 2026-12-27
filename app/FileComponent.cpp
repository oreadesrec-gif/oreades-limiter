#include "FileComponent.h"

namespace app
{
using namespace ui;
namespace offline = limiter::offline;

namespace
{
constexpr float kCutRange = 6.0f;   // dB of reduction down the lane under the waveform

offline::fs::path toPath (const juce::File& f)
{
   #ifdef _WIN32
    return offline::fs::path (f.getFullPathName().toWideCharPointer());
   #else
    return offline::fs::path (f.getFullPathName().toStdString());
   #endif
}

juce::File toFile (const offline::fs::path& p)
{
   #ifdef _WIN32
    return juce::File (juce::String (p.wstring().c_str()));
   #else
    return juce::File (juce::String::fromUTF8 (p.string().c_str()));
   #endif
}

juce::String dbText (double v, int decimals = 1) { return v <= -99.0 ? utf8 ("\xe2\x80\x93") : number ((float) v, decimals); }
juce::String reduction (float dB) { return dB < 0.005f ? utf8 ("\xe2\x80\x93") : number (dB) + " dB"; }
juce::String hz (float f) { return f < 1000.0f ? juce::String (juce::roundToInt (f / 10.0f) * 10) + " Hz" : number (f / 1000.0f) + " kHz"; }
juce::String duration (double seconds) { return seconds < 1.0 ? juce::String (juce::roundToInt (seconds * 1000.0)) + " ms" : number ((float) seconds) + " s"; }
}

//==============================================================================
void WaveView::setFile (const Analysis* a)
{
    file = a;
    filePeak = 1.0e-6f;
    if (file != nullptr)
        for (size_t i = 0; i < file->high.size(); ++i) filePeak = juce::jmax (filePeak, file->high[i], -file->low[i]);
    selected = false;
    showAll();
}

void WaveView::setResult (const Result* r) { result = r; stale = true; repaint(); }

void WaveView::setLevels (double gainDb, double ceilingDb)
{
    gain = std::pow (10.0, gainDb / 20.0);
    ceiling = std::pow (10.0, ceilingDb / 20.0);
    repaint();
}

void WaveView::setRide (const limiter::offline::Ride& r)
{
    ride = r;
    stale = true;
    riddenPeak = 0.0f;   // so that a peak raised with its passage still fits
    if (file != nullptr && ! ride.gain.empty())
        for (size_t i = 0; i < file->high.size(); ++i)
            riddenPeak = juce::jmax (riddenPeak, juce::jmax (file->high[i], -file->low[i]) * ride.at ((uint64_t) i * (uint64_t) file->bucket));
    repaint();
}

void WaveView::setView (double newFrom, double newSpan)
{
    span = juce::jlimit (0.005, total(), newSpan);
    from = juce::jlimit (0.0, total() - span, newFrom);
    stale = true;
    repaint();
}

void WaveView::showAll() { setView (0.0, total()); }

void WaveView::showEvent (const Event& e)
{
    selected = true;
    selectedFrom = e.start;
    selectedLength = e.length;
    const double wanted = juce::jlimit (0.25, total(), juce::jmax (0.5, e.length * 6.0));
    setView (e.start + 0.5 * e.length - 0.5 * wanted, wanted);
}

void WaveView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (file == nullptr || getWidth() <= 0) return;
    const double at = from + span * e.position.x / (double) getWidth();
    const double newSpan = span * std::pow (1.6, (double) -wheel.deltaY * 3.0);
    const double clamped = juce::jlimit (0.005, total(), newSpan);
    setView (at - (at - from) * clamped / span - (double) wheel.deltaX * span * 0.5, clamped);
}

void WaveView::mouseDown (const juce::MouseEvent& e)
{
    dragFrom = from;
    drawing = file != nullptr && e.mods.isShiftDown();
    if (drawing) { selected = true; selectedFrom = timeAt (e.position.x); selectedLength = 0.0; repaint(); }
}

void WaveView::mouseUp (const juce::MouseEvent& e)
{
    if (file == nullptr) return;
    if (drawing)
    {
        drawing = false;
        if (selectedLength < 0.05) selected = false;
        repaint();
        if (onSelect) onSelect();
    }
    else if (! e.mouseWasDraggedSinceMouseDown() && e.getNumberOfClicks() == 1 && onPlace) onPlace (timeAt (e.position.x));
}

void WaveView::setPlace (double seconds)
{
    if (std::abs (seconds - playedAt) < 1.0e-9) return;
    playedAt = seconds;
    repaint();
}

void WaveView::mouseDrag (const juce::MouseEvent& e)
{
    if (file == nullptr || getWidth() <= 0) return;
    if (drawing)
    {
        const double a = timeAt ((float) e.getMouseDownX()), b = timeAt (e.position.x);
        selectedFrom = juce::jmin (a, b);
        selectedLength = std::abs (b - a);
        repaint();
        return;
    }
    setView (dragFrom - span * e.getDistanceFromDragStartX() / (double) getWidth(), span);
}

/** Lowest and highest value of everything that falls on each pixel. */
void WaveView::gather()
{
    stale = false;
    const auto w = (size_t) juce::jmax (0, getWidth());
    for (auto* v : { &fileLow, &fileHigh, &masterLow, &masterHigh, &clipTop, &bandTop, &wideTop, &rideDb }) v->assign (w, 0.0f);
    if (file == nullptr || w == 0 || file->rate <= 0.0) return;

    const auto fill = [&] (const std::vector<float>& low, const std::vector<float>& high, double seconds, std::vector<float>& outLow, std::vector<float>& outHigh)
    {
        for (size_t x = 0; x < w; ++x)
        {
            const auto first = (size_t) juce::jmax (0.0, (from + span * (double) x / (double) w) / seconds);
            const auto last = juce::jmin (high.size(), juce::jmax (first + 1, (size_t) ((from + span * (double) (x + 1) / (double) w) / seconds)));
            float lo = 0.0f, hi = 0.0f;
            for (size_t i = first; i < last; ++i) { lo = juce::jmin (lo, low[i]); hi = juce::jmax (hi, high[i]); }
            outLow[x] = lo; outHigh[x] = hi;
        }
    };
    fill (file->low, file->high, file->bucket / file->rate, fileLow, fileHigh);
    if (! ride.gain.empty())   // the file as it enters the limiter: with its gain ride
        for (size_t x = 0; x < w; ++x)
        {
            const float g = ride.at ((uint64_t) juce::jmax (0.0, (from + span * ((double) x + 0.5) / (double) w) * file->rate));
            fileLow[x] *= g; fileHigh[x] *= g;
            rideDb[x] = 20.0f * std::log10 (juce::jmax (1.0e-4f, g));
        }
    if (result == nullptr) return;
    fill (result->low, result->high, result->bucket / file->rate, masterLow, masterHigh);
    std::vector<float> unused (w);
    const double stepSeconds = result->step / file->rate;
    fill (result->clipCurve, result->clipCurve, stepSeconds, unused, clipTop);
    fill (result->bandCurve, result->bandCurve, stepSeconds, unused, bandTop);
    fill (result->wideCurve, result->wideCurve, stepSeconds, unused, wideTop);
}

float WaveView::rideHeight() const { return ride.gain.empty() ? 0.0f : 58.0f; }
float WaveView::laneTop() const { return (float) getHeight() - kAxis - kLane; }
float WaveView::horizon() const { return 0.5f * (rideHeight() + laneTop()); }

/** The file as a range of mountains on a lake: what is above zero, and its
    reflection below. The master stands in front of the file it comes from. */
void WaveView::paint (juce::Graphics& g)
{
    const auto& [text, dim, line, field, bg, music, cut, wide, clipped, raised] = sky();
    if (file == nullptr)
    {
        g.setColour (text);
        g.setFont (font (22.0f, 400));
        g.drawText ("Drop a WAV file here, or press Open", getLocalBounds().withHeight (juce::roundToInt (horizon()) - 10), juce::Justification::centred);
        return;
    }
    if (stale) gather();

    const int w = getWidth();
    const float rideLane = rideHeight(), below = laneTop(), centre = horizon(), half = 0.5f * (below - rideLane), bottom = below + kLane;
    const float top = 1.06f * juce::jmax (1.0f, juce::jmax (filePeak, riddenPeak) * (float) gain);   // amplitude at the top edge
    const auto yFor = [&] (float v) { return centre - v / top * half; };
    const auto g1 = (float) gain, level = (float) ceiling;

    // the light on the slopes: the summits have it last
    using C = juce::Colour;
    const bool morning = isMorning();
    const auto summit = morning ? C (0xff7b9da4) : C (0xff2c304c), slope = morning ? C (0xff4d7480) : C (0xff20263f), foot = morning ? C (0xff244a58) : C (0xff161c30);
    const auto water = [&] (float strength) { juce::ColourGradient c (foot.withAlpha (0.75f * strength), 0.0f, centre, slope.withAlpha (0.55f * strength), 0.0f, below, false); return c; };
    const auto rock = [&] (float strength)
    {
        juce::ColourGradient c (summit.withAlpha (strength), 0.0f, rideLane, foot.withAlpha (strength), 0.0f, centre, false);
        c.addColour (0.55, slope.withAlpha (strength));
        return c;
    };
    const auto range = [&] (const std::vector<float>& low, const std::vector<float>& high, float times, float strength)
    {
        juce::RectangleList<float> up, down, crest;
        for (int x = 0; x < w; ++x)
        {
            const float hi = juce::jmax (0.0f, high[(size_t) x]) * times, lo = juce::jmin (0.0f, low[(size_t) x]) * times;
            up.addWithoutMerging ({ (float) x, yFor (hi), 1.0f, juce::jmax (0.5f, centre - yFor (hi)) });
            down.addWithoutMerging ({ (float) x, centre, 1.0f, juce::jmax (0.5f, yFor (lo) - centre) });
            // the edge that has the light: down to the lower of its neighbours
            const float next = times * juce::jmax (0.0f, juce::jmin (high[(size_t) juce::jmax (0, x - 1)], high[(size_t) juce::jmin (w - 1, x + 1)]));
            crest.addWithoutMerging ({ (float) x, yFor (hi), 1.0f, juce::jlimit (1.2f, 14.0f, yFor (next) - yFor (hi)) });
        }
        g.setGradientFill (rock (strength));
        g.fillRectList (up);
        g.setGradientFill (water (strength));
        g.fillRectList (down);
        g.setColour ((morning ? C (0xffffffff) : C (0xffffe0cc)).withAlpha ((morning ? 0.35f : 0.45f) * strength));
        g.fillRectList (crest);
    };
    range (fileLow, fileHigh, g1, result != nullptr ? 0.42f : 1.0f);
    if (result != nullptr) range (masterLow, masterHigh, 1.0f, 1.0f);

    // what stands over the ceiling
    juce::RectangleList<float> over, under;
    for (int x = 0; x < w; ++x)
    {
        const float lo = fileLow[(size_t) x] * g1, hi = fileHigh[(size_t) x] * g1;
        if (hi > level) over.addWithoutMerging ({ (float) x, yFor (hi), 1.0f, yFor (level) - yFor (hi) });
        if (lo < -level) under.addWithoutMerging ({ (float) x, yFor (-level), 1.0f, yFor (lo) - yFor (-level) });
    }
    g.setColour (cut);
    g.fillRectList (over);
    g.setColour (ground().cut.withAlpha (0.7f));
    g.fillRectList (under);
    g.setColour (text.withAlpha (0.55f));
    g.fillRect (0.0f, yFor (level) - 0.5f, (float) w, 1.0f);
    g.setColour (ground().text.withAlpha (0.28f));
    g.fillRect (0.0f, yFor (-level) - 0.5f, (float) w, 1.0f);
    {
        const auto t = number ((float) (20.0 * std::log10 (ceiling))) + " dBTP";
        const auto f = font (12.0f, 600);
        const auto pill = juce::Rectangle<float> (widthOf (f, t) + 18.0f, 22.0f).withRightX ((float) w).withY (juce::jmax (rideLane, yFor (level) - 11.0f));
        g.setColour (text);
        g.fillRoundedRectangle (pill, 11.0f);
        g.setColour (morning ? C (0xfff3efe6) : C (0xff1a2236));
        g.setFont (f);
        g.drawText (t, pill, juce::Justification::centred);
    }

    // the slow gain, in the sky: up is louder
    if (rideLane > 0.0f)
    {
        float most = 6.0f; bool lowers = false;
        for (float v : ride.gain) { const float d = 20.0f * std::log10 (juce::jmax (1.0e-4f, v)); most = juce::jmax (most, std::abs (d)); lowers |= d < -0.05f; }
        const float zero = lowers ? 0.5f * rideLane : rideLane - 6.0f, scale = (zero - 8.0f) / most;
        juce::Path curve;
        for (int x = 0; x < w; ++x)
        {
            const float y = zero - rideDb[(size_t) x] * scale;
            if (x == 0) curve.startNewSubPath (0.0f, y); else curve.lineTo ((float) x, y);
        }
        auto body = curve;
        body.lineTo ((float) w, zero);
        body.lineTo (0.0f, zero);
        body.closeSubPath();
        g.setColour (raised.withAlpha (0.25f));
        g.fillPath (body);
        g.setColour (line);
        g.fillRect (0.0f, zero, (float) w, 1.0f);
        g.setColour (raised);
        g.strokePath (curve, juce::PathStrokeType (1.8f));
        g.setFont (font (12.0f, 600));
        g.drawText ("Gain ride", juce::Rectangle<float> (0.0f, 2.0f, 90.0f, 15.0f), juce::Justification::centredLeft);
        g.drawText ("+" + juce::String (most, 1) + " dB", juce::Rectangle<float> ((float) w - 70.0f, 2.0f, 70.0f, 15.0f), juce::Justification::centredRight);
    }

    // what each stage took, hanging from the top of its lane
    const auto& earth = ground();
    g.setColour (earth.line);
    g.fillRect (0.0f, below, (float) w, 1.0f);
    if (result != nullptr)
    {
        const auto bar = [&] (const std::vector<float>& values, juce::Colour c)
        {
            juce::RectangleList<float> all;
            for (int x = 0; x < w; ++x)
                if (values[(size_t) x] > 0.005f) all.addWithoutMerging ({ (float) x, below, 1.0f, juce::jmax (1.0f, (kLane - 18.0f) * juce::jmin (values[(size_t) x], kCutRange) / kCutRange) });
            g.setColour (c);
            g.fillRectList (all);
        };
        bar (bandTop, earth.cut);
        bar (wideTop, earth.wide);
        bar (clipTop, earth.clipped);
    }
    g.setFont (font (12.0f, 500));
    auto legend = juce::Rectangle<float> (0.0f, below + kLane - 17.0f, 400.0f, 15.0f);
    g.setColour (earth.cut);       g.drawText ("Targeted bands", legend.removeFromLeft (106.0f), juce::Justification::centredLeft);
    g.setColour (earth.wide);      g.drawText ("Wideband", legend.removeFromLeft (76.0f), juce::Justification::centredLeft);
    g.setColour (earth.clipped);   g.drawText ("Clip", legend.removeFromLeft (50.0f), juce::Justification::centredLeft);
    g.setColour (earth.dim);
    g.drawText (number (-kCutRange, 0) + " dB", juce::Rectangle<float> ((float) w - 70.0f, below + kLane - 17.0f, 70.0f, 15.0f), juce::Justification::centredRight);

    if (selected)
    {
        const float x0 = (float) ((selectedFrom - from) / span * w), x1 = (float) ((selectedFrom + selectedLength - from) / span * w);
        g.setColour (juce::Colours::white.withAlpha (morning ? 0.30f : 0.13f));
        g.fillRect (x0 - 2.0f, 0.0f, juce::jmax (4.0f, x1 - x0 + 4.0f), bottom);
    }

    if (playedAt >= from && playedAt <= from + span)
    {
        const float x = (float) ((playedAt - from) / span * w) - 0.75f;
        g.setColour (text);
        g.fillRect (x, 0.0f, 1.5f, centre);
        g.setColour (earth.text);
        g.fillRect (x, centre, 1.5f, bottom - centre);
    }

    // time
    static const double steps[] { 0.001, 0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1, 2, 5, 10, 20, 30, 60, 120, 300, 600, 1200 };
    double tick = steps[std::size (steps) - 1];
    for (double s : steps) if (span / s <= 10.0) { tick = s; break; }
    g.setFont (font (12.0f, 500));
    for (double t = std::ceil (from / tick) * tick; t < from + span; t += tick)
    {
        const float x = (float) ((t - from) / span * w);
        g.setColour (earth.line);
        g.fillRect (x, bottom, 1.0f, 5.0f);
        const int minutes = (int) (t / 60.0);
        const double seconds = t - 60.0 * minutes;
        g.setColour (earth.dim);
        g.drawText (juce::String (minutes) + ":" + (tick < 1.0 ? juce::String (seconds, tick < 0.01 ? 3 : 2).paddedLeft ('0', tick < 0.01 ? 6 : 5) : juce::String ((int) std::lround (seconds)).paddedLeft ('0', 2)),
                    juce::Rectangle<float> (x + 4.0f, bottom + 3.0f, 80.0f, 14.0f), juce::Justification::centredLeft);
    }
}

//==============================================================================
EventList::EventList()
{
    auto& h = table.getHeader();
    const int flags = juce::TableHeaderComponent::visible | juce::TableHeaderComponent::sortable;
    h.addColumn ("Time", 1, 72, 30, -1, flags);
    h.addColumn ("Length", 2, 56, 30, -1, flags);
    h.addColumn ("Over", 3, 46, 30, -1, flags);
    h.addColumn ("Clip", 4, 42, 30, -1, flags);
    h.addColumn ("Bands", 5, 52, 30, -1, flags);
    h.addColumn ("At", 6, 68, 30, -1, flags);
    h.addColumn ("Wide", 7, 46, 30, -1, flags);
    h.setSortColumnId (1, true);
    table.setHeaderHeight (28);
    table.setRowHeight (24);
    table.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    table.setColour (juce::ListBox::outlineColourId, juce::Colours::transparentBlack);
    addAndMakeVisible (table);
}

void EventList::setEvents (const std::vector<Event>& all, bool midSide)
{
    events = all;
    split = midSide;
    sort();
    table.deselectAllRows();
    table.updateContent();
    table.repaint();
}

void EventList::choose (int row)
{
    table.selectRow (row);
    selectedRowsChanged (row);
}

void EventList::sort()
{
    order.resize (events.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = (int) i;
    const auto key = [this] (const Event& e) -> double
    {
        switch (sortColumn)
        {
            case 2: return e.length;
            case 3: return e.over;
            case 4: return e.clip;
            case 5: return e.bands;
            case 6: return e.bandHz;
            case 7: return e.wide;
            default: return e.start;
        }
    };
    std::stable_sort (order.begin(), order.end(), [&] (int a, int b)
    {
        const double x = key (events[(size_t) a]), y = key (events[(size_t) b]);
        return sortForwards ? x < y : x > y;
    });
}

void EventList::sortOrderChanged (int column, bool forwards)
{
    sortColumn = column;
    sortForwards = forwards;
    sort();
    table.updateContent();
    table.repaint();
}

void EventList::selectedRowsChanged (int row)
{
    if (row >= 0 && row < (int) order.size() && onChoose) onChoose (events[(size_t) order[(size_t) row]]);
}

void EventList::paintRowBackground (juce::Graphics& g, int, int, int, bool rowIsSelected)
{
    if (rowIsSelected) g.fillAll (ground().line);
}

void EventList::paintCell (juce::Graphics& g, int row, int column, int width, int height, bool)
{
    if (row < 0 || row >= (int) order.size()) return;
    const auto& e = events[(size_t) order[(size_t) row]];
    juce::String text;
    switch (column)
    {
        case 1: text = juce::String (offline::timecode (e.start)); break;
        case 2: text = duration (e.length); break;
        case 3: text = "+" + juce::String (e.over, 1); break;
        case 4: text = reduction (e.clip).upToFirstOccurrenceOf (" ", false, false); break;
        case 5: text = reduction (e.bands).upToFirstOccurrenceOf (" ", false, false); break;
        case 6: text = e.bands < 0.005f ? juce::String() : hz (e.bandHz) + (split ? (e.side ? " S" : " M") : ""); break;
        case 7: text = reduction (e.wide).upToFirstOccurrenceOf (" ", false, false); break;
        default: break;
    }
    const auto& ink = ground();
    g.setColour (column == 1 ? ink.text : column == 4 ? ink.clipped : column == 5 || column == 6 ? ink.cut : column == 7 ? ink.wide : ink.dim);
    g.setFont (font (13.0f, column == 1 ? 500 : 400));
    g.drawText (text, 6, 0, width - 8, height, juce::Justification::centredLeft);
}

//==============================================================================
namespace
{
// Where the figures of the track list start, from the right.
constexpr int kColumns[] { 262, 198, 134, 68 }, kColumn = 60;
const char* const kColumnNames[] { "LUFS in", "LUFS out", "True peak", "Range" };
}

TrackList::TrackList (const std::vector<Item>& all) : items (all)
{
    list.setRowHeight (kRow);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    list.setColour (juce::ListBox::outlineColourId, juce::Colours::transparentBlack);
    addAndMakeVisible (list);
}

void TrackList::paint (juce::Graphics& g)
{
    g.setColour (ground().dim);
    g.setFont (font (12.5f, 500));
    g.drawText ("Track", 6, 0, 200, kHead, juce::Justification::centredLeft);
    for (int c = 0; c < 4; ++c) g.drawText (kColumnNames[c], getWidth() - kColumns[c], 0, kColumn, kHead, juce::Justification::centredRight);
}

void TrackList::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool rowIsSelected)
{
    if (row < 0 || row >= (int) items.size()) return;
    const auto& it = items[(size_t) row];
    if (rowIsSelected) g.fillAll (ground().line);
    g.setColour (ground().text);
    g.setFont (font (13.0f, 500));
    g.drawText (juce::String (row + 1) + "   " + it.file.getFileNameWithoutExtension(), 6, 0, width - kColumns[0] - 6, height, juce::Justification::centredLeft);
    const juce::String none = utf8 ("\xe2\x80\x93");
    const juce::String values[] { it.analysis != nullptr ? dbText (it.analysis->integrated) : none,
                                  it.result != nullptr ? dbText (it.result->lufsOut) : none,
                                  it.result != nullptr ? dbText (it.result->peakOut) : none,
                                  it.result != nullptr ? dbText (it.result->rangeOut) : it.analysis != nullptr ? dbText (it.analysis->range) : none };
    for (int c = 0; c < 4; ++c)
    {
        g.setColour (c == 1 ? ground().text : ground().dim);
        g.setFont (font (13.0f, c == 1 ? 500 : 400));
        g.drawText (values[c], width - kColumns[c], 0, kColumn, height, juce::Justification::centredRight);
    }
}

//==============================================================================
FileComponent::FileComponent (bool withAudio) : audioWanted (withAudio)
{
    setLookAndFeel (&groundLook);
    for (auto* c : std::initializer_list<juce::Component*> { &openButton, &projectButton, &audioButton, &light, &fileLabel, &estimate }) c->setLookAndFeel (&skyLook);
    setWantsKeyboardFocus (true);
    light.onClick = [this] { setMorning (! isMorning()); };
    addAndMakeVisible (light);
    addAndMakeVisible (wave);
    addAndMakeVisible (list);
    addChildComponent (trackList);
    trackList.onChoose = [this] (int row) { chooseTrack (row); };
    list.onChoose = [this] (const Event& e)   // the waveform goes there, and so does the playback
    {
        wave.showEvent (e);
        updateLoop();
        player.seek (juce::jmax (0.0, e.start - 0.5));
    };
    wave.onPlace = [this] (double t) { player.seek (t); };
    wave.onSelect = [this]
    {
        loop.setToggleState (wave.selectionLength() > 0.0, juce::dontSendNotification);
        updateLoop();
        if (wave.selectionLength() > 0.0) player.seek (wave.selectionFrom());
    };

    const char* tips[] { "Gain applied before the limiter, the same for every file.",
                         "Clips the top of short peaks before the limiter, by this depth at most and never below the ceiling. A peak that lasts (a held low note, a voice) is left to the limiter: clipping it would chop whatever sits on it. At 0 dB nothing is clipped.",
                         "The true peak the master never passes. Drawn as a line on the waveform and on its reflection: what stands over it is what the limiter will work on.",
                         "0%: a wideband limiter. 100%: the bands that make a peak take all the reduction they can, 6 dB at most each." };
    const double ranges[][4] { { -12.0, 18.0, 0.1, 0.0 }, { 0.0, 6.0, 0.1, 0.0 }, { -6.0, 0.0, 0.1, -1.0 }, { 0.0, 100.0, 1.0, 60.0 } };
    const auto turn = [this] (Fader& f, const char* tip, const double (&range_)[4], int decimals)
    {
        f.slider.setRange (range_[0], range_[1], range_[2]);
        f.slider.setDoubleClickReturnValue (true, range_[3]);
        f.showFigure (decimals);
        f.slider.setValue (range_[3], juce::dontSendNotification);
        f.slider.updateText();
        f.slider.setTooltip (tip);
        f.slider.onValueChange = [this] { settingsChanged(); };
        addAndMakeVisible (f);
    };
    for (size_t i = 0; i < knobs.size(); ++i) turn (knobs[i], tips[i], ranges[i], i == 3 ? 0 : 1);
    const double wanted[4] { -30.0, -8.0, 0.5, -16.0 };
    turn (target, "The integrated loudness wanted, all the files taken together. The one gain that gives it is found by rendering and measuring; the levels between the tracks stay as they are.", wanted, 1);
    gainBy.onChange = [this] { settingsChanged(); };
    addAndMakeVisible (gainBy);

    const auto fine = [this] (juce::Slider& s, double low, double high, double value, int textWidth, const char* tip, std::function<juce::String (double)> shownAs)
    {
        s.setSliderStyle (juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::TextBoxRight, false, textWidth, 20);
        s.setRange (low, high, 1.0);
        s.setDoubleClickReturnValue (true, value);
        s.textFromValueFunction = std::move (shownAs);
        s.valueFromTextFunction = [] (const juce::String& t) { return (t.containsIgnoreCase ("mid") ? -1.0 : 1.0) * std::abs (t.retainCharacters ("0123456789.-").getDoubleValue()); };
        s.setValue (value, juce::dontSendNotification);
        s.updateText();
        s.setTooltip (tip);
        s.onValueChange = [this] { settingsChanged(); };
        addAndMakeVisible (s);
    };
    fine (softness, 0.0, 100.0, 0.0, 90, "0%: hard clip. Higher, the corner becomes a curve that starts under the clip level, with fewer high harmonics. The peak ends at the same height.",
          [] (double v) { return "softness " + juce::String (juce::roundToInt (v)) + "%"; });
    fine (spared, -100.0, 100.0, 0.0, 80, "In Mid/Side, protects the mid or the side: at 100% the bands leave it alone and the other part takes the reduction. Double-click: neutral.",
          [] (double v) { return std::abs (v) < 0.5 ? juce::String ("Neutral") : juce::String (v > 0.0 ? "Side " : "Mid ") + juce::String (juce::roundToInt (std::abs (v))) + "%"; });
    fine (range, 6.0, 30.0, 20.0, 104, "The loudness range (EBU Tech 3342) the master must stay within. The whole file is read first, then a slow gain ride is applied before the limiter, and the result is measured.",
          [] (double v) { return "within " + juce::String (juce::roundToInt (v)) + " LU"; });
    releaseName.setFont (font (13.5f, 500));
    releaseName.setBorderSize ({ 0, 0, 0, 0 });
    releaseName.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (releaseName);
    releaseName.setText ("Release", juce::dontSendNotification);
    release.setIndex (1);
    release.onChange = [this] { settingsChanged(); };
    rangeFrom.onChange = [this] { settingsChanged(); };
    addAndMakeVisible (release);
    addAndMakeVisible (rangeFrom);

    midSide.setButtonText ("Mid/Side");
    midSide.setTooltip ("The mid and the side of each band each lose their own share of a peak, instead of going down together. A peak made by the mid leaves the side untouched. No effect at 0% selectivity.");
    rangeOn.setButtonText ("Limit loudness range");
    rangeOn.setTooltip ("Brings the loudness range of the master within the value next to it.");
    {
        const char* liftTips[] { "The most a passage is raised.",
                                 "The loudness under which a passage is quiet. Louder ones are never touched: the gain is back at zero before they start. Set from the file when it is opened.",
                                 "How much of the distance to that loudness is made up. 100%: quiet passages are brought up to it, as far as the first setting allows. Lower: they keep more of the differences between them.",
                                 "The loudness under which there is only the room, or the end of a reverberation. The gain is held there instead of rising. Set from the file when it is opened.",
                                 "How long a move of the gain takes. A quiet passage shorter than this is left as it is." };
        const double limits[][4] { { 0.5, 12.0, 0.5, 6.0 }, { -50.0, -10.0, 1.0, -28.0 }, { 0.0, 100.0, 5.0, 50.0 }, { -80.0, -30.0, 1.0, -55.0 }, { 2.0, 20.0, 1.0, 6.0 } };
        const std::function<juce::String (double)> texts[] { [] (double v) { return "up to " + juce::String (v, 1) + " dB"; }, [] (double v) { return "under " + number ((float) v, 0) + " LUFS"; },
                                                             [] (double v) { return "strength " + juce::String (juce::roundToInt (v)) + "%"; }, [] (double v) { return "room " + number ((float) v, 0) + " LUFS"; },
                                                             [] (double v) { return "over " + juce::String (juce::roundToInt (v)) + " s"; } };
        for (size_t i = 0; i < lift.size(); ++i)
        {
            fine (lift[i], limits[i][0], limits[i][1], limits[i][3], 104, liftTips[i], texts[i]);
            lift[i].setRange (limits[i][0], limits[i][1], limits[i][2]);
            const bool negative = limits[i][1] < 0.0;
            lift[i].valueFromTextFunction = [negative] (const juce::String& t) { const double v = std::abs (t.replaceCharacter (',', '.').retainCharacters ("0123456789.").getDoubleValue()); return negative ? -v : v; };
            lift[i].setValue (limits[i][3], juce::dontSendNotification);
            lift[i].getProperties().set ("leaf", true);
            lift[i].updateText();
        }
        range.getProperties().set ("leaf", true);
        for (auto* b : { &liftOn, &rangeOn }) b->getProperties().set ("leaf", true);
    }
    liftOn.setButtonText ("Raise quiet passages");
    liftOn.setTooltip ("A slow gain ahead of the limiter that raises the quiet passages and leaves the loud ones untouched. The curve is drawn above the waveform as you set it.");
    for (auto* b : { &midSide, &rangeOn, &liftOn })
    {
        b->onClick = [this] { settingsChanged(); };
        addAndMakeVisible (b);
    }

    openButton.onClick = [this] { choose(); };
    projectButton.onClick = [this] { projectMenu(); };
    outputButton.onClick = [this] { outputMenu(); };
    processButton.onClick = [this] { process(); };
    suggestButton.onClick = [this] { takeSuggestion(); };
    audioButton.onClick = [this] { chooseAudio(); };
    playButton.onClick = [this] { togglePlay(); };
    blindButton.onClick = [this] { startBlindTest (true); };
    endTest.onClick = [this] { startBlindTest (false); };
    saysOriginal.onClick = [this] { answer (false); };
    saysMaster.onClick = [this] { answer (true); };
    openButton.setTooltip ("One WAV file, or several for an album.");
    projectButton.setTooltip ("Saves the files, every setting and what is written, to take the work up again or make the same master later.");
    outputButton.setTooltip ("The format of the masters, where they are written, and whether what the limiter removed is written too. Nothing is ever written over: new masters are numbered.");
    audioButton.setTooltip ("The audio output used for listening.");
    suggestButton.setTooltip ("Sets the gain and the ceiling to a place to start from: the most gain at which no peak is more than 3 dB over the ceiling, and the file is over it for less than half a percent of its length. The ceiling is -1 dBTP, or -2 when the master would be louder than -14 LUFS.");
    blindButton.setTooltip ("X is the original or the master, drawn at random. Say which, as many times as you like: the score tells whether the difference can be heard.");
    processButton.setTooltip ("Renders the masters, each with a report of what the limiter did.");
    for (auto* b : { &openButton, &projectButton, &outputButton, &audioButton, &processButton, &suggestButton, &playButton, &blindButton, &saysOriginal, &saysMaster, &endTest })
    {
        b->setWantsKeyboardFocus (false);
        addAndMakeVisible (b);
    }
    for (auto* b : { &openButton, &projectButton, &audioButton }) b->getProperties().set ("quiet", true);

    const auto plain = [this] (juce::Label& l, float size, int weight, juce::Justification j)
    {
        l.setFont (font (size, weight));
        l.setJustificationType (j);
        l.setBorderSize ({ 0, 0, 0, 0 });
        l.setMinimumHorizontalScale (1.0f);
        addAndMakeVisible (l);
    };
    plain (fileLabel, 14.0f, 500, juce::Justification::centredLeft);
    plain (status, 13.0f, 500, juce::Justification::centredLeft);
    plain (estimate, 13.5f, 500, juce::Justification::topLeft);
    loop.setButtonText ("Loop");
    loop.setTooltip ("Goes round the place chosen in the list, or a stretch drawn on the waveform with shift held.");
    loop.onClick = [this] { updateLoop(); };
    equal.setButtonText ("Equal loudness");
    equal.setTooltip ("Original and master at the same integrated loudness, to compare without being fooled by level: the louder of the two is turned down.");
    equal.setToggleState (true, juce::dontSendNotification);
    equal.onClick = [this] { player.setEqualLoudness (equal.getToggleState()); };
    for (auto* b : { &loop, &equal }) { b->setWantsKeyboardFocus (false); addAndMakeVisible (b); }
    heard.onChange = [this] { listen (heard.index()); };
    heardBlind.onChange = [this] { listen (heardBlind.index()); };
    addAndMakeVisible (heard);
    addAndMakeVisible (heardBlind);
    plain (score, 13.0f, 600, juce::Justification::centredLeft);

    progress.setPercentageDisplay (false);
    addChildComponent (progress);

    fileLabel.setText ("No file", juce::dontSendNotification);
    applyLight();
    sendLookAndFeelChange();   // the sliders made their figures before they had this look
    settingsChanged();
    showTransport();
    setSize (1320, 900);
    startTimerHz (30);
}

FileComponent::~FileComponent()
{
    keepSession();
    stopTimer();
    devices.removeAudioCallback (&player);
    devices.closeAudioDevice();
    player.setSources ({}, false);
    stopJob();
    for (auto* c : getChildren()) c->setLookAndFeel (nullptr);
    setLookAndFeel (nullptr);
}

void FileComponent::applyLight()
{
    skyLook.refresh();
    groundLook.refresh();
    for (auto* l : { &fileLabel, &estimate }) l->setColour (juce::Label::textColourId, sky().dim);
    status.setColour (juce::Label::textColourId, ground().dim);
    processButton.setColour (juce::TextButton::buttonColourId, ground().cut);
    processButton.setColour (juce::TextButton::textColourOffId, ground().bg);
}

void FileComponent::setMorning (bool m)
{
    ui::setMorning (m);
    applyLight();
    sendLookAndFeelChange();
    repaint();
}

void FileComponent::stopJob()
{
    if (job == nullptr) return;
    job->progress.cancel = true;
    if (job->thread.joinable()) job->thread.join();
    job.reset();
    progress.setVisible (false);
}

Settings FileComponent::settings() const
{
    Settings s;
    s.bits = bits;
    s.gain = knobs[0].slider.getValue();
    s.clip = knobs[1].slider.getValue();
    s.ceiling = knobs[2].slider.getValue();
    s.selectivity = knobs[3].slider.getValue();
    s.softness = softness.getValue();
    s.returnStyle = release.index();
    s.midSide = midSide.getToggleState();
    s.protect = spared.getValue();
    s.range = rangeOn.getToggleState() ? range.getValue() : 0.0;
    s.loudness = byLoudness() ? target.slider.getValue() : 0.0;
    s.lift = liftOn.getToggleState() ? lift[0].getValue() : 0.0;
    s.liftBelow = lift[1].getValue();
    s.liftStrength = lift[2].getValue();
    s.liftFloor = juce::jmin (lift[3].getValue(), s.liftBelow - 3.0);
    s.liftTime = lift[4].getValue();
    s.rangeFromQuiet = rangeFrom.index() == 0 ? 1.0 : rangeFrom.index() == 1 ? 0.5 : 0.0;
    return s;
}

std::vector<const Analysis*> FileComponent::analyses() const
{
    std::vector<const Analysis*> all;
    for (const auto& it : items) if (it.analysis != nullptr) all.push_back (it.analysis.get());
    return all;
}

void FileComponent::setLoudness (double lufs)
{
    gainBy.setIndex (lufs < 0.0 ? 1 : 0);
    if (lufs < 0.0) target.slider.setValue (lufs, juce::dontSendNotification);
    settingsChanged();
}

void FileComponent::setLift (double dB, double below, double strength)
{
    liftOn.setToggleState (dB > 0.0, juce::dontSendNotification);
    if (dB > 0.0)
    {
        lift[0].setValue (dB, juce::dontSendNotification);
        if (below < 0.0) lift[1].setValue (below, juce::dontSendNotification);
        lift[2].setValue (strength, juce::dontSendNotification);
    }
    settingsChanged();
}

/** The ride is worked out as the settings move, from what is known of the file. */
void FileComponent::planRide()
{
    const auto* a = hasFile() ? items[(size_t) current].analysis.get() : nullptr;
    const auto s = settings();
    const std::array<double, 8> with { s.lift, s.liftBelow, s.liftStrength, s.liftFloor, s.liftTime, s.range, s.rangeFromQuiet, s.rangeTime };
    if (a == plannedFor && with == plannedWith) return;
    plannedFor = a;
    plannedWith = with;
    planned = a != nullptr && (s.lift > 0.0 || s.range > 0.0) ? offline::plan (*a, s) : offline::Ride();
    wave.setRide (planned);
    repaint();   // the horizon moves with the lane of the ride
}

void FileComponent::takeSuggestion()
{
    if (items.empty() || busy()) return;
    const auto s = offline::suggest (analyses());
    gainBy.setIndex (0);
    knobs[0].slider.setValue (s.gain, juce::dontSendNotification);
    knobs[2].slider.setValue (s.ceiling, juce::dontSendNotification);
    settingsChanged();
}

void FileComponent::showSuggestion()
{
    const auto s = offline::suggest (analyses());
    status.setText ("Suggested: " + juce::String (s.gain, 1) + " dB of gain into " + juce::String (s.ceiling, 1) + " dBTP, for about " + juce::String (s.loudness, 1)
                    + (items.size() > 1 ? " LUFS over the album" : " LUFS") + ". Press Suggest to take it.", juce::dontSendNotification);
}

/** A setting moved: what was rendered is no longer the answer, but what the
    file holds says at once how much the limiter will have to do. */
void FileComponent::settingsChanged()
{
    const auto s = settings();
    softness.setEnabled (s.clip > 0.0);
    spared.setEnabled (s.midSide);
    range.setEnabled (rangeOn.getToggleState());
    rangeFrom.setEnabled (rangeOn.getToggleState());
    rangeFrom.setAlpha (rangeOn.getToggleState() ? 1.0f : 0.4f);
    for (auto& l : lift) l.setEnabled (liftOn.getToggleState());
    planRide();
    knobs[0].setVisible (! byLoudness());
    target.setVisible (byLoudness());
    wave.setLevels (s.gain, s.ceiling);
    bool had = false;
    if (job == nullptr)
        for (auto& it : items) { had |= it.result != nullptr; it.result = nullptr; }
    if (had)
    {
        album = -100.0;
        if (testing) startBlindTest (false);
        showTrack (true);
        status.setText ("Settings changed: press Process to render again.", juce::dontSendNotification);
    }
    showFigures();
    showOutput();
    if (onTitle) onTitle();
}

void FileComponent::showFigures()
{
    const auto* a = hasFile() ? items[(size_t) current].analysis.get() : nullptr;
    const auto* r = lastResult();
    repaint (figures);

    juce::String text;
    if (r != nullptr)
    {
        text << list.size() << (list.size() == 1 ? " place" : " places") << " where the limiter worked, " << duration (r->active) << " in all. "
             << juce::String (r->changed * 100.0, r->changed < 0.01 ? 3 : 1) << "% of the samples changed.";
        if (r->lufsOut > -70.0 && r->lufsDriven > -70.0) text << " Loudness taken: " << juce::String (r->lufsDriven - r->lufsOut, 2) << " LU.";
        if (r->ride.lift > 0.05) text << " Quiet passages raised by " << juce::String (r->ride.lift, 1) << " dB at most, over " << juce::String (offline::length (r->ride.lifted)) << ".";
        if (r->ride.up > 0.05 || r->ride.down < -0.05) text << " Loudness range: up " << juce::String (r->ride.up, 1) << " dB, down " << juce::String (-r->ride.down, 1) << " dB at most.";
    }
    else if (a != nullptr && ! byLoudness())
    {
        const auto s = settings();
        const auto e = offline::estimate (*a, s.gain, s.ceiling, &planned);
        if (e.peaks == 0) text = "At this gain nothing passes the ceiling: the master would be the file" + juce::String (std::abs (s.gain) > 0.05 || ! planned.gain.empty() ? " with its gain" : ", bit for bit") + ".";
        else text << "At this gain: " << e.peaks << (e.peaks == 1 ? " peak" : " peaks") << " over the ceiling, " << duration (e.seconds) << " in all, the longest "
                  << duration (e.longest) << ", the highest " << juce::String (e.highest, 1) << " dB over.";
    }
    else if (a != nullptr) text = "The gain will be found when you press Process.";
    if (r == nullptr && a != nullptr && liftOn.getToggleState())
        text << (planned.lift > 0.05 ? " Quiet passages raised by " + juce::String (planned.lift, 1) + " dB at most, over " + juce::String (offline::length (planned.lifted)) + "."
                                     : juce::String (" No passage is quiet for long enough to be raised."));
    if (items.size() > 1)
    {
        std::vector<const std::vector<double>*> blocks;
        for (const auto* f : analyses()) blocks.push_back (&f->blocks);
        text << "\nAlbum: " << juce::String (offline::integratedOf (blocks), 1) << " LUFS";
        if (album > -99.0) text << ", mastered " << juce::String (album, 1) << " LUFS";
        text << ".";
    }
    estimate.setText (text.replace (" -", " " + utf8 ("\xe2\x88\x92")), juce::dontSendNotification);
    const bool ready = ! items.empty() && job == nullptr;
    processButton.setEnabled (ready);
    suggestButton.setEnabled (ready);
}

/** The waveform, the list and the player on the track chosen. */
void FileComponent::showTrack (bool keepPlace)
{
    const bool wasPlaying = player.isPlaying();
    const auto* a = hasFile() ? items[(size_t) current].analysis.get() : nullptr;
    const auto* r = lastResult();
    if (! keepPlace) wave.setFile (a);
    planRide();
    wave.setRide (r != nullptr ? r->ride : planned);
    wave.setResult (r);
    list.setEvents (r != nullptr ? r->events : std::vector<Event>(), midSide.getToggleState());

    Player::Sources s;
    if (a != nullptr)
    {
        const auto& it = items[(size_t) current];
        s.original = toPath (it.file);
        s.originalLoudness = a->integrated;
        if (r != nullptr)
        {
            s.master = toPath (it.master);
            s.gainDb = settings().gain;
            s.ride = r->ride;
            s.masterLoudness = r->lufsOut;
        }
        fileLabel.setText (it.file.getFileName() + "     " + juce::String (a->rate / 1000.0, 1) + " kHz, " + juce::String (a->bits) + "-bit" + (a->isFloat ? " float, " : ", ")
                           + (a->channels == 1 ? "mono, " : "stereo, ") + juce::String (offline::length (a->seconds())), juce::dontSendNotification);
    }
    player.setSources (s, keepPlace);
    updateLoop();
    if (! player.hasMaster()) { heard.setIndex (0); player.setListen (Player::original); }
    if (wasPlaying && keepPlace) player.play();
    showTransport();
    trackList.refresh();
}

void FileComponent::chooseTrack (int i)
{
    if (i < 0 || i >= (int) items.size() || i == current) return;
    if (testing) startBlindTest (false);
    current = i;
    trackList.select (i);
    const int which = heard.index();
    showTrack (false);
    if (player.hasMaster()) { heard.setIndex (which); player.setListen (which); }
    showFigures();
}

//==============================================================================
void FileComponent::showTransport()
{
    const bool can = player.isOpen(), both = player.hasMaster();
    playButton.setButtonText (player.isPlaying() ? "Stop" : "Play");
    playButton.setEnabled (can);
    heard.setVisible (! testing);
    equal.setVisible (! testing);
    blindButton.setVisible (! testing);
    heard.setEnabled (both);
    heard.setAlpha (both ? 1.0f : 0.4f);
    blindButton.setEnabled (both);
    for (auto* c : std::initializer_list<juce::Component*> { &heardBlind, &saysOriginal, &saysMaster, &endTest, &score }) c->setVisible (testing);
    if (testing) score.setText (juce::String (blind.correct()) + " / " + juce::String (blind.count()), juce::dontSendNotification);
}

void FileComponent::listen (int which)
{
    if (testing) player.setListen (which == 0 ? Player::original : which == 1 ? Player::master : blind.xIsMaster() ? Player::master : Player::original);
    else player.setListen (player.hasMaster() ? which : (int) Player::original);
}

/** What the loop goes round: the stretch chosen, with a little before and after if it is short. */
void FileComponent::updateLoop()
{
    const double length = wave.selectionLength(), from = wave.selectionFrom();
    if (! loop.getToggleState() || length <= 0.0) { player.setLoop (0.0, 0.0); return; }
    const double extra = juce::jmax (0.0, 1.0 - 0.5 * length);   // two seconds at least
    player.setLoop (juce::jmax (0.0, from - extra), from + length + extra);
}

void FileComponent::togglePlay()
{
    if (! player.isOpen()) return;
    if (player.isPlaying()) player.stop();
    else if (! audioWanted || startAudio()) player.play();
    showTransport();
}

void FileComponent::startBlindTest (bool on)
{
    if (on && ! player.hasMaster()) return;
    if (! on && testing && blind.count() > 0)
    {
        const int percent = juce::roundToInt (100.0 * blind.chance());
        status.setText ("Blind test: " + juce::String (blind.correct()) + " right out of " + juce::String (blind.count()) + ". Guessing does as well "
                        + (percent < 1 ? "less than 1" : juce::String (percent)) + "% of the time"
                        + (blind.chance() <= 0.05 ? ": the difference is heard." : ": no proof that the difference is heard."), juce::dontSendNotification);
    }
    testing = on;
    if (on)
    {
        blind.start();
        player.setEqualLoudness (true);   // else the louder one gives itself away
        heardBlind.setIndex (2);
        listen (2);
        status.setText ("Listen to A, B and X, then say which one X is. Ten answers or more make a result.", juce::dontSendNotification);
    }
    else
    {
        player.setEqualLoudness (equal.getToggleState());
        listen (heard.index());
    }
    showTransport();
}

void FileComponent::answer (bool saysItIsTheMaster)
{
    const bool was = blind.xIsMaster(), ok = blind.answer (saysItIsTheMaster);
    status.setText (juce::String (ok ? "Right: it was " : "Wrong: it was ") + (was ? "B, the master" : "A, the original") + ". A new X has been drawn.", juce::dontSendNotification);
    heardBlind.setIndex (2);
    listen (2);
    showTransport();
}

juce::File FileComponent::audioSettings()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Oreades").getChildFile ("File Limiter audio.xml");
}

/** Opens the audio output, the one chosen last time if there was one, at the rate of the file if it can. */
bool FileComponent::startAudio()
{
    if (! audioStarted)
    {
        const auto saved = juce::parseXML (audioSettings());
        const auto error = devices.initialise (0, 2, saved.get(), true);
        if (error.isNotEmpty() || devices.getCurrentAudioDevice() == nullptr)
        {
            status.setText ("No audio output: " + (error.isNotEmpty() ? error : juce::String ("none was found")) + ". Press Audio to choose one.", juce::dontSendNotification);
            return false;
        }
        devices.addAudioCallback (&player);
        audioStarted = true;
    }
    if (auto* device = devices.getCurrentAudioDevice(); device != nullptr && std::abs (device->getCurrentSampleRate() - player.rate()) > 0.5
        && device->getAvailableSampleRates().contains (player.rate()))
    {
        auto setup = devices.getAudioDeviceSetup();
        setup.sampleRate = player.rate();
        devices.setAudioDeviceSetup (setup, true);
    }
    return devices.getCurrentAudioDevice() != nullptr;
}

void FileComponent::chooseAudio()
{
    if (! audioWanted) return;
    if (! audioStarted) { const auto saved = juce::parseXML (audioSettings()); devices.initialise (0, 2, saved.get(), true); devices.addAudioCallback (&player); audioStarted = true; }
    struct Panel : juce::AudioDeviceSelectorComponent
    {
        Panel (juce::AudioDeviceManager& m) : AudioDeviceSelectorComponent (m, 0, 0, 2, 2, false, false, true, false), manager (m) { setSize (460, 320); }
        ~Panel() override
        {
            if (const auto xml = manager.createStateXml())
            {
                audioSettings().getParentDirectory().createDirectory();
                xml->writeTo (audioSettings());
            }
        }
        juce::AudioDeviceManager& manager;
    };
    juce::CallOutBox::launchAsynchronously (std::make_unique<Panel> (devices), audioButton.getScreenBounds(), nullptr);
}

bool FileComponent::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress ('s', juce::ModifierKeys::commandModifier, 0)) { save(); return true; }
    if (k == juce::KeyPress ('s', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0)) { saveAs(); return true; }
    if (k == juce::KeyPress ('o', juce::ModifierKeys::commandModifier, 0)) { choose(); return true; }
    if (k == juce::KeyPress::spaceKey) { togglePlay(); return true; }
    const int which = k.getTextCharacter() - '1';
    if (which < 0 || which > 2 || ! player.hasMaster()) return false;
    (testing ? heardBlind : heard).setIndex (which);
    listen (which);
    return true;
}

//==============================================================================
void FileComponent::choose()
{
    chooser = std::make_unique<juce::FileChooser> ("Open WAV files, or a project", hasFile() ? items[(size_t) current].file.getParentDirectory() : juce::File(), juce::String ("*.wav;*") + kProject);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems,
                          [this] (const juce::FileChooser& c) { if (! c.getResults().isEmpty()) leave ([this, files = c.getResults()] { openAny (files); }); });
}

bool FileComponent::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files) if (f.endsWithIgnoreCase (".wav") || f.endsWithIgnoreCase (kProject)) return true;
    return false;
}

void FileComponent::filesDropped (const juce::StringArray& files, int, int)
{
    juce::Array<juce::File> known;
    for (const auto& f : files) if (f.endsWithIgnoreCase (".wav") || f.endsWithIgnoreCase (kProject)) known.add (juce::File (f));
    if (! known.isEmpty()) leave ([this, known] { openAny (known); });
}

void FileComponent::openAny (const juce::Array<juce::File>& files)
{
    juce::Array<juce::File> sounds;
    for (const auto& f : files) if (! f.hasFileExtension (kProject)) sounds.add (f);
    if (! sounds.isEmpty()) open (sounds);           // a whole folder dropped: its sounds
    else if (! files.isEmpty()) openProject (files[0]);
}

/** Several files are an album, in the order of their names. */
void FileComponent::open (const juce::Array<juce::File>& given)
{
    keepSession();
    project = juce::File();
    projectNote = {};

    juce::Array<juce::File> files;   // without the results of the others, when a whole folder is dropped
    for (const auto& f : given)
    {
        bool made = false;
        for (const auto& g : given)
            for (const auto* what : { ".master", ".delta" })
                made |= f != g && f.getParentDirectory() == g.getParentDirectory()
                        && f.getFileNameWithoutExtension().startsWith (g.getFileNameWithoutExtension() + what)
                        && f.getFileNameWithoutExtension().fromFirstOccurrenceOf (g.getFileNameWithoutExtension() + what, false, false).containsOnly (" 0123456789");
        if (! made) files.add (f);
    }
    struct ByName { static int compareElements (const juce::File& a, const juce::File& b) { return a.getFileNameWithoutExtension().compareNatural (b.getFileNameWithoutExtension()); } } byName;
    files.sort (byName);
    std::vector<Item> wanted;
    for (const auto& f : files) { Item it; it.file = f; wanted.push_back (std::move (it)); }
    read (std::move (wanted));
}

void FileComponent::putAway()
{
    if (testing) startBlindTest (false);
    stopJob();
    player.setSources ({}, false);
    items.clear();
    current = -1;
    album = -100.0;
    wave.setResult (nullptr);
    wave.setFile (nullptr);
    list.setEvents ({}, false);
}

void FileComponent::read (std::vector<Item> files)
{
    putAway();
    fileLabel.setText (files.size() == 1 ? files[0].file.getFileName() : juce::String ((int) files.size()) + " files", juce::dontSendNotification);
    status.setText (files.size() == 1 ? "Reading the file..." : "Reading the files...", juce::dontSendNotification);

    job = std::make_unique<Job>();
    job->items = std::move (files);
    progress.setVisible (true);
    showTransport();
    showFigures();
    resized();
    if (onTitle) onTitle();
    job->thread = std::thread ([j = job.get()]
    {
        for (auto& it : j->items)
        {
            auto a = std::make_shared<Analysis>();
            const auto error = offline::analyse (toPath (it.file), *a, &j->progress);
            if (j->progress.cancel) break;
            if (error.empty()) it.analysis = std::move (a);
            else j->error += (j->error.empty() ? "" : "; ") + it.file.getFileName().toStdString() + ": " + error;
        }
        j->finished = true;
    });
}

void FileComponent::process()
{
    if (items.empty() || job != nullptr) return;
    if (folder != juce::File() && ! folder.isDirectory())
    {
        status.setText ("The folder for the masters is not there: " + folder.getFullPathName(), juce::dontSendNotification);
        return;
    }
    keepSession();
    if (testing) startBlindTest (false);
    for (auto& it : items) it.result = nullptr;
    album = -100.0;
    showTrack (true);
    status.setText (byLoudness() ? "Looking for the gain, by rendering and measuring..." : "Processing...", juce::dontSendNotification);

    job = std::make_unique<Job>();
    job->rendering = true;
    job->settings = job->asked = settings();
    for (const auto& it : items)
    {
        offline::Track t;
        t.input = toPath (it.file);
        t.file = it.analysis.get();
        job->tracks.push_back (std::move (t));
    }
    offline::nameOutputs (job->tracks, folder != juce::File() ? toPath (folder) : offline::fs::path(), wantDelta);
    for (size_t i = 0; i < items.size(); ++i) items[i].master = toFile (job->tracks[i].master);
    job->items = items;
    progress.setVisible (true);
    showFigures();
    job->thread = std::thread ([j = job.get()]
    {
        j->error = offline::processAlbum (j->tracks, j->settings, j->album, &j->progress);
        if (j->error.empty())   // the report, next to each master: what was done, and with which settings
            for (size_t i = 0; i < j->tracks.size(); ++i)
            {
                const auto& t = j->tracks[i];
                auto text = offline::describe (j->items[i].file.getFileName().toStdString(), offline::shown (t.master.filename()), t.delta.empty() ? std::string() : offline::shown (t.delta.filename()),
                                               j->settings, *t.file, t.result, 1000000);
                if (j->tracks.size() > 1) text += "  album      : track " + std::to_string (i + 1) + " of " + std::to_string (j->tracks.size()) + ", " + offline::num (j->album) + " LUFS integrated over the album\n\n";
                text += "  made with  : Oreades File Limiter " OREADES_VERSION "\n\n";
                j->reported &= toFile (t.report).replaceWithText (juce::String::fromUTF8 (text.c_str()));
            }
        j->finished = true;
    });
}

void FileComponent::poll()
{
    wave.setPlace (player.isOpen() ? player.position() : -1.0);
    if ((playButton.getButtonText() == "Stop") != player.isPlaying()) showTransport();
    if (job == nullptr) return;
    progressShown = job->progress.done;
    if (! job->finished) return;
    job->thread.join();
    const auto done = std::move (job);
    progress.setVisible (false);

    if (! done->rendering)
    {
        for (auto& it : done->items) if (it.analysis != nullptr) items.push_back (it);
        current = items.empty() ? -1 : 0;
        trackList.refresh();
        if (items.size() > 1) trackList.select (0);
        plannedFor = nullptr;
        const bool fromProject = project != juce::File() || projectNote.isNotEmpty();
        if (! items.empty() && ! fromProject && ! liftOn.getToggleState())   // where this music is quiet
        {
            const auto quiet = offline::quietOf (analyses());
            lift[1].setValue (quiet.below, juce::dontSendNotification);
            lift[3].setValue (quiet.floor, juce::dontSendNotification);
        }
        resized();
        showTrack (false);
        if (! done->error.empty()) status.setText ("Not read: " + juce::String::fromUTF8 (done->error.c_str()), juce::dontSendNotification);
        else if (! items.empty() && ! fromProject) showSuggestion();
        if (fromProject)
        {
            juce::StringArray changed;
            for (const auto& it : items) if (it.expected != 0 && it.expected != it.analysis->fingerprint) changed.add (it.file.getFileName());
            const bool whole = done->error.empty() && changed.isEmpty();
            if (! changed.isEmpty()) projectNote = "Not the file it was when the project was saved: " + changed.joinIntoString (", ") + ". " + projectNote;
            if (! done->error.empty()) { projectNote = "Not read: " + juce::String::fromUTF8 (done->error.c_str()) + ". The rest is open, without its project."; project = juce::File(); }
            savedState = whole && project != juce::File() ? state (project.getParentDirectory())->toString() : juce::String();
            status.setText (projectNote.isNotEmpty() ? projectNote : juce::String ("Project opened: Process makes the same masters again."), juce::dontSendNotification);
            projectNote = {};
        }
        if (onTitle) onTitle();
    }
    else if (! done->error.empty())
        status.setText ("Not rendered: " + juce::String::fromUTF8 (done->error.c_str()), juce::dontSendNotification);
    else
    {
        const bool moved = ! (settings() == done->asked);   // a setting, while it was rendering
        double speed = 0.0;
        bool inRange = true;
        for (size_t i = 0; i < items.size(); ++i)
        {
            auto& r = done->tracks[i].result;
            speed = juce::jmax (speed, r.speed);
            inRange &= done->settings.range <= 0.0 || r.rangeOut <= done->settings.range + 0.005;
            items[i].result = std::make_shared<Result> (std::move (r));
        }
        album = done->album;
        if (byLoudness() && ! moved) knobs[0].slider.setValue (done->settings.gain, juce::dontSendNotification);   // the one that was found
        wave.setLevels (done->settings.gain, done->settings.ceiling);
        showTrack (true);
        juce::String text = items.size() == 1 ? "Written: " + items[0].master.getFileName() + " and its report" : "Written: " + juce::String ((int) items.size()) + " masters and their reports, " + (folder != juce::File() ? "in " + folder.getFileName() : juce::String ("next to the files"));
        if (! done->reported) text = "Written, but a report could not be saved: is the disk full?";
        if (done->settings.loudness < 0.0)
        {
            text = "Gain found: " + juce::String (done->settings.gain, 1) + " dB, for " + juce::String (album, 1) + " LUFS. " + text;
            if (std::abs (album - done->settings.loudness) > 0.15) text = "The loudness wanted is NOT reached: " + juce::String (album, 1) + " LUFS with " + juce::String (done->settings.gain, 1) + " dB, the end of the range.";
        }
        if (! inRange) text = "The loudness range target is NOT reached: gain moves this slow cannot do it on " + juce::String (items.size() == 1 ? "this file." : "every file.");
        status.setText (text, juce::dontSendNotification);
        if (moved) settingsChanged();   // the masters are there, but no longer what the window shows
    }
    showFigures();
}

//==============================================================================
std::vector<std::pair<const char*, const juce::Slider*>> FileComponent::sliders() const
{
    return { { "gain", &knobs[0].slider }, { "clip", &knobs[1].slider }, { "ceiling", &knobs[2].slider }, { "selectivity", &knobs[3].slider }, { "loudness", &target.slider },
             { "softness", &softness }, { "protect", &spared }, { "range", &range }, { "lift", &lift[0] }, { "liftBelow", &lift[1] }, { "liftStrength", &lift[2] },
             { "liftFloor", &lift[3] }, { "liftTime", &lift[4] } };
}

/** Everything a master depends on. `from`: the folder of the project, so that both can be moved together. */
std::unique_ptr<juce::XmlElement> FileComponent::state (const juce::File& from) const
{
    auto xml = std::make_unique<juce::XmlElement> ("oreades-project");
    xml->setAttribute ("version", OREADES_VERSION);
    auto* set = xml->createNewChildElement ("settings");
    for (const auto& [name, slider] : sliders())
        if (slider != &knobs[0].slider || ! byLoudness()) set->setAttribute (name, slider->getValue());   // a gain that is looked for is a result
    set->setAttribute ("by", byLoudness() ? "loudness" : "gain");
    set->setAttribute ("liftOn", liftOn.getToggleState());
    set->setAttribute ("rangeOn", rangeOn.getToggleState());
    set->setAttribute ("rangeFrom", rangeFrom.index());
    set->setAttribute ("release", release.index());
    set->setAttribute ("midSide", midSide.getToggleState());
    auto* out = xml->createNewChildElement ("output");
    out->setAttribute ("bits", bits);
    out->setAttribute ("delta", wantDelta);
    const auto place = [&] (juce::XmlElement& e, const juce::File& f) { e.setAttribute ("path", f.getFullPathName()); e.setAttribute ("fromHere", f.getRelativePathFrom (from).replaceCharacter ('\\', '/')); };
    if (folder != juce::File()) place (*out, folder);
    for (const auto& it : items)
    {
        auto* t = xml->createNewChildElement ("track");
        place (*t, it.file);
        t->setAttribute ("fingerprint", juce::String::toHexString ((juce::int64) it.analysis->fingerprint));
    }
    return xml;
}

void FileComponent::restore (const juce::XmlElement& xml)
{
    if (const auto* set = xml.getChildByName ("settings"))
    {
        for (const auto& [name, slider] : sliders())
            const_cast<juce::Slider*> (slider)->setValue (set->getDoubleAttribute (name, slider->getDoubleClickReturnValue()), juce::dontSendNotification);
        gainBy.setIndex (set->getStringAttribute ("by") == "loudness" ? 1 : 0);
        liftOn.setToggleState (set->getBoolAttribute ("liftOn"), juce::dontSendNotification);
        rangeOn.setToggleState (set->getBoolAttribute ("rangeOn"), juce::dontSendNotification);
        rangeFrom.setIndex (juce::jlimit (0, 2, set->getIntAttribute ("rangeFrom")));
        release.setIndex (juce::jlimit (0, 2, set->getIntAttribute ("release", 1)));
        midSide.setToggleState (set->getBoolAttribute ("midSide"), juce::dontSendNotification);
    }
    const auto* out = xml.getChildByName ("output");
    bits = out != nullptr ? out->getIntAttribute ("bits", 32) : 32;
    if (bits != 16 && bits != 24) bits = 32;
    wantDelta = out != nullptr && out->getBoolAttribute ("delta");
}

bool FileComponent::openProject (const juce::File& f)
{
    const auto xml = juce::parseXML (f);
    if (xml == nullptr || ! xml->hasTagName ("oreades-project"))
    {
        status.setText ("Not a project, or it is damaged: " + f.getFileName(), juce::dontSendNotification);
        return false;
    }
    keepSession();
    // Where it is from the project first: a folder that was moved or copied is opened with its own files.
    const auto find = [&] (const juce::XmlElement& e, bool directory)
    {
        const auto there = [directory] (const juce::File& x) { return directory ? x.isDirectory() : x.existsAsFile(); };
        const auto near = e.getStringAttribute ("fromHere"), path = e.getStringAttribute ("path");
        if (near.isNotEmpty() && ! juce::File::isAbsolutePath (near))
            if (const auto x = f.getSiblingFile (near); there (x)) return x;
        return juce::File::isAbsolutePath (path) ? juce::File (path) : juce::File();
    };
    putAway();   // the settings are about to become those of other files
    restore (*xml);
    const auto* out = xml->getChildByName ("output");
    folder = out != nullptr && out->hasAttribute ("path") ? find (*out, true) : juce::File();

    std::vector<Item> files;
    juce::StringArray missing;
    for (const auto* t : xml->getChildWithTagNameIterator ("track"))
    {
        Item it;
        it.file = find (*t, false);
        it.expected = (uint64_t) t->getStringAttribute ("fingerprint").getHexValue64();
        if (it.file.existsAsFile()) files.push_back (std::move (it));
        else missing.add (t->getStringAttribute ("path").replaceCharacter ('\\', '/').fromLastOccurrenceOf ("/", false, false));
    }
    project = f == sessionFile() ? juce::File() : f;
    projectNote = project == juce::File() ? "The last session is open." : "";
    if (const auto version = xml->getStringAttribute ("version"); version != OREADES_VERSION)
        projectNote << "Saved with version " << version << ", this is " OREADES_VERSION ": the masters may differ a little.";
    if (! missing.isEmpty())
    {
        projectNote = "Not found: " + missing.joinIntoString (", ") + ". The rest is open, without its project.";
        project = juce::File();   // saving over it would lose them
    }
    settingsChanged();
    read (std::move (files));
    return true;
}

bool FileComponent::saveProject (const juce::File& f)
{
    if (items.empty()) return false;
    const auto xml = state (f.getParentDirectory());
    if (! xml->writeTo (f))
    {
        status.setText ("The project could not be saved: " + f.getFullPathName(), juce::dontSendNotification);
        return false;
    }
    project = f;
    savedState = xml->toString();
    status.setText ("Project saved: " + f.getFileName(), juce::dontSendNotification);
    if (onTitle) onTitle();
    return true;
}

juce::File FileComponent::sessionFile()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Oreades").getChildFile (juce::String ("Last session") + kProject);
}

void FileComponent::keepSession() const
{
    if (! audioWanted || items.empty()) return;
    sessionFile().getParentDirectory().createDirectory();
    state (sessionFile().getParentDirectory())->writeTo (sessionFile());
}

void FileComponent::save()
{
    if (items.empty()) return;
    if (project != juce::File()) saveProject (project);
    else saveAs();
}

void FileComponent::saveAs (std::function<void()> then)
{
    if (items.empty()) return;
    const auto first = items[0].file;
    const auto name = project != juce::File() ? project : first.getSiblingFile ((items.size() > 1 ? first.getParentDirectory().getFileName() : first.getFileNameWithoutExtension()) + kProject);
    chooser = std::make_unique<juce::FileChooser> ("Save the project", name, juce::String ("*") + kProject);
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this, then] (const juce::FileChooser& c)
    {
        auto f = c.getResult();
        if (f == juce::File()) return;
        if (! f.hasFileExtension (kProject))
        {
            f = f.getSiblingFile (f.getFileName() + kProject);
            if (f.existsAsFile())   // the dialog did not ask about this one
            {
                status.setText ("Not saved: " + f.getFileName() + " is already there. Choose another name.", juce::dontSendNotification);
                return;
            }
        }
        if (saveProject (f) && then) then();
    });
}

void FileComponent::leave (std::function<void()> then)
{
    if (! hasUnsavedChanges()) { then(); return; }
    question = std::make_unique<juce::AlertWindow> ("Save the changes?", project.getFileNameWithoutExtension() + " has changed since it was saved.", juce::MessageBoxIconType::NoIcon, this);
    question->setLookAndFeel (&groundLook);
    question->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
    question->addButton ("Don't save", 2);
    question->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    question->enterModalState (true, juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<FileComponent> (this), then] (int answer)
    {
        if (safe == nullptr || safe->question == nullptr) return;
        safe->question->setVisible (false);
        if (answer == 2 || (answer == 1 && safe->saveProject (safe->project))) then();
    }), false);
}

void FileComponent::projectMenu()
{
    juce::PopupMenu menu;
    const bool any = ! items.empty();
    menu.addItem (1, "Open a project...");
    menu.addItem (2, project != juce::File() ? "Save " + project.getFileNameWithoutExtension() : juce::String ("Save..."), any);
    menu.addItem (3, "Save as...", any);
    menu.addSeparator();
    menu.addItem (4, "Back to the last session", sessionFile().existsAsFile());
    menu.setLookAndFeel (&groundLook);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (projectButton), [safe = juce::Component::SafePointer<FileComponent> (this)] (int chosen)
    {
        if (safe == nullptr) return;
        if (chosen == 1) safe->choose();
        else if (chosen == 2) safe->save();
        else if (chosen == 3) safe->saveAs();
        else if (chosen == 4) safe->leave ([safe] { if (safe != nullptr) safe->openProject (sessionFile()); });
    });
}

void FileComponent::outputMenu()
{
    juce::PopupMenu menu;
    menu.addSectionHeader ("Format");
    menu.addItem (32, "32-bit float", true, bits == 32);
    menu.addItem (24, "24-bit, dithered", true, bits == 24);
    menu.addItem (16, "16-bit, dithered", true, bits == 16);
    menu.addSectionHeader ("Written");
    menu.addItem (1, "Next to each file", true, folder == juce::File());
    if (folder != juce::File()) menu.addItem (2, "In " + folder.getFullPathName(), true, true);
    menu.addItem (3, "Choose a folder...");
    menu.addSectionHeader ("As well");
    menu.addItem (4, "What the limiter removed (delta, 32-bit float)", true, wantDelta);
    menu.setLookAndFeel (&groundLook);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (outputButton), [safe = juce::Component::SafePointer<FileComponent> (this)] (int chosen)
    {
        if (safe == nullptr || chosen == 0 || chosen == 2) return;
        if (chosen >= 16) safe->setBits (chosen);
        else if (chosen == 1) safe->setFolder ({});
        else if (chosen == 4) safe->setWritesDelta (! safe->wantDelta);
        else
        {
            const auto from = safe->folder != juce::File() ? safe->folder : safe->hasFile() ? safe->items[(size_t) safe->current].file.getParentDirectory() : juce::File();
            safe->chooser = std::make_unique<juce::FileChooser> ("Where the masters are written", from);
            safe->chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                        [safe] (const juce::FileChooser& c) { if (safe != nullptr && c.getResult() != juce::File()) safe->setFolder (c.getResult()); });
        }
    });
}

/** The button says what will be written. */
void FileComponent::showOutput()
{
    outputButton.setButtonText (juce::String (bits) + (bits == 32 ? "-bit float" : "-bit") + (folder != juce::File() ? ", in " + folder.getFileName() : juce::String (", next to the file")) + (wantDelta ? ", + delta" : ""));
}

void FileComponent::paint (juce::Graphics& g)
{
    const float shore = (float) wave.getY() + wave.horizon(), bed = (float) wave.getY() + wave.laneTop(), w = (float) getWidth();
    const auto earth = groundColour();
    g.fillAll (earth);
    drawSky (g, { 0.0f, 0.0f, w, shore });
    const auto deep = isMorning() ? juce::Colour (0xff7d9ba0) : juce::Colour (0xff4a4260);
    g.setGradientFill (juce::ColourGradient (deep, 0.0f, shore, earth, 0.0f, bed, false));
    g.fillRect (0.0f, shore, w, bed - shore);

    // what is known of the file, and what became of it
    const auto& ink = sky();
    auto head = juce::Rectangle<int> (22, 0, 400, 56);
    g.setColour (ink.text);
    g.setFont (font (20.0f, 600));
    g.drawText ("Oreades", head, juce::Justification::centredLeft);
    head.removeFromLeft (juce::roundToInt (widthOf (font (20.0f, 600), "Oreades ")) + 1);
    g.setColour (ink.dim);
    g.setFont (font (20.0f, 400));
    g.drawText ("File Limiter", head, juce::Justification::centredLeft);

    const auto* a = hasFile() ? items[(size_t) current].analysis.get() : nullptr;
    const auto* r = lastResult();
    if (a != nullptr)
    {
        const auto at = figures.toFloat();
        g.setColour (ink.text);
        g.setFont (font (56.0f, 300));
        g.drawText (dbText (r != nullptr ? r->lufsOut : a->integrated), at.withHeight (58.0f), juce::Justification::centredLeft);
        const auto put = [&] (float x, double before, double after, const char* unit, const char* name, int decimals)
        {
            const double now = r != nullptr ? after : before;
            if (unit != nullptr)
            {
                g.setColour (ink.text);
                g.setFont (font (17.0f, 600));
                g.drawText (now <= -99.0 ? dbText (now) : dbText (now, decimals) + " " + unit, juce::Rectangle<float> (at.getX() + x, at.getY() + 34.0f, 180.0f, 22.0f), juce::Justification::centredLeft);
            }
            g.setColour (ink.dim);
            g.setFont (font (13.0f, 500));
            g.drawText (juce::String (name) + (r != nullptr ? ", was " + dbText (before, decimals) : juce::String()), juce::Rectangle<float> (at.getX() + x + (unit == nullptr ? 3.0f : 0.0f), at.getY() + 60.0f, 190.0f, 18.0f), juce::Justification::centredLeft);
        };
        put (0.0f, a->integrated, r != nullptr ? r->lufsOut : 0.0, nullptr, "LUFS integrated", 1);
        put (212.0f, a->truePeak, r != nullptr ? r->peakOut : 0.0, "dBTP", "True peak", 2);
        put (376.0f, a->range, r != nullptr ? r->rangeOut : 0.0, "LU", "Loudness range", 1);
    }

    g.setColour (earth.withAlpha (0.86f));   // the ground of the lists
    if (a != nullptr) g.fillRoundedRectangle (side.toFloat(), 12.0f);
    drawCard (g, cards[0], "1", "Levels");
    drawCard (g, cards[1], "2", "Loudness");
    drawCard (g, cards[2], "3", "Limiter");
}

void FileComponent::resized()
{
    auto r = getLocalBounds().reduced (22, 0);
    auto head = r.removeFromTop (56);
    light.setBounds (head.removeFromRight (30).withSizeKeepingCentre (30, 30).translated (4, 0));
    head.removeFromRight (8);
    openButton.setBounds (head.removeFromRight (80).withSizeKeepingCentre (80, 32));
    head.removeFromRight (4);
    projectButton.setBounds (head.removeFromRight (84).withSizeKeepingCentre (84, 32));
    head.removeFromRight (4);
    audioButton.setBounds (head.removeFromRight (84).withSizeKeepingCentre (84, 32));
    head.removeFromLeft (212);
    fileLabel.setBounds (head.withTrimmedRight (16));

    // --- the last line: what is going on, and the way out
    r.removeFromBottom (12);
    auto action = r.removeFromBottom (36);
    processButton.setBounds (action.removeFromRight (150));
    action.removeFromRight (14);
    outputButton.setBounds (action.removeFromRight (250));
    action.removeFromRight (16);
    progress.setBounds (action.removeFromRight (180).withSizeKeepingCentre (180, 8));
    action.removeFromRight (12);
    status.setBounds (action);
    r.removeFromBottom (10);

    // --- the settings, in the order of the signal
    auto foot = r.removeFromBottom (194);
    r.removeFromBottom (12);
    const int gap = 12, width = foot.getWidth() - 2 * gap;
    cards[0] = foot.removeFromLeft (width * 34 / 100);
    foot.removeFromLeft (gap);
    cards[1] = foot.removeFromLeft (width * 19 / 100);
    foot.removeFromLeft (gap);
    cards[2] = foot;
    const auto inside = [] (juce::Rectangle<int> c) { return c.reduced (kCardPad, 0).withTrimmedTop (kCardHead).withTrimmedBottom (10); };
    {
        auto a = inside (cards[0]);
        const auto row = [&a] { auto t = a.removeFromTop (24); a.removeFromTop (6); return t; };
        const auto halves = [] (juce::Rectangle<int> t, juce::Component& first, juce::Component& second)
        {
            first.setBounds (t.removeFromLeft (t.getWidth() / 2 - 4));
            t.removeFromLeft (8);
            second.setBounds (t);
        };
        const auto leftSwitch = [] (juce::Rectangle<int> t, juce::Component& b, juce::Component& next)
        {
            b.setBounds (t.removeFromLeft (176));
            t.removeFromLeft (6);
            next.setBounds (t);
        };
        leftSwitch (row(), liftOn, lift[0]);
        halves (row(), lift[1], lift[2]);
        halves (row(), lift[3], lift[4]);
        leftSwitch (row(), rangeOn, range);
        rangeFrom.setBounds (a.removeFromTop (24));
    }
    {
        auto a = inside (cards[1]);
        gainBy.setBounds (a.removeFromTop (26));
        a.removeFromTop (8);
        suggestButton.setBounds (a.removeFromBottom (30));
        knobs[0].setBounds (a.removeFromTop (84).reduced (2, 0));
        target.setBounds (knobs[0].getBounds());
    }
    {
        auto a = inside (cards[2]);
        const int column = a.getWidth() / 3;
        auto three = a.removeFromTop (84);
        for (size_t k = 1; k < 4; ++k) knobs[k].setBounds (three.removeFromLeft (column).withTrimmedLeft (2).withTrimmedRight (k < 3 ? 26 : 6));
        a.removeFromTop (12);
        auto row = a.removeFromTop (24);
        softness.setBounds (row.removeFromLeft (column).withTrimmedRight (16));
        row.removeFromLeft (2);
        releaseName.setBounds (row.removeFromLeft (100));
        release.setBounds (row);
        a.removeFromTop (6);
        row = a.removeFromTop (24).withTrimmedLeft (column);
        midSide.setBounds (row.removeFromLeft (100));
        row.removeFromLeft (6);
        spared.setBounds (row);
    }

    // --- listening, on the shore
    {
        auto t = r.removeFromBottom (32);
        r.removeFromBottom (6);
        playButton.setBounds (t.removeFromLeft (84));
        t.removeFromLeft (14);
        loop.setBounds (t.removeFromLeft (76));
        t.removeFromLeft (18);
        auto blindRow = t;
        heard.setBounds (t.removeFromLeft (250));
        t.removeFromLeft (14);
        equal.setBounds (t.removeFromLeft (142));
        blindButton.setBounds (t.removeFromRight (104));
        heardBlind.setBounds (blindRow.removeFromLeft (270));
        blindRow.removeFromLeft (10);
        saysOriginal.setBounds (blindRow.removeFromLeft (76));
        blindRow.removeFromLeft (6);
        saysMaster.setBounds (blindRow.removeFromLeft (76));
        blindRow.removeFromLeft (16);
        endTest.setBounds (blindRow.removeFromRight (70));
        score.setBounds (blindRow);
    }

    // --- in the sky: the figures, then the mountains, and the lists beside them
    figures = r.removeFromTop (84);
    estimate.setBounds (figures.withTrimmedLeft (560).withTrimmedTop (8));
    r.removeFromTop (6);
    side = r.removeFromRight (404);
    r.removeFromRight (18);
    wave.setBounds (r);
    auto inner = side.reduced (6, 4);
    trackList.setVisible (items.size() > 1);
    if (items.size() > 1)
    {
        trackList.setBounds (inner.removeFromTop (trackList.wantedHeight()));
        inner.removeFromTop (8);
    }
    list.setVisible (! items.empty());
    list.setBounds (inner);
}
}
