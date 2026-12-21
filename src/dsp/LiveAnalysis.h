#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <atomic>
#include <memory>

namespace voxrack {

class VocalComparison
{
public:
    VocalComparison();
    ~VocalComparison();
    void prepare (double rate, int blockSize, int maxLatency);
    void process (const juce::AudioBuffer<float>& dry, juce::AudioBuffer<float>& full,
                  juce::AudioBuffer<float>* prefix, int delay, bool bypass, bool match, int cueDelay = 0) noexcept;
    void scaleReturns (juce::AudioBuffer<float>& fx) const noexcept;
    float inputDb() const { return before_.load(); }
    float outputDb() const { return after_.load(); }
    float gainDb() const { return gain_.load(); }
private:
    struct State;
    std::unique_ptr<State> state_;
    std::atomic<float> before_ { -100 }, after_ { -100 }, gain_ { 0 };
};

// Single audio producer. Spectrum computation and consumption belong to the UI thread.
class LiveAnalysis
{
public:
    static constexpr int fftOrder = 12, fftSize = 1 << fftOrder;
    using Bins = std::array<float, fftSize / 2 + 1>;
    struct Spectrum { Bins pre, post; };

    LiveAnalysis();
    ~LiveAnalysis();
    void prepare (double rate);
    void pushEq (const juce::AudioBuffer<float>&, bool post) noexcept;
    const Spectrum& readSpectrum();
    void measure (const juce::AudioBuffer<float>& stream) noexcept;
    void measureSurround (const juce::AudioBuffer<float>&) noexcept;
    void requestReset() noexcept { reset_.store (true); }
    float shortTerm() const noexcept { return short_.load(); }
    float integrated() const noexcept { return integrated_.load(); }
    float truePeak() const noexcept { return peak_.load(); }

private:
    void measureChannels (const juce::AudioBuffer<float>&, int channels) noexcept;
    struct State;
    std::unique_ptr<State> state_;
    std::atomic<float> short_ { -100 }, integrated_ { -100 }, peak_ { -100 };
    std::atomic<bool> reset_ { false };
};
}
