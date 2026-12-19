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

    enum Group { input = 1, voice = 2, effects = 4, backing = 8, outputs = 16, rack = 32,
                 mute = 64, all = 127 };
    int recall = all;
    bool favorite = false;
    juce::String category;
};

struct SessionState
{
    ScenePreset snapshot;
    juce::String activeId, deviceXml, secondaryType, secondaryName, trackPath, hotkeys;
    Soundboard::Settings pads {};
    RecordStemSelection stems;
    double position = 0;
    bool loop = false, protect = false, keysEnabled = false, stablePlugins = false;
    bool load (const juce::File&);
    juce::var encode() const;
    bool decode (const juce::var&);
    bool save (const juce::File&) const;
};

class SceneManager
{
public:
    static std::vector<ScenePreset> createFactoryPresets();
    static ScenePreset capture (VoxRackEngine&, bool includePlugins = true);
    static juce::var encode (const ScenePreset&);
    static bool decode (const juce::var&, ScenePreset&);
    static bool exportScene (const juce::File&, const ScenePreset&);
    static bool importScene (const juce::File&, ScenePreset&);
    void setLiveProtection (bool enabled) { protect_ = enabled; }
    bool liveProtection() const { return protect_; }

    juce::Result loadUserPresets (const juce::File& file);
    juce::Result saveUserPresets (const juce::File& file);
    juce::Result storePreset (const juce::File& file, const ScenePreset& preset);
    juce::Result removeStoredPreset (const juce::File& file, const juce::String& id);

    const std::vector<ScenePreset>& getUserPresets() const noexcept;
    void addOrUpdateUserPreset (const ScenePreset& preset);
    bool renameUserPreset (const juce::String& id, const juce::String& newName);
    bool deleteUserPreset (const juce::String& id);

    bool applySceneToEngine (const ScenePreset& preset,
                             VoxRackEngine& engine,
                             PluginManager* pluginManager,
                             juce::String& errorOut, bool requireAllPlugins = false);

private:
    static bool doPluginSnapshotsDiffer (const std::vector<PluginSlotSnapshot>& currentSnapshots,
                                         const std::vector<PluginSlotSnapshot>& targetSnapshots) noexcept;

    std::vector<ScenePreset> userPresets_;
    juce::String loadedContents_;
    bool loadFailed_ = false;
    bool protect_ = false;
    bool dirty_ = false;
};

} // namespace voxrack
