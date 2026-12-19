#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include "dsp/VocalDspParams.h"

#include <array>
#include <atomic>
#include <vector>

namespace voxrack {

class LiveAnalysis;
class VocalTune;
class VocalChannelDsp
{
public:
    VocalChannelDsp();
    ~VocalChannelDsp() = default;

    void prepare (double sampleRate, int maxBlockSize, int numChannels);
    void reset();
    void setParams (const VocalChainParams& params);
    void process (juce::AudioBuffer<float>& buffer, LiveAnalysis* analysis = nullptr, VocalTune* pitch = nullptr,
                  juce::AudioBuffer<float>* early = nullptr);
    struct Meter
    {
        float inputDb = -100, outputDb = -100;
        std::array<float, 3> reduction {};
    };
    Meter meter (VocalChainParams::Module) const noexcept;
    const VocalChainParams& audioParams() const noexcept { return activeParams_; } // audio thread only
    float getCompressorGainReductionDb() const noexcept;

private:
    struct BiquadCoeffs
    {
        double b0 = 1.0;
        double b1 = 0.0;
        double b2 = 0.0;
        double a1 = 0.0;
        double a2 = 0.0;
    };

    struct BiquadState
    {
        double z1 = 0.0;
        double z2 = 0.0;
    };

    struct BiquadFilter
    {
        BiquadCoeffs coeffs;
        std::vector<BiquadState> states;
        bool active = true;

        void prepare (int numChannels);
        void reset() noexcept;
        void setIdentity() noexcept;
        void setHighPass (double sampleRate, double freqHz, double q) noexcept;
        void setLowShelf (double sampleRate, double freqHz, double gainDb, double q) noexcept;
        void setPeak (double sampleRate, double freqHz, double gainDb, double q) noexcept;
        void setHighShelf (double sampleRate, double freqHz, double gainDb, double q) noexcept;
        void setBandPass (double sampleRate, double freqHz, double q) noexcept;
        double processSample (int channel, double input) noexcept;
    };

    void pullLatestParams() noexcept;
    void updateEqCoefficients (const VocalEqParams& eq) noexcept;
    void updateDeEsserCoefficients (const DeEsserParams& deEsser) noexcept;
    void processNoiseGate (juce::AudioBuffer<float>& buffer, const NoiseGateParams& gate) noexcept;
    void processEq (juce::AudioBuffer<float>& buffer, const VocalEqParams& eq) noexcept;
    void processCompressor (juce::AudioBuffer<float>& buffer, const CompressorParams& comp) noexcept;
    void processDeEsser (juce::AudioBuffer<float>& buffer, const DeEsserParams& deEsser) noexcept;

    struct Level
    {
        std::atomic<float> input { -100 }, output { -100 };
        std::array<std::atomic<float>, 3> reduction {};
    };
    std::array<Level, VocalChainParams::count> levels_;
    struct Detector
    {
        double env = 0, reduction = 0, attack = 0, release = 0;
        void configure (double ms, double recovery, double rate);
        double track (double peak, double threshold, double slope, double limit);
    };
    std::array<Detector, 3> eqDetectors_, bandDetectors_;
    std::array<BiquadFilter, 3> resonators_;
    juce::dsp::LinkwitzRileyFilter<double> lowSplit_, highSplit_, alignLow_;
    std::array<juce::SmoothedValue<float>, 3> bandGain_;
    void processDynamic (juce::AudioBuffer<float>&);
    void processMulti (juce::AudioBuffer<float>&);

    static double calcTimeCoeff (double timeMs, double sampleRate) noexcept;

    // Lock-free triple buffer for real-time safe parameter handoff
    std::array<VocalChainParams, 3> paramSlots_ {};
    int writeSlotIndex_ = 0;
    int readSlotIndex_ = 1;
    std::atomic<int> sharedSlotState_ { 2 };

    VocalChainParams activeParams_ {};
    VocalEqParams cachedEqParams_ {};
    float cachedDeEsserFreqHz_ = -1.0f;
    bool coeffsNeedUpdate_ = true;

    double sampleRate_ = 48000.0;
    int maxBlockSize_ = 512;
    int numChannels_ = 2;

    // Noise Gate state
    double gateEnv_ = 0.0;
    double gateGain_ = 1.0;
    int gateHoldSamplesRemaining_ = 0;

    // Vocal EQ filters (HPF + 4-band)
    BiquadFilter hpfFilter_;
    BiquadFilter lowShelfFilter_;
    BiquadFilter mid1Filter_;
    BiquadFilter mid2Filter_;
    BiquadFilter highShelfFilter_;

    // Compressor state
    double compGrDb_ = 0.0;
    std::atomic<float> compressorGainReductionDb_ { 0.0f };
    juce::SmoothedValue<float> makeupGainSmoother_;

    // De-Esser state
    BiquadFilter deEsserSidechainFilter_;
    double deEsserEnv_ = 0.0;
    double deEsserGrDb_ = 0.0;
};

} // namespace voxrack
