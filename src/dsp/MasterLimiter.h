#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include <array>
#include <atomic>

namespace voxrack {

class MasterLimiter
{
public:
    MasterLimiter();
    ~MasterLimiter() = default;

    void prepare (double sampleRate, int maxBlockSize, int numChannels);
    void reset();
    void setParams (bool enabled, float ceilingDb, float releaseMs);
    void process (juce::AudioBuffer<float>& buffer);

private:
    struct Params
    {
        bool enabled = true;
        float ceilingDb = -1.0f;
        float releaseMs = 50.0f;
    };

    void pullLatestParams() noexcept;
    void applyLimiterParams (const Params& params) noexcept;

    std::array<Params, 3> paramSlots_ {};
    int writeSlotIndex_ = 0;
    int readSlotIndex_ = 1;
    std::atomic<int> sharedSlotState_ { 2 };

    Params activeParams_ {};
    float cachedCeilingDb_ = 1.0f;
    float cachedReleaseMs_ = -1.0f;
    bool paramsNeedUpdate_ = true;

    double sampleRate_ = 48000.0;
    int maxBlockSize_ = 512;
    int numChannels_ = 2;

    juce::dsp::Limiter<float> limiter_;
};

} // namespace voxrack
