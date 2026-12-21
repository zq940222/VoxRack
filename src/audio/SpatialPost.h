#pragma once
#include "audio/RecordingStudio.h"

namespace voxrack {
// WAVE order FL FR FC LFE BL BR [SL SR]. All DSP runs off the audio callback.
class SpatialFold
{
public:
    void prepare (double rate, int channels);
    void mix (const juce::AudioBuffer<float>&, juce::AudioBuffer<float>&, int count, bool headphones);
private:
    struct Ear
    {
        std::vector<float> delay;
        size_t cursor = 0;
        float low = 0, pole = 0, gain = 0;
    };
    std::array<std::array<Ear, 2>, 8> ears_;
    int size_ = 0;
};

class SpatialRenderer
{
public:
    using Buffer = juce::AudioBuffer<float>;
    bool open (const StudioTake&, SpatialMonitor = SpatialMonitor::headphones);
    bool read (Buffer&, Frame, int count);
    bool preview (Buffer&, Frame, int count);
    const Buffer& group (int index) const { return groups_[size_t (index)]; }
private:
    struct Lane;
    std::vector<std::shared_ptr<Lane>> lanes_;
    std::array<Buffer, 3> groups_;
    Buffer scratch_, sum_;
    SpatialFold fold_;
    SpatialMonitor mode_ = SpatialMonitor::headphones;
    int channels_ = 0;
    double rate_ = 0;
    Frame cursor_ = -1;
};

struct SpatialJob
{
    juce::Result deliver (const StudioTake&, const juce::File& destination, Frame start, Frame end);
    std::atomic<bool> cancel {};
    std::atomic<float> progress {};
    float lufs = -100, peak = -100, gain = 0;
};
}
