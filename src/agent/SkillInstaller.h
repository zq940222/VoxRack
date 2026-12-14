#pragma once

#include <juce_core/juce_core.h>

namespace voxrack {

class SkillInstaller
{
public:
    static juce::String renderSkillMarkdown (const juce::File& cliExecutable);
    static juce::String renderMcpConfigJson (const juce::File& cliExecutable);

    static bool installSkillToDir (const juce::File& skillsRootDir,
                                   const juce::File& cliExecutable,
                                   juce::File& outSkillFile,
                                   juce::String& errorOut);

    static juce::Array<juce::File> installToStandardAgentDirs (const juce::String& target,
                                                               const juce::File& cliExecutable,
                                                               juce::StringArray& errorsOut);
};

} // namespace voxrack
