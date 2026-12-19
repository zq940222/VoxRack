#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <vector>

namespace voxrack {

// Owned by the primary device. Arm and detach under its callback lock.
// Only the audio thread advances the cursor. Correlation runs off the audio thread.
class LoopbackProbe
{
public:
    void arm (double rate);
    void process (const float* input, float* output, int frames) noexcept;
    bool complete() const noexcept { return cursor >= static_cast<int> (capture.size()); }
    int measure() const noexcept; // Samples, or -1 for an unreliable result.

private:
    static constexpr int length = 511;
    std::array<float, length> burst {};
    std::vector<float> capture;
    int cursor = 0, lead = 0, limit = 0, spacing = 0;
    bool invalid = false;
};

} // namespace voxrack
