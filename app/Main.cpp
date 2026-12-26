// Oreades File Limiter: the limiter on a whole file, in its own window.
#include "FileComponent.h"

class FileLimiterApplication : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return "Oreades File Limiter"; }
    const juce::String getApplicationVersion() override { return OREADES_VERSION; }
    bool moreThanOneInstanceAllowed() override          { return true; }

    void initialise (const juce::String& commandLine) override
    {
        window = std::make_unique<Window> (getApplicationName());
        const auto given = juce::File::getCurrentWorkingDirectory().getChildFile (commandLine.unquoted());
        if (commandLine.isNotEmpty() && given.existsAsFile())   // a file dropped on the icon, or "open with"
            if (auto* content = dynamic_cast<app::FileComponent*> (window->getContentComponent())) content->open (given);
    }
    void shutdown() override { window = nullptr; }
    void systemRequestedQuit() override { quit(); }

private:
    struct Window : juce::DocumentWindow
    {
        explicit Window (const juce::String& name) : DocumentWindow (name, ui::bg, DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new app::FileComponent(), true);
            setResizable (true, true);
            setResizeLimits (1120, 680, 4000, 3000);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }
        void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
    };
    std::unique_ptr<Window> window;
};

START_JUCE_APPLICATION (FileLimiterApplication)
