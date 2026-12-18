#pragma once
#include "ui/ChannelStripComponents.h"
#include "state/SceneManager.h"
#include "state/Setlist.h"

namespace voxrack {

class ResourceBrowser final : public juce::Component, private juce::ListBoxModel
{
public:
    explicit ResourceBrowser (Setlist&);
    void setScenes (const std::vector<ScenePreset>&, const std::vector<ScenePreset>&);
    void tick (const juce::String&);
    void visibilityChanged() override;
    void resized() override;
    void paint (juce::Graphics&) override;
    std::function<void()> onManage;
    std::function<void (int)> onSong, onEffect;
    std::function<void (juce::String)> onScene;

private:
    using Str = juce::String;
    enum Kind { scene, effect, song, heading };
    struct Resource { Kind kind; Str title, id; int index = -1; };
    void filter();
    void open (int);
    int getNumRows() override { return static_cast<int> (rows_.size()); }
    void paintListBoxItem (int, juce::Graphics&, int, int, bool) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override { open (row); }
    void returnKeyPressed (int row) override { open (row); }
    void refreshLibrary();
    Setlist& setlist_;
    juce::TextButton manage_ { u8 ("管理场景") }, apply_ { u8 ("打开") };
    juce::TextEditor search_;
    std::vector<Resource> scenes_, rows_;
    juce::StringArray songs_;
    Str active_;
    int activeSong_ = -1, poll_ = 0;
    juce::ListBox list_ { "Library", this };
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ResourceBrowser)
};

// The four existing strips share one inspector. Switching the selection must
// never recreate a strip, reset a plug-in or interrupt an open file chooser.
class RackWorkspace final : public juce::Component, public juce::FileDragAndDropTarget
{
public:
    RackWorkspace (VoxRackEngine&, MicChannelStrip&, BgmChannelStrip&, FxChannelStrip&, MasterChannelStrip&);
    void setDock (juce::Component*);
    juce::Rectangle<int> browserBounds() const { return browser_; }
    void tick (const MeterLevels&);
    void selectTrack (int);
    void toggleInspector();
    void toggleBrowser();
    bool hasInspector() const { return inspectorOpen_; }
    bool hasBrowser() const { return browserOpen_; }
    std::function<void()> onChange, onMix, onStage, onDocks;

    void resized() override;
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;

private:
    using Rect = juce::Rectangle<int>;
    using Str = juce::String;
    void drawOverview (juce::Graphics&);
    void drawTracks (juce::Graphics&);
    double positionAt (int) const;
    VoxRackEngine& engine_;
    BgmChannelStrip& backing_;
    std::array<juce::Component*, 4> strips_;
    juce::Component* dock_ = nullptr;
    bool inspectorOpen_ = true, browserOpen_ = true;
    int selected_ = 0, dockHeight_ = 0, dragHeight_ = 0;
    Rect browser_, centre_, wave_, ruler_, grip_;
    std::array<Rect, 4> tracks_;
    std::array<juce::Slider, 3> gains_;
    std::array<juce::TextButton, 3> mutes_;
    juce::TextButton solo_ { "S" }, import_ { u8 ("＋ 导入伴奏") }, stage_ { u8 ("歌单") }, mix_ { u8 ("混音台") };
    Str trackName_;
    int poll_ = 0;
    struct Sample { double time = -1.e9; std::array<float, 5> db {}; };
    std::array<Sample, 360> history_;
    size_t head_ = 0;
    double preview_ = -1;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RackWorkspace)
};
}
