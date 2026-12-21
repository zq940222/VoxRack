#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <map>

namespace voxrack {
struct SpatialTrack
{
    using Point = std::pair<int, int>;
    int x = 0, y = 0, width = 100, lfe = -60, role = 0;
    std::map<juce::int64, Point> path;
    static constexpr size_t maxKeys = 4096;
    std::pair<float, float> position (juce::int64 frame) const;
    int group (int lane) const;
    juce::var encode() const;
    bool decode (const juce::var&);
    bool operator== (const SpatialTrack&) const = default;
};

struct SpatialSettings
{
    int channels = 6, target = -23, ceiling = -1, originSeconds = 0;
    juce::var encode() const;
    bool decode (const juce::var&);
    bool operator== (const SpatialSettings&) const = default;
};

enum class SpatialMonitor { normal, headphones, stereo, dialogue, music, effects, international };
}
