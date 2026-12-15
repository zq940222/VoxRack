#include "state/SceneManager.h"

#include "hosting/PluginManager.h"

#include <algorithm>

namespace voxrack {

namespace {

bool writeSceneFile (const juce::File& file, const juce::String& text)
{
    juce::TemporaryFile temp (file, juce::TemporaryFile::useHiddenFile);
    {
        juce::FileOutputStream stream (temp.getFile());
        if (stream.failedToOpen() || ! stream.write (text.toRawUTF8(), text.getNumBytesAsUTF8()))
            return false;
        stream.flush();
        if (stream.getStatus().failed())
            return false;
    }
    return temp.overwriteTargetFileWithTemporary();
}

float readFloatProp (const juce::DynamicObject* obj, const juce::Identifier& key, float fallback)
{
    if (obj == nullptr || ! obj->hasProperty (key))
        return fallback;
    return static_cast<float> (static_cast<double> (obj->getProperty (key)));
}

bool readBoolProp (const juce::DynamicObject* obj, const juce::Identifier& key, bool fallback)
{
    if (obj == nullptr || ! obj->hasProperty (key))
        return fallback;
    return static_cast<bool> (obj->getProperty (key));
}

juce::String readStringProp (const juce::DynamicObject* obj, const juce::Identifier& key, const juce::String& fallback = {})
{
    if (obj == nullptr || ! obj->hasProperty (key))
        return fallback;
    return obj->getProperty (key).toString();
}

juce::var eqBandToVar (const EqBandParams& b)
{
    auto* obj = new juce::DynamicObject();
    obj->setProperty ("freqHz", b.freqHz);
    obj->setProperty ("gainDb", b.gainDb);
    obj->setProperty ("q", b.q);
    return juce::var (obj);
}

EqBandParams varToEqBand (const juce::var& v, const EqBandParams& fallback)
{
    const auto* obj = v.getDynamicObject();
    if (obj == nullptr)
        return fallback;

    EqBandParams b = fallback;
    b.freqHz = readFloatProp (obj, "freqHz", fallback.freqHz);
    b.gainDb = readFloatProp (obj, "gainDb", fallback.gainDb);
    b.q = readFloatProp (obj, "q", fallback.q);
    return b;
}

juce::var mixerToVar (const MixerParams& m)
{
    auto* obj = new juce::DynamicObject();
    obj->setProperty ("micGainDb", m.micGainDb);
    obj->setProperty ("micMonoToStereo", m.micMonoToStereo);
    obj->setProperty ("micFaderDb", m.micFaderDb);
    obj->setProperty ("micMute", m.micMute);
    obj->setProperty ("micSolo", m.micSolo);
    obj->setProperty ("reverbSendDb", m.reverbSendDb);
    obj->setProperty ("delaySendDb", m.delaySendDb);
    obj->setProperty ("bgmFaderDb", m.bgmFaderDb);
    obj->setProperty ("bgmMute", m.bgmMute);
    obj->setProperty ("fxFaderDb", m.fxFaderDb);
    obj->setProperty ("fxMute", m.fxMute);
    obj->setProperty ("monitorVolumeDb", m.monitorVolumeDb);
    obj->setProperty ("softwareMonitorEnabled", m.softwareMonitorEnabled);
    obj->setProperty ("streamVolumeDb", m.streamVolumeDb);
    obj->setProperty ("streamLimiterEnabled", m.streamLimiterEnabled);
    obj->setProperty ("streamLimiterCeilingDb", m.streamLimiterCeilingDb);
    return juce::var (obj);
}

MixerParams varToMixer (const juce::var& v)
{
    MixerParams m {};
    const auto* obj = v.getDynamicObject();
    if (obj == nullptr)
        return m;

    m.micGainDb = readFloatProp (obj, "micGainDb", m.micGainDb);
    m.micMonoToStereo = readBoolProp (obj, "micMonoToStereo", m.micMonoToStereo);
    m.micFaderDb = readFloatProp (obj, "micFaderDb", m.micFaderDb);
    m.micMute = readBoolProp (obj, "micMute", m.micMute);
    m.micSolo = readBoolProp (obj, "micSolo", m.micSolo);
    m.reverbSendDb = readFloatProp (obj, "reverbSendDb", m.reverbSendDb);
    m.delaySendDb = readFloatProp (obj, "delaySendDb", m.delaySendDb);
    m.bgmFaderDb = readFloatProp (obj, "bgmFaderDb", m.bgmFaderDb);
    m.bgmMute = readBoolProp (obj, "bgmMute", m.bgmMute);
    m.fxFaderDb = readFloatProp (obj, "fxFaderDb", m.fxFaderDb);
    m.fxMute = readBoolProp (obj, "fxMute", m.fxMute);
    m.monitorVolumeDb = readFloatProp (obj, "monitorVolumeDb", m.monitorVolumeDb);
    m.softwareMonitorEnabled = readBoolProp (obj, "softwareMonitorEnabled", m.softwareMonitorEnabled);
    m.streamVolumeDb = readFloatProp (obj, "streamVolumeDb", m.streamVolumeDb);
    m.streamLimiterEnabled = readBoolProp (obj, "streamLimiterEnabled", m.streamLimiterEnabled);
    m.streamLimiterCeilingDb = readFloatProp (obj, "streamLimiterCeilingDb", m.streamLimiterCeilingDb);
    return m;
}

juce::var vocalToVar (const VocalChainParams& p)
{
    auto* gateObj = new juce::DynamicObject();
    gateObj->setProperty ("enabled", p.gate.enabled);
    gateObj->setProperty ("thresholdDb", p.gate.thresholdDb);
    gateObj->setProperty ("attackMs", p.gate.attackMs);
    gateObj->setProperty ("releaseMs", p.gate.releaseMs);
    gateObj->setProperty ("holdMs", p.gate.holdMs);
    gateObj->setProperty ("rangeDb", p.gate.rangeDb);

    auto* eqObj = new juce::DynamicObject();
    eqObj->setProperty ("enabled", p.eq.enabled);
    eqObj->setProperty ("hpfHz", p.eq.hpfHz);
    eqObj->setProperty ("lowShelf", eqBandToVar (p.eq.lowShelf));
    eqObj->setProperty ("mid1", eqBandToVar (p.eq.mid1));
    eqObj->setProperty ("mid2", eqBandToVar (p.eq.mid2));
    eqObj->setProperty ("highShelf", eqBandToVar (p.eq.highShelf));

    auto* compObj = new juce::DynamicObject();
    compObj->setProperty ("enabled", p.comp.enabled);
    compObj->setProperty ("thresholdDb", p.comp.thresholdDb);
    compObj->setProperty ("ratio", p.comp.ratio);
    compObj->setProperty ("attackMs", p.comp.attackMs);
    compObj->setProperty ("releaseMs", p.comp.releaseMs);
    compObj->setProperty ("makeupDb", p.comp.makeupDb);

    auto* deEsserObj = new juce::DynamicObject();
    deEsserObj->setProperty ("enabled", p.deEsser.enabled);
    deEsserObj->setProperty ("freqHz", p.deEsser.freqHz);
    deEsserObj->setProperty ("thresholdDb", p.deEsser.thresholdDb);
    deEsserObj->setProperty ("maxReductionDb", p.deEsser.maxReductionDb);

    auto* root = new juce::DynamicObject();
    root->setProperty ("gate", juce::var (gateObj));
    root->setProperty ("eq", juce::var (eqObj));
    root->setProperty ("comp", juce::var (compObj));
    root->setProperty ("deEsser", juce::var (deEsserObj));
    return juce::var (root);
}

VocalChainParams varToVocal (const juce::var& v)
{
    VocalChainParams p {};
    const auto* root = v.getDynamicObject();
    if (root == nullptr)
        return p;

    if (const auto* gateObj = root->getProperty ("gate").getDynamicObject())
    {
        p.gate.enabled = readBoolProp (gateObj, "enabled", p.gate.enabled);
        p.gate.thresholdDb = readFloatProp (gateObj, "thresholdDb", p.gate.thresholdDb);
        p.gate.attackMs = readFloatProp (gateObj, "attackMs", p.gate.attackMs);
        p.gate.releaseMs = readFloatProp (gateObj, "releaseMs", p.gate.releaseMs);
        p.gate.holdMs = readFloatProp (gateObj, "holdMs", p.gate.holdMs);
        p.gate.rangeDb = readFloatProp (gateObj, "rangeDb", p.gate.rangeDb);
    }

    if (const auto* eqObj = root->getProperty ("eq").getDynamicObject())
    {
        p.eq.enabled = readBoolProp (eqObj, "enabled", p.eq.enabled);
        p.eq.hpfHz = readFloatProp (eqObj, "hpfHz", p.eq.hpfHz);
        p.eq.lowShelf = varToEqBand (eqObj->getProperty ("lowShelf"), p.eq.lowShelf);
        p.eq.mid1 = varToEqBand (eqObj->getProperty ("mid1"), p.eq.mid1);
        p.eq.mid2 = varToEqBand (eqObj->getProperty ("mid2"), p.eq.mid2);
        p.eq.highShelf = varToEqBand (eqObj->getProperty ("highShelf"), p.eq.highShelf);
    }

    if (const auto* compObj = root->getProperty ("comp").getDynamicObject())
    {
        p.comp.enabled = readBoolProp (compObj, "enabled", p.comp.enabled);
        p.comp.thresholdDb = readFloatProp (compObj, "thresholdDb", p.comp.thresholdDb);
        p.comp.ratio = readFloatProp (compObj, "ratio", p.comp.ratio);
        p.comp.attackMs = readFloatProp (compObj, "attackMs", p.comp.attackMs);
        p.comp.releaseMs = readFloatProp (compObj, "releaseMs", p.comp.releaseMs);
        p.comp.makeupDb = readFloatProp (compObj, "makeupDb", p.comp.makeupDb);
    }

    if (const auto* deEsserObj = root->getProperty ("deEsser").getDynamicObject())
    {
        p.deEsser.enabled = readBoolProp (deEsserObj, "enabled", p.deEsser.enabled);
        p.deEsser.freqHz = readFloatProp (deEsserObj, "freqHz", p.deEsser.freqHz);
        p.deEsser.thresholdDb = readFloatProp (deEsserObj, "thresholdDb", p.deEsser.thresholdDb);
        p.deEsser.maxReductionDb = readFloatProp (deEsserObj, "maxReductionDb", p.deEsser.maxReductionDb);
    }

    return p;
}

juce::var reverbToVar (const ReverbParams& r)
{
    auto* obj = new juce::DynamicObject();
    obj->setProperty ("enabled", r.enabled);
    obj->setProperty ("roomSize", r.roomSize);
    obj->setProperty ("damping", r.damping);
    obj->setProperty ("preDelayMs", r.preDelayMs);
    obj->setProperty ("wetLevel", r.wetLevel);
    return juce::var (obj);
}

ReverbParams varToReverb (const juce::var& v)
{
    ReverbParams r {};
    const auto* obj = v.getDynamicObject();
    if (obj == nullptr)
        return r;

    r.enabled = readBoolProp (obj, "enabled", r.enabled);
    r.roomSize = readFloatProp (obj, "roomSize", r.roomSize);
    r.damping = readFloatProp (obj, "damping", r.damping);
    r.preDelayMs = readFloatProp (obj, "preDelayMs", r.preDelayMs);
    r.wetLevel = readFloatProp (obj, "wetLevel", r.wetLevel);
    return r;
}

juce::var delayToVar (const DelayParams& d)
{
    auto* obj = new juce::DynamicObject();
    obj->setProperty ("enabled", d.enabled);
    obj->setProperty ("timeMs", d.timeMs);
    obj->setProperty ("feedback", d.feedback);
    obj->setProperty ("lowPassHz", d.lowPassHz);
    obj->setProperty ("wetLevel", d.wetLevel);
    return juce::var (obj);
}

DelayParams varToDelay (const juce::var& v)
{
    DelayParams d {};
    const auto* obj = v.getDynamicObject();
    if (obj == nullptr)
        return d;

    d.enabled = readBoolProp (obj, "enabled", d.enabled);
    d.timeMs = readFloatProp (obj, "timeMs", d.timeMs);
    d.feedback = readFloatProp (obj, "feedback", d.feedback);
    d.lowPassHz = readFloatProp (obj, "lowPassHz", d.lowPassHz);
    d.wetLevel = readFloatProp (obj, "wetLevel", d.wetLevel);
    return d;
}

juce::var duckerToVar (const AutoDuckerParams& a)
{
    auto* obj = new juce::DynamicObject();
    obj->setProperty ("enabled", a.enabled);
    obj->setProperty ("thresholdDb", a.thresholdDb);
    obj->setProperty ("depthDb", a.depthDb);
    obj->setProperty ("releaseMs", a.releaseMs);
    return juce::var (obj);
}

AutoDuckerParams varToDucker (const juce::var& v)
{
    AutoDuckerParams a {};
    const auto* obj = v.getDynamicObject();
    if (obj == nullptr)
        return a;

    a.enabled = readBoolProp (obj, "enabled", a.enabled);
    a.thresholdDb = readFloatProp (obj, "thresholdDb", a.thresholdDb);
    a.depthDb = readFloatProp (obj, "depthDb", a.depthDb);
    a.releaseMs = readFloatProp (obj, "releaseMs", a.releaseMs);
    return a;
}

juce::var presetToVar (const ScenePreset& preset)
{
    auto* obj = new juce::DynamicObject();
    obj->setProperty ("id", preset.id);
    obj->setProperty ("name", preset.name);
    obj->setProperty ("isFactory", preset.isFactory);
    obj->setProperty ("mixer", mixerToVar (preset.mixer));
    obj->setProperty ("vocal", vocalToVar (preset.vocal));
    obj->setProperty ("reverb", reverbToVar (preset.reverb));
    obj->setProperty ("delay", delayToVar (preset.delay));
    obj->setProperty ("ducker", duckerToVar (preset.ducker));

    juce::Array<juce::var> pluginsArr;
    for (const auto& snap : preset.plugins)
    {
        auto* pObj = new juce::DynamicObject();
        pObj->setProperty ("identifierString", snap.identifierString);
        pObj->setProperty ("name", snap.name);
        pObj->setProperty ("bypassed", snap.bypassed);
        pObj->setProperty ("stateBase64", snap.stateBase64);
        pluginsArr.add (juce::var (pObj));
    }
    obj->setProperty ("plugins", juce::var (pluginsArr));
    return juce::var (obj);
}

bool varToPreset (const juce::var& v, ScenePreset& out)
{
    const auto* obj = v.getDynamicObject();
    if (obj == nullptr)
        return false;

    ScenePreset p {};
    p.id = readStringProp (obj, "id");
    p.name = readStringProp (obj, "name");
    p.isFactory = readBoolProp (obj, "isFactory", false);

    if (p.id.isEmpty() || p.name.trim().isEmpty())
        return false;

    p.mixer = varToMixer (obj->getProperty ("mixer"));
    p.vocal = varToVocal (obj->getProperty ("vocal"));
    p.reverb = varToReverb (obj->getProperty ("reverb"));
    p.delay = varToDelay (obj->getProperty ("delay"));
    p.ducker = varToDucker (obj->getProperty ("ducker"));

    if (const auto* pluginsArr = obj->getProperty ("plugins").getArray())
    {
        for (const auto& item : *pluginsArr)
        {
            if (const auto* pObj = item.getDynamicObject())
            {
                PluginSlotSnapshot snap {};
                snap.identifierString = readStringProp (pObj, "identifierString");
                snap.name = readStringProp (pObj, "name");
                snap.bypassed = readBoolProp (pObj, "bypassed", false);
                snap.stateBase64 = readStringProp (pObj, "stateBase64");
                p.plugins.push_back (std::move (snap));
            }
        }
    }

    out = std::move (p);
    return true;
}

} // namespace

std::vector<ScenePreset> SceneManager::createFactoryPresets()
{
    std::vector<ScenePreset> presets;
    presets.reserve (4);

    // 1. 直播聊天
    {
        ScenePreset p {};
        p.id = "factory-live-chat";
        p.name = juce::String::fromUTF8 ("直播聊天");
        p.isFactory = true;

        p.mixer.micMonoToStereo = true;
        p.mixer.reverbSendDb = -60.0f;
        p.mixer.delaySendDb = -60.0f;
        p.mixer.bgmFaderDb = -6.0f;
        p.mixer.streamLimiterEnabled = true;
        p.mixer.streamLimiterCeilingDb = -1.0f;

        p.vocal.gate = { true, -42.0f, 5.0f, 80.0f, 30.0f, -40.0f };
        p.vocal.eq.enabled = true;
        p.vocal.eq.hpfHz = 90.0f;
        p.vocal.eq.lowShelf = { 120.0f, -1.0f, 0.707f };
        p.vocal.eq.mid1 = { 500.0f, -1.0f, 1.2f };
        p.vocal.eq.mid2 = { 3000.0f, 2.0f, 1.0f };
        p.vocal.eq.highShelf = { 10000.0f, 1.0f, 0.707f };
        p.vocal.comp = { true, -18.0f, 3.5f, 8.0f, 90.0f, 2.0f };
        p.vocal.deEsser = { true, 7000.0f, -24.0f, 8.0f };

        p.reverb.enabled = false;
        p.delay.enabled = false;
        p.ducker = { true, -26.0f, -12.0f, 150.0f };

        presets.push_back (std::move (p));
    }

    // 2. 流行唱歌
    {
        ScenePreset p {};
        p.id = "factory-pop-singing";
        p.name = juce::String::fromUTF8 ("流行唱歌");
        p.isFactory = true;

        p.mixer.micMonoToStereo = true;
        p.mixer.reverbSendDb = -8.0f;
        p.mixer.delaySendDb = -14.0f;
        p.mixer.fxFaderDb = 0.0f;
        p.mixer.bgmFaderDb = -2.0f;
        p.mixer.streamLimiterEnabled = true;
        p.mixer.streamLimiterCeilingDb = -1.0f;

        p.vocal.gate = { true, -45.0f, 4.0f, 100.0f, 35.0f, -36.0f };
        p.vocal.eq.enabled = true;
        p.vocal.eq.hpfHz = 85.0f;
        p.vocal.eq.lowShelf = { 120.0f, 1.0f, 0.707f };
        p.vocal.eq.mid1 = { 450.0f, -1.5f, 1.3f };
        p.vocal.eq.mid2 = { 3200.0f, 2.5f, 1.0f };
        p.vocal.eq.highShelf = { 10500.0f, 2.0f, 0.707f };
        p.vocal.comp = { true, -16.0f, 4.0f, 10.0f, 100.0f, 3.0f };
        p.vocal.deEsser = { true, 6800.0f, -22.0f, 10.0f };

        p.reverb = { true, 0.65f, 0.45f, 25.0f, 0.45f };
        p.delay = { true, 320.0f, 0.28f, 3800.0f, 0.25f };
        p.ducker.enabled = false;

        presets.push_back (std::move (p));
    }

    // 3. 清唱录制
    {
        ScenePreset p {};
        p.id = "factory-acapella-record";
        p.name = juce::String::fromUTF8 ("清唱录制");
        p.isFactory = true;

        p.mixer.micMonoToStereo = true;
        p.mixer.reverbSendDb = -12.0f;
        p.mixer.delaySendDb = -60.0f;
        p.mixer.bgmMute = true;
        p.mixer.streamLimiterEnabled = true;
        p.mixer.streamLimiterCeilingDb = -1.0f;

        p.vocal.gate = { true, -48.0f, 5.0f, 110.0f, 40.0f, -32.0f };
        p.vocal.eq.enabled = true;
        p.vocal.eq.hpfHz = 80.0f;
        p.vocal.eq.lowShelf = { 120.0f, 0.5f, 0.707f };
        p.vocal.eq.mid1 = { 800.0f, 0.0f, 1.0f };
        p.vocal.eq.mid2 = { 3000.0f, 1.0f, 1.0f };
        p.vocal.eq.highShelf = { 10000.0f, 1.5f, 0.707f };
        p.vocal.comp = { true, -20.0f, 2.5f, 12.0f, 120.0f, 1.5f };
        p.vocal.deEsser = { true, 7200.0f, -25.0f, 6.0f };

        p.reverb = { true, 0.45f, 0.55f, 18.0f, 0.28f };
        p.delay.enabled = false;
        p.ducker.enabled = false;

        presets.push_back (std::move (p));
    }

    // 4. 纯干声
    {
        ScenePreset p {};
        p.id = "factory-dry-vocal";
        p.name = juce::String::fromUTF8 ("纯干声");
        p.isFactory = true;

        p.mixer.micMonoToStereo = true;
        p.mixer.reverbSendDb = -60.0f;
        p.mixer.delaySendDb = -60.0f;
        p.mixer.streamLimiterEnabled = true;
        p.mixer.streamLimiterCeilingDb = -1.0f;

        p.vocal.gate.enabled = false;
        p.vocal.eq.enabled = false;
        p.vocal.comp.enabled = false;
        p.vocal.deEsser.enabled = false;

        p.reverb.enabled = false;
        p.delay.enabled = false;
        p.ducker.enabled = false;

        presets.push_back (std::move (p));
    }

    return presets;
}

juce::Result SceneManager::loadUserPresets (const juce::File& file)
{
    loadFailed_ = true;
    const auto invalid = juce::Result::fail (juce::String::fromUTF8 ("无法读取场景文件，已保留原文件。请检查 scenes.json 或从备份恢复。"));
    if (file == juce::File() || file.isDirectory())
        return invalid;

    std::vector<ScenePreset> loaded;
    const auto contents = file.loadFileAsString();
    if (file.exists())
    {
        const auto parsed = juce::JSON::parse (contents);
        const auto* root = parsed.getDynamicObject();
        if (root == nullptr || (root->hasProperty ("version") && static_cast<int> (root->getProperty ("version")) != 1))
            return invalid;
        const auto* presets = root->getProperty ("presets").getArray();
        if (presets == nullptr)
            return invalid;
        for (const auto& item : *presets)
        {
            ScenePreset preset;
            if (! varToPreset (item, preset))
                return invalid;
            preset.isFactory = false;
            loaded.push_back (std::move (preset));
        }
    }

    userPresets_ = std::move (loaded);
    loadedContents_ = contents;
    loadFailed_ = false;
    dirty_ = false;
    return juce::Result::ok();
}

juce::Result SceneManager::saveUserPresets (const juce::File& file)
{
    if (loadFailed_)
        return juce::Result::fail (juce::String::fromUTF8 ("场景文件读取失败，请先恢复 scenes.json 并重启。"));
    if (! dirty_)
        return juce::Result::ok();

    const auto failed = juce::Result::fail (juce::String::fromUTF8 ("场景保存失败，请检查磁盘权限与空间。"));
    if (file == juce::File() || file.isDirectory() || file.getParentDirectory().createDirectory().failed())
        return failed;

    juce::InterProcessLock lock ("VoxRack-scenes-" + juce::String::toHexString (file.getFullPathName().hashCode64()));
    if (! lock.enter (250))
        return juce::Result::fail (juce::String::fromUTF8 ("场景文件正在使用，请稍后重试。"));
    if (file.exists() != loadedContents_.isNotEmpty()
        || (file.exists() && file.loadFileAsString() != loadedContents_))
        return juce::Result::fail (juce::String::fromUTF8 ("场景文件已被其他实例修改，请重启后重试。"));

    auto* rootObj = new juce::DynamicObject();
    rootObj->setProperty ("version", 1);

    juce::Array<juce::var> presetsArr;
    for (const auto& preset : userPresets_)
        presetsArr.add (presetToVar (preset));

    rootObj->setProperty ("presets", juce::var (presetsArr));

    const juce::String jsonText = juce::JSON::toString (juce::var (rootObj), false);
    if (loadedContents_.isNotEmpty()
        && ! writeSceneFile (file.getSiblingFile (file.getFileName() + ".bak"), loadedContents_))
        return failed;
    if (! writeSceneFile (file, jsonText))
        return failed;

    loadedContents_ = jsonText;
    dirty_ = false;
    return juce::Result::ok();
}

juce::Result SceneManager::storePreset (const juce::File& file, const ScenePreset& preset)
{
    auto next = *this;
    next.addOrUpdateUserPreset (preset);
    auto result = next.saveUserPresets (file);
    if (result.wasOk())
        *this = std::move (next);
    return result;
}

juce::Result SceneManager::removeStoredPreset (const juce::File& file, const juce::String& id)
{
    auto next = *this;
    if (! next.deleteUserPreset (id))
        return juce::Result::fail (juce::String::fromUTF8 ("找不到该场景。"));
    auto result = next.saveUserPresets (file);
    if (result.wasOk())
        *this = std::move (next);
    return result;
}

const std::vector<ScenePreset>& SceneManager::getUserPresets() const noexcept
{
    return userPresets_;
}

void SceneManager::addOrUpdateUserPreset (const ScenePreset& preset)
{
    dirty_ = true;
    ScenePreset copy = preset;
    copy.isFactory = false;
    if (copy.id.isEmpty())
        copy.id = juce::Uuid().toString();

    for (auto& existing : userPresets_)
    {
        if (existing.id == copy.id)
        {
            existing = std::move (copy);
            return;
        }
    }

    userPresets_.push_back (std::move (copy));
}

bool SceneManager::renameUserPreset (const juce::String& id, const juce::String& newName)
{
    if (id.isEmpty() || newName.isEmpty())
        return false;

    for (auto& preset : userPresets_)
    {
        if (preset.id == id)
        {
            dirty_ = true;
            preset.name = newName;
            return true;
        }
    }

    return false;
}

bool SceneManager::deleteUserPreset (const juce::String& id)
{
    const auto it = std::find_if (userPresets_.begin(), userPresets_.end(),
                                  [&id] (const ScenePreset& p) { return p.id == id; });
    if (it == userPresets_.end())
        return false;

    dirty_ = true;
    userPresets_.erase (it);
    return true;
}

bool SceneManager::applySceneToEngine (const ScenePreset& preset,
                                       VoxRackEngine& engine,
                                       PluginManager* pluginManager,
                                       juce::String& errorOut)
{
    errorOut.clear();

    const auto currentSnapshots = engine.getPluginRack().captureSnapshots();
    const bool pluginsDiffer = doPluginSnapshotsDiffer (currentSnapshots, preset.plugins);

    if (engine.getRecorder().isRecording() && pluginsDiffer)
    {
        errorOut = juce::String::fromUTF8 ("录音进行中，无法切换包含第三方插件变更的场景预设，请先停止录音。");
        return false;
    }

    engine.setMixerParams (preset.mixer);
    engine.setVocalChainParams (preset.vocal);
    engine.setReverbParams (preset.reverb);
    engine.setDelayParams (preset.delay);
    engine.setAutoDuckerParams (preset.ducker);

    if (pluginsDiffer)
        engine.getPluginRack().applySnapshots (preset.plugins, pluginManager);

    return true;
}

bool SceneManager::doPluginSnapshotsDiffer (const std::vector<PluginSlotSnapshot>& currentSnapshots,
                                            const std::vector<PluginSlotSnapshot>& targetSnapshots) noexcept
{
    const size_t maxCount = std::max (currentSnapshots.size(), targetSnapshots.size());

    for (size_t i = 0; i < maxCount; ++i)
    {
        const PluginSlotSnapshot cur = (i < currentSnapshots.size()) ? currentSnapshots[i] : PluginSlotSnapshot {};
        const PluginSlotSnapshot tgt = (i < targetSnapshots.size()) ? targetSnapshots[i] : PluginSlotSnapshot {};

        if (cur.identifierString != tgt.identifierString
            || cur.bypassed != tgt.bypassed
            || cur.stateBase64 != tgt.stateBase64)
        {
            return true;
        }
    }

    return false;
}

} // namespace voxrack
