#pragma once
#include "audio/StudioPlugins.h"
#include "ui/VoxRackLookAndFeel.h"
#include <thread>

namespace voxrack {
class TrackMixerPanel final : public juce::Component, public juce::FileDragAndDropTarget, private juce::ListBoxModel
{
public:
    TrackMixerPanel (StudioTransport&, StudioTake, int track, Frame cursor);
    ~TrackMixerPanel() override;
    void suspend();
    void tick();
    bool closed() const { return close_; }
    bool accepted() const { return accepted_; }
    const StudioTake& result() const { return draft_; }
    int selection() const { return id_; }
    void resized() override;
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;
private:
    using Rect = juce::Rectangle<int>;
    enum class Task { freeze, duplicate, importFile };
    int getNumRows() override;
    void paintListBoxItem (int, juce::Graphics&, int, int, bool) override;
    void selectedRowsChanged (int) override;
    void select (int);
    void refresh();
    void sync();
    bool commitEditor();
    void run (Task, juce::File file = {});
    void changeSlot (int direction);
    void setPoint (Frame, int);
    void removePoint();
    void clearFiles();
    void updateName();
    void drawCurve (juce::Graphics&);
    TrackStrip& strip() { return draft_.edit.strips.at (id_); }
    bool volume() const { return parameter_.getSelectedId() == 1; }
    TrackStrip::Curve& curve() { return volume() ? strip().volume : strip().balance; }
    int low() const { return volume() ? -600 : -100; }
    int high() const { return volume() ? 120 : 100; }
    int x (Frame) const;
    int y (int value) const;
    Frame frameAt (int) const;
    StudioTransport& transport_;
    StudioTake draft_, pending_;
    int id_ = 0, slot_ = -1, pendingId_ = 0;
    Frame cursor_ = 0, point_ = -1;
    bool close_ = false, accepted_ = false, drawing_ = false, syncing_ = false, playing_ = false;
    juce::String message_;
    std::vector<int> ids_;
    juce::ListBox list_;
    juce::TextEditor title_;
    juce::Slider level_, pan_, amount_, value_;
    juce::ComboBox kind_, parameter_;
    juce::TextButton apply_ { u8 ("应用混音") }, discard_ { u8 ("取消") }, play_ { u8 ("试听") },
        add_ { u8 ("新建") }, duplicate_ { u8 ("复制") }, remove_ { u8 ("删除") }, import_ { u8 ("导入音频") },
        mute_ { u8 ("静音") }, solo_ { u8 ("独听") }, freeze_ { u8 ("冻结轨道") }, addFx_ { u8 ("插入") },
        bypass_ { u8 ("旁通") }, up_ { u8 ("上移") }, down_ { u8 ("下移") }, deleteFx_ { u8 ("移除") },
        editor_ { u8 ("打开插件界面") }, insertPoint_ { u8 ("加点") }, deletePoint_ { u8 ("删点") }, clear_ { u8 ("清空") };
    Rect left_, header_, rack_, slots_, controls_, graph_, status_, ruler_;
    std::unique_ptr<IsolatedRack> editorWorker_;
    std::unique_ptr<StudioJob> job_;
    std::unique_ptr<juce::FileChooser> chooser_;
    std::vector<juce::File> files_;
    std::thread worker_;
    std::atomic<bool> done_ { false };
    juce::Result result_ = juce::Result::ok();
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TrackMixerPanel)
};
}
