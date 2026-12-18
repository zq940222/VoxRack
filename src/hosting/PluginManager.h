#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_core/juce_core.h>

#include <atomic>
#include <functional>
#include <thread>

namespace voxrack {

/**
 * Manages VST3/AU plugin format registration, KnownPluginList XML + blacklist
 * persistence, and crash-safe background scanning via DeadMansPedal.
 */
class PluginManager
{
public:
    PluginManager();
    ~PluginManager();

    juce::AudioPluginFormatManager& getFormatManager() noexcept;
    const juce::AudioPluginFormatManager& getFormatManager() const noexcept;

    juce::KnownPluginList& getKnownPlugins() noexcept;
    const juce::KnownPluginList& getKnownPlugins() const noexcept;

    void loadState (const juce::File& storageDir);
    void saveState (const juce::File& storageDir);
    juce::File favouritesFile() const
    {
        const juce::ScopedLock lock (stateMutex_);
        return storageDir_ == juce::File() ? juce::File() : storageDir_.getChildFile ("effect-favourites.txt");
    }

    void scanDefaultAndCustomPaths (const juce::FileSearchPath& customPaths,
                                    std::function<void (const juce::String&)> onProgress,
                                    std::function<void()> onFinished);
    void stopActiveScan();
    bool isScanning() const noexcept;

    juce::File getDeadMansPedalFile (const juce::File& storageDir) const;

private:
    void saveStateLocked (const juce::File& storageDir);

    juce::AudioPluginFormatManager formatManager_;
    juce::KnownPluginList knownPlugins_;
    mutable juce::CriticalSection stateMutex_;
    juce::File storageDir_;

    std::atomic<bool> cancelScan_ { false };
    std::atomic<bool> scanning_ { false };
    std::thread scanThread_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginManager)
};

} // namespace voxrack
