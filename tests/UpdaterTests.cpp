#include <juce_core/juce_core.h>

#include "VoxRackVersion.h"
#include "update/SemVer.h"

namespace {

class UpdaterTests final : public juce::UnitTest
{
public:
    UpdaterTests()
        : juce::UnitTest ("UpdaterTests", "Update")
    {
    }

    void runTest() override
    {
        testAppVersionMacro();
        testSemVerParsingAndComparison();
        testSemVerEdgeCasesAndFormatting();
    }

private:
    void testAppVersionMacro()
    {
        beginTest ("App version matches VOXRACK_VERSION_STRING and parses as SemVer");

        voxrack::SemVer v;
        expect (voxrack::SemVer::parse (voxrack::getAppVersion(), v));
        expectEquals (juce::String (voxrack::getAppVersion()), juce::String (VOXRACK_VERSION_STRING));
    }

    void testSemVerParsingAndComparison()
    {
        beginTest ("SemVer parsing and SemVer 2.0.0 precedence");

        voxrack::SemVer a, b;
        expect (voxrack::SemVer::parse ("v0.1.0", a) && voxrack::SemVer::parse ("0.2.0", b));
        expect (b > a);
        expect (voxrack::SemVer::parse ("V1.2.3-beta.2+build.99", a) && voxrack::SemVer::parse ("1.2.3-beta.10", b));
        expect (b > a); // numeric prerelease segment 10 > 2 per SemVer 2.0.0
        voxrack::SemVer stable;
        expect (voxrack::SemVer::parse ("1.2.3", stable));
        expect (stable > b); // stable release > prerelease of same major.minor.patch

        expect (! voxrack::SemVer::parse ("", a));
        expect (! voxrack::SemVer::parse ("v1.2", a));
        expect (! voxrack::SemVer::parse ("1.2.3.4", a));
        expect (! voxrack::SemVer::parse ("1.-2.3", a));
        expect (! voxrack::SemVer::parse ("v1.2.3-", a));
    }

    void testSemVerEdgeCasesAndFormatting()
    {
        beginTest ("SemVer edge cases, build metadata ignorance, and toString");

        voxrack::SemVer a, b;
        expect (voxrack::SemVer::parse ("  v1.2.3-rc.1+20130313144700  ", a));
        expectEquals (a.major, 1);
        expectEquals (a.minor, 2);
        expectEquals (a.patch, 3);
        expectEquals (a.prerelease, juce::String ("rc.1"));
        expectEquals (a.toString (false), juce::String ("1.2.3-rc.1"));
        expectEquals (a.toString (true), juce::String ("v1.2.3-rc.1"));

        expect (voxrack::SemVer::parse ("1.2.3-rc.1+other", b));
        expect (a == b);
        expect (! (a != b));
        expect (a <= b && a >= b);

        // Numeric < non-numeric in prerelease identifiers
        expect (voxrack::SemVer::parse ("1.0.0-1", a) && voxrack::SemVer::parse ("1.0.0-alpha", b));
        expect (a < b);

        // Fewer prerelease fields < more prerelease fields when prefix matches
        expect (voxrack::SemVer::parse ("1.0.0-alpha", a) && voxrack::SemVer::parse ("1.0.0-alpha.1", b));
        expect (a < b);

        // Invalid prerelease/build metadata and malformed numbers
        expect (! voxrack::SemVer::parse ("1.2.3+", a));
        expect (! voxrack::SemVer::parse ("1.2.3-alpha..1", a));
        expect (! voxrack::SemVer::parse ("1.2.3-alpha!", a));
        expect (! voxrack::SemVer::parse ("1.2.3+build!", a));
        expect (! voxrack::SemVer::parse ("+1.2.3", a));
        expect (! voxrack::SemVer::parse ("1.+2.3", a));
        expect (! voxrack::SemVer::parse ("1.2.3a", a));

        voxrack::SemVer plain;
        expect (voxrack::SemVer::parse ("0.1.0", plain));
        expectEquals (plain.toString (false), juce::String ("0.1.0"));
        expectEquals (plain.toString (true), juce::String ("v0.1.0"));
    }
};

static UpdaterTests updaterTests;

} // namespace
