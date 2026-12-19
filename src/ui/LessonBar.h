#pragma once
#include "ui/GuideComponent.h"

namespace voxrack {
class StudioComponent;
class LessonBar final : public juce::Component
{
public:
    using Goal = GuideComponent::Goal;
    using Panel = TopBarComponent::Panel;
    struct Progress
    {
        bool track = false, stems = false, recording = false, playing = false, recorded = false;
        bool studio = false, playingTake = false, editing = false, changed = false, applied = false;
        bool producing = false, analysed = false, mastered = false, delivered = false;
        bool preview = false;
        void readStudio (const StudioComponent&);
    };
    LessonBar();
    void start (Goal);
    void observe (const Progress&);
    void close();
    void tip (const juce::String&);
    bool active() const { return isVisible() && ! tip_; }
    bool recordingLesson() const { return active() && goal_ == Goal::record; }
    juce::String target() const;
    Panel destination() const;
    void paint (juce::Graphics&) override;
    void resized() override;
    std::function<void()> onLayout;
    std::function<void (Panel)> navigate;
private:
    enum Step { add, arm, record, play, stopRecord, stopMusic, studio, listen, notes, tune, apply,
                produce, analyse, master, deliver, preview, exitPreview, done };
    void setStep (Step);
    Step step_ = add;
    Goal goal_ = Goal::record;
    bool tip_ = false;
    juce::String message_;
    juce::TextButton go_, skip_, close_;
};
}
