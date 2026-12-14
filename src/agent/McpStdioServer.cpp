#include "agent/McpStdioServer.h"

#include "VoxRackVersion.h"
#include "agent/LocalControlClient.h"
#include "dsp/VoiceAnalyzer.h"

#include <algorithm>
#include <cmath>
#include <istream>
#include <ostream>
#include <string>

namespace voxrack {

namespace {

juce::String toSingleLineJson (const juce::var& value)
{
    return juce::JSON::toString (value, true).removeCharacters ("\r\n");
}

juce::var makeJsonRpcResult (const juce::var& id, const juce::var& result)
{
    auto* root = new juce::DynamicObject();
    root->setProperty ("jsonrpc", "2.0");
    root->setProperty ("id", id.isUndefined() ? juce::var() : id);
    root->setProperty ("result", result);
    return juce::var (root);
}

juce::var makeJsonRpcError (const juce::var& id, int code, const juce::String& message)
{
    auto* errObj = new juce::DynamicObject();
    errObj->setProperty ("code", code);
    errObj->setProperty ("message", message);

    auto* root = new juce::DynamicObject();
    root->setProperty ("jsonrpc", "2.0");
    root->setProperty ("id", id.isUndefined() ? juce::var() : id);
    root->setProperty ("error", juce::var (errObj));
    return juce::var (root);
}

juce::var makeToolContentResult (const juce::String& text, bool isError)
{
    auto* textBlock = new juce::DynamicObject();
    textBlock->setProperty ("type", "text");
    textBlock->setProperty ("text", text);

    auto* root = new juce::DynamicObject();
    root->setProperty ("content", juce::Array<juce::var> { juce::var (textBlock) });
    root->setProperty ("isError", isError);
    return juce::var (root);
}

juce::var makeJsonPropertySchema (const juce::String& type,
                                  const juce::String& description)
{
    auto* prop = new juce::DynamicObject();
    prop->setProperty ("type", type);
    prop->setProperty ("description", description);
    return juce::var (prop);
}

juce::var makeNumberPropertySchema (const juce::String& description,
                                    double minVal,
                                    double maxVal)
{
    auto* prop = new juce::DynamicObject();
    prop->setProperty ("type", "number");
    prop->setProperty ("description", description);
    prop->setProperty ("minimum", minVal);
    prop->setProperty ("maximum", maxVal);
    return juce::var (prop);
}

juce::var makeToolSchema (const juce::String& name,
                          const juce::String& description,
                          juce::DynamicObject* properties,
                          const juce::StringArray& required = {})
{
    auto* schema = new juce::DynamicObject();
    schema->setProperty ("type", "object");
    schema->setProperty ("properties", juce::var (properties != nullptr ? properties : new juce::DynamicObject()));
    if (! required.isEmpty())
    {
        juce::Array<juce::var> reqArr;
        for (const auto& r : required)
            reqArr.add (r);
        schema->setProperty ("required", juce::var (reqArr));
    }
    schema->setProperty ("additionalProperties", false);

    auto* tool = new juce::DynamicObject();
    tool->setProperty ("name", name);
    tool->setProperty ("description", description);
    tool->setProperty ("inputSchema", juce::var (schema));
    return juce::var (tool);
}

bool connectClient (const juce::File& storageDir,
                    LocalControlClient& outClient,
                    juce::String& outError)
{
    RuntimeEndpointInfo endpoint;
    if (! LocalControlClient::discoverEndpoint (storageDir, endpoint, outError))
        return false;

    outClient = LocalControlClient (endpoint);
    return true;
}

} // namespace

McpStdioServer::McpStdioServer (const juce::File& storageDir)
    : storageDir_ (storageDir)
{
}

juce::var McpStdioServer::buildInitializeResult() const
{
    auto* toolsCap = new juce::DynamicObject();
    toolsCap->setProperty ("listChanged", false);

    auto* capabilities = new juce::DynamicObject();
    capabilities->setProperty ("tools", juce::var (toolsCap));

    auto* serverInfo = new juce::DynamicObject();
    serverInfo->setProperty ("name", "voxrack-mcp");
    serverInfo->setProperty ("version", juce::String (getAppVersion()));

    auto* result = new juce::DynamicObject();
    result->setProperty ("protocolVersion", juce::String (kProtocolVersion));
    result->setProperty ("capabilities", juce::var (capabilities));
    result->setProperty ("serverInfo", juce::var (serverInfo));
    result->setProperty ("instructions",
                         "VoxRack BYOA vocal tuning MCP server. Inspect status/state, capture dry microphone audio "
                         "with voxrack_analyze_voice, apply incremental safety-clamped patches via voxrack_apply_patch, "
                         "compare Before/After via voxrack_ab_or_undo, and save finished presets via voxrack_save_scene.");
    return juce::var (result);
}

juce::var McpStdioServer::buildToolsListResult() const
{
    juce::Array<juce::var> tools;

    // 1. voxrack_status
    tools.add (makeToolSchema (
        "voxrack_status",
        "Get VoxRack desktop status, audio device, sample rate, active scene, meters, and A/B tuning session state.",
        new juce::DynamicObject()));

    // 2. voxrack_analyze_voice
    {
        auto* props = new juce::DynamicObject();
        props->setProperty ("seconds", makeNumberPropertySchema ("Live dry-mic capture duration in seconds (0.2 to 15.0, default 5.0).", 0.2, 15.0));
        props->setProperty ("filePath", makeJsonPropertySchema ("string", "Optional local WAV/MP3/FLAC/AIFF file path for offline analysis (no desktop app required)."));
        props->setProperty ("latestOnly", makeJsonPropertySchema ("boolean", "If true, return the most recent cached live analysis instead of starting a new capture."));
        tools.add (makeToolSchema (
            "voxrack_analyze_voice",
            "Analyze dry microphone audio (live capture or offline audio file) and return 7-band relative spectrum, loudness/dynamics, and detected acoustic issues.",
            props));
    }

    // 3. voxrack_get_state
    {
        auto* props = new juce::DynamicObject();
        props->setProperty ("includeScenes", makeJsonPropertySchema ("boolean", "If true, also include available factory and user scene presets."));
        tools.add (makeToolSchema (
            "voxrack_get_state",
            "Get current VoxRack mixer, gate, EQ, compressor, de-esser, reverb, delay, and auto-ducker parameters.",
            props));
    }

    // 4. voxrack_apply_patch
    {
        auto* props = new juce::DynamicObject();
        props->setProperty ("patch", makeJsonPropertySchema ("object", "Partial EngineStateSnapshot JSON object (summary, mixer, vocal, reverb, delay, ducker)."));
        props->setProperty ("patchText", makeJsonPropertySchema ("string", "Alternative raw JSON or Markdown-fenced JSON patch string."));
        tools.add (makeToolSchema (
            "voxrack_apply_patch",
            "Apply a partial vocal tuning patch with safety clamping and automatic A/B comparison / undo history.",
            props));
    }

    // 5. voxrack_ab_or_undo
    {
        auto* props = new juce::DynamicObject();
        auto* actionProp = new juce::DynamicObject();
        actionProp->setProperty ("type", "string");
        actionProp->setProperty ("description", "Action: 'ab' toggles Before/After comparison, 'undo' reverts to pre-AI state, 'apply_scene' loads a scene preset.");
        actionProp->setProperty ("enum", juce::Array<juce::var> { juce::var ("ab"), juce::var ("undo"), juce::var ("apply_scene") });
        props->setProperty ("action", juce::var (actionProp));
        props->setProperty ("scene", makeJsonPropertySchema ("string", "Scene ID or name (required when action is 'apply_scene')."));

        tools.add (makeToolSchema (
            "voxrack_ab_or_undo",
            "Toggle Before/After A/B comparison, undo AI tuning changes, or recall a scene preset.",
            props,
            juce::StringArray { "action" }));
    }

    // 6. voxrack_save_scene
    {
        auto* props = new juce::DynamicObject();
        props->setProperty ("name", makeJsonPropertySchema ("string", "Preset name for saving the current vocal chain, effects, mixer, and plugins."));
        tools.add (makeToolSchema (
            "voxrack_save_scene",
            "Save the current VoxRack sound and plugins as a persistent named user scene preset.",
            props,
            juce::StringArray { "name" }));
    }

    auto* result = new juce::DynamicObject();
    result->setProperty ("tools", juce::var (tools));
    return juce::var (result);
}

juce::var McpStdioServer::executeToolCall (const juce::String& toolName,
                                           const juce::var& arguments,
                                           bool& outIsProtocolInvalidParams,
                                           juce::String& outProtocolError)
{
    outIsProtocolInvalidParams = false;
    outProtocolError.clear();

    const auto* argsObj = arguments.getDynamicObject();

    if (toolName == "voxrack_status")
    {
        LocalControlClient client (RuntimeEndpointInfo {});
        juce::String err;
        if (! connectClient (storageDir_, client, err))
            return makeToolContentResult (err, true);

        const auto res = client.getStatus();
        if (! res.ok)
            return makeToolContentResult (res.error, true);

        return makeToolContentResult (toSingleLineJson (res.data), false);
    }

    if (toolName == "voxrack_analyze_voice")
    {
        if (argsObj != nullptr && argsObj->hasProperty ("filePath"))
        {
            const juce::String filePath = argsObj->getProperty ("filePath").toString().trim();
            if (filePath.isNotEmpty())
            {
                const juce::File targetFile = juce::File::isAbsolutePath (filePath)
                                                  ? juce::File (filePath)
                                                  : juce::File::getCurrentWorkingDirectory().getChildFile (filePath);
                VoiceAnalysisReport report;
                juce::String analyzeErr;
                if (! VoiceAnalyzer::analyzeAudioFile (targetFile, report, analyzeErr))
                    return makeToolContentResult (analyzeErr, true);

                return makeToolContentResult (toSingleLineJson (VoiceAnalyzer::reportToVar (report)), false);
            }
        }

        LocalControlClient client (RuntimeEndpointInfo {});
        juce::String err;
        if (! connectClient (storageDir_, client, err))
            return makeToolContentResult (err, true);

        const bool latestOnly = (argsObj != nullptr && static_cast<bool> (argsObj->getProperty ("latestOnly")));
        if (latestOnly)
        {
            const auto res = client.getLatestAnalysis();
            if (! res.ok)
                return makeToolContentResult (res.error, true);
            return makeToolContentResult (toSingleLineJson (res.data), false);
        }

        double seconds = 5.0;
        if (argsObj != nullptr && argsObj->hasProperty ("seconds"))
        {
            const auto& secProp = argsObj->getProperty ("seconds");
            if (secProp.isDouble() || secProp.isInt() || secProp.isInt64())
            {
                const double rawSec = static_cast<double> (secProp);
                if (std::isfinite (rawSec))
                    seconds = std::clamp (rawSec, 0.2, 15.0);
            }
        }

        const int timeoutMs = static_cast<int> ((seconds + 5.0) * 1000.0);
        const auto res = client.analyzeLive (seconds, timeoutMs);
        if (! res.ok)
            return makeToolContentResult (res.error, true);

        return makeToolContentResult (toSingleLineJson (res.data), false);
    }

    if (toolName == "voxrack_get_state")
    {
        LocalControlClient client (RuntimeEndpointInfo {});
        juce::String err;
        if (! connectClient (storageDir_, client, err))
            return makeToolContentResult (err, true);

        const auto stateRes = client.getState();
        if (! stateRes.ok)
            return makeToolContentResult (stateRes.error, true);

        const bool includeScenes = (argsObj != nullptr && static_cast<bool> (argsObj->getProperty ("includeScenes")));
        if (! includeScenes)
            return makeToolContentResult (toSingleLineJson (stateRes.data), false);

        const auto scenesRes = client.listScenes();
        if (! scenesRes.ok)
            return makeToolContentResult (scenesRes.error, true);

        auto* combined = new juce::DynamicObject();
        combined->setProperty ("state", stateRes.data);
        combined->setProperty ("scenes", scenesRes.data);
        return makeToolContentResult (toSingleLineJson (juce::var (combined)), false);
    }

    if (toolName == "voxrack_apply_patch")
    {
        juce::String rawPatchText;
        if (argsObj != nullptr)
        {
            if (argsObj->hasProperty ("patchText") && argsObj->getProperty ("patchText").isString())
            {
                rawPatchText = argsObj->getProperty ("patchText").toString();
            }
            else if (argsObj->hasProperty ("patch"))
            {
                const auto& patchVar = argsObj->getProperty ("patch");
                if (patchVar.isObject())
                    rawPatchText = toSingleLineJson (patchVar);
                else if (patchVar.isString())
                    rawPatchText = patchVar.toString();
            }
            else if (argsObj->hasProperty ("mixer") || argsObj->hasProperty ("vocal")
                     || argsObj->hasProperty ("reverb") || argsObj->hasProperty ("delay")
                     || argsObj->hasProperty ("ducker") || argsObj->hasProperty ("summary"))
            {
                rawPatchText = toSingleLineJson (arguments);
            }
        }

        if (rawPatchText.trim().isEmpty())
            return makeToolContentResult ("Missing 'patch' object or 'patchText' string for voxrack_apply_patch.", true);

        LocalControlClient client (RuntimeEndpointInfo {});
        juce::String err;
        if (! connectClient (storageDir_, client, err))
            return makeToolContentResult (err, true);

        const auto res = client.applyPatch (rawPatchText);
        if (! res.ok)
            return makeToolContentResult (res.error, true);

        return makeToolContentResult (toSingleLineJson (res.data), false);
    }

    if (toolName == "voxrack_ab_or_undo")
    {
        if (argsObj == nullptr)
            return makeToolContentResult ("Missing arguments for voxrack_ab_or_undo.", true);

        const juce::String action = argsObj->getProperty ("action").toString().trim().toLowerCase();
        if (action.isEmpty())
            return makeToolContentResult ("Missing 'action' ('ab', 'undo', or 'apply_scene').", true);

        LocalControlClient client (RuntimeEndpointInfo {});
        juce::String err;
        if (! connectClient (storageDir_, client, err))
            return makeToolContentResult (err, true);

        ClientResult res;
        if (action == "ab")
        {
            res = client.toggleAb();
        }
        else if (action == "undo")
        {
            res = client.undo();
        }
        else if (action == "apply_scene")
        {
            const juce::String scene = argsObj->getProperty ("scene").toString().trim();
            if (scene.isEmpty())
                return makeToolContentResult ("Missing 'scene' ID or name for action 'apply_scene'.", true);
            res = client.applyScene (scene);
        }
        else
        {
            return makeToolContentResult ("Unsupported action '" + action + "'. Expected 'ab', 'undo', or 'apply_scene'.", true);
        }

        if (! res.ok)
            return makeToolContentResult (res.error, true);

        return makeToolContentResult (toSingleLineJson (res.data), false);
    }

    if (toolName == "voxrack_save_scene")
    {
        const juce::String name = (argsObj != nullptr) ? argsObj->getProperty ("name").toString().trim() : juce::String();
        if (name.isEmpty())
            return makeToolContentResult ("Missing non-empty 'name' for voxrack_save_scene.", true);

        LocalControlClient client (RuntimeEndpointInfo {});
        juce::String err;
        if (! connectClient (storageDir_, client, err))
            return makeToolContentResult (err, true);

        const auto res = client.saveScene (name);
        if (! res.ok)
            return makeToolContentResult (res.error, true);

        return makeToolContentResult (toSingleLineJson (res.data), false);
    }

    outIsProtocolInvalidParams = true;
    outProtocolError = "Unknown tool: " + toolName;
    return {};
}

bool McpStdioServer::handleJsonRpcLine (const juce::String& requestLine, juce::String& outResponseLine)
{
    outResponseLine.clear();

    const juce::String trimmed = requestLine.trim();
    if (trimmed.isEmpty())
        return false;

    juce::var parsed;
    const juce::Result parseRes = juce::JSON::parse (trimmed, parsed);
    if (parseRes.failed())
    {
        outResponseLine = toSingleLineJson (
            makeJsonRpcError (juce::var(), -32700, "Parse error: " + parseRes.getErrorMessage()));
        return true;
    }

    const auto* reqObj = parsed.getDynamicObject();
    if (reqObj == nullptr)
    {
        outResponseLine = toSingleLineJson (
            makeJsonRpcError (juce::var(), -32600, "Invalid Request: root must be a JSON object."));
        return true;
    }

    const juce::String method = reqObj->getProperty ("method").toString();
    const bool hasId = reqObj->hasProperty ("id");
    const juce::var idVar = hasId ? reqObj->getProperty ("id") : juce::var();

    // JSON-RPC notifications omit "id" (and MCP notifications/* never emit stdout frames)
    if (! hasId || (method.startsWith ("notifications/") && idVar.isVoid()))
        return false;

    if (method.isEmpty())
    {
        outResponseLine = toSingleLineJson (
            makeJsonRpcError (idVar, -32600, "Invalid Request: missing 'method'."));
        return true;
    }

    if (method == "initialize")
    {
        outResponseLine = toSingleLineJson (makeJsonRpcResult (idVar, buildInitializeResult()));
        return true;
    }

    if (method == "ping")
    {
        outResponseLine = toSingleLineJson (makeJsonRpcResult (idVar, juce::var (new juce::DynamicObject())));
        return true;
    }

    if (method == "tools/list")
    {
        outResponseLine = toSingleLineJson (makeJsonRpcResult (idVar, buildToolsListResult()));
        return true;
    }

    if (method == "tools/call")
    {
        const auto* paramsObj = reqObj->getProperty ("params").getDynamicObject();
        if (paramsObj == nullptr)
        {
            outResponseLine = toSingleLineJson (
                makeJsonRpcError (idVar, -32602, "Invalid params: expected JSON object for tools/call."));
            return true;
        }

        const juce::String toolName = paramsObj->getProperty ("name").toString().trim();
        if (toolName.isEmpty())
        {
            outResponseLine = toSingleLineJson (
                makeJsonRpcError (idVar, -32602, "Invalid params: missing tool 'name'."));
            return true;
        }

        const juce::var argsVar = paramsObj->hasProperty ("arguments")
                                      ? paramsObj->getProperty ("arguments")
                                      : juce::var (new juce::DynamicObject());

        bool invalidParams = false;
        juce::String protocolError;
        const juce::var toolResult = executeToolCall (toolName, argsVar, invalidParams, protocolError);
        if (invalidParams)
        {
            outResponseLine = toSingleLineJson (makeJsonRpcError (idVar, -32602, protocolError));
            return true;
        }

        outResponseLine = toSingleLineJson (makeJsonRpcResult (idVar, toolResult));
        return true;
    }

    outResponseLine = toSingleLineJson (
        makeJsonRpcError (idVar, -32601, "Method not found: " + method));
    return true;
}

int McpStdioServer::runLoop (std::istream& in, std::ostream& out, std::ostream& errLog)
{
    (void) errLog;

    std::string line;
    while (std::getline (in, line))
    {
        if (! line.empty() && line.back() == '\r')
            line.pop_back();

        const juce::String reqLine = juce::String::fromUTF8 (line.data(), static_cast<int> (line.size()));
        juce::String respLine;
        if (handleJsonRpcLine (reqLine, respLine))
        {
            out << respLine.toRawUTF8() << '\n';
            out.flush();
        }
    }

    return 0;
}

} // namespace voxrack
