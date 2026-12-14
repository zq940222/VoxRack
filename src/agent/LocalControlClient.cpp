#include "agent/LocalControlClient.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace voxrack {

namespace {

constexpr size_t kMaxClientResponseBytes = 1024 * 1024; // 1 MB response cap

bool parseNonNegativeContentLength (const juce::String& rawVal, size_t& outLen) noexcept
{
    const juce::String trimmed = rawVal.trim();
    if (trimmed.isEmpty())
        return false;

    size_t acc = 0;
    for (auto ptr = trimmed.getCharPointer(); ! ptr.isEmpty(); ++ptr)
    {
        const auto ch = *ptr;
        if (ch < '0' || ch > '9')
            return false;

        const size_t digit = static_cast<size_t> (ch - '0');
        if (acc > (kMaxClientResponseBytes - digit) / 10)
            return false;
        acc = acc * 10 + digit;
    }

    outLen = acc;
    return true;
}

} // namespace

bool LocalControlClient::discoverEndpoint (const juce::File& storageDir,
                                           RuntimeEndpointInfo& outInfo,
                                           juce::String& errorOut)
{
    outInfo = RuntimeEndpointInfo {};
    errorOut.clear();

    const juce::File runtimeFile = storageDir.getChildFile ("runtime.json");
    if (! runtimeFile.existsAsFile())
    {
        errorOut = "VoxRack runtime.json not found at " + runtimeFile.getFullPathName()
                   + " (make sure the VoxRack desktop app is running).";
        return false;
    }

    juce::var parsed;
    const juce::Result res = juce::JSON::parse (runtimeFile.loadFileAsString(), parsed);
    if (res.failed())
    {
        errorOut = "Failed to parse runtime.json: " + res.getErrorMessage();
        return false;
    }

    const auto* obj = parsed.getDynamicObject();
    if (obj == nullptr)
    {
        errorOut = "Invalid runtime.json: root must be a JSON object.";
        return false;
    }

    const int port = static_cast<int> (obj->getProperty ("port"));
    const juce::String token = obj->getProperty ("token").toString().trim();
    if (port <= 0 || port > 65535 || token.isEmpty())
    {
        errorOut = "Invalid runtime.json: missing valid port or auth token.";
        return false;
    }

    outInfo.pid = static_cast<int> (obj->getProperty ("pid"));
    outInfo.port = port;
    outInfo.token = token;
    outInfo.version = obj->getProperty ("version").toString();
    outInfo.executablePath = obj->getProperty ("executablePath").toString();
    return true;
}

LocalControlClient::LocalControlClient (const RuntimeEndpointInfo& endpoint)
    : endpoint_ (endpoint)
{
}

ClientResult LocalControlClient::getStatus (int timeoutMs) const
{
    return performRequest ("GET", "/v1/status", nullptr, timeoutMs);
}

ClientResult LocalControlClient::getState (int timeoutMs) const
{
    return performRequest ("GET", "/v1/state", nullptr, timeoutMs);
}

ClientResult LocalControlClient::getLatestAnalysis (int timeoutMs) const
{
    return performRequest ("GET", "/v1/analysis/latest", nullptr, timeoutMs);
}

ClientResult LocalControlClient::analyzeLive (double seconds, int timeoutMs) const
{
    const double safeSeconds = std::isfinite (seconds) ? std::clamp (seconds, 0.2, 15.0) : 5.0;
    auto* bodyObj = new juce::DynamicObject();
    bodyObj->setProperty ("seconds", safeSeconds);
    const juce::String body = juce::JSON::toString (juce::var (bodyObj), true);
    return performRequest ("POST", "/v1/analyze", &body, timeoutMs);
}

ClientResult LocalControlClient::applyPatch (const juce::String& rawPatchText, int timeoutMs) const
{
    auto* bodyObj = new juce::DynamicObject();
    bodyObj->setProperty ("patchText", rawPatchText);
    const juce::String body = juce::JSON::toString (juce::var (bodyObj), true);
    return performRequest ("POST", "/v1/patch", &body, timeoutMs);
}

ClientResult LocalControlClient::toggleAb (int timeoutMs) const
{
    const juce::String emptyJson = "{}";
    return performRequest ("POST", "/v1/ab", &emptyJson, timeoutMs);
}

ClientResult LocalControlClient::undo (int timeoutMs) const
{
    const juce::String emptyJson = "{}";
    return performRequest ("POST", "/v1/undo", &emptyJson, timeoutMs);
}

ClientResult LocalControlClient::listScenes (int timeoutMs) const
{
    return performRequest ("GET", "/v1/scenes", nullptr, timeoutMs);
}

ClientResult LocalControlClient::applyScene (const juce::String& idOrName, int timeoutMs) const
{
    auto* bodyObj = new juce::DynamicObject();
    bodyObj->setProperty ("idOrName", idOrName);
    const juce::String body = juce::JSON::toString (juce::var (bodyObj), true);
    return performRequest ("POST", "/v1/scenes/apply", &body, timeoutMs);
}

ClientResult LocalControlClient::saveScene (const juce::String& name, int timeoutMs) const
{
    auto* bodyObj = new juce::DynamicObject();
    bodyObj->setProperty ("name", name);
    const juce::String body = juce::JSON::toString (juce::var (bodyObj), true);
    return performRequest ("POST", "/v1/scenes/save", &body, timeoutMs);
}

ClientResult LocalControlClient::prepareUpdateQuit (int timeoutMs) const
{
    const juce::String emptyJson = "{}";
    return performRequest ("POST", "/v1/prepare-update-quit", &emptyJson, timeoutMs);
}

ClientResult LocalControlClient::performRequest (const juce::String& method,
                                                 const juce::String& path,
                                                 const juce::String* jsonBody,
                                                 int timeoutMs) const
{
    ClientResult result;

    if (endpoint_.port <= 0 || endpoint_.port > 65535)
    {
        result.error = "Invalid endpoint port.";
        return result;
    }

    if (endpoint_.token.isEmpty())
    {
        result.error = "Missing endpoint authentication token.";
        return result;
    }

    const int effectiveTimeoutMs = std::max (200, timeoutMs);
    const double deadlineMs = juce::Time::getMillisecondCounterHiRes() + static_cast<double> (effectiveTimeoutMs);

    juce::StreamingSocket socket;
    const int connectTimeoutMs = std::min (effectiveTimeoutMs, 3000);
    if (! socket.connect ("127.0.0.1", endpoint_.port, connectTimeoutMs))
    {
        result.error = "Failed to connect to VoxRack at 127.0.0.1:" + juce::String (endpoint_.port)
                       + " (is VoxRack running?).";
        return result;
    }

    const std::string bodyUtf8 = (jsonBody != nullptr) ? jsonBody->toStdString() : std::string();

    std::string req;
    req.reserve (256 + bodyUtf8.size());
    req += method.toStdString();
    req += " ";
    req += path.toStdString();
    req += " HTTP/1.1\r\n";
    req += "Host: 127.0.0.1:" + std::to_string (endpoint_.port) + "\r\n";
    req += "Authorization: Bearer " + endpoint_.token.toStdString() + "\r\n";
    req += "Accept: application/json\r\n";
    if (jsonBody != nullptr)
    {
        req += "Content-Type: application/json; charset=utf-8\r\n";
        req += "Content-Length: " + std::to_string (bodyUtf8.size()) + "\r\n";
    }
    req += "Connection: close\r\n\r\n";
    req += bodyUtf8;

    size_t sentBytes = 0;
    while (sentBytes < req.size())
    {
        const double remainingMs = deadlineMs - juce::Time::getMillisecondCounterHiRes();
        if (remainingMs <= 0.0)
        {
            socket.close();
            result.error = "Timed out while sending request to VoxRack.";
            return result;
        }

        const int waitMs = std::clamp (static_cast<int> (remainingMs), 1, 200);
        const int ready = socket.waitUntilReady (false, waitMs);
        if (ready < 0)
        {
            socket.close();
            result.error = "Socket write error while communicating with VoxRack.";
            return result;
        }
        if (ready == 0)
            continue;

        const int chunkToSend = static_cast<int> (std::min<size_t> (req.size() - sentBytes, 65536u));
        const int written = socket.write (req.data() + sentBytes, chunkToSend);
        if (written <= 0)
        {
            socket.close();
            result.error = "Connection closed while sending request to VoxRack.";
            return result;
        }
        sentBytes += static_cast<size_t> (written);
    }

    std::string rawResp;
    rawResp.reserve (4096);
    size_t headerEndPos = std::string::npos;
    size_t headerSepLen = 0;
    bool hasExpectedBodyLen = false;
    size_t expectedBodyLen = 0;

    char readBuf[4096];
    while (true)
    {
        if (headerEndPos != std::string::npos && hasExpectedBodyLen)
        {
            const size_t bodyReceived = rawResp.size() - (headerEndPos + headerSepLen);
            if (bodyReceived >= expectedBodyLen)
                break;
        }

        const double remainingMs = deadlineMs - juce::Time::getMillisecondCounterHiRes();
        if (remainingMs <= 0.0)
        {
            socket.close();
            result.error = "Timed out waiting for response from VoxRack.";
            return result;
        }

        const int waitMs = std::clamp (static_cast<int> (remainingMs), 1, 100);
        const int ready = socket.waitUntilReady (true, waitMs);
        if (ready < 0)
        {
            socket.close();
            result.error = "Socket read error while waiting for response from VoxRack.";
            return result;
        }
        if (ready == 0)
            continue;

        const int bytesRead = socket.read (readBuf, static_cast<int> (sizeof (readBuf)), false);
        if (bytesRead <= 0)
            break; // Clean EOF

        rawResp.append (readBuf, static_cast<size_t> (bytesRead));
        if (rawResp.size() > kMaxClientResponseBytes)
        {
            socket.close();
            result.error = "Response from VoxRack exceeded maximum allowed size.";
            return result;
        }

        if (headerEndPos == std::string::npos)
        {
            const size_t crlfPos = rawResp.find ("\r\n\r\n");
            if (crlfPos != std::string::npos)
            {
                headerEndPos = crlfPos;
                headerSepLen = 4;
            }
            else
            {
                const size_t lfPos = rawResp.find ("\n\n");
                if (lfPos != std::string::npos)
                {
                    headerEndPos = lfPos;
                    headerSepLen = 2;
                }
            }

            if (headerEndPos != std::string::npos)
            {
                const juce::String headerBlock = juce::String::fromUTF8 (rawResp.data(),
                                                                         static_cast<int> (headerEndPos));
                juce::StringArray lines;
                lines.addLines (headerBlock);
                for (int i = 1; i < lines.size(); ++i)
                {
                    const juce::String& line = lines[i];
                    const int colonIdx = line.indexOfChar (':');
                    if (colonIdx > 0)
                    {
                        const juce::String key = line.substring (0, colonIdx).trim();
                        if (key.equalsIgnoreCase ("Content-Length"))
                        {
                            size_t parsedLen = 0;
                            if (parseNonNegativeContentLength (line.substring (colonIdx + 1), parsedLen))
                            {
                                hasExpectedBodyLen = true;
                                expectedBodyLen = parsedLen;
                            }
                        }
                    }
                }
            }
        }
    }

    socket.close();

    if (headerEndPos == std::string::npos)
    {
        result.error = "Malformed HTTP response from VoxRack (missing header terminator).";
        return result;
    }

    const juce::String headerStr = juce::String::fromUTF8 (rawResp.data(), static_cast<int> (headerEndPos));
    const juce::String statusLine = headerStr.upToFirstOccurrenceOf ("\n", false, false).trim();
    {
        juce::StringArray statusTokens;
        statusTokens.addTokens (statusLine, " ", "");
        if (statusTokens.size() < 2 || ! statusTokens[0].startsWithIgnoreCase ("HTTP/"))
        {
            result.error = "Invalid HTTP status line from VoxRack: " + statusLine;
            return result;
        }
        result.httpStatus = statusTokens[1].getIntValue();
    }

    const size_t bodyOffset = headerEndPos + headerSepLen;
    const size_t availableBodyBytes = rawResp.size() - bodyOffset;
    if (hasExpectedBodyLen && availableBodyBytes < expectedBodyLen)
    {
        result.error = "Truncated HTTP response body from VoxRack.";
        return result;
    }

    const size_t actualBodyBytes = hasExpectedBodyLen
                                       ? std::min (availableBodyBytes, expectedBodyLen)
                                       : availableBodyBytes;
    const juce::String bodyStr = juce::String::fromUTF8 (rawResp.data() + bodyOffset,
                                                         static_cast<int> (actualBodyBytes));

    juce::var parsedBody;
    const juce::Result jsonRes = bodyStr.trim().isNotEmpty()
                                     ? juce::JSON::parse (bodyStr, parsedBody)
                                     : juce::Result::ok();
    if (jsonRes.wasOk())
        result.data = parsedBody;

    const bool http2xx = (result.httpStatus >= 200 && result.httpStatus < 300);
    if (http2xx && jsonRes.wasOk())
    {
        if (const auto* obj = parsedBody.getDynamicObject())
        {
            if (obj->hasProperty ("ok") && ! static_cast<bool> (obj->getProperty ("ok")))
            {
                result.ok = false;
                result.error = obj->getProperty ("error").toString();
                if (result.error.isEmpty())
                    result.error = "Request failed.";
                return result;
            }
        }
        result.ok = true;
        return result;
    }

    result.ok = false;
    if (const auto* obj = parsedBody.getDynamicObject(); obj != nullptr && obj->hasProperty ("error"))
    {
        result.error = obj->getProperty ("error").toString();
    }
    else if (http2xx && jsonRes.failed())
    {
        result.error = "Invalid JSON in response from VoxRack: " + jsonRes.getErrorMessage();
    }
    else
    {
        result.error = "HTTP " + juce::String (result.httpStatus);
    }

    return result;
}

} // namespace voxrack
