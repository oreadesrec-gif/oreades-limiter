// Oreades File Limiter: the limiter on a whole file, in its own window.
#include "FileComponent.h"

class FileLimiterApplication : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return "Oreades File Limiter"; }
    const juce::String getApplicationVersion() override { return OREADES_VERSION; }
    bool moreThanOneInstanceAllowed() override          { return true; }

    void initialise (const juce::String&) override
    {
        window = std::make_unique<Window> (getApplicationName());
        juce::Array<juce::File> given;   // files dropped on the icon, or "open with"
        for (const auto& a : juce::JUCEApplication::getCommandLineParameterArray())
            if (const auto f = juce::File::getCurrentWorkingDirectory().getChildFile (a.unquoted()); f.existsAsFile()) given.add (f);
        if (! given.isEmpty())
            if (auto* content = dynamic_cast<app::FileComponent*> (window->getContentComponent())) content->openAny (given);
    }
    void shutdown() override { window = nullptr; }
    void systemRequestedQuit() override
    {
        if (window != nullptr)
            if (auto* content = dynamic_cast<app::FileComponent*> (window->getContentComponent())) { content->leave ([] { quit(); }); return; }
        quit();
    }

private:
    struct Window : juce::DocumentWindow
    {
        explicit Window (const juce::String& name) : DocumentWindow (name, ui::groundColour(), DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);
            auto* content = new app::FileComponent();
            setContentOwned (content, true);
            content->onTitle = [this, content, name]
            {
                const auto project = content->projectFile();
                setName (project == juce::File() ? name : project.getFileNameWithoutExtension() + (content->hasUnsavedChanges() ? "* - " : " - ") + name);
            };
            setResizable (true, true);
            setResizeLimits (1240, 820, 4000, 3000);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }
        void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
    };
    std::unique_ptr<Window> window;
};

START_JUCE_APPLICATION (FileLimiterApplication)
