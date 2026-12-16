#pragma once
#include "state/SceneManager.h"

namespace voxrack {
juce::String pitchName (int midi, bool octave = true);

struct SongEstimate
{
    int root = 0, low = 0, high = 0;
    bool minor = false, valid = false;
    float margin = 0;
    int shift (int bottom, int top) const;
    static SongEstimate analyze (const float*, int n, double rate);
    static SongEstimate fromFile (const juce::File&, const std::atomic<bool>& cancel);
};

struct SingingReport
{
    struct Issue { double time; juce::String text; };
    std::vector<Issue> issues;
    int low = 0, high = 0, clips = 0, voiced = 0;
    float deviation = 0, inTune = 0, bias = 0;
    VoiceAnalysisReport timbre;
    juce::String summary() const;
    static SingingReport analyze (const float*, int, double, const TuneSettings&);
    static SingingReport fromFile (const juce::File&, const TuneSettings&, const std::atomic<bool>& cancel);
};

struct VoiceProfiles
{
    struct Entry
    {
        juce::String name, mic, when;
        int low = 0, high = 0;
        VoiceAnalysisReport timbre;
        ScenePreset scene;
    };
    std::vector<Entry> items;
    void add (juce::String, juce::String, const SingingReport&, const ScenePreset&);
    bool save (const juce::File&) const;
    bool load (const juce::File&);
};
}
