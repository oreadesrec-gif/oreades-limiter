#pragma once
#include "../src/Look.h"
#include "Player.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include <optional>
#include <thread>

/** The limiter on a whole file, with the file in front of you: what it holds,
    where the limiter will work, and what it did. */
namespace app
{
using limiter::offline::Analysis;
using limiter::offline::Event;
using limiter::offline::Result;
using limiter::offline::Settings;

/** The file over time, in three lanes: its loudness, with the levels that say what
    is quiet and what is only the room; its waveform and the master's, with the
    ceiling; and what each stage took. The levels are set here, by dragging them. */
class WaveView : public juce::Component, public juce::TooltipClient
{
public:
    enum Handle { nothing, quiet, room, top };    // the levels that can be moved
    void setFile (const Analysis*, const limiter::offline::fs::path& = {});      // the path: to draw the signal itself, seen from near
    void setResult (const Result*, const limiter::offline::fs::path& = {});      // null: none, or no longer that of the settings
    void setLevels (double gainDb, double ceilingDb);
    void setRide (const limiter::offline::Ride&);   // the slow gain ahead of the limiter, drawn on the loudness
    void setSelective (bool s) { if (selective != s) { selective = s; redraw(); } }
    void setQuiet (bool shown, double below, double floor);   // LUFS
    void showAll();
    void showEvent (const Event&);
    void clearSelection() { selected = false; redraw(); }
    float horizon() const;                       // where the mountains stand on the water
    float laneTop() const;                       // where the water ends, and the lane of the reductions begins
    float loudnessHeight() const;                // the lane at the top
    float waveTop() const { return loudnessHeight() + 24.0f; }
    bool showsSignal() const noexcept { return near; }   // zoomed in far enough to draw every sample
    void look (double start, double length) { setView (start, length); }
    void paintScale (juce::Graphics&, int width) const;  // the levels, beside the picture
    std::function<void()> onRedraw;
    bool selective = false;                      // the style chosen: what the legend names before there is a result
    static constexpr float kAxis = 22.0f, kLane = 116.0f, kTags = 92.0f;   // kTags: at the right, for the names of the levels
    int across() const { return juce::jmax (1, getWidth() - (int) kTags); }   // of the music
    juce::Rectangle<float> pill (Handle) const;  // what is held to move a level
    juce::Rectangle<float> roomMark() const;     // where the room is heard alone; empty: nowhere, or out of sight
    void enter (Handle, const juce::String&);    // a level that is typed
    juce::String getTooltip() override;
    std::function<void (Handle, double)> onMove; // a level is moved: LUFS or dBTP
    std::function<void()> onRoom;                // the mark of the room is clicked
    std::function<void (const Event&)> onEvent;  // a reduction is clicked
    void select (double start, double length) { selected = true; selectedFrom = start; selectedLength = length; redraw(); }
    void setPlace (double seconds);              // where the playback is; negative: nowhere
    double selectionFrom() const noexcept { return selectedFrom; }
    double selectionLength() const noexcept { return selected ? selectedLength : 0.0; }
    std::function<void (double)> onPlace;        // a click
    std::function<void()> onSelect;              // a stretch drawn with shift held

    void paint (juce::Graphics&) override;
    void resized() override { approach(); stale = true; still = {}; }
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hover = {}; over = nothing; repaint(); }
    void lookAndFeelChanged() override;

private:
    void paintStill (juce::Graphics&);            // all that does not follow the mouse or the playback
    void redraw() { still = {}; repaint(); if (onRedraw) onRedraw(); }
    bool onRoomMark() const { return hover && roomMark().expanded (4.0f).contains (*hover); }
    void paintLoudness (juce::Graphics&);
    void paintMountains (juce::Graphics&);
    void paintSignal (juce::Graphics&);
    void fitLoudness();
    float yLoud (double lufs) const;
    float yWave (double value) const;
    float amplitude() const { return 1.06f * juce::jmax (1.0f, juce::jmax (filePeak, riddenPeak) * (float) gain); }   // at the top edge of the waveform
    double shape (double) const;                  // how high a level stands: the soft ones are given room
    float yOf (Handle) const;
    double valueAt (Handle, float y) const;
    double valueOf (Handle h) const { return h == quiet ? below : h == room ? floor : juce::Decibels::gainToDecibels (ceiling); }
    Handle handleAt (juce::Point<float>, bool pillsOnly = false) const;
    const Event* eventAt (juce::Point<float>) const;
    void moveTo (Handle, double);
    float xOf (double seconds) const { return (float) ((seconds - from) / span * across()); }
    void setView (double newFrom, double newSpan);
    void approach();                              // reads the samples in sight, when there are few enough to be seen
    size_t columnAt (float x) const { return (size_t) juce::jlimit (0, juce::jmax (0, columns - 1), (int) (x * stillScale)); }
    void gather();
    double timeAt (float x) const { return juce::jlimit (0.0, total(), from + span * x / (double) across()); }
    double total() const { return file != nullptr ? juce::jmax (0.001, file->seconds()) : 1.0; }

    const Analysis* file = nullptr;
    const Result* result = nullptr;
    limiter::offline::Ride ride;
    double gain = 1.0, ceiling = 0.891, from = 0.0, span = 1.0, dragFrom = 0.0;
    float filePeak = 1.0f, riddenPeak = 0.0f;
    bool stale = true, selected = false;
    double selectedFrom = 0.0, selectedLength = 0.0, playedAt = -1.0;
    juce::Image still;
    float stillScale = 1.0f;
    int columns = 0;                              // pixels of the screen across the picture
    bool drawing = false;
    bool quietShown = false;
    double below = -28.0, floor = -55.0, loudTop = 0.0, loudFoot = -80.0;   // LUFS, the last two at the edges of the lane
    std::vector<float> around, brief;             // loudness every tenth of a second: over three seconds, and over half of one
    Handle over = nothing, held = nothing;
    double heldFrom = 0.0;
    float grab = 0.0f;
    std::optional<juce::Point<float>> hover;
    juce::Label entry;
    Handle entering = nothing;
    std::vector<float> aroundAt, briefLow, briefHigh;   // per pixel, LUFS
    std::vector<char> heldAt;                     // under the room's level
    std::vector<float> fileLow, fileHigh, masterLow, masterHigh, clipTop, bandTop, wideTop, rideDb, fileMean, masterMean;   // one per pixel across
    struct Samples
    {
        uint64_t at = 0;                          // the first of them, in the file
        std::array<std::vector<float>, 2> channel;
        bool covers (uint64_t a, uint64_t b) const { return ! channel[0].empty() && a >= at && b <= at + channel[0].size(); }
    };
    static Samples readSamples (const limiter::offline::fs::path&, uint64_t from, uint64_t to);
    limiter::offline::fs::path filePath, masterPath;
    Samples fileSamples, masterSamples;
    bool near = false;
    std::vector<double> fileSum, masterSum;       // of the power, from the start
};

/** The levels beside the picture, so that they never lie on the music. */
class LevelScale : public juce::Component
{
public:
    explicit LevelScale (const WaveView& v) : view (v) { setInterceptsMouseClicks (false, false); }
    void paint (juce::Graphics& g) override { view.paintScale (g, getWidth()); }
private:
    const WaveView& view;
};

/** Every place where the limiter worked. */
class EventList : public juce::Component, private juce::TableListBoxModel
{
public:
    EventList();
    void setEvents (const std::vector<Event>&, bool midSide);
    void setSelective (bool);   // each style has its own names for what it takes
    int size() const noexcept { return (int) events.size(); }
    void choose (int row);   // as a click on that row would
    void resized() override { table.setBounds (getLocalBounds()); }
    std::function<void (const Event&)> onChoose;

private:
    int getNumRows() override { return (int) order.size(); }
    void paintRowBackground (juce::Graphics&, int row, int width, int height, bool rowIsSelected) override;
    void paintCell (juce::Graphics&, int row, int column, int width, int height, bool rowIsSelected) override;
    void sortOrderChanged (int column, bool forwards) override;
    void selectedRowsChanged (int row) override;
    void sort();

    juce::TableListBox table { "Events", this };
    std::vector<Event> events;
    std::vector<int> order;
    int sortColumn = 1;
    bool sortForwards = true, split = false;
};

/** A file, and what became of it. */
struct Item
{
    juce::File file;
    std::shared_ptr<const Analysis> analysis;
    std::shared_ptr<const Result> result;        // null until rendered with the settings shown
    juce::File master;                           // the last one written
    uint64_t expected = 0;                       // from a project: what the file held then
};

/** The files of an album. */
class TrackList : public juce::Component, private juce::ListBoxModel
{
public:
    explicit TrackList (const std::vector<Item>&);
    void refresh() { list.updateContent(); list.repaint(); }
    void select (int row) { list.selectRow (row); }
    void paint (juce::Graphics&) override;
    void resized() override { list.setBounds (getLocalBounds().withTrimmedTop (kHead)); }
    int wantedHeight() const { return kHead + kRow * juce::jmin (6, (int) items.size()); }
    std::function<void (int)> onChoose;
private:
    static constexpr int kHead = 26, kRow = 24;
    int getNumRows() override { return (int) items.size(); }
    void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool rowIsSelected) override;
    void selectedRowsChanged (int row) override { if (row >= 0 && onChoose) onChoose (row); }
    const std::vector<Item>& items;
    juce::ListBox list { "Files", this };
};

class FileComponent : public juce::Component, public juce::FileDragAndDropTarget, private juce::Timer
{
public:
    /** `withAudio` false: nothing is sent to a device (the tests read the player themselves). */
    explicit FileComponent (bool withAudio = true);
    ~FileComponent() override;

    void open (const juce::Array<juce::File>&);
    void open (const juce::File& f) { open (juce::Array<juce::File> (f)); }
    void process();

    /** A project: the files, every setting, and what to write. */
    static constexpr const char* kProject = ".oreades";
    bool openProject (const juce::File&);
    bool saveProject (const juce::File&);
    juce::File projectFile() const { return project; }
    bool hasUnsavedChanges() const { return project != juce::File() && ! items.empty() && savedState != state (project.getParentDirectory())->toString(); }
    /** Goes on at once, or after asking about the changes of an open project. */
    void leave (std::function<void()> then);
    std::function<void()> onTitle;                // the project, or whether it is saved, has changed

    void setBits (int b) { bits = b; settingsChanged(); }
    void setPhase (int strength) { phase.setIndex (strength); settingsChanged(); }   // a PhaseShape::Strength
    void setGrain (int machine, double level = 12.0) { grain.setIndex (machine); grainLevel.setValue (level, juce::dontSendNotification); settingsChanged(); }   // a Tape::Machine
    void setFolder (const juce::File& f) { folder = f; settingsChanged(); }
    void setWritesDelta (bool d) { wantDelta = d; settingsChanged(); }
    bool busy() const noexcept { return job != nullptr; }
    void poll();                                  // what the timer does: takes the work that is finished
    Settings settings() const;
    void setGain (double dB) { gainKnob.slider.setValue (dB, juce::sendNotificationSync); }
    void setLoudness (double lufs);
    /** Raises the passages under `below` LUFS by `dB` at most; 0: they are left as they are. */
    void setLift (double dB, double below = 0.0, double strength = 50.0);
    WaveView& view() noexcept { return wave; }
    void showList (bool);
    void showWhole() { wave.clearSelection(); wave.showAll(); }
    void takeSuggestion();
    int size() const noexcept { return (int) items.size(); }
    const Item& item (int i) const { return items[(size_t) i]; }
    const Result* lastResult() const noexcept { return hasResult() ? items[(size_t) current].result.get() : nullptr; }
    double albumLoudness() const noexcept { return album; }
    juce::File masterFile (int i = 0) const { return items[(size_t) i].master; }
    void chooseEvent (int row) { list.choose (row); }
    void chooseTrack (int);
    void togglePlay();
    void startBlindTest (bool);
    void setMorning (bool);
    Player& audio() noexcept { return player; }

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;
    void openAny (const juce::Array<juce::File>&);   // sounds, or a project

private:
    struct Job
    {
        std::thread thread;
        limiter::offline::Progress progress;
        std::atomic<bool> finished { false };
        bool rendering = false;
        std::string error;
        std::vector<Item> items;                  // read, or to render
        std::vector<limiter::offline::Track> tracks;
        Settings settings, asked;                 // with the gain that was found; as they were set
        bool reported = true;
        double album = -100.0;
    };

    std::unique_ptr<juce::XmlElement> state (const juce::File& from) const;
    void restore (const juce::XmlElement&);
    std::vector<std::pair<const char*, const juce::Slider*>> sliders() const;
    void read (std::vector<Item>);
    void putAway();                               // the files, and all that shows them
    void keepSession() const;                     // so that nothing is lost when a window is closed
    static juce::File sessionFile();
    void projectMenu();
    void saveAs (std::function<void()> then = {});
    void save();
    void outputMenu();
    void showOutput();
    bool hasFile() const noexcept   { return current >= 0 && current < (int) items.size(); }
    bool hasResult() const noexcept { return hasFile() && items[(size_t) current].result != nullptr; }
    void timerCallback() override { poll(); }
    void stopJob();
    void settingsChanged();
    void showFigures();
    void showTrack (bool keepPlace);
    void showSuggestion();
    void planRide();
    void showTransport();
    void updateLoop();
    void goTo (const Event&);
    void moveLevel (WaveView::Handle, double);
    void answer (bool saysMaster);
    void listen (int which);
    void choose();
    bool startAudio();
    void chooseAudio();
    static juce::File audioSettings();
    std::vector<const Analysis*> analyses() const;

    LimiterLook skyLook { true }, groundLook { false };
    LightButton light;
    void applyLight();
    WaveView wave;
    LevelScale scale { wave };
    EventList list;
    std::vector<Item> items;
    TrackList trackList { items };
    // Beside each lane of the picture, what acts on it: the levels, the gain and the
    // clipping, the limiter. The levels themselves are moved on the picture.
    std::array<juce::Rectangle<int>, 3> cards;
    Fader gainKnob { "Gain", "dB", 34.0f };
    juce::Slider attack, letGo;
    juce::Slider clip, ceiling, smoothness, selectivity;      // the ceiling, lift[1] and lift[3] are never seen: they hold the levels of the picture
    Fader target { "Loudness wanted", "LUFS", 34.0f };                                  // the loudness wanted, in the place of the gain
    Choices gainBy { { "By gain", "By loudness" },
                     { "The gain is set by hand.",
                       "The integrated loudness is set, all the files taken together. The one gain that gives it is found by rendering and measuring; the levels between the tracks stay as they are." } };
    bool byLoudness() const noexcept { return gainBy.index() == 1; }
    juce::Slider softness, spared, range;
    juce::Label releaseName, selectivityName, smoothnessName, phaseName, grainName;
    juce::Slider grainLevel;
    juce::ToggleButton flutter;
    Choices grain { { "Off", "Vintage", "Modern" },
                    { "No tape: the music goes to the limiter as it is.",
                      "The music goes through a tape machine before the limiter. This one is in the manner of a tube recorder of the early sixties: it saturates early, softens the highs over 10 kHz and rounds the low end a little. Not transparent, by design.",
                      "In the manner of a transistor recorder of the late seventies: nearly flat, and clean until it is recorded hot." } };
    Choices phase { { "Off", "Gentle", "Full" },
                    { "Nothing is moved: what passes under the ceiling comes out as it is in the file, to the bit when the gain is 0.",
                      "Before the limiter, a filter found for each file moves some frequencies by a fraction of a millisecond, so that the peaks stand less high and the limiter has less to do. No level changes at any frequency. From 500 Hz up, no two frequencies move apart by more than 0.56 ms, the lowest average threshold of hearing in a published test (Liski et al., 2021).",
                      "The same, with delays of up to a few milliseconds in the low end: the limiter has less still to do. These reach the published thresholds of hearing, so judge it by ear on sharp attacks: the blind test is there for that." } };
    Choices style { { "Transparent", "Selective" },
                    { "Takes each peak down with a short pulse shaped to hide under the music, and moves the level as little as it can. Where the music hides too little, a smooth gain takes a part of the work: Attack and Release are its times.",
                      "Only the bands that make a peak are lowered. The rest keeps its level, and the balance between the frequencies moves with the peaks." } };
    juce::ToggleButton midSide, rangeOn, liftOn;
    bool laidForBands = false, laidForTape = false;
    std::array<juce::Slider, 5> lift;             // most, under, strength, room, time
    Choices release { { "Steady", "Short", "Fitted" },
                      { "Holds the gain for as long as the sound is held, so that it does not breathe with the beats of a chord (organ, strings, choir). The steadiest, and the least loud: on a dense passage it takes about 1 to 1.5 LU more.",
                        "After a short, isolated peak the gain comes back in a few milliseconds. A held note keeps its slow release.",
                        "After a short, isolated peak the reduction ends with the peak: the gain comes back the way it went down. A held note keeps its slow release." } };
    Choices rangeFrom { { "From below", "Both", "From above" },
                        { "The loudness range is reduced by raising the quiet passages. The loud ones keep their level.",
                          "Half by raising the quiet passages, half by lowering the loud ones.",
                          "The loudness range is reduced by lowering the loud passages. The quiet ones keep their level." } };
    juce::TextButton outputButton, projectButton { "Project" }, openButton { "Open..." }, audioButton { "Audio..." }, processButton { "Process" }, suggestButton { "Suggest" };
    juce::Label fileLabel, status, estimate;
    juce::Rectangle<int> figures, side;           // drawn in the sky; the ground of the lists
    double progressShown = 0.0;
    juce::ProgressBar progress { progressShown };

    Player player;
    BlindTest blind;
    bool listShown = false, testing = false, audioWanted = true, audioStarted = false;
    juce::AudioDeviceManager devices;
    juce::TextButton playButton { "Play" }, blindButton { "Blind test" }, listButton { "Show events" }, saysOriginal { "X is A" }, saysMaster { "X is B" }, endTest { "End" };
    juce::ToggleButton loop, equal;
    Choices heard { { "Original", "Master", "Delta" },
                    { "The file as it is. Key: 1", "The rendered master. Key: 2", "Only what the limiter removed. Key: 3" } };
    Choices heardBlind { { "A: original", "B: master", "X" },
                         { "The file as it is. Key: 1", "The rendered master. Key: 2", "One or the other, drawn at random. Key: 3" } };
    juce::Label score;

    juce::TooltipWindow tooltips { this, 600 };
    std::unique_ptr<juce::FileChooser> chooser;
    std::unique_ptr<juce::AlertWindow> question;
    int current = -1;
    int bits = 32;                                // of the masters
    bool wantDelta = false;
    juce::File folder;                            // where they go; none: next to each file
    juce::File project;
    juce::String savedState, projectNote;
    limiter::offline::Ride planned;               // the ride the settings ask for, on the track shown
    const Analysis* plannedFor = nullptr;
    std::array<double, 8> plannedWith {};
    double album = -100.0;       // integrated loudness of all the masters together
    std::unique_ptr<Job> job;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FileComponent)
};
}
