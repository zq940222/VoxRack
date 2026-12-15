#include <juce_core/juce_core.h>

#include "agent/VocalPatchProtocol.h"
#include "audio/VoxRackEngine.h"
#include "dsp/VoiceAnalyzer.h"

#include <cmath>
#include <limits>

namespace {

class VocalPatchProtocolTest final : public juce::UnitTest
{
public:
    VocalPatchProtocolTest()
        : juce::UnitTest ("VocalPatchProtocolTest", "Agent")
    {
    }

    void runTest() override
    {
        testUnknownPatch();
        testManualOverrides();
        testExtractJsonFromDoubaoMarkdownAndProse();
        testExtractJsonRejectsNonObjectAndMalformedInputs();
        testSafetyClampingRecordsClampedFieldsAndPreservesUntouchedState();
        testInvalidPatchDoesNotMutateEngine();
        testAgentTuningSessionSequentialPatchesAbToggleAndUndo();
        testSnapshotSerializationAndBuildTuningPrompt();
    }

private:
    void testUnknownPatch()
    {
        beginTest ("Unknown, empty and metadata-only AI patches fail without creating history");
        voxrack::VoxRackEngine engine;
        voxrack::AgentTuningSession session;
        voxrack::PatchApplyOutcome result;
        for (const auto* patch : { "{}", R"({"summary":"ok"})", R"({"eq":{}})",
                                  R"({"eq":{"hpfHz":null}})", R"({"micGainDb":0})",
                                  R"({"vocal":{"eq":{"hpfHzz":143}}})",
                                  R"({"micMute":true,"eq":{"mid1":{"gaindB":2}}})" })
        {
            expect (! session.applyTextPatch (engine, patch, result));
            expect (result.error.isNotEmpty());
            expect (! session.hasHistory());
            expect (! engine.getMixerParams().micMute);
        }
        expect (result.error.contains ("gaindB"));
    }

    void testManualOverrides()
    {
        beginTest ("A/B, patching from Before and undo preserve manual mixer and EQ changes");
        voxrack::VoxRackEngine engine;
        voxrack::AgentTuningSession session;
        voxrack::PatchApplyOutcome result;
        expect (session.applyTextPatch (engine, R"({"eq":{"hpfHz":120}})", result));
        auto mixer = engine.getMixerParams();
        mixer.micMute = true;
        mixer.softwareMonitorEnabled = false;
        engine.setMixerParams (mixer);
        auto vocal = engine.getVocalChainParams();
        vocal.eq.mid1.gainDb = 3.0f;
        engine.setVocalChainParams (vocal);
        const auto check = [&]
        {
            expect (engine.getMixerParams().micMute);
            expect (! engine.getMixerParams().softwareMonitorEnabled);
            expectEquals (engine.getVocalChainParams().eq.mid1.gainDb, 3.0f);
        };
        expect (session.toggleAb (engine));
        check();
        expect (session.applyTextPatch (engine, R"({"comp":{"enabled":true}})", result));
        check();
        expectEquals (engine.getVocalChainParams().eq.hpfHz, 120.0f);
        expect (session.undoToBefore (engine));
        check();
        expectEquals (engine.getVocalChainParams().eq.hpfHz, 80.0f);
    }

    void testExtractJsonFromDoubaoMarkdownAndProse()
    {
        beginTest ("extractJsonObjectFromText parses Doubao Chinese Markdown, generic code fences, and balanced braces with string escapes");

        // 1. Exact Doubao-style Chinese Markdown response from Task 2 brief
        const juce::String doubaoReply =
            juce::String::fromUTF8 ("根据你的试音数据，建议切掉低频闷感：\n")
            + "```json\n"
            + juce::String::fromUTF8 ("{\"summary\":\"切低频提亮\",\"vocal\":{\"eq\":{\"hpfHz\":115,\"highShelf\":{\"gainDb\":3.5}}}}\n")
            + "```\n"
            + juce::String::fromUTF8 ("你可以试试看！");

        juce::var extracted;
        juce::String err;
        expect (voxrack::VocalPatchProtocol::extractJsonObjectFromText (doubaoReply, extracted, err),
                "Doubao markdown reply should parse cleanly: " + err);
        expect (err.isEmpty());
        expect (extracted.isObject());

        const auto* root = extracted.getDynamicObject();
        expect (root != nullptr);
        if (root != nullptr)
        {
            expectEquals (root->getProperty ("summary").toString(),
                          juce::String::fromUTF8 ("切低频提亮"));
            const auto* vocalObj = root->getProperty ("vocal").getDynamicObject();
            expect (vocalObj != nullptr);
            if (vocalObj != nullptr)
            {
                const auto* eqObj = vocalObj->getProperty ("eq").getDynamicObject();
                expect (eqObj != nullptr);
                if (eqObj != nullptr)
                {
                    expectWithinAbsoluteError (static_cast<double> (eqObj->getProperty ("hpfHz")), 115.0, 1.0e-5);
                    const auto* hsObj = eqObj->getProperty ("highShelf").getDynamicObject();
                    expect (hsObj != nullptr);
                    if (hsObj != nullptr)
                        expectWithinAbsoluteError (static_cast<double> (hsObj->getProperty ("gainDb")), 3.5, 1.0e-5);
                }
            }
        }

        // 2. Generic ``` fence without language tag
        const juce::String genericFence =
            juce::String::fromUTF8 ("调音建议如下：\n```\n{\"summary\":\"压缩稳动态\",\"vocal\":{\"comp\":{\"enabled\":true,\"ratio\":4.0}}}\n```\n完成。");
        juce::var genericObj;
        juce::String genericErr;
        expect (voxrack::VocalPatchProtocol::extractJsonObjectFromText (genericFence, genericObj, genericErr));
        expect (genericErr.isEmpty());
        expect (genericObj.isObject());

        // 3. Unfenced prose with braces and escaped quotes inside JSON string values
        const juce::String proseWithInnerBraces =
            juce::String::fromUTF8 ("我为你生成了补丁：{\"summary\":\"修复 {闷感} 与 \\\"齿音\\\" {ok}\",\"reverb\":{\"enabled\":true,\"wetLevel\":0.32}} 粘贴即可生效！");
        juce::var proseObj;
        juce::String proseErr;
        expect (voxrack::VocalPatchProtocol::extractJsonObjectFromText (proseWithInnerBraces, proseObj, proseErr),
                "Balanced brace scanner must ignore braces inside quoted strings: " + proseErr);
        expect (proseErr.isEmpty());
        expect (proseObj.isObject());
        if (const auto* pRoot = proseObj.getDynamicObject())
        {
            expectEquals (pRoot->getProperty ("summary").toString(),
                          juce::String::fromUTF8 ("修复 {闷感} 与 \"齿音\" {ok}"));
        }
    }

    void testExtractJsonRejectsNonObjectAndMalformedInputs()
    {
        beginTest ("extractJsonObjectFromText rejects arrays, primitives, empty strings, and malformed JSON with clear errorOut");

        const juce::StringArray badInputs {
            "",
            "   \n\t  ",
            "[1, 2, 3]",
            "[{\"vocal\": {\"eq\": {\"hpfHz\": 100}}}]",
            "\"just a string\"",
            "42",
            "true",
            "```json\n[1, 2, 3]\n```",
            "{\"vocal\": {\"eq\": {\"hpfHz\": 115}",
            juce::String::fromUTF8 ("这是一段没有任何参数的普通聊天回复。")
        };

        for (const auto& bad : badInputs)
        {
            juce::var outObj;
            juce::String err;
            expect (! voxrack::VocalPatchProtocol::extractJsonObjectFromText (bad, outObj, err),
                    "Should reject invalid input: " + bad);
            expect (err.isNotEmpty(), "errorOut must be populated for invalid input: " + bad);
        }
    }

    void testSafetyClampingRecordsClampedFieldsAndPreservesUntouchedState()
    {
        beginTest ("applyPartialPatch clamps hallucinated out-of-bounds values, syncs EQ freqHz to UI knob ranges, and records clampedFields");

        voxrack::EngineStateSnapshot base {};
        base.mixer.micGainDb = 3.0f;
        base.mixer.bgmFaderDb = -6.0f;
        base.mixer.streamLimiterEnabled = true;
        base.vocal.gate.enabled = true;
        base.vocal.gate.thresholdDb = -42.0f;

        // Exact hallucinated values from Task 2 brief + comprehensive subsystem clamping check
        const juce::String hallucinatedJson = R"({
            "summary": "Aggressive hallucinated patch",
            "mixer": {
                "micFaderDb": 48.0,
                "streamVolumeDb": 30.0,
                "streamLimiterCeilingDb": 6.0,
                "micGainDb": -60.0,
                "monitorVolumeDb": 18.0,
                "reverbSendDb": -120.0,
                "delaySendDb": 12.0
            },
            "vocal": {
                "gate": {
                    "thresholdDb": -150.0,
                    "attackMs": 0.001,
                    "releaseMs": 9999.0,
                    "holdMs": -20.0,
                    "rangeDb": 12.0
                },
                "eq": {
                    "enabled": true,
                    "hpfHz": 650.0,
                    "lowShelf": { "freqHz": 10.0, "gainDb": 25.0, "q": 20.0 },
                    "mid1": { "freqHz": 5000.0, "gainDb": -45.0, "q": 0.01 },
                    "mid2": { "freqHz": 300.0, "gainDb": 4.0, "q": 1.2 },
                    "highShelf": { "freqHz": 24000.0, "gainDb": -3.0, "q": 0.707 }
                },
                "comp": {
                    "enabled": true,
                    "thresholdDb": 10.0,
                    "ratio": 0.2,
                    "attackMs": 500.0,
                    "releaseMs": 1.0,
                    "makeupDb": 36.0
                },
                "deEsser": {
                    "enabled": true,
                    "freqHz": 1500.0,
                    "thresholdDb": 5.0,
                    "maxReductionDb": 60.0
                }
            },
            "reverb": {
                "enabled": true,
                "roomSize": 2.5,
                "damping": -0.4,
                "preDelayMs": 500.0,
                "wetLevel": 1.8
            },
            "delay": {
                "enabled": true,
                "timeMs": 5000.0,
                "feedback": 0.99,
                "lowPassHz": 100.0,
                "wetLevel": -0.5
            },
            "ducker": {
                "enabled": true,
                "thresholdDb": 4.0,
                "depthDb": -80.0,
                "releaseMs": 5.0
            }
        })";

        juce::var patchObj;
        juce::String parseErr;
        expect (voxrack::VocalPatchProtocol::extractJsonObjectFromText (hallucinatedJson, patchObj, parseErr));

        voxrack::EngineStateSnapshot next {};
        juce::String summary;
        juce::StringArray clampedFields;
        juce::String applyErr;
        expect (voxrack::VocalPatchProtocol::applyPartialPatch (
                    base, patchObj, next, summary, clampedFields, applyErr),
                "applyPartialPatch should succeed with safety clamping: " + applyErr);
        expect (applyErr.isEmpty());
        expectEquals (summary, juce::String ("Aggressive hallucinated patch"));

        // Required brief values verbatim:
        expectWithinAbsoluteError (next.mixer.micFaderDb, 6.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.mixer.streamVolumeDb, 6.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.vocal.eq.mid1.gainDb, -15.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.vocal.eq.mid1.q, 0.2f, 1.0e-5f);
        expectWithinAbsoluteError (next.mixer.streamLimiterCeilingDb, -0.3f, 1.0e-5f);
        expect (next.mixer.streamLimiterEnabled);

        // Untouched fields from base remain preserved
        expectWithinAbsoluteError (next.mixer.bgmFaderDb, -6.0f, 1.0e-5f);
        expect (next.vocal.gate.enabled);

        // Additional safety bounds & UI inspector EQ band freqHz sync
        expectWithinAbsoluteError (next.mixer.micGainDb, -24.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.mixer.monitorVolumeDb, 6.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.mixer.reverbSendDb, -60.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.mixer.delaySendDb, 6.0f, 1.0e-5f);

        expectWithinAbsoluteError (next.vocal.gate.thresholdDb, -90.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.vocal.gate.attackMs, 0.1f, 1.0e-5f);
        expectWithinAbsoluteError (next.vocal.gate.releaseMs, 2000.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.vocal.gate.holdMs, 0.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.vocal.gate.rangeDb, 0.0f, 1.0e-5f);

        expectWithinAbsoluteError (next.vocal.eq.hpfHz, 300.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.vocal.eq.lowShelf.freqHz, 40.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.vocal.eq.lowShelf.gainDb, 15.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.vocal.eq.lowShelf.q, 10.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.vocal.eq.mid1.freqHz, 2500.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.vocal.eq.mid2.freqHz, 1000.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.vocal.eq.mid2.gainDb, 4.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.vocal.eq.mid2.q, 1.2f, 1.0e-5f);
        expectWithinAbsoluteError (next.vocal.eq.highShelf.freqHz, 18000.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.vocal.eq.highShelf.gainDb, -3.0f, 1.0e-5f);

        expectWithinAbsoluteError (next.vocal.comp.thresholdDb, 0.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.vocal.comp.ratio, 1.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.vocal.comp.attackMs, 200.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.vocal.comp.releaseMs, 5.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.vocal.comp.makeupDb, 18.0f, 1.0e-5f);

        expectWithinAbsoluteError (next.vocal.deEsser.freqHz, 3000.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.vocal.deEsser.thresholdDb, 0.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.vocal.deEsser.maxReductionDb, 24.0f, 1.0e-5f);

        expectWithinAbsoluteError (next.reverb.roomSize, 1.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.reverb.damping, 0.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.reverb.preDelayMs, 200.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.reverb.wetLevel, 1.0f, 1.0e-5f);

        expectWithinAbsoluteError (next.delay.timeMs, 2000.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.delay.feedback, 0.90f, 1.0e-5f);
        expectWithinAbsoluteError (next.delay.lowPassHz, 500.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.delay.wetLevel, 0.0f, 1.0e-5f);

        expectWithinAbsoluteError (next.ducker.thresholdDb, 0.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.ducker.depthDb, -40.0f, 1.0e-5f);
        expectWithinAbsoluteError (next.ducker.releaseMs, 20.0f, 1.0e-5f);

        // Verify clampedFields recorded the clamped parameters and excluded in-range parameters
        expect (clampedFields.contains ("mixer.micFaderDb"));
        expect (clampedFields.contains ("mixer.streamVolumeDb"));
        expect (clampedFields.contains ("mixer.streamLimiterCeilingDb"));
        expect (clampedFields.contains ("vocal.eq.mid1.gainDb"));
        expect (clampedFields.contains ("vocal.eq.mid1.q"));
        expect (! clampedFields.contains ("vocal.eq.mid2.gainDb"));
        expect (! clampedFields.contains ("vocal.eq.mid2.q"));
        expect (! clampedFields.contains ("vocal.eq.highShelf.gainDb"));
    }

    void testInvalidPatchDoesNotMutateEngine()
    {
        beginTest ("AgentTuningSession returns ok = false on invalid JSON or bad field types without mutating engine");

        voxrack::VoxRackEngine engine;
        auto initialMixer = engine.getMixerParams();
        initialMixer.micGainDb = 4.5f;
        initialMixer.micFaderDb = -3.0f;
        engine.setMixerParams (initialMixer);

        auto initialVocal = engine.getVocalChainParams();
        initialVocal.eq.enabled = true;
        initialVocal.eq.hpfHz = 95.0f;
        engine.setVocalChainParams (initialVocal);

        voxrack::AgentTuningSession session;

        // 1. Malformed JSON
        voxrack::PatchApplyOutcome badJsonOutcome;
        expect (! session.applyTextPatch (engine, "{\"mixer\": {\"micFaderDb\": ", badJsonOutcome));
        expect (! badJsonOutcome.ok);
        expect (badJsonOutcome.error.isNotEmpty());
        expect (! session.hasHistory());
        expectWithinAbsoluteError (engine.getMixerParams().micGainDb, 4.5f, 1.0e-5f);
        expectWithinAbsoluteError (engine.getMixerParams().micFaderDb, -3.0f, 1.0e-5f);
        expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 95.0f, 1.0e-5f);

        // 2. Non-numeric type for numeric parameter
        voxrack::PatchApplyOutcome badTypeOutcome;
        expect (! session.applyTextPatch (engine, "{\"mixer\": {\"micFaderDb\": \"not_a_number\"}}", badTypeOutcome));
        expect (! badTypeOutcome.ok);
        expect (badTypeOutcome.error.isNotEmpty());
        expect (! session.hasHistory());
        expectWithinAbsoluteError (engine.getMixerParams().micFaderDb, -3.0f, 1.0e-5f);
    }

    void testAgentTuningSessionSequentialPatchesAbToggleAndUndo()
    {
        beginTest ("AgentTuningSession preserves original pre-AI snapshot across sequential patches, toggles A/B, and undoes cleanly");

        voxrack::VoxRackEngine engine;

        // Establish distinct pre-AI baseline
        auto preMixer = engine.getMixerParams();
        preMixer.micGainDb = 2.5f;
        preMixer.reverbSendDb = -60.0f;
        engine.setMixerParams (preMixer);

        auto preVocal = engine.getVocalChainParams();
        preVocal.eq.enabled = false;
        preVocal.eq.hpfHz = 75.0f;
        preVocal.comp.enabled = false;
        preVocal.comp.ratio = 2.5f;
        engine.setVocalChainParams (preVocal);

        auto preRev = engine.getReverbParams();
        preRev.enabled = false;
        preRev.wetLevel = 0.20f;
        engine.setReverbParams (preRev);

        voxrack::AgentTuningSession session;
        expect (! session.hasHistory());
        expect (! session.isShowingBefore());
        expect (! session.toggleAb (engine));
        expect (! session.undoToBefore (engine));

        // Patch 1: EQ tuning
        voxrack::PatchApplyOutcome out1;
        const juce::String patch1 =
            juce::String::fromUTF8 ("```json\n{\"summary\":\"第一轮：切低频提亮\",\"vocal\":{\"eq\":{\"enabled\":true,\"hpfHz\":120.0}}}\n```");
        expect (session.applyTextPatch (engine, patch1, out1));
        expect (out1.ok);
        expect (session.hasHistory());
        expect (! session.isShowingBefore());
        expectEquals (session.getLastSummary(), juce::String::fromUTF8 ("第一轮：切低频提亮"));
        expect (engine.getVocalChainParams().eq.enabled);
        expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 120.0f, 1.0e-5f);
        expect (! engine.getVocalChainParams().comp.enabled);

        // Patch 2: Compressor + Reverb tuning (must preserve original pre-AI beforeSnapshot!)
        voxrack::PatchApplyOutcome out2;
        const juce::String patch2 =
            juce::String::fromUTF8 ("{\"summary\":\"第二轮：加压缩与混响\",\"mixer\":{\"reverbSendDb\":-10.0},\"vocal\":{\"comp\":{\"enabled\":true,\"ratio\":4.0}},\"reverb\":{\"enabled\":true,\"wetLevel\":0.42}}");
        expect (session.applyTextPatch (engine, patch2, out2));
        expect (out2.ok);
        expect (session.hasHistory());
        expect (! session.isShowingBefore());
        expectEquals (session.getLastSummary(), juce::String::fromUTF8 ("第二轮：加压缩与混响"));

        // Both Patch 1 and Patch 2 changes are live in After state
        expect (engine.getVocalChainParams().eq.enabled);
        expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 120.0f, 1.0e-5f);
        expect (engine.getVocalChainParams().comp.enabled);
        expectWithinAbsoluteError (engine.getVocalChainParams().comp.ratio, 4.0f, 1.0e-5f);
        expect (engine.getReverbParams().enabled);
        expectWithinAbsoluteError (engine.getReverbParams().wetLevel, 0.42f, 1.0e-5f);
        expectWithinAbsoluteError (engine.getMixerParams().reverbSendDb, -10.0f, 1.0e-5f);

        // Toggle A/B -> Before (must match original pre-AI baseline, NOT Patch 1)
        expect (session.toggleAb (engine));
        expect (session.isShowingBefore());
        expect (! engine.getVocalChainParams().eq.enabled);
        expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 75.0f, 1.0e-5f);
        expect (! engine.getVocalChainParams().comp.enabled);
        expectWithinAbsoluteError (engine.getVocalChainParams().comp.ratio, 2.5f, 1.0e-5f);
        expect (! engine.getReverbParams().enabled);
        expectWithinAbsoluteError (engine.getReverbParams().wetLevel, 0.20f, 1.0e-5f);
        expectWithinAbsoluteError (engine.getMixerParams().reverbSendDb, -60.0f, 1.0e-5f);

        // Toggle A/B -> After (must restore latest Patch 1 + Patch 2 state)
        expect (session.toggleAb (engine));
        expect (! session.isShowingBefore());
        expect (engine.getVocalChainParams().eq.enabled);
        expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 120.0f, 1.0e-5f);
        expect (engine.getVocalChainParams().comp.enabled);
        expectWithinAbsoluteError (engine.getVocalChainParams().comp.ratio, 4.0f, 1.0e-5f);
        expect (engine.getReverbParams().enabled);
        expectWithinAbsoluteError (engine.getReverbParams().wetLevel, 0.42f, 1.0e-5f);

        // Toggle back to Before and apply Patch 3 while previewing Before:
        // must layer onto afterSnapshot_ without losing Patch 1/2 or overwriting pre-AI beforeSnapshot_
        expect (session.toggleAb (engine));
        expect (session.isShowingBefore());
        voxrack::PatchApplyOutcome out3;
        expect (session.applyTextPatch (engine, "{\"vocal\":{\"deEsser\":{\"enabled\":true,\"freqHz\":6800.0}}}", out3));
        expect (out3.ok);
        expect (! session.isShowingBefore());
        expect (engine.getVocalChainParams().eq.enabled);
        expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 120.0f, 1.0e-5f);
        expect (engine.getVocalChainParams().comp.enabled);
        expect (engine.getVocalChainParams().deEsser.enabled);
        expectWithinAbsoluteError (engine.getVocalChainParams().deEsser.freqHz, 6800.0f, 1.0e-5f);

        // Undo to Before -> restores exact pre-AI baseline and clears hasHistory()
        expect (session.undoToBefore (engine));
        expect (! session.hasHistory());
        expect (! session.isShowingBefore());
        expect (session.getLastSummary().isEmpty());
        expectWithinAbsoluteError (engine.getMixerParams().micGainDb, 2.5f, 1.0e-5f);
        expectWithinAbsoluteError (engine.getMixerParams().reverbSendDb, -60.0f, 1.0e-5f);
        expect (! engine.getVocalChainParams().eq.enabled);
        expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 75.0f, 1.0e-5f);
        expect (! engine.getVocalChainParams().comp.enabled);
        expect (! engine.getReverbParams().enabled);
    }

    void testSnapshotSerializationAndBuildTuningPrompt()
    {
        beginTest ("buildTuningPrompt embeds user goal, acoustic metrics JSON, current parameters JSON, and required output schema");

        voxrack::VoiceAnalysisReport report {};
        report.valid = true;
        report.sampleRate = 48000.0;
        report.durationSeconds = 5.0;
        report.voicedRatio = 0.62f;
        report.noiseFloorDb = -52.0f;
        report.speechRmsDb = -19.5f;
        report.peakDb = -6.2f;
        report.crestFactorDb = 13.3f;
        report.mudRelDb = -3.8f;
        report.sibilanceRelDb = -9.4f;
        report.detectedIssues.add ("low_mud_buildup");
        report.detectedIssues.add ("harsh_sibilance");

        voxrack::EngineStateSnapshot currentState {};
        currentState.mixer.micGainDb = 1.5f;
        currentState.vocal.eq.hpfHz = 85.0f;

        const juce::var stateVar = voxrack::VocalPatchProtocol::snapshotToVar (currentState);
        expect (stateVar.isObject());
        const juce::String stateJson = juce::JSON::toString (stateVar);
        expect (! stateJson.containsIgnoreCase ("nan"));
        expect (! stateJson.containsIgnoreCase ("inf"));

        const juce::String goal = juce::String::fromUTF8 ("温暖磁性播客，减少低频闷感和齿音");
        const juce::String prompt = voxrack::VocalPatchProtocol::buildTuningPrompt (&report, currentState, goal);

        expect (prompt.contains (goal));
        expect (prompt.contains ("speechRmsDb"));
        expect (prompt.contains ("mudRelDb"));
        expect (prompt.contains ("low_mud_buildup"));
        expect (prompt.contains ("harsh_sibilance"));
        expect (prompt.contains ("micGainDb"));
        expect (prompt.contains ("streamLimiterCeilingDb"));
        expect (prompt.contains ("summary"));
        expect (prompt.contains ("mixer"));
        expect (prompt.contains ("vocal"));
        expect (prompt.contains ("deEsser"));
        expect (prompt.contains ("reverb"));
        expect (prompt.contains ("delay"));
        expect (prompt.contains ("ducker"));
        expect (prompt.contains ("```json"));

        // Null report & empty goal fallback must also succeed cleanly
        const juce::String fallbackPrompt = voxrack::VocalPatchProtocol::buildTuningPrompt (nullptr, currentState, {});
        expect (fallbackPrompt.isNotEmpty());
        expect (fallbackPrompt.contains ("mixer"));
        expect (fallbackPrompt.contains ("summary"));
    }
};

static VocalPatchProtocolTest vocalPatchProtocolTest;

} // namespace
