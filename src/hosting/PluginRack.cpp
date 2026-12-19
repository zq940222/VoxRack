#include "hosting/PluginRack.h"
#include "hosting/PluginManager.h"
#include "hosting/PluginIsolation.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <thread>
#include <utility>

namespace voxrack {

namespace {

constexpr double kSwapFadeDurationSeconds = 0.020;

void releasePlugin (juce::AudioPluginInstance& instance) noexcept
{
    try { instance.releaseResources(); }
    catch (...) { juce::Logger::writeToLog ("VoxRack: plug-in threw during releaseResources"); }
}

bool decodeBase64Strict (const juce::String& base64Text, juce::MemoryBlock& outBlock)
{
    outBlock.reset();
    if (base64Text.isEmpty())
        return false;

    juce::MemoryOutputStream decodedStream (outBlock, false);
    if (! juce::Base64::convertFromBase64 (decodedStream, base64Text))
        return false;

    decodedStream.flush();
    return true;
}

} // namespace

// Listen once per instance. The audio thread only reads the atomic sample count.
struct PluginRack::LatencyTracker final : juce::AudioProcessorListener
{
    explicit LatencyTracker (juce::AudioProcessor& p) : processor (p)
    {
        processor.addListener (this);
        samples.store (processor.getLatencySamples());
    }

    ~LatencyTracker() override { processor.removeListener (this); }
    void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& details) override
    {
        if (details.latencyChanged)
            samples.store (processor.getLatencySamples(), std::memory_order_release);
    }

    juce::AudioProcessor& processor;
    std::atomic<bool> failed {};
    std::atomic<int> samples { 0 };
    std::atomic<float> load { 0 }, inputDb { -100 }, outputDb { -100 };
};

class PluginRack::EditorWindow final : public juce::DocumentWindow
{
public:
    EditorWindow (const juce::String& title,
                  std::unique_ptr<juce::AudioProcessorEditor> editor,
                  std::function<void()> onClose)
        : juce::DocumentWindow (title,
                                juce::Colours::darkgrey,
                                juce::DocumentWindow::minimiseButton | juce::DocumentWindow::closeButton),
          onClose_ (std::move (onClose))
    {
        setUsingNativeTitleBar (true);
        const bool resizable = (editor != nullptr) && editor->isResizable();
        setContentOwned (editor.release(), true);
        setResizable (resizable, false);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
    }

    ~EditorWindow() override
    {
        if (auto* editor = dynamic_cast<juce::AudioProcessorEditor*> (getContentComponent()))
            editor->processor.editorBeingDeleted (editor);

        clearContentComponent();
    }

    void closeButtonPressed() override
    {
        setVisible (false);
        if (onClose_)
            onClose_();
    }

private:
    std::function<void()> onClose_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EditorWindow)
};

struct PluginRack::Pending
{
    std::shared_ptr<IsolatedRack> candidate;
    std::function<bool()> mayPublish;
    std::function<void (bool)> finished;
    uint64_t revision, sequence;
    bool replacingFailed;
};

void PluginRack::insertAsync (int index, const juce::PluginDescription& desc,
                              std::function<bool()> mayPublish, std::function<void (bool)> finished)
{
    if (! isValidSlotIndex (index)) return;
    std::unique_ptr<Pending> superseded;
    {
        const juce::ScopedLock lock (stateMutex_);
        const bool replacingFailed = remote_ && remote_->status() == IsolatedRack::Status::failed;
        auto plan = remote_ ? remote_->capture (true) : RackPlan (static_cast<size_t> (numSlots_));
        if (replacingFailed)
            for (auto& s : plan)
                if (s.snapshot.identifierString.isNotEmpty()) s.snapshot.bypassed = true;
        plan[static_cast<size_t> (index)] = { desc, { desc.createIdentifierString(), desc.name, false, {} } };
        auto candidate = std::make_shared<IsolatedRack> (std::move (plan), sampleRate_, maxBlockSize_, buffering_);
        superseded = std::move (pending_);
        pending_ = std::make_unique<Pending> (Pending { std::move (candidate), std::move (mayPublish),
                                                        std::move (finished), planRevision_, ++insertSequence_, replacingFailed });
        startTimer (20);
    }
    // The previous job will no longer be visited by the timer. Complete it
    // once, outside the lock, with the replacement already registered.
    if (superseded) superseded->finished (false);
}

void PluginRack::timerCallback()
{
    const auto alive = aliveToken_;
    std::unique_ptr<Pending> job;
    const auto current = [this] (const Pending& p)
    {
        // A newer request can finish (even fail) during a nested UI loop.
        // In that case pending_ is empty again but the older job is obsolete.
        return p.sequence == insertSequence_ && p.revision == planRevision_
            && (! remote_ || p.replacingFailed || remote_->status() != IsolatedRack::Status::failed);
    };
    const auto eligible = [&]
    {
        return current (*job) && job->candidate->status() == IsolatedRack::Status::ready;
    };
    bool check = false;
    {
        const juce::ScopedLock lock (stateMutex_);
        if (! pending_) return;
        if (current (*pending_) && pending_->candidate->status() == IsolatedRack::Status::loading) return;
        stopTimer();
        job = std::move (pending_);
        check = eligible();
    }

    // UI code can change the console graph or remove this rack. Never keep
    // its mutex locked across that callback or touch a deleted rack.
    const bool permitted = check && job->mayPublish();
    if (! alive->load (std::memory_order_acquire)) return;
    bool success = false;
    if (permitted)
    {
        const juce::ScopedLock lock (stateMutex_);
        if (eligible())
        {
            job->candidate->setBuffering (buffering_);
            installRemoteLocked (std::move (job->candidate));
            success = true;
        }
    }
    job->finished (success);
}

void PluginRack::installRemoteLocked (std::shared_ptr<IsolatedRack> candidate)
{
    decltype (slots_) retired;
    std::swap (retired, slots_);
    remote_ = std::move (candidate);
    if (remote_)
    {
        const auto plan = remote_->capture (false);
        for (size_t i = 0; i < plan.size(); ++i)
        {
            slots_[i].displayName = plan[i].snapshot.name;
            slots_[i].identifier = plan[i].snapshot.identifierString;
            slots_[i].bypassed = plan[i].snapshot.bypassed;
        }
    }
    publishChainLocked();
    for (auto& s : retired)
    {
        s.editorWindow.reset();
        if (s.instance) releasePlugin (*s.instance);
    }
}

bool PluginRack::editRemoteLocked (RackPlan plan)
{
    // Rearranging the remaining slots is not consent to retry a crashed rack.
    // Keep the same dry delay line running until retry or removal of the last slot.
    if (remote_->status() == IsolatedRack::Status::failed
        && std::any_of (plan.begin(), plan.end(), [] (const auto& s) { return s.snapshot.identifierString.isNotEmpty(); }))
    {
        for (size_t i = 0; i < plan.size(); ++i)
        {
            slots_[i].displayName = plan[i].snapshot.name;
            slots_[i].identifier = plan[i].snapshot.identifierString;
            slots_[i].bypassed = plan[i].snapshot.bypassed;
        }
        remote_->editFailedPlan (std::move (plan));
        ++planRevision_;
        return true;
    }
    return replaceRemoteLocked (std::move (plan), ReplaceMode::edit);
}

bool PluginRack::replaceRemoteLocked (RackPlan plan, ReplaceMode mode)
{
    std::shared_ptr<IsolatedRack> next;
    if (std::any_of (plan.begin(), plan.end(), [] (const auto& s) { return s.snapshot.identifierString.isNotEmpty(); }))
    {
        next = std::make_shared<IsolatedRack> (std::move (plan), sampleRate_, maxBlockSize_, buffering_);
        if (mode != ReplaceMode::prepare && ! next->waitUntilReady()) return false;
        // A synchronous slot edit can also outlive the active process.
        if (mode == ReplaceMode::edit && remote_->status() == IsolatedRack::Status::failed) return false;
    }
    installRemoteLocked (std::move (next));
    return true;
}

void PluginRack::setStableBuffering (bool stable)
{
    const juce::ScopedLock lock (stateMutex_);
    const int blocks = stable ? 2 : 1;
    if (buffering_ == blocks) return;
    buffering_ = blocks;
    if (pending_) pending_->candidate->setBuffering (blocks);
    if (remote_)
    {
        remote_->setBuffering (blocks);
        publishChainLocked (false);
    }
}

void PluginRack::setSystemSleeping (bool sleeping)
{
    const juce::ScopedLock lock (stateMutex_);
    if (remote_) remote_->setSystemSleeping (sleeping);
    if (pending_) pending_->candidate->setSystemSleeping (sleeping);
}

int PluginRack::workerProcessId() const
{
    const juce::ScopedLock lock (stateMutex_);
    return remote_ ? remote_->processId() : 0;
}

PluginRack::LateBlocks PluginRack::lateBlocks() const
{
    const juce::ScopedLock lock (stateMutex_);
    return remote_ ? remote_->lateBlocks() : LateBlocks {};
}

uint64_t PluginRack::missedBlocks() const { return lateBlocks().total(); }

bool PluginRack::takeFault() noexcept
{
    // Also called by the worker before publishing each completed packet.
    // A slow state save or editor must never hold up this hand-off.
    inFlightReaders_.fetch_add (1, std::memory_order_seq_cst);
    const auto* chain = activeChain_.load (std::memory_order_seq_cst);
    const bool remoteFault = chain && chain->remote && chain->remote->takeFault();
    inFlightReaders_.fetch_sub (1, std::memory_order_release);
    return fault_.exchange (false) || remoteFault;
}

bool PluginRack::takeSnapshotError() noexcept
{
    const juce::ScopedLock lock (stateMutex_);
    return snapshotError_.exchange (false) || (remote_ && remote_->takeSnapshotError());
}

bool PluginRack::processOffline (juce::AudioBuffer<float>& buffer)
{
    const juce::ScopedLock lock (stateMutex_);
    if (remote_)
    {
        if (buffering_ != 0 || rendering_.test_and_set()) return false;
        const juce::ScopeGuard release { [this] { rendering_.clear (std::memory_order_release); } };
        return remote_->renderOffline (buffer);
    }
    process (buffer);
    return ! takeFault();
}

PluginRack::PluginRack (int numSlots)
    : numSlots_ (juce::jlimit (1, kMaxSlots, numSlots))
{
    const juce::ScopedLock lock (stateMutex_);
    publishChainLocked();
}

PluginRack::~PluginRack()
{
    stopTimer();
    pending_.reset();
    aliveToken_->store (false, std::memory_order_release);
    closeAllEditorWindows();

    const juce::ScopedLock lock (stateMutex_);

    audioSuspended_.store (true, std::memory_order_seq_cst);
    activeChain_.store (nullptr, std::memory_order_seq_cst);
    drainAudioThread();
    currentChainOwner_.reset(); // Detach listeners before destroying processors.

    for (int i = 0; i < numSlots_; ++i)
    {
        auto& slot = slots_[static_cast<size_t> (i)];
        slot.editorWindow.reset();
        if (slot.instance != nullptr)
        {
            releasePlugin (*slot.instance);
            slot.instance.reset();
        }
        slot.displayName.clear();
        slot.identifier.clear();
        slot.bypassed = false;
    }
}

bool PluginRack::isValidSlotIndex (int slotIndex) const noexcept
{
    return slotIndex >= 0 && slotIndex < numSlots_;
}

void PluginRack::drainAudioThread() const noexcept
{
    while (rendering_.test() || inFlightReaders_.load (std::memory_order_seq_cst) > 0)
        std::this_thread::yield();
}

void PluginRack::publishChainLocked (bool planChanged)
{
    auto nextChain = std::make_unique<ActiveChain>();
    nextChain->numSlots = numSlots_;
    nextChain->remote = remote_;
    // A buffering change starts an audio fade but leaves the slot plan valid.
    if (planChanged) ++planRevision_;
    nextChain->generation = currentChainOwner_ ? currentChainOwner_->generation + 1 : 1;

    for (int i = 0; i < numSlots_; ++i)
    {
        const auto idx = static_cast<size_t> (i);
        const auto& src = slots_[idx];
        nextChain->slots[idx].instance = src.instance.get();
        nextChain->slots[idx].bypassed = src.bypassed;

        if (! src.instance)
            continue;
        auto& latency = nextChain->slots[idx].latency;
        if (currentChainOwner_)
        {
            for (const auto& previous : currentChainOwner_->slots)
                if (previous.instance == src.instance.get())
                    latency = previous.latency;
        }
        if (! latency)
            latency = std::make_shared<LatencyTracker> (*src.instance);
    }

    auto oldChain = std::move (currentChainOwner_);
    currentChainOwner_ = std::move (nextChain);
    activeChain_.store (currentChainOwner_.get(), std::memory_order_seq_cst);

    // Ensure no audio callback still references oldChain or any removed plugin instance
    drainAudioThread();
    oldChain.reset();
}

bool PluginRack::prepareInstance (juce::AudioPluginInstance& instance) const noexcept
{
    try
    {
        instance.setPlayConfigDetails (2, 2, sampleRate_, maxBlockSize_);
        instance.prepareToPlay (sampleRate_, maxBlockSize_);
        return true;
    }
    catch (...) { return false; }
}

void PluginRack::failSlotLocked (int slotIndex)
{
    currentChainOwner_->slots[static_cast<size_t> (slotIndex)].latency->failed = true;
    fault_ = true;
}

void PluginRack::prepare (double sampleRate, int maxBlockSize)
{
    const juce::ScopedLock lock (stateMutex_);

    audioSuspended_.store (true, std::memory_order_seq_cst);
    drainAudioThread();

    // A device restart starts a new stream. Never fade the last sample of
    // the previous hardware output into the newly selected device.
    hasProcessedOnce_ = fadeActive_ = false;
    lastOutputSamples_.fill (0);
    fadeStartSamples_.fill (0);

    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 48000.0;
    maxBlockSize_ = juce::jmax (1, maxBlockSize);
    beforeSlot_.setSize (2, maxBlockSize_, false, false, true);
    prepared_ = true;

    const int fadeSamples = juce::jmax (2, static_cast<int> (std::llround (sampleRate_ * kSwapFadeDurationSeconds)));
    fadeTotalSamples_.store (fadeSamples, std::memory_order_release);

    for (int i = 0; i < numSlots_; ++i)
    {
        auto& slot = slots_[static_cast<size_t> (i)];
        if (slot.instance && ! slotFailed (i) && ! prepareInstance (*slot.instance))
            failSlotLocked (i);
    }

    if (remote_ && remote_->status() != IsolatedRack::Status::failed)
        replaceRemoteLocked (remote_->capture (false), ReplaceMode::prepare);
    else
    {
        if (remote_) remote_->resetFailed (maxBlockSize_, buffering_);
        publishChainLocked();
    }
    audioSuspended_.store (false, std::memory_order_release);
}

bool PluginRack::process (juce::AudioBuffer<float>& buffer, juce::AudioBuffer<float>* prefix,
                          int latencyBudget, RackSchedule* schedule, WorkerJob* job) noexcept
{
    const int numChannels = buffer.getNumChannels();
    const int numSamples = buffer.getNumSamples();
    if (numChannels <= 0 || numSamples <= 0)
        return false;

    // The timeline, scratch buffers and IPC ring have exactly one producer.
    // Keep the SC handshake with drainAudioThread separate from read-only users.
    if (rendering_.test_and_set()) return false;
    const juce::ScopeGuard release { [this] { rendering_.clear (std::memory_order_release); } };
    if (audioSuspended_.load (std::memory_order_seq_cst)) return false;

    if (prefix && (prefix->getNumChannels() < numChannels || prefix->getNumSamples() < numSamples))
        prefix = nullptr;
    bool tapped = false;
    const ActiveChain* chain = activeChain_.load (std::memory_order_seq_cst);
    if (chain != nullptr)
    {
        if (chain->generation != lastProcessedGeneration_)
        {
            if (! hasProcessedOnce_)
            {
                hasProcessedOnce_ = true;
                lastProcessedGeneration_ = chain->generation;
            }
            else
            {
                lastProcessedGeneration_ = chain->generation;
                currentFadeTotalSamples_ = fadeTotalSamples_.load (std::memory_order_acquire);
                fadeStartSamples_ = lastOutputSamples_;
                fadeSampleIndex_ = 0;
                fadeActive_ = true;
            }
        }
        else if (! hasProcessedOnce_)
        {
            hasProcessedOnce_ = true;
        }

        if (chain->remote)
        {
            if (prefix)
            {
                for (int ch = 0; ch < numChannels; ++ch)
                    prefix->copyFrom (ch, 0, buffer, ch, 0, numSamples);
                tapped = true;
            }
            chain->remote->render (buffer, latencyBudget, schedule, *this);
        }

        for (int i = 0; ! chain->remote && i < chain->numSlots; ++i)
        {
            const auto& slot = chain->slots[static_cast<size_t> (i)];
            if (slot.instance != nullptr && ! slot.bypassed && ! slot.latency->failed.load (std::memory_order_acquire))
            {
                // Finish a single late render to preserve the delay line.
                // Once the next packet has also expired a gap is inevitable.
                // Never interrupt a plug-in or publish a partial chain.
                if (job && job->sequence + 1 < job->discardThrough.load (std::memory_order_relaxed))
                {
                    job->truncated = true;
                    return false;
                }
                const bool tapHere = prefix && ! tapped && slot.latency->samples.load (std::memory_order_relaxed) > 0;
                if (tapHere)
                {
                    for (int ch = 0; ch < numChannels; ++ch)
                        prefix->copyFrom (ch, 0, buffer, ch, 0, numSamples);
                }
                emptyMidiBuffer_.clear();
                slot.latency->inputDb.store (juce::Decibels::gainToDecibels (buffer.getMagnitude (0, numSamples)), std::memory_order_relaxed);
                const auto start = juce::Time::getHighResolutionTicks();
                const bool canRestore = numChannels <= beforeSlot_.getNumChannels() && numSamples <= beforeSlot_.getNumSamples();
                if (canRestore)
                    for (int ch = 0; ch < numChannels; ++ch)
                        beforeSlot_.copyFrom (ch,0,buffer,ch,0,numSamples);
                bool ok = true;
                try { slot.instance->processBlock (buffer, emptyMidiBuffer_); }
                catch (...) { ok = false; }
                for (int ch = 0; ch < numChannels && ok; ++ch)
                {
                    const auto* data = buffer.getReadPointer (ch);
                    ok = std::all_of (data, data+numSamples, [] (float v) { return std::isfinite (v); });
                }
                if (! ok)
                {
                    slot.latency->failed.store (true);
                    fault_.store (true);
                    if (canRestore)
                        for (int ch = 0; ch < numChannels; ++ch)
                            buffer.copyFrom (ch,0,beforeSlot_,ch,0,numSamples);
                    else buffer.clear();
                    continue;
                }
                if (tapHere) tapped = true;
                const auto ticks = juce::Time::getHighResolutionTicks() - start;
                slot.latency->outputDb.store (juce::Decibels::gainToDecibels (buffer.getMagnitude (0, numSamples)), std::memory_order_relaxed);
                const auto fraction = juce::Time::highResolutionTicksToSeconds (ticks) * sampleRate_ / numSamples;
                auto& load = slot.latency->load;
                const auto previous = load.load (std::memory_order_relaxed);
                const auto weight = static_cast<float> (std::min (1.0, 5 * numSamples / sampleRate_));
                load.store (previous + weight * (static_cast<float> (100 * fraction) - previous),
                            std::memory_order_relaxed);
                emptyMidiBuffer_.clear();
            }
        }

        if (fadeActive_)
        {
            const int halfFade = std::max (1, currentFadeTotalSamples_ / 2);
            const int secondHalf = std::max (1, currentFadeTotalSamples_ - halfFade);

            for (int s = 0; s < numSamples; ++s)
            {
                if (fadeSampleIndex_ < halfFade)
                {
                    // First 10 ms: smoothly ramp held previous output down to 0.0 (no step discontinuity at sample 0)
                    const float fadeOutGain = 1.0f - (static_cast<float> (fadeSampleIndex_ + 1) / static_cast<float> (halfFade));
                    for (int ch = 0; ch < numChannels; ++ch)
                    {
                        const float prev = (ch < kMaxFadeChannels)
                                               ? fadeStartSamples_[static_cast<size_t> (ch)]
                                               : 0.0f;
                        buffer.getWritePointer (ch)[s] = prev * fadeOutGain;
                    }
                }
                else if (fadeSampleIndex_ < currentFadeTotalSamples_)
                {
                    // Second 10 ms: smoothly ramp new chain output up from 0.0 to 1.0
                    const float fadeInGain = static_cast<float> (fadeSampleIndex_ - halfFade) / static_cast<float> (secondHalf);
                    for (int ch = 0; ch < numChannels; ++ch)
                        buffer.getWritePointer (ch)[s] *= fadeInGain;
                }
                else
                {
                    fadeActive_ = false;
                    break;
                }

                ++fadeSampleIndex_;
            }

            if (fadeSampleIndex_ >= currentFadeTotalSamples_)
                fadeActive_ = false;
        }

        const int trackedChannels = std::min (numChannels, kMaxFadeChannels);
        for (int ch = 0; ch < trackedChannels; ++ch)
            lastOutputSamples_[static_cast<size_t> (ch)] = buffer.getReadPointer (ch)[numSamples - 1];
    }

    return tapped;
}

bool PluginRack::setSlotInstance (int slotIndex,
                                  std::unique_ptr<juce::AudioPluginInstance> instance,
                                  const juce::String& displayName,
                                  const juce::String& identifier)
{
    if (! isValidSlotIndex (slotIndex))
        return false;

    std::unique_ptr<EditorWindow> oldEditorWindow;
    std::unique_ptr<juce::AudioPluginInstance> oldInstance;

    {
        const juce::ScopedLock lock (stateMutex_);
        if (remote_) return false;
        auto& slot = slots_[static_cast<size_t> (slotIndex)];

        // A rejected replacement must leave the current processor and editor intact.
        if (instance && prepared_ && ! prepareInstance (*instance))
        {
            releasePlugin (*instance);
            return false;
        }

        // Detach any open editor window; destroy it outside stateMutex_ before oldInstance
        slot.editorClosePending = false;
        ++slot.editorCloseGeneration;
        oldEditorWindow = std::move (slot.editorWindow);

        oldInstance = std::move (slot.instance);
        slot.instance = std::move (instance);
        slot.displayName = (slot.instance != nullptr) ? displayName : juce::String();
        slot.identifier = (slot.instance != nullptr) ? identifier : juce::String();
        slot.bypassed = false;

        publishChainLocked();
    }

    oldEditorWindow.reset();
    if (oldInstance != nullptr)
        releasePlugin (*oldInstance);
    return true;
}

void PluginRack::clearSlot (int slotIndex)
{
    if (! isValidSlotIndex (slotIndex))
        return;

    std::unique_ptr<EditorWindow> oldEditorWindow;
    std::unique_ptr<juce::AudioPluginInstance> oldInstance;

    {
        const juce::ScopedLock lock (stateMutex_);
        if (remote_)
        {
            auto plan = remote_->capture (true);
            plan[static_cast<size_t> (slotIndex)] = {};
            if (! editRemoteLocked (std::move (plan))) fault_ = true;
            return;
        }
        auto& slot = slots_[static_cast<size_t> (slotIndex)];

        slot.editorClosePending = false;
        ++slot.editorCloseGeneration;
        oldEditorWindow = std::move (slot.editorWindow);
        oldInstance = std::move (slot.instance);
        slot.displayName.clear();
        slot.identifier.clear();
        slot.bypassed = false;

        publishChainLocked();
    }

    oldEditorWindow.reset();
    if (oldInstance != nullptr)
        releasePlugin (*oldInstance);
}

void PluginRack::setSlotBypassed (int slotIndex, bool bypassed)
{
    if (! isValidSlotIndex (slotIndex))
        return;

    const juce::ScopedLock lock (stateMutex_);
    auto& slot = slots_[static_cast<size_t> (slotIndex)];
    if (remote_)
    {
        if (slot.identifier.isEmpty()) return;
        if (! bypassed && slotFailed (slotIndex))
        {
            auto plan = remote_->capture (false);
            plan[static_cast<size_t> (slotIndex)].snapshot.bypassed = false;
            if (! replaceRemoteLocked (std::move (plan))) fault_ = true;
            return;
        }
        if (slot.bypassed == bypassed) return;
        slot.bypassed = bypassed;
        remote_->bypass (slotIndex, bypassed);
        ++planRevision_;
        return;
    }
    if (! bypassed && slotFailed (slotIndex))
    {
        // A failed instance may have missed one or more device format changes.
        // It remains invisible to process() until it accepts the current format.
        if (! prepareInstance (*slot.instance))
        {
            fault_ = true;
            return;
        }
        currentChainOwner_->slots[static_cast<size_t> (slotIndex)].latency->failed.store (false);
    }
    if (slot.bypassed == bypassed)
        return;

    slot.bypassed = bypassed;
    publishChainLocked();
}

bool PluginRack::moveSlot (int fromIndex, int toIndex)
{
    if (! isValidSlotIndex (fromIndex) || ! isValidSlotIndex (toIndex))
        return false;

    if (fromIndex == toIndex)
        return true;

    const juce::ScopedLock lock (stateMutex_);
    if (remote_)
    {
        auto plan = remote_->capture (true);
        std::swap (plan[static_cast<size_t> (fromIndex)], plan[static_cast<size_t> (toIndex)]);
        return editRemoteLocked (std::move (plan));
    }
    std::swap (slots_[static_cast<size_t> (fromIndex)], slots_[static_cast<size_t> (toIndex)]);
    publishChainLocked();
    return true;
}

PluginRack::Performance PluginRack::performance (int slotIndex) const
{
    const juce::ScopedLock lock (stateMutex_);
    if (! isValidSlotIndex (slotIndex) || ! currentChainOwner_) return {};
    if (remote_) return remote_->performance (slotIndex);
    const auto& slot = currentChainOwner_->slots[static_cast<size_t> (slotIndex)];
    if (slot.bypassed || ! slot.latency || slot.latency->failed) return {};
    return { slot.latency->load.load(), std::max (0, slot.latency->samples.load()),
             slot.latency->inputDb.load(), slot.latency->outputDb.load() };
}

int PluginRack::getTotalLatencySamples() const noexcept
{
    inFlightReaders_.fetch_add (1, std::memory_order_seq_cst);
    int64_t total = 0;
    if (const auto* chain = activeChain_.load (std::memory_order_seq_cst))
    {
        if (chain->remote) total = chain->remote->latency();
        for (const auto& slot : chain->slots)
            if (slot.latency && ! slot.bypassed && ! slot.latency->failed)
                total += std::max (0, slot.latency->samples.load (std::memory_order_acquire));
    }
    inFlightReaders_.fetch_sub (1, std::memory_order_release);
    return static_cast<int> (std::min<int64_t> (total, std::numeric_limits<int>::max()));
}

std::vector<PluginSlotSnapshot> PluginRack::captureSnapshots() const
{
    const juce::ScopedLock lock (stateMutex_);

    std::vector<PluginSlotSnapshot> result;
    result.reserve (static_cast<size_t> (numSlots_));
    if (remote_)
    {
        for (auto& s : remote_->capture (true))
        {
            if (remote_->status() == IsolatedRack::Status::failed && s.snapshot.identifierString.isNotEmpty())
                s.snapshot.bypassed = true;
            result.push_back (std::move (s.snapshot));
        }
        return result;
    }

    for (int i = 0; i < numSlots_; ++i)
    {
        const auto& slot = slots_[static_cast<size_t> (i)];
        PluginSlotSnapshot snap;
        snap.identifierString = slot.identifier;
        snap.name = slot.displayName;
        const bool failed = slotFailed (i);
        snap.bypassed = slot.bypassed || failed;

        if (slot.instance != nullptr && ! failed)
        {
            juce::MemoryBlock stateBlock;
            try { slot.instance->getStateInformation (stateBlock); }
            catch (...)
            {
                // Preserve the live sound, but never restore a partially serialized state.
                stateBlock.reset();
                snap.bypassed = true;
                snapshotError_ = true;
            }
            if (stateBlock.getSize() > 0)
                snap.stateBase64 = juce::Base64::toBase64 (stateBlock.getData(), stateBlock.getSize());
        }

        result.push_back (std::move (snap));
    }

    return result;
}

bool PluginRack::restoreSlotState (int slotIndex, const juce::String& stateBase64)
{
    if (! isValidSlotIndex (slotIndex))
        return false;

    juce::MemoryBlock decoded;
    if (! decodeBase64Strict (stateBase64, decoded))
        return false;

    const juce::ScopedLock lock (stateMutex_);
    if (remote_)
    {
        auto plan = remote_->capture (true);
        auto& target = plan[static_cast<size_t> (slotIndex)].snapshot;
        if (target.identifierString.isEmpty() || remote_->status() == IsolatedRack::Status::failed) return false;
        target.stateBase64 = stateBase64;
        return replaceRemoteLocked (std::move (plan), ReplaceMode::edit);
    }
    auto& slot = slots_[static_cast<size_t> (slotIndex)];
    if (slot.instance == nullptr)
        return false;

    audioSuspended_.store (true, std::memory_order_seq_cst);
    drainAudioThread();
    bool ok = true;
    try
    {
        slot.instance->setStateInformation (decoded.getData(), static_cast<int> (decoded.getSize()));
    }
    catch (...)
    {
        failSlotLocked (slotIndex);
        ok = false;
    }
    audioSuspended_.store (false, std::memory_order_release);
    return ok;
}

bool PluginRack::applySnapshots (const std::vector<PluginSlotSnapshot>& snapshots, PluginManager* pluginManager,
                                 bool requireAll)
{
    // Build replacements first. A missing or invalid insert must leave a live chain untouched.
    decltype (slots_) replacements;
    const juce::ScopedLock lock (stateMutex_);
    if (requireAll && snapshots.size() > static_cast<size_t> (numSlots_)) return false;
    const int count = std::min (numSlots_, static_cast<int> (snapshots.size()));
    RackPlan plan (static_cast<size_t> (numSlots_));
    bool isolated = false, local = false;
    for (int i = 0; pluginManager && i < count; ++i)
    {
        auto& item = plan[static_cast<size_t> (i)];
        const auto& snap = snapshots[static_cast<size_t> (i)];
        if (snap.identifierString.isEmpty()) continue;
        auto desc = pluginManager->getKnownPlugins().getTypeForIdentifierString (snap.identifierString);
        if (! desc)
        {
            if (requireAll) return false;
            continue;
        }
        item = { *desc, snap };
        if (item.snapshot.name.isEmpty()) item.snapshot.name = desc->name;
        if (desc->pluginFormatName == "AudioUnit" || desc->pluginFormatName == "VST3")
            isolated = true;
        else
            local = true; // In-memory formats supplied by tests.
    }
    if (isolated) return ! local && replaceRemoteLocked (std::move (plan));

    bool complete = true;
    for (int i = 0; i < count; ++i)
    {
        const auto idx = static_cast<size_t> (i);
        const auto& snap = snapshots[idx];
        if (snap.identifierString.isEmpty()) continue;
        auto& slot = replacements[idx];
        auto load = [&]() -> bool
        {
            if (! pluginManager) return false;
            juce::MemoryBlock data;
            if (snap.stateBase64.isNotEmpty() && ! decodeBase64Strict (snap.stateBase64, data)) return false;
            if (plan[idx].snapshot.identifierString.isEmpty()) return false;
            const auto& desc = plan[idx].description;
            juce::String error;
            try
            {
                auto instance = pluginManager->getFormatManager().createPluginInstance (desc, sampleRate_, maxBlockSize_, error);
                if (! instance) return false;
                if (prepared_ && ! prepareInstance (*instance))
                {
                    releasePlugin (*instance);
                    return false;
                }
                if (data.getSize() > 0)
                    instance->setStateInformation (data.getData(), static_cast<int> (data.getSize()));
                slot.instance = std::move (instance);
                slot.displayName = plan[idx].snapshot.name;
                slot.identifier = snap.identifierString;
                slot.bypassed = snap.bypassed;
                return true;
            }
            catch (...) { return false; }
        };
        if (! load() && requireAll)
        {
            complete = false;
            break;
        }
    }

    if (complete)
    {
        closeAllEditorWindows();
        for (size_t i = 0; i < replacements.size(); ++i)
            replacements[i].editorCloseGeneration = slots_[i].editorCloseGeneration + 1;
        remote_.reset();
        std::swap (slots_, replacements);
        publishChainLocked();
    }
    for (auto& slot : replacements)
        if (slot.instance) releasePlugin (*slot.instance);
    return complete;
}

void PluginRack::openEditorWindow (int slotIndex)
{
    if (! isValidSlotIndex (slotIndex))
        return;

    const juce::ScopedLock lock (stateMutex_);
    if (remote_) return remote_->editor (slotIndex);
    auto& slot = slots_[static_cast<size_t> (slotIndex)];
    if (slot.instance == nullptr)
        return;

    if (slot.editorWindow != nullptr)
    {
        slot.editorClosePending = false;
        ++slot.editorCloseGeneration;
        slot.editorWindow->setVisible (true);
        slot.editorWindow->toFront (true);
        return;
    }

    std::unique_ptr<juce::AudioProcessorEditor> editor (slot.instance->createEditorIfNeeded());
    if (editor == nullptr)
        return;

    const juce::String title = slot.displayName.isNotEmpty() ? slot.displayName : slot.instance->getName();
    auto* instancePtr = slot.instance.get();
    const auto alive = aliveToken_;

    slot.editorClosePending = false;
    slot.editorWindow = std::make_unique<EditorWindow> (
        title,
        std::move (editor),
        [this, alive, instancePtr]()
        {
            if (! alive->load (std::memory_order_acquire))
                return;

            uint64_t closeGen = 0;
            {
                const juce::ScopedLock closeLock (stateMutex_);
                for (int i = 0; i < numSlots_; ++i)
                {
                    auto& s = slots_[static_cast<size_t> (i)];
                    if (s.instance.get() == instancePtr && s.editorWindow != nullptr)
                    {
                        s.editorClosePending = true;
                        closeGen = ++s.editorCloseGeneration;
                        break;
                    }
                }
            }

            // Defer teardown off the EditorWindow::closeButtonPressed call stack
            // and destroy the window after releasing stateMutex_.
            juce::MessageManager::callAsync ([this, alive, instancePtr, closeGen]()
            {
                if (! alive->load (std::memory_order_acquire))
                    return;

                std::unique_ptr<EditorWindow> windowToDestroy;
                {
                    const juce::ScopedLock closeLock (stateMutex_);
                    for (int i = 0; i < numSlots_; ++i)
                    {
                        auto& s = slots_[static_cast<size_t> (i)];
                        if (s.instance.get() == instancePtr
                            && s.editorClosePending
                            && s.editorCloseGeneration == closeGen)
                        {
                            s.editorClosePending = false;
                            windowToDestroy = std::move (s.editorWindow);
                            break;
                        }
                    }
                }
                windowToDestroy.reset();
            });
        });
}

void PluginRack::closeAllEditorWindows()
{
    std::vector<std::unique_ptr<EditorWindow>> windowsToDestroy;
    {
        const juce::ScopedLock lock (stateMutex_);
        if (remote_) remote_->editor (-1);
        for (int i = 0; i < numSlots_; ++i)
        {
            auto& slot = slots_[static_cast<size_t> (i)];
            slot.editorClosePending = false;
            ++slot.editorCloseGeneration;
            if (slot.editorWindow != nullptr)
                windowsToDestroy.push_back (std::move (slot.editorWindow));
        }
    }
    windowsToDestroy.clear();
}

int PluginRack::getNumSlots() const noexcept
{
    return numSlots_;
}

bool PluginRack::isSlotOccupied (int slotIndex) const
{
    if (! isValidSlotIndex (slotIndex))
        return false;

    const juce::ScopedLock lock (stateMutex_);
    if (remote_) return slots_[static_cast<size_t> (slotIndex)].identifier.isNotEmpty();
    return slots_[static_cast<size_t> (slotIndex)].instance != nullptr;
}

bool PluginRack::isSlotBypassed (int slotIndex) const
{
    if (! isValidSlotIndex (slotIndex))
        return false;

    const juce::ScopedLock lock (stateMutex_);
    return slots_[static_cast<size_t> (slotIndex)].bypassed || slotFailed (slotIndex);
}

bool PluginRack::slotFailed (int slotIndex) const
{
    const juce::ScopedLock lock (stateMutex_);
    if (! currentChainOwner_ || ! isValidSlotIndex (slotIndex)) return false;
    if (remote_) return isSlotOccupied (slotIndex) && remote_->status() == IsolatedRack::Status::failed;
    const auto& tracker = currentChainOwner_->slots[static_cast<size_t> (slotIndex)].latency;
    return tracker && tracker->failed.load();
}

juce::String PluginRack::getSlotDisplayName (int slotIndex) const
{
    if (! isValidSlotIndex (slotIndex))
        return {};

    const juce::ScopedLock lock (stateMutex_);
    return slots_[static_cast<size_t> (slotIndex)].displayName;
}

juce::String PluginRack::getSlotIdentifier (int slotIndex) const
{
    if (! isValidSlotIndex (slotIndex))
        return {};

    const juce::ScopedLock lock (stateMutex_);
    return slots_[static_cast<size_t> (slotIndex)].identifier;
}

} // namespace voxrack
