#pragma once
#include "audio/RecordingStudio.h"

namespace voxrack {
// Single-use worker. Publish only after the adapter and all media checks succeed.
struct ProjectExchange
{
    juce::Result write (const StudioTake&, const juce::File&, bool render);
    juce::Result read (const juce::File&, const juce::File& library, const MusicMap* project = nullptr);
    std::atomic<bool> cancel {};
    std::atomic<float> progress {};
    juce::File output;
    int tracks = 0, clips = 0, notes = 0;

private:
    juce::Result bridge (const juce::File& work, const juce::File&, bool reading, juce::var&);
};
}
