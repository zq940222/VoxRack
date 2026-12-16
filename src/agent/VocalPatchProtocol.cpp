#include "agent/VocalPatchProtocol.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace voxrack {

namespace {

constexpr float kClampEpsilon = 1.0e-6f;

inline double sanitizeDouble (float value, float fallback) noexcept
{
    return std::isfinite (value) ? static_cast<double> (value) : static_cast<double> (fallback);
}

inline bool isJsonObject (const juce::var& v) noexcept
{
    return v.getDynamicObject() != nullptr;
}

juce::var eqBandToVar (const EqBandParams& b)
{
    auto* obj = new juce::DynamicObject();
    obj->setProperty ("freqHz", sanitizeDouble (b.freqHz, 1000.0f));
    obj->setProperty ("gainDb", sanitizeDouble (b.gainDb, 0.0f));
    obj->setProperty ("q", sanitizeDouble (b.q, 0.707f));
    return juce::var (obj);
}

juce::var mixerToVar (const MixerParams& m)
{
    auto* obj = new juce::DynamicObject();
    obj->setProperty ("micGainDb", sanitizeDouble (m.micGainDb, 0.0f));
    obj->setProperty ("micMonoToStereo", m.micMonoToStereo);
    obj->setProperty ("micFaderDb", sanitizeDouble (m.micFaderDb, 0.0f));
    obj->setProperty ("micMute", m.micMute);
    obj->setProperty ("micSolo", m.micSolo);
    obj->setProperty ("reverbSendDb", sanitizeDouble (m.reverbSendDb, -60.0f));
    obj->setProperty ("delaySendDb", sanitizeDouble (m.delaySendDb, -60.0f));
    obj->setProperty ("bgmFaderDb", sanitizeDouble (m.bgmFaderDb, 0.0f));
    obj->setProperty ("bgmMute", m.bgmMute);
    obj->setProperty ("fxFaderDb", sanitizeDouble (m.fxFaderDb, 0.0f));
    obj->setProperty ("fxMute", m.fxMute);
    obj->setProperty ("monitorVolumeDb", sanitizeDouble (m.monitorVolumeDb, 0.0f));
    obj->setProperty ("softwareMonitorEnabled", m.softwareMonitorEnabled);
    obj->setProperty ("streamVolumeDb", sanitizeDouble (m.streamVolumeDb, 0.0f));
    obj->setProperty ("streamLimiterEnabled", m.streamLimiterEnabled);
    obj->setProperty ("streamLimiterCeilingDb", sanitizeDouble (m.streamLimiterCeilingDb, -1.0f));
    return juce::var (obj);
}

juce::var vocalToVar (const VocalChainParams& p)
{
    auto* gateObj = new juce::DynamicObject();
    gateObj->setProperty ("enabled", p.gate.enabled);
    gateObj->setProperty ("thresholdDb", sanitizeDouble (p.gate.thresholdDb, -40.0f));
    gateObj->setProperty ("attackMs", sanitizeDouble (p.gate.attackMs, 5.0f));
    gateObj->setProperty ("releaseMs", sanitizeDouble (p.gate.releaseMs, 80.0f));
    gateObj->setProperty ("holdMs", sanitizeDouble (p.gate.holdMs, 30.0f));
    gateObj->setProperty ("rangeDb", sanitizeDouble (p.gate.rangeDb, -40.0f));

    auto* eqObj = new juce::DynamicObject();
    eqObj->setProperty ("enabled", p.eq.enabled);
    eqObj->setProperty ("hpfHz", sanitizeDouble (p.eq.hpfHz, 80.0f));
    eqObj->setProperty ("lowShelf", eqBandToVar (p.eq.lowShelf));
    eqObj->setProperty ("mid1", eqBandToVar (p.eq.mid1));
    eqObj->setProperty ("mid2", eqBandToVar (p.eq.mid2));
    eqObj->setProperty ("highShelf", eqBandToVar (p.eq.highShelf));

    auto* compObj = new juce::DynamicObject();
    compObj->setProperty ("enabled", p.comp.enabled);
    compObj->setProperty ("thresholdDb", sanitizeDouble (p.comp.thresholdDb, -18.0f));
    compObj->setProperty ("ratio", sanitizeDouble (p.comp.ratio, 3.0f));
    compObj->setProperty ("attackMs", sanitizeDouble (p.comp.attackMs, 10.0f));
    compObj->setProperty ("releaseMs", sanitizeDouble (p.comp.releaseMs, 100.0f));
    compObj->setProperty ("makeupDb", sanitizeDouble (p.comp.makeupDb, 0.0f));

    auto* deEsserObj = new juce::DynamicObject();
    deEsserObj->setProperty ("enabled", p.deEsser.enabled);
    deEsserObj->setProperty ("freqHz", sanitizeDouble (p.deEsser.freqHz, 7000.0f));
    deEsserObj->setProperty ("thresholdDb", sanitizeDouble (p.deEsser.thresholdDb, -24.0f));
    deEsserObj->setProperty ("maxReductionDb", sanitizeDouble (p.deEsser.maxReductionDb, 10.0f));

    auto* root = new juce::DynamicObject();
    root->setProperty ("gate", juce::var (gateObj));
    root->setProperty ("eq", juce::var (eqObj));
    root->setProperty ("comp", juce::var (compObj));
    root->setProperty ("deEsser", juce::var (deEsserObj));
    return juce::var (root);
}

juce::var reverbToVar (const ReverbParams& r)
{
    auto* obj = new juce::DynamicObject();
    obj->setProperty ("enabled", r.enabled);
    obj->setProperty ("roomSize", sanitizeDouble (r.roomSize, 0.5f));
    obj->setProperty ("damping", sanitizeDouble (r.damping, 0.5f));
    obj->setProperty ("preDelayMs", sanitizeDouble (r.preDelayMs, 20.0f));
    obj->setProperty ("wetLevel", sanitizeDouble (r.wetLevel, 0.35f));
    return juce::var (obj);
}

juce::var delayToVar (const DelayParams& d)
{
    auto* obj = new juce::DynamicObject();
    obj->setProperty ("enabled", d.enabled);
    obj->setProperty ("timeMs", sanitizeDouble (d.timeMs, 250.0f));
    obj->setProperty ("feedback", sanitizeDouble (d.feedback, 0.35f));
    obj->setProperty ("lowPassHz", sanitizeDouble (d.lowPassHz, 4000.0f));
    obj->setProperty ("wetLevel", sanitizeDouble (d.wetLevel, 0.3f));
    return juce::var (obj);
}

juce::var duckerToVar (const AutoDuckerParams& a)
{
    auto* obj = new juce::DynamicObject();
    obj->setProperty ("enabled", a.enabled);
    obj->setProperty ("thresholdDb", sanitizeDouble (a.thresholdDb, -25.0f));
    obj->setProperty ("depthDb", sanitizeDouble (a.depthDb, -12.0f));
    obj->setProperty ("releaseMs", sanitizeDouble (a.releaseMs, 100.0f));
    return juce::var (obj);
}

bool tryExtractBalancedJsonObject (const juce::String& text,
                                   juce::var& outObj,
                                   juce::String& lastError)
{
    auto scanFrom = text.getCharPointer();
    while (! scanFrom.isEmpty())
    {
        while (! scanFrom.isEmpty() && *scanFrom != '{')
            ++scanFrom;

        if (scanFrom.isEmpty())
            break;

        const auto objStart = scanFrom;
        auto cur = scanFrom;
        int depth = 0;
        bool inString = false;
        bool escape = false;
        bool closed = false;

        while (! cur.isEmpty())
        {
            const juce::juce_wchar ch = *cur;
            ++cur;

            if (inString)
            {
                if (escape)
                    escape = false;
                else if (ch == '\\')
                    escape = true;
                else if (ch == '"')
                    inString = false;
            }
            else
            {
                if (ch == '"')
                {
                    inString = true;
                }
                else if (ch == '{')
                {
                    ++depth;
                }
                else if (ch == '}')
                {
                    --depth;
                    if (depth == 0)
                    {
                        closed = true;
                        const juce::String candidate (objStart, cur);
                        juce::var parsed;
                        const juce::Result res = juce::JSON::parse (candidate, parsed);
                        if (res.wasOk() && isJsonObject (parsed))
                        {
                            outObj = parsed;
                            return true;
                        }
                        if (res.failed())
                            lastError = res.getErrorMessage();
                        break;
                    }
                }
            }
        }

        if (! closed)
        {
            lastError = "Unclosed '{' in JSON object.";
            break;
        }

        scanFrom = objStart;
        ++scanFrom;
    }

    return false;
}

bool readClampedFloat (const juce::DynamicObject* obj,
                       const juce::Identifier& key,
                       const juce::String& fieldPath,
                       float minVal,
                       float maxVal,
                       float& targetField,
                       juce::StringArray& clampedFields,
                       juce::String& errorOut)
{
    if (obj == nullptr || ! obj->hasProperty (key))
        return true;

    const auto& prop = obj->getProperty (key);
    if (prop.isVoid() || prop.isUndefined())
        return true;

    double rawDouble = 0.0;
    if (prop.isDouble() || prop.isInt() || prop.isInt64())
    {
        rawDouble = static_cast<double> (prop);
    }
    else if (prop.isString())
    {
        const juce::String str = prop.toString().trim();
        if (str.isEmpty())
        {
            errorOut = "Empty numeric string for '" + fieldPath + "'.";
            return false;
        }
        auto parsePtr = str.getCharPointer();
        rawDouble = juce::CharacterFunctions::readDoubleValue (parsePtr);
        if (! parsePtr.findEndOfWhitespace().isEmpty())
        {
            errorOut = "Invalid numeric value for '" + fieldPath + "'.";
            return false;
        }
    }
    else
    {
        errorOut = "Expected numeric value for '" + fieldPath + "'.";
        return false;
    }

    if (! std::isfinite (rawDouble))
    {
        errorOut = "Non-finite numeric value for '" + fieldPath + "'.";
        return false;
    }

    const float val = static_cast<float> (rawDouble);
    if (val < minVal - kClampEpsilon || val > maxVal + kClampEpsilon)
        clampedFields.addIfNotAlreadyThere (fieldPath);

    targetField = std::clamp (val, minVal, maxVal);
    return true;
}

bool readBoolField (const juce::DynamicObject* obj,
                    const juce::Identifier& key,
                    const juce::String& fieldPath,
                    bool& targetField,
                    juce::String& errorOut)
{
    if (obj == nullptr || ! obj->hasProperty (key))
        return true;

    const auto& prop = obj->getProperty (key);
    if (prop.isVoid() || prop.isUndefined())
        return true;

    if (prop.isBool())
    {
        targetField = static_cast<bool> (prop);
        return true;
    }

    if (prop.isInt() || prop.isInt64())
    {
        targetField = (static_cast<int> (prop) != 0);
        return true;
    }

    if (prop.isString())
    {
        const juce::String s = prop.toString().trim().toLowerCase();
        if (s == "true" || s == "1" || s == "on")
        {
            targetField = true;
            return true;
        }
        if (s == "false" || s == "0" || s == "off")
        {
            targetField = false;
            return true;
        }
    }

    errorOut = "Expected boolean value for '" + fieldPath + "'.";
    return false;
}

bool getOptionalChildObject (const juce::DynamicObject* parent,
                             const juce::Identifier& key,
                             const juce::String& objectPath,
                             const juce::DynamicObject*& outChild,
                             juce::String& errorOut)
{
    outChild = nullptr;
    if (parent == nullptr || ! parent->hasProperty (key))
        return true;

    const auto& prop = parent->getProperty (key);
    if (prop.isVoid() || prop.isUndefined())
        return true;

    outChild = prop.getDynamicObject();
    if (outChild == nullptr)
    {
        errorOut = "Expected JSON object for '" + objectPath + "'.";
        return false;
    }

    return true;
}

bool patchMixerFields (const juce::DynamicObject* obj,
                       MixerParams& m,
                       juce::StringArray& clampedFields,
                       juce::String& errorOut)
{
    if (obj == nullptr)
        return true;

    return readClampedFloat (obj, "micGainDb", "mixer.micGainDb", -24.0f, 24.0f, m.micGainDb, clampedFields, errorOut)
        && readBoolField (obj, "micMonoToStereo", "mixer.micMonoToStereo", m.micMonoToStereo, errorOut)
        && readClampedFloat (obj, "micFaderDb", "mixer.micFaderDb", -60.0f, 6.0f, m.micFaderDb, clampedFields, errorOut)
        && readBoolField (obj, "micMute", "mixer.micMute", m.micMute, errorOut)
        && readBoolField (obj, "micSolo", "mixer.micSolo", m.micSolo, errorOut)
        && readClampedFloat (obj, "reverbSendDb", "mixer.reverbSendDb", -60.0f, 6.0f, m.reverbSendDb, clampedFields, errorOut)
        && readClampedFloat (obj, "delaySendDb", "mixer.delaySendDb", -60.0f, 6.0f, m.delaySendDb, clampedFields, errorOut)
        && readClampedFloat (obj, "bgmFaderDb", "mixer.bgmFaderDb", -60.0f, 6.0f, m.bgmFaderDb, clampedFields, errorOut)
        && readBoolField (obj, "bgmMute", "mixer.bgmMute", m.bgmMute, errorOut)
        && readClampedFloat (obj, "fxFaderDb", "mixer.fxFaderDb", -60.0f, 6.0f, m.fxFaderDb, clampedFields, errorOut)
        && readBoolField (obj, "fxMute", "mixer.fxMute", m.fxMute, errorOut)
        && readClampedFloat (obj, "monitorVolumeDb", "mixer.monitorVolumeDb", -60.0f, 6.0f, m.monitorVolumeDb, clampedFields, errorOut)
        && readBoolField (obj, "softwareMonitorEnabled", "mixer.softwareMonitorEnabled", m.softwareMonitorEnabled, errorOut)
        && readClampedFloat (obj, "streamVolumeDb", "mixer.streamVolumeDb", -60.0f, 6.0f, m.streamVolumeDb, clampedFields, errorOut)
        && readBoolField (obj, "streamLimiterEnabled", "mixer.streamLimiterEnabled", m.streamLimiterEnabled, errorOut)
        && readClampedFloat (obj, "streamLimiterCeilingDb", "mixer.streamLimiterCeilingDb", -12.0f, -0.3f, m.streamLimiterCeilingDb, clampedFields, errorOut);
}

bool patchEqBand (const juce::DynamicObject* eqObj,
                  const juce::Identifier& bandKey,
                  const juce::String& bandPath,
                  float minFreqHz,
                  float maxFreqHz,
                  EqBandParams& band,
                  juce::StringArray& clampedFields,
                  juce::String& errorOut)
{
    const juce::DynamicObject* bandObj = nullptr;
    if (! getOptionalChildObject (eqObj, bandKey, bandPath, bandObj, errorOut))
        return false;
    if (bandObj == nullptr)
        return true;

    return readClampedFloat (bandObj, "freqHz", bandPath + ".freqHz", minFreqHz, maxFreqHz, band.freqHz, clampedFields, errorOut)
        && readClampedFloat (bandObj, "gainDb", bandPath + ".gainDb", -15.0f, 15.0f, band.gainDb, clampedFields, errorOut)
        && readClampedFloat (bandObj, "q", bandPath + ".q", 0.2f, 10.0f, band.q, clampedFields, errorOut);
}

bool patchGateObject (const juce::DynamicObject* gateObj,
                      NoiseGateParams& g,
                      juce::StringArray& clampedFields,
                      juce::String& errorOut)
{
    if (gateObj == nullptr)
        return true;

    return readBoolField (gateObj, "enabled", "vocal.gate.enabled", g.enabled, errorOut)
        && readClampedFloat (gateObj, "thresholdDb", "vocal.gate.thresholdDb", -90.0f, 0.0f, g.thresholdDb, clampedFields, errorOut)
        && readClampedFloat (gateObj, "attackMs", "vocal.gate.attackMs", 0.1f, 100.0f, g.attackMs, clampedFields, errorOut)
        && readClampedFloat (gateObj, "releaseMs", "vocal.gate.releaseMs", 5.0f, 2000.0f, g.releaseMs, clampedFields, errorOut)
        && readClampedFloat (gateObj, "holdMs", "vocal.gate.holdMs", 0.0f, 1000.0f, g.holdMs, clampedFields, errorOut)
        && readClampedFloat (gateObj, "rangeDb", "vocal.gate.rangeDb", -90.0f, 0.0f, g.rangeDb, clampedFields, errorOut);
}

bool patchEqObject (const juce::DynamicObject* eqObj,
                    VocalEqParams& eq,
                    juce::StringArray& clampedFields,
                    juce::String& errorOut)
{
    if (eqObj == nullptr)
        return true;

    return readBoolField (eqObj, "enabled", "vocal.eq.enabled", eq.enabled, errorOut)
        && readClampedFloat (eqObj, "hpfHz", "vocal.eq.hpfHz", 20.0f, 300.0f, eq.hpfHz, clampedFields, errorOut)
        && patchEqBand (eqObj, "lowShelf", "vocal.eq.lowShelf", 40.0f, 400.0f, eq.lowShelf, clampedFields, errorOut)
        && patchEqBand (eqObj, "mid1", "vocal.eq.mid1", 200.0f, 2500.0f, eq.mid1, clampedFields, errorOut)
        && patchEqBand (eqObj, "mid2", "vocal.eq.mid2", 1000.0f, 8000.0f, eq.mid2, clampedFields, errorOut)
        && patchEqBand (eqObj, "highShelf", "vocal.eq.highShelf", 4000.0f, 18000.0f, eq.highShelf, clampedFields, errorOut);
}

bool patchCompObject (const juce::DynamicObject* compObj,
                      CompressorParams& c,
                      juce::StringArray& clampedFields,
                      juce::String& errorOut)
{
    if (compObj == nullptr)
        return true;

    return readBoolField (compObj, "enabled", "vocal.comp.enabled", c.enabled, errorOut)
        && readClampedFloat (compObj, "thresholdDb", "vocal.comp.thresholdDb", -60.0f, 0.0f, c.thresholdDb, clampedFields, errorOut)
        && readClampedFloat (compObj, "ratio", "vocal.comp.ratio", 1.0f, 20.0f, c.ratio, clampedFields, errorOut)
        && readClampedFloat (compObj, "attackMs", "vocal.comp.attackMs", 0.1f, 200.0f, c.attackMs, clampedFields, errorOut)
        && readClampedFloat (compObj, "releaseMs", "vocal.comp.releaseMs", 5.0f, 2000.0f, c.releaseMs, clampedFields, errorOut)
        && readClampedFloat (compObj, "makeupDb", "vocal.comp.makeupDb", 0.0f, 18.0f, c.makeupDb, clampedFields, errorOut);
}

bool patchDeEsserObject (const juce::DynamicObject* deObj,
                         DeEsserParams& d,
                         juce::StringArray& clampedFields,
                         juce::String& errorOut)
{
    if (deObj == nullptr)
        return true;

    return readBoolField (deObj, "enabled", "vocal.deEsser.enabled", d.enabled, errorOut)
        && readClampedFloat (deObj, "freqHz", "vocal.deEsser.freqHz", 3000.0f, 12000.0f, d.freqHz, clampedFields, errorOut)
        && readClampedFloat (deObj, "thresholdDb", "vocal.deEsser.thresholdDb", -60.0f, 0.0f, d.thresholdDb, clampedFields, errorOut)
        && readClampedFloat (deObj, "maxReductionDb", "vocal.deEsser.maxReductionDb", 0.0f, 24.0f, d.maxReductionDb, clampedFields, errorOut);
}

bool patchVocalSubsections (const juce::DynamicObject* parentObj,
                            VocalChainParams& vocal,
                            juce::StringArray& clampedFields,
                            juce::String& errorOut)
{
    if (parentObj == nullptr)
        return true;

    const juce::DynamicObject* gateObj = nullptr;
    const juce::DynamicObject* eqObj = nullptr;
    const juce::DynamicObject* compObj = nullptr;
    const juce::DynamicObject* deObj = nullptr;

    return getOptionalChildObject (parentObj, "gate", "vocal.gate", gateObj, errorOut)
        && patchGateObject (gateObj, vocal.gate, clampedFields, errorOut)
        && getOptionalChildObject (parentObj, "eq", "vocal.eq", eqObj, errorOut)
        && patchEqObject (eqObj, vocal.eq, clampedFields, errorOut)
        && getOptionalChildObject (parentObj, "comp", "vocal.comp", compObj, errorOut)
        && patchCompObject (compObj, vocal.comp, clampedFields, errorOut)
        && getOptionalChildObject (parentObj, "deEsser", "vocal.deEsser", deObj, errorOut)
        && patchDeEsserObject (deObj, vocal.deEsser, clampedFields, errorOut);
}

bool patchReverbObject (const juce::DynamicObject* revObj,
                        ReverbParams& r,
                        juce::StringArray& clampedFields,
                        juce::String& errorOut)
{
    if (revObj == nullptr)
        return true;

    return readBoolField (revObj, "enabled", "reverb.enabled", r.enabled, errorOut)
        && readClampedFloat (revObj, "roomSize", "reverb.roomSize", 0.0f, 1.0f, r.roomSize, clampedFields, errorOut)
        && readClampedFloat (revObj, "damping", "reverb.damping", 0.0f, 1.0f, r.damping, clampedFields, errorOut)
        && readClampedFloat (revObj, "preDelayMs", "reverb.preDelayMs", 0.0f, 200.0f, r.preDelayMs, clampedFields, errorOut)
        && readClampedFloat (revObj, "wetLevel", "reverb.wetLevel", 0.0f, 1.0f, r.wetLevel, clampedFields, errorOut);
}

bool patchDelayObject (const juce::DynamicObject* dlyObj,
                       DelayParams& d,
                       juce::StringArray& clampedFields,
                       juce::String& errorOut)
{
    if (dlyObj == nullptr)
        return true;

    return readBoolField (dlyObj, "enabled", "delay.enabled", d.enabled, errorOut)
        && readClampedFloat (dlyObj, "timeMs", "delay.timeMs", 10.0f, 2000.0f, d.timeMs, clampedFields, errorOut)
        && readClampedFloat (dlyObj, "feedback", "delay.feedback", 0.0f, 0.90f, d.feedback, clampedFields, errorOut)
        && readClampedFloat (dlyObj, "lowPassHz", "delay.lowPassHz", 500.0f, 16000.0f, d.lowPassHz, clampedFields, errorOut)
        && readClampedFloat (dlyObj, "wetLevel", "delay.wetLevel", 0.0f, 1.0f, d.wetLevel, clampedFields, errorOut);
}

bool patchDuckerObject (const juce::DynamicObject* duckObj,
                        AutoDuckerParams& a,
                        juce::StringArray& clampedFields,
                        juce::String& errorOut)
{
    if (duckObj == nullptr)
        return true;

    return readBoolField (duckObj, "enabled", "ducker.enabled", a.enabled, errorOut)
        && readClampedFloat (duckObj, "thresholdDb", "ducker.thresholdDb", -60.0f, 0.0f, a.thresholdDb, clampedFields, errorOut)
        && readClampedFloat (duckObj, "depthDb", "ducker.depthDb", -40.0f, 0.0f, a.depthDb, clampedFields, errorOut)
        && readClampedFloat (duckObj, "releaseMs", "ducker.releaseMs", 20.0f, 3000.0f, a.releaseMs, clampedFields, errorOut);
}

// Derive accepted paths from the same schema the engine exports to AI clients.
bool validatePatchKeys (const juce::DynamicObject& patch, const juce::DynamicObject& schema,
                        const juce::String& prefix, bool& hasValue, juce::String& error)
{
    for (const auto& [key, value] : patch.getProperties())
    {
        if (prefix.isEmpty() && key == juce::Identifier ("summary"))
            continue;
        const auto path = prefix + key.toString();
        const auto* field = schema.getProperties().getVarPointer (key);
        if (field == nullptr && prefix.isEmpty())
        {
            // The parser also accepts top-level mixer fields and vocal modules.
            for (const auto* group : { "mixer", "vocal" })
                if (const auto* module = schema.getProperty (group).getDynamicObject())
                    if ((field = module->getProperties().getVarPointer (key)) != nullptr)
                        break;
        }
        if (field == nullptr)
        {
            error = "Unknown tuning field '" + path + "'.";
            return false;
        }
        if (const auto* nested = value.getDynamicObject())
        {
            if (const auto* expected = field->getDynamicObject())
                if (! validatePatchKeys (*nested, *expected, path + ".", hasValue, error))
                    return false;
        }
        else if (! value.isVoid() && ! value.isUndefined())
        {
            hasValue = true;
        }
    }
    return true;
}

} // namespace

// =============================================================================
// VocalPatchProtocol
// =============================================================================

EngineStateSnapshot VocalPatchProtocol::captureFromEngine (const VoxRackEngine& engine)
{
    EngineStateSnapshot snap {};
    snap.mixer  = engine.getMixerParams();
    snap.vocal  = engine.getVocalChainParams();
    snap.reverb = engine.getReverbParams();
    snap.delay  = engine.getDelayParams();
    snap.ducker = engine.getAutoDuckerParams();
    return snap;
}

void VocalPatchProtocol::applyToEngine (VoxRackEngine& engine, const EngineStateSnapshot& state)
{
    engine.setMixerParams (state.mixer);
    engine.setVocalChainParams (state.vocal);
    engine.setReverbParams (state.reverb);
    engine.setDelayParams (state.delay);
    engine.setAutoDuckerParams (state.ducker);
}

juce::var VocalPatchProtocol::snapshotToVar (const EngineStateSnapshot& state)
{
    auto* root = new juce::DynamicObject();
    root->setProperty ("mixer", mixerToVar (state.mixer));
    root->setProperty ("vocal", vocalToVar (state.vocal));
    root->setProperty ("reverb", reverbToVar (state.reverb));
    root->setProperty ("delay", delayToVar (state.delay));
    root->setProperty ("ducker", duckerToVar (state.ducker));
    return juce::var (root);
}

bool VocalPatchProtocol::extractJsonObjectFromText (const juce::String& rawText,
                                                    juce::var& outObj,
                                                    juce::String& errorOut)
{
    outObj = juce::var();
    errorOut.clear();

    const juce::String trimmed = rawText.trim();
    if (trimmed.isEmpty())
    {
        errorOut = "Input patch text is empty.";
        return false;
    }

    // 1. Direct JSON parse (handles pure JSON objects and immediately rejects top-level JSON arrays/primitives)
    {
        juce::var directParsed;
        const juce::Result directRes = juce::JSON::parse (trimmed, directParsed);
        if (directRes.wasOk())
        {
            if (isJsonObject (directParsed))
            {
                outObj = directParsed;
                return true;
            }
            errorOut = "JSON root must be an object ({...}), not an array or primitive.";
            return false;
        }
    }

    juce::String lastError;

    // 2. Scan Markdown fenced code blocks (prioritizing ```json blocks, then generic ``` blocks)
    juce::StringArray jsonTaggedBlocks;
    juce::StringArray otherFencedBlocks;

    int searchPos = 0;
    while (searchPos < trimmed.length())
    {
        const int openFence = trimmed.indexOf (searchPos, "```");
        if (openFence < 0)
            break;

        const int afterTicks = openFence + 3;
        const int closeFence = trimmed.indexOf (afterTicks, "```");
        if (closeFence < 0)
            break;

        const juce::String rawBlock = trimmed.substring (afterTicks, closeFence);
        const int firstNewline = rawBlock.indexOfChar ('\n');

        juce::String langTag;
        juce::String body;
        if (firstNewline >= 0)
        {
            const juce::String firstLine = rawBlock.substring (0, firstNewline).trim();
            if (firstLine.startsWithChar ('{') || firstLine.startsWithChar ('['))
            {
                body = rawBlock.trim();
            }
            else
            {
                langTag = firstLine.toLowerCase();
                body = rawBlock.substring (firstNewline + 1).trim();
            }
        }
        else
        {
            body = rawBlock.trim();
        }

        if (langTag == "json" || langTag == "jsonc")
            jsonTaggedBlocks.add (body);
        else
            otherFencedBlocks.add (body);

        searchPos = closeFence + 3;
    }

    auto tryParseFencedBlocks = [&] (const juce::StringArray& blocks) -> bool
    {
        for (const auto& block : blocks)
        {
            if (block.isEmpty())
                continue;

            juce::var parsed;
            const juce::Result res = juce::JSON::parse (block, parsed);
            if (res.wasOk())
            {
                if (isJsonObject (parsed))
                {
                    outObj = parsed;
                    return true;
                }
                lastError = "JSON inside Markdown code block must be an object ({...}).";
                continue;
            }

            if (tryExtractBalancedJsonObject (block, outObj, lastError))
                return true;

            if (lastError.isEmpty())
                lastError = res.getErrorMessage();
        }
        return false;
    };

    if (tryParseFencedBlocks (jsonTaggedBlocks) || tryParseFencedBlocks (otherFencedBlocks))
        return true;

    // 3. Fallback: scan outermost balanced { ... } in conversational text (ignoring braces inside quoted strings)
    if (tryExtractBalancedJsonObject (trimmed, outObj, lastError))
        return true;

    errorOut = lastError.isNotEmpty()
                   ? ("Failed to parse JSON patch object: " + lastError)
                   : "No valid JSON object ({...}) found in input text.";
    return false;
}

bool VocalPatchProtocol::applyPartialPatch (const EngineStateSnapshot& base,
                                            const juce::var& patchObj,
                                            EngineStateSnapshot& outNext,
                                            juce::String& outSummary,
                                            juce::StringArray& outClampedFields,
                                            juce::String& errorOut)
{
    outSummary.clear();
    outClampedFields.clear();
    errorOut.clear();

    const auto* root = patchObj.getDynamicObject();
    if (root == nullptr)
    {
        errorOut = "Patch root must be a JSON object.";
        return false;
    }

    bool hasValue = false;
    const auto schema = snapshotToVar (base);
    if (! validatePatchKeys (*root, *schema.getDynamicObject(), {}, hasValue, errorOut))
        return false;

    EngineStateSnapshot next = base;

    if (root->hasProperty ("summary"))
    {
        const auto& sumProp = root->getProperty ("summary");
        if (! sumProp.isVoid() && ! sumProp.isUndefined())
        {
            if (! sumProp.isString())
            {
                errorOut = "Expected string value for 'summary'.";
                return false;
            }
            outSummary = sumProp.toString().trim();
        }
    }

    // Support optional flat/shorthand top-level mixer or vocal module keys first, then canonical nested objects
    if (! patchMixerFields (root, next.mixer, outClampedFields, errorOut))
        return false;

    const juce::DynamicObject* mixerObj = nullptr;
    if (! getOptionalChildObject (root, "mixer", "mixer", mixerObj, errorOut))
        return false;
    if (! patchMixerFields (mixerObj, next.mixer, outClampedFields, errorOut))
        return false;

    if (! patchVocalSubsections (root, next.vocal, outClampedFields, errorOut))
        return false;

    const juce::DynamicObject* vocalObj = nullptr;
    if (! getOptionalChildObject (root, "vocal", "vocal", vocalObj, errorOut))
        return false;
    if (! patchVocalSubsections (vocalObj, next.vocal, outClampedFields, errorOut))
        return false;

    const juce::DynamicObject* reverbObj = nullptr;
    if (! getOptionalChildObject (root, "reverb", "reverb", reverbObj, errorOut))
        return false;
    if (! patchReverbObject (reverbObj, next.reverb, outClampedFields, errorOut))
        return false;

    const juce::DynamicObject* delayObj = nullptr;
    if (! getOptionalChildObject (root, "delay", "delay", delayObj, errorOut))
        return false;
    if (! patchDelayObject (delayObj, next.delay, outClampedFields, errorOut))
        return false;

    const juce::DynamicObject* duckerObj = nullptr;
    if (! getOptionalChildObject (root, "ducker", "ducker", duckerObj, errorOut))
        return false;
    if (! patchDuckerObject (duckerObj, next.ducker, outClampedFields, errorOut))
        return false;

    if (! hasValue)
    {
        errorOut = "The patch contains no tuning parameters.";
        return false;
    }
    outNext = next;
    return true;
}

juce::String VocalPatchProtocol::buildTuningPrompt (const VoiceAnalysisReport* report,
                                                    const EngineStateSnapshot& currentState,
                                                    const juce::String& userGoal)
{
    const juce::String effectiveGoal = userGoal.trim().isNotEmpty()
                                           ? userGoal.trim()
                                           : juce::String::fromUTF8 ("清晰自然、贴耳耐听的人声效果");

    const juce::String currentStateJson = juce::JSON::toString (snapshotToVar (currentState), false);

    juce::String reportSection;
    if (report != nullptr)
    {
        reportSection = juce::JSON::toString (VoiceAnalyzer::reportToVar (*report), false);
    }
    else
    {
        reportSection = juce::String::fromUTF8 ("{\"valid\": false, \"note\": \"尚未采集干声听诊样本，请基于用户调音目标与当前参数给出稳健建议\"}");
    }

    juce::String prompt;
    prompt << juce::String::fromUTF8 ("你是一位资深现场与录音棚人声调音工程师，正在为实时机架宿主 VoxRack 生成精准的人声调音补丁。\n\n");

    prompt << juce::String::fromUTF8 ("### 1. 用户调音目标\n")
           << effectiveGoal << "\n\n";

    prompt << juce::String::fromUTF8 ("### 2. 麦克风干声声学听诊数据 (VoiceAnalysisReport JSON)\n")
           << "```json\n"
           << reportSection << "\n"
           << "```\n"
           << juce::String::fromUTF8 ("（注：7 频段 *RelDb 为相对于有声宽带 RMS 的相对能量 dB：subRumble 20-80Hz、lowBody 80-180Hz、mud 180-400Hz、boxyNasal 400-1kHz、presence 1-4kHz、sibilance 5-9kHz、air 9-16kHz；detectedIssues 为本地 DSP 检测出的声学问题标签。）\n\n");

    prompt << juce::String::fromUTF8 ("### 3. 当前机架参数快照 (Current EngineStateSnapshot JSON)\n")
           << "```json\n"
           << currentStateJson << "\n"
           << "```\n\n";

    prompt << juce::String::fromUTF8 ("### 4. 输出要求与 JSON 调音补丁 Schema\n")
           << juce::String::fromUTF8 ("请只输出一个 ```json ... ``` 代码块（支持局部更新 Partial Patch，只需包含你要修改的模块与字段；若启用某个效果器请务必将其 \"enabled\" 设为 true，并用 \"summary\" 一句话中文总结你的调音思路）。\n")
           << juce::String::fromUTF8 ("安全参数范围约束：\n")
           << juce::String::fromUTF8 ("- mixer: micGainDb [-24, 24], micFaderDb/bgmFaderDb/fxFaderDb/monitorVolumeDb/streamVolumeDb/reverbSendDb/delaySendDb [-60, 6], streamLimiterEnabled (保持 true), streamLimiterCeilingDb [-12.0, -0.3]\n")
           << juce::String::fromUTF8 ("- vocal.gate: enabled, thresholdDb [-90, 0], attackMs [0.1, 100], releaseMs [5, 2000], holdMs [0, 1000], rangeDb [-90, 0]\n")
           << juce::String::fromUTF8 ("- vocal.eq: enabled, hpfHz [20, 300], lowShelf.freqHz [40, 400], mid1.freqHz [200, 2500], mid2.freqHz [1000, 8000], highShelf.freqHz [4000, 18000], 各段 gainDb [-15, 15], q [0.2, 10.0]\n")
           << juce::String::fromUTF8 ("- vocal.comp: enabled, thresholdDb [-60, 0], ratio [1.0, 20.0], attackMs [0.1, 200], releaseMs [5, 2000], makeupDb [0, 18]\n")
           << juce::String::fromUTF8 ("- vocal.deEsser: enabled, freqHz [3000, 12000], thresholdDb [-60, 0], maxReductionDb [0, 24]\n")
           << juce::String::fromUTF8 ("- reverb: enabled, roomSize [0, 1], damping [0, 1], preDelayMs [0, 200], wetLevel [0, 1]\n")
           << juce::String::fromUTF8 ("- delay: enabled, timeMs [10, 2000], feedback [0, 0.90], lowPassHz [500, 16000], wetLevel [0, 1]\n")
           << juce::String::fromUTF8 ("- ducker: enabled, thresholdDb [-60, 0], depthDb [-40, 0], releaseMs [20, 3000]\n\n")
           << juce::String::fromUTF8 ("要求输出 JSON Schema 示例：\n")
           << "```json\n"
           << "{\n"
           << juce::String::fromUTF8 ("  \"summary\": \"高通切掉低频轰鸣，衰减 260Hz 闷感，压缩平稳动态并开启去齿音\",\n")
           << "  \"mixer\": { \"reverbSendDb\": -12.0, \"streamLimiterEnabled\": true, \"streamLimiterCeilingDb\": -1.0 },\n"
           << "  \"vocal\": {\n"
           << "    \"gate\": { \"enabled\": true, \"thresholdDb\": -45.0 },\n"
           << "    \"eq\": {\n"
           << "      \"enabled\": true,\n"
           << "      \"hpfHz\": 100.0,\n"
           << "      \"lowShelf\": { \"freqHz\": 120.0, \"gainDb\": -1.0, \"q\": 0.707 },\n"
           << "      \"mid1\": { \"freqHz\": 280.0, \"gainDb\": -3.0, \"q\": 1.4 },\n"
           << "      \"mid2\": { \"freqHz\": 3200.0, \"gainDb\": 2.0, \"q\": 1.0 },\n"
           << "      \"highShelf\": { \"freqHz\": 10000.0, \"gainDb\": 1.5, \"q\": 0.707 }\n"
           << "    },\n"
           << "    \"comp\": { \"enabled\": true, \"thresholdDb\": -18.0, \"ratio\": 3.5, \"attackMs\": 10.0, \"releaseMs\": 100.0, \"makeupDb\": 2.5 },\n"
           << "    \"deEsser\": { \"enabled\": true, \"freqHz\": 6800.0, \"thresholdDb\": -24.0, \"maxReductionDb\": 8.0 }\n"
           << "  },\n"
           << "  \"reverb\": { \"enabled\": true, \"roomSize\": 0.45, \"damping\": 0.5, \"preDelayMs\": 20.0, \"wetLevel\": 0.30 },\n"
           << "  \"delay\": { \"enabled\": false },\n"
           << "  \"ducker\": { \"enabled\": false }\n"
           << "}\n"
           << "```\n";

    return prompt;
}

// =============================================================================
// AgentTuningSession
// =============================================================================

void AgentTuningSession::preserveManualChanges (const EngineStateSnapshot& live)
{
    // A control edited since the last preview now belongs to the user on both sides.
    auto preserve = [this] (auto value, auto& before, auto& after)
    {
        if (! std::equal_to<> {} (value, showingBefore_ ? before : after))
            before = after = value;
    };

    auto& a = beforeSnapshot_;
    auto& b = afterSnapshot_;
    preserve (live.mixer.micGainDb, a.mixer.micGainDb, b.mixer.micGainDb);
    preserve (live.mixer.micMonoToStereo, a.mixer.micMonoToStereo, b.mixer.micMonoToStereo);
    preserve (live.mixer.micFaderDb, a.mixer.micFaderDb, b.mixer.micFaderDb);
    preserve (live.mixer.micMute, a.mixer.micMute, b.mixer.micMute);
    preserve (live.mixer.micSolo, a.mixer.micSolo, b.mixer.micSolo);
    preserve (live.mixer.reverbSendDb, a.mixer.reverbSendDb, b.mixer.reverbSendDb);
    preserve (live.mixer.delaySendDb, a.mixer.delaySendDb, b.mixer.delaySendDb);
    preserve (live.mixer.bgmFaderDb, a.mixer.bgmFaderDb, b.mixer.bgmFaderDb);
    preserve (live.mixer.bgmMute, a.mixer.bgmMute, b.mixer.bgmMute);
    preserve (live.mixer.fxFaderDb, a.mixer.fxFaderDb, b.mixer.fxFaderDb);
    preserve (live.mixer.fxMute, a.mixer.fxMute, b.mixer.fxMute);
    // The agent controls the program chain. Never roll back live-only mixer edits.
    a.mixer.cue = b.mixer.cue = live.mixer.cue;
    a.mixer.padFaderDb = b.mixer.padFaderDb = live.mixer.padFaderDb;
    a.mixer.lowLatency = b.mixer.lowLatency = live.mixer.lowLatency;
    preserve (live.mixer.monitorVolumeDb, a.mixer.monitorVolumeDb, b.mixer.monitorVolumeDb);
    preserve (live.mixer.softwareMonitorEnabled, a.mixer.softwareMonitorEnabled, b.mixer.softwareMonitorEnabled);
    preserve (live.mixer.streamVolumeDb, a.mixer.streamVolumeDb, b.mixer.streamVolumeDb);
    preserve (live.mixer.streamLimiterEnabled, a.mixer.streamLimiterEnabled, b.mixer.streamLimiterEnabled);
    preserve (live.mixer.streamLimiterCeilingDb, a.mixer.streamLimiterCeilingDb, b.mixer.streamLimiterCeilingDb);
    a.vocal.dynamicEq = b.vocal.dynamicEq = live.vocal.dynamicEq;
    a.vocal.multi = b.vocal.multi = live.vocal.multi;
    a.vocal.order = b.vocal.order = live.vocal.order;
    a.vocal.tune = b.vocal.tune = live.vocal.tune;
    a.vocal.match = b.vocal.match = live.vocal.match;
    a.vocal.bypass = b.vocal.bypass = live.vocal.bypass;
    preserve (live.vocal.gate.enabled, a.vocal.gate.enabled, b.vocal.gate.enabled);
    preserve (live.vocal.gate.thresholdDb, a.vocal.gate.thresholdDb, b.vocal.gate.thresholdDb);
    preserve (live.vocal.gate.attackMs, a.vocal.gate.attackMs, b.vocal.gate.attackMs);
    preserve (live.vocal.gate.releaseMs, a.vocal.gate.releaseMs, b.vocal.gate.releaseMs);
    preserve (live.vocal.gate.holdMs, a.vocal.gate.holdMs, b.vocal.gate.holdMs);
    preserve (live.vocal.gate.rangeDb, a.vocal.gate.rangeDb, b.vocal.gate.rangeDb);
    preserve (live.vocal.eq.enabled, a.vocal.eq.enabled, b.vocal.eq.enabled);
    preserve (live.vocal.eq.hpfHz, a.vocal.eq.hpfHz, b.vocal.eq.hpfHz);
    preserve (live.vocal.comp.enabled, a.vocal.comp.enabled, b.vocal.comp.enabled);
    preserve (live.vocal.comp.thresholdDb, a.vocal.comp.thresholdDb, b.vocal.comp.thresholdDb);
    preserve (live.vocal.comp.ratio, a.vocal.comp.ratio, b.vocal.comp.ratio);
    preserve (live.vocal.comp.attackMs, a.vocal.comp.attackMs, b.vocal.comp.attackMs);
    preserve (live.vocal.comp.releaseMs, a.vocal.comp.releaseMs, b.vocal.comp.releaseMs);
    preserve (live.vocal.comp.makeupDb, a.vocal.comp.makeupDb, b.vocal.comp.makeupDb);
    preserve (live.vocal.deEsser.enabled, a.vocal.deEsser.enabled, b.vocal.deEsser.enabled);
    preserve (live.vocal.deEsser.freqHz, a.vocal.deEsser.freqHz, b.vocal.deEsser.freqHz);
    preserve (live.vocal.deEsser.thresholdDb, a.vocal.deEsser.thresholdDb, b.vocal.deEsser.thresholdDb);
    preserve (live.vocal.deEsser.maxReductionDb, a.vocal.deEsser.maxReductionDb, b.vocal.deEsser.maxReductionDb);
    preserve (live.reverb.enabled, a.reverb.enabled, b.reverb.enabled);
    preserve (live.reverb.roomSize, a.reverb.roomSize, b.reverb.roomSize);
    preserve (live.reverb.damping, a.reverb.damping, b.reverb.damping);
    preserve (live.reverb.preDelayMs, a.reverb.preDelayMs, b.reverb.preDelayMs);
    preserve (live.reverb.wetLevel, a.reverb.wetLevel, b.reverb.wetLevel);
    preserve (live.delay.enabled, a.delay.enabled, b.delay.enabled);
    preserve (live.delay.timeMs, a.delay.timeMs, b.delay.timeMs);
    preserve (live.delay.feedback, a.delay.feedback, b.delay.feedback);
    preserve (live.delay.lowPassHz, a.delay.lowPassHz, b.delay.lowPassHz);
    preserve (live.delay.wetLevel, a.delay.wetLevel, b.delay.wetLevel);
    preserve (live.ducker.enabled, a.ducker.enabled, b.ducker.enabled);
    preserve (live.ducker.thresholdDb, a.ducker.thresholdDb, b.ducker.thresholdDb);
    preserve (live.ducker.depthDb, a.ducker.depthDb, b.ducker.depthDb);
    preserve (live.ducker.releaseMs, a.ducker.releaseMs, b.ducker.releaseMs);
    for (auto band : { &VocalEqParams::lowShelf, &VocalEqParams::mid1,
                       &VocalEqParams::mid2, &VocalEqParams::highShelf })
    {
        const auto& current = live.vocal.eq.*band;
        auto& before = a.vocal.eq.*band;
        auto& after = b.vocal.eq.*band;
        preserve (current.freqHz, before.freqHz, after.freqHz);
        preserve (current.gainDb, before.gainDb, after.gainDb);
        preserve (current.q, before.q, after.q);
    }
}

bool AgentTuningSession::applyTextPatch (VoxRackEngine& engine,
                                         const juce::String& rawJsonOrMarkdown,
                                         PatchApplyOutcome& outcome)
{
    outcome = PatchApplyOutcome {};

    juce::var patchObj;
    juce::String parseError;
    if (! VocalPatchProtocol::extractJsonObjectFromText (rawJsonOrMarkdown, patchObj, parseError))
    {
        outcome.ok = false;
        outcome.error = parseError;
        return false;
    }

    const juce::ScopedLock lock (mutex_);

    const juce::ScopedLock params (engine.paramMutex_);
    const EngineStateSnapshot currentEngineSnap = VocalPatchProtocol::captureFromEngine (engine);
    if (hasHistory_)
        preserveManualChanges (currentEngineSnap);
    const EngineStateSnapshot& patchBase = (hasHistory_ && showingBefore_) ? afterSnapshot_ : currentEngineSnap;

    EngineStateSnapshot nextState {};
    juce::String summary;
    juce::StringArray clampedFields;
    juce::String applyError;

    if (! VocalPatchProtocol::applyPartialPatch (patchBase, patchObj, nextState, summary, clampedFields, applyError))
    {
        outcome.ok = false;
        outcome.error = applyError;
        return false;
    }

    if (juce::JSONUtils::deepEqual (VocalPatchProtocol::snapshotToVar (patchBase),
                                    VocalPatchProtocol::snapshotToVar (nextState)))
    {
        outcome.error = "The patch does not change any tuning parameters.";
        return false;
    }

    if (! hasHistory_)
    {
        beforeSnapshot_ = currentEngineSnap;
        hasHistory_ = true;
    }

    afterSnapshot_ = nextState;
    showingBefore_ = false;
    lastSummary_ = summary;

    VocalPatchProtocol::applyToEngine (engine, nextState);

    outcome.ok = true;
    outcome.summary = summary;
    outcome.clampedFields = clampedFields;
    outcome.appliedState = nextState;
    return true;
}

bool AgentTuningSession::hasHistory() const noexcept
{
    const juce::ScopedLock lock (mutex_);
    return hasHistory_;
}

bool AgentTuningSession::isShowingBefore() const noexcept
{
    const juce::ScopedLock lock (mutex_);
    return hasHistory_ && showingBefore_;
}

juce::String AgentTuningSession::getLastSummary() const
{
    const juce::ScopedLock lock (mutex_);
    return lastSummary_;
}

bool AgentTuningSession::toggleAb (VoxRackEngine& engine)
{
    const juce::ScopedLock lock (mutex_);
    if (! hasHistory_)
        return false;

    const juce::ScopedLock params (engine.paramMutex_);
    preserveManualChanges (VocalPatchProtocol::captureFromEngine (engine));
    showingBefore_ = ! showingBefore_;
    VocalPatchProtocol::applyToEngine (engine, showingBefore_ ? beforeSnapshot_ : afterSnapshot_);
    return true;
}

bool AgentTuningSession::undoToBefore (VoxRackEngine& engine)
{
    const juce::ScopedLock lock (mutex_);
    if (! hasHistory_)
        return false;

    const juce::ScopedLock params (engine.paramMutex_);
    preserveManualChanges (VocalPatchProtocol::captureFromEngine (engine));
    VocalPatchProtocol::applyToEngine (engine, beforeSnapshot_);
    hasHistory_ = false;
    showingBefore_ = false;
    lastSummary_.clear();
    return true;
}

} // namespace voxrack
