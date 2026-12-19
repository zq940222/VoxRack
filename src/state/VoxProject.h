#pragma once

#include "state/SceneManager.h"
#include "state/Setlist.h"

namespace voxrack {

// A .voxproject is a movable directory. Recordings are live, append-only
// takes, independent of revisions to the mix and song document.
struct VoxProject
{
    MusicMap music;
    SessionState session;
    Setlist setlist;
    juce::var console;
    std::vector<ScenePreset> scenes;

    static juce::Result createPractice (const juce::File& destination);
    static juce::File recordings (const juce::File& root) { return root.getChildFile ("Recordings"); }
    juce::Result save (const juce::File& root, bool automatic = false) const;
    juce::Result load (const juce::File& document, juce::File* missing = nullptr);
    static juce::Result copyTake (const juce::File& take, const juce::File& destination);
};
}
