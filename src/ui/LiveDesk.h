#pragma once
#include "ui/StageComponent.h"
#include "agent/PhoneRemote.h"

namespace voxrack {
class LiveDesk final : public juce::Component, private juce::MidiInputCallback, private juce::ListBoxModel
{
public:
    LiveDesk (VoxRackEngine&, StageComponent&, juce::File storage);
    ~LiveDesk() override;
    std::function<void()> onSync, onRecord, onLock, onPanic, onStage, onSave, onRecall;
    std::function<bool(juce::String)> onScene;
    void setScenes (const std::vector<ScenePreset>&, const std::vector<ScenePreset>&);
    void tick (const juce::String& active);
    void shutdown();
    void status (juce::String);
    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
private:
    using Rect = juce::Rectangle<int>;
    using Str = juce::String;
    using Button = juce::TextButton;
    float currentValue (LiveAction) const;
    void tab (int);
    void sync();
    void command (const LiveCommand&);
    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage&) override;
    void connect (Str);
    void scan();
    void persist();
    void midiEvent (const juce::MidiMessage&);
    int getNumRows() override;
    void selectedRowsChanged (int) override;
    void paintListBoxItem (int, juce::Graphics&, int, int, bool) override;
    void publish();
    void phoneToggle();
    void laneChanged();
    void writePoint (double, float);
    void refreshList();
    void drawLane (juce::Graphics&);
    LiveAction lane() const;
    VoxRackEngine& engine_;
    StageComponent& stage_;
    BackingTrackPlayer& player_;
    juce::File midiFile_;
    MidiMap map_;
    juce::Array<juce::MidiDeviceInfo> devices_;
    juce::AbstractFifo fifo_ { 512 };
    std::array<juce::MidiMessage,512> events_;
    std::unique_ptr<juce::MidiInput> input_;
    PhoneRemote phone_;
    juce::StringArray ids_, names_;
    Str active_, lastMidi_, message_, path_;
    int page_ = 0, flash_ = 0, divider_ = 0, songIndex_ = -1;
    double cursor_ = 0;
    bool learning_ = false, dragging_ = false;
    struct MacroPanel final : juce::Component
    {
        explicit MacroPanel (LiveDesk&);
        void sync();
        void edit (size_t);
        void resized() override;
        void paint (juce::Graphics&) override;
        LiveDesk& desk;
        size_t selected = 0;
        Button select[4], arm { u8 ("录制宏") }, play { u8 ("播放") };
        juce::Slider knobs[4], from[7], to[7];
        juce::ToggleButton enabled[7];
    };
    std::array<float,4> macroValues_ {};
    MacroPanel macros_ { *this };
    Button tabs_[5], guard_ { u8 ("演出锁") }, emergency_ { u8 ("紧急静音") }, snapshot_ { u8 ("保存检查点") }, recall_ { u8 ("恢复检查点") },
        actions_[10], pads_[8], scan_ { u8 ("刷新设备") }, learn_ { u8 ("开始学习") },
        remove_ { u8 ("移除映射") }, pickup_ { u8 ("软接管") }, invert_ { u8 ("反向") },
        start_ { u8 ("开启遥控") }, rotate_ { u8 ("更换配对码") }, copy_ { u8 ("复制网址") },
        autoOn_ { u8 ("启用自动化") }, now_ { u8 ("取当前值") }, put_ { u8 ("写入点") },
        erase_ { u8 ("删除点") }, seek_ { u8 ("跳至该点") }, transport_ { u8 ("播放") }, stageButton_ { u8 ("演唱工作台") };
    juce::Slider levels_[9], value_, time_;
    juce::ComboBox inputs_, targets_, network_, lane_, curve_, scene_, songs_, presets_;
    juce::ListBox list_ { "Live list", this };
    Rect header_, body_, nav_, bar_, side_, graph_, info_, footer_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LiveDesk)
};
}
