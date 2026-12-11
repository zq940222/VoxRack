#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include <array>
#include <atomic>

namespace voxrack {

struct ReverbParams
{
    bool enabled = false;
    float roomSize = 0.5f;
    float damping = 0.5f;
    float preDelayMs = 20.0f;
    float wetLevel = 0.35f;
};

struct DelayParams
{
    bool enabled = false;
    float timeMs = 250.0f;
    float feedback = 0.35f;
    float lowPassHz = 4000.0f;
    float wetLevel = 0.3f;
};

class VocalFxBus
{
public:
    VocalFxBus();
    ~VocalFxBus() = default;

    void prepare (double sampleRate, int maxBlockSize);
    void reset();

    void setReverbParams (const ReverbParams& params);
    void setDelayParams (const DelayParams& params);

    void processSend (const juce::AudioBuffer<float>& vocalInput,
                      float reverbSendGain,
                      float delaySendGain,
                      juce::AudioBuffer<float>& fxOutput);

    void processSend (const juce::AudioBuffer<float>& vocalInput,
                      const float* reverbSendGains,
                      const float* delaySendGains,
                      juce::AudioBuffer<float>& fxOutput);

private:
    template <typename RevGainFn, typename DlyGainFn>
    void processSendImpl (const juce::AudioBuffer<float>& vocalInput,
                          RevGainFn&& getRevSend,
                          DlyGainFn&& getDlySend,
                          juce::AudioBuffer<float>& fxOutput);
    void pullLatestReverbParams() noexcept;
    void pullLatestDelayParams() noexcept;
    void applyReverbParams (const ReverbParams& params) noexcept;

    // Lock-free triple buffers for wait-free SPSC parameter handoff
    std::array<ReverbParams, 3> reverbSlots_ {};
    int reverbWriteSlot_ = 0;
    int reverbReadSlot_ = 1;
    std::atomic<int> reverbSharedState_ { 2 };

    std::array<DelayParams, 3> delaySlots_ {};
    int delayWriteSlot_ = 0;
    int delayReadSlot_ = 1;
    std::atomic<int> delaySharedState_ { 2 };

    ReverbParams activeReverb_ {};
    DelayParams activeDelay_ {};

    float cachedRoomSize_ = -1.0f;
    float cachedDamping_ = -1.0f;
    bool reverbParamsDirty_ = true;

    double sampleRate_ = 48000.0;
    int maxBlockSize_ = 512;
    int maxPreDelaySamples_ = 9600;
    int maxDelaySamples_ = 96000;

    // Pre-allocated stereo scratch buffers (allocated only in prepare)
    juce::AudioBuffer<float> reverbBuffer_;
    juce::AudioBuffer<float> delayBuffer_;

    // Reverb path: pre-delay + stereo algorithmic reverb
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::Linear> preDelayLine_;
    juce::dsp::Reverb reverb_;

    // Stereo Delay path: Lagrange3rd fractional delay + 1-pole feedback low-pass IIR
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::Lagrange3rd> delayLine_;
    std::array<double, 2> delayLpState_ { 0.0, 0.0 };

    // 20 ms parameter smoothers (avoid zipper noise on wet/delay time changes)
    juce::SmoothedValue<float> revWetSmoother_;
    juce::SmoothedValue<float> dlyWetSmoother_;
    juce::SmoothedValue<float> delaySamplesSmoother_;
};

} // namespace voxrack
