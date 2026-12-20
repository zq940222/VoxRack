#pragma once
#include "audio/RecordingStudio.h"
#include "hosting/PluginIsolation.h"

namespace voxrack {
// Only locally scanned descriptions are eligible for loading. Project files
// contain identifiers and state, never executable paths or descriptions.
struct StudioPlugins
{
    juce::Array<juce::PluginDescription> known;
    std::unique_ptr<IsolatedRack> create (const TrackInsert&, double rate) const;
};
}
