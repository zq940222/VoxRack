#pragma once
#include <juce_graphics/juce_graphics.h>
#include <optional>

namespace voxrack {
struct StudioTake;
struct StudioEdit;

// Picture is conformed to a rational frame rate once on import.
// first/last select a half-open range in picture frames, at is in project samples.
struct VideoTrack
{
    juce::String id, title;
    int num = 0, den = 1, frames = 0, first = 0, last = 0;
    juce::int64 at = 0;
    bool hasAudio = false;
    bool operator== (const VideoTrack&) const = default;
    bool valid() const;
    juce::int64 sample (int frameIndex, double rate) const;
    int frame (juce::int64 position, double rate) const;
    juce::var encode() const;
    static std::optional<VideoTrack> decode (const juce::var&);
    juce::String asset (const char* suffix) const { return "video_" + id + suffix; }
    juce::String guide() const { return "clip_" + id + ".wav"; }
    static bool isAsset (const juce::String&);
    static juce::File tool (const char*);
    int guideLane (const StudioEdit&) const;
    static bool place (StudioTake&, juce::int64 at);
};

class VideoFrames
{
public:
    bool open (const juce::File&, const VideoTrack&);
    juce::Image read (int index);
    void close();
private:
    std::unique_ptr<juce::FileInputStream> stream_;
    std::vector<juce::int64> offsets_;
};
}
