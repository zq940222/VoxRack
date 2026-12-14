#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include "agent/LocalControlClient.h"
#include "agent/LocalControlServer.h"
#include "agent/McpStdioServer.h"
#include "agent/SkillInstaller.h"
#include "agent/VocalPatchProtocol.h"
#include "audio/VoxRackEngine.h"
#include "cli/CliRunner.h"
#include "dsp/VoiceAnalyzer.h"
#include "state/SceneManager.h"

#include <cmath>
#include <cstdint>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace {

constexpr double kTwoPi = 6.28318530717958647692;

struct ScopedTempDir
{
    juce::File dir;

    explicit ScopedTempDir (const juce::String& prefix)
        : dir (juce::File::getSpecialLocation (juce::File::tempDirectory)
                   .getChildFile (prefix + "_" + juce::Uuid().toString()))
    {
        dir.createDirectory();
    }

    ~ScopedTempDir()
    {
        dir.deleteRecursively();
    }
};

struct ScopedWorkingDirectory
{
    juce::File originalDir;

    explicit ScopedWorkingDirectory (const juce::File& newDir)
        : originalDir (juce::File::getCurrentWorkingDirectory())
    {
        newDir.setAsCurrentWorkingDirectory();
    }

    ~ScopedWorkingDirectory()
    {
        originalDir.setAsCurrentWorkingDirectory();
    }
};

float nextDeterministicNoise (uint32_t& state) noexcept
{
    state = state * 1664525u + 1013904223u;
    const float unit = static_cast<float> ((state >> 8) & 0x00FFFFFFu) / static_cast<float> (0x00FFFFFFu);
    return unit * 2.0f - 1.0f;
}

bool writeTestVoiceWav (const juce::File& file, double sampleRate = 48000.0, double durationSeconds = 1.0)
{
    juce::WavAudioFormat wavFormat;
    std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());
    if (stream == nullptr)
        return false;

    const auto options = juce::AudioFormatWriterOptions{}
                             .withSampleRate (sampleRate)
                             .withNumChannels (2)
                             .withBitsPerSample (24);
    auto writer = wavFormat.createWriterFor (stream, options);
    if (writer == nullptr)
        return false;

    const int numSamples = static_cast<int> (std::llround (sampleRate * durationSeconds));
    juce::AudioBuffer<float> stereo (2, numSamples);

    const float noiseAmp = juce::Decibels::decibelsToGain (-52.0f) * std::sqrt (3.0f);
    const float bodyAmp = juce::Decibels::decibelsToGain (-25.0f) * std::sqrt (2.0f);
    const float mudAmp = juce::Decibels::decibelsToGain (-18.0f) * std::sqrt (2.0f);
    const float presAmp = juce::Decibels::decibelsToGain (-26.0f) * std::sqrt (2.0f);
    const float sibAmp = juce::Decibels::decibelsToGain (-20.0f) * std::sqrt (2.0f);

    uint32_t rng = 0x24681357u;
    for (int i = 0; i < numSamples; ++i)
    {
        const double t = static_cast<double> (i) / sampleRate;
        const double cyclePos = std::fmod (t, 0.40);
        const bool voiced = (cyclePos >= 0.04 && cyclePos < 0.30);

        float sample = noiseAmp * nextDeterministicNoise (rng);
        if (voiced)
        {
            sample += bodyAmp * static_cast<float> (std::sin (kTwoPi * 140.0 * t));
            sample += mudAmp * static_cast<float> (std::sin (kTwoPi * 260.0 * t));
            sample += presAmp * static_cast<float> (std::sin (kTwoPi * 1900.0 * t));
            sample += sibAmp * static_cast<float> (std::sin (kTwoPi * 7000.0 * t));
        }

        const float clamped = juce::jlimit (-0.98f, 0.98f, sample);
        stereo.setSample (0, i, clamped);
        stereo.setSample (1, i, clamped);
    }

    return writer->writeFromAudioSampleBuffer (stereo, 0, numSamples);
}

class CliAndMcpTest final : public juce::UnitTest
{
public:
    CliAndMcpTest()
        : juce::UnitTest ("CliAndMcpTest", "Agent")
    {
    }

    void runTest() override
    {
        testCliLiveServerCommands();
        testCliOfflineAnalyzeFile();
        testSkillInstallerMarkdownAndMcpConfig();
        testMcpStdioServerProtocolAndTools();
        testMcpAnalyzeVoiceResolvesRelativeFilePath();
    }

private:
    void testCliLiveServerCommands()
    {
        beginTest ("runCli works end-to-end against live LocalControlServer: status, set, get, stdin patch, ab, undo, scene, prompt");

        ScopedTempDir tempDir ("voxrack_cli_live");
        voxrack::VoxRackEngine engine;
        engine.prepareForTesting (48000.0, 512);

        {
            auto v = engine.getVocalChainParams();
            v.eq.enabled = false;
            v.eq.hpfHz = 80.0f;
            v.comp.enabled = false;
            v.comp.thresholdDb = -18.0f;
            engine.setVocalChainParams (v);

            auto r = engine.getReverbParams();
            r.enabled = false;
            r.wetLevel = 0.10f;
            engine.setReverbParams (r);
        }

        voxrack::SceneManager sceneManager;
        voxrack::AgentTuningSession tuningSession;
        voxrack::LocalControlServer server (engine, sceneManager, nullptr, tuningSession);
        server.setActiveSceneId ("factory-live-chat");
        expect (server.start (tempDir.dir, 0));

        const juce::File fakeSelfExe = tempDir.dir.getChildFile ("voxrack-cli");

        auto invokeCli = [&] (const juce::StringArray& args, const juce::String& stdinText,
                              juce::String& outStr, juce::String& errStr) -> int
        {
            std::istringstream in (stdinText.toStdString());
            std::ostringstream out;
            std::ostringstream err;
            const int code = voxrack::runCli (args, tempDir.dir, fakeSelfExe, in, out, err);
            const std::string rawOut = out.str();
            const std::string rawErr = err.str();
            outStr = juce::String::fromUTF8 (rawOut.data(), static_cast<int> (rawOut.size()));
            errStr = juce::String::fromUTF8 (rawErr.data(), static_cast<int> (rawErr.size()));
            return code;
        };

        // 1. status --json
        {
            juce::String out, err;
            const int rc = invokeCli ({ "status", "--json" }, {}, out, err);
            expectEquals (rc, 0);
            expect (err.isEmpty(), "status stderr should be empty: " + err);

            juce::var parsed;
            expect (juce::JSON::parse (out, parsed).wasOk(), "status --json must output valid JSON");
            if (const auto* obj = parsed.getDynamicObject())
            {
                expect (static_cast<bool> (obj->getProperty ("ok")));
                expect (static_cast<bool> (obj->getProperty ("running")));
                expectEquals (obj->getProperty ("activeSceneId").toString(), juce::String ("factory-live-chat"));
            }
        }

        // 2. set --hpf 125 --comp-thresh -19 --reverb-wet 0.25 + additional flags
        {
            juce::String out, err;
            const int rc = invokeCli ({
                "set",
                "--hpf", "125",
                "--comp-thresh", "-19",
                "--reverb-wet", "0.25",
                "--eq-enabled", "on",
                "--eq-mid1-freq", "280",
                "--eq-mid1-gain", "-3.5",
                "--eq-mid1-q", "1.4",
                "--mic-gain", "4.0",
                "--monitor", "off",
                "--ducker-enabled", "on",
                "--ducker-depth", "-14"
            }, {}, out, err);
            expectEquals (rc, 0);
            expect (err.isEmpty(), "set stderr should be empty: " + err);

            expect (engine.getVocalChainParams().eq.enabled);
            expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 125.0f, 1.0e-4f);
            expectWithinAbsoluteError (engine.getVocalChainParams().eq.mid1.freqHz, 280.0f, 1.0e-4f);
            expectWithinAbsoluteError (engine.getVocalChainParams().eq.mid1.gainDb, -3.5f, 1.0e-4f);
            expectWithinAbsoluteError (engine.getVocalChainParams().eq.mid1.q, 1.4f, 1.0e-4f);
            expectWithinAbsoluteError (engine.getVocalChainParams().comp.thresholdDb, -19.0f, 1.0e-4f);
            expectWithinAbsoluteError (engine.getReverbParams().wetLevel, 0.25f, 1.0e-4f);
            expectWithinAbsoluteError (engine.getMixerParams().micGainDb, 4.0f, 1.0e-4f);
            expect (! engine.getMixerParams().softwareMonitorEnabled);
            expect (engine.getAutoDuckerParams().enabled);
            expectWithinAbsoluteError (engine.getAutoDuckerParams().depthDb, -14.0f, 1.0e-4f);
        }

        // 3. get --json confirms hpfHz == 125
        {
            juce::String out, err;
            const int rc = invokeCli ({ "get", "--json" }, {}, out, err);
            expectEquals (rc, 0);
            expect (err.isEmpty());

            juce::var parsed;
            expect (juce::JSON::parse (out, parsed).wasOk());
            if (const auto* root = parsed.getDynamicObject())
            {
                const auto* vocalObj = root->getProperty ("vocal").getDynamicObject();
                expect (vocalObj != nullptr);
                if (vocalObj != nullptr)
                {
                    const auto* eqObj = vocalObj->getProperty ("eq").getDynamicObject();
                    expect (eqObj != nullptr);
                    if (eqObj != nullptr)
                        expectWithinAbsoluteError (static_cast<double> (eqObj->getProperty ("hpfHz")), 125.0, 1.0e-4);
                }
            }
        }

        // 4. patch via stdin with markdown-wrapped JSON
        {
            const juce::String markdownStdin =
                juce::String::fromUTF8 ("以下为建议参数：\n```json\n{\"summary\":\"提亮齿音控制\",\"vocal\":{\"eq\":{\"hpfHz\":138.0,\"highShelf\":{\"gainDb\":2.5}},\"deEsser\":{\"enabled\":true,\"freqHz\":6800.0,\"thresholdDb\":-24.0}}}\n```\n请试听！");

            juce::String out, err;
            const int rc = invokeCli ({ "patch" }, markdownStdin, out, err);
            expectEquals (rc, 0);
            expect (err.isEmpty(), "patch stderr should be empty: " + err);
            expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 138.0f, 1.0e-4f);
            expectWithinAbsoluteError (engine.getVocalChainParams().eq.highShelf.gainDb, 2.5f, 1.0e-4f);
            expect (engine.getVocalChainParams().deEsser.enabled);
        }

        // 5. ab (After -> Before -> After) & undo
        {
            juce::String out, err;
            expectEquals (invokeCli ({ "ab" }, {}, out, err), 0);
            expect (! engine.getVocalChainParams().eq.enabled);
            expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 80.0f, 1.0e-4f);

            expectEquals (invokeCli ({ "ab" }, {}, out, err), 0);
            expect (engine.getVocalChainParams().eq.enabled);
            expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 138.0f, 1.0e-4f);

            expectEquals (invokeCli ({ "undo" }, {}, out, err), 0);
            expect (! tuningSession.hasHistory());
            expect (! engine.getVocalChainParams().eq.enabled);
            expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 80.0f, 1.0e-4f);
        }

        // 6. scene save 测试男声 + scene list --json + scene apply
        {
            juce::String out, err;
            expectEquals (invokeCli ({ "set", "--hpf", "110", "--eq-enabled", "on" }, {}, out, err), 0);

            const juce::String sceneName = juce::String::fromUTF8 ("测试男声");
            expectEquals (invokeCli ({ "scene", "save", sceneName }, {}, out, err), 0);
            expect (err.isEmpty(), "scene save stderr should be empty: " + err);

            expectEquals (invokeCli ({ "scene", "list", "--json" }, {}, out, err), 0);
            juce::var listVar;
            expect (juce::JSON::parse (out, listVar).wasOk());
            bool foundSaved = false;
            if (const auto* obj = listVar.getDynamicObject())
            {
                if (const auto* arr = obj->getProperty ("scenes").getArray())
                {
                    for (const auto& item : *arr)
                    {
                        if (const auto* sObj = item.getDynamicObject())
                        {
                            if (sObj->getProperty ("name").toString() == sceneName)
                                foundSaved = true;
                        }
                    }
                }
            }
            expect (foundSaved, juce::String::fromUTF8 ("scene list --json must include saved Chinese scene '测试男声'"));

            expectEquals (invokeCli ({ "scene", "apply", "factory-dry-vocal" }, {}, out, err), 0);
            expect (! engine.getVocalChainParams().eq.enabled);

            expectEquals (invokeCli ({ "scene", "apply", sceneName }, {}, out, err), 0);
            expect (engine.getVocalChainParams().eq.enabled);
            expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 110.0f, 1.0e-4f);
        }

        // 7. prompt --goal "温暖播客" --no-capture
        {
            juce::String out, err;
            const juce::String goal = juce::String::fromUTF8 ("温暖播客");
            const int rc = invokeCli ({ "prompt", "--goal", goal, "--no-capture" }, {}, out, err);
            expectEquals (rc, 0);
            expect (err.isEmpty(), "prompt stderr should be empty: " + err);
            expect (juce::CharPointer_UTF8::isValidString (out.toRawUTF8(), std::numeric_limits<int>::max()));
            expect (out.contains (goal), "Prompt output must contain user goal");
            expect (out.contains ("```json"), "Prompt output must contain JSON schema block");
        }

        server.stop();
    }

    void testCliOfflineAnalyzeFile()
    {
        beginTest ("runCli analyze --file <temp.wav> --json succeeds offline without LocalControlServer");

        ScopedTempDir tempDir ("voxrack_cli_offline");
        const juce::File wavFile = tempDir.dir.getChildFile ("dry_voice.wav");
        expect (writeTestVoiceWav (wavFile, 48000.0, 1.0));

        const juce::File emptyStorageDir = tempDir.dir.getChildFile ("no_runtime_dir");
        emptyStorageDir.createDirectory();
        const juce::File fakeSelfExe = tempDir.dir.getChildFile ("voxrack-cli");

        std::istringstream in;
        std::ostringstream out;
        std::ostringstream err;
        const int rc = voxrack::runCli ({ "analyze", "--file", wavFile.getFullPathName(), "--json" },
                                       emptyStorageDir, fakeSelfExe, in, out, err);

        expectEquals (rc, 0);
        expect (err.str().empty());

        const std::string outRaw = out.str();
        const juce::String outJson = juce::String::fromUTF8 (outRaw.data(), static_cast<int> (outRaw.size()));
        juce::var parsed;
        expect (juce::JSON::parse (outJson, parsed).wasOk(), "Offline analyze --json must produce valid JSON");

        const auto report = voxrack::VoiceAnalyzer::reportFromVar (parsed);
        expect (report.valid);
        expectWithinAbsoluteError (report.sampleRate, 48000.0, 1.0);
        expect (report.voicedRatio > 0.4f);
        expect (report.detectedIssues.contains ("low_mud_buildup")
                || report.detectedIssues.contains ("harsh_sibilance"));

        // Missing file returns non-zero with error message
        std::istringstream in2;
        std::ostringstream out2;
        std::ostringstream err2;
        const int rcMissing = voxrack::runCli ({ "analyze", "--file", tempDir.dir.getChildFile ("missing.wav").getFullPathName(), "--json" },
                                              emptyStorageDir, fakeSelfExe, in2, out2, err2);
        expect (rcMissing != 0);
        expect (! err2.str().empty());
    }

    void testSkillInstallerMarkdownAndMcpConfig()
    {
        beginTest ("SkillInstaller writes valid voxrack-vocal-coach/SKILL.md with CLI path and valid MCP config JSON");

        ScopedTempDir tempDir ("voxrack_skill_test");
        const juce::File skillsRoot = tempDir.dir.getChildFile ("skills");
        const juce::File fakeCli = tempDir.dir.getChildFile ("bin").getChildFile ("voxrack-cli");

        juce::File outSkillFile;
        juce::String err;
        expect (voxrack::SkillInstaller::installSkillToDir (skillsRoot, fakeCli, outSkillFile, err),
                "installSkillToDir should succeed: " + err);
        expect (err.isEmpty());
        expectEquals (outSkillFile.getFullPathName(),
                      skillsRoot.getChildFile ("voxrack-vocal-coach").getChildFile ("SKILL.md").getFullPathName());
        expect (outSkillFile.existsAsFile());

        const juce::String md = outSkillFile.loadFileAsString();
        expect (md.startsWith ("---\n"), "SKILL.md must start with YAML frontmatter");
        expect (md.contains ("name: voxrack-vocal-coach"));
        expect (md.indexOf (4, "\n---\n") > 0, "SKILL.md must close YAML frontmatter");
        expect (md.contains (fakeCli.getFullPathName()), "SKILL.md must include exact CLI executable path");
        expect (md.contains ("mudRelDb"));
        expect (md.contains ("boxyNasalRelDb"));
        expect (md.contains ("sibilanceRelDb"));
        expect (md.contains ("noiseFloorDb"));
        expect (md.contains ("crestFactorDb"));

        const juce::String mcpConfigStr = voxrack::SkillInstaller::renderMcpConfigJson (fakeCli);
        juce::var parsed;
        expect (juce::JSON::parse (mcpConfigStr, parsed).wasOk(), "renderMcpConfigJson must return valid JSON");
        const auto* root = parsed.getDynamicObject();
        expect (root != nullptr);
        if (root != nullptr)
        {
            const auto* servers = root->getProperty ("mcpServers").getDynamicObject();
            expect (servers != nullptr);
            if (servers != nullptr)
            {
                const auto* voxrackEntry = servers->getProperty ("voxrack").getDynamicObject();
                expect (voxrackEntry != nullptr);
                if (voxrackEntry != nullptr)
                {
                    expectEquals (voxrackEntry->getProperty ("command").toString(), fakeCli.getFullPathName());
                    const auto* args = voxrackEntry->getProperty ("args").getArray();
                    expect (args != nullptr && args->size() == 1);
                    if (args != nullptr && args->size() == 1)
                        expectEquals ((*args)[0].toString(), juce::String ("mcp"));
                }
            }
        }
    }

    void testMcpStdioServerProtocolAndTools()
    {
        beginTest ("McpStdioServer handles initialize, silent notifications, tools/list, and single-line JSON tools/call");

        ScopedTempDir tempDir ("voxrack_mcp_test");
        voxrack::VoxRackEngine engine;
        engine.prepareForTesting (48000.0, 512);

        {
            auto v = engine.getVocalChainParams();
            v.eq.enabled = false;
            v.eq.hpfHz = 80.0f;
            engine.setVocalChainParams (v);
        }

        voxrack::SceneManager sceneManager;
        voxrack::AgentTuningSession tuningSession;
        voxrack::LocalControlServer controlServer (engine, sceneManager, nullptr, tuningSession);
        expect (controlServer.start (tempDir.dir, 0));

        voxrack::McpStdioServer mcp (tempDir.dir);

        // 1. initialize
        {
            juce::String respLine;
            const bool emit = mcp.handleJsonRpcLine (
                "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2024-11-05\",\"capabilities\":{},\"clientInfo\":{\"name\":\"test\",\"version\":\"1.0\"}}}",
                respLine);
            expect (emit);
            expect (! respLine.containsChar ('\n') && ! respLine.containsChar ('\r'),
                    "MCP response must be single-line JSON");

            juce::var parsed;
            expect (juce::JSON::parse (respLine, parsed).wasOk());
            const auto* obj = parsed.getDynamicObject();
            expect (obj != nullptr);
            if (obj != nullptr)
            {
                expectEquals (static_cast<int> (obj->getProperty ("id")), 1);
                const auto* res = obj->getProperty ("result").getDynamicObject();
                expect (res != nullptr);
                if (res != nullptr)
                {
                    expectEquals (res->getProperty ("protocolVersion").toString(), juce::String ("2024-11-05"));
                    const auto* caps = res->getProperty ("capabilities").getDynamicObject();
                    expect (caps != nullptr && caps->getProperty ("tools").isObject());
                }
            }
        }

        // 2. notifications/initialized emits ZERO bytes (Review Focus #4)
        {
            juce::String respLine = "sentinel";
            const bool emit = mcp.handleJsonRpcLine (
                "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}",
                respLine);
            expect (! emit, "notifications/initialized must return false and emit zero stdout bytes");
            expect (respLine.isEmpty());
        }

        // 3. tools/list exposes all 6 required tools
        {
            juce::String respLine;
            expect (mcp.handleJsonRpcLine (
                "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\",\"params\":{}}",
                respLine));
            expect (! respLine.containsChar ('\n') && ! respLine.containsChar ('\r'));

            juce::var parsed;
            expect (juce::JSON::parse (respLine, parsed).wasOk());
            juce::StringArray toolNames;
            if (const auto* obj = parsed.getDynamicObject())
            {
                if (const auto* res = obj->getProperty ("result").getDynamicObject())
                {
                    if (const auto* tools = res->getProperty ("tools").getArray())
                    {
                        for (const auto& t : *tools)
                        {
                            if (const auto* tObj = t.getDynamicObject())
                                toolNames.add (tObj->getProperty ("name").toString());
                        }
                    }
                }
            }

            const juce::StringArray expectedTools {
                "voxrack_status",
                "voxrack_analyze_voice",
                "voxrack_get_state",
                "voxrack_apply_patch",
                "voxrack_ab_or_undo",
                "voxrack_save_scene"
            };
            for (const auto& expectedName : expectedTools)
                expect (toolNames.contains (expectedName), "tools/list must contain " + expectedName);
        }

        // 4. tools/call voxrack_apply_patch updates engine and emits strict single-line JSON (even with \n in summary)
        {
            const juce::String req =
                "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"voxrack_apply_patch\",\"arguments\":{\"patch\":{\"summary\":\"Line1\\nLine2\",\"vocal\":{\"eq\":{\"enabled\":true,\"hpfHz\":135.0}}}}}}";
            juce::String respLine;
            expect (mcp.handleJsonRpcLine (req, respLine));
            expect (! respLine.containsChar ('\n') && ! respLine.containsChar ('\r'),
                    "tools/call response must not contain embedded unescaped newlines");

            juce::var parsed;
            expect (juce::JSON::parse (respLine, parsed).wasOk());
            expect (engine.getVocalChainParams().eq.enabled);
            expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 135.0f, 1.0e-4f);
        }

        // 5. runLoop streams only non-notification lines to stdout (one line per request with id)
        {
            const std::string inputLines =
                "{\"jsonrpc\":\"2.0\",\"id\":10,\"method\":\"tools/call\",\"params\":{\"name\":\"voxrack_status\",\"arguments\":{}}}\n"
                "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/cancelled\",\"params\":{\"requestId\":99}}\n"
                "{\"jsonrpc\":\"2.0\",\"id\":11,\"method\":\"tools/call\",\"params\":{\"name\":\"voxrack_get_state\",\"arguments\":{}}}\n"
                "{\"jsonrpc\":\"2.0\",\"id\":12,\"method\":\"tools/call\",\"params\":{\"name\":\"voxrack_ab_or_undo\",\"arguments\":{\"action\":\"ab\"}}}\n"
                "{\"jsonrpc\":\"2.0\",\"id\":13,\"method\":\"tools/call\",\"params\":{\"name\":\"voxrack_ab_or_undo\",\"arguments\":{\"action\":\"undo\"}}}\n"
                "{\"jsonrpc\":\"2.0\",\"id\":14,\"method\":\"tools/call\",\"params\":{\"name\":\"voxrack_save_scene\",\"arguments\":{\"name\":\"MCPTestScene\"}}}\n";

            std::istringstream in (inputLines);
            std::ostringstream out;
            std::ostringstream errLog;
            const int loopRc = mcp.runLoop (in, out, errLog);
            expectEquals (loopRc, 0);
            expect (errLog.str().empty());

            juce::StringArray outLines;
            outLines.addLines (juce::String::fromUTF8 (out.str().data(), static_cast<int> (out.str().size())));
            outLines.removeEmptyStrings();
            expectEquals (outLines.size(), 5);
            expect (! engine.getVocalChainParams().eq.enabled);
            expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 80.0f, 1.0e-4f);
        }

        // 6. Offline voxrack_analyze_voice with filePath works even after controlServer stops
        controlServer.stop();
        {
            const juce::File wavFile = tempDir.dir.getChildFile ("mcp_offline.wav");
            expect (writeTestVoiceWav (wavFile, 48000.0, 0.8));

            auto* argsObj = new juce::DynamicObject();
            argsObj->setProperty ("filePath", wavFile.getFullPathName());
            auto* paramsObj = new juce::DynamicObject();
            paramsObj->setProperty ("name", "voxrack_analyze_voice");
            paramsObj->setProperty ("arguments", juce::var (argsObj));
            auto* reqObj = new juce::DynamicObject();
            reqObj->setProperty ("jsonrpc", "2.0");
            reqObj->setProperty ("id", 20);
            reqObj->setProperty ("method", "tools/call");
            reqObj->setProperty ("params", juce::var (paramsObj));

            juce::String respLine;
            expect (mcp.handleJsonRpcLine (juce::JSON::toString (juce::var (reqObj), true), respLine));
            expect (! respLine.containsChar ('\n') && ! respLine.containsChar ('\r'));

            juce::var parsed;
            expect (juce::JSON::parse (respLine, parsed).wasOk());
            if (const auto* obj = parsed.getDynamicObject())
            {
                if (const auto* res = obj->getProperty ("result").getDynamicObject())
                    expect (! static_cast<bool> (res->getProperty ("isError")));
            }
        }
    }

    void testMcpAnalyzeVoiceResolvesRelativeFilePath()
    {
        beginTest ("McpStdioServer voxrack_analyze_voice resolves relative filePath against current working directory");

        ScopedTempDir tempDir ("voxrack_mcp_relpath");
        const juce::File subDir = tempDir.dir.getChildFile ("samples");
        expect (subDir.createDirectory().wasOk());

        const juce::File wavFile = subDir.getChildFile ("relative_dry.wav");
        expect (writeTestVoiceWav (wavFile, 48000.0, 0.8));

        voxrack::McpStdioServer mcp (tempDir.dir.getChildFile ("unused_storage"));
        ScopedWorkingDirectory cwdGuard (tempDir.dir);

        for (const char* relPath : { "samples/relative_dry.wav", "./samples/relative_dry.wav" })
        {
            auto* argsObj = new juce::DynamicObject();
            argsObj->setProperty ("filePath", juce::String (relPath));
            auto* paramsObj = new juce::DynamicObject();
            paramsObj->setProperty ("name", "voxrack_analyze_voice");
            paramsObj->setProperty ("arguments", juce::var (argsObj));
            auto* reqObj = new juce::DynamicObject();
            reqObj->setProperty ("jsonrpc", "2.0");
            reqObj->setProperty ("id", 42);
            reqObj->setProperty ("method", "tools/call");
            reqObj->setProperty ("params", juce::var (paramsObj));

            juce::String respLine;
            expect (mcp.handleJsonRpcLine (juce::JSON::toString (juce::var (reqObj), true), respLine));

            juce::var parsed;
            expect (juce::JSON::parse (respLine, parsed).wasOk());
            const auto* root = parsed.getDynamicObject();
            expect (root != nullptr);
            if (root != nullptr)
            {
                const auto* res = root->getProperty ("result").getDynamicObject();
                expect (res != nullptr);
                if (res != nullptr)
                {
                    const bool isErr = static_cast<bool> (res->getProperty ("isError"));
                    juce::String contentText;
                    if (const auto* contentArr = res->getProperty ("content").getArray();
                        contentArr != nullptr && ! contentArr->isEmpty())
                    {
                        if (const auto* block = (*contentArr)[0].getDynamicObject())
                            contentText = block->getProperty ("text").toString();
                    }

                    expect (! isErr, "Relative filePath '" + juce::String (relPath) + "' failed: " + contentText);
                    if (! isErr)
                    {
                        const auto report = voxrack::VoiceAnalyzer::reportFromVar (juce::JSON::parse (contentText));
                        expect (report.valid);
                        expectWithinAbsoluteError (report.sampleRate, 48000.0, 1.0);
                    }
                }
            }
        }
    }
};

static CliAndMcpTest cliAndMcpTest;

} // namespace
