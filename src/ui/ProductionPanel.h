#pragma once
#include "audio/RecordingStudio.h"
#include "ui/VoxRackLookAndFeel.h"
#include <thread>

namespace voxrack {

class ProductionPanel final : public juce::Component
{
public:
    ProductionPanel (StudioTransport&, StudioTake, Frame left, Frame right, bool selection);
    ~ProductionPanel() override;
    void tick();
    void suspend();
    bool closed() const { return closed_; }
    bool accepted() const { return accepted_; }
    bool hasAnalysis() const { return analysis_.measured != 0; }
    bool hasMaster() const { return previewReady_; }
    bool delivered() const { return lastDelivery_ != juce::File(); }
    void matchReference (const juce::File&);
    void deliverTo (const juce::File& directory);
    bool running() const { return job_ != nullptr; }
    const StudioTake& result() const { return draft_; }
    static juce::String prompt (const StudioTake&, const MixAnalysis&);
    static bool refine (StudioTake&, const juce::String&);
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    enum class Task { analyse, preview, deliver, learn, match };
    using Rect = juce::Rectangle<int>;
    using Button = juce::TextButton;
    using Str = juce::String;
    void run (Task);
    void chooseFolder();
    void setupSmart();
    void syncSmart();
    void layoutSmart();
    void drawSmart (juce::Graphics&);
    int selectedLane() const { return lane_.getSelectedId() - 1; }
    void listen (bool master);
    void sync();
    void invalidate();
    void setMessage (Str, bool error = false);
    void boundsForRange (Frame&, Frame&) const;
    StudioTransport& transport_;
    StudioTake original_, draft_, work_;
    Frame left_, right_;
    MixAnalysis analysis_, pendingAnalysis_;
    MasterReport report_, pendingReport_;
    bool measured_ = false, previewReady_ = false, autoPlay_ = false, closed_ = false, accepted_ = false;
    bool playingMaster_ = false, listening_ = false, bad_ = false;
    Task task_ = Task::analyse;
    Str message_;
    juce::File output_, preview_, lastDelivery_;
    std::unique_ptr<juce::FileChooser> chooser_;
    std::unique_ptr<StudioJob> job_;
    std::thread thread_;
    std::atomic<bool> done_ {};
    juce::Result outcome_ = juce::Result::ok();

    Rect mixArea_, masterArea_, deliveryArea_, statusArea_, head_;
    juce::Component lanes_;
    juce::Viewport viewport_;
    juce::ToggleButton active_[StudioLane::count], stems_ { u8 ("可听分轨") }, mp3_ { "MP3" };
    juce::Slider gains_[StudioLane::count], focus_, target_, ceiling_, tone_, width_, glue_;
    juce::Label stats_[StudioLane::count];
    juce::ComboBox mode_, range_, preset_;
    juce::TextEditor title_, artist_;
    Button analyse_ { u8 ("AI 智能混音") }, copy_ { u8 ("复制 AI 提示词") }, paste_ { u8 ("粘贴 AI 方案") },
        reset_ { u8 ("恢复原混音") }, mix_ { u8 ("试听混音") }, master_ { u8 ("试听母带") },
        stop_ { u8 ("停止") }, deliver_ { u8 ("生成交付包") }, locate_ { u8 ("查看") },
        close_ { u8 ("取消") }, apply_ { u8 ("应用并返回") };
    Button smart_ { u8 ("智能制作") }, learn_ { u8 ("分析本轨") }, clearTrack_ { u8 ("清除处理") }, bypass_ { u8 ("旁通") },
           match_ { u8 ("匹配参考曲") }, clearMatch_ { u8 ("移除参考") };
    juce::ComboBox lane_;
    juce::Slider eq_, compression_, denoise_, enhance_, amount_;
    juce::File referenceFile_;
    Rect trackGraph_, masterGraph_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ProductionPanel)
};
}
