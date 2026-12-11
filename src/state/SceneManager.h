#pragma once

#include <juce_core/juce_core.h>

#include "audio/VoxRackEngine.h"
#include "dsp/AutoDucker.h"
#include "dsp/VocalDspParams.h"
#include "dsp/VocalFxBus.h"
#include "hosting/PluginRack.h"

#include <vector>

namespace voxrack {

class PluginManager;

struct ScenePreset
{
    juce::String id;
    juce::String name;
    bool isFactory = false;
    MixerParams mixer;
    VocalChainParams vocal;
    ReverbParams reverb;
    DelayParams delay;
    AutoDuckerParams ducker;
    std::vector<PluginSlotSnapshot> plugins;
};

class SceneManager
{
public:
    SceneManager() = default;
    ~SceneManager() = default;

    static std::vector<ScenePreset> createFactoryPresets();

    void loadUserPresets (const juce::File& file);
    void saveUserPresets (const juce::File& file) const;

    const std::vector<ScenePreset>& getUserPresets() const noexcept;
    void addOrUpdateUserPreset (const ScenePreset& preset);
    bool renameUserPreset (const juce::String& id, const juce::String& newName);
    bool deleteUserPreset (const juce::String& id);

    bool applySceneToEngine (const ScenePreset& preset,
                             VoxRackEngine& engine,
                             PluginManager* pluginManager,
                             juce::String& errorOut);

private:
    static bool doPluginSnapshotsDiffer (const std::vector<PluginSlotSnapshot>& currentSnapshots,
                                         const std::vector<PluginSlotSnapshot>& targetSnapshots) noexcept;

    std::vector<ScenePreset> userPresets_;
};

} // namespace voxrack
