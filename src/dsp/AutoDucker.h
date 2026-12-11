#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <atomic>

namespace voxrack {

struct AutoDuckerParams
{
    bool enabled = false;
    float thresholdDb = -25.0f;
    float depthDb = -12.0f;
    float releaseMs = 100.0f;
};

class AutoDucker
{
public:
    AutoDucker();
    ~AutoDucker() = default;

    void prepare (double sampleRate, int maxBlockSize);
    void reset();
    void setParams (const AutoDuckerParams& params);

    void process (juce::AudioBuffer<float>& bgmBuffer,
                  const juce::AudioBuffer<float>& sidechainMic);

    // Returns current ducking attenuation in dB (0.0f when idle, <= 0.0f while ducking).
    float getCurrentDuckDb() const noexcept;

private:
    void pullLatestParams() noexcept;
    void updateReleaseCoeff (float releaseMs) noexcept;

    static double calcTimeCoeff (double timeMs, double sampleRate) noexcept;

    // Lock-free triple buffer for wait-free SPSC parameter handoff
    std::array<AutoDuckerParams, 3> paramSlots_ {};
    int writeSlotIndex_ = 0;
    int readSlotIndex_ = 1;
    std::atomic<int> sharedSlotState_ { 2 };

    AutoDuckerParams activeParams_ {};
    float cachedReleaseMs_ = -1.0f;

    double sampleRate_ = 48000.0;
    int maxBlockSize_ = 512;

    double attackCoeff_ = 0.0;
    double detectorReleaseCoeff_ = 0.0;
    double releaseCoeff_ = 0.0;

    double detectorEnv_ = 0.0;
    double currentDuckDb_ = 0.0;

    std::atomic<float> currentDuckDbAtomic_ { 0.0f };
};

} // namespace voxrack
