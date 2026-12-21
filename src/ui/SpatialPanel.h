#pragma once
#include "audio/SpatialPost.h"
#include "ui/VoxRackLookAndFeel.h"
#include <thread>

namespace voxrack {
class SpatialPanel final : public juce::Component, private juce::ListBoxModel
{
public:
    SpatialPanel (StudioTransport&, StudioTake, int lane, Frame cursor, Frame left, Frame right, bool selection);
    ~SpatialPanel() override;
    bool hasPicture() const { return picture_.isValid(); }
    int pictureFrame() const { return pictureFrame_; }
    void tick();
    void suspend();
    bool closed() const { return closed_; }
    bool accepted() const { return accepted_; }
    bool busy() const { return job_ != nullptr; }
    const StudioTake& result() const { return draft_; }
    const juce::File& output() const { return output_; }
    void deliverTo (const juce::File&);
    void resized() override;
    void paint (juce::Graphics&) override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    using Rect = juce::Rectangle<int>;
    int getNumRows() override { return int (lanes_.size()); }
    void paintListBoxItem (int, juce::Graphics&, int, int, bool) override;
    void selectedRowsChanged (int) override;
    void sync();
    bool origin();
    void locate (int x, int y, bool key = false);
    void show (juce::String, bool error = false);
    void drawField (juce::Graphics&);
    SpatialTrack& track() { return draft_.edit.strips[lane_].spatial; }
    Frame first() const;
    Frame last() const;
    int pixel (Frame) const;
    StudioTransport& transport_;
    StudioTake draft_;
    std::vector<int> lanes_;
    int lane_;
    Frame cursor_, left_, right_;
    bool playing_ = false, closed_ = false, accepted_ = false, error_ = false, dragging_ = false, scrubbing_ = false;
    Rect header_, sidebar_, inspector_, field_, canvas_, ruler_, footer_;
    VideoFrames pictures_;
    juce::Image picture_;
    int pictureFrame_ = -1;
    Rect screen_;
    juce::ListBox list_;
    juce::ComboBox layout_, monitor_, role_, range_;
    juce::Slider x_, y_, width_, lfe_, target_, ceiling_;
    juce::TextEditor origin_;
    juce::TextButton play_ { u8 ("试听") }, apply_ { u8 ("应用并返回") }, close_ { u8 ("取消") },
        mute_ { u8 ("静音") }, solo_ { u8 ("独听") }, centre_ { u8 ("中置") }, reset_ { u8 ("重置位置") },
        add_ { u8 ("加关键帧") }, remove_ { u8 ("删帧") }, clear_ { u8 ("清空") }, deliver_ { u8 ("交付后期包…") };
    juce::String message_;
    std::unique_ptr<juce::FileChooser> chooser_;
    juce::File output_;
    std::unique_ptr<SpatialJob> job_;
    std::thread worker_;
    std::atomic<bool> done_ {};
    juce::Result result_ = juce::Result::ok();
};
}
