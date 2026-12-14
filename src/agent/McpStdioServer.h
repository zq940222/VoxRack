#pragma once

#include <juce_core/juce_core.h>

#include <iosfwd>

namespace voxrack {

class McpStdioServer
{
public:
    static constexpr const char* kProtocolVersion = "2024-11-05";

    explicit McpStdioServer (const juce::File& storageDir);

    bool handleJsonRpcLine (const juce::String& requestLine, juce::String& outResponseLine);
    int runLoop (std::istream& in, std::ostream& out, std::ostream& errLog);

private:
    juce::var buildInitializeResult() const;
    juce::var buildToolsListResult() const;
    juce::var executeToolCall (const juce::String& toolName,
                               const juce::var& arguments,
                               bool& outIsProtocolInvalidParams,
                               juce::String& outProtocolError);

    juce::File storageDir_;
};

} // namespace voxrack
