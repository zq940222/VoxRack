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
    obj->setProperty ("lowLatency", m.lowLatency);
    obj->setProperty ("padFaderDb", m.padFaderDb);
    juce::Array<juce::var> cue;
    for (auto level : m.cue)
    {
        auto* channel = new juce::DynamicObject();
        channel->setProperty ("linked", level.linked);
        channel->setProperty ("db", level.db);
        cue.add (juce::var (channel));
    }
    obj->setProperty ("cue", cue);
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
    m.lowLatency = readBoolProp (obj, "lowLatency", false);
    m.padFaderDb = std::clamp (readFloatProp (obj, "padFaderDb", 0), -60.0f, 12.0f);
    if (const auto* channels = obj->getProperty ("cue").getArray())
        for (int i = 0; i < std::min (channels->size(), static_cast<int> (Cue::count)); ++i)
        {
            const auto* channel = channels->getReference (i).getDynamicObject();
            auto& level = m.cue[static_cast<size_t> (i)];
            level.linked = readBoolProp (channel, "linked", true);
            level.db = std::clamp (readFloatProp (channel, "db", 0), -60.0f, 12.0f);
        }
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
    juce::Array<juce::var> order;
    for (auto module : p.order) order.add (static_cast<int> (module));
    root->setProperty ("order", order);
    auto* tune = new juce::DynamicObject();
    tune->setProperty ("enabled", p.tune.enabled);
    tune->setProperty ("fast", p.tune.fast);
    tune->setProperty ("preserve", p.tune.preserve);
    tune->setProperty ("root", p.tune.root);
    tune->setProperty ("scale", p.tune.scale);
    tune->setProperty ("notes", p.tune.notes);
    tune->setProperty ("speed", p.tune.speed);
    tune->setProperty ("amount", p.tune.amount);
    tune->setProperty ("humanize", p.tune.humanize);
    tune->setProperty ("formant", p.tune.formant);
    root->setProperty ("tune", juce::var (tune));
    root->setProperty ("match", p.match);
    root->setProperty ("bypass", p.bypass);
    {
        auto* obj = new juce::DynamicObject();
        obj->setProperty ("enabled", p.dynamicEq.enabled);
        juce::Array<juce::var> bands;
        for (const auto& b : p.dynamicEq.bands)
        {
            auto* band = new juce::DynamicObject();
            band->setProperty ("enabled", b.enabled);
            band->setProperty ("freqHz", b.freqHz);
            band->setProperty ("q", b.q);
            band->setProperty ("thresholdDb", b.thresholdDb);
            band->setProperty ("rangeDb", b.rangeDb);
            band->setProperty ("attackMs", b.attackMs);
            band->setProperty ("releaseMs", b.releaseMs);
            bands.add (juce::var (band));
        }
        obj->setProperty ("bands", bands);
        root->setProperty ("dynamicEq", juce::var (obj));
    }
    {
        auto* obj = new juce::DynamicObject();
        obj->setProperty ("enabled", p.multi.enabled);
        obj->setProperty ("lowHz", p.multi.lowHz);
        obj->setProperty ("highHz", p.multi.highHz);
        juce::Array<juce::var> bands;
        for (const auto& b : p.multi.bands)
        {
            auto* band = new juce::DynamicObject();
            band->setProperty ("enabled", b.enabled);
            band->setProperty ("thresholdDb", b.thresholdDb);
            band->setProperty ("ratio", b.ratio);
            band->setProperty ("attackMs", b.attackMs);
            band->setProperty ("releaseMs", b.releaseMs);
            band->setProperty ("makeupDb", b.makeupDb);
            bands.add (juce::var (band));
        }
        obj->setProperty ("bands", bands);
        root->setProperty ("multi", juce::var (obj));
    }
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

    if (const auto* tune = root->getProperty ("tune").getDynamicObject())
    {
        p.tune.enabled = readBoolProp (tune, "enabled", p.tune.enabled);
        p.tune.fast = readBoolProp (tune, "fast", p.tune.fast);
        p.tune.preserve = readBoolProp (tune, "preserve", p.tune.preserve);
        p.tune.root = static_cast<int> (tune->getProperty ("root"));
        p.tune.scale = static_cast<int> (tune->getProperty ("scale"));
        p.tune.notes = static_cast<int> (tune->getProperty ("notes"));
        p.tune.speed = readFloatProp (tune, "speed", p.tune.speed);
        p.tune.amount = readFloatProp (tune, "amount", p.tune.amount);
        p.tune.humanize = readFloatProp (tune, "humanize", p.tune.humanize);
        p.tune.formant = readFloatProp (tune, "formant", p.tune.formant);
        p.tune.validate();
    }
    p.bypass = readBoolProp (root, "bypass", false);
    p.match = readBoolProp (root, "match", false);
    if (auto* order = root->getProperty ("order").getArray(); order && order->size() == VocalChainParams::count)
    {
        for (int i = 0; i < order->size(); ++i)
        {
            const auto& item = order->getReference (i);
            const int index = static_cast<int> (item);
            if (! item.isInt() || index < 0 || index >= VocalChainParams::count)
            {
                p.order = VocalChainParams::defaultOrder;
                break;
            }
            p.order[static_cast<size_t> (i)] = static_cast<VocalChainParams::Module> (index);
        }
    }
    if (const auto* obj = root->getProperty ("dynamicEq").getDynamicObject())
    {
        p.dynamicEq.enabled = readBoolProp (obj, "enabled", p.dynamicEq.enabled);
        if (auto* bands = obj->getProperty ("bands").getArray())
        {
            for (int i = 0; i < std::min (3, bands->size()); ++i)
            {
                const auto* band = bands->getReference (i).getDynamicObject();
                if (! band) continue;
                auto& b = p.dynamicEq.bands[static_cast<size_t> (i)];
                b.enabled = readBoolProp (band, "enabled", b.enabled);
                b.freqHz = readFloatProp (band, "freqHz", b.freqHz);
                b.q = readFloatProp (band, "q", b.q);
                b.thresholdDb = readFloatProp (band, "thresholdDb", b.thresholdDb);
                b.rangeDb = readFloatProp (band, "rangeDb", b.rangeDb);
                b.attackMs = readFloatProp (band, "attackMs", b.attackMs);
                b.releaseMs = readFloatProp (band, "releaseMs", b.releaseMs);
            }
        }
    }
    if (const auto* obj = root->getProperty ("multi").getDynamicObject())
    {
        p.multi.enabled = readBoolProp (obj, "enabled", p.multi.enabled);
        p.multi.lowHz = readFloatProp (obj, "lowHz", p.multi.lowHz);
        p.multi.highHz = readFloatProp (obj, "highHz", p.multi.highHz);
        if (auto* bands = obj->getProperty ("bands").getArray())
        {
            for (int i = 0; i < std::min (3, bands->size()); ++i)
            {
                const auto* band = bands->getReference (i).getDynamicObject();
                if (! band) continue;
                auto& b = p.multi.bands[static_cast<size_t> (i)];
                b.enabled = readBoolProp (band, "enabled", b.enabled);
                b.thresholdDb = readFloatProp (band, "thresholdDb", b.thresholdDb);
                b.ratio = readFloatProp (band, "ratio", b.ratio);
                b.attackMs = readFloatProp (band, "attackMs", b.attackMs);
                b.releaseMs = readFloatProp (band, "releaseMs", b.releaseMs);
                b.makeupDb = readFloatProp (band, "makeupDb", b.makeupDb);
            }
        }
    }
    p.validate();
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
    obj->setProperty ("recall", preset.recall);
    obj->setProperty ("favorite", preset.favorite);
    obj->setProperty ("category", preset.category);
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
    p.category = readStringProp (obj, "category");
    p.favorite = readBoolProp (obj, "favorite", false);
    if (obj->hasProperty ("recall"))
    {
        p.recall = static_cast<int> (obj->getProperty ("recall"));
        if (p.recall <= 0 || p.recall > ScenePreset::all)
            return false;
    }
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

ScenePreset SceneManager::capture (VoxRackEngine& engine, bool includePlugins)
{
    ScenePreset p;
    p.id = "session";
    p.name = "Session";
    p.mixer = engine.getMixerParams();
    p.vocal = engine.getVocalChainParams();
    p.reverb = engine.getReverbParams();
    p.delay = engine.getDelayParams();
    p.ducker = engine.getAutoDuckerParams();
    if (includePlugins) p.plugins = engine.getPluginRack().captureSnapshots();
    return p;
}

juce::var SceneManager::encode (const ScenePreset& p) { return presetToVar (p); }
bool SceneManager::decode (const juce::var& json, ScenePreset& p) { return varToPreset (json, p); }

bool SceneManager::exportScene (const juce::File& file, const ScenePreset& preset)
{
    return writeSceneFile (file, juce::JSON::toString (presetToVar (preset)));
}

bool SceneManager::importScene (const juce::File& file, ScenePreset& p)
{
    const auto json = juce::JSON::parse (file);
    if (! json["mixer"].isObject() || ! json["vocal"].isObject() || ! varToPreset (json, p))
        return false;
    p.isFactory = false;
    p.id = "user_" + juce::Uuid().toString();
    return true;
}

juce::var SessionState::encode() const
{
    juce::var root (new juce::DynamicObject());
    auto& obj = *root.getDynamicObject();
    obj.setProperty ("version", 1);
    obj.setProperty ("snapshot", presetToVar (snapshot));
    obj.setProperty ("activeId", activeId);
    obj.setProperty ("deviceXml", deviceXml);
    obj.setProperty ("secondaryType", secondaryType);
    obj.setProperty ("secondaryName", secondaryName);
    obj.setProperty ("trackPath", trackPath);
    obj.setProperty ("position", position);
    obj.setProperty ("loop", loop);
    obj.setProperty ("protect", protect);
    obj.setProperty ("keysEnabled", keysEnabled);
    obj.setProperty ("stablePlugins", stablePlugins);
    obj.setProperty ("hotkeys", hotkeys);
    juce::Array<juce::var> slots;
    for (const auto& pad : pads)
    {
        auto* slot = new juce::DynamicObject();
        slot->setProperty ("path", pad.path);
        slot->setProperty ("gainDb", pad.gainDb);
        slot->setProperty ("route", static_cast<int> (pad.route));
        slots.add (juce::var (slot));
    }
    obj.setProperty ("pads", slots);
    obj.setProperty ("dry", stems.recordDry);
    obj.setProperty ("wet", stems.recordWet);
    obj.setProperty ("mix", stems.recordMix);
    obj.setProperty ("backingStem", stems.recordBacking);
    obj.setProperty ("padsStem", stems.recordPads);
    return root;
}

bool SessionState::save (const juce::File& file) const
{
    const auto root = encode();
    return writeSceneFile (file, juce::JSON::toString (root));
}

bool SessionState::load (const juce::File& file)
{
    return decode (juce::JSON::parse (file));
}

bool SessionState::decode (const juce::var& root)
{
    if (static_cast<int> (root["version"]) != 1 || ! root["snapshot"]["mixer"].isObject()
        || ! root["snapshot"]["vocal"].isObject() || ! varToPreset (root["snapshot"], snapshot))
        return false;
    snapshot.recall = ScenePreset::all;
    activeId = root["activeId"].toString();
    deviceXml = root["deviceXml"].toString();
    secondaryType = root["secondaryType"].toString();
    secondaryName = root["secondaryName"].toString();
    trackPath = root["trackPath"].toString();
    position = static_cast<double> (root["position"]);
    loop = root["loop"];
    protect = root["protect"];
    keysEnabled = root["keysEnabled"];
    stablePlugins = root["stablePlugins"];
    hotkeys = root["hotkeys"].toString();
    pads = {};
    if (const auto* slots = root["pads"].getArray())
        for (int i = 0; i < std::min (slots->size(), Soundboard::count); ++i)
        {
            auto& setting = pads[static_cast<size_t> (i)];
            const auto& slot = slots->getReference (i);
            setting.path = slot["path"].toString();
            setting.gainDb = readFloatProp (slot.getDynamicObject(), "gainDb", 0);
            const int route = slot["route"];
            setting.route = route >= Soundboard::monitor && route <= Soundboard::both
                                ? static_cast<Soundboard::Route> (route) : Soundboard::monitor;
        }
    stems = { static_cast<bool> (root["dry"]), static_cast<bool> (root["wet"]), static_cast<bool> (root["mix"]),
              static_cast<bool> (root["backingStem"]), static_cast<bool> (root["padsStem"]) };
    return true;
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
                                       juce::String& errorOut, bool requireAllPlugins)
{
    errorOut.clear();

    const int groups = preset.recall & (protect_ ? (ScenePreset::voice | ScenePreset::effects | ScenePreset::rack)
                                                  : ScenePreset::all);
    const bool pluginsDiffer = (groups & ScenePreset::rack) != 0
        && doPluginSnapshotsDiffer (engine.getPluginRack().captureSnapshots(), preset.plugins);

    if (engine.getRecorder().isRecording() && pluginsDiffer)
    {
        errorOut = juce::String::fromUTF8 ("录音进行中，无法切换包含第三方插件变更的场景预设，请先停止录音。");
        return false;
    }

    if (pluginsDiffer && ! engine.getPluginRack().applySnapshots (preset.plugins, pluginManager, requireAllPlugins))
    {
        errorOut = juce::String::fromUTF8 ("插件缺失或无法恢复，已保留原效果链。请检查插件扫描结果。");
        return false;
    }

    auto mix = engine.getMixerParams();
    const auto& target = preset.mixer;
    if (groups & ScenePreset::input)
    {
        mix.micGainDb = target.micGainDb;
        mix.micMonoToStereo = target.micMonoToStereo;
        mix.micFaderDb = target.micFaderDb;
    }
    if (groups & ScenePreset::mute)
    {
        mix.micMute = target.micMute;
        mix.micSolo = target.micSolo;
    }
    if (groups & ScenePreset::voice)
        engine.setVocalChainParams (preset.vocal);
    if (groups & ScenePreset::effects)
    {
        mix.reverbSendDb = target.reverbSendDb;
        mix.delaySendDb = target.delaySendDb;
        mix.fxFaderDb = target.fxFaderDb;
        mix.fxMute = target.fxMute;
        engine.setReverbParams (preset.reverb);
        engine.setDelayParams (preset.delay);
    }
    if (groups & ScenePreset::backing)
    {
        mix.bgmFaderDb = target.bgmFaderDb;
        mix.bgmMute = target.bgmMute;
        engine.setAutoDuckerParams (preset.ducker);
    }
    if (groups & ScenePreset::outputs)
    {
        mix.monitorVolumeDb = target.monitorVolumeDb;
        mix.cue = target.cue;
        mix.padFaderDb = target.padFaderDb;
        mix.lowLatency = target.lowLatency;
        mix.softwareMonitorEnabled = target.softwareMonitorEnabled;
        mix.streamVolumeDb = target.streamVolumeDb;
        mix.streamLimiterEnabled = target.streamLimiterEnabled;
        mix.streamLimiterCeilingDb = target.streamLimiterCeilingDb;
    }
    engine.setMixerParams (mix);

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
