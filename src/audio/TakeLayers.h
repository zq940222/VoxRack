#pragma once
#include "audio/RecordingStudio.h"

namespace voxrack {

struct LayerBlend
{
    int inMs = 5, outMs = 5;
    bool equalPower = false;
    int tracks = 0xfff3;
};

// at/length belong to the destination timeline. offset/count belong to the
// uninterrupted device-rate capture shared by all passes in this batch.
struct TakeLayer
{
    StudioTake raw;
    Frame at = 0, length = 0, offset = 0, count = 0;
    juce::String batchId;
    bool archived = false;
    bool setDetails (juce::String name, bool star, bool archive);
    Frame end() const { return at + length; }
    Frame sourceAt (Frame f) const;
    juce::Result splice (StudioJob&, StudioTake&, Frame first, Frame last,
                         std::vector<juce::File>* created = nullptr, LayerBlend = {}) const;
    static std::vector<TakeLayer> load (const StudioTake&);
    static void prepareClicks (PunchPlan&, const MusicMap&, double begin);
    static bool prepareGuide (PunchPlan&, const StudioTake&, Frame first, Frame last, bool fullMix = false,
                              const std::atomic<bool>* cancelled = nullptr);
    static bool store (const PunchPlan&, const juce::File& folder, int mask, Frame first,
                       Frame length, Frame captured, bool newTake, const Stem::Names& names = {});
};
}
