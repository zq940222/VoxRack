#include "audio/LoopbackProbe.h"

namespace voxrack {

void LoopbackProbe::arm (double rate)
{
    cursor = 0;
    invalid = false;
    lead = juce::roundToInt (rate * 0.05);
    limit = juce::roundToInt (rate * 0.25);
    spacing = limit + length + lead;
    capture.resize (static_cast<size_t> (lead + 2 * spacing));
    // Reproducible, band-limited pseudo-noise. Invert the second burst.
    juce::Random random (83191);
    float previous = 0;
    for (auto& x : burst)
    {
        const float next = random.nextBool() ? 1.f : -1.f;
        x = (previous + next) * 0.015625f;
        previous = next;
    }
}

void LoopbackProbe::process (const float* input, float* output, int frames) noexcept
{
    for (int i = 0; i < frames; ++i)
    {
        const float x = input ? input[i] : 0;
        if (output) output[i] = 0;
        if (complete()) continue;
        if (! input || ! output || ! std::isfinite (x) || std::abs (x) >= 0.999f) invalid = true;
        capture[static_cast<size_t> (cursor)] = x;
        const int t = cursor++ - lead;
        if (t < 0 || ! output) continue;
        const int j = t % spacing;
        if (j < length) output[i] = (t < spacing ? 1.f : -1.f) * burst[static_cast<size_t> (j)];
    }
}

int LoopbackProbe::measure() const noexcept
{
    if (invalid || ! complete() || capture.empty()) return -1;
    auto rmsOf = [] (const float* p)
    {
        float sum = 0;
        for (int i = 0; i < length; ++i) sum += p[i] * p[i];
        return std::sqrt (sum / length);
    };
    const float referenceRms = rmsOf (burst.data());
    int offsets[2] {};
    float scores[2] {};
    for (int pass = 0; pass < 2; ++pass)
    {
        const auto* window = capture.data() + lead + pass * spacing;
        for (int lag = 0; lag <= limit; ++lag)
        {
            const auto* p = window + lag;
            const float rms = rmsOf (p);
            if (rms < 0.0001f) continue;
            float dot = 0;
            for (int i = 0; i < length; ++i) dot += p[i] * burst[static_cast<size_t> (i)];
            const float score = dot / (rms * referenceRms * length);
            if (std::abs (score) > std::abs (scores[pass]))
            {
                offsets[pass] = lag;
                scores[pass] = score;
            }
        }
        if (std::abs (scores[pass]) < 0.45f) return -1;
    }
    if (scores[0] * scores[1] >= 0 || std::abs (offsets[0] - offsets[1]) > 2) return -1;
    return (offsets[0] + offsets[1] + 1) / 2;
}

} // namespace voxrack
