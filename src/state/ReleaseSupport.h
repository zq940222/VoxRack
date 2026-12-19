#pragma once
#include "state/SceneManager.h"
#include <optional>

namespace voxrack {
// The clean snapshot is replaced only when quitting. Checkpoints contain
// built-in parameters, never calls to running third-party plug-ins.
class ReleaseSession
{
public:
    explicit ReleaseSession (juce::File directory) : root (std::move (directory)) {}
    bool begin (SessionState&);
    bool previous (SessionState&) const;
    bool checkpoint (const SessionState&) const;
    bool finish (const SessionState&);
    int guidePage() const;
    bool rememberPage (int) const;
    bool newToGuide() const { return ! file ("welcome-v1.txt").existsAsFile(); }
    bool beginner() const;
    bool setBeginner (bool);
    bool first = false, recovery = false, writable = true;
private:
    juce::File file (const char* name) const { return root.getChildFile (name); }
    juce::File root;
};

struct AudioHealth
{
    static double rateFor (const juce::Array<double>& available, double target);
    static std::optional<float> suggestGain (float peakDb);
    void update (double load, int xruns);
    int dropouts = 0, previous = -1, high = 0, low = 0;
    bool busy = false;
    double cpu = 0, peak = 0;
};
}
