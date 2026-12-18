#include "hosting/PluginManager.h"
#include "hosting/PluginIsolation.h"

namespace voxrack {

namespace {
constexpr const char* kKnownPluginsFileName = "known_plugins.xml";
constexpr const char* kDeadMansPedalFileName = "dead_mans_pedal.txt";
} // namespace

PluginManager::PluginManager()
{
    knownPlugins_.setCustomScanner (makeProcessScanner ([this] { return scanning_ && cancelScan_; }));
#if JUCE_PLUGINHOST_VST3
    formatManager_.addFormat (std::make_unique<juce::VST3PluginFormat>());
#endif

#if JUCE_MAC && JUCE_PLUGINHOST_AU
    formatManager_.addFormat (std::make_unique<juce::AudioUnitPluginFormat>());
#endif
}

PluginManager::~PluginManager()
{
    stopActiveScan();
}

juce::AudioPluginFormatManager& PluginManager::getFormatManager() noexcept
{
    return formatManager_;
}

const juce::AudioPluginFormatManager& PluginManager::getFormatManager() const noexcept
{
    return formatManager_;
}

juce::KnownPluginList& PluginManager::getKnownPlugins() noexcept
{
    return knownPlugins_;
}

const juce::KnownPluginList& PluginManager::getKnownPlugins() const noexcept
{
    return knownPlugins_;
}

juce::File PluginManager::getDeadMansPedalFile (const juce::File& storageDir) const
{
    return storageDir.getChildFile (kDeadMansPedalFileName);
}

void PluginManager::loadState (const juce::File& storageDir)
{
    stopActiveScan();

    const juce::ScopedLock lock (stateMutex_);
    storageDir_ = storageDir;

    const juce::File xmlFile = storageDir.getChildFile (kKnownPluginsFileName);
    if (xmlFile.existsAsFile())
    {
        if (auto xml = juce::XmlDocument::parse (xmlFile))
            knownPlugins_.recreateFromXml (*xml);
    }

    const juce::File deadMansPedal = getDeadMansPedalFile (storageDir);
    if (deadMansPedal.existsAsFile())
    {
        const bool hadPendingCrashEntries = deadMansPedal.loadFileAsString().trim().isNotEmpty();
        if (hadPendingCrashEntries)
        {
            juce::PluginDirectoryScanner::applyBlacklistingsFromDeadMansPedal (knownPlugins_, deadMansPedal);

            if (! storageDir.exists())
                storageDir.createDirectory();

            if (auto xml = knownPlugins_.createXml())
                xml->writeTo (xmlFile);
        }

        deadMansPedal.deleteFile();
    }
}

void PluginManager::saveState (const juce::File& storageDir)
{
    stopActiveScan();

    const juce::ScopedLock lock (stateMutex_);
    saveStateLocked (storageDir);
}

void PluginManager::saveStateLocked (const juce::File& storageDir)
{
    storageDir_ = storageDir;

    if (! storageDir.exists())
        storageDir.createDirectory();

    if (auto xml = knownPlugins_.createXml())
    {
        const juce::File xmlFile = storageDir.getChildFile (kKnownPluginsFileName);
        xml->writeTo (xmlFile);
    }
}

void PluginManager::stopActiveScan()
{
    cancelScan_.store (true, std::memory_order_release);
    if (scanThread_.joinable() && scanThread_.get_id() != std::this_thread::get_id())
        scanThread_.join();
    scanning_.store (false, std::memory_order_release);
}

bool PluginManager::isScanning() const noexcept
{
    return scanning_.load (std::memory_order_acquire);
}

void PluginManager::scanDefaultAndCustomPaths (const juce::FileSearchPath& customPaths,
                                               std::function<void (const juce::String&)> onProgress,
                                               std::function<void()> onFinished)
{
    stopActiveScan();
    cancelScan_.store (false, std::memory_order_release);
    scanning_.store (true, std::memory_order_release);

    juce::File storageDirCopy;
    {
        const juce::ScopedLock lock (stateMutex_);
        storageDirCopy = storageDir_;
    }

    if (storageDirCopy.getFullPathName().isEmpty())
    {
        storageDirCopy = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                             .getChildFile ("VoxRack");
    }

    if (! storageDirCopy.exists())
        storageDirCopy.createDirectory();

    const juce::File deadMansPedal = getDeadMansPedalFile (storageDirCopy);

    scanThread_ = std::thread ([this,
                                customPaths,
                                storageDirCopy,
                                deadMansPedal,
                                progressCb = std::move (onProgress),
                                finishedCb = std::move (onFinished)]() mutable
    {
        const auto formats = formatManager_.getFormats();
        for (auto* format : formats)
        {
            if (cancelScan_.load (std::memory_order_acquire))
                break;

            if (format == nullptr || ! format->canScanForPlugins())
                continue;

            juce::FileSearchPath searchPath = format->getDefaultLocationsToSearch();
            searchPath.addPath (customPaths);
            searchPath.removeRedundantPaths();

            juce::PluginDirectoryScanner scanner (knownPlugins_,
                                                  *format,
                                                  searchPath,
                                                  true,
                                                  deadMansPedal);

            juce::String pluginName;
            while (! cancelScan_.load (std::memory_order_acquire))
            {
                const bool hasMore = scanner.scanNextFile (true, pluginName);
                if (progressCb && pluginName.isNotEmpty())
                    progressCb (pluginName);

                if (! hasMore)
                    break;
            }
        }

        const bool wasCancelled = cancelScan_.load (std::memory_order_acquire);
        if (! wasCancelled)
        {
            const juce::ScopedLock lock (stateMutex_);
            saveStateLocked (storageDirCopy);
        }

        scanning_.store (false, std::memory_order_release);

        if (! wasCancelled && finishedCb)
            finishedCb();
    });
}

} // namespace voxrack
