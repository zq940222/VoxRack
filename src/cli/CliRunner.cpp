#include "cli/CliRunner.h"

#include "VoxRackVersion.h"
#include "agent/LocalControlClient.h"
#include "agent/McpStdioServer.h"
#include "agent/SkillInstaller.h"
#include "agent/VocalPatchProtocol.h"
#include "dsp/VoiceAnalyzer.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <iomanip>
#include <istream>
#include <ostream>
#include <sstream>
#include <string>

namespace voxrack {

namespace {

void writeUtf8 (std::ostream& os, const juce::String& text)
{
    os << text.toRawUTF8();
}

void writeUtf8Line (std::ostream& os, const juce::String& text)
{
    os << text.toRawUTF8() << '\n';
}

bool parseStrictFiniteDouble (const juce::String& raw, double& outVal) noexcept
{
    const juce::String trimmed = raw.trim();
    if (trimmed.isEmpty())
        return false;

    auto ptr = trimmed.getCharPointer();
    const double val = juce::CharacterFunctions::readDoubleValue (ptr);
    if (! ptr.findEndOfWhitespace().isEmpty() || ! std::isfinite (val))
        return false;

    outVal = val;
    return true;
}

bool parseBoolFlagValue (const juce::String& raw, bool& outVal) noexcept
{
    const juce::String norm = raw.trim().toLowerCase();
    if (norm == "on" || norm == "true" || norm == "1" || norm == "yes")
    {
        outVal = true;
        return true;
    }
    if (norm == "off" || norm == "false" || norm == "0" || norm == "no")
    {
        outVal = false;
        return true;
    }
    return false;
}

bool splitFlagAndValue (const juce::StringArray& args,
                        int& index,
                        const juce::String& flagName,
                        juce::String& outValue,
                        juce::String& errorOut)
{
    const juce::String& cur = args[index];
    if (cur == flagName)
    {
        if (index + 1 >= args.size())
        {
            errorOut = "Missing value after '" + flagName + "'.";
            return false;
        }
        outValue = args[++index];
        return true;
    }

    const juce::String prefix = flagName + "=";
    if (cur.startsWith (prefix))
    {
        outValue = cur.substring (prefix.length());
        return true;
    }

    return false;
}

bool matchesFlagWithValue (const juce::String& arg,
                           const juce::String& flagName,
                           bool& outHasInlineEq) noexcept
{
    if (arg == flagName)
    {
        outHasInlineEq = false;
        return true;
    }
    if (arg.startsWith (flagName + "="))
    {
        outHasInlineEq = true;
        return true;
    }
    return false;
}

bool connectToServer (const juce::File& storageDir,
                      LocalControlClient& outClient,
                      std::ostream& err)
{
    RuntimeEndpointInfo endpoint;
    juce::String discoverErr;
    if (! LocalControlClient::discoverEndpoint (storageDir, endpoint, discoverErr))
    {
        writeUtf8Line (err, discoverErr);
        return false;
    }

    outClient = LocalControlClient (endpoint);
    return true;
}

juce::DynamicObject* getOrCreateChild (juce::DynamicObject* parent, const char* key)
{
    const juce::Identifier id (key);
    if (parent->hasProperty (id))
    {
        if (auto* existing = parent->getProperty (id).getDynamicObject())
            return existing;
    }

    auto* created = new juce::DynamicObject();
    parent->setProperty (id, juce::var (created));
    return created;
}

struct SetFlagSpec
{
    const char* flag;
    const char* level1;
    const char* level2;
    const char* level3;
    const char* prop;
    bool isBool;
};

constexpr SetFlagSpec kSetFlags[] = {
    { "--mic-gain",         "mixer",  nullptr,   nullptr,     "micGainDb",              false },
    { "--mic-fader",        "mixer",  nullptr,   nullptr,     "micFaderDb",             false },
    { "--bgm-fader",        "mixer",  nullptr,   nullptr,     "bgmFaderDb",             false },
    { "--reverb-send",      "mixer",  nullptr,   nullptr,     "reverbSendDb",           false },
    { "--delay-send",       "mixer",  nullptr,   nullptr,     "delaySendDb",            false },
    { "--monitor",          "mixer",  nullptr,   nullptr,     "softwareMonitorEnabled", true  },
    { "--gate-enabled",     "vocal",  "gate",    nullptr,     "enabled",                true  },
    { "--gate-thresh",      "vocal",  "gate",    nullptr,     "thresholdDb",            false },
    { "--eq-enabled",       "vocal",  "eq",      nullptr,     "enabled",                true  },
    { "--hpf",              "vocal",  "eq",      nullptr,     "hpfHz",                  false },
    { "--eq-low-gain",      "vocal",  "eq",      "lowShelf",  "gainDb",                 false },
    { "--eq-low-freq",      "vocal",  "eq",      "lowShelf",  "freqHz",                 false },
    { "--eq-mid1-freq",     "vocal",  "eq",      "mid1",      "freqHz",                 false },
    { "--eq-mid1-gain",     "vocal",  "eq",      "mid1",      "gainDb",                 false },
    { "--eq-mid1-q",        "vocal",  "eq",      "mid1",      "q",                      false },
    { "--eq-mid2-freq",     "vocal",  "eq",      "mid2",      "freqHz",                 false },
    { "--eq-mid2-gain",     "vocal",  "eq",      "mid2",      "gainDb",                 false },
    { "--eq-mid2-q",        "vocal",  "eq",      "mid2",      "q",                      false },
    { "--eq-high-gain",     "vocal",  "eq",      "highShelf", "gainDb",                 false },
    { "--eq-high-freq",     "vocal",  "eq",      "highShelf", "freqHz",                 false },
    { "--comp-enabled",     "vocal",  "comp",    nullptr,     "enabled",                true  },
    { "--comp-thresh",      "vocal",  "comp",    nullptr,     "thresholdDb",            false },
    { "--comp-ratio",       "vocal",  "comp",    nullptr,     "ratio",                  false },
    { "--comp-makeup",      "vocal",  "comp",    nullptr,     "makeupDb",               false },
    { "--deesser-enabled",  "vocal",  "deEsser", nullptr,     "enabled",                true  },
    { "--deesser-freq",     "vocal",  "deEsser", nullptr,     "freqHz",                 false },
    { "--deesser-thresh",   "vocal",  "deEsser", nullptr,     "thresholdDb",            false },
    { "--reverb-enabled",   "reverb", nullptr,   nullptr,     "enabled",                true  },
    { "--reverb-wet",       "reverb", nullptr,   nullptr,     "wetLevel",               false },
    { "--reverb-room",      "reverb", nullptr,   nullptr,     "roomSize",               false },
    { "--delay-enabled",    "delay",  nullptr,   nullptr,     "enabled",                true  },
    { "--delay-wet",        "delay",  nullptr,   nullptr,     "wetLevel",               false },
    { "--delay-time",       "delay",  nullptr,   nullptr,     "timeMs",                 false },
    { "--ducker-enabled",   "ducker", nullptr,   nullptr,     "enabled",                true  },
    { "--ducker-depth",     "ducker", nullptr,   nullptr,     "depthDb",                false }
};

void printUsage (std::ostream& out)
{
    juce::String help;
    help << "voxrack-cli " << getAppVersion() << " - VoxRack local AI vocal tuning CLI & MCP server\n\n"
         << "Usage:\n"
         << "  voxrack-cli status [--json]\n"
         << "  voxrack-cli analyze [--seconds 5] [--file <wav/mp3/flac>] [--latest] [--json]\n"
         << "  voxrack-cli get [--json]\n"
         << "  voxrack-cli set [parameter flags...] [--summary <text>] [--json]\n"
         << "  voxrack-cli patch [<json-or-markdown-file>] [--json]   (reads stdin if omitted)\n"
         << "  voxrack-cli ab [--json]\n"
         << "  voxrack-cli undo [--json]\n"
         << "  voxrack-cli scene <list|apply <id-or-name>|save <name>> [--json]\n"
         << "  voxrack-cli prompt [--goal <text>] [--seconds 5] [--no-capture] [--file <path>]\n"
         << "  voxrack-cli skill install [--target all|antigravity|codex|claude] [--dir <path>] [--json]\n"
         << "  voxrack-cli skill mcp-config\n"
         << "  voxrack-cli mcp\n"
         << "  voxrack-cli update [--check] [--yes] [--no-restart] [--json]\n\n"
         << "Global Options:\n"
         << "  --storage-dir <path>   Override VoxRack AppData directory (runtime.json / scenes.json)\n"
         << "  -h, --help             Show this help message\n"
         << "  -v, --version          Show version\n\n"
         << "Set Flags:\n"
         << "  --mic-gain <dB>        --mic-fader <dB>       --bgm-fader <dB>\n"
         << "  --monitor <on|off>     --reverb-send <dB>     --delay-send <dB>\n"
         << "  --gate-enabled <on|off> --gate-thresh <dB>\n"
         << "  --eq-enabled <on|off>  --hpf <Hz>             --eq-low-gain <dB>   --eq-low-freq <Hz>\n"
         << "  --eq-mid1-freq <Hz>    --eq-mid1-gain <dB>    --eq-mid1-q <q>\n"
         << "  --eq-mid2-freq <Hz>    --eq-mid2-gain <dB>    --eq-mid2-q <q>\n"
         << "  --eq-high-gain <dB>    --eq-high-freq <Hz>\n"
         << "  --comp-enabled <on|off> --comp-thresh <dB>    --comp-ratio <r>     --comp-makeup <dB>\n"
         << "  --deesser-enabled <on|off> --deesser-freq <Hz> --deesser-thresh <dB>\n"
         << "  --reverb-enabled <on|off> --reverb-wet <0..1> --reverb-room <0..1>\n"
         << "  --delay-enabled <on|off>  --delay-wet <0..1>  --delay-time <ms>\n"
         << "  --ducker-enabled <on|off> --ducker-depth <dB>\n";
    writeUtf8 (out, help);
}

void printFormattedReport (std::ostream& out, const VoiceAnalysisReport& r)
{
    std::ostringstream ss;
    ss << std::fixed << std::setprecision (1);
    ss << "Voice Analysis (" << r.durationSeconds << "s @ " << static_cast<int> (std::llround (r.sampleRate)) << " Hz)\n"
       << "  Voiced ratio:   " << (r.voicedRatio * 100.0f) << "%\n"
       << "  Noise floor:    " << r.noiseFloorDb << " dBFS\n"
       << "  Speech RMS:     " << r.speechRmsDb << " dBFS\n"
       << "  Peak / Crest:   " << r.peakDb << " dBFS / " << r.crestFactorDb << " dB\n"
       << "  Clipping:       " << r.clippingSamples << " samples\n"
       << "  7-Band Rel dB:  sub=" << r.subRumbleRelDb
       << " low=" << r.lowBodyRelDb
       << " mud=" << r.mudRelDb
       << " boxy=" << r.boxyNasalRelDb
       << " pres=" << r.presenceRelDb
       << " sib=" << r.sibilanceRelDb
       << " air=" << r.airRelDb << "\n";
    out << ss.str();

    if (r.detectedIssues.isEmpty())
        writeUtf8Line (out, "  Issues:         none");
    else
        writeUtf8Line (out, "  Issues:         " + r.detectedIssues.joinIntoString (", "));
}

int handleStatus (const juce::StringArray& args, const juce::File& storageDir, std::ostream& out, std::ostream& err)
{
    bool asJson = false;
    for (int i = 1; i < args.size(); ++i)
    {
        if (args[i] == "--json")
            asJson = true;
        else
        {
            writeUtf8Line (err, "Unknown option for 'status': " + args[i]);
            return 1;
        }
    }

    LocalControlClient client (RuntimeEndpointInfo {});
    if (! connectToServer (storageDir, client, err))
        return 1;

    const auto res = client.getStatus();
    if (! res.ok)
    {
        writeUtf8Line (err, res.error);
        return 1;
    }

    if (asJson)
    {
        writeUtf8Line (out, juce::JSON::toString (res.data, false));
        return 0;
    }

    const auto* obj = res.data.getDynamicObject();
    if (obj == nullptr)
    {
        writeUtf8Line (out, juce::JSON::toString (res.data, false));
        return 0;
    }

    juce::String msg;
    msg << "VoxRack v" << obj->getProperty ("version").toString()
        << " (PID " << obj->getProperty ("pid").toString()
        << ", 127.0.0.1:" << obj->getProperty ("port").toString() << ")\n"
        << "  Device:       " << obj->getProperty ("deviceName").toString()
        << " (" << obj->getProperty ("sampleRate").toString() << " Hz, "
        << obj->getProperty ("bufferSize").toString() << " samples)\n"
        << "  Active scene: " << obj->getProperty ("activeSceneId").toString() << "\n";

    if (const auto* tuning = obj->getProperty ("tuningSession").getDynamicObject())
    {
        msg << "  A/B history:  " << (static_cast<bool> (tuning->getProperty ("hasHistory")) ? "yes" : "no");
        if (static_cast<bool> (tuning->getProperty ("hasHistory")))
            msg << " (mode: " << (static_cast<bool> (tuning->getProperty ("showingBefore")) ? "before" : "after") << ")";
        msg << "\n";
        const juce::String lastSum = tuning->getProperty ("lastSummary").toString();
        if (lastSum.isNotEmpty())
            msg << "  Last summary: " << lastSum << "\n";
    }
    writeUtf8 (out, msg);
    return 0;
}

int handleAnalyze (const juce::StringArray& args, const juce::File& storageDir, std::ostream& out, std::ostream& err)
{
    bool asJson = false;
    bool latestOnly = false;
    bool hasFile = false;
    juce::String filePath;
    double seconds = 5.0;

    for (int i = 1; i < args.size(); ++i)
    {
        const juce::String& arg = args[i];
        juce::String val;
        juce::String parseErr;
        if (arg == "--json")
        {
            asJson = true;
        }
        else if (arg == "--latest")
        {
            latestOnly = true;
        }
        else if (arg == "--file" || arg.startsWith ("--file="))
        {
            if (! splitFlagAndValue (args, i, "--file", val, parseErr))
            {
                writeUtf8Line (err, parseErr);
                return 1;
            }
            hasFile = true;
            filePath = val;
        }
        else if (arg == "--seconds" || arg.startsWith ("--seconds="))
        {
            if (! splitFlagAndValue (args, i, "--seconds", val, parseErr))
            {
                writeUtf8Line (err, parseErr);
                return 1;
            }
            if (! parseStrictFiniteDouble (val, seconds) || seconds < 0.2 || seconds > 15.0)
            {
                writeUtf8Line (err, "Invalid --seconds value (expected 0.2..15.0): " + val);
                return 1;
            }
        }
        else
        {
            writeUtf8Line (err, "Unknown option for 'analyze': " + arg);
            return 1;
        }
    }

    if (hasFile)
    {
        VoiceAnalysisReport report;
        juce::String analyzeErr;
        const juce::File targetFile = juce::File::isAbsolutePath (filePath)
                                          ? juce::File (filePath)
                                          : juce::File::getCurrentWorkingDirectory().getChildFile (filePath);
        if (! VoiceAnalyzer::analyzeAudioFile (targetFile, report, analyzeErr))
        {
            writeUtf8Line (err, analyzeErr);
            return 1;
        }

        if (asJson)
            writeUtf8Line (out, juce::JSON::toString (VoiceAnalyzer::reportToVar (report), false));
        else
            printFormattedReport (out, report);
        return 0;
    }

    LocalControlClient client (RuntimeEndpointInfo {});
    if (! connectToServer (storageDir, client, err))
        return 1;

    const ClientResult res = latestOnly
                                 ? client.getLatestAnalysis()
                                 : client.analyzeLive (seconds, static_cast<int> ((seconds + 5.0) * 1000.0));
    if (! res.ok)
    {
        writeUtf8Line (err, res.error);
        return 1;
    }

    if (asJson)
    {
        writeUtf8Line (out, juce::JSON::toString (res.data, false));
        return 0;
    }

    printFormattedReport (out, VoiceAnalyzer::reportFromVar (res.data));
    return 0;
}

int handleGet (const juce::StringArray& args, const juce::File& storageDir, std::ostream& out, std::ostream& err)
{
    bool asJson = false;
    for (int i = 1; i < args.size(); ++i)
    {
        if (args[i] == "--json")
            asJson = true;
        else
        {
            writeUtf8Line (err, "Unknown option for 'get': " + args[i]);
            return 1;
        }
    }

    LocalControlClient client (RuntimeEndpointInfo {});
    if (! connectToServer (storageDir, client, err))
        return 1;

    const auto res = client.getState();
    if (! res.ok)
    {
        writeUtf8Line (err, res.error);
        return 1;
    }

    if (asJson)
    {
        writeUtf8Line (out, juce::JSON::toString (res.data, false));
        return 0;
    }

    writeUtf8Line (out, juce::JSON::toString (res.data, false));
    return 0;
}

int handleSet (const juce::StringArray& args, const juce::File& storageDir, std::ostream& out, std::ostream& err)
{
    bool asJson = false;
    bool hasAnyMutation = false;
    auto* patchRoot = new juce::DynamicObject();
    juce::var patchHolder (patchRoot);

    for (int i = 1; i < args.size(); ++i)
    {
        const juce::String& arg = args[i];
        if (arg == "--json")
        {
            asJson = true;
            continue;
        }

        if (arg == "--summary" || arg.startsWith ("--summary="))
        {
            juce::String val;
            juce::String parseErr;
            if (! splitFlagAndValue (args, i, "--summary", val, parseErr))
            {
                writeUtf8Line (err, parseErr);
                return 1;
            }
            patchRoot->setProperty ("summary", val);
            continue;
        }

        bool matched = false;
        for (const auto& spec : kSetFlags)
        {
            bool inlineEq = false;
            const juce::String flagStr (spec.flag);
            if (! matchesFlagWithValue (arg, flagStr, inlineEq))
                continue;

            matched = true;
            juce::String rawVal;
            juce::String parseErr;
            if (! splitFlagAndValue (args, i, flagStr, rawVal, parseErr))
            {
                writeUtf8Line (err, parseErr);
                return 1;
            }

            juce::DynamicObject* targetObj = getOrCreateChild (patchRoot, spec.level1);
            if (spec.level2 != nullptr)
                targetObj = getOrCreateChild (targetObj, spec.level2);
            if (spec.level3 != nullptr)
                targetObj = getOrCreateChild (targetObj, spec.level3);

            if (spec.isBool)
            {
                bool boolVal = false;
                if (! parseBoolFlagValue (rawVal, boolVal))
                {
                    writeUtf8Line (err, "Invalid boolean value for " + flagStr + " (expected on/off): " + rawVal);
                    return 1;
                }
                targetObj->setProperty (juce::Identifier (spec.prop), boolVal);
            }
            else
            {
                double numVal = 0.0;
                if (! parseStrictFiniteDouble (rawVal, numVal))
                {
                    writeUtf8Line (err, "Invalid numeric value for " + flagStr + ": " + rawVal);
                    return 1;
                }
                targetObj->setProperty (juce::Identifier (spec.prop), numVal);
            }

            hasAnyMutation = true;
            break;
        }

        if (! matched)
        {
            writeUtf8Line (err, "Unknown option for 'set': " + arg);
            return 1;
        }
    }

    if (! hasAnyMutation)
    {
        writeUtf8Line (err, "No parameter flags specified for 'set'. Run 'voxrack-cli --help' for supported flags.");
        return 1;
    }

    LocalControlClient client (RuntimeEndpointInfo {});
    if (! connectToServer (storageDir, client, err))
        return 1;

    const auto res = client.applyPatch (juce::JSON::toString (patchHolder, true));
    if (! res.ok)
    {
        writeUtf8Line (err, res.error);
        return 1;
    }

    if (asJson)
    {
        writeUtf8Line (out, juce::JSON::toString (res.data, false));
        return 0;
    }

    writeUtf8Line (out, "Patch applied.");
    if (const auto* obj = res.data.getDynamicObject())
    {
        if (const auto* clamped = obj->getProperty ("clampedFields").getArray();
            clamped != nullptr && ! clamped->isEmpty())
        {
            juce::StringArray names;
            for (const auto& item : *clamped)
                names.add (item.toString());
            writeUtf8Line (out, "Clamped fields: " + names.joinIntoString (", "));
        }
    }
    return 0;
}

int handlePatch (const juce::StringArray& args,
                 const juce::File& storageDir,
                 std::istream& in,
                 std::ostream& out,
                 std::ostream& err)
{
    bool asJson = false;
    juce::StringArray positionals;

    for (int i = 1; i < args.size(); ++i)
    {
        const juce::String& arg = args[i];
        if (arg == "--json")
            asJson = true;
        else
            positionals.add (arg);
    }

    if (positionals.size() > 1)
    {
        writeUtf8Line (err, "Expected at most one <json-or-file> argument for 'patch'.");
        return 1;
    }

    juce::String rawPatchText;
    if (positionals.isEmpty() || positionals[0] == "-")
    {
        std::ostringstream ss;
        ss << in.rdbuf();
        const std::string raw = ss.str();
        rawPatchText = juce::String::fromUTF8 (raw.data(), static_cast<int> (raw.size()));
    }
    else
    {
        const juce::String& arg = positionals[0];
        const juce::String trimmed = arg.trimStart();
        if (trimmed.startsWithChar ('{') || arg.contains ("```"))
        {
            rawPatchText = arg;
        }
        else
        {
            const juce::File candidateFile = juce::File::isAbsolutePath (arg)
                                                 ? juce::File (arg)
                                                 : juce::File::getCurrentWorkingDirectory().getChildFile (arg);
            if (candidateFile.existsAsFile())
            {
                rawPatchText = candidateFile.loadFileAsString();
            }
            else if (arg.containsChar ('{'))
            {
                rawPatchText = arg;
            }
            else
            {
                writeUtf8Line (err, "Patch file not found: " + candidateFile.getFullPathName());
                return 1;
            }
        }
    }

    if (rawPatchText.trim().isEmpty())
    {
        writeUtf8Line (err, "Empty patch input.");
        return 1;
    }

    LocalControlClient client (RuntimeEndpointInfo {});
    if (! connectToServer (storageDir, client, err))
        return 1;

    const auto res = client.applyPatch (rawPatchText);
    if (! res.ok)
    {
        writeUtf8Line (err, res.error);
        return 1;
    }

    if (asJson)
    {
        writeUtf8Line (out, juce::JSON::toString (res.data, false));
        return 0;
    }

    const auto* obj = res.data.getDynamicObject();
    const juce::String summary = (obj != nullptr) ? obj->getProperty ("summary").toString() : juce::String();
    writeUtf8Line (out, summary.isNotEmpty() ? ("Patch applied: " + summary) : juce::String ("Patch applied."));
    if (obj != nullptr)
    {
        if (const auto* clamped = obj->getProperty ("clampedFields").getArray();
            clamped != nullptr && ! clamped->isEmpty())
        {
            juce::StringArray names;
            for (const auto& item : *clamped)
                names.add (item.toString());
            writeUtf8Line (out, "Clamped fields: " + names.joinIntoString (", "));
        }
    }
    return 0;
}

int handleAbOrUndo (bool isUndo, const juce::StringArray& args, const juce::File& storageDir, std::ostream& out, std::ostream& err)
{
    bool asJson = false;
    for (int i = 1; i < args.size(); ++i)
    {
        if (args[i] == "--json")
            asJson = true;
        else
        {
            writeUtf8Line (err, "Unknown option: " + args[i]);
            return 1;
        }
    }

    LocalControlClient client (RuntimeEndpointInfo {});
    if (! connectToServer (storageDir, client, err))
        return 1;

    const auto res = isUndo ? client.undo() : client.toggleAb();
    if (! res.ok)
    {
        writeUtf8Line (err, res.error);
        return 1;
    }

    if (asJson)
    {
        writeUtf8Line (out, juce::JSON::toString (res.data, false));
        return 0;
    }

    if (isUndo)
    {
        writeUtf8Line (out, "Reverted to pre-AI snapshot.");
    }
    else
    {
        const auto* obj = res.data.getDynamicObject();
        const juce::String mode = (obj != nullptr) ? obj->getProperty ("mode").toString() : juce::String();
        writeUtf8Line (out, mode.isNotEmpty() ? ("A/B mode: " + mode) : juce::String ("A/B toggled."));
    }
    return 0;
}

int handleScene (const juce::StringArray& args, const juce::File& storageDir, std::ostream& out, std::ostream& err)
{
    if (args.size() < 2)
    {
        writeUtf8Line (err, "Usage: voxrack-cli scene <list|apply <id-or-name>|save <name>> [--json]");
        return 1;
    }

    const juce::String action = args[1].toLowerCase();
    bool asJson = false;
    juce::StringArray rest;
    for (int i = 2; i < args.size(); ++i)
    {
        if (args[i] == "--json")
            asJson = true;
        else
            rest.add (args[i]);
    }

    LocalControlClient client (RuntimeEndpointInfo {});
    if (! connectToServer (storageDir, client, err))
        return 1;

    if (action == "list")
    {
        if (! rest.isEmpty())
        {
            writeUtf8Line (err, "Unexpected argument for 'scene list': " + rest[0]);
            return 1;
        }

        const auto res = client.listScenes();
        if (! res.ok)
        {
            writeUtf8Line (err, res.error);
            return 1;
        }

        if (asJson)
        {
            writeUtf8Line (out, juce::JSON::toString (res.data, false));
            return 0;
        }

        if (const auto* obj = res.data.getDynamicObject())
        {
            if (const auto* arr = obj->getProperty ("scenes").getArray())
            {
                for (const auto& item : *arr)
                {
                    if (const auto* sObj = item.getDynamicObject())
                    {
                        const bool active = static_cast<bool> (sObj->getProperty ("active"));
                        const bool isFactory = static_cast<bool> (sObj->getProperty ("isFactory"));
                        writeUtf8Line (out,
                                       juce::String (active ? "* " : "  ")
                                           + "[" + (isFactory ? "factory" : "user") + "] "
                                           + sObj->getProperty ("id").toString()
                                           + " - "
                                           + sObj->getProperty ("name").toString());
                    }
                }
            }
        }
        return 0;
    }

    if (action == "apply" || action == "save")
    {
        const juce::String target = rest.joinIntoString (" ").trim();
        if (target.isEmpty())
        {
            writeUtf8Line (err, "Missing scene name/ID for 'scene " + action + "'.");
            return 1;
        }

        const auto res = (action == "apply") ? client.applyScene (target) : client.saveScene (target);
        if (! res.ok)
        {
            writeUtf8Line (err, res.error);
            return 1;
        }

        if (asJson)
        {
            writeUtf8Line (out, juce::JSON::toString (res.data, false));
            return 0;
        }

        const auto* obj = res.data.getDynamicObject();
        const juce::String name = (obj != nullptr) ? obj->getProperty ("name").toString() : target;
        const juce::String id = (obj != nullptr) ? obj->getProperty ("id").toString() : juce::String();
        writeUtf8Line (out,
                       (action == "apply" ? "Applied scene: " : "Saved scene: ")
                           + name + (id.isNotEmpty() ? (" (" + id + ")") : ""));
        return 0;
    }

    writeUtf8Line (err, "Unknown scene subcommand '" + action + "'. Expected list, apply, or save.");
    return 1;
}

int handlePrompt (const juce::StringArray& args, const juce::File& storageDir, std::ostream& out, std::ostream& err)
{
    juce::String goal;
    double seconds = 5.0;
    bool noCapture = false;
    bool hasFile = false;
    juce::String filePath;

    for (int i = 1; i < args.size(); ++i)
    {
        const juce::String& arg = args[i];
        juce::String val;
        juce::String parseErr;

        if (arg == "--no-capture")
        {
            noCapture = true;
        }
        else if (arg == "--goal" || arg.startsWith ("--goal="))
        {
            if (! splitFlagAndValue (args, i, "--goal", val, parseErr))
            {
                writeUtf8Line (err, parseErr);
                return 1;
            }
            goal = val;
        }
        else if (arg == "--seconds" || arg.startsWith ("--seconds="))
        {
            if (! splitFlagAndValue (args, i, "--seconds", val, parseErr))
            {
                writeUtf8Line (err, parseErr);
                return 1;
            }
            if (! parseStrictFiniteDouble (val, seconds) || seconds < 0.2 || seconds > 15.0)
            {
                writeUtf8Line (err, "Invalid --seconds value (expected 0.2..15.0): " + val);
                return 1;
            }
        }
        else if (arg == "--file" || arg.startsWith ("--file="))
        {
            if (! splitFlagAndValue (args, i, "--file", val, parseErr))
            {
                writeUtf8Line (err, parseErr);
                return 1;
            }
            hasFile = true;
            filePath = val;
        }
        else
        {
            writeUtf8Line (err, "Unknown option for 'prompt': " + arg);
            return 1;
        }
    }

    EngineStateSnapshot currentState {};
    VoiceAnalysisReport report {};
    bool hasReport = false;

    if (hasFile)
    {
        juce::String analyzeErr;
        const juce::File targetFile = juce::File::isAbsolutePath (filePath)
                                          ? juce::File (filePath)
                                          : juce::File::getCurrentWorkingDirectory().getChildFile (filePath);
        if (! VoiceAnalyzer::analyzeAudioFile (targetFile, report, analyzeErr))
        {
            writeUtf8Line (err, analyzeErr);
            return 1;
        }
        hasReport = report.valid;

        RuntimeEndpointInfo endpoint;
        juce::String ignoreErr;
        if (LocalControlClient::discoverEndpoint (storageDir, endpoint, ignoreErr))
        {
            const LocalControlClient client (endpoint);
            const auto stateRes = client.getState();
            if (stateRes.ok)
            {
                juce::String dummySummary, dummyErr;
                juce::StringArray dummyClamped;
                VocalPatchProtocol::applyPartialPatch (EngineStateSnapshot {}, stateRes.data, currentState,
                                                       dummySummary, dummyClamped, dummyErr);
            }
        }
    }
    else
    {
        LocalControlClient client (RuntimeEndpointInfo {});
        if (! connectToServer (storageDir, client, err))
            return 1;

        const auto stateRes = client.getState();
        if (! stateRes.ok)
        {
            writeUtf8Line (err, stateRes.error);
            return 1;
        }

        juce::String dummySummary, parseStateErr;
        juce::StringArray dummyClamped;
        if (! VocalPatchProtocol::applyPartialPatch (EngineStateSnapshot {}, stateRes.data, currentState,
                                                     dummySummary, dummyClamped, parseStateErr))
        {
            writeUtf8Line (err, "Failed to parse engine state: " + parseStateErr);
            return 1;
        }

        if (noCapture)
        {
            const auto latestRes = client.getLatestAnalysis();
            if (latestRes.ok)
            {
                report = VoiceAnalyzer::reportFromVar (latestRes.data);
                hasReport = report.valid;
            }
        }
        else
        {
            const auto analyzeRes = client.analyzeLive (seconds, static_cast<int> ((seconds + 5.0) * 1000.0));
            if (! analyzeRes.ok)
            {
                writeUtf8Line (err, analyzeRes.error);
                return 1;
            }
            report = VoiceAnalyzer::reportFromVar (analyzeRes.data);
            hasReport = report.valid;
        }
    }

    const juce::String promptText = VocalPatchProtocol::buildTuningPrompt (hasReport ? &report : nullptr,
                                                                           currentState,
                                                                           goal);
    writeUtf8Line (out, promptText);
    return 0;
}

int handleSkill (const juce::StringArray& args, const juce::File& selfExe, std::ostream& out, std::ostream& err)
{
    if (args.size() < 2)
    {
        writeUtf8Line (err, "Usage: voxrack-cli skill <install [--target all|antigravity|codex|claude] [--dir <path>] [--json] | mcp-config>");
        return 1;
    }

    const juce::String sub = args[1].toLowerCase();
    if (sub == "mcp-config")
    {
        writeUtf8Line (out, SkillInstaller::renderMcpConfigJson (selfExe));
        return 0;
    }

    if (sub != "install")
    {
        writeUtf8Line (err, "Unknown skill subcommand '" + sub + "'. Expected 'install' or 'mcp-config'.");
        return 1;
    }

    juce::String target = "all";
    juce::String customDir;
    bool hasCustomDir = false;
    bool asJson = false;

    for (int i = 2; i < args.size(); ++i)
    {
        const juce::String& arg = args[i];
        juce::String val;
        juce::String parseErr;

        if (arg == "--json")
        {
            asJson = true;
        }
        else if (arg == "--target" || arg.startsWith ("--target="))
        {
            if (! splitFlagAndValue (args, i, "--target", val, parseErr))
            {
                writeUtf8Line (err, parseErr);
                return 1;
            }
            target = val;
        }
        else if (arg == "--dir" || arg.startsWith ("--dir="))
        {
            if (! splitFlagAndValue (args, i, "--dir", val, parseErr))
            {
                writeUtf8Line (err, parseErr);
                return 1;
            }
            hasCustomDir = true;
            customDir = val;
        }
        else
        {
            writeUtf8Line (err, "Unknown option for 'skill install': " + arg);
            return 1;
        }
    }

    juce::Array<juce::File> installed;
    juce::StringArray errors;

    if (hasCustomDir)
    {
        const juce::File dir = juce::File::isAbsolutePath (customDir)
                                   ? juce::File (customDir)
                                   : juce::File::getCurrentWorkingDirectory().getChildFile (customDir);
        juce::File outSkill;
        juce::String installErr;
        if (SkillInstaller::installSkillToDir (dir, selfExe, outSkill, installErr))
            installed.add (outSkill);
        else
            errors.add (installErr);
    }
    else
    {
        installed = SkillInstaller::installToStandardAgentDirs (target, selfExe, errors);
    }

    if (asJson)
    {
        auto* root = new juce::DynamicObject();
        root->setProperty ("ok", errors.isEmpty() && ! installed.isEmpty());
        juce::Array<juce::var> filesArr;
        for (const auto& f : installed)
            filesArr.add (f.getFullPathName());
        root->setProperty ("installed", juce::var (filesArr));

        juce::Array<juce::var> errArr;
        for (const auto& e : errors)
            errArr.add (e);
        root->setProperty ("errors", juce::var (errArr));

        writeUtf8Line (out, juce::JSON::toString (juce::var (root), false));
    }
    else
    {
        for (const auto& f : installed)
            writeUtf8Line (out, "Installed skill: " + f.getFullPathName());
    }

    for (const auto& e : errors)
        writeUtf8Line (err, e);

    return (errors.isEmpty() && ! installed.isEmpty()) ? 0 : 1;
}

juce::var buildUpdateCheckJson (const UpdateCheckResult& checkRes)
{
    auto* root = new juce::DynamicObject();
    root->setProperty ("ok", true);
    root->setProperty ("updateAvailable", checkRes.updateAvailable);
    root->setProperty ("hasVerifiedDigest", checkRes.hasVerifiedDigest);
    root->setProperty ("currentVersion", checkRes.currentVersion);
    root->setProperty ("latestVersion", checkRes.latestVersion);
    root->setProperty ("tagName", checkRes.tagName);
    root->setProperty ("releaseName", checkRes.releaseName);
    root->setProperty ("htmlUrl", checkRes.htmlUrl);
    root->setProperty ("publishedAt", checkRes.publishedAt);

    auto* assetObj = new juce::DynamicObject();
    assetObj->setProperty ("name", checkRes.asset.name);
    assetObj->setProperty ("downloadUrl", checkRes.asset.downloadUrl);
    assetObj->setProperty ("sizeBytes", checkRes.asset.sizeBytes);
    assetObj->setProperty ("sha256Hex", checkRes.asset.sha256Hex);
    root->setProperty ("asset", juce::var (assetObj));
    return juce::var (root);
}

struct RunningGuiInfo
{
    bool isRunning = false;
    int pid = 0;
    juce::String executablePath;
    LocalControlClient client { RuntimeEndpointInfo {} };
};

bool queryGuiStateForUpdate (const juce::File& storageDir,
                             RunningGuiInfo& outGui,
                             std::ostream& err)
{
    RuntimeEndpointInfo endpoint;
    juce::String discoverErr;
    if (! LocalControlClient::discoverEndpoint (storageDir, endpoint, discoverErr))
        return true; // GUI not running

    outGui.client = LocalControlClient (endpoint);
    const ClientResult statusRes = outGui.client.getStatus();
    if (! statusRes.ok)
    {
        if (statusRes.httpStatus > 0)
        {
            writeUtf8Line (err, statusRes.error.isNotEmpty() ? statusRes.error
                                                             : juce::String ("Failed to query running VoxRack instance."));
            return false;
        }
        return true; // Stale runtime.json
    }

    outGui.isRunning = true;
    outGui.pid = endpoint.pid;
    outGui.executablePath = endpoint.executablePath;

    bool isRecording = false;
    if (const auto* statusObj = statusRes.data.getDynamicObject())
    {
        isRecording = static_cast<bool> (statusObj->getProperty ("isRecording"))
                      || static_cast<bool> (statusObj->getProperty ("recording"));
        const int statusPid = static_cast<int> (statusObj->getProperty ("pid"));
        if (statusPid > 0)
            outGui.pid = statusPid;
        const juce::String statusExe = statusObj->getProperty ("executablePath").toString();
        if (statusExe.isNotEmpty())
            outGui.executablePath = statusExe;
    }

    if (isRecording)
    {
        writeUtf8Line (err, "Cannot update VoxRack while recording is active. Please stop recording first.");
        return false;
    }

    return true;
}

juce::File resolveUpdateInstallTarget (const juce::File& selfExe,
                                       const juce::String& guiExecutablePath,
                                       UpdatePlatform platform)
{
    if (guiExecutablePath.isEmpty() || ! juce::File::isAbsolutePath (guiExecutablePath))
        return selfExe;

   #if JUCE_WINDOWS
    const juce::String normalizedWin = guiExecutablePath.replaceCharacter ('/', '\\');
    if (normalizedWin.startsWithChar ('\\') && ! normalizedWin.startsWith ("\\\\"))
        return selfExe;
   #else
    if (! guiExecutablePath.startsWithChar ('/') && guiExecutablePath.containsChar ('\\'))
        return selfExe;
   #endif

    const juce::File guiFile (guiExecutablePath);

    if (selfExe == juce::File())
        return guiFile;

    if (platform == UpdatePlatform::MacOS)
    {
        const auto selfInspect = UpdateInstaller::inspectInstallTarget (selfExe, platform);
        if (! selfInspect.targetRoot.getFileName().endsWithIgnoreCase (".app"))
        {
            const auto guiInspect = UpdateInstaller::inspectInstallTarget (guiFile, platform);
            if (guiInspect.targetRoot.getFileName().endsWithIgnoreCase (".app"))
                return guiFile;
        }
    }
    else if (platform == UpdatePlatform::WindowsX64)
    {
        if (! selfExe.getSiblingFile ("VoxRack.exe").existsAsFile())
        {
            if (guiFile.getFileName().equalsIgnoreCase ("VoxRack.exe")
                && (guiFile.existsAsFile() || guiFile.getParentDirectory().isDirectory()))
            {
                return guiFile;
            }
        }
    }

    return selfExe;
}

int handleUpdate (const juce::StringArray& args,
                  const juce::File& storageDir,
                  const juce::File& selfExe,
                  const CliUpdateHooks* updateHooks,
                  std::istream& in,
                  std::ostream& out,
                  std::ostream& err)
{
    bool checkOnly = false;
    bool assumeYes = false;
    bool noRestart = false;
    bool asJson = false;

    for (int i = 1; i < args.size(); ++i)
    {
        const juce::String& arg = args[i];
        if (arg == "--check")
            checkOnly = true;
        else if (arg == "--yes" || arg == "-y")
            assumeYes = true;
        else if (arg == "--no-restart")
            noRestart = true;
        else if (arg == "--json")
            asJson = true;
        else
        {
            writeUtf8Line (err, "Unknown option for 'update': " + arg);
            return 1;
        }
    }

    if (asJson && ! checkOnly && ! assumeYes)
    {
        writeUtf8Line (err, "Refusing interactive confirmation prompt in --json mode; pass --yes or --check.");
        return 1;
    }

    const UpdatePlatform platform = (updateHooks != nullptr && updateHooks->platformOverride.has_value())
                                        ? *updateHooks->platformOverride
                                        : UpdateManager::currentPlatform();
    const std::shared_ptr<HttpTransport> transport = (updateHooks != nullptr) ? updateHooks->transport : nullptr;
    const juce::String apiUrl = (updateHooks != nullptr && updateHooks->latestReleaseApiUrlOverride.isNotEmpty())
                                    ? updateHooks->latestReleaseApiUrlOverride
                                    : juce::String (UpdateManager::kDefaultLatestReleaseApiUrl);

    auto manager = updateHooks ? UpdateManager (transport, apiUrl) : UpdateManager();
    std::atomic<bool> cancelFlag { false };
    const UpdateCheckResult checkRes = manager.checkForUpdatesSync (cancelFlag, platform);

    if (! checkRes.ok)
    {
        writeUtf8Line (err, checkRes.error.isNotEmpty() ? checkRes.error : juce::String ("Failed to check for updates."));
        return 1;
    }

    if (checkOnly)
    {
        if (asJson)
        {
            writeUtf8Line (out, juce::JSON::toString (buildUpdateCheckJson (checkRes), false));
        }
        else if (checkRes.updateAvailable)
        {
            writeUtf8Line (out, "Update available: v" + checkRes.latestVersion + " (current: v" + checkRes.currentVersion + ")");
            if (checkRes.asset.name.isNotEmpty())
                writeUtf8Line (out, "  Asset:    " + checkRes.asset.name + " (" + juce::String (checkRes.asset.sizeBytes) + " bytes)");
            writeUtf8Line (out, "  Verified: " + juce::String (checkRes.hasVerifiedDigest ? "SHA-256 available" : "missing SHA-256 digest"));
            if (checkRes.htmlUrl.isNotEmpty())
                writeUtf8Line (out, "  Release:  " + checkRes.htmlUrl);
        }
        else
        {
            writeUtf8Line (out, "VoxRack is already up to date (v" + checkRes.currentVersion + ").");
        }
        return 0;
    }

    if (! checkRes.updateAvailable)
    {
        if (asJson)
        {
            auto* upToDateObj = new juce::DynamicObject();
            upToDateObj->setProperty ("ok", true);
            upToDateObj->setProperty ("updateAvailable", false);
            upToDateObj->setProperty ("updated", false);
            upToDateObj->setProperty ("currentVersion", checkRes.currentVersion);
            upToDateObj->setProperty ("latestVersion", checkRes.latestVersion);
            writeUtf8Line (out, juce::JSON::toString (juce::var (upToDateObj), false));
        }
        else
        {
            writeUtf8Line (out, "VoxRack is already up to date (v" + checkRes.currentVersion + ").");
        }
        return 0;
    }

    if (! checkRes.hasVerifiedDigest)
    {
        const juce::String releaseUrl = checkRes.htmlUrl.isNotEmpty()
                                            ? checkRes.htmlUrl
                                            : juce::String (UpdateManager::kDefaultReleasesPageUrl);
        writeUtf8Line (err, "Refusing automatic update: release asset '" + checkRes.asset.name
                            + "' has no verified SHA-256 digest. Download manually from " + releaseUrl);
        return 1;
    }

    RunningGuiInfo guiInfo;
    if (! queryGuiStateForUpdate (storageDir, guiInfo, err))
        return 1;

    if (! assumeYes)
    {
        writeUtf8 (out, "Update VoxRack v" + checkRes.currentVersion + " -> v" + checkRes.latestVersion
                        + " (" + checkRes.asset.name + ")? [y/N] ");
        out.flush();

        std::string responseLine;
        if (! std::getline (in, responseLine))
            responseLine.clear();

        const juce::String answer = juce::String::fromUTF8 (responseLine.data(),
                                                            static_cast<int> (responseLine.size())).trim().toLowerCase();
        if (answer != "y" && answer != "yes")
        {
            writeUtf8Line (out, "Update cancelled.");
            return 0;
        }
    }

    const juce::File updatesDir = storageDir.getChildFile ("updates");
    if (! updatesDir.createDirectory())
    {
        writeUtf8Line (err, "Failed to create updates directory: " + updatesDir.getFullPathName());
        return 1;
    }

    const juce::String safeAssetName = juce::File::createLegalFileName (checkRes.asset.name);
    if (safeAssetName.isEmpty())
    {
        writeUtf8Line (err, "Invalid release asset file name.");
        return 1;
    }

    const juce::File packageFile = updatesDir.getChildFile (safeAssetName);
    if (! asJson)
        writeUtf8Line (out, "Downloading " + checkRes.asset.name + "...");

    juce::String downloadErr;
    if (! manager.downloadAndVerifyAssetSync (checkRes.asset, packageFile, cancelFlag, nullptr, downloadErr, false))
    {
        writeUtf8Line (err, downloadErr.isNotEmpty() ? downloadErr
                                                     : juce::String ("Failed to download or verify update package."));
        return 1;
    }

    const juce::File installTargetExe = resolveUpdateInstallTarget (selfExe, guiInfo.executablePath, platform);
    const StageResult stageRes = UpdateInstaller::stageUpdateBeforeQuit (packageFile, installTargetExe, platform);
    if (stageRes.outcome == StageOutcome::FallbackManualReveal)
    {
        if (updateHooks != nullptr && updateHooks->revealPackageOverride)
            updateHooks->revealPackageOverride (packageFile);
        else
            packageFile.revealToUser();

        writeUtf8Line (err, "Automatic install unavailable (" + stageRes.message
                            + "). Verified package downloaded to: " + packageFile.getFullPathName());
        return 1;
    }

    if (stageRes.outcome != StageOutcome::StagedReadyToSwap)
    {
        writeUtf8Line (err, stageRes.message.isNotEmpty() ? stageRes.message
                                                          : juce::String ("Failed to stage update package."));
        return 1;
    }

    if (guiInfo.isRunning)
    {
        const ClientResult quitRes = guiInfo.client.prepareUpdateQuit();
        if (! quitRes.ok)
        {
            if (stageRes.stagedPath != juce::File() && stageRes.stagedPath.exists())
                stageRes.stagedPath.deleteRecursively();

            writeUtf8Line (err, quitRes.error.isNotEmpty() ? quitRes.error
                                                           : juce::String ("VoxRack refused update quit request."));
            return 1;
        }

        if (const auto* quitObj = quitRes.data.getDynamicObject())
        {
            const int quitPid = static_cast<int> (quitObj->getProperty ("pid"));
            if (quitPid > 0)
                guiInfo.pid = quitPid;
        }
    }

    SwapPlan plan;
    plan.platform = platform;
    plan.waitGuiPid = guiInfo.isRunning ? guiInfo.pid : 0;
    plan.waitCliPid = UpdateInstaller::currentProcessId();
    plan.targetRoot = stageRes.target.targetRoot;
    plan.stagedPath = stageRes.stagedPath;
    plan.relaunchGui = guiInfo.isRunning && (! noRestart);

    juce::String swapErr;
    const bool launched = (updateHooks != nullptr && updateHooks->launchSwapOverride)
                              ? updateHooks->launchSwapOverride (plan, swapErr)
                              : UpdateInstaller::launchDetachedSwap (plan, swapErr);
    if (! launched)
    {
        if (stageRes.stagedPath != juce::File() && stageRes.stagedPath.exists())
            stageRes.stagedPath.deleteRecursively();

        writeUtf8Line (err, swapErr.isNotEmpty() ? swapErr : juce::String ("Update installation failed."));
        return 1;
    }

    if (asJson)
    {
        auto* doneObj = new juce::DynamicObject();
        doneObj->setProperty ("ok", true);
        doneObj->setProperty ("updateAvailable", true);
        doneObj->setProperty ("updated", true);
        doneObj->setProperty ("currentVersion", checkRes.currentVersion);
        doneObj->setProperty ("latestVersion", checkRes.latestVersion);
        doneObj->setProperty ("targetRoot", plan.targetRoot.getFullPathName());
        doneObj->setProperty ("stagedPath", plan.stagedPath.getFullPathName());
        doneObj->setProperty ("waitGuiPid", plan.waitGuiPid);
        doneObj->setProperty ("waitCliPid", plan.waitCliPid);
        doneObj->setProperty ("relaunchGui", plan.relaunchGui);
        writeUtf8Line (out, juce::JSON::toString (juce::var (doneObj), false));
    }
    else
    {
        writeUtf8Line (out, "Update v" + checkRes.latestVersion
                            + (platform == UpdatePlatform::WindowsX64 ? " installed." : " staged and swap scheduled."));
    }

    return 0;
}

} // namespace

int runCli (const juce::StringArray& rawArgs,
            const juce::File& defaultStorageDir,
            const juce::File& selfExe,
            std::istream& in,
            std::ostream& out,
            std::ostream& err,
            const CliUpdateHooks* updateHooks)
{
    juce::File effectiveStorageDir = defaultStorageDir;
    juce::StringArray args;

    for (int i = 0; i < rawArgs.size(); ++i)
    {
        const juce::String& arg = rawArgs[i];
        if (arg == "--storage-dir" || arg.startsWith ("--storage-dir="))
        {
            juce::String val;
            juce::String parseErr;
            if (! splitFlagAndValue (rawArgs, i, "--storage-dir", val, parseErr))
            {
                writeUtf8Line (err, parseErr);
                return 1;
            }
            effectiveStorageDir = juce::File::isAbsolutePath (val)
                                      ? juce::File (val)
                                      : juce::File::getCurrentWorkingDirectory().getChildFile (val);
        }
        else
        {
            args.add (arg);
        }
    }

    if (args.isEmpty() || args[0] == "--help" || args[0] == "-h" || args[0] == "help")
    {
        printUsage (out);
        return 0;
    }

    if (args[0] == "--version" || args[0] == "-v" || args[0] == "version")
    {
        writeUtf8Line (out, juce::String ("voxrack-cli ") + getAppVersion());
        return 0;
    }

    const juce::String cmd = args[0].toLowerCase();

    if (cmd == "mcp")
    {
        if (args.size() > 1)
        {
            writeUtf8Line (err, "Unexpected argument for 'mcp': " + args[1]);
            return 1;
        }
        McpStdioServer server (effectiveStorageDir);
        return server.runLoop (in, out, err);
    }

    if (cmd == "status")
        return handleStatus (args, effectiveStorageDir, out, err);
    if (cmd == "analyze")
        return handleAnalyze (args, effectiveStorageDir, out, err);
    if (cmd == "get")
        return handleGet (args, effectiveStorageDir, out, err);
    if (cmd == "set")
        return handleSet (args, effectiveStorageDir, out, err);
    if (cmd == "patch")
        return handlePatch (args, effectiveStorageDir, in, out, err);
    if (cmd == "ab")
        return handleAbOrUndo (false, args, effectiveStorageDir, out, err);
    if (cmd == "undo")
        return handleAbOrUndo (true, args, effectiveStorageDir, out, err);
    if (cmd == "scene")
        return handleScene (args, effectiveStorageDir, out, err);
    if (cmd == "prompt")
        return handlePrompt (args, effectiveStorageDir, out, err);
    if (cmd == "skill")
        return handleSkill (args, selfExe, out, err);
    if (cmd == "update")
        return handleUpdate (args, effectiveStorageDir, selfExe, updateHooks, in, out, err);

    writeUtf8Line (err, "Unknown command '" + args[0] + "'. Run 'voxrack-cli --help' for usage.");
    return 1;
}

} // namespace voxrack
