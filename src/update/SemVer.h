#pragma once

#include <juce_core/juce_core.h>

namespace voxrack {

struct SemVer
{
    int major = 0;
    int minor = 0;
    int patch = 0;
    juce::String prerelease; // empty for stable release; e.g. "beta.1" for "0.2.0-beta.1"

    static bool parse (const juce::String& raw, SemVer& out) noexcept;
    juce::String toString (bool withLeadingV = false) const;
    int compare (const SemVer& other) const noexcept;

    bool operator== (const SemVer& other) const noexcept { return compare (other) == 0; }
    bool operator!= (const SemVer& other) const noexcept { return compare (other) != 0; }
    bool operator<  (const SemVer& other) const noexcept { return compare (other) <  0; }
    bool operator<= (const SemVer& other) const noexcept { return compare (other) <= 0; }
    bool operator>  (const SemVer& other) const noexcept { return compare (other) >  0; }
    bool operator>= (const SemVer& other) const noexcept { return compare (other) >= 0; }
};

} // namespace voxrack
