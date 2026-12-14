#pragma once

#include <juce_core/juce_core.h>

namespace voxrack {

struct RuntimeEndpointInfo
{
    int pid = 0;
    int port = 0;
    juce::String token;
    juce::String version;
    juce::String executablePath;
};

struct ClientResult
{
    bool ok = false;
    int httpStatus = 0;
    juce::var data;
    juce::String error;
};

class LocalControlClient
{
public:
    static bool discoverEndpoint (const juce::File& storageDir,
                                  RuntimeEndpointInfo& outInfo,
                                  juce::String& errorOut);

    explicit LocalControlClient (const RuntimeEndpointInfo& endpoint);

    const RuntimeEndpointInfo& getEndpoint() const noexcept { return endpoint_; }

    ClientResult getStatus (int timeoutMs = 3000) const;
    ClientResult getState (int timeoutMs = 3000) const;
    ClientResult getLatestAnalysis (int timeoutMs = 3000) const;
    ClientResult analyzeLive (double seconds = 5.0, int timeoutMs = 20000) const;
    ClientResult applyPatch (const juce::String& rawPatchText, int timeoutMs = 5000) const;
    ClientResult toggleAb (int timeoutMs = 3000) const;
    ClientResult undo (int timeoutMs = 3000) const;
    ClientResult listScenes (int timeoutMs = 3000) const;
    ClientResult applyScene (const juce::String& idOrName, int timeoutMs = 5000) const;
    ClientResult saveScene (const juce::String& name, int timeoutMs = 5000) const;
    ClientResult prepareUpdateQuit (int timeoutMs = 5000) const;

private:
    ClientResult performRequest (const juce::String& method,
                                 const juce::String& path,
                                 const juce::String* jsonBody,
                                 int timeoutMs) const;

    RuntimeEndpointInfo endpoint_;
};

} // namespace voxrack
