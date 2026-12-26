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

juce::String dbText (double v, int decimals = 1) { return v <= -99.0 ? utf8 ("\xe2\x80\x93") : number ((float) v, decimals); }
juce::String reduction (float dB) { return dB < 0.005f ? utf8 ("\xe2\x80\x93") : number (dB) + " dB"; }
juce::String hz (float f) { return f < 1000.0f ? juce::String (juce::roundToInt (f / 10.0f) * 10) + " Hz" : number (f / 1000.0f) + " kHz"; }
juce::String duration (double seconds) { return seconds < 1.0 ? juce::String (juce::roundToInt (seconds * 1000.0)) + " ms" : number ((float) seconds) + " s"; }
}

//==============================================================================
Choices::Choices (juce::StringArray names, juce::StringArray tips)
{
    for (int i = 0; i < names.size(); ++i)
    {
        auto* b = buttons.add (new Choice (names[i]));
        b->setTooltip (tips[i]);
        b->setClickingTogglesState (true);
        b->setRadioGroupId (1);
        b->setToggleState (i == 0, juce::dontSendNotification);
        b->onClick = [this, i, b] { if (b->getToggleState() && chosen != i) { chosen = i; if (onChange) onChange(); } };
        addAndMakeVisible (b);
    }
}

void Choices::setIndex (int i)
{
    chosen = juce::jlimit (0, buttons.size() - 1, i);
    for (int k = 0; k < buttons.size(); ++k) buttons[k]->setToggleState (k == chosen, juce::dontSendNotification);
}

void Choices::paint (juce::Graphics& g)
{
    g.setColour (field);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 5.0f);
}

void Choices::resized()
{
    auto r = getLocalBounds().reduced (2);
    const int w = r.getWidth() / juce::jmax (1, buttons.size());
    for (auto* b : buttons) b->setBounds (r.removeFromLeft (w));
}

void Choices::Choice::paintButton (juce::Graphics& g, bool over, bool)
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

void WaveView::paint (juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat();
    g.setColour (field);
    g.fillRoundedRectangle (area, 6.0f);
    if (file == nullptr)
    {
        g.setColour (dim);
        g.setFont (font (16.0f, 500));
        g.drawText ("Drop a WAV file here, or press Open", getLocalBounds(), juce::Justification::centred);
        return;
    }
    if (stale) gather();
    juce::Path rounded;
    rounded.addRoundedRectangle (area, 6.0f);
    g.saveState();
    g.reduceClipRegion (rounded);

    const int w = getWidth();
    const float axis = 20.0f, lane = 70.0f, rideLane = ride.gain.empty() ? 0.0f : 58.0f;
    const float waveHeight = area.getHeight() - axis - lane - rideLane, centre = rideLane + 0.5f * waveHeight, bottom = rideLane + waveHeight + lane;
    const float top = 1.06f * juce::jmax (1.0f, juce::jmax (filePeak, riddenPeak) * (float) gain);   // amplitude at the top edge
    const auto yFor = [&] (float v) { return centre - v / top * 0.5f * waveHeight; };
    const auto g1 = (float) gain, level = (float) ceiling;

    // the file with its gain; what stands over the ceiling in the colour of what is removed
    for (int x = 0; x < w; ++x)
    {
        const float lo = fileLow[(size_t) x] * g1, hi = fileHigh[(size_t) x] * g1;
        g.setColour (music.withAlpha (result != nullptr ? 0.38f : 0.85f));
        g.fillRect ((float) x, yFor (hi), 1.0f, juce::jmax (1.0f, yFor (lo) - yFor (hi)));
        g.setColour (ui::cut);
        if (hi > level) g.fillRect ((float) x, yFor (hi), 1.0f, yFor (level) - yFor (hi));
        if (lo < -level) g.fillRect ((float) x, yFor (-level), 1.0f, yFor (lo) - yFor (-level));
    }
    if (result != nullptr)
    {
        g.setColour (music.brighter (0.2f));
        for (int x = 0; x < w; ++x)
            g.fillRect ((float) x, yFor (masterHigh[(size_t) x]), 1.0f, juce::jmax (1.0f, yFor (masterLow[(size_t) x]) - yFor (masterHigh[(size_t) x])));
    }
    g.setColour (ui::cut.withAlpha (0.9f));
    for (float v : { level, -level }) g.fillRect (0.0f, yFor (v), (float) w, 1.0f);
    g.setFont (font (11.5f, 500));
    g.drawText (number ((float) (20.0 * std::log10 (ceiling))) + " dBTP", juce::Rectangle<float> ((float) w - 96.0f, yFor (level) - 16.0f, 90.0f, 14.0f), juce::Justification::centredRight);

    // the slow gain, above the waveform: up is louder
    if (rideLane > 0.0f)
    {
        float most = 6.0f; bool down = false;
        for (float v : ride.gain) { const float d = 20.0f * std::log10 (juce::jmax (1.0e-4f, v)); most = juce::jmax (most, std::abs (d)); down |= d < -0.05f; }
        const float zero = down ? 0.5f * rideLane : rideLane - 6.0f, scale = (zero - 8.0f) / most;
        g.setColour (bg.withAlpha (0.55f));
        g.fillRect (0.0f, 0.0f, (float) w, rideLane);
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
        g.setColour (line.brighter (0.3f));
        g.fillRect (0.0f, zero, (float) w, 1.0f);
        g.setColour (raised);
        g.strokePath (curve, juce::PathStrokeType (1.6f));
        g.setFont (font (11.5f, 500));
        g.drawText ("Gain ride", juce::Rectangle<float> (10.0f, 4.0f, 90.0f, 14.0f), juce::Justification::centredLeft);
        g.drawText ("+" + juce::String (most, 1) + " dB", juce::Rectangle<float> ((float) w - 70.0f, 4.0f, 64.0f, 14.0f), juce::Justification::centredRight);
    }

    // what each stage took, hanging from the top of its lane
    const float laneTop = rideLane + waveHeight;
    g.setColour (bg.withAlpha (0.55f));
    g.fillRect (0.0f, laneTop, (float) w, lane);
    if (result != nullptr)
    {
        const auto bar = [&] (const std::vector<float>& values, juce::Colour c)
        {
            g.setColour (c);
            for (int x = 0; x < w; ++x)
                if (values[(size_t) x] > 0.005f) g.fillRect ((float) x, laneTop, 1.0f, juce::jmax (1.0f, (lane - 16.0f) * juce::jmin (values[(size_t) x], kCutRange) / kCutRange));
        };
        bar (bandTop, ui::cut.withAlpha (0.85f));
        bar (wideTop, wide.withAlpha (0.8f));
        bar (clipTop, clipped.withAlpha (0.8f));
    }
    g.setFont (font (11.5f, 500));
    auto legend = juce::Rectangle<float> (10.0f, laneTop + lane - 17.0f, 400.0f, 15.0f);
    g.setColour (ui::cut);   g.drawText ("Targeted bands", legend.removeFromLeft (112.0f), juce::Justification::centredLeft);
    g.setColour (wide);      g.drawText ("Wideband", legend.removeFromLeft (76.0f), juce::Justification::centredLeft);
    g.setColour (clipped);   g.drawText ("Clip", legend.removeFromLeft (50.0f), juce::Justification::centredLeft);
    g.setColour (dim);
    g.drawText (number (-kCutRange, 0) + " dB", juce::Rectangle<float> ((float) w - 70.0f, laneTop + lane - 17.0f, 64.0f, 15.0f), juce::Justification::centredRight);

    if (selected)
    {
        const float x0 = (float) ((selectedFrom - from) / span * w), x1 = (float) ((selectedFrom + selectedLength - from) / span * w);
        g.setColour (ui::text.withAlpha (0.10f));
        g.fillRect (x0 - 2.0f, 0.0f, juce::jmax (4.0f, x1 - x0 + 4.0f), bottom);
    }

    if (playedAt >= from && playedAt <= from + span)
    {
        g.setColour (ui::text);
        g.fillRect ((float) ((playedAt - from) / span * w) - 0.5f, 0.0f, 1.5f, bottom);
    }

    // time
    static const double steps[] { 0.001, 0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1, 2, 5, 10, 20, 30, 60, 120, 300, 600, 1200 };
    double tick = steps[std::size (steps) - 1];
    for (double s : steps) if (span / s <= 10.0) { tick = s; break; }
    g.setFont (font (11.0f));
    for (double t = std::ceil (from / tick) * tick; t < from + span; t += tick)
    {
        const float x = (float) ((t - from) / span * w);
        g.setColour (line.withAlpha (0.7f));
        g.fillRect (x, 0.0f, 1.0f, bottom);
        const int minutes = (int) (t / 60.0);
        const double seconds = t - 60.0 * minutes;
        g.setColour (dim);
        g.drawText (juce::String (minutes) + ":" + (tick < 1.0 ? juce::String (seconds, tick < 0.01 ? 3 : 2).paddedLeft ('0', tick < 0.01 ? 6 : 5) : juce::String ((int) std::lround (seconds)).paddedLeft ('0', 2)),
                    juce::Rectangle<float> (x + 4.0f, bottom + 3.0f, 80.0f, 14.0f), juce::Justification::centredLeft);
    }
    g.restoreState();
}

//==============================================================================
EventList::EventList()
{
    auto& h = table.getHeader();
    const int flags = juce::TableHeaderComponent::visible | juce::TableHeaderComponent::sortable;
    h.addColumn ("Time", 1, 74, 30, -1, flags);
    h.addColumn ("Length", 2, 58, 30, -1, flags);
    h.addColumn ("Over", 3, 52, 30, -1, flags);
    h.addColumn ("Clip", 4, 52, 30, -1, flags);
    h.addColumn ("Bands", 5, 52, 30, -1, flags);
    h.addColumn ("At", 6, 62, 30, -1, flags);
    h.addColumn ("Wide", 7, 52, 30, -1, flags);
    h.setSortColumnId (1, true);
    h.setColour (juce::TableHeaderComponent::backgroundColourId, field);
    h.setColour (juce::TableHeaderComponent::textColourId, dim);
    h.setColour (juce::TableHeaderComponent::outlineColourId, line);
    h.setColour (juce::TableHeaderComponent::highlightColourId, line);
    table.setHeaderHeight (24);
    table.setRowHeight (22);
    table.setColour (juce::ListBox::backgroundColourId, field);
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
    if (rowIsSelected) g.fillAll (line.brighter (0.15f));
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
    g.setColour (column == 1 ? ui::text : column == 4 ? clipped : column == 5 || column == 6 ? ui::cut : column == 7 ? wide : dim);
    g.setFont (font (12.5f, column == 1 ? 500 : 400));
    g.drawText (text, 6, 0, width - 8, height, juce::Justification::centredLeft);
}

//==============================================================================
namespace
{
// Where the figures of the track list start, from the right.
constexpr int kColumns[] { 330, 248, 166, 84 };
const char* const kColumnNames[] { "Original", "Master", "True peak", "Range" };
}

TrackList::TrackList (const std::vector<Item>& all) : items (all)
{
    list.setRowHeight (kRow);
    list.setColour (juce::ListBox::backgroundColourId, field);
    list.setColour (juce::ListBox::outlineColourId, juce::Colours::transparentBlack);
    addAndMakeVisible (list);
}

void TrackList::paint (juce::Graphics& g)
{
    g.setColour (dim);
    g.setFont (font (11.5f));
    g.drawText ("Track", 6, 0, 200, kHead, juce::Justification::centredLeft);
    for (int c = 0; c < 4; ++c) g.drawText (kColumnNames[c], getWidth() - kColumns[c], 0, 74, kHead, juce::Justification::centredRight);
}

void TrackList::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool rowIsSelected)
{
    if (row < 0 || row >= (int) items.size()) return;
    const auto& it = items[(size_t) row];
    if (rowIsSelected) g.fillAll (line.brighter (0.15f));
    g.setColour (text);
    g.setFont (font (12.5f, 500));
    g.drawText (juce::String (row + 1) + "   " + it.file.getFileNameWithoutExtension(), 6, 0, width - kColumns[0] - 6, height, juce::Justification::centredLeft);
    const juce::String none = utf8 ("\xe2\x80\x93");
    const juce::String values[] { it.analysis != nullptr ? dbText (it.analysis->integrated) + " LUFS" : none,
                                  it.result != nullptr ? dbText (it.result->lufsOut) + " LUFS" : none,
                                  it.result != nullptr ? dbText (it.result->peakOut) + " dBTP" : none,
                                  it.result != nullptr ? dbText (it.result->rangeOut) + " LU" : it.analysis != nullptr ? dbText (it.analysis->range) + " LU" : none };
    for (int c = 0; c < 4; ++c)
    {
        g.setColour (c == 1 ? text : dim);
        g.setFont (font (12.5f, c == 1 ? 500 : 400));
        g.drawText (values[c], width - kColumns[c], 0, 74, height, juce::Justification::centredRight);
    }
}

//==============================================================================
FileComponent::FileComponent (bool withAudio) : audioWanted (withAudio)
{
    setLookAndFeel (&look);
    setWantsKeyboardFocus (true);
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

    const char* names[] { "Gain", "Clip", "Ceiling", "Selectivity" };
    const char* hints[] { "Drive into the ceiling", "Short peaks only", "Maximum true peak", "Wideband to targeted" };
    const char* tips[] { "Gain applied before the limiter, the same for every file.",
                         "Clips the top of short peaks before the limiter, by this depth at most and never below the ceiling. A peak that lasts (a held low note, a voice) is left to the limiter: clipping it would chop whatever sits on it. At 0 dB nothing is clipped.",
                         "The true peak the master never passes. Drawn as two lines on the waveform: what stands over them is what the limiter will work on.",
                         "0%: a wideband limiter. 100%: the bands that make a peak take all the reduction they can, 6 dB at most each." };
    const double ranges[][4] { { -12.0, 18.0, 0.1, 0.0 }, { 0.0, 6.0, 0.1, 0.0 }, { -6.0, 0.0, 0.1, -1.0 }, { 0.0, 100.0, 1.0, 60.0 } };
    for (size_t i = 0; i < knobs.size(); ++i)
    {
        auto& k = knobs[i];
        const bool percent = i == 3;
        k.slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        k.slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 110, 34);
        k.slider.setRange (ranges[i][0], ranges[i][1], ranges[i][2]);
        k.slider.setDoubleClickReturnValue (true, ranges[i][3]);
        k.slider.textFromValueFunction = [percent] (double v) { return juce::String (std::abs (v) < 0.05 ? 0.0 : v, percent ? 0 : 1) + (percent ? "%" : " dB"); };
        k.slider.valueFromTextFunction = [] (const juce::String& s) { return s.replaceCharacter (',', '.').retainCharacters ("0123456789.-").getDoubleValue(); };
        k.slider.setValue (ranges[i][3], juce::dontSendNotification);
        k.slider.updateText();
        k.slider.setTitle (names[i]);
        k.slider.setTooltip (tips[i]);
        k.slider.setLookAndFeel (&look);
        k.slider.onValueChange = [this] { settingsChanged(); };
        k.name.setText (names[i], juce::dontSendNotification);
        k.name.setFont (font (14.0f, 600));
        k.name.setColour (juce::Label::textColourId, text);
        k.hint.setText (hints[i], juce::dontSendNotification);
        k.hint.setFont (font (12.0f));
        k.hint.setColour (juce::Label::textColourId, dim);
        for (auto* l : { &k.name, &k.hint }) { l->setBorderSize ({ 0, 0, 0, 0 }); l->setInterceptsMouseClicks (false, false); }
        addAndMakeVisible (k.slider);
        addAndMakeVisible (k.name);
        addAndMakeVisible (k.hint);
    }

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
        s.setLookAndFeel (&look);
        s.onValueChange = [this] { settingsChanged(); };
        addAndMakeVisible (s);
    };
    fine (softness, 0.0, 100.0, 0.0, 46, "0%: hard clip. Higher, the corner becomes a curve that starts under the clip level, with fewer high harmonics. The peak ends at the same height.",
          [] (double v) { return juce::String (juce::roundToInt (v)) + "%"; });
    fine (spared, -100.0, 100.0, 0.0, 80, "In Mid/Side, protects the mid or the side: at 100% the bands leave it alone and the other part takes the reduction. Double-click: neutral.",
          [] (double v) { return std::abs (v) < 0.5 ? juce::String ("Neutral") : juce::String (v > 0.0 ? "Side " : "Mid ") + juce::String (juce::roundToInt (std::abs (v))) + "%"; });
    fine (range, 6.0, 30.0, 20.0, 52, "The loudness range (EBU Tech 3342) the master must stay within. The whole file is read first, then a slow gain ride is applied before the limiter, and the result is measured.",
          [] (double v) { return juce::String (juce::roundToInt (v)) + " LU"; });
    fine (loudness, -30.0, -8.0, -16.0, 66, "The integrated loudness wanted, all the files taken together. The one gain that gives it is found by rendering and measuring; the levels between the tracks stay as they are.",
          [] (double v) { return juce::String (v, 1) + " LUFS"; });
    loudness.setRange (-30.0, -8.0, 0.5);
    loudness.valueFromTextFunction = [] (const juce::String& t) { return -std::abs (t.replaceCharacter (',', '.').retainCharacters ("0123456789.-").getDoubleValue()); };
    loudness.updateText();

    for (auto* l : { &softnessName, &releaseName })
    {
        l->setFont (font (12.5f, 500));
        l->setColour (juce::Label::textColourId, dim);
        l->setBorderSize ({ 0, 0, 0, 0 });
        l->setInterceptsMouseClicks (false, false);
        addAndMakeVisible (l);
    }
    softnessName.setText ("Softness", juce::dontSendNotification);
    releaseName.setText ("Release", juce::dontSendNotification);
    release.setIndex (1);
    release.onChange = [this] { settingsChanged(); };
    rangeFrom.onChange = [this] { settingsChanged(); };
    addAndMakeVisible (release);
    addAndMakeVisible (rangeFrom);

    midSide.setButtonText ("Mid/Side");
    midSide.setTooltip ("The mid and the side of each band each lose their own share of a peak, instead of going down together. A peak made by the mid leaves the side untouched. No effect at 0% selectivity.");
    rangeOn.setButtonText ("Loudness range");
    rangeOn.setTooltip ("Brings the loudness range of the master within the value next to it.");
    {
        const char* liftTips[] { "The most a passage is raised.",
                                 "The loudness under which a passage is quiet. Louder ones are never touched: the gain is back at zero before they start. Set from the file when it is opened.",
                                 "How much of the distance to that loudness is made up. 100%: quiet passages are brought up to it, as far as the first setting allows. Lower: they keep more of the differences between them.",
                                 "The loudness under which there is only the room, or the end of a reverberation. The gain is held there instead of rising. Set from the file when it is opened.",
                                 "How long a move of the gain takes. A quiet passage shorter than this is left as it is." };
        const double limits[][4] { { 0.5, 12.0, 0.5, 6.0 }, { -50.0, -10.0, 1.0, -28.0 }, { 0.0, 100.0, 5.0, 50.0 }, { -80.0, -30.0, 1.0, -55.0 }, { 2.0, 20.0, 1.0, 6.0 } };
        const std::function<juce::String (double)> texts[] { [] (double v) { return "up to " + juce::String (v, 1) + " dB"; }, [] (double v) { return "under " + juce::String (juce::roundToInt (v)) + " LUFS"; },
                                                             [] (double v) { return "strength " + juce::String (juce::roundToInt (v)) + "%"; }, [] (double v) { return "room " + juce::String (juce::roundToInt (v)) + " LUFS"; },
                                                             [] (double v) { return "over " + juce::String (juce::roundToInt (v)) + " s"; } };
        for (size_t i = 0; i < lift.size(); ++i)
        {
            fine (lift[i], limits[i][0], limits[i][1], limits[i][3], 104, liftTips[i], texts[i]);
            lift[i].setRange (limits[i][0], limits[i][1], limits[i][2]);
            const bool negative = limits[i][1] < 0.0;
            lift[i].valueFromTextFunction = [negative] (const juce::String& t) { const double v = std::abs (t.replaceCharacter (',', '.').retainCharacters ("0123456789.").getDoubleValue()); return negative ? -v : v; };
            lift[i].setValue (limits[i][3], juce::dontSendNotification);
            lift[i].updateText();
        }
    }
    liftOn.setButtonText ("Raise quiet passages");
    liftOn.setTooltip ("A slow gain ahead of the limiter that raises the quiet passages and leaves the loud ones untouched. The curve is drawn above the waveform as you set it.");
    loudnessOn.setButtonText ("Loudness");
    loudnessOn.setTooltip ("Finds the gain that gives the loudness next to it, instead of taking the Gain knob. One gain for all the files.");
    writeDelta.setButtonText ("Delta file");
    writeDelta.setTooltip ("Also writes what the limiter removed, as a file next to the master: master + delta = the file with its gain.");
    for (auto* b : { &midSide, &rangeOn, &loudnessOn, &liftOn, &writeDelta })
    {
        b->onClick = [this] { settingsChanged(); };
        addAndMakeVisible (b);
    }

    openButton.onClick = [this] { choose(); };
    processButton.onClick = [this] { process(); };
    suggestButton.onClick = [this] { takeSuggestion(); };
    audioButton.onClick = [this] { chooseAudio(); };
    playButton.onClick = [this] { togglePlay(); };
    blindButton.onClick = [this] { startBlindTest (true); };
    endTest.onClick = [this] { startBlindTest (false); };
    saysOriginal.onClick = [this] { answer (false); };
    saysMaster.onClick = [this] { answer (true); };
    openButton.setTooltip ("One WAV file, or several for an album.");
    audioButton.setTooltip ("The audio output used for listening.");
    suggestButton.setTooltip ("Sets the gain and the ceiling to a place to start from: the most gain at which no peak is more than 3 dB over the ceiling, and the file is over it for less than half a percent of its length. The ceiling is -1 dBTP, or -2 when the master would be louder than -14 LUFS.");
    blindButton.setTooltip ("X is the original or the master, drawn at random. Say which, as many times as you like: the score tells whether the difference can be heard.");
    processButton.setTooltip ("Renders the master next to each file, with a report of what the limiter did.");
    for (auto* b : { &openButton, &audioButton, &processButton, &suggestButton, &playButton, &blindButton, &saysOriginal, &saysMaster, &endTest })
    {
        b->setColour (juce::TextButton::buttonColourId, line);
        b->setColour (juce::TextButton::textColourOffId, text);
        b->setWantsKeyboardFocus (false);
        addAndMakeVisible (b);
    }
    processButton.setColour (juce::TextButton::buttonColourId, wide);
    processButton.setColour (juce::TextButton::textColourOffId, bg);

    const auto plain = [this] (juce::Label& l, float size, int weight, juce::Colour c, juce::Justification j)
    {
        l.setFont (font (size, weight));
        l.setColour (juce::Label::textColourId, c);
        l.setJustificationType (j);
        l.setBorderSize ({ 0, 0, 0, 0 });
        l.setMinimumHorizontalScale (1.0f);
        addAndMakeVisible (l);
    };
    plain (fileLabel, 13.5f, 500, dim, juce::Justification::centredLeft);
    plain (status, 12.5f, 500, dim, juce::Justification::centredLeft);
    plain (estimate, 12.5f, 400, dim, juce::Justification::topLeft);
    const char* rows[] { "", "True peak", "Integrated", "Loudness range" };
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 3; ++c)
            plain (figures[r][c], r == 0 || c == 0 ? 12.0f : 17.0f, r == 0 || c == 0 ? 400 : 500, r == 0 || c == 0 ? dim : text, c == 0 ? juce::Justification::centredLeft : juce::Justification::centredRight);
    for (int r = 0; r < 4; ++r) figures[r][0].setText (rows[r], juce::dontSendNotification);
    figures[0][1].setText ("Original", juce::dontSendNotification);
    figures[0][2].setText ("Master", juce::dontSendNotification);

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
    plain (score, 12.5f, 500, text, juce::Justification::centredLeft);

    progress.setColour (juce::ProgressBar::backgroundColourId, field);
    progress.setColour (juce::ProgressBar::foregroundColourId, music);
    progress.setPercentageDisplay (false);
    addChildComponent (progress);

    fileLabel.setText ("No file", juce::dontSendNotification);
    settingsChanged();
    showTransport();
    setSize (1280, 896);
    startTimerHz (30);
}

FileComponent::~FileComponent()
{
    stopTimer();
    devices.removeAudioCallback (&player);
    devices.closeAudioDevice();
    player.setSources ({}, false);
    stopJob();
    for (auto& k : knobs) k.slider.setLookAndFeel (nullptr);
    for (auto* s : { &softness, &spared, &range, &loudness }) s->setLookAndFeel (nullptr);
    for (auto& l : lift) l.setLookAndFeel (nullptr);
    setLookAndFeel (nullptr);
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
    s.gain = knobs[0].slider.getValue();
    s.clip = knobs[1].slider.getValue();
    s.ceiling = knobs[2].slider.getValue();
    s.selectivity = knobs[3].slider.getValue();
    s.softness = softness.getValue();
    s.returnStyle = release.index();
    s.midSide = midSide.getToggleState();
    s.protect = spared.getValue();
    s.range = rangeOn.getToggleState() ? range.getValue() : 0.0;
    s.loudness = loudnessOn.getToggleState() ? loudness.getValue() : 0.0;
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
    loudnessOn.setToggleState (lufs < 0.0, juce::dontSendNotification);
    if (lufs < 0.0) loudness.setValue (lufs, juce::dontSendNotification);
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
}

void FileComponent::takeSuggestion()
{
    if (items.empty() || busy()) return;
    const auto s = offline::suggest (analyses());
    loudnessOn.setToggleState (false, juce::dontSendNotification);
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
    loudness.setEnabled (loudnessOn.getToggleState());
    for (auto& l : lift) l.setEnabled (liftOn.getToggleState());
    planRide();
    knobs[0].slider.setEnabled (! loudnessOn.getToggleState());
    knobs[0].slider.setAlpha (loudnessOn.getToggleState() ? 0.45f : 1.0f);
    knobs[0].hint.setText (loudnessOn.getToggleState() ? "Found from the loudness" : "Drive into the ceiling", juce::dontSendNotification);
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
}

void FileComponent::showFigures()
{
    const auto* a = hasFile() ? items[(size_t) current].analysis.get() : nullptr;
    const auto* r = lastResult();
    const auto put = [] (juce::Label& l, double v, const char* unit, int decimals = 1)
    {
        l.setText (v <= -99.0 ? utf8 ("\xe2\x80\x93") : dbText (v, decimals) + " " + unit, juce::dontSendNotification);
    };
    put (figures[1][1], a != nullptr ? a->truePeak : -100.0, "dBTP", 2);
    put (figures[2][1], a != nullptr ? a->integrated : -100.0, "LUFS");
    put (figures[3][1], a != nullptr ? a->range : -100.0, "LU");
    put (figures[1][2], r != nullptr ? r->peakOut : -100.0, "dBTP", 2);
    put (figures[2][2], r != nullptr ? r->lufsOut : -100.0, "LUFS");
    put (figures[3][2], r != nullptr ? r->rangeOut : -100.0, "LU");

    juce::String text;
    if (r != nullptr)
    {
        text << list.size() << (list.size() == 1 ? " place" : " places") << " where the limiter worked, " << duration (r->active) << " in all. "
             << juce::String (r->changed * 100.0, r->changed < 0.01 ? 3 : 1) << "% of the samples changed.";
        if (r->lufsOut > -70.0 && r->lufsDriven > -70.0) text << " Loudness taken: " << juce::String (r->lufsDriven - r->lufsOut, 2) << " LU.";
        if (r->ride.lift > 0.05) text << " Quiet passages raised by " << juce::String (r->ride.lift, 1) << " dB at most, over " << juce::String (offline::length (r->ride.lifted)) << ".";
        if (r->ride.up > 0.05 || r->ride.down < -0.05) text << " Loudness range: up " << juce::String (r->ride.up, 1) << " dB, down " << juce::String (-r->ride.down, 1) << " dB at most.";
    }
    else if (a != nullptr && ! loudnessOn.getToggleState())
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
    estimate.setText (text, juce::dontSendNotification);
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
            s.master = toPath (masterOf (it.file));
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
    chooser = std::make_unique<juce::FileChooser> ("Open WAV files", hasFile() ? items[(size_t) current].file.getParentDirectory() : juce::File(), "*.wav");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems,
                          [this] (const juce::FileChooser& c) { if (! c.getResults().isEmpty()) open (c.getResults()); });
}

bool FileComponent::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files) if (f.endsWithIgnoreCase (".wav")) return true;
    return false;
}

void FileComponent::filesDropped (const juce::StringArray& files, int, int)
{
    juce::Array<juce::File> wavs;
    for (const auto& f : files) if (f.endsWithIgnoreCase (".wav")) wavs.add (juce::File (f));
    if (! wavs.isEmpty()) open (wavs);
}

/** Several files are an album, in the order of their names. */
void FileComponent::open (const juce::Array<juce::File>& given)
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

    juce::Array<juce::File> files;   // without the results of the others, when a whole folder is dropped
    for (const auto& f : given)
    {
        bool made = false;
        for (const auto& g : given) made |= f == masterOf (g) || f == deltaOf (g);
        if (! made) files.add (f);
    }
    struct ByName { static int compareElements (const juce::File& a, const juce::File& b) { return a.getFileNameWithoutExtension().compareNatural (b.getFileNameWithoutExtension()); } } byName;
    files.sort (byName);
    fileLabel.setText (files.size() == 1 ? files[0].getFileName() : juce::String (files.size()) + " files", juce::dontSendNotification);
    status.setText (files.size() == 1 ? "Reading the file..." : "Reading the files...", juce::dontSendNotification);

    job = std::make_unique<Job>();
    for (const auto& f : files) job->items.push_back ({ f, nullptr, nullptr });
    progress.setVisible (true);
    showTransport();
    showFigures();
    resized();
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
    if (testing) startBlindTest (false);
    for (auto& it : items) it.result = nullptr;
    album = -100.0;
    showTrack (true);       // lets go of the masters: they are about to be written again
    status.setText (loudnessOn.getToggleState() ? "Looking for the gain, by rendering and measuring..." : "Processing...", juce::dontSendNotification);

    job = std::make_unique<Job>();
    job->rendering = true;
    job->settings = settings();
    job->items = items;
    for (const auto& it : items)
    {
        offline::Track t;
        t.input = toPath (it.file);
        t.master = toPath (masterOf (it.file));
        if (writeDelta.getToggleState()) t.delta = toPath (deltaOf (it.file));
        t.file = it.analysis.get();
        job->tracks.push_back (std::move (t));
    }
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
                masterOf (j->items[i].file).withFileExtension ("txt").replaceWithText (juce::String::fromUTF8 (text.c_str()));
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
        if (! items.empty() && ! liftOn.getToggleState())   // where this music is quiet
        {
            const auto quiet = offline::quietOf (analyses());
            lift[1].setValue (quiet.below, juce::dontSendNotification);
            lift[3].setValue (quiet.floor, juce::dontSendNotification);
        }
        resized();
        showTrack (false);
        if (! done->error.empty()) status.setText ("Not read: " + juce::String::fromUTF8 (done->error.c_str()), juce::dontSendNotification);
        else if (! items.empty()) showSuggestion();
    }
    else if (! done->error.empty())
        status.setText ("Not rendered: " + juce::String::fromUTF8 (done->error.c_str()), juce::dontSendNotification);
    else
    {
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
        knobs[0].slider.setValue (done->settings.gain, juce::dontSendNotification);   // the one that was found, if it was looked for
        wave.setLevels (done->settings.gain, done->settings.ceiling);
        showTrack (true);
        juce::String text = items.size() == 1 ? "Written: " + masterOf (items[0].file).getFileName() + " and its report" : "Written: " + juce::String ((int) items.size()) + " masters and their reports, next to the files";
        if (done->settings.loudness < 0.0)
        {
            text = "Gain found: " + juce::String (done->settings.gain, 1) + " dB, for " + juce::String (album, 1) + " LUFS. " + text;
            if (std::abs (album - done->settings.loudness) > 0.15) text = "The loudness wanted is NOT reached: " + juce::String (album, 1) + " LUFS with " + juce::String (done->settings.gain, 1) + " dB, the end of the range.";
        }
        if (! inRange) text = "The loudness range target is NOT reached: gain moves this slow cannot do it on " + juce::String (items.size() == 1 ? "this file." : "every file.");
        status.setText (text, juce::dontSendNotification);
    }
    showFigures();
}

void FileComponent::paint (juce::Graphics& g)
{
    g.fillAll (bg);
    auto head = getLocalBounds().reduced (22, 0).removeFromTop (56);
    g.setColour (text);
    g.setFont (font (18.0f, 600));
    g.drawText ("Oreades File Limiter", head, juce::Justification::centredLeft);
}

void FileComponent::resized()
{
    auto r = getLocalBounds().reduced (22, 0);
    auto head = r.removeFromTop (56);
    openButton.setBounds (head.removeFromRight (96).withSizeKeepingCentre (96, 30));
    head.removeFromRight (8);
    audioButton.setBounds (head.removeFromRight (84).withSizeKeepingCentre (84, 30));
    head.removeFromLeft (210);
    fileLabel.setBounds (head.withTrimmedRight (16));

    auto foot = r.removeFromBottom (176);
    r.removeFromBottom (6);
    auto action = foot.removeFromRight (318);
    foot.removeFromRight (14);
    const int column = foot.getWidth() / (int) knobs.size();
    foot.removeFromTop (14);
    auto lower = foot.withTop (foot.getY() + 88 + 10).withHeight (22);
    for (size_t i = 0; i < knobs.size(); ++i)
    {
        auto& k = knobs[i];
        auto cell = foot.removeFromLeft (column).withHeight (88);
        k.slider.setBounds (cell);
        auto side = cell.withTrimmedLeft (cell.getHeight() + 14);
        k.name.setBounds (side.removeFromTop (22));
        k.hint.setBounds (side.removeFromBottom (18));
        auto under = lower.removeFromLeft (column).withTrimmedRight (10);
        if (i == 1)
        {
            softnessName.setBounds (under.removeFromLeft (58));
            softness.setBounds (under);
        }
        else if (i == 2)
        {
            releaseName.setBounds (under.removeFromLeft (54));
            release.setBounds (under.withWidth (juce::jmin (under.getWidth(), 176)));
        }
        else if (i == 3)
        {
            midSide.setBounds (under.removeFromLeft (98));
            under.removeFromLeft (6);
            spared.setBounds (under);
        }
    }

    action.removeFromTop (14);
    auto level = action.removeFromTop (24);
    loudnessOn.setBounds (level.removeFromLeft (140));
    level.removeFromLeft (8);
    loudness.setBounds (level);
    action.removeFromTop (6);
    auto first = action.removeFromTop (24);
    rangeOn.setBounds (first.removeFromLeft (140));
    first.removeFromLeft (8);
    range.setBounds (first);
    action.removeFromTop (6);
    rangeFrom.setBounds (action.removeFromTop (24));
    action.removeFromTop (12);
    auto second = action.removeFromTop (34);
    processButton.setBounds (second.removeFromRight (112));
    second.removeFromRight (8);
    suggestButton.setBounds (second.removeFromRight (84));
    writeDelta.setBounds (second.removeFromLeft (110).withSizeKeepingCentre (110, 24));
    action.removeFromTop (6);
    progress.setBounds (action.removeFromTop (8));

    auto raise = r.removeFromBottom (24);
    liftOn.setBounds (raise.removeFromLeft (172));
    raise.removeFromLeft (10);
    const int each = raise.getWidth() / (int) lift.size();
    for (auto& l : lift) l.setBounds (raise.removeFromLeft (each).withTrimmedRight (6));
    r.removeFromBottom (6);

    auto bar = r.removeFromBottom (24);
    status.setBounds (bar);
    r.removeFromBottom (4);

    auto panel = r.removeFromRight (404);
    r.removeFromRight (16);
    trackList.setVisible (items.size() > 1);
    if (items.size() > 1)
    {
        trackList.setBounds (r.removeFromTop (trackList.wantedHeight()));
        r.removeFromTop (8);
    }
    {
        auto t = r.removeFromBottom (28);
        r.removeFromBottom (8);
        playButton.setBounds (t.removeFromLeft (70));
        t.removeFromLeft (4);
        loop.setBounds (t.removeFromLeft (76));
        t.removeFromLeft (10);
        auto blindRow = t;
        heard.setBounds (t.removeFromLeft (216));
        t.removeFromLeft (4);
        equal.setBounds (t.removeFromLeft (142));
        blindButton.setBounds (t.removeFromRight (90));
        heardBlind.setBounds (blindRow.removeFromLeft (232));
        blindRow.removeFromLeft (6);
        saysOriginal.setBounds (blindRow.removeFromLeft (64));
        blindRow.removeFromLeft (4);
        saysMaster.setBounds (blindRow.removeFromLeft (64));
        blindRow.removeFromLeft (10);
        endTest.setBounds (blindRow.removeFromRight (56));
        score.setBounds (blindRow);
    }
    wave.setBounds (r);
    for (int row = 0; row < 4; ++row)
    {
        auto line = panel.removeFromTop (row == 0 ? 20 : 28);
        figures[row][0].setBounds (line.removeFromLeft (118));
        figures[row][1].setBounds (line.removeFromLeft (line.getWidth() / 2).withTrimmedRight (8));
        figures[row][2].setBounds (line.withTrimmedRight (4));
    }
    panel.removeFromTop (10);
    estimate.setBounds (panel.removeFromTop (70));
    panel.removeFromTop (6);
    list.setBounds (panel);
}
}
