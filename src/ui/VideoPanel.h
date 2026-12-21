#pragma once
#include "audio/TakeLayers.h"
#include "audio/VoxRackEngine.h"
#include "ui/VoxRackLookAndFeel.h"
#include <thread>

namespace voxrack {
class VideoPanel final : public juce::Component
{
public:
    VideoPanel (VoxRackEngine&, StudioTake, juce::File root, Frame cursor);
    ~VideoPanel() override;
    std::function<bool()> deviceReady;
    void loadMovie (const juce::File&);
    void loadVoice (const juce::File&);
    void exportMovie (const juce::File&);
    void tick();
    void stop();
    void suspend();
    bool busy() const { return job_ != nullptr; }
    bool closed() const { return closed_; }
    bool accepted() const { return accepted_; }
    const StudioTake& result() const { return draft_; }
    int currentFrame() const { return frame_; }
    void resized() override;
    void paint (juce::Graphics&) override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
private:
    using File = juce::File;
    using Str = juce::String;
    using Rect = juce::Rectangle<int>;
    using Button = juce::TextButton;
    enum class Task { import, exportMix, voice, prepare, recorded };
    void choose (Task);
    void start (Task, File);
    void finish();
    void releaseFiles();
    void reload();
    void sync();
    void close (bool);
    void show (Str, bool error = false);
    void seek (int);
    void mark (bool in);
    void nudge (int frames, int ms);
    void play();
    void record();
    bool readyToRecord() const;
    Frame begin() const;
    Frame end() const;
    int lane() const { return lanes_.getSelectedId() - 1; }
    VoxRackEngine& engine_;
    StudioTransport& transport_;
    StudioTake draft_, pending_;
    File root_, file_;
    Frame cursor_ = 0, captured_ = 0;
    bool fresh_, closed_ = false, accepted_ = false, recording_ = false, playing_ = false, error_ = false;
    int frame_ = 0, added_ = -1;
    Str message_;
    VideoFrames pictures_;
    juce::Image picture_;
    std::array<juce::Image, 10> film_;
    std::vector<File> created_;
    std::unique_ptr<juce::FileChooser> chooser_;
    Task task_ = Task::import;
    std::unique_ptr<StudioJob> job_;
    std::unique_ptr<PunchPlan> plan_;
    double captureRate_ = 0;
    juce::Result result_ = juce::Result::ok();
    std::atomic<bool> done_ {};
    std::thread worker_;
    Rect screen_, strip_, info_, timing_, voice_, status_, syncLabel_;
    juce::ComboBox lanes_;
    Button open_, export_, apply_, cancel_, play_, loop_, prev_, next_, in_, out_, reset_,
           record_, stop_, import_, mute_, muteDub_, pre_, earlier_, later_, left_, right_, undo_;
    juce::TextEditor offset_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VideoPanel)
};
}
