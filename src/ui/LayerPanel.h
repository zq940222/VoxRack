#pragma once
#include "audio/TakeLayers.h"
#include "audio/VoxRackEngine.h"
#include "ui/VoxRackLookAndFeel.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include <thread>

namespace voxrack {
class LayerPanel final : public juce::Component, private juce::ChangeListener
{
public:
    LayerPanel (VoxRackEngine&, juce::File, StudioTake, Frame, Frame);
    ~LayerPanel() override;
    void tick();
    void stop();
    bool closed() const { return closed_; }
    bool accepted() const { return accepted_; }
    const StudioTake& result() const { return draft_; }
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    std::function<bool()> deviceReady;
private:
    using Rect = juce::Rectangle<int>;
    using Button = juce::TextButton;
    using Str = juce::String;
    void changeListenerCallback (juce::ChangeBroadcaster*) override { repaint(); }
    void sync();
    void reload();
    void selectRow (int);
    void editDetails (Button&);
    void setupControls();
    LayerBlend blend() const;
    void resetRange (Frame, Frame);
    void readRange();
    void start (int passes);
    void finish();
    void promote (int, Frame, Frame);
    void renderSeam();
    void listen (int);
    void close (bool);
    void status (const Str&, bool error = false);
    int xFor (Frame) const;
    Frame frameAt (int) const;
    int visibleRows() const;
    Rect row (int) const;
    Rect wave (int) const;
    VoxRackEngine& engine_;
    juce::File root_, folder_;
    StudioTake draft_, pending_;
    struct Seam
    {
        TakeLayer layer;
        StudioEdit base;
        Frame first, last;
        LayerBlend options;
    };
    struct Revision { StudioEdit edit; std::optional<Seam> seam; };
    std::optional<Seam> current_, request_;
    std::vector<Revision> undo_;
    std::vector<juce::File> rendered_;
    std::vector<TakeLayer> rows_;
    juce::AudioFormatManager formats_;
    juce::AudioThumbnailCache cache_ { 12 };
    std::map<Str, std::unique_ptr<juce::AudioThumbnail>> thumbs_;
    std::unique_ptr<StudioJob> job_;
    std::thread worker_;
    std::atomic<bool> done_ {};
    juce::Result outcome_ = juce::Result::ok();
    PunchPlan plan_;
    Stem::Names names_;
    int recordMask_ = 0, selected_ = -1;
    bool finishing_ = false;
    bool recording_ = false, closed_ = false, accepted_ = false, error_ = false;
    int page_ = 0, drag_ = -1, playing_ = -1;
    Frame first_ = 0, last_ = 0, anchor_ = 0, cursor_ = 0;
    Rect title_, lanes_, info_, summary_, ruler_, pages_, position_;
    Str message_;
    juce::TextEditor a_, b_, tempo_, takeName_;
    juce::ComboBox meter_, count_, loops_;
    juce::ComboBox pre_, post_, filter_, in_, out_, curve_, tracks_;
    juce::Slider level_;
    Button finishPass_ { u8 ("本轮结束") }, arm_ { u8 ("联录扩展轨") }, rename_ { u8 ("改名") },
        star_ { u8 ("收藏") }, archive_ { u8 ("归档") }, update_ { u8 ("更新接缝") };
    Button fresh_ { u8 ("新建录音") }, back_ { u8 ("返回") }, apply_ { u8 ("应用拼接") },
        punch_ { u8 ("单次补录") }, loop_ { u8 ("循环录音") }, stop_ { u8 ("停止") },
        test_ { u8 ("试拍") }, click_ { u8 ("节拍器") }, undoButton_ { u8 ("撤销") }, preview_ { u8 ("试听拼接") },
        seam_ { u8 ("试听接缝") }, prev_ { "<" }, next_ { ">" };
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LayerPanel)
};
}
