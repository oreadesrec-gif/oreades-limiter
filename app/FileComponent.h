#pragma once
#include "../src/Look.h"
#include "../src/offline/Offline.h"
#include <thread>

/** The limiter on a whole file, with the file in front of you: what it holds,
    where the limiter will work, and what it did. */
namespace app
{
using limiter::offline::Analysis;
using limiter::offline::Event;
using limiter::offline::Result;
using limiter::offline::Settings;

/** A few words to choose from. */
class Choices : public juce::Component
{
public:
    Choices (juce::StringArray names, juce::StringArray tips);
    void setIndex (int);
    int index() const noexcept { return chosen; }
    void resized() override;
    void paint (juce::Graphics&) override;
    std::function<void()> onChange;
private:
    struct Choice : juce::Button
    {
        Choice (const juce::String& n) : juce::Button (n) {}
        void paintButton (juce::Graphics&, bool, bool) override;
    };
    juce::OwnedArray<Choice> buttons;
    int chosen = 0;
};

/** The file and the master over time, and under them what each stage took. */
class WaveView : public juce::Component
{
public:
    void setFile (const Analysis*);
    void setResult (const Result*);              // null: none, or no longer that of the settings
    void setLevels (double gainDb, double ceilingDb);
    void showAll();
    void showEvent (const Event&);
    void clearSelection() { selected = false; repaint(); }

    void paint (juce::Graphics&) override;
    void resized() override { stale = true; }
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override { showAll(); }

private:
    void setView (double newFrom, double newSpan);
    void gather();
    double total() const { return file != nullptr ? juce::jmax (0.001, file->seconds()) : 1.0; }

    const Analysis* file = nullptr;
    const Result* result = nullptr;
    double gain = 1.0, ceiling = 0.891, from = 0.0, span = 1.0, dragFrom = 0.0;
    float filePeak = 1.0f;
    bool stale = true, selected = false;
    double selectedFrom = 0.0, selectedLength = 0.0;
    std::vector<float> fileLow, fileHigh, masterLow, masterHigh, clipTop, bandTop, wideTop;   // one per pixel across
};

/** Every place where the limiter worked. */
class EventList : public juce::Component, private juce::TableListBoxModel
{
public:
    EventList();
    void setEvents (const std::vector<Event>&, bool midSide);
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

class FileComponent : public juce::Component, public juce::FileDragAndDropTarget, private juce::Timer
{
public:
    FileComponent();
    ~FileComponent() override;

    void open (const juce::File&);
    void process();
    bool busy() const noexcept { return job != nullptr; }
    void poll();                                  // what the timer does: takes the work that is finished
    Settings settings() const;
    void setGain (double dB) { knobs[0].slider.setValue (dB, juce::sendNotificationSync); }
    const Result* lastResult() const noexcept { return hasResult ? &result : nullptr; }
    juce::File masterFile() const;
    void chooseEvent (int row) { list.choose (row); }

    void paint (juce::Graphics&) override;
    void resized() override;
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;

private:
    struct Job
    {
        std::thread thread;
        limiter::offline::Progress progress;
        std::atomic<bool> finished { false };
        bool rendering = false;
        std::string error;
        Analysis analysis;
        Result result;
        Settings settings;
        juce::File master, delta;
    };
    struct Knob
    {
        juce::Slider slider;
        juce::Label name, hint;
    };

    void timerCallback() override { poll(); }
    void stopJob();
    void settingsChanged();
    void showFigures();
    void choose();

    LimiterLook look;
    WaveView wave;
    EventList list;
    std::array<Knob, 4> knobs;
    juce::Slider softness, spared, range;
    juce::Label softnessName, releaseName, rangeUnit;
    juce::ToggleButton midSide, rangeOn, writeDelta;
    Choices release { { "Long", "Short", "Fitted" },
                      { "After every peak the gain waits 20 ms, then comes back in 60 to 180 ms.",
                        "After a short, isolated peak the gain comes back in a few milliseconds. A held note keeps its slow release.",
                        "After a short, isolated peak the reduction ends with the peak: the gain comes back the way it went down. A held note keeps its slow release." } };
    Choices rangeFrom { { "Raise quiet", "Both", "Lower loud" },
                        { "The loudness range is reduced by raising the quiet passages. The loud ones keep their level.",
                          "Half by raising the quiet passages, half by lowering the loud ones.",
                          "The loudness range is reduced by lowering the loud passages. The quiet ones keep their level." } };
    juce::TextButton openButton { "Open..." }, processButton { "Process" };
    juce::Label fileLabel, status, estimate;
    juce::Label figures[4][3];   // head, true peak, integrated, range  x  name, original, master
    double progressShown = 0.0;
    juce::ProgressBar progress { progressShown };
    juce::TooltipWindow tooltips { this, 600 };
    std::unique_ptr<juce::FileChooser> chooser;

    juce::File file;
    Analysis analysis;
    Result result;
    bool hasFile = false, hasResult = false;
    std::unique_ptr<Job> job;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FileComponent)
};
}
