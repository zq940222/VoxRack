#include "update/SemVer.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace voxrack {
namespace {

bool isAsciiDigit (juce::juce_wchar c) noexcept
{
    return c >= '0' && c <= '9';
}

bool isPrereleaseIdentChar (juce::juce_wchar c) noexcept
{
    return isAsciiDigit (c)
        || (c >= 'A' && c <= 'Z')
        || (c >= 'a' && c <= 'z')
        || c == '-';
}

bool isBuildMetaChar (juce::juce_wchar c) noexcept
{
    return isPrereleaseIdentChar (c) || c == '.';
}

bool isAllAsciiDigits (const juce::String& s) noexcept
{
    if (s.isEmpty())
        return false;

    for (auto it = s.begin(); ! it.isEmpty(); ++it)
    {
        if (! isAsciiDigit (*it))
            return false;
    }

    return true;
}

bool parseNonNegativeInt (const juce::String& s, int& out) noexcept
{
    if (! isAllAsciiDigits (s))
        return false;

    int value = 0;
    constexpr int maxDiv10 = std::numeric_limits<int>::max() / 10;
    constexpr int maxMod10 = std::numeric_limits<int>::max() % 10;

    for (auto it = s.begin(); ! it.isEmpty(); ++it)
    {
        const int digit = static_cast<int> (*it - '0');
        if (value > maxDiv10 || (value == maxDiv10 && digit > maxMod10))
            return false;

        value = value * 10 + digit;
    }

    out = value;
    return true;
}

bool isValidPrerelease (const juce::String& prerelease)
{
    if (prerelease.isEmpty())
        return false;

    const juce::StringArray parts = juce::StringArray::fromTokens (prerelease, ".", "");
    if (parts.isEmpty())
        return false;

    for (const auto& part : parts)
    {
        if (part.isEmpty())
            return false;

        for (auto it = part.begin(); ! it.isEmpty(); ++it)
        {
            if (! isPrereleaseIdentChar (*it))
                return false;
        }
    }

    return true;
}

bool isValidBuildMeta (const juce::String& buildMeta) noexcept
{
    if (buildMeta.isEmpty())
        return false;

    for (auto it = buildMeta.begin(); ! it.isEmpty(); ++it)
    {
        if (! isBuildMetaChar (*it))
            return false;
    }

    return true;
}

juce::String stripLeadingZeros (const juce::String& digits)
{
    int index = 0;
    const int len = digits.length();
    while (index + 1 < len && digits[index] == '0')
        ++index;

    return digits.substring (index);
}

int compareNumericStrings (const juce::String& lhs, const juce::String& rhs)
{
    const juce::String a = stripLeadingZeros (lhs);
    const juce::String b = stripLeadingZeros (rhs);

    if (a.length() != b.length())
        return a.length() < b.length() ? -1 : 1;

    const int cmp = a.compare (b);
    return cmp == 0 ? 0 : (cmp < 0 ? -1 : 1);
}

} // namespace

bool SemVer::parse (const juce::String& raw, SemVer& out) noexcept
{
    juce::String s = raw.trim();
    if (s.startsWithChar ('v') || s.startsWithChar ('V'))
        s = s.substring (1);

    if (s.isEmpty())
        return false;

    const int plusPos = s.indexOfChar ('+');
    if (plusPos >= 0)
    {
        const juce::String buildMeta = s.substring (plusPos + 1);
        if (! isValidBuildMeta (buildMeta))
            return false;

        s = s.substring (0, plusPos);
    }

    SemVer parsed;

    const int dashPos = s.indexOfChar ('-');
    if (dashPos >= 0)
    {
        parsed.prerelease = s.substring (dashPos + 1);
        if (! isValidPrerelease (parsed.prerelease))
            return false;

        s = s.substring (0, dashPos);
    }

    const juce::StringArray coreParts = juce::StringArray::fromTokens (s, ".", "");
    if (coreParts.size() != 3)
        return false;

    if (! parseNonNegativeInt (coreParts[0], parsed.major)
        || ! parseNonNegativeInt (coreParts[1], parsed.minor)
        || ! parseNonNegativeInt (coreParts[2], parsed.patch))
    {
        return false;
    }

    out = std::move (parsed);
    return true;
}

juce::String SemVer::toString (bool withLeadingV) const
{
    juce::String result;
    if (withLeadingV)
        result << 'v';

    result << major << '.' << minor << '.' << patch;

    if (prerelease.isNotEmpty())
        result << '-' << prerelease;

    return result;
}

int SemVer::compare (const SemVer& other) const noexcept
{
    if (major != other.major)
        return major < other.major ? -1 : 1;
    if (minor != other.minor)
        return minor < other.minor ? -1 : 1;
    if (patch != other.patch)
        return patch < other.patch ? -1 : 1;

    const bool lhsEmpty = prerelease.isEmpty();
    const bool rhsEmpty = other.prerelease.isEmpty();

    if (lhsEmpty && rhsEmpty)
        return 0;
    if (lhsEmpty != rhsEmpty)
        return lhsEmpty ? 1 : -1;

    const juce::StringArray lhsParts = juce::StringArray::fromTokens (prerelease, ".", "");
    const juce::StringArray rhsParts = juce::StringArray::fromTokens (other.prerelease, ".", "");
    const int commonCount = std::min (lhsParts.size(), rhsParts.size());

    for (int i = 0; i < commonCount; ++i)
    {
        const juce::String& a = lhsParts[i];
        const juce::String& b = rhsParts[i];

        const bool aIsNum = isAllAsciiDigits (a);
        const bool bIsNum = isAllAsciiDigits (b);

        if (aIsNum && bIsNum)
        {
            const int cmp = compareNumericStrings (a, b);
            if (cmp != 0)
                return cmp;
        }
        else if (aIsNum != bIsNum)
        {
            return aIsNum ? -1 : 1;
        }
        else
        {
            const int cmp = a.compare (b);
            if (cmp != 0)
                return cmp < 0 ? -1 : 1;
        }
    }

    if (lhsParts.size() != rhsParts.size())
        return lhsParts.size() < rhsParts.size() ? -1 : 1;

    return 0;
}

} // namespace voxrack
