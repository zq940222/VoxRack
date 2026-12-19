#pragma once
#include "dsp/VocalDspParams.h"
#include <juce_audio_basics/juce_audio_basics.h>

namespace voxrack {
struct PitchTracker
{
    void prepare (double rate);
    bool push (float sample) noexcept;
    float hz = 0, confidence = 0;
    static float midi (float frequency) { return 69.f + 12.f * std::log2 (frequency / 440.f); }
private:
    void detect() noexcept;
    std::array<float, 1024> ring {};
    float downRate = 12000, sum = 0;
    int write = 0, filled = 0, decimate = 4, phase = 0, countdown = 0, hop = 120;
};

struct PitchPoint
{
    float hz = 0, confidence = 0, correction = 0;
    int target = 0;
};

class VocalTune
{
public:
    VocalTune();
    ~VocalTune();
    void prepare (double rate);
    void process (juce::AudioBuffer<float>&, const TuneSettings&, juce::AudioBuffer<float>* early = nullptr) noexcept;
    static int earlyLatency (double rate) noexcept;
    int latency() const { return delay_.load(); }
    int latencyFor (const TuneSettings&) const;
    std::atomic<bool> monitor {}, stage {};
    float frequency() const { return frequency_.load(); }
    void compareMix (const juce::AudioBuffer<float>& voice, const juce::AudioBuffer<float>& music) noexcept;
    float balanceDb() const { return balance_.load(); }
    float presenceDb() const { return presence_.load(); }
    // Only the message thread drains this preview queue. No raw audio is written to disk.
    void drain (std::vector<PitchPoint>&, std::vector<float>& mono, double& rate);
private:
    struct State;
    std::unique_ptr<State> state_;
    std::atomic<int> delay_ {};
    std::atomic<float> frequency_ {}, balance_ { -100 }, presence_ { -100 };
    juce::CriticalSection prepareLock_;
};
}
