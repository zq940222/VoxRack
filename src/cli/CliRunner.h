#pragma once

#include <juce_core/juce_core.h>

#include <iosfwd>

namespace voxrack {

int runCli (const juce::StringArray& args,
            const juce::File& storageDir,
            const juce::File& selfExe,
            std::istream& in,
            std::ostream& out,
            std::ostream& err);

} // namespace voxrack
