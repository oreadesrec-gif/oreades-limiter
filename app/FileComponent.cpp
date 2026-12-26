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

void WaveView::mouseDown (const juce::MouseEvent&) { dragFrom = from; }

void WaveView::mouseDrag (const juce::MouseEvent& e)
{
    if (file == nullptr || getWidth() <= 0) return;
    setView (dragFrom - span * e.getDistanceFromDragStartX() / (double) getWidth(), span);
}

/** Lowest and highest value of everything that falls on each pixel. */
void WaveView::gather()
{
    stale = false;
    const auto w = (size_t) juce::jmax (0, getWidth());
    for (auto* v : { &fileLow, &fileHigh, &masterLow, &masterHigh, &clipTop, &bandTop, &wideTop }) v->assign (w, 0.0f);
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
    if (result == nullptr) return;
    fill (result->low, result->high, result->bucket / file->rate, masterLow, masterHigh);
    std::vector<float> unused (w);
    const double stepSeconds = result->step / file->rate;
    fill (result->clipCurve, result->clipCurve, stepSeconds, unused, clipTop);
    fill (result->bandCurve, result->bandCurve, stepSeconds, unused, bandTop);
    fill (result->wideCurve, result->wideCurve, stepSeconds, unused, wideTop);
    if (! result->ride.gain.empty())   // the file as it enters the limiter: with its gain ride
        for (size_t x = 0; x < w; ++x)
        {
            const float ride = result->ride.at ((uint64_t) juce::jmax (0.0, (from + span * ((double) x + 0.5) / (double) w) * file->rate));
            fileLow[x] *= ride; fileHigh[x] *= ride;
        }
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
    const float axis = 20.0f, lane = 70.0f, waveHeight = area.getHeight() - axis - lane, centre = 0.5f * waveHeight;
    const float top = 1.06f * juce::jmax (1.0f, filePeak * (float) gain);   // amplitude at the top edge
    const auto yFor = [&] (float v) { return centre - v / top * centre; };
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

    // what each stage took, hanging from the top of its lane
    const float laneTop = waveHeight;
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
        g.fillRect (x0 - 2.0f, 0.0f, juce::jmax (4.0f, x1 - x0 + 4.0f), waveHeight + lane);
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
        g.fillRect (x, 0.0f, 1.0f, waveHeight + lane);
        const int minutes = (int) (t / 60.0);
        const double seconds = t - 60.0 * minutes;
        g.setColour (dim);
        g.drawText (juce::String (minutes) + ":" + (tick < 1.0 ? juce::String (seconds, tick < 0.01 ? 3 : 2).paddedLeft ('0', tick < 0.01 ? 6 : 5) : juce::String ((int) std::lround (seconds)).paddedLeft ('0', 2)),
                    juce::Rectangle<float> (x + 4.0f, waveHeight + lane + 3.0f, 80.0f, 14.0f), juce::Justification::centredLeft);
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
FileComponent::FileComponent()
{
    setLookAndFeel (&look);
    addAndMakeVisible (wave);
    addAndMakeVisible (list);
    list.onChoose = [this] (const Event& e) { wave.showEvent (e); };

    const char* names[] { "Gain", "Clip", "Ceiling", "Selectivity" };
    const char* hints[] { "Drive into the ceiling", "Short peaks only", "Maximum true peak", "Wideband to targeted" };
    const char* tips[] { "Gain applied before the limiter.",
                         "Clips the top of short peaks before the limiter, by this depth at most and never below the ceiling. A peak that lasts (a held low note, a voice) is left to the limiter: clipping it would chop whatever sits on it. At 0 dB nothing is clipped.",
                         "The true peak the master never passes. Drawn as two lines on the waveform: what stands over them is what the limiter will work on.",
                         "0%: a wideband limiter. 100%: the bands that make a peak take all the reduction they can, 6 dB at most each." };
    const double ranges[][4] { { 0.0, 18.0, 0.1, 0.0 }, { 0.0, 6.0, 0.1, 0.0 }, { -6.0, 0.0, 0.1, -1.0 }, { 0.0, 100.0, 1.0, 60.0 } };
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
    writeDelta.setButtonText ("Delta file");
    writeDelta.setTooltip ("Also writes what the limiter removed, as a file next to the master: master + delta = the file with its gain.");
    for (auto* b : { &midSide, &rangeOn, &writeDelta })
    {
        b->onClick = [this] { settingsChanged(); };
        addAndMakeVisible (b);
    }

    openButton.onClick = [this] { choose(); };
    processButton.onClick = [this] { process(); };
    processButton.setTooltip ("Renders the master next to the file, with a report of what the limiter did.");
    for (auto* b : { &openButton, &processButton })
    {
        b->setColour (juce::TextButton::buttonColourId, line);
        b->setColour (juce::TextButton::textColourOffId, text);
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

    progress.setColour (juce::ProgressBar::backgroundColourId, field);
    progress.setColour (juce::ProgressBar::foregroundColourId, music);
    progress.setPercentageDisplay (false);
    addChildComponent (progress);

    fileLabel.setText ("No file", juce::dontSendNotification);
    settingsChanged();
    setSize (1280, 800);
    startTimerHz (30);
}

FileComponent::~FileComponent()
{
    stopTimer();
    stopJob();
    for (auto& k : knobs) k.slider.setLookAndFeel (nullptr);
    for (auto* s : { &softness, &spared, &range }) s->setLookAndFeel (nullptr);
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
    s.rangeFromQuiet = rangeFrom.index() == 0 ? 1.0 : rangeFrom.index() == 1 ? 0.5 : 0.0;
    return s;
}

juce::File FileComponent::masterFile() const { return file.getSiblingFile (file.getFileNameWithoutExtension() + ".master.wav"); }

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
    wave.setLevels (s.gain, s.ceiling);
    if (hasResult && job == nullptr)
    {
        hasResult = false;
        wave.setResult (nullptr);
        list.setEvents ({}, false);
        status.setText ("Settings changed: press Process to render again.", juce::dontSendNotification);
    }
    showFigures();
}

void FileComponent::showFigures()
{
    const auto put = [] (juce::Label& l, double v, const char* unit, int decimals = 1)
    {
        l.setText (v <= -99.0 ? utf8 ("\xe2\x80\x93") : dbText (v, decimals) + " " + unit, juce::dontSendNotification);
    };
    put (figures[1][1], hasFile ? analysis.truePeak : -100.0, "dBTP", 2);
    put (figures[2][1], hasFile ? analysis.integrated : -100.0, "LUFS");
    put (figures[3][1], hasFile ? analysis.range : -100.0, "LU");
    put (figures[1][2], hasResult ? result.peakOut : -100.0, "dBTP", 2);
    put (figures[2][2], hasResult ? result.lufsOut : -100.0, "LUFS");
    put (figures[3][2], hasResult ? result.rangeOut : -100.0, "LU");

    juce::String text;
    if (hasFile && hasResult)
    {
        text << list.size() << (list.size() == 1 ? " place" : " places") << " where the limiter worked, " << duration (result.active) << " in all. "
             << juce::String (result.changed * 100.0, result.changed < 0.01 ? 3 : 1) << "% of the samples changed.";
        if (result.lufsOut > -70.0 && result.lufsDriven > -70.0) text << " Loudness taken: " << juce::String (result.lufsDriven - result.lufsOut, 2) << " LU.";
        if (! result.ride.gain.empty()) text << " Gain ride: up " << juce::String (result.ride.up, 1) << " dB, down " << juce::String (-result.ride.down, 1) << " dB at most.";
    }
    else if (hasFile)
    {
        const auto s = settings();
        const auto e = offline::estimate (analysis, s.gain, s.ceiling);
        if (e.peaks == 0) text = "At this gain nothing passes the ceiling: the master would be the file, bit for bit.";
        else text << "At this gain: " << e.peaks << (e.peaks == 1 ? " peak" : " peaks") << " over the ceiling, " << duration (e.seconds) << " in all, the longest "
                  << duration (e.longest) << ", the highest " << juce::String (e.highest, 1) << " dB over.";
    }
    estimate.setText (text, juce::dontSendNotification);
    processButton.setEnabled (hasFile && job == nullptr);
}

void FileComponent::choose()
{
    chooser = std::make_unique<juce::FileChooser> ("Open a WAV file", file.existsAsFile() ? file.getParentDirectory() : juce::File(), "*.wav");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& c) { if (c.getResult().existsAsFile()) open (c.getResult()); });
}

bool FileComponent::isInterestedInFileDrag (const juce::StringArray& files) { return files.size() == 1 && files[0].endsWithIgnoreCase (".wav"); }
void FileComponent::filesDropped (const juce::StringArray& files, int, int) { if (files.size() > 0) open (juce::File (files[0])); }

void FileComponent::open (const juce::File& f)
{
    stopJob();
    file = f;
    hasFile = hasResult = false;
    wave.setResult (nullptr);
    wave.setFile (nullptr);
    list.setEvents ({}, false);
    fileLabel.setText (f.getFileName(), juce::dontSendNotification);
    status.setText ("Reading the file...", juce::dontSendNotification);
    showFigures();

    job = std::make_unique<Job>();
    progress.setVisible (true);
    job->thread = std::thread ([j = job.get(), path = toPath (f)]
    {
        j->error = offline::analyse (path, j->analysis, &j->progress);
        j->finished = true;
    });
}

void FileComponent::process()
{
    if (! hasFile || job != nullptr) return;
    hasResult = false;
    wave.setResult (nullptr);
    list.setEvents ({}, false);
    status.setText ("Processing...", juce::dontSendNotification);

    job = std::make_unique<Job>();
    job->rendering = true;
    job->settings = settings();
    job->analysis = analysis;
    job->master = masterFile();
    if (writeDelta.getToggleState()) job->delta = file.getSiblingFile (file.getFileNameWithoutExtension() + ".delta.wav");
    progress.setVisible (true);
    showFigures();
    job->thread = std::thread ([j = job.get(), input = toPath (file), name = file.getFileName().toStdString()]
    {
        const auto delta = j->delta == juce::File() ? offline::fs::path() : toPath (j->delta);
        j->error = offline::process (input, toPath (j->master), delta, j->settings, j->analysis, j->result, &j->progress);
        if (j->error.empty())   // the report, next to the master: what was done, and with which settings
            j->master.withFileExtension ("txt").replaceWithText (juce::String::fromUTF8 (
                offline::describe (name, j->master.getFileName().toStdString(), j->delta == juce::File() ? std::string() : j->delta.getFileName().toStdString(),
                                   j->settings, j->analysis, j->result, 1000000).c_str()));
        j->finished = true;
    });
}

void FileComponent::poll()
{
    if (job == nullptr) return;
    progressShown = job->progress.done;
    if (! job->finished) return;
    job->thread.join();
    const auto done = std::move (job);
    progress.setVisible (false);

    if (! done->error.empty())
        status.setText (juce::String (done->rendering ? "Not rendered: " : "Not read: ") + juce::String::fromUTF8 (done->error.c_str()), juce::dontSendNotification);
    else if (! done->rendering)
    {
        analysis = std::move (done->analysis);
        hasFile = true;
        wave.setFile (&analysis);
        fileLabel.setText (file.getFileName() + "     " + juce::String (analysis.rate / 1000.0, 1) + " kHz, " + juce::String (analysis.bits) + "-bit" + (analysis.isFloat ? " float, " : ", ")
                           + (analysis.channels == 1 ? "mono, " : "stereo, ") + juce::String (offline::length (analysis.seconds())), juce::dontSendNotification);
        status.setText ("Set the gain and the ceiling, then press Process.", juce::dontSendNotification);
    }
    else
    {
        result = std::move (done->result);
        hasResult = true;
        wave.setResult (&result);
        list.setEvents (result.events, done->settings.midSide);
        juce::String text = "Written: " + done->master.getFileName() + " and its report";
        if (done->delta != juce::File()) text << ", " << done->delta.getFileName();
        text << "  (" << juce::roundToInt (result.speed) << " times real time)";
        if (done->settings.range > 0.0 && result.rangeOut > done->settings.range + 0.005)
            text = "The loudness range target is NOT reached: gain moves this slow cannot do it on this file.";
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
    head.removeFromLeft (210);
    fileLabel.setBounds (head.withTrimmedRight (16));

    auto foot = r.removeFromBottom (150);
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
    auto first = action.removeFromTop (24);
    rangeOn.setBounds (first.removeFromLeft (140));
    first.removeFromLeft (8);
    range.setBounds (first);
    action.removeFromTop (8);
    rangeFrom.setBounds (action.removeFromTop (24));
    action.removeFromTop (12);
    auto second = action.removeFromTop (34);
    processButton.setBounds (second.removeFromRight (150));
    writeDelta.setBounds (second.removeFromLeft (110).withSizeKeepingCentre (110, 24));
    action.removeFromTop (8);
    progress.setBounds (action.removeFromTop (8));

    auto bar = r.removeFromBottom (24);
    status.setBounds (bar);
    r.removeFromBottom (4);

    auto panel = r.removeFromRight (404);
    r.removeFromRight (16);
    wave.setBounds (r);
    for (int row = 0; row < 4; ++row)
    {
        auto line = panel.removeFromTop (row == 0 ? 20 : 28);
        figures[row][0].setBounds (line.removeFromLeft (118));
        figures[row][1].setBounds (line.removeFromLeft (line.getWidth() / 2).withTrimmedRight (8));
        figures[row][2].setBounds (line.withTrimmedRight (4));
    }
    panel.removeFromTop (10);
    estimate.setBounds (panel.removeFromTop (52));
    panel.removeFromTop (6);
    list.setBounds (panel);
}
}
