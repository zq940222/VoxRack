#pragma once
#include "audio/RecordingStudio.h"

namespace voxrack {
struct ProductionPlan
{
    bool parts = true, timing = true, harmony = false;
    int correction = 60;
    float target = -14, enhance = 50;
};

// A single-use proposal owns only the files it printed. Applying the edit
// transfers the clips to the take; the preview never enters its history.
class ProductionDraft
{
public:
    enum Stage { prepare, tempo, chords, notes, voices, mix, master, complete };
    ~ProductionDraft();
    juce::Result build (StudioJob&, const StudioTake&, ProductionPlan);
    juce::Result commit (const StudioTake* current);
    std::atomic<Stage> stage { prepare };
    StudioTake take;
    juce::File preview;
    MasterReport report;
    juce::String voiceSummary;
    static int sources (const StudioTake&, bool parts);
private:
    void discard();
    std::vector<juce::File> clips_;
};
}
