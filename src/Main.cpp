#include <juce_gui_extra/juce_gui_extra.h>

#include "VoxRackVersion.h"
#include "ui/MainComponent.h"

namespace {

class MainWindow final : public juce::DocumentWindow
{
public:
    explicit MainWindow (const juce::String& name)
        : DocumentWindow (name,
                          juce::Colour (0xff15171c),
                          DocumentWindow::allButtons)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (new voxrack::MainComponent(), true);
        setResizable (true, true);
        setResizeLimits (1024, 640, 3840, 2160);
        centreWithSize (1280, 760);
        setVisible (true);
    }

    void closeButtonPressed() override
    {
        juce::JUCEApplication::getInstance()->systemRequestedQuit();
    }

private:
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainWindow)
};

class VoxRackApplication final : public juce::JUCEApplication
{
public:
    VoxRackApplication() = default;

    const juce::String getApplicationName() override { return "VoxRack"; }
    const juce::String getApplicationVersion() override { return voxrack::getAppVersion(); }
    bool moreThanOneInstanceAllowed() override { return false; }

    void initialise (const juce::String&) override
    {
        mainWindow_ = std::make_unique<MainWindow> (getApplicationName());
    }

    void shutdown() override
    {
        mainWindow_.reset();
    }

    void systemRequestedQuit() override
    {
        quit();
    }

    void anotherInstanceStarted (const juce::String&) override
    {
        if (mainWindow_ != nullptr)
        {
            mainWindow_->setMinimised (false);
            mainWindow_->toFront (true);
        }
    }

private:
    std::unique_ptr<MainWindow> mainWindow_;
};

} // namespace

START_JUCE_APPLICATION (VoxRackApplication)
