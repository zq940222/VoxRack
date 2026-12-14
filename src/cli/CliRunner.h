#pragma once

#include "update/UpdateInstaller.h"
#include "update/UpdateManager.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <iosfwd>
#include <memory>
#include <optional>

namespace voxrack {

struct CliUpdateHooks
{
    std::shared_ptr<HttpTransport> transport;
    std::function<bool (const SwapPlan&, juce::String&)> launchSwapOverride;
    std::function<void (const juce::File&)> revealPackageOverride;
    std::optional<UpdatePlatform> platformOverride;
    juce::String latestReleaseApiUrlOverride;
};

int runCli (const juce::StringArray& args,
            const juce::File& storageDir,
            const juce::File& selfExe,
            std::istream& in,
            std::ostream& out,
            std::ostream& err,
            const CliUpdateHooks* updateHooks = nullptr);

} // namespace voxrack
