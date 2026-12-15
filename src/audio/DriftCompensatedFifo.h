#pragma once

#include <juce_core/juce_core.h>

#include <atomic>
#include <cstdint>
#include <vector>

namespace voxrack {

class DriftCompensatedFifo
{
public:
    DriftCompensatedFifo();
    ~DriftCompensatedFifo() = default;

    void prepare (double nominalSampleRate, int capacitySamples = 16384, int targetFillSamples = 1024);
    // Consumer only, before its first block and after device format changes.
    void setOutputFormat (double sampleRate, int blockSize) noexcept;
    void reset();

    void pushStereo (const float* left, const float* right, int numSamples) noexcept;
    void popStereoResampled (float* leftOut, float* rightOut, int numSamples) noexcept;

    int getAvailableSamples() const noexcept;
    uint64_t getUnderrunCount() const noexcept;
    uint64_t getOverrunCount() const noexcept;

private:
    static constexpr double kMaxStepOffset = 0.01;
    static constexpr double kFillSmoothTauSec = 0.05;
    static constexpr double kNaturalFreqRadPerSec = 2.0;
    static constexpr double kDampingRatio = 1.0;

    juce::AbstractFifo fifo_;
    std::vector<float> bufferL_;
    std::vector<float> bufferR_;

    double nominalSampleRate_ = 48000.0;
    double outputSampleRate_ = 48000.0;
    int requestedFill_ = 1024;
    int capacitySamples_ = 0;
    int targetFillSamples_ = 1024;

    double kp_ = 0.0;
    double ki_ = 0.0;

    // Consumer-only state
    bool primed_ = false;
    bool historyValid_ = false;
    float prevL_ = 0.0f;
    float prevR_ = 0.0f;
    float currL_ = 0.0f;
    float currR_ = 0.0f;
    double fracPhase_ = 0.0;
    double smoothedFill_ = 0.0;
    double integrator_ = 0.0;
    double readStep_ = 1.0;

    std::atomic<uint64_t> underrunCount_ { 0 };
    std::atomic<uint64_t> overrunCount_ { 0 };
};

} // namespace voxrack
