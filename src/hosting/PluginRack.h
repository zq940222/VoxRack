#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_core/juce_core.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace voxrack {

class PluginManager;
class IsolatedRack;
struct IsolatedSlot;
struct RackSchedule;

struct PluginSlotSnapshot
{
    juce::String identifierString;
    juce::String name;
    bool bypassed = false;
    juce::String stateBase64;
};

/**
 * Lock-free serial insert rack for hosting VST3/AU AudioPluginInstances.
 *
 * Mutations on the message/UI thread publish an immutable ActiveChain snapshot
 * atomically and drain any in-flight audio callback via a Dekker handshake
 * before retiring old chain snapshots or plugin instances.
 *
 * The audio callback (`process`) performs zero heap allocations, zero blocking
 * locks, and zero file I/O, applying a smooth 20 ms linear fade-out/fade-in
 * envelope whenever the active chain generation changes.
 */
class PluginRack : private juce::Timer
{
public:
    static constexpr int kDefaultSlots = 4;
    static constexpr int kMaxSlots = 8;
    static constexpr int kMaxFadeChannels = 8;

    explicit PluginRack (int numSlots = kDefaultSlots);
    ~PluginRack() override;

    void prepare (double sampleRate, int maxBlockSize);
    // Worker only. The host advances the exclusive end of fully expired jobs.
    struct WorkerJob
    {
        const std::atomic<uint64_t>& discardThrough;
        uint64_t sequence;
        bool truncated = false;
    };
    // Copies the zero-latency prefix before the first delayed insert, if present.
    // A concurrent call on this same rack leaves its buffer untouched and returns false.
    bool process (juce::AudioBuffer<float>& buffer, juce::AudioBuffer<float>* prefix = nullptr,
                  int latencyBudget = 16384, RackSchedule* schedule = nullptr, WorkerJob* job = nullptr) noexcept;

    // For offline Studio renders only. No pipeline delay, rejects missing output.
    void setOffline() noexcept { buffering_ = 0; }
    bool processOffline (juce::AudioBuffer<float>&);
    void insertAsync (int, const juce::PluginDescription&, std::function<bool()> mayPublish,
                      std::function<void (bool)> finished);
    void setStableBuffering (bool);
    void setSystemSleeping (bool);
    int workerProcessId() const;
    struct LateBlocks
    {
        uint64_t queued = 0, processing = 0, gap = 0;
        uint64_t staggered = 0, scheduledWakes = 0;
        double peakQueueUs = 0, peakRenderUs = 0, peakBlockCpuUs = 0;
        uint64_t overTwoPeriods = 0, cpuOverTwoPeriods = 0, truncated = 0;
        // Includes skipped and truncated packets retired by this worker.
        uint64_t completed = 0;
        uint64_t renderThreadId = 0;
        int64_t activeStart = 0, peakStart = 0;
        uint64_t total() const noexcept { return queued + processing + gap; }
    };
    LateBlocks lateBlocks() const;
    uint64_t missedBlocks() const;

    bool setSlotInstance (int slotIndex,
                          std::unique_ptr<juce::AudioPluginInstance> instance,
                          const juce::String& displayName,
                          const juce::String& identifier);
    void clearSlot (int slotIndex);
    void setSlotBypassed (int slotIndex, bool bypassed);
    bool moveSlot (int fromIndex, int toIndex);

    struct Performance { float loadPercent = 0; int latency = 0; float inputDb = -100, outputDb = -100; };
    Performance performance (int slotIndex) const;
    int getTotalLatencySamples() const noexcept;

    std::vector<PluginSlotSnapshot> captureSnapshots() const;
    bool restoreSlotState (int slotIndex, const juce::String& stateBase64);
    bool applySnapshots (const std::vector<PluginSlotSnapshot>& snapshots, PluginManager* pluginManager,
                         bool requireAll = false);

    void openEditorWindow (int slotIndex);
    void closeAllEditorWindows();

    // Read-only UI inspection helpers
    int getNumSlots() const noexcept;
    bool isSlotOccupied (int slotIndex) const;
    bool isSlotBypassed (int slotIndex) const;
    bool slotFailed (int slotIndex) const;
    bool takeFault() noexcept;
    bool takeSnapshotError() noexcept;
    juce::String getSlotDisplayName (int slotIndex) const;
    juce::String getSlotIdentifier (int slotIndex) const;

private:
    class EditorWindow;

    struct SlotData
    {
        std::unique_ptr<juce::AudioPluginInstance> instance;
        std::unique_ptr<EditorWindow> editorWindow;
        juce::String displayName;
        juce::String identifier;
        bool bypassed = false;
        bool editorClosePending = false;
        uint64_t editorCloseGeneration = 0;
    };

    struct LatencyTracker;
    struct ActiveSlot
    {
        std::shared_ptr<LatencyTracker> latency;
        juce::AudioPluginInstance* instance = nullptr;
        bool bypassed = false;
    };

    struct ActiveChain
    {
        std::array<ActiveSlot, static_cast<size_t> (kMaxSlots)> slots {};
        std::shared_ptr<IsolatedRack> remote;
        int numSlots = 0;
        uint64_t generation = 0;
    };

    bool isValidSlotIndex (int slotIndex) const noexcept;
    void publishChainLocked (bool planChanged = true);
    void drainAudioThread() const noexcept;
    bool prepareInstance (juce::AudioPluginInstance&) const noexcept;
    void failSlotLocked (int slotIndex);

    void timerCallback() override;
    enum class ReplaceMode { load, prepare, edit };
    bool replaceRemoteLocked (std::vector<IsolatedSlot>, ReplaceMode = ReplaceMode::load);
    bool editRemoteLocked (std::vector<IsolatedSlot>);
    void installRemoteLocked (std::shared_ptr<IsolatedRack>);
    struct Pending;
    std::unique_ptr<Pending> pending_;
    std::shared_ptr<IsolatedRack> remote_;
    int buffering_ = 1;

    const int numSlots_;
    std::shared_ptr<std::atomic<bool>> aliveToken_ { std::make_shared<std::atomic<bool>> (true) };
    mutable juce::CriticalSection stateMutex_; // Non-RT threads only; never acquired in process()
    std::array<SlotData, static_cast<size_t> (kMaxSlots)> slots_;

    std::unique_ptr<ActiveChain> currentChainOwner_;
    std::atomic<const ActiveChain*> activeChain_ { nullptr };
    uint64_t planRevision_ = 0, insertSequence_ = 0;

    std::atomic_flag rendering_ = ATOMIC_FLAG_INIT;
    mutable std::atomic<int> inFlightReaders_ { 0 };
    std::atomic<bool> audioSuspended_ { false };
    std::atomic<int> fadeTotalSamples_ { 960 };

    double sampleRate_ = 48000.0;
    int maxBlockSize_ = 512;
    bool prepared_ = false;

    std::atomic<bool> fault_ {};
    mutable std::atomic<bool> snapshotError_ {};
    // Scratch and fade state used by process() while audio is running.
    juce::AudioBuffer<float> beforeSlot_;
    juce::MidiBuffer emptyMidiBuffer_;
    std::array<float, static_cast<size_t> (kMaxFadeChannels)> lastOutputSamples_ {};
    std::array<float, static_cast<size_t> (kMaxFadeChannels)> fadeStartSamples_ {};
    bool hasProcessedOnce_ = false;
    uint64_t lastProcessedGeneration_ = 0;
    bool fadeActive_ = false;
    int fadeSampleIndex_ = 0;
    int currentFadeTotalSamples_ = 960;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginRack)
};

} // namespace voxrack
