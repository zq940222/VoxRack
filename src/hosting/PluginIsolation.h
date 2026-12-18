#pragma once

#include "hosting/PluginRack.h"
#include <functional>

namespace voxrack {

struct IsolatedSlot
{
    juce::PluginDescription description;
    PluginSlotSnapshot snapshot;
};
using RackPlan = std::vector<IsolatedSlot>;

std::unique_ptr<juce::KnownPluginList::CustomScanner> makeProcessScanner (std::function<bool()> cancelled);
int runPluginWorker (const juce::String& token);

// One mapping, process and timeline per generation. Only render() and latency()
// are called on the audio thread. No host pointer crosses the process boundary.
class IsolatedRack
{
public:
    enum class Status { loading, ready, failed };
    IsolatedRack (RackPlan, double rate, int frames, int buffering);
    ~IsolatedRack();
    Status status() const noexcept;
    bool waitUntilReady() const;
    bool takeFault() noexcept;
    bool takeSnapshotError() noexcept;
    void resetFailed (int frames, int blocks) noexcept;
    void setBuffering (int blocks) noexcept;
    void setSystemSleeping (bool) noexcept;
    int latency() const noexcept;
    int processId() const noexcept;
    PluginRack::LateBlocks lateBlocks() const noexcept;
    void render (juce::AudioBuffer<float>&, int latencyBudget, RackSchedule*, const PluginRack& owner) noexcept;
    bool renderOffline (juce::AudioBuffer<float>&);
    PluginRack::Performance performance (int slot) const;
    RackPlan capture (bool fresh);
    void editFailedPlan (RackPlan);
    void editor (int slot);
    void bypass (int slot, bool bypassed);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace voxrack
