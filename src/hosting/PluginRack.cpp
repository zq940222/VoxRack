#include "hosting/PluginRack.h"
#include "hosting/PluginManager.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <thread>
#include <utility>

namespace voxrack {

namespace {

constexpr double kSwapFadeDurationSeconds = 0.020;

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

PluginRack::PluginRack (int numSlots)
    : numSlots_ (juce::jlimit (1, kMaxSlots, numSlots))
{
    const juce::ScopedLock lock (stateMutex_);
    publishChainLocked();
}

PluginRack::~PluginRack()
{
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
            slot.instance->releaseResources();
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
    while (inFlightProcess_.load (std::memory_order_seq_cst) > 0)
        std::this_thread::yield();
}

void PluginRack::publishChainLocked()
{
    auto nextChain = std::make_unique<ActiveChain>();
    nextChain->numSlots = numSlots_;
    nextChain->generation = ++generationCounter_;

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

void PluginRack::prepare (double sampleRate, int maxBlockSize)
{
    const juce::ScopedLock lock (stateMutex_);

    audioSuspended_.store (true, std::memory_order_seq_cst);
    drainAudioThread();

    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 48000.0;
    maxBlockSize_ = juce::jmax (1, maxBlockSize);
    beforeSlot_.setSize (2, maxBlockSize_, false, false, true);
    prepared_ = true;

    const int fadeSamples = juce::jmax (2, static_cast<int> (std::llround (sampleRate_ * kSwapFadeDurationSeconds)));
    fadeTotalSamples_.store (fadeSamples, std::memory_order_release);

    for (int i = 0; i < numSlots_; ++i)
    {
        auto& slot = slots_[static_cast<size_t> (i)];
        if (slot.instance != nullptr)
        {
            slot.instance->setPlayConfigDetails (2, 2, sampleRate_, maxBlockSize_);
            slot.instance->prepareToPlay (sampleRate_, maxBlockSize_);
        }
    }

    publishChainLocked();
    audioSuspended_.store (false, std::memory_order_release);
}

bool PluginRack::process (juce::AudioBuffer<float>& buffer, juce::AudioBuffer<float>* prefix) noexcept
{
    const int numChannels = buffer.getNumChannels();
    const int numSamples = buffer.getNumSamples();
    if (numChannels <= 0 || numSamples <= 0)
        return false;

    inFlightProcess_.fetch_add (1, std::memory_order_seq_cst);

    if (audioSuspended_.load (std::memory_order_seq_cst))
    {
        inFlightProcess_.fetch_sub (1, std::memory_order_release);
        return false;
    }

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

        for (int i = 0; i < chain->numSlots; ++i)
        {
            const auto& slot = chain->slots[static_cast<size_t> (i)];
            if (slot.instance != nullptr && ! slot.bypassed && ! slot.latency->failed.load (std::memory_order_relaxed))
            {
                if (prefix && ! tapped && slot.latency->samples.load (std::memory_order_relaxed) > 0)
                {
                    for (int ch = 0; ch < numChannels; ++ch)
                        prefix->copyFrom (ch, 0, buffer, ch, 0, numSamples);
                    tapped = true;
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

    inFlightProcess_.fetch_sub (1, std::memory_order_release);
    return tapped;
}

void PluginRack::setSlotInstance (int slotIndex,
                                  std::unique_ptr<juce::AudioPluginInstance> instance,
                                  const juce::String& displayName,
                                  const juce::String& identifier)
{
    if (! isValidSlotIndex (slotIndex))
        return;

    std::unique_ptr<EditorWindow> oldEditorWindow;
    std::unique_ptr<juce::AudioPluginInstance> oldInstance;

    {
        const juce::ScopedLock lock (stateMutex_);
        auto& slot = slots_[static_cast<size_t> (slotIndex)];

        // Detach any open editor window; destroy it outside stateMutex_ before oldInstance
        slot.editorClosePending = false;
        ++slot.editorCloseGeneration;
        oldEditorWindow = std::move (slot.editorWindow);

        if (instance != nullptr && prepared_)
        {
            instance->setPlayConfigDetails (2, 2, sampleRate_, maxBlockSize_);
            instance->prepareToPlay (sampleRate_, maxBlockSize_);
        }

        oldInstance = std::move (slot.instance);
        slot.instance = std::move (instance);
        slot.displayName = (slot.instance != nullptr) ? displayName : juce::String();
        slot.identifier = (slot.instance != nullptr) ? identifier : juce::String();
        slot.bypassed = false;

        publishChainLocked();
    }

    oldEditorWindow.reset();
    if (oldInstance != nullptr)
        oldInstance->releaseResources();
}

void PluginRack::clearSlot (int slotIndex)
{
    if (! isValidSlotIndex (slotIndex))
        return;

    std::unique_ptr<EditorWindow> oldEditorWindow;
    std::unique_ptr<juce::AudioPluginInstance> oldInstance;

    {
        const juce::ScopedLock lock (stateMutex_);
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
        oldInstance->releaseResources();
}

void PluginRack::setSlotBypassed (int slotIndex, bool bypassed)
{
    if (! isValidSlotIndex (slotIndex))
        return;

    const juce::ScopedLock lock (stateMutex_);
    auto& slot = slots_[static_cast<size_t> (slotIndex)];
    if (! bypassed && currentChainOwner_)
        if (auto& tracker = currentChainOwner_->slots[static_cast<size_t> (slotIndex)].latency)
            tracker->failed.store (false);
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
    std::swap (slots_[static_cast<size_t> (fromIndex)], slots_[static_cast<size_t> (toIndex)]);
    publishChainLocked();
    return true;
}

PluginRack::Performance PluginRack::performance (int slotIndex) const
{
    const juce::ScopedLock lock (stateMutex_);
    if (! isValidSlotIndex (slotIndex) || ! currentChainOwner_) return {};
    const auto& slot = currentChainOwner_->slots[static_cast<size_t> (slotIndex)];
    if (slot.bypassed || ! slot.latency || slot.latency->failed) return {};
    return { slot.latency->load.load(), std::max (0, slot.latency->samples.load()),
             slot.latency->inputDb.load(), slot.latency->outputDb.load() };
}

int PluginRack::getTotalLatencySamples() const noexcept
{
    inFlightProcess_.fetch_add (1, std::memory_order_seq_cst);
    int64_t total = 0;
    if (const auto* chain = activeChain_.load (std::memory_order_seq_cst))
        for (const auto& slot : chain->slots)
            if (slot.latency && ! slot.bypassed && ! slot.latency->failed)
                total += std::max (0, slot.latency->samples.load (std::memory_order_acquire));
    inFlightProcess_.fetch_sub (1, std::memory_order_release);
    return static_cast<int> (std::min<int64_t> (total, std::numeric_limits<int>::max()));
}

std::vector<PluginSlotSnapshot> PluginRack::captureSnapshots() const
{
    const juce::ScopedLock lock (stateMutex_);

    std::vector<PluginSlotSnapshot> result;
    result.reserve (static_cast<size_t> (numSlots_));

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
            slot.instance->getStateInformation (stateBlock);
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
    catch (...) { ok = false; }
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
            const auto desc = pluginManager->getKnownPlugins().getTypeForIdentifierString (snap.identifierString);
            if (! desc) return false;
            juce::String error;
            try
            {
                auto instance = pluginManager->getFormatManager().createPluginInstance (*desc, sampleRate_, maxBlockSize_, error);
                if (! instance) return false;
                if (prepared_)
                {
                    instance->setPlayConfigDetails (2, 2, sampleRate_, maxBlockSize_);
                    instance->prepareToPlay (sampleRate_, maxBlockSize_);
                }
                if (data.getSize() > 0)
                    instance->setStateInformation (data.getData(), static_cast<int> (data.getSize()));
                slot.instance = std::move (instance);
                slot.displayName = snap.name.isNotEmpty() ? snap.name : desc->name;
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
        std::swap (slots_, replacements);
        publishChainLocked();
    }
    for (auto& slot : replacements)
        if (slot.instance) slot.instance->releaseResources();
    return complete;
}

void PluginRack::openEditorWindow (int slotIndex)
{
    if (! isValidSlotIndex (slotIndex))
        return;

    const juce::ScopedLock lock (stateMutex_);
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
