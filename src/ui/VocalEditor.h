#pragma once
#include "audio/VocalScore.h"
#include "ui/VoxRackLookAndFeel.h"
#include <thread>

namespace voxrack {

// An isolated edit session. The parent adopts the rendered clip only on Apply.
class VocalEditor final : public juce::Component
{
public:
    VocalEditor (StudioTransport&, StudioTake, int lane, Frame begin, Frame end);
    ~VocalEditor() override;
    void tick();
    void suspend();
    bool changed() const { return score_.notes != opened_ || score_.refreshHarmony; }
    bool closed() const { return close_; }
    bool accepted() const { return accepted_; }
    const StudioTake& result() const { return rendered_; }
    int track() const { return lane_; }
    void resized() override;
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;
private:
    using Notes = VocalScore::Notes;
    using Rect = juce::Rectangle<int>;
    enum class Task { idle, detect, alignDouble, listen, apply };
    void run (Task);
    void commit();
    void audition (bool edited);
    void removePreview();
    bool hasPreview() const;
    void harmonize (bool all, bool clear);
    void setupTools();
    void sync();
    void remember (Notes);
    void history (bool redo);
    void select (size_t);
    void zoom (double, Frame);
    void align (bool all);
    void shift (int cents);
    double grid() const;
    int x (Frame) const;
    Frame timeAt (int) const;
    float y (float midi) const;
    float rowHeight() const;
    void editPoint (const juce::MouseEvent&);
    void drawScore (juce::Graphics&);

    StudioTransport& transport_;
    StudioTake original_, rendered_;
    int lane_;
    Frame first_, last_, cursor_, view_, width_, origin_, cue_;
    int low_ = 48, high_ = 72;
    size_t index_ = 0;
    VocalScore score_, analysis_;
    VocalScore::Warp map_;
    std::vector<Notes> undo_, redo_;
    Notes dragging_, opened_;
    Frame point_ = -1;
    bool resumed_ = false;
    int previousMask_ = 0, previousMute_ = 0, previousSolo_ = 0;
    bool accepted_ = false, close_ = false, playing_ = false, suspended_ = false;
    Task task_ = Task::idle;
    std::unique_ptr<StudioJob> job_;
    std::thread worker_;
    std::atomic<bool> done_ {};
    juce::Result status_ = juce::Result::ok();
    std::vector<juce::File> preview_;
    bool draggingEnd_ = false;
    juce::String message_;
    Rect plot_, info_, toolbar_, footer_, legend_;
    juce::TextButton originalPlay_ { u8 ("听原声") }, correctedPlay_ { u8 ("听修正") }, stop_ { u8 ("停止") },
        backing_ { u8 ("带伴奏") }, repeat_ { u8 ("循环本音") }, apply_ { u8 ("应用修正") }, cancel_ { u8 ("取消") },
        reset_ { u8 ("还原本音") }, snap_ { u8 ("校准音高") }, split_ { u8 ("分割") }, merge_ { u8 ("向右合并") },
        undoButton_ { u8 ("撤销") }, redoButton_ { u8 ("重做") }, alignOne_ { u8 ("对齐本音") }, alignAll_ { u8 ("全部对齐") },
        zero_ { u8 ("设为首拍") }, prev_ { "<" }, next_ { ">" }, zoomIn_ { "+" }, zoomOut_ { "-" }, fit_ { u8 ("全段") };
    juce::TextButton follow_ { u8 ("跟随和弦") }, alignDouble_ { u8 ("叠唱对齐") }, compare_ { u8 ("合听参照") };
    juce::ComboBox reference_;
    int matches_ = 0;
    juce::Slider bpm_, amount_, cents_, offset_;
    juce::ComboBox division_, root_, scale_, voicing_;
    juce::Slider level_, stability_, tail_, formant_;
    juce::TextButton editCurve_ { u8 ("编辑曲线") }, resetCurve_ { u8 ("清空曲线") }, resetAll_ { u8 ("还原全段") };
    juce::TextButton tuneAll_ { u8 ("按调校准全段") }, tempo_ { u8 ("测速度") }, tails_ { u8 ("同时对齐音尾") },
        harmonyOne_ { u8 ("生成本音") }, harmonyAll_ { u8 ("生成全段") }, clearHarmony_ { u8 ("清除和声") },
        listenHarmony_ { u8 ("独听和声") };
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VocalEditor)
};
}
