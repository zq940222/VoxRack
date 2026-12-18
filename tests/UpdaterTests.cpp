#include <juce_core/juce_core.h>
#include <juce_cryptography/juce_cryptography.h>
#include <juce_events/juce_events.h>

#include "VoxRackVersion.h"
#include "agent/LocalControlClient.h"
#include "agent/LocalControlServer.h"
#include "audio/VoxRackEngine.h"
#include "cli/CliRunner.h"
#include "state/SceneManager.h"
#include "update/SemVer.h"
#include "update/UpdateInstaller.h"
#include "update/UpdateManager.h"

#include <atomic>
#include <cstring>
#include <map>
#include <sstream>
#include <thread>
#include <utility>
#include <vector>

#if JUCE_MAC
 #include <CoreFoundation/CoreFoundation.h>
#elif JUCE_WINDOWS
 #include <windows.h>
#endif

#if ! JUCE_WINDOWS
 #include <sys/stat.h>
 #include <unistd.h>
#endif

namespace {

struct ScriptedHopResponse
{
    int statusCode = 200;
    juce::StringPairArray headers;
    std::vector<juce::String> chunks;
    std::vector<juce::MemoryBlock> binaryChunks;
    juce::int64 advertisedContentLength = -1;
    bool triggerCancelAfterFirstChunk = false;
    bool transportFailure = false;
    juce::String transportError;
};

class MockHttpTransport final : public voxrack::HttpTransport
{
public:
    void setResponse (const juce::String& url, ScriptedHopResponse response)
    {
        responses_[url].push_back (std::move (response));
    }

    bool getSingleHop (const juce::String& url,
                       std::atomic<bool>& cancelFlag,
                       int& outStatusCode,
                       juce::StringPairArray& outHeaders,
                       const ChunkCallback& onChunk,
                       juce::String& errorOut) override
    {
        requestedUrls.add (url);

        if (cancelFlag.load (std::memory_order_acquire))
        {
            errorOut = "Cancelled";
            return false;
        }

        auto it = responses_.find (url);
        if (it == responses_.end() || it->second.empty())
        {
            outStatusCode = 404;
            errorOut = "No scripted response for " + url;
            return true;
        }

        ScriptedHopResponse hop = std::move (it->second.front());
        it->second.erase (it->second.begin());

        if (hop.transportFailure)
        {
            errorOut = hop.transportError.isNotEmpty() ? hop.transportError : "Simulated transport failure";
            return false;
        }

        outStatusCode = hop.statusCode;
        outHeaders = hop.headers;

        juce::int64 totalBytes = hop.advertisedContentLength;
        if (totalBytes < 0)
        {
            totalBytes = 0;
            if (! hop.binaryChunks.empty())
            {
                for (const auto& b : hop.binaryChunks)
                    totalBytes += static_cast<juce::int64> (b.getSize());
            }
            else
            {
                for (const auto& c : hop.chunks)
                    totalBytes += static_cast<juce::int64> (c.getNumBytesAsUTF8());
            }
        }

        if (! hop.binaryChunks.empty())
        {
            for (size_t i = 0; i < hop.binaryChunks.size(); ++i)
            {
                const auto& block = hop.binaryChunks[i];
                if (onChunk && ! onChunk (block.getData(), block.getSize(), totalBytes))
                {
                    if (errorOut.isEmpty())
                        errorOut = "Consumer aborted";
                    return false;
                }

                if (hop.triggerCancelAfterFirstChunk && i == 0)
                    cancelFlag.store (true, std::memory_order_release);
            }

            return true;
        }

        for (size_t i = 0; i < hop.chunks.size(); ++i)
        {
            const auto& chunk = hop.chunks[i];
            const char* raw = chunk.toRawUTF8();
            const size_t len = chunk.getNumBytesAsUTF8();

            if (onChunk && ! onChunk (raw, len, totalBytes))
            {
                if (errorOut.isEmpty())
                    errorOut = "Consumer aborted";
                return false;
            }

            if (hop.triggerCancelAfterFirstChunk && i == 0)
                cancelFlag.store (true, std::memory_order_release);
        }

        return true;
    }

    juce::StringArray requestedUrls;

private:
    std::map<juce::String, std::vector<ScriptedHopResponse>> responses_;
};

juce::String makeReleaseJsonWithDigests (const juce::String& macDigestField,
                                         const juce::String& winDigestField,
                                         const juce::String& sumsUrl = {},
                                         bool draft = false,
                                         bool prerelease = false,
                                         const juce::String& tagName = "v0.2.0")
{
    auto* root = new juce::DynamicObject();
    root->setProperty ("tag_name", tagName);
    root->setProperty ("name", "VoxRack " + tagName);
    root->setProperty ("body", "Release notes for " + tagName);
    root->setProperty ("html_url", "https://github.com/zq940222/VoxRack/releases/tag/" + tagName);
    root->setProperty ("published_at", "2026-12-14T12:00:00Z");
    root->setProperty ("draft", draft);
    root->setProperty ("prerelease", prerelease);

    juce::Array<juce::var> assets;

    auto* macAsset = new juce::DynamicObject();
    macAsset->setProperty ("name", "VoxRack-macOS.dmg");
    macAsset->setProperty ("browser_download_url",
                           "https://github.com/zq940222/VoxRack/releases/download/" + tagName + "/VoxRack-macOS.dmg");
    macAsset->setProperty ("size", static_cast<juce::int64> (1024));
    if (macDigestField.isNotEmpty())
        macAsset->setProperty ("digest", macDigestField);
    assets.add (juce::var (macAsset));

    auto* winAsset = new juce::DynamicObject();
    winAsset->setProperty ("name", "VoxRack-Windows-x64.zip");
    winAsset->setProperty ("browser_download_url",
                           "https://github.com/zq940222/VoxRack/releases/download/" + tagName + "/VoxRack-Windows-x64.zip");
    winAsset->setProperty ("size", static_cast<juce::int64> (2048));
    if (winDigestField.isNotEmpty())
        winAsset->setProperty ("digest", winDigestField);
    assets.add (juce::var (winAsset));

    if (sumsUrl.isNotEmpty())
    {
        auto* sumsAsset = new juce::DynamicObject();
        sumsAsset->setProperty ("name", "SHA256SUMS.txt");
        sumsAsset->setProperty ("browser_download_url", sumsUrl);
        sumsAsset->setProperty ("size", static_cast<juce::int64> (256));
        assets.add (juce::var (sumsAsset));
    }

    root->setProperty ("assets", juce::var (assets));
    return juce::JSON::toString (juce::var (root), true);
}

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
        testTrustedGitHubUrlAllowlist();
        testRedirectAllowlistAndHopLimit();
        testSha256HelpersAndSumsParsing();
        testReleaseJsonAndDualSourceSha256();
        testStreamingDownloadVerificationAndCancellation();
        testUpdaterSettingsRoundTrip();
        testInstallTargetInspectionAndReadOnlyFallback();
        testWindowsZipStagingAndZipSlipDefense();
        testMacOsStagingAndPosixSwapRollback();
        testWindowsNativeUpdate();
        testPrepareUpdateQuitRecordingGuardAndSuccess();
        testCliUpdateCheckAndPromptModes();
        testCliUpdateEndToEndStagingAndQuitCoordination();
        testUiSettingsAndMessageThreadQuitCoordination();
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

    void testTrustedGitHubUrlAllowlist()
    {
        beginTest ("Trusted GitHub HTTPS URL allowlist rejects downgrades, userinfo, non-443 ports, and unlisted hosts");

        expect (voxrack::UpdateManager::isTrustedGitHubHttpsUrl (
            "https://api.github.com/repos/zq940222/VoxRack/releases/latest"));
        expect (voxrack::UpdateManager::isTrustedGitHubHttpsUrl (
            "https://objects.githubusercontent.com/github-production-release-asset/123?X-Amz=1"));
        expect (voxrack::UpdateManager::isTrustedGitHubHttpsUrl (
            "https://github.com/zq940222/VoxRack/releases/download/v0.2.0/VoxRack-macOS.dmg"));
        expect (voxrack::UpdateManager::isTrustedGitHubHttpsUrl (
            "https://release-assets.githubusercontent.com/assets/123"));
        expect (voxrack::UpdateManager::isTrustedGitHubHttpsUrl (
            "https://github-releases.githubusercontent.com/assets/123"));
        expect (voxrack::UpdateManager::isTrustedGitHubHttpsUrl (
            "https://API.GITHUB.COM:443/repos/zq940222/VoxRack/releases/latest"));

        expect (! voxrack::UpdateManager::isTrustedGitHubHttpsUrl (
            "http://api.github.com/repos/zq940222/VoxRack/releases/latest"));
        expect (! voxrack::UpdateManager::isTrustedGitHubHttpsUrl (
            "https://api.github.com@evil.example.com/x"));
        expect (! voxrack::UpdateManager::isTrustedGitHubHttpsUrl (
            "https://api.github.com:8443/x"));
        expect (! voxrack::UpdateManager::isTrustedGitHubHttpsUrl (
            "https://raw.githubusercontent.com/someone/repo/main/x"));
        expect (! voxrack::UpdateManager::isTrustedGitHubHttpsUrl (
            "https://api.github.com.evil.com/x"));
        expect (! voxrack::UpdateManager::isTrustedGitHubHttpsUrl (
            "https://api.github.com\\@evil.example.com/x"));
        expect (! voxrack::UpdateManager::isTrustedGitHubHttpsUrl (
            "https://api.github.com:/x"));
        expect (! voxrack::UpdateManager::isTrustedGitHubHttpsUrl (
            "https://api.github.com/has space"));
        expect (! voxrack::UpdateManager::isTrustedGitHubHttpsUrl (""));
        expect (! voxrack::UpdateManager::isTrustedGitHubHttpsUrl ("https://"));
    }

    void testRedirectAllowlistAndHopLimit()
    {
        beginTest ("Redirect poisoning and >5 redirect hops fail before touching evil host or leaving files");

        const juce::File tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("voxrack_update_redirect_test_" + juce::Uuid().toString());
        expect (tempDir.createDirectory());

        const juce::String kPayload = "abc";
        const juce::String kPayloadSha = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";

        // 1. Redirect to unlisted host must be aborted before contacting evil host
        {
            auto transport = std::make_shared<MockHttpTransport>();
            const juce::String startUrl = "https://github.com/zq940222/VoxRack/releases/download/v0.2.0/VoxRack-macOS.dmg";
            const juce::String evilUrl = "https://evil.example.com/VoxRack-macOS.dmg";

            ScriptedHopResponse redirectHop;
            redirectHop.statusCode = 302;
            redirectHop.headers.set ("Location", evilUrl);
            redirectHop.chunks = { "Redirecting to evil" };
            transport->setResponse (startUrl, std::move (redirectHop));

            voxrack::UpdateManager manager (transport);
            voxrack::ReleaseAssetInfo asset { "VoxRack-macOS.dmg", startUrl, 3, kPayloadSha };
            const juce::File dest = tempDir.getChildFile ("evil_redirect.dmg");
            const juce::File part = tempDir.getChildFile ("evil_redirect.dmg.part");

            std::atomic<bool> cancelFlag { false };
            juce::String error;
            expect (! manager.downloadAndVerifyAssetSync (asset, dest, cancelFlag, nullptr, error));
            expect (error.isNotEmpty());
            expectEquals (transport->requestedUrls.size(), 1);
            expect (! transport->requestedUrls.contains (evilUrl));
            expect (! dest.exists());
            expect (! part.exists());
        }

        // 1b. Protocol-relative redirect (//evil.example.com/...) must also be rejected
        {
            auto transport = std::make_shared<MockHttpTransport>();
            const juce::String startUrl = "https://github.com/zq940222/VoxRack/releases/download/v0.2.0/VoxRack-macOS.dmg";

            ScriptedHopResponse redirectHop;
            redirectHop.statusCode = 302;
            redirectHop.headers.set ("Location", "//evil.example.com/VoxRack-macOS.dmg");
            transport->setResponse (startUrl, std::move (redirectHop));

            voxrack::UpdateManager manager (transport);
            voxrack::ReleaseAssetInfo asset { "VoxRack-macOS.dmg", startUrl, 3, kPayloadSha };
            const juce::File dest = tempDir.getChildFile ("proto_rel_redirect.dmg");

            std::atomic<bool> cancelFlag { false };
            juce::String error;
            expect (! manager.downloadAndVerifyAssetSync (asset, dest, cancelFlag, nullptr, error));
            expectEquals (transport->requestedUrls.size(), 1);
            expect (! dest.exists());
        }

        // 2. Redirect loop exceeding kMaxRedirects (5) must fail cleanly
        {
            auto transport = std::make_shared<MockHttpTransport>();
            const juce::String baseUrl = "https://github.com/zq940222/VoxRack/releases/download/v0.2.0/hop";

            for (int i = 0; i <= voxrack::UpdateManager::kMaxRedirects + 2; ++i)
            {
                ScriptedHopResponse hop;
                hop.statusCode = 302;
                hop.headers.set ("Location", baseUrl + juce::String (i + 1));
                transport->setResponse (baseUrl + juce::String (i), std::move (hop));
            }

            voxrack::UpdateManager manager (transport);
            voxrack::ReleaseAssetInfo asset { "VoxRack-macOS.dmg", baseUrl + "0", 3, kPayloadSha };
            const juce::File dest = tempDir.getChildFile ("loop_redirect.dmg");
            const juce::File part = tempDir.getChildFile ("loop_redirect.dmg.part");

            std::atomic<bool> cancelFlag { false };
            juce::String error;
            expect (! manager.downloadAndVerifyAssetSync (asset, dest, cancelFlag, nullptr, error));
            expect (error.isNotEmpty());
            expectEquals (transport->requestedUrls.size(), voxrack::UpdateManager::kMaxRedirects + 1);
            expect (! dest.exists());
            expect (! part.exists());
        }

        // 3. Valid redirects (lowercase location + root-relative path + 302 body ignored) succeed
        {
            auto transport = std::make_shared<MockHttpTransport>();
            const juce::String hop0Url = "https://github.com/zq940222/VoxRack/releases/download/v0.2.0/VoxRack-macOS.dmg";
            const juce::String hop1Url = "https://github.com/cdn-redirect/VoxRack-macOS.dmg";
            const juce::String hop2Url = "https://objects.githubusercontent.com/asset/123?X-Amz=1";

            ScriptedHopResponse hop0;
            hop0.statusCode = 302;
            hop0.headers.set ("location", "/cdn-redirect/VoxRack-macOS.dmg");
            hop0.chunks = { "IGNORED_REDIRECT_BODY" };
            transport->setResponse (hop0Url, std::move (hop0));

            ScriptedHopResponse hop1;
            hop1.statusCode = 307;
            hop1.headers.set ("LOCATION", hop2Url);
            transport->setResponse (hop1Url, std::move (hop1));

            ScriptedHopResponse hop2;
            hop2.statusCode = 200;
            hop2.chunks = { kPayload };
            transport->setResponse (hop2Url, std::move (hop2));

            voxrack::UpdateManager manager (transport);
            voxrack::ReleaseAssetInfo asset { "VoxRack-macOS.dmg", hop0Url, 3, kPayloadSha };
            const juce::File dest = tempDir.getChildFile ("valid_redirect.dmg");
            const juce::File part = tempDir.getChildFile ("valid_redirect.dmg.part");

            std::atomic<bool> cancelFlag { false };
            juce::String error;
            expect (manager.downloadAndVerifyAssetSync (asset, dest, cancelFlag, nullptr, error), error);
            expectEquals (dest.loadFileAsString(), kPayload);
            expect (! part.exists());
        }

        tempDir.deleteRecursively();
    }

    void testSha256HelpersAndSumsParsing()
    {
        beginTest ("SHA-256 validation, file hashing, and SHA256SUMS.txt parsing");

        const juce::String abcSha = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
        const juce::String abcShaUpper = "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD";
        const juce::String winSha = "b94d27b9934d3e08a52e52d7da7dabfac484efe37a5380ee9088f7ace2efcde9";

        expect (voxrack::UpdateManager::isValidSha256Hex (abcSha));
        expect (voxrack::UpdateManager::isValidSha256Hex (abcShaUpper));
        expect (! voxrack::UpdateManager::isValidSha256Hex (abcSha.dropLastCharacters (1)));
        expect (! voxrack::UpdateManager::isValidSha256Hex (abcSha + "0"));
        expect (! voxrack::UpdateManager::isValidSha256Hex (abcSha.dropLastCharacters (1) + "g"));

        const juce::String sumsText =
            "# comment line\n"
            + abcShaUpper + "  VoxRack-macOS.dmg\r\n"
            + winSha + " *release-assets/VoxRack-Windows-x64.zip\n";

        expectEquals (voxrack::UpdateManager::parseSha256SumsForAsset (sumsText, "VoxRack-macOS.dmg"), abcSha);
        expectEquals (voxrack::UpdateManager::parseSha256SumsForAsset (sumsText, "VoxRack-Windows-x64.zip"), winSha);
        expectEquals (voxrack::UpdateManager::parseSha256SumsForAsset (sumsText, "missing.dmg"), juce::String());

        const juce::File tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("voxrack_sha256_test_" + juce::Uuid().toString());
        expect (tempDir.createDirectory());

        const juce::File missingFile = tempDir.getChildFile ("does_not_exist.bin");
        expectEquals (voxrack::UpdateManager::computeFileSha256Hex (missingFile), juce::String());

        const juce::File abcFile = tempDir.getChildFile ("abc.bin");
        expect (abcFile.replaceWithData ("abc", 3));
        expectEquals (voxrack::UpdateManager::computeFileSha256Hex (abcFile), abcSha);

        // Multi-chunk (>64 KB) buffered SHA-256 hash matches in-memory SHA-256
        {
            juce::MemoryBlock largeData (200 * 1024, false);
            auto* bytes = static_cast<juce::uint8*> (largeData.getData());
            for (size_t i = 0; i < largeData.getSize(); ++i)
                bytes[i] = static_cast<juce::uint8> ((i * 131u + 17u) & 0xFFu);

            const juce::String expectedLargeSha =
                juce::SHA256 (largeData.getData(), largeData.getSize()).toHexString().toLowerCase();
            const juce::File largeFile = tempDir.getChildFile ("large_200k.bin");
            expect (largeFile.replaceWithData (largeData.getData(), largeData.getSize()));
            expectEquals (voxrack::UpdateManager::computeFileSha256Hex (largeFile), expectedLargeSha);
        }

        tempDir.deleteRecursively();
    }

    void testReleaseJsonAndDualSourceSha256()
    {
        beginTest ("GitHub release JSON parsing and dual-source SHA-256 verification gate");

        const juce::String macSha = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
        const juce::String winSha = "b94d27b9934d3e08a52e52d7da7dabfac484efe37a5380ee9088f7ace2efcde9";
        const juce::String sumsUrl = "https://github.com/zq940222/VoxRack/releases/download/v0.2.0/SHA256SUMS.txt";

        beginTest ("Cloudflare manifest and verified package, with GitHub fallback");
        {
            auto transport = std::make_shared<MockHttpTransport>();
            const juce::String origin = "https://mirror.example";
            const auto manifest = origin + "/downloads/latest.json";
            const auto mirror = origin + "/downloads/v0.2.0/VoxRack-macOS.dmg";
            const juce::String github = "https://github.com/zq940222/VoxRack/releases/download/v0.2.0/VoxRack-macOS.dmg";
            ScriptedHopResponse response;
            response.chunks = { makeReleaseJsonWithDigests ("sha256:" + macSha, "sha256:" + winSha) };
            transport->setResponse (manifest, response);
            voxrack::UpdateManager manager (transport, voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, origin);
            std::atomic<bool> cancel { false };
            auto update = manager.checkForUpdatesSync (cancel, voxrack::UpdatePlatform::MacOS, "0.1.0");
            expect (update.ok && update.hasVerifiedDigest);
            expectEquals (transport->requestedUrls.size(), 1);
            expectEquals (transport->requestedUrls[0], manifest);
            update.asset.sizeBytes = 3;
            ScriptedHopResponse package;
            package.chunks = { "abc" };
            transport->setResponse (mirror, package);
            juce::TemporaryFile file;
            juce::String error;
            expect (manager.downloadAndVerifyAssetSync (update.asset, file.getFile(), cancel, {}, error), error);
            expectEquals (file.getFile().loadFileAsString(), juce::String ("abc"));
            expectEquals (transport->requestedUrls[transport->requestedUrls.size() - 1], mirror);
            transport->setResponse (voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, response);
            expect (manager.checkForUpdatesSync (cancel, voxrack::UpdatePlatform::MacOS, "0.1.0").ok);
            transport->setResponse (github, package);
            expect (manager.downloadAndVerifyAssetSync (update.asset, file.getFile(), cancel, {}, error), error);
            expectEquals (transport->requestedUrls[transport->requestedUrls.size() - 1], github);
        }

        beginTest ("GitHub release JSON digest fields");
        // Case A: assets[].digest present
        {
            auto transport = std::make_shared<MockHttpTransport>();
            ScriptedHopResponse apiResp;
            apiResp.statusCode = 200;
            apiResp.chunks = { makeReleaseJsonWithDigests ("sha256:" + macSha, "sha256:" + winSha, sumsUrl) };
            transport->setResponse (voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, std::move (apiResp));

            voxrack::UpdateManager manager (transport);
            std::atomic<bool> cancelFlag { false };

            const auto macResult = manager.checkForUpdatesSync (cancelFlag, voxrack::UpdatePlatform::MacOS, "0.1.0");
            expect (macResult.ok, macResult.error);
            expect (macResult.updateAvailable);
            expect (macResult.hasVerifiedDigest);
            expectEquals (macResult.latestVersion, juce::String ("0.2.0"));
            expectEquals (macResult.tagName, juce::String ("v0.2.0"));
            expectEquals (macResult.asset.name, juce::String ("VoxRack-macOS.dmg"));
            expectEquals (macResult.asset.sha256Hex, macSha);
            expectEquals (transport->requestedUrls.size(), 1); // no extra fetch for SHA256SUMS.txt needed

            ScriptedHopResponse apiRespWin;
            apiRespWin.statusCode = 200;
            apiRespWin.chunks = { makeReleaseJsonWithDigests ("sha256:" + macSha, "sha256:" + winSha, sumsUrl) };
            transport->setResponse (voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, std::move (apiRespWin));

            const auto winResult = manager.checkForUpdatesSync (cancelFlag, voxrack::UpdatePlatform::WindowsX64, "0.1.0");
            expect (winResult.ok, winResult.error);
            expect (winResult.updateAvailable);
            expect (winResult.hasVerifiedDigest);
            expectEquals (winResult.asset.name, juce::String ("VoxRack-Windows-x64.zip"));
            expectEquals (winResult.asset.sha256Hex, winSha);
        }

        // Case A2: draft and prerelease releases are ignored
        {
            auto transport = std::make_shared<MockHttpTransport>();

            ScriptedHopResponse draftResp;
            draftResp.statusCode = 200;
            draftResp.chunks = { makeReleaseJsonWithDigests ("sha256:" + macSha, "sha256:" + winSha, {}, true, false) };
            transport->setResponse (voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, std::move (draftResp));

            voxrack::UpdateManager manager (transport);
            std::atomic<bool> cancelFlag { false };
            const auto draftResult = manager.checkForUpdatesSync (cancelFlag, voxrack::UpdatePlatform::MacOS, "0.1.0");
            expect (draftResult.ok, draftResult.error);
            expect (! draftResult.updateAvailable);

            ScriptedHopResponse preResp;
            preResp.statusCode = 200;
            preResp.chunks = { makeReleaseJsonWithDigests ("sha256:" + macSha, "sha256:" + winSha, {}, false, true, "v0.2.0-beta.1") };
            transport->setResponse (voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, std::move (preResp));

            const auto preResult = manager.checkForUpdatesSync (cancelFlag, voxrack::UpdatePlatform::MacOS, "0.1.0");
            expect (preResult.ok, preResult.error);
            expect (! preResult.updateAvailable);
        }

        // Case B: assets[].digest absent, fallback to SHA256SUMS.txt
        {
            auto transport = std::make_shared<MockHttpTransport>();
            ScriptedHopResponse apiResp;
            apiResp.statusCode = 200;
            apiResp.chunks = { makeReleaseJsonWithDigests ({}, {}, sumsUrl) };
            transport->setResponse (voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, std::move (apiResp));

            ScriptedHopResponse sumsResp;
            sumsResp.statusCode = 200;
            sumsResp.chunks = {
                macSha + "  VoxRack-macOS.dmg\n" + winSha + " *release-assets/VoxRack-Windows-x64.zip\n"
            };
            transport->setResponse (sumsUrl, std::move (sumsResp));

            voxrack::UpdateManager manager (transport);
            std::atomic<bool> cancelFlag { false };
            const auto result = manager.checkForUpdatesSync (cancelFlag, voxrack::UpdatePlatform::MacOS, "0.1.0");
            expect (result.ok, result.error);
            expect (result.updateAvailable);
            expect (result.hasVerifiedDigest);
            expectEquals (result.asset.sha256Hex, macSha);
            expectEquals (transport->requestedUrls.size(), 2);

            // Also verify "*release-assets/..." entry for WindowsX64
            ScriptedHopResponse apiResp2;
            apiResp2.statusCode = 200;
            apiResp2.chunks = { makeReleaseJsonWithDigests ({}, {}, sumsUrl) };
            transport->setResponse (voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, std::move (apiResp2));

            ScriptedHopResponse sumsResp2;
            sumsResp2.statusCode = 200;
            sumsResp2.chunks = {
                macSha + "  VoxRack-macOS.dmg\n" + winSha + " *release-assets/VoxRack-Windows-x64.zip\n"
            };
            transport->setResponse (sumsUrl, std::move (sumsResp2));

            const auto winResult = manager.checkForUpdatesSync (cancelFlag, voxrack::UpdatePlatform::WindowsX64, "0.1.0");
            expect (winResult.ok, winResult.error);
            expect (winResult.hasVerifiedDigest);
            expectEquals (winResult.asset.sha256Hex, winSha);
        }

        // Case C: neither digest nor SHA256SUMS.txt => downloadAndVerifyAssetSync refuses unless manual override
        {
            auto transport = std::make_shared<MockHttpTransport>();
            ScriptedHopResponse apiResp;
            apiResp.statusCode = 200;
            apiResp.chunks = { makeReleaseJsonWithDigests ({}, {}, {}) };
            transport->setResponse (voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, std::move (apiResp));

            voxrack::UpdateManager manager (transport);
            std::atomic<bool> cancelFlag { false };
            const auto result = manager.checkForUpdatesSync (cancelFlag, voxrack::UpdatePlatform::MacOS, "0.1.0");
            expect (result.ok, result.error);
            expect (result.updateAvailable);
            expect (! result.hasVerifiedDigest);
            expect (result.asset.sha256Hex.isEmpty());

            const juce::File tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                .getChildFile ("voxrack_unverified_gate_test_" + juce::Uuid().toString());
            expect (tempDir.createDirectory());
            const juce::File dest = tempDir.getChildFile ("VoxRack-macOS.dmg");

            const int requestsBeforeDownload = transport->requestedUrls.size();
            juce::String error;
            expect (! manager.downloadAndVerifyAssetSync (result.asset, dest, cancelFlag, nullptr, error, false));
            expect (error.isNotEmpty());
            expectEquals (transport->requestedUrls.size(), requestsBeforeDownload);
            expect (! dest.exists());

            // With allowUnverifiedManualDownload = true, download proceeds
            ScriptedHopResponse assetResp;
            assetResp.statusCode = 200;
            assetResp.chunks = { "manual-dmg-bytes" };
            transport->setResponse (result.asset.downloadUrl, std::move (assetResp));

            voxrack::ReleaseAssetInfo manualAsset = result.asset;
            manualAsset.sizeBytes = 16;
            expect (manager.downloadAndVerifyAssetSync (manualAsset, dest, cancelFlag, nullptr, error, true), error);
            expectEquals (dest.loadFileAsString(), juce::String ("manual-dmg-bytes"));

            tempDir.deleteRecursively();
        }

        // Case D: up-to-date version, invalid JSON, API error message, and untrusted asset URL
        {
            const auto upToDate = voxrack::UpdateManager::parseGitHubReleaseJson (
                makeReleaseJsonWithDigests ("sha256:" + macSha, "sha256:" + winSha, {}, false, false, "v0.2.0"),
                "0.2.0",
                voxrack::UpdatePlatform::MacOS);
            expect (upToDate.ok, upToDate.error);
            expect (! upToDate.updateAvailable);

            const auto invalidJson = voxrack::UpdateManager::parseGitHubReleaseJson (
                "{not-json",
                "0.1.0",
                voxrack::UpdatePlatform::MacOS);
            expect (! invalidJson.ok);
            expect (invalidJson.error.isNotEmpty());

            const auto apiErr = voxrack::UpdateManager::parseGitHubReleaseJson (
                "{\"message\":\"API rate limit exceeded\"}",
                "0.1.0",
                voxrack::UpdatePlatform::MacOS);
            expect (! apiErr.ok);
            expect (apiErr.error.contains ("API rate limit exceeded"));

            const juce::String untrustedJson =
                "{\"tag_name\":\"v0.2.0\",\"draft\":false,\"prerelease\":false,\"assets\":["
                "{\"name\":\"VoxRack-macOS.dmg\",\"browser_download_url\":\"http://github.com/evil.dmg\",\"size\":10,"
                "\"digest\":\"sha256:" + macSha + "\"}]}";
            const auto untrustedRes = voxrack::UpdateManager::parseGitHubReleaseJson (
                untrustedJson,
                "0.1.0",
                voxrack::UpdatePlatform::MacOS);
            expect (! untrustedRes.ok);
            expect (! untrustedRes.updateAvailable);

            // Out-of-range double asset sizes must not overflow int64_t (fallback to 0)
            const juce::String hugeSizeJson =
                "{\"tag_name\":\"v0.2.0\",\"draft\":false,\"prerelease\":false,\"assets\":["
                "{\"name\":\"VoxRack-macOS.dmg\",\"browser_download_url\":\"https://github.com/zq940222/VoxRack/releases/download/v0.2.0/VoxRack-macOS.dmg\","
                "\"size\":1e30,\"digest\":\"sha256:" + macSha + "\"}]}";
            const auto hugeSizeRes = voxrack::UpdateManager::parseGitHubReleaseJson (
                hugeSizeJson,
                "0.1.0",
                voxrack::UpdatePlatform::MacOS);
            expect (hugeSizeRes.ok, hugeSizeRes.error);
            expectEquals (hugeSizeRes.asset.sizeBytes, static_cast<juce::int64> (0));

            const juce::String boundarySizeJson =
                "{\"tag_name\":\"v0.2.0\",\"draft\":false,\"prerelease\":false,\"assets\":["
                "{\"name\":\"VoxRack-macOS.dmg\",\"browser_download_url\":\"https://github.com/zq940222/VoxRack/releases/download/v0.2.0/VoxRack-macOS.dmg\","
                "\"size\":9223372036854775808.0,\"digest\":\"sha256:" + macSha + "\"}]}";
            const auto boundarySizeRes = voxrack::UpdateManager::parseGitHubReleaseJson (
                boundarySizeJson,
                "0.1.0",
                voxrack::UpdatePlatform::MacOS);
            expect (boundarySizeRes.ok, boundarySizeRes.error);
            expectEquals (boundarySizeRes.asset.sizeBytes, static_cast<juce::int64> (0));
        }
    }

    void testStreamingDownloadVerificationAndCancellation()
    {
        beginTest ("Streaming .part download, SHA-256 mismatch cleanup, and mid-chunk cancellation");

        const juce::File tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("voxrack_stream_download_test_" + juce::Uuid().toString());
        expect (tempDir.createDirectory());

        const juce::String assetUrl = "https://objects.githubusercontent.com/voxrack/VoxRack-macOS.dmg";
        const juce::String expectedPayload = "hello world";
        const juce::String expectedSha = "b94d27b9934d3e08a52e52d7da7dabfac484efe37a5380ee9088f7ace2efcde9";

        // 1. Matching SHA-256 streams across chunks, notifies progress, promotes .part -> dest
        {
            auto transport = std::make_shared<MockHttpTransport>();
            ScriptedHopResponse resp;
            resp.statusCode = 200;
            resp.chunks = { "hello ", "world" };
            transport->setResponse (assetUrl, std::move (resp));

            voxrack::UpdateManager manager (transport);
            voxrack::ReleaseAssetInfo asset { "VoxRack-macOS.dmg", assetUrl, 11, expectedSha };
            const juce::File dest = tempDir.getChildFile ("good.dmg");
            const juce::File part = tempDir.getChildFile ("good.dmg.part");

            std::vector<std::pair<juce::int64, juce::int64>> progressCalls;
            std::atomic<bool> cancelFlag { false };
            juce::String error;

            expect (manager.downloadAndVerifyAssetSync (
                asset,
                dest,
                cancelFlag,
                [&progressCalls] (juce::int64 downloaded, juce::int64 total)
                {
                    progressCalls.emplace_back (downloaded, total);
                },
                error), error);

            expect (dest.existsAsFile());
            expectEquals (dest.loadFileAsString(), expectedPayload);
            expect (! part.exists());
            expectEquals (static_cast<int> (progressCalls.size()), 2);
            if (! progressCalls.empty())
            {
                expectEquals (progressCalls.back().first, static_cast<juce::int64> (11));
                expectEquals (progressCalls.back().second, static_cast<juce::int64> (11));
            }
        }

        // 2. Corrupted byte fails SHA-256 check, deletes .part, and leaves pre-existing dest untouched
        {
            auto transport = std::make_shared<MockHttpTransport>();
            ScriptedHopResponse resp;
            resp.statusCode = 200;
            resp.chunks = { "hello ", "worlD" }; // single-byte corruption
            transport->setResponse (assetUrl, std::move (resp));

            voxrack::UpdateManager manager (transport);
            voxrack::ReleaseAssetInfo asset { "VoxRack-macOS.dmg", assetUrl, 11, expectedSha };
            const juce::File dest = tempDir.getChildFile ("existing.dmg");
            const juce::File part = tempDir.getChildFile ("existing.dmg.part");
            expect (dest.replaceWithText ("PREVIOUS_GOOD_INSTALLER"));

            std::atomic<bool> cancelFlag { false };
            juce::String error;
            expect (! manager.downloadAndVerifyAssetSync (asset, dest, cancelFlag, nullptr, error));
            expect (error.isNotEmpty());
            expect (! part.exists());
            expectEquals (dest.loadFileAsString(), juce::String ("PREVIOUS_GOOD_INSTALLER"));
        }

        // 3. Cancellation mid-chunk aborts immediately and deletes .part
        {
            auto transport = std::make_shared<MockHttpTransport>();
            ScriptedHopResponse resp;
            resp.statusCode = 200;
            resp.chunks = { "hello ", "world" };
            resp.triggerCancelAfterFirstChunk = true;
            transport->setResponse (assetUrl, std::move (resp));

            voxrack::UpdateManager manager (transport);
            voxrack::ReleaseAssetInfo asset { "VoxRack-macOS.dmg", assetUrl, 11, expectedSha };
            const juce::File dest = tempDir.getChildFile ("cancelled.dmg");
            const juce::File part = tempDir.getChildFile ("cancelled.dmg.part");

            std::atomic<bool> cancelFlag { false };
            juce::String error;
            expect (! manager.downloadAndVerifyAssetSync (asset, dest, cancelFlag, nullptr, error));
            expect (error.isNotEmpty());
            expect (! dest.exists());
            expect (! part.exists());
        }

        // 4. HTTP 404 leaves existing dest untouched and creates no .part file
        {
            auto transport = std::make_shared<MockHttpTransport>();
            ScriptedHopResponse resp;
            resp.statusCode = 404;
            resp.chunks = { "Not Found" };
            transport->setResponse (assetUrl, std::move (resp));

            voxrack::UpdateManager manager (transport);
            voxrack::ReleaseAssetInfo asset { "VoxRack-macOS.dmg", assetUrl, 11, expectedSha };
            const juce::File dest = tempDir.getChildFile ("existing_404.dmg");
            const juce::File part = tempDir.getChildFile ("existing_404.dmg.part");
            expect (dest.replaceWithText ("KEEP_EXISTING"));

            std::atomic<bool> cancelFlag { false };
            juce::String error;
            expect (! manager.downloadAndVerifyAssetSync (asset, dest, cancelFlag, nullptr, error));
            expect (error.isNotEmpty());
            expect (! part.exists());
            expectEquals (dest.loadFileAsString(), juce::String ("KEEP_EXISTING"));
        }

        // 5. Metadata responses exceeding 2 MB cap are rejected
        {
            auto transport = std::make_shared<MockHttpTransport>();
            ScriptedHopResponse hugeResp;
            hugeResp.statusCode = 200;
            hugeResp.advertisedContentLength = 3LL * 1024LL * 1024LL;
            hugeResp.chunks = { "{}" };
            transport->setResponse (voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, std::move (hugeResp));

            voxrack::UpdateManager manager (transport);
            std::atomic<bool> cancelFlag { false };
            const auto checkRes = manager.checkForUpdatesSync (cancelFlag, voxrack::UpdatePlatform::MacOS, "0.1.0");
            expect (! checkRes.ok);
            expect (checkRes.error.isNotEmpty());
        }

        // 6. Uppercase expected SHA-256 matches case-insensitively and JuceWebHttpTransport pre-cancel returns false offline
        {
            auto transport = std::make_shared<MockHttpTransport>();
            ScriptedHopResponse resp;
            resp.statusCode = 200;
            resp.chunks = { expectedPayload };
            transport->setResponse (assetUrl, std::move (resp));

            voxrack::UpdateManager manager (transport);
            voxrack::ReleaseAssetInfo asset { "VoxRack-macOS.dmg", assetUrl, 11, expectedSha.toUpperCase() };
            const juce::File dest = tempDir.getChildFile ("upper_sha.dmg");

            std::atomic<bool> cancelFlag { false };
            juce::String error;
            expect (manager.downloadAndVerifyAssetSync (asset, dest, cancelFlag, nullptr, error), error);
            expectEquals (dest.loadFileAsString(), expectedPayload);

            // Directory destination fails fast before calling transport
            expect (! manager.downloadAndVerifyAssetSync (asset, tempDir, cancelFlag, nullptr, error));
            expectEquals (transport->requestedUrls.size(), 1);

            voxrack::JuceWebHttpTransport realTransport (500);
            std::atomic<bool> preCancelled { true };
            int statusCode = -1;
            juce::StringPairArray headers;
            juce::String transportErr;
            expect (! realTransport.getSingleHop (assetUrl, preCancelled, statusCode, headers, nullptr, transportErr));
            expectEquals (statusCode, 0);
            expect (transportErr.isNotEmpty());
        }

        tempDir.deleteRecursively();
    }

    void testUpdaterSettingsRoundTrip()
    {
        beginTest ("UpdaterSettings defaults on missing/corrupt files and persists atomically");

        const juce::File tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("voxrack_updater_settings_test_" + juce::Uuid().toString());
        expect (tempDir.createDirectory());

        // Missing file -> defaults
        {
            const auto defaults = voxrack::UpdateManager::loadSettings (tempDir);
            expect (defaults.autoCheckOnStartup);
            expectEquals (defaults.skippedVersion, juce::String());
        }

        // Corrupt JSON -> defaults
        const juce::File settingsFile = tempDir.getChildFile ("updater_settings.json");
        expect (settingsFile.replaceWithText ("{ not valid json !!!"));
        {
            const auto defaults = voxrack::UpdateManager::loadSettings (tempDir);
            expect (defaults.autoCheckOnStartup);
            expectEquals (defaults.skippedVersion, juce::String());
        }

        // Round-trip save & load (including nested missing storage directory)
        {
            const juce::File nestedDir = tempDir.getChildFile ("nested").getChildFile ("cfg");
            voxrack::UpdaterSettings updated;
            updated.autoCheckOnStartup = false;
            updated.skippedVersion = "0.2.0";

            expect (voxrack::UpdateManager::saveSettings (nestedDir, updated));
            expect (nestedDir.getChildFile ("updater_settings.json").existsAsFile());

            const auto reloaded = voxrack::UpdateManager::loadSettings (nestedDir);
            expect (! reloaded.autoCheckOnStartup);
            expectEquals (reloaded.skippedVersion, juce::String ("0.2.0"));
        }

        tempDir.deleteRecursively();
    }

    static bool writeZipFromEntries (const juce::File& destZip,
                                     const std::vector<std::pair<juce::String, juce::MemoryBlock>>& entries,
                                     const juce::String& symlinkEntryNameToPatch = {})
    {
        juce::ZipFile::Builder builder;
        for (const auto& [name, data] : entries)
            builder.addEntry (new juce::MemoryInputStream (data, true), 6, name, juce::Time::getCurrentTime());

        juce::MemoryBlock zipBytes;
        {
            juce::MemoryOutputStream out (zipBytes, false);
            if (! builder.writeToStream (out, nullptr))
                return false;
        }

        if (symlinkEntryNameToPatch.isNotEmpty())
        {
            auto* raw = static_cast<juce::uint8*> (zipBytes.getData());
            const size_t total = zipBytes.getSize();
            const juce::String targetUtf8 = symlinkEntryNameToPatch;
            const size_t targetLen = targetUtf8.getNumBytesAsUTF8();
            bool patched = false;

            for (size_t pos = 0; pos + 46 <= total; ++pos)
            {
                if (raw[pos] == 0x50 && raw[pos + 1] == 0x4B && raw[pos + 2] == 0x01 && raw[pos + 3] == 0x02)
                {
                    const size_t nameLen = static_cast<size_t> (raw[pos + 28]) | (static_cast<size_t> (raw[pos + 29]) << 8);
                    if (pos + 46 + nameLen <= total && nameLen == targetLen
                        && std::memcmp (raw + pos + 46, targetUtf8.toRawUTF8(), nameLen) == 0)
                    {
                        // Patch external file attributes at +38 to POSIX symlink 0120755 << 16 (0xA1ED0000)
                        raw[pos + 38] = 0x00;
                        raw[pos + 39] = 0x00;
                        raw[pos + 40] = 0xED;
                        raw[pos + 41] = 0xA1;
                        patched = true;
                        break;
                    }
                }
            }

            if (! patched)
                return false;
        }

        return destZip.replaceWithData (zipBytes.getData(), zipBytes.getSize());
    }

    static juce::MemoryBlock makeBlock (const juce::String& text)
    {
        juce::MemoryBlock block;
        block.append (text.toRawUTF8(), text.getNumBytesAsUTF8());
        return block;
    }

#if ! JUCE_WINDOWS
    struct ScopedDirModeGuard
    {
        juce::File dir;
        mode_t restoreMode = 0755;

        ~ScopedDirModeGuard()
        {
            if (dir.exists())
                ::chmod (dir.getFullPathName().toRawUTF8(), restoreMode);
        }
    };
#endif

    void testInstallTargetInspectionAndReadOnlyFallback()
    {
        beginTest ("Install target inspection and read-only / AppTranslocation / /Volumes fallback");

        expect (voxrack::UpdateInstaller::currentProcessId() > 0);

        const juce::File tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("voxrack_install_target_test_" + juce::Uuid().toString());
        expect (tempDir.createDirectory());

        // 1. Writable macOS .app bundle via CLI or GUI executable
        {
            const juce::File appsDir = tempDir.getChildFile ("Apps");
            const juce::File bundle = appsDir.getChildFile ("VoxRack.app");
            const juce::File macOsDir = bundle.getChildFile ("Contents").getChildFile ("MacOS");
            expect (macOsDir.createDirectory());

            const juce::File guiExe = macOsDir.getChildFile ("VoxRack");
            const juce::File cliExe = macOsDir.getChildFile ("voxrack-cli");
            expect (guiExe.replaceWithText ("gui-0.1.0"));
            expect (cliExe.replaceWithText ("cli-0.1.0"));

            const auto fromCli = voxrack::UpdateInstaller::inspectInstallTarget (cliExe, voxrack::UpdatePlatform::MacOS);
            expect (fromCli.platform == voxrack::UpdatePlatform::MacOS);
            expectEquals (fromCli.targetRoot.getFullPathName(), bundle.getFullPathName());
            expectEquals (fromCli.guiExecutable.getFullPathName(), guiExe.getFullPathName());
            expect (fromCli.isWritable, fromCli.readOnlyReason);
            expect (fromCli.readOnlyReason.isEmpty());

            const auto fromGui = voxrack::UpdateInstaller::inspectInstallTarget (guiExe, voxrack::UpdatePlatform::MacOS);
            expectEquals (fromGui.targetRoot.getFullPathName(), bundle.getFullPathName());
            expectEquals (fromGui.guiExecutable.getFullPathName(), guiExe.getFullPathName());
            expect (fromGui.isWritable, fromGui.readOnlyReason);
        }

#if ! JUCE_WINDOWS
        // 2. /Volumes/ and AppTranslocation paths must return isWritable == false and FallbackManualReveal
        {
            const juce::File dummyDmg = tempDir.getChildFile ("VoxRack-macOS.dmg");
            expect (dummyDmg.replaceWithText ("not-mounted-dmg"));

            const juce::File volExe ("/Volumes/VoxRack/VoxRack.app/Contents/MacOS/VoxRack");
            const auto volInfo = voxrack::UpdateInstaller::inspectInstallTarget (volExe, voxrack::UpdatePlatform::MacOS);
            expectEquals (volInfo.targetRoot.getFullPathName(), juce::String ("/Volumes/VoxRack/VoxRack.app"));
            expect (! volInfo.isWritable);
            expect (volInfo.readOnlyReason.isNotEmpty());

            const auto volStage = voxrack::UpdateInstaller::stageUpdateBeforeQuit (dummyDmg, volExe, voxrack::UpdatePlatform::MacOS);
            expect (volStage.outcome == voxrack::StageOutcome::FallbackManualReveal);
            expect (volStage.stagedPath == juce::File());

            const juce::File translocatedExe ("/private/var/folders/xx/AppTranslocation/UUID/d/VoxRack.app/Contents/MacOS/VoxRack");
            const auto transInfo = voxrack::UpdateInstaller::inspectInstallTarget (translocatedExe, voxrack::UpdatePlatform::MacOS);
            expectEquals (transInfo.targetRoot.getFullPathName(), juce::String ("/private/var/folders/xx/AppTranslocation/UUID/d/VoxRack.app"));
            expect (! transInfo.isWritable);
            expect (transInfo.readOnlyReason.isNotEmpty());

            const auto transStage = voxrack::UpdateInstaller::stageUpdateBeforeQuit (dummyDmg, translocatedExe, voxrack::UpdatePlatform::MacOS);
            expect (transStage.outcome == voxrack::StageOutcome::FallbackManualReveal);
            expect (transStage.stagedPath == juce::File());
        }
#endif

        // 3. Windows target resolution
        {
            const juce::File winDir = tempDir.getChildFile ("WinInstall");
            expect (winDir.createDirectory());
            const juce::File winCli = winDir.getChildFile ("voxrack-cli.exe");
            expect (winCli.replaceWithText ("cli"));

            const auto winInfo = voxrack::UpdateInstaller::inspectInstallTarget (winCli, voxrack::UpdatePlatform::WindowsX64);
            expect (winInfo.platform == voxrack::UpdatePlatform::WindowsX64);
            expectEquals (winInfo.targetRoot.getFullPathName(), winDir.getFullPathName());
            expectEquals (winInfo.guiExecutable.getFullPathName(), winDir.getChildFile ("VoxRack.exe").getFullPathName());
            expect (winInfo.isWritable, winInfo.readOnlyReason);
        }

#if ! JUCE_WINDOWS
        // 4. Unwritable install parent directory returns FallbackManualReveal without touching target
        if (::geteuid() != 0)
        {
            const juce::File lockedApps = tempDir.getChildFile ("LockedApps");
            const juce::File lockedBundle = lockedApps.getChildFile ("VoxRack.app");
            const juce::File lockedExe = lockedBundle.getChildFile ("Contents").getChildFile ("MacOS").getChildFile ("VoxRack");
            expect (lockedExe.getParentDirectory().createDirectory());
            expect (lockedExe.replaceWithText ("v0.1.0"));

            ScopedDirModeGuard modeGuard { lockedApps, 0755 };
            expectEquals (::chmod (lockedApps.getFullPathName().toRawUTF8(), 0555), 0);

            const auto lockedInfo = voxrack::UpdateInstaller::inspectInstallTarget (lockedExe, voxrack::UpdatePlatform::MacOS);
            expect (! lockedInfo.isWritable);
            expect (lockedInfo.readOnlyReason.isNotEmpty());

            const juce::File dummyPkg = tempDir.getChildFile ("pkg.dmg");
            expect (dummyPkg.replaceWithText ("pkg"));
            const auto lockedStage = voxrack::UpdateInstaller::stageUpdateBeforeQuit (dummyPkg, lockedExe, voxrack::UpdatePlatform::MacOS);
            expect (lockedStage.outcome == voxrack::StageOutcome::FallbackManualReveal);
            expect (! lockedApps.getChildFile (".VoxRack.app.staged").exists());
            expectEquals (lockedExe.loadFileAsString(), juce::String ("v0.1.0"));
        }
#endif

        tempDir.deleteRecursively();
    }

    void testWindowsZipStagingAndZipSlipDefense()
    {
        beginTest ("Windows ZIP staging, single-folder unwrap, Zip-Slip defense, symlinks, and missing/empty EXE rejection");

        const juce::File tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("voxrack_zip_staging_test_" + juce::Uuid().toString());
        expect (tempDir.createDirectory());

        // 1. Valid flat ZIP replaces stale staging directory
        {
            const juce::File zipFile = tempDir.getChildFile ("valid_flat.zip");
            const juce::File stagingDir = tempDir.getChildFile (".voxrack-staged-flat");
            expect (stagingDir.createDirectory());
            expect (stagingDir.getChildFile ("stale_file.txt").replaceWithText ("stale"));

            expect (writeZipFromEntries (zipFile, {
                { "VoxRack.exe", makeBlock ("GUI_0.2.0") },
                { "voxrack-cli.exe", makeBlock ("CLI_0.2.0") }
            }));

            juce::String err;
            expect (voxrack::UpdateInstaller::extractWindowsZipToStaging (zipFile, stagingDir, err), err);
            expect (! stagingDir.getChildFile ("stale_file.txt").exists());
            expectEquals (stagingDir.getChildFile ("VoxRack.exe").loadFileAsString(), juce::String ("GUI_0.2.0"));
            expectEquals (stagingDir.getChildFile ("voxrack-cli.exe").loadFileAsString(), juce::String ("CLI_0.2.0"));
        }

        // 2. Valid single-top-level-folder ZIP unwraps cleanly and stageUpdateBeforeQuit(WindowsX64) succeeds
        {
            const juce::File winTargetDir = tempDir.getChildFile ("WinTarget");
            expect (winTargetDir.createDirectory());
            const juce::File existingGui = winTargetDir.getChildFile ("VoxRack.exe");
            expect (existingGui.replaceWithText ("GUI_0.1.0"));

            const juce::File zipFile = tempDir.getChildFile ("valid_nested.zip");
            expect (writeZipFromEntries (zipFile, {
                { "VoxRack-v0.2.0-win64/VoxRack.exe", makeBlock ("GUI_0.2.0_NESTED") },
                { "VoxRack-v0.2.0-win64/voxrack-cli.exe", makeBlock ("CLI_0.2.0_NESTED") },
                { "VoxRack-v0.2.0-win64/docs/README.txt", makeBlock ("notes") }
            }));

            const auto stageRes = voxrack::UpdateInstaller::stageUpdateBeforeQuit (
                zipFile, existingGui, voxrack::UpdatePlatform::WindowsX64);
            expect (stageRes.outcome == voxrack::StageOutcome::StagedReadyToSwap, stageRes.message);
            expectEquals (stageRes.stagedPath.getFullPathName(), winTargetDir.getChildFile (".voxrack-staged").getFullPathName());
            expectEquals (stageRes.stagedPath.getChildFile ("VoxRack.exe").loadFileAsString(), juce::String ("GUI_0.2.0_NESTED"));
            expectEquals (stageRes.stagedPath.getChildFile ("voxrack-cli.exe").loadFileAsString(), juce::String ("CLI_0.2.0_NESTED"));
            expectEquals (stageRes.stagedPath.getChildFile ("docs").getChildFile ("README.txt").loadFileAsString(), juce::String ("notes"));
        }

        // 3. Zip-Slip and dangerous entry names are rejected and staging is cleaned up
        {
            const juce::StringArray dangerousNames {
                "../escaped.dll",
                "..\\escaped.dll",
                "sub/../../escaped.dll",
                "/escaped.dll",
                "\\escaped.dll",
                "C:/escaped.dll",
                "C:\\escaped.dll"
            };

            const juce::File escapeTargetDir = tempDir.getChildFile ("escape_box");
            expect (escapeTargetDir.createDirectory());
            const juce::File stagingDir = escapeTargetDir.getChildFile (".voxrack-staged");

            for (int i = 0; i < dangerousNames.size(); ++i)
            {
                expect (stagingDir.createDirectory());
                expect (stagingDir.getChildFile ("stale_before_fail.txt").replaceWithText ("stale"));

                const juce::File badZip = tempDir.getChildFile ("zipslip_" + juce::String (i) + ".zip");
                expect (writeZipFromEntries (badZip, {
                    { "VoxRack.exe", makeBlock ("GUI") },
                    { "voxrack-cli.exe", makeBlock ("CLI") },
                    { dangerousNames[i], makeBlock ("PWNED") }
                }));

                juce::String err;
                expect (! voxrack::UpdateInstaller::extractWindowsZipToStaging (badZip, stagingDir, err),
                        "Expected Zip-Slip rejection for: " + dangerousNames[i]);
                expect (err.isNotEmpty());
                expect (! escapeTargetDir.getChildFile ("escaped.dll").exists());
                expect (! tempDir.getChildFile ("escaped.dll").exists());
                expect (! stagingDir.exists());
            }
        }

        // 4. POSIX symlink mode (0120000) entry is rejected and staging is cleaned up
        {
            const juce::File symlinkZip = tempDir.getChildFile ("symlink.zip");
            const juce::File stagingDir = tempDir.getChildFile ("symlink_box").getChildFile (".voxrack-staged");
            expect (stagingDir.getParentDirectory().createDirectory());

            expect (writeZipFromEntries (symlinkZip, {
                { "VoxRack.exe", makeBlock ("GUI") },
                { "voxrack-cli.exe", makeBlock ("CLI") },
                { "evil_link", makeBlock ("/etc/passwd") }
            }, "evil_link"));

            juce::String err;
            expect (! voxrack::UpdateInstaller::extractWindowsZipToStaging (symlinkZip, stagingDir, err));
            expect (err.isNotEmpty());
            expect (! stagingDir.exists());
        }

        // 5. Missing or 0-byte required binaries fail and clean up staging
        {
            const juce::File stagingDir = tempDir.getChildFile ("invalid_bins_box").getChildFile (".voxrack-staged");
            expect (stagingDir.getParentDirectory().createDirectory());

            const juce::File missingGuiZip = tempDir.getChildFile ("missing_gui.zip");
            expect (writeZipFromEntries (missingGuiZip, {
                { "voxrack-cli.exe", makeBlock ("CLI") }
            }));

            juce::String err;
            expect (! voxrack::UpdateInstaller::extractWindowsZipToStaging (missingGuiZip, stagingDir, err));
            expect (! stagingDir.exists());

            const juce::File zeroGuiZip = tempDir.getChildFile ("zero_gui.zip");
            expect (writeZipFromEntries (zeroGuiZip, {
                { "VoxRack.exe", juce::MemoryBlock() },
                { "voxrack-cli.exe", makeBlock ("CLI") }
            }));
            expect (! voxrack::UpdateInstaller::extractWindowsZipToStaging (zeroGuiZip, stagingDir, err));
            expect (! stagingDir.exists());

            const juce::File zeroCliZip = tempDir.getChildFile ("zero_cli.zip");
            expect (writeZipFromEntries (zeroCliZip, {
                { "VoxRack.exe", makeBlock ("GUI") },
                { "voxrack-cli.exe", juce::MemoryBlock() }
            }));
            expect (! voxrack::UpdateInstaller::extractWindowsZipToStaging (zeroCliZip, stagingDir, err));
            expect (! stagingDir.exists());
        }

        // 6. Reserved top-level names (.voxrack-staged and *.bak, case-insensitive) are rejected cleanly
        {
            const juce::File reservedBox = tempDir.getChildFile ("reserved_names_box");
            expect (reservedBox.createDirectory());
            const juce::File stagingDir = reservedBox.getChildFile (".voxrack-staged");

            const std::vector<std::vector<std::pair<juce::String, juce::MemoryBlock>>> badArchives {
                {
                    { "VoxRack.exe", makeBlock ("GUI") },
                    { "voxrack-cli.exe", makeBlock ("CLI") },
                    { ".voxrack-staged/foo", makeBlock ("COLLIDE") }
                },
                {
                    { "VoxRack.exe", makeBlock ("GUI") },
                    { "voxrack-cli.exe", makeBlock ("CLI") },
                    { ".VOXRACK-STAGED/bar.txt", makeBlock ("COLLIDE") }
                },
                {
                    { "VoxRack.exe", makeBlock ("GUI") },
                    { "voxrack-cli.exe", makeBlock ("CLI") },
                    { "VoxRack.exe.bak", makeBlock ("BAK_COLLIDE") }
                },
                {
                    { "VoxRack.exe", makeBlock ("GUI") },
                    { "voxrack-cli.exe", makeBlock ("CLI") },
                    { "helper.BAK", makeBlock ("BAK_COLLIDE") }
                },
                {
                    { "VoxRack-v0.2.0-win64/VoxRack.exe", makeBlock ("GUI") },
                    { "VoxRack-v0.2.0-win64/voxrack-cli.exe", makeBlock ("CLI") },
                    { "VoxRack-v0.2.0-win64/.voxrack-staged/foo", makeBlock ("NESTED_COLLIDE") }
                },
                {
                    { "VoxRack-v0.2.0-win64/VoxRack.exe", makeBlock ("GUI") },
                    { "VoxRack-v0.2.0-win64/voxrack-cli.exe", makeBlock ("CLI") },
                    { "VoxRack-v0.2.0-win64/VoxRack.exe.bak", makeBlock ("NESTED_BAK_COLLIDE") }
                },
                {
                    { ".voxrack-staged/VoxRack.exe", makeBlock ("GUI") },
                    { ".voxrack-staged/voxrack-cli.exe", makeBlock ("CLI") }
                }
            };

            for (size_t idx = 0; idx < badArchives.size(); ++idx)
            {
                const juce::File badZip = tempDir.getChildFile ("reserved_" + juce::String (static_cast<int> (idx)) + ".zip");
                expect (writeZipFromEntries (badZip, badArchives[idx]));

                juce::String err;
                expect (! voxrack::UpdateInstaller::extractWindowsZipToStaging (badZip, stagingDir, err),
                        "Expected rejection for reserved top-level ZIP archive #" + juce::String (static_cast<int> (idx)));
                expect (err.isNotEmpty());
                expect (! stagingDir.exists());
            }

            // Pre-cancelled cancelFlag aborts Windows ZIP staging cleanly
            const juce::File validCancelZip = tempDir.getChildFile ("valid_cancel.zip");
            expect (writeZipFromEntries (validCancelZip, {
                { "VoxRack.exe", makeBlock ("GUI") },
                { "voxrack-cli.exe", makeBlock ("CLI") }
            }));
            std::atomic<bool> preCancelled { true };
            juce::String cancelErr;
            expect (! voxrack::UpdateInstaller::extractWindowsZipToStaging (validCancelZip, stagingDir, cancelErr, &preCancelled));
            expectEquals (cancelErr, juce::String ("Cancelled"));
            expect (! stagingDir.exists());
        }

        tempDir.deleteRecursively();
    }

   #if JUCE_MAC
    bool createTestDmg (const juce::File& source, const juce::File& target,
                        const juce::String& volume, const juce::String& format)
    {
        // Cold CI runners can take longer than 15s. Never mount an unfinished image.
        juce::String error;
        const bool created = voxrack::UpdateInstaller::runProcessWithTimeout (
            { "/usr/bin/hdiutil", "create", "-volname", volume, "-srcfolder", source.getFullPathName(),
              "-ov", "-format", format, target.getFullPathName() }, 60000, error);
        expect (created, error);
        if (created)
            expect (target.existsAsFile(), target.getFullPathName());
        return created && target.existsAsFile();
    }
   #endif

    void testMacOsStagingAndPosixSwapRollback()
    {
        beginTest ("macOS volume staging, POSIX swap, and .bak atomic rollback");

#if JUCE_MAC
        const juce::File tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("voxrack_macos_swap_test_" + juce::Uuid().toString());
        expect (tempDir.createDirectory());

        const juce::File mntRoot = tempDir.getChildFile ("mnt");
        const juce::File mntGui = mntRoot.getChildFile ("VoxRack.app/Contents/MacOS/VoxRack");
        const juce::File mntCli = mntRoot.getChildFile ("VoxRack.app/Contents/MacOS/voxrack-cli");
        expect (mntGui.getParentDirectory().createDirectory());
        expect (mntGui.replaceWithText ("v0.2.0"));
        expect (mntCli.replaceWithText ("cli-0.2.0"));

        const juce::File appsDir = tempDir.getChildFile ("Apps");
        const juce::File appBundle = appsDir.getChildFile ("VoxRack.app");
        const juce::File appGui = appBundle.getChildFile ("Contents/MacOS/VoxRack");
        expect (appGui.getParentDirectory().createDirectory());
        expect (appGui.replaceWithText ("v0.1.0"));

        const juce::File stagedBundle = appsDir.getChildFile (".VoxRack.app.staged");

        // 1. Stage from mock mounted volume into .VoxRack.app.staged
        juce::String stageErr;
        expect (voxrack::UpdateInstaller::stageMacOsBundleFromVolume (mntRoot, stagedBundle, stageErr), stageErr);
        expectEquals (stagedBundle.getChildFile ("Contents/MacOS/VoxRack").loadFileAsString(), juce::String ("v0.2.0"));
        expectEquals (stagedBundle.getChildFile ("Contents/MacOS/voxrack-cli").loadFileAsString(), juce::String ("cli-0.2.0"));

        // 2. Execute POSIX swap script with positional args (no relaunch)
        const juce::String swapScript = voxrack::UpdateInstaller::buildPosixSwapScript();
        expect (swapScript.isNotEmpty());

        {
            juce::ChildProcess sh;
            expect (sh.start (juce::StringArray {
                "/bin/sh", "-c", swapScript, "_",
                "0", "0",
                appBundle.getFullPathName(),
                stagedBundle.getFullPathName(),
                "0"
            }));
            expect (sh.waitForProcessToFinish (10000));
            expectEquals (static_cast<int> (sh.getExitCode()), 0);
            expectEquals (appBundle.getChildFile ("Contents/MacOS/VoxRack").loadFileAsString(), juce::String ("v0.2.0"));
            expectEquals (appBundle.getChildFile ("Contents/MacOS/voxrack-cli").loadFileAsString(), juce::String ("cli-0.2.0"));
            expect (! stagedBundle.exists());
            expect (! appsDir.getChildFile ("VoxRack.app.bak").exists());
        }

        // 3. Non-existent <staged> fails safely leaving original v0.1.0 VoxRack.app intact
        expect (appBundle.getChildFile ("Contents/MacOS/VoxRack").replaceWithText ("v0.1.0"));
        {
            juce::ChildProcess sh;
            expect (sh.start (juce::StringArray {
                "/bin/sh", "-c", swapScript, "_",
                "0", "0",
                appBundle.getFullPathName(),
                appsDir.getChildFile ("does_not_exist.staged").getFullPathName(),
                "0"
            }));
            expect (sh.waitForProcessToFinish (10000));
            expect (sh.getExitCode() != 0);
            expectEquals (appBundle.getChildFile ("Contents/MacOS/VoxRack").loadFileAsString(), juce::String ("v0.1.0"));
            expect (! appsDir.getChildFile ("VoxRack.app.bak").exists());
        }

        // 4. Mid-swap failure after APP -> BAK restores BAK -> APP cleanly
        if (::geteuid() != 0)
        {
            const juce::File roParent = tempDir.getChildFile ("RoParent");
            const juce::File roStaged = roParent.getChildFile (".VoxRack.app.staged");
            expect (roStaged.getChildFile ("Contents/MacOS").createDirectory());
            expect (roStaged.getChildFile ("Contents/MacOS/VoxRack").replaceWithText ("v0.2.0"));

            ScopedDirModeGuard roGuard { roParent, 0755 };
            expectEquals (::chmod (roParent.getFullPathName().toRawUTF8(), 0555), 0);

            juce::ChildProcess sh;
            expect (sh.start (juce::StringArray {
                "/bin/sh", "-c", swapScript, "_",
                "0", "0",
                appBundle.getFullPathName(),
                roStaged.getFullPathName(),
                "0"
            }));
            expect (sh.waitForProcessToFinish (10000));
            expect (sh.getExitCode() != 0);
            expectEquals (appBundle.getChildFile ("Contents/MacOS/VoxRack").loadFileAsString(), juce::String ("v0.1.0"));
            expect (! appsDir.getChildFile ("VoxRack.app.bak").exists());
        }

        // 4b. Pre-existing non-removable .bak directory must fail closed without moving APP inside BAK
        if (::geteuid() != 0)
        {
            const juce::File lockedBakDir = tempDir.getChildFile ("LockedBakCase");
            const juce::File lockedBakApp = lockedBakDir.getChildFile ("VoxRack.app");
            const juce::File lockedBakStaged = lockedBakDir.getChildFile (".VoxRack.app.staged");
            const juce::File preExistingBak = lockedBakDir.getChildFile ("VoxRack.app.bak");
            const juce::File preExistingBakNested = preExistingBak.getChildFile ("nested");
            const juce::File preExistingBakFile = preExistingBakNested.getChildFile ("locked.txt");

            expect (lockedBakApp.getChildFile ("Contents/MacOS").createDirectory());
            expect (lockedBakApp.getChildFile ("Contents/MacOS/VoxRack").replaceWithText ("v0.1.0"));
            expect (lockedBakStaged.getChildFile ("Contents/MacOS").createDirectory());
            expect (lockedBakStaged.getChildFile ("Contents/MacOS/VoxRack").replaceWithText ("v0.2.0"));
            expect (preExistingBakNested.createDirectory());
            expect (preExistingBakFile.replaceWithText ("immutable"));

            ScopedDirModeGuard bakNestedGuard { preExistingBakNested, 0755 };
            expectEquals (::chmod (preExistingBakNested.getFullPathName().toRawUTF8(), 0555), 0);

            juce::ChildProcess sh;
            expect (sh.start (juce::StringArray {
                "/bin/sh", "-c", swapScript, "_",
                "0", "0",
                lockedBakApp.getFullPathName(),
                lockedBakStaged.getFullPathName(),
                "0"
            }));
            expect (sh.waitForProcessToFinish (10000));
            expect (sh.getExitCode() != 0);
            expectEquals (lockedBakApp.getChildFile ("Contents/MacOS/VoxRack").loadFileAsString(), juce::String ("v0.1.0"));
            expect (! preExistingBak.getChildFile ("VoxRack.app").exists());
            expect (lockedBakStaged.exists());
        }

        // 5. launchDetachedSwap executes asynchronously without blocking caller
        {
            const juce::File detachedDir = tempDir.getChildFile ("Detached");
            const juce::File detachedApp = detachedDir.getChildFile ("VoxRack.app");
            const juce::File detachedStaged = detachedDir.getChildFile (".VoxRack.app.staged");
            expect (detachedApp.getChildFile ("Contents/MacOS").createDirectory());
            expect (detachedApp.getChildFile ("Contents/MacOS/VoxRack").replaceWithText ("v0.1.0"));
            expect (voxrack::UpdateInstaller::stageMacOsBundleFromVolume (mntRoot, detachedStaged, stageErr), stageErr);

            voxrack::SwapPlan plan;
            plan.platform = voxrack::UpdatePlatform::MacOS;
            plan.waitGuiPid = 0;
            plan.waitCliPid = 0;
            plan.targetRoot = detachedApp;
            plan.stagedPath = detachedStaged;
            plan.relaunchGui = false;

            juce::String launchErr;
            expect (voxrack::UpdateInstaller::launchDetachedSwap (plan, launchErr), launchErr);

            bool swapped = false;
            for (int attempt = 0; attempt < 50; ++attempt)
            {
                if (! detachedStaged.exists()
                    && ! detachedDir.getChildFile ("VoxRack.app.bak").exists()
                    && detachedApp.getChildFile ("Contents/MacOS/VoxRack").loadFileAsString() == "v0.2.0")
                {
                    swapped = true;
                    break;
                }
                juce::Thread::sleep (50);
            }
            expect (swapped, "Detached swap did not complete within 2.5s");
        }

        // 6. Real .dmg stageUpdateBeforeQuit mounts, stages via ditto+xattr, and detaches cleanly
        {
            const juce::File dmgFile = tempDir.getChildFile ("VoxRack-test.dmg");
            if (! createTestDmg (mntRoot, dmgFile, "VoxRackTest", "UDZO"))
            {
                tempDir.deleteRecursively();
                return;
            }

            const juce::File dmgApps = tempDir.getChildFile ("DmgApps");
            const juce::File dmgAppGui = dmgApps.getChildFile ("VoxRack.app/Contents/MacOS/VoxRack");
            expect (dmgAppGui.getParentDirectory().createDirectory());
            expect (dmgAppGui.replaceWithText ("v0.1.0"));

            const auto dmgStage = voxrack::UpdateInstaller::stageUpdateBeforeQuit (
                dmgFile, dmgAppGui, voxrack::UpdatePlatform::MacOS);
            expect (dmgStage.outcome == voxrack::StageOutcome::StagedReadyToSwap, dmgStage.message);
            expectEquals (dmgStage.stagedPath.getFullPathName(), dmgApps.getChildFile (".VoxRack.app.staged").getFullPathName());
            expectEquals (dmgStage.stagedPath.getChildFile ("Contents/MacOS/VoxRack").loadFileAsString(), juce::String ("v0.2.0"));
            expectEquals (dmgStage.stagedPath.getChildFile ("Contents/MacOS/voxrack-cli").loadFileAsString(), juce::String ("cli-0.2.0"));

            // 7. Cancelable staging subprocesses: runProcessWithTimeout & stageUpdateBeforeQuit cancel cleanly <= 100ms
            {
                std::atomic<bool> sleepCancel { false };
                double cancelIssuedMs = 0.0;
                std::thread cancelThread ([&sleepCancel, &cancelIssuedMs]
                {
                    juce::Thread::sleep (30);
                    cancelIssuedMs = juce::Time::getMillisecondCounterHiRes();
                    sleepCancel.store (true, std::memory_order_release);
                });

                juce::String procErr;
                const bool procOk = voxrack::UpdateInstaller::runProcessWithTimeout (
                    juce::StringArray { "/bin/sleep", "5" },
                    5000,
                    procErr,
                    &sleepCancel);
                const double procDoneMs = juce::Time::getMillisecondCounterHiRes();
                cancelThread.join();

                expect (! procOk);
                expectEquals (procErr, juce::String ("Cancelled"));
                expect (cancelIssuedMs > 0.0);
                expect ((procDoneMs - cancelIssuedMs) <= 100.0,
                        "Expected child kill within <=100ms, took " + juce::String (procDoneMs - cancelIssuedMs, 1) + "ms");
            }

            // Pre-cancelled stageMacOsBundleFromVolume and stageUpdateBeforeQuit clean up and fail fast
            {
                const juce::File preCancelApps = tempDir.getChildFile ("PreCancelApps");
                const juce::File preCancelGui = preCancelApps.getChildFile ("VoxRack.app/Contents/MacOS/VoxRack");
                const juce::File preCancelStaged = preCancelApps.getChildFile (".VoxRack.app.staged");
                expect (preCancelGui.getParentDirectory().createDirectory());
                expect (preCancelGui.replaceWithText ("v0.1.0"));

                std::atomic<bool> preCancelled { true };
                juce::String volCancelErr;
                expect (! voxrack::UpdateInstaller::stageMacOsBundleFromVolume (mntRoot, preCancelStaged, volCancelErr, &preCancelled));
                expectEquals (volCancelErr, juce::String ("Cancelled"));
                expect (! preCancelStaged.exists());

                const auto preStage = voxrack::UpdateInstaller::stageUpdateBeforeQuit (
                    dmgFile, preCancelGui, voxrack::UpdatePlatform::MacOS, &preCancelled);
                expect (preStage.outcome == voxrack::StageOutcome::Failed);
                expectEquals (preStage.message, juce::String ("Cancelled"));
                expect (! preCancelStaged.exists());
            }

            // Mid-flight cancellation during DMG staging leaves no .staged dir and detaches DMG cleanly
            {
                const juce::File bigSrc = tempDir.getChildFile ("big_dmg_src");
                const juce::File bigGui = bigSrc.getChildFile ("VoxRack.app/Contents/MacOS/VoxRack");
                const juce::File bigPayload = bigSrc.getChildFile ("VoxRack.app/Contents/Resources/payload.bin");
                expect (bigGui.getParentDirectory().createDirectory());
                expect (bigPayload.getParentDirectory().createDirectory());
                expect (bigGui.replaceWithText ("v0.2.0"));

                juce::MemoryBlock payload (8 * 1024 * 1024, false);
                auto* payloadBytes = static_cast<juce::uint8*> (payload.getData());
                for (size_t i = 0; i < payload.getSize(); ++i)
                    payloadBytes[i] = static_cast<juce::uint8> ((i * 73u + 19u) & 0xFFu);
                expect (bigPayload.replaceWithData (payload.getData(), payload.getSize()));

                const juce::File bigDmg = tempDir.getChildFile ("VoxRack-cancel-mid.dmg");
                if (! createTestDmg (bigSrc, bigDmg, "VoxRackCancelMid", "UDRO"))
                {
                    tempDir.deleteRecursively();
                    return;
                }

                const juce::File midApps = tempDir.getChildFile ("MidCancelApps");
                const juce::File midGui = midApps.getChildFile ("VoxRack.app/Contents/MacOS/VoxRack");
                expect (midGui.getParentDirectory().createDirectory());
                expect (midGui.replaceWithText ("v0.1.0"));

                std::atomic<bool> midCancel { false };
                voxrack::StageResult midRes;
                std::thread stageThread ([&]
                {
                    midRes = voxrack::UpdateInstaller::stageUpdateBeforeQuit (
                        bigDmg, midGui, voxrack::UpdatePlatform::MacOS, &midCancel);
                });

                juce::Thread::sleep (25);
                midCancel.store (true, std::memory_order_release);
                stageThread.join();

                expect (midRes.outcome == voxrack::StageOutcome::Failed, midRes.message);
                expect (! midApps.getChildFile (".VoxRack.app.staged").exists());

                juce::ChildProcess hdiutilInfo;
                expect (hdiutilInfo.start (juce::StringArray { "/usr/bin/hdiutil", "info" }));
                expect (hdiutilInfo.waitForProcessToFinish (10000));
                const juce::String infoText = hdiutilInfo.readAllProcessOutput();
                expect (! infoText.contains ("VoxRack-cancel-mid.dmg"),
                        "Cancelled DMG staging must not leak mounted image");
            }
        }

        tempDir.deleteRecursively();
#endif
    }

    void testWindowsNativeUpdate()
    {
       #if JUCE_WINDOWS
        using namespace voxrack;
        beginTest ("Windows update fails closed if the helper cannot start or a file is locked");
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("VoxRack O'Connor " + juce::String::fromUTF8 ("升级 ") + juce::Uuid().toString());
        const auto stage = dir.getChildFile (".voxrack-staged");
        const auto gui = dir.getChildFile ("VoxRack.exe"), cli = dir.getChildFile ("voxrack-cli.exe");
        const auto nextGui = stage.getChildFile ("VoxRack.exe"), nextCli = stage.getChildFile ("voxrack-cli.exe");
        const auto builtCli = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile ("voxrack-cli.exe");
        const auto backupCount = [&] { return dir.getNumberOfChildFiles (juce::File::findDirectories, ".voxrack-rollback-*"); };
        expect (stage.createDirectory());
        expect (gui.replaceWithText ("old gui"));
        expect (cli.replaceWithText ("old cli"));
        expect (nextGui.replaceWithText ("new gui"));
        expect (nextCli.replaceWithText ("invalid image"));
        const auto settings = dir.getChildFile ("session.json");
        expect (settings.replaceWithText ("saved settings"));
        SwapPlan plan { UpdatePlatform::WindowsX64, 0, 0, dir, stage, false };
        juce::String error;
        expect (! UpdateInstaller::launchDetachedSwap (plan, error));
        expect (error.contains ("VoxRack.exe"), error);
        expect (builtCli.copyFileTo (nextGui));
        expect (! UpdateInstaller::launchDetachedSwap (plan, error));
        expect (error.contains ("voxrack-cli.exe"), error);
        expectEquals (gui.loadFileAsString(), juce::String ("old gui"));
        expectEquals (cli.loadFileAsString(), juce::String ("old cli"));
        expect (nextGui.hasIdenticalContentTo (builtCli));
        expectEquals (backupCount(), 0);

        expect (builtCli.copyFileTo (nextCli));
        const auto lock = CreateFileW (gui.getFullPathName().toWideCharPointer(), GENERIC_READ,
                                       FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        expect (lock != INVALID_HANDLE_VALUE);
        if (lock != INVALID_HANDLE_VALUE)
        {
            expect (! UpdateInstaller::launchDetachedSwap (plan, error));
            CloseHandle (lock);
            expect (error.contains ("VoxRack.exe"), error);
            expectEquals (cli.loadFileAsString(), juce::String ("old cli"));
            expectEquals (backupCount(), 0);
        }

        beginTest ("Windows swaps a running image and defers cleanup until the process exits");
        expect (builtCli.copyFileTo (gui));
        std::wstring command ((gui.getFullPathName().quoted() + " --version").toWideCharPointer());
        STARTUPINFOW startup {};
        startup.cb = sizeof (startup);
        PROCESS_INFORMATION old {};
        const bool started = CreateProcessW (gui.getFullPathName().toWideCharPointer(), command.data(),
            nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &startup, &old) != 0;
        expect (started);
        if (started)
        {
            plan.waitGuiPid = static_cast<int> (old.dwProcessId);
            const auto swapped = UpdateInstaller::launchDetachedSwap (plan, error);
            const int pending = backupCount();
            ResumeThread (old.hThread);
            CloseHandle (old.hThread);
            expect (WaitForSingleObject (old.hProcess, 10000) == WAIT_OBJECT_0);
            CloseHandle (old.hProcess);
            expect (swapped, error);
            expectEquals (pending, 1);
            for (int i = 0; i < 200 && backupCount() != 0; ++i) juce::Thread::sleep (25);
            expectEquals (backupCount(), 0);
            expect (gui.hasIdenticalContentTo (builtCli));
            expect (cli.hasIdenticalContentTo (builtCli));
            expect (! stage.exists());
            expectEquals (settings.loadFileAsString(), juce::String ("saved settings"));
        }
        for (int i = 0; i < 60 && dir.exists() && ! dir.deleteRecursively(); ++i) juce::Thread::sleep (50);
        expect (! dir.exists());
       #endif
    }

    static juce::String makeReleaseJsonWithSizes (const juce::String& macDigestField,
                                                  juce::int64 macSize,
                                                  const juce::String& winDigestField,
                                                  juce::int64 winSize,
                                                  const juce::String& tagName)
    {
        auto* root = new juce::DynamicObject();
        root->setProperty ("tag_name", tagName);
        root->setProperty ("name", "VoxRack " + tagName);
        root->setProperty ("body", "Release notes for " + tagName);
        root->setProperty ("html_url", "https://github.com/zq940222/VoxRack/releases/tag/" + tagName);
        root->setProperty ("published_at", "2026-12-14T12:00:00Z");
        root->setProperty ("draft", false);
        root->setProperty ("prerelease", false);

        juce::Array<juce::var> assets;

        auto* macAsset = new juce::DynamicObject();
        macAsset->setProperty ("name", "VoxRack-macOS.dmg");
        macAsset->setProperty ("browser_download_url",
                               "https://github.com/zq940222/VoxRack/releases/download/" + tagName + "/VoxRack-macOS.dmg");
        macAsset->setProperty ("size", macSize);
        if (macDigestField.isNotEmpty())
            macAsset->setProperty ("digest", macDigestField);
        assets.add (juce::var (macAsset));

        auto* winAsset = new juce::DynamicObject();
        winAsset->setProperty ("name", "VoxRack-Windows-x64.zip");
        winAsset->setProperty ("browser_download_url",
                               "https://github.com/zq940222/VoxRack/releases/download/" + tagName + "/VoxRack-Windows-x64.zip");
        winAsset->setProperty ("size", winSize);
        if (winDigestField.isNotEmpty())
            winAsset->setProperty ("digest", winDigestField);
        assets.add (juce::var (winAsset));

        root->setProperty ("assets", juce::var (assets));
        return juce::JSON::toString (juce::var (root), true);
    }

    static int runCliHelper (const juce::StringArray& args,
                             const juce::File& storageDir,
                             const juce::File& selfExe,
                             const juce::String& stdinText,
                             const voxrack::CliUpdateHooks* hooks,
                             juce::String& outStr,
                             juce::String& errStr)
    {
        std::istringstream in (stdinText.toStdString());
        std::ostringstream out;
        std::ostringstream err;
        const int code = voxrack::runCli (args, storageDir, selfExe, in, out, err, hooks);
        const std::string rawOut = out.str();
        const std::string rawErr = err.str();
        outStr = juce::String::fromUTF8 (rawOut.data(), static_cast<int> (rawOut.size()));
        errStr = juce::String::fromUTF8 (rawErr.data(), static_cast<int> (rawErr.size()));
        return code;
    }

    void testPrepareUpdateQuitRecordingGuardAndSuccess()
    {
        beginTest ("POST /v1/prepare-update-quit enforces recording guard (409) and coordinates clean quit (200)");

        const juce::File tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("voxrack_prepare_quit_test_" + juce::Uuid().toString());
        expect (tempDir.createDirectory());

        const juce::File storageDir = tempDir.getChildFile ("storage");
        const juce::File recDir = tempDir.getChildFile ("recordings");
        const juce::File winInstallDir = tempDir.getChildFile ("WinInstall");
        expect (storageDir.createDirectory());
        expect (winInstallDir.createDirectory());

        const juce::File mockGuiExe = winInstallDir.getChildFile ("VoxRack.exe");
        const juce::File mockCliExe = winInstallDir.getChildFile ("voxrack-cli.exe");
        expect (mockGuiExe.replaceWithText ("gui-0.1.0"));
        expect (mockCliExe.replaceWithText ("cli-0.1.0"));

        voxrack::VoxRackEngine engine;
        engine.prepareForTesting (48000.0, 512);
        voxrack::SceneManager sceneManager;
        voxrack::AgentTuningSession tuningSession;
        voxrack::LocalControlServer server (engine, sceneManager, nullptr, tuningSession);
        server.setExecutablePathOverride (mockGuiExe.getFullPathName());

        std::atomic<int> quitCount { 0 };
        server.onPrepareQuitForUpdate = [&quitCount]()
        {
            quitCount.fetch_add (1, std::memory_order_acq_rel);
        };

        expect (server.start (storageDir, 0));

        voxrack::RuntimeEndpointInfo endpoint;
        juce::String discoverErr;
        expect (voxrack::LocalControlClient::discoverEndpoint (storageDir, endpoint, discoverErr), discoverErr);
        expect (endpoint.pid > 0);
        expectEquals (endpoint.executablePath, mockGuiExe.getFullPathName());

        voxrack::LocalControlClient client (endpoint);

        // Non-POST to /v1/prepare-update-quit must return 405
        {
            juce::StreamingSocket rawSock;
            expect (rawSock.connect ("127.0.0.1", endpoint.port, 2000));
            const std::string getReq =
                "GET /v1/prepare-update-quit HTTP/1.1\r\n"
                "Host: 127.0.0.1:" + std::to_string (endpoint.port) + "\r\n"
                "Authorization: Bearer " + endpoint.token.toStdString() + "\r\n"
                "Connection: close\r\n\r\n";
            expect (rawSock.write (getReq.data(), static_cast<int> (getReq.size())) == static_cast<int> (getReq.size()));
            char buf[2048] {};
            std::string rawResp;
            while (rawSock.waitUntilReady (true, 1000) > 0)
            {
                const int n = rawSock.read (buf, sizeof (buf), false);
                if (n <= 0)
                    break;
                rawResp.append (buf, static_cast<size_t> (n));
            }
            rawSock.close();
            expect (juce::String (rawResp).contains ("405 Method Not Allowed"));
            expectEquals (quitCount.load (std::memory_order_acquire), 0);
        }

        // 1. Active recording returns 409 Conflict and refuses both prepareUpdateQuit and voxrack-cli update
        voxrack::RecordStemSelection sel {};
        sel.recordDry = true;
        expect (engine.getRecorder().startRecording (recDir, sel, 0));
        expect (engine.getRecorder().isRecording());

        {
            const auto status = client.getStatus();
            expect (status.ok, status.error);
            if (const auto* obj = status.data.getDynamicObject())
            {
                expect (static_cast<bool> (obj->getProperty ("isRecording")));
                expectEquals (obj->getProperty ("executablePath").toString(), mockGuiExe.getFullPathName());
            }

            const auto quitRes = client.prepareUpdateQuit();
            expect (! quitRes.ok);
            expectEquals (quitRes.httpStatus, 409);
            if (const auto* obj = quitRes.data.getDynamicObject())
                expect (static_cast<bool> (obj->getProperty ("isRecording")));
            expectEquals (quitCount.load (std::memory_order_acquire), 0);
        }

        {
            const juce::File zipFile = tempDir.getChildFile ("valid.zip");
            expect (writeZipFromEntries (zipFile, {
                { "VoxRack.exe", makeBlock ("GUI_99.0.0") },
                { "voxrack-cli.exe", makeBlock ("CLI_99.0.0") }
            }));
            const juce::String zipSha = voxrack::UpdateManager::computeFileSha256Hex (zipFile);

            auto transport = std::make_shared<MockHttpTransport>();
            ScriptedHopResponse apiResp;
            apiResp.statusCode = 200;
            apiResp.chunks = { makeReleaseJsonWithSizes ("sha256:" + zipSha, 1024, "sha256:" + zipSha, zipFile.getSize(), "v99.0.0") };
            transport->setResponse (voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, std::move (apiResp));

            bool swapCalled = false;
            voxrack::CliUpdateHooks hooks;
            hooks.transport = transport;
            hooks.platformOverride = voxrack::UpdatePlatform::WindowsX64;
            hooks.launchSwapOverride = [&swapCalled] (const voxrack::SwapPlan&, juce::String&)
            {
                swapCalled = true;
                return true;
            };

            juce::String out, err;
            const int rc = runCliHelper ({ "update", "--yes" }, storageDir, mockCliExe, {}, &hooks, out, err);
            expectEquals (rc, 1);
            expect (err.containsIgnoreCase ("recording"), "Expected recording error, got: " + err);
            expect (! swapCalled);
            expectEquals (quitCount.load (std::memory_order_acquire), 0);
            expectEquals (transport->requestedUrls.size(), 1); // Aborted before downloading asset
        }

        // 2. Stop recording -> 200 OK with pid, executablePath, and onPrepareQuitForUpdate fires
        engine.getRecorder().stopRecording();
        expect (! engine.getRecorder().isRecording());

        {
            const auto status = client.getStatus();
            expect (status.ok, status.error);
            if (const auto* obj = status.data.getDynamicObject())
                expect (! static_cast<bool> (obj->getProperty ("isRecording")));

            const auto quitRes = client.prepareUpdateQuit();
            expect (quitRes.ok, quitRes.error);
            expectEquals (quitRes.httpStatus, 200);
            if (const auto* obj = quitRes.data.getDynamicObject())
            {
                expect (static_cast<int> (obj->getProperty ("pid")) > 0);
                expectEquals (obj->getProperty ("executablePath").toString(), mockGuiExe.getFullPathName());
            }

            bool fired = false;
            for (int attempt = 0; attempt < 100; ++attempt)
            {
                if (quitCount.load (std::memory_order_acquire) == 1)
                {
                    fired = true;
                    break;
                }
                juce::Thread::sleep (10);
            }
            expect (fired, "onPrepareQuitForUpdate must fire after 200 OK");

            // Repeated POST /v1/prepare-update-quit on the same server run returns 200 OK but dispatches quit only once
            const auto secondQuitRes = client.prepareUpdateQuit();
            expect (secondQuitRes.ok, secondQuitRes.error);
            expectEquals (secondQuitRes.httpStatus, 200);
            juce::Thread::sleep (40);
            expectEquals (quitCount.load (std::memory_order_acquire), 1);
        }

        // 3. Callback calling server.stop() + concurrent prepareUpdateQuit + external stop() must never deadlock
        {
            server.stop();
            std::atomic<bool> callbackEntered { false };
            std::atomic<int> stopQuitCount { 0 };
            server.onPrepareQuitForUpdate = [&server, &stopQuitCount, &callbackEntered]()
            {
                callbackEntered.store (true, std::memory_order_release);
                juce::Thread::sleep (40);
                stopQuitCount.fetch_add (1, std::memory_order_acq_rel);
                server.stop();
            };
            expect (server.start (storageDir, 0));

            voxrack::RuntimeEndpointInfo restartEndpoint;
            juce::String restartErr;
            expect (voxrack::LocalControlClient::discoverEndpoint (storageDir, restartEndpoint, restartErr), restartErr);

            const double startMs = juce::Time::getMillisecondCounterHiRes();
            std::vector<std::thread> racers;
            std::vector<voxrack::ClientResult> raceResults (4);
            for (size_t i = 0; i < 4; ++i)
            {
                racers.emplace_back ([&restartEndpoint, &raceResults, i]()
                {
                    voxrack::LocalControlClient c (restartEndpoint);
                    raceResults[i] = c.prepareUpdateQuit (2000);
                });
            }

            // Wait until quitThread_ #1 is actively inside onPrepareQuitForUpdate before calling external stop()
            for (int attempt = 0; attempt < 200 && ! callbackEntered.load (std::memory_order_acquire); ++attempt)
                juce::Thread::sleep (5);
            expect (callbackEntered.load (std::memory_order_acquire), "At least one racer should enter quit callback");

            server.stop();

            for (auto& t : racers)
                t.join();

            const double elapsedMs = juce::Time::getMillisecondCounterHiRes() - startMs;
            expect (! server.isRunning());
            expect (elapsedMs < 2000.0, "Concurrent prepareUpdateQuit + stop() must not stall or deadlock (took " + juce::String (elapsedMs) + " ms)");
            expectEquals (stopQuitCount.load (std::memory_order_acquire), 1);
            for (const auto& r : raceResults)
                expect (r.ok || r.httpStatus == 0, "Concurrent prepareUpdateQuit either succeeded or server closed cleanly: " + r.error);
        }

        server.stop();
        tempDir.deleteRecursively();
    }

    void testCliUpdateCheckAndPromptModes()
    {
        beginTest ("voxrack-cli update --check [--json], [y/N] prompt abort, --json refusal, and unverified digest rejection");

        const juce::File tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("voxrack_cli_update_modes_" + juce::Uuid().toString());
        expect (tempDir.createDirectory());

        const juce::File storageDir = tempDir.getChildFile ("storage");
        expect (storageDir.createDirectory());
        const juce::File mockExe = tempDir.getChildFile ("voxrack-cli");
        expect (mockExe.replaceWithText ("cli"));

        const juce::String validSha = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

        // 1. --check --json with v99.0.0 -> updateAvailable == true, latestVersion == "99.0.0", hasVerifiedDigest == true
        {
            auto transport = std::make_shared<MockHttpTransport>();
            ScriptedHopResponse resp;
            resp.statusCode = 200;
            resp.chunks = { makeReleaseJsonWithDigests ("sha256:" + validSha, "sha256:" + validSha, {}, false, false, "v99.0.0") };
            transport->setResponse (voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, std::move (resp));

            voxrack::CliUpdateHooks hooks;
            hooks.transport = transport;

            juce::String out, err;
            const int rc = runCliHelper ({ "update", "--check", "--json" }, storageDir, mockExe, {}, &hooks, out, err);
            expectEquals (rc, 0);
            expect (err.isEmpty(), err);

            juce::var parsed;
            expect (juce::JSON::parse (out, parsed).wasOk(), "Output must be valid JSON: " + out);
            if (const auto* obj = parsed.getDynamicObject())
            {
                expect (static_cast<bool> (obj->getProperty ("ok")));
                expect (static_cast<bool> (obj->getProperty ("updateAvailable")));
                expectEquals (obj->getProperty ("latestVersion").toString(), juce::String ("99.0.0"));
                expect (static_cast<bool> (obj->getProperty ("hasVerifiedDigest")));
            }
        }

        // 2. --check with current version (== getAppVersion()) -> exits 0 and reports up to date
        {
            auto transport = std::make_shared<MockHttpTransport>();
            ScriptedHopResponse resp;
            resp.statusCode = 200;
            resp.chunks = { makeReleaseJsonWithDigests ("sha256:" + validSha, "sha256:" + validSha, {}, false, false, "v" + juce::String (voxrack::getAppVersion())) };
            transport->setResponse (voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, std::move (resp));

            voxrack::CliUpdateHooks hooks;
            hooks.transport = transport;

            juce::String out, err;
            const int rc = runCliHelper ({ "update", "--check" }, storageDir, mockExe, {}, &hooks, out, err);
            expectEquals (rc, 0);
            expect (err.isEmpty(), err);
            expect (out.containsIgnoreCase ("up to date"), "Expected up-to-date message, got: " + out);
        }

        // 3. Interactive prompt with "n\n" aborts cleanly (exit 0, no download/swap)
        {
            auto transport = std::make_shared<MockHttpTransport>();
            ScriptedHopResponse resp;
            resp.statusCode = 200;
            resp.chunks = { makeReleaseJsonWithDigests ("sha256:" + validSha, "sha256:" + validSha, {}, false, false, "v99.0.0") };
            transport->setResponse (voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, std::move (resp));

            bool swapCalled = false;
            voxrack::CliUpdateHooks hooks;
            hooks.transport = transport;
            hooks.launchSwapOverride = [&swapCalled] (const voxrack::SwapPlan&, juce::String&)
            {
                swapCalled = true;
                return true;
            };

            juce::String out, err;
            const int rc = runCliHelper ({ "update" }, storageDir, mockExe, "n\n", &hooks, out, err);
            expectEquals (rc, 0);
            expect (err.isEmpty(), err);
            expect (! swapCalled);
            expectEquals (transport->requestedUrls.size(), 1);
        }

        // 4. --json without --yes refuses interactive prompt with exit code 1
        {
            auto transport = std::make_shared<MockHttpTransport>();
            bool swapCalled = false;
            voxrack::CliUpdateHooks hooks;
            hooks.transport = transport;
            hooks.launchSwapOverride = [&swapCalled] (const voxrack::SwapPlan&, juce::String&)
            {
                swapCalled = true;
                return true;
            };

            juce::String out, err;
            const int rc = runCliHelper ({ "update", "--json" }, storageDir, mockExe, "y\n", &hooks, out, err);
            expectEquals (rc, 1);
            expect (err.isNotEmpty());
            expect (! swapCalled);
        }

        // 5. Missing SHA-256 digest (!hasVerifiedDigest) refuses unattended update with exit code 1
        {
            auto transport = std::make_shared<MockHttpTransport>();
            ScriptedHopResponse resp;
            resp.statusCode = 200;
            resp.chunks = { makeReleaseJsonWithDigests ({}, {}, {}, false, false, "v99.0.0") };
            transport->setResponse (voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, std::move (resp));

            bool swapCalled = false;
            voxrack::CliUpdateHooks hooks;
            hooks.transport = transport;
            hooks.launchSwapOverride = [&swapCalled] (const voxrack::SwapPlan&, juce::String&)
            {
                swapCalled = true;
                return true;
            };

            juce::String out, err;
            const int rc = runCliHelper ({ "update", "--yes" }, storageDir, mockExe, {}, &hooks, out, err);
            expectEquals (rc, 1);
            expect (err.isNotEmpty());
            expect (! swapCalled);
            expectEquals (transport->requestedUrls.size(), 1);
        }

        tempDir.deleteRecursively();
    }

    void testCliUpdateEndToEndStagingAndQuitCoordination()
    {
        beginTest ("voxrack-cli update --yes downloads, verifies SHA-256, stages, triggers prepareUpdateQuit, and launches swap");

        const juce::File tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("voxrack_cli_e2e_update_" + juce::Uuid().toString());
        expect (tempDir.createDirectory());

        // 1. Cross-platform ZIP staging + live LocalControlServer + --no-restart
        {
            const juce::File storageDir = tempDir.getChildFile ("storage_win");
            const juce::File winDir = tempDir.getChildFile ("WinInstall");
            expect (storageDir.createDirectory());
            expect (winDir.createDirectory());

            const juce::File winGui = winDir.getChildFile ("VoxRack.exe");
            const juce::File winCli = winDir.getChildFile ("voxrack-cli.exe");
            expect (winGui.replaceWithText ("gui-0.1.0"));
            expect (winCli.replaceWithText ("cli-0.1.0"));

            const juce::File zipPayload = tempDir.getChildFile ("payload.zip");
            expect (writeZipFromEntries (zipPayload, {
                { "VoxRack.exe", makeBlock ("GUI_99.0.0") },
                { "voxrack-cli.exe", makeBlock ("CLI_99.0.0") }
            }));

            juce::MemoryBlock zipBytes;
            expect (zipPayload.loadFileAsData (zipBytes));
            const juce::String zipSha = voxrack::UpdateManager::computeFileSha256Hex (zipPayload);
            expect (voxrack::UpdateManager::isValidSha256Hex (zipSha));

            voxrack::VoxRackEngine engine;
            engine.prepareForTesting (48000.0, 512);
            voxrack::SceneManager sceneManager;
            voxrack::AgentTuningSession tuningSession;
            voxrack::LocalControlServer server (engine, sceneManager, nullptr, tuningSession);
            server.setExecutablePathOverride (winGui.getFullPathName());

            std::atomic<bool> quitFired { false };
            server.onPrepareQuitForUpdate = [&quitFired]()
            {
                quitFired.store (true, std::memory_order_release);
            };
            expect (server.start (storageDir, 0));

            voxrack::RuntimeEndpointInfo endpoint;
            juce::String discoverErr;
            expect (voxrack::LocalControlClient::discoverEndpoint (storageDir, endpoint, discoverErr), discoverErr);
            const int serverPid = endpoint.pid;
            expect (serverPid > 0);

            auto transport = std::make_shared<MockHttpTransport>();
            {
                ScriptedHopResponse apiResp;
                apiResp.statusCode = 200;
                apiResp.chunks = {
                    makeReleaseJsonWithSizes ("sha256:" + zipSha, 1024, "sha256:" + zipSha,
                                              static_cast<juce::int64> (zipBytes.getSize()), "v99.0.0")
                };
                transport->setResponse (voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, std::move (apiResp));

                ScriptedHopResponse dlResp;
                dlResp.statusCode = 200;
                dlResp.binaryChunks = { zipBytes };
                transport->setResponse ("https://github.com/zq940222/VoxRack/releases/download/v99.0.0/VoxRack-Windows-x64.zip",
                                        std::move (dlResp));
            }

            voxrack::SwapPlan capturedPlan;
            int swapCalls = 0;
            voxrack::CliUpdateHooks hooks;
            hooks.transport = transport;
            hooks.platformOverride = voxrack::UpdatePlatform::WindowsX64;
            hooks.launchSwapOverride = [&capturedPlan, &swapCalls] (const voxrack::SwapPlan& plan, juce::String&)
            {
                ++swapCalls;
                capturedPlan = plan;
                return true;
            };

            juce::String out, err;
            const int rc = runCliHelper ({ "update", "--yes", "--no-restart" }, storageDir, winCli, {}, &hooks, out, err);
            expectEquals (rc, 0);
            expect (err.isEmpty(), err);
            expectEquals (swapCalls, 1);
            expect (capturedPlan.platform == voxrack::UpdatePlatform::WindowsX64);
            expect (! capturedPlan.relaunchGui);
            expectEquals (capturedPlan.waitGuiPid, serverPid);
            expectEquals (capturedPlan.waitCliPid, voxrack::UpdateInstaller::currentProcessId());
            expectEquals (capturedPlan.targetRoot.getFullPathName(), winDir.getFullPathName());
            expectEquals (capturedPlan.stagedPath.getFullPathName(), winDir.getChildFile (".voxrack-staged").getFullPathName());
            expectEquals (capturedPlan.stagedPath.getChildFile ("VoxRack.exe").loadFileAsString(), juce::String ("GUI_99.0.0"));
            expectEquals (capturedPlan.stagedPath.getChildFile ("voxrack-cli.exe").loadFileAsString(), juce::String ("CLI_99.0.0"));
            expect (storageDir.getChildFile ("updates/VoxRack-Windows-x64.zip").existsAsFile());

            bool gotQuit = false;
            for (int attempt = 0; attempt < 100; ++attempt)
            {
                if (quitFired.load (std::memory_order_acquire))
                {
                    gotQuit = true;
                    break;
                }
                juce::Thread::sleep (10);
            }
            expect (gotQuit, "prepareUpdateQuit callback must fire during update");

            // Without --no-restart and with --yes --json -> relaunchGui == true
            {
                auto transport2 = std::make_shared<MockHttpTransport>();
                ScriptedHopResponse apiResp2;
                apiResp2.statusCode = 200;
                apiResp2.chunks = {
                    makeReleaseJsonWithSizes ("sha256:" + zipSha, 1024, "sha256:" + zipSha,
                                              static_cast<juce::int64> (zipBytes.getSize()), "v99.0.0")
                };
                transport2->setResponse (voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, std::move (apiResp2));

                ScriptedHopResponse dlResp2;
                dlResp2.statusCode = 200;
                dlResp2.binaryChunks = { zipBytes };
                transport2->setResponse ("https://github.com/zq940222/VoxRack/releases/download/v99.0.0/VoxRack-Windows-x64.zip",
                                         std::move (dlResp2));

                voxrack::SwapPlan restartPlan;
                int restartSwapCalls = 0;
                voxrack::CliUpdateHooks hooks2;
                hooks2.transport = transport2;
                hooks2.platformOverride = voxrack::UpdatePlatform::WindowsX64;
                hooks2.launchSwapOverride = [&restartPlan, &restartSwapCalls] (const voxrack::SwapPlan& plan, juce::String&)
                {
                    ++restartSwapCalls;
                    restartPlan = plan;
                    return true;
                };

                juce::String out2, err2;
                const int rc2 = runCliHelper ({ "update", "--yes", "--json" }, storageDir, winCli, {}, &hooks2, out2, err2);
                expectEquals (rc2, 0);
                expect (err2.isEmpty(), err2);
                expectEquals (restartSwapCalls, 1);
                expect (restartPlan.relaunchGui);
                expectEquals (restartPlan.waitGuiPid, serverPid);

                juce::var parsed;
                expect (juce::JSON::parse (out2, parsed).wasOk(), out2);
                if (const auto* obj = parsed.getDynamicObject())
                {
                    expect (static_cast<bool> (obj->getProperty ("ok")));
                    expect (static_cast<bool> (obj->getProperty ("updated")));
                    expect (static_cast<bool> (obj->getProperty ("relaunchGui")));
                }
            }

            server.stop();

            // Offline GUI (no runtime.json) -> waitGuiPid == 0, relaunchGui == false
            {
                const juce::File offlineStorage = tempDir.getChildFile ("storage_offline");
                expect (offlineStorage.createDirectory());

                auto transport3 = std::make_shared<MockHttpTransport>();
                ScriptedHopResponse apiResp3;
                apiResp3.statusCode = 200;
                apiResp3.chunks = {
                    makeReleaseJsonWithSizes ("sha256:" + zipSha, 1024, "sha256:" + zipSha,
                                              static_cast<juce::int64> (zipBytes.getSize()), "v99.0.0")
                };
                transport3->setResponse (voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, std::move (apiResp3));

                ScriptedHopResponse dlResp3;
                dlResp3.statusCode = 200;
                dlResp3.binaryChunks = { zipBytes };
                transport3->setResponse ("https://github.com/zq940222/VoxRack/releases/download/v99.0.0/VoxRack-Windows-x64.zip",
                                         std::move (dlResp3));

                voxrack::SwapPlan offlinePlan;
                int offlineCalls = 0;
                voxrack::CliUpdateHooks hooks3;
                hooks3.transport = transport3;
                hooks3.platformOverride = voxrack::UpdatePlatform::WindowsX64;
                hooks3.launchSwapOverride = [&offlinePlan, &offlineCalls] (const voxrack::SwapPlan& plan, juce::String&)
                {
                    ++offlineCalls;
                    offlinePlan = plan;
                    return true;
                };

                juce::String out3, err3;
                const int rc3 = runCliHelper ({ "update", "--yes" }, offlineStorage, winCli, {}, &hooks3, out3, err3);
                expectEquals (rc3, 0);
                expect (err3.isEmpty(), err3);
                expectEquals (offlineCalls, 1);
                expectEquals (offlinePlan.waitGuiPid, 0);
                expect (! offlinePlan.relaunchGui);
            }

            // Standalone voxrack-cli.exe outside GUI dir falls back to running GUI's directory
            {
                const juce::File standaloneDir = tempDir.getChildFile ("StandalonePathBin");
                const juce::File guiDir = tempDir.getChildFile ("ProgramInstallDir");
                const juce::File guiStorage = tempDir.getChildFile ("storage_standalone_gui");
                expect (standaloneDir.createDirectory());
                expect (guiDir.createDirectory());
                expect (guiStorage.createDirectory());

                const juce::File standaloneCli = standaloneDir.getChildFile ("voxrack-cli.exe");
                const juce::File installedGui = guiDir.getChildFile ("VoxRack.exe");
                expect (standaloneCli.replaceWithText ("standalone-cli-0.1.0"));
                expect (installedGui.replaceWithText ("installed-gui-0.1.0"));

                voxrack::VoxRackEngine guiEngine;
                guiEngine.prepareForTesting (48000.0, 512);
                voxrack::SceneManager guiScenes;
                voxrack::AgentTuningSession guiTuning;
                voxrack::LocalControlServer guiServer (guiEngine, guiScenes, nullptr, guiTuning);
                guiServer.setExecutablePathOverride (installedGui.getFullPathName());
                std::atomic<bool> guiQuitFired { false };
                guiServer.onPrepareQuitForUpdate = [&guiQuitFired]()
                {
                    guiQuitFired.store (true, std::memory_order_release);
                };
                expect (guiServer.start (guiStorage, 0));

                auto guiTransport = std::make_shared<MockHttpTransport>();
                ScriptedHopResponse apiRespGui;
                apiRespGui.statusCode = 200;
                apiRespGui.chunks = {
                    makeReleaseJsonWithSizes ("sha256:" + zipSha, 1024, "sha256:" + zipSha,
                                              static_cast<juce::int64> (zipBytes.getSize()), "v99.0.0")
                };
                guiTransport->setResponse (voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, std::move (apiRespGui));

                ScriptedHopResponse dlRespGui;
                dlRespGui.statusCode = 200;
                dlRespGui.binaryChunks = { zipBytes };
                guiTransport->setResponse ("https://github.com/zq940222/VoxRack/releases/download/v99.0.0/VoxRack-Windows-x64.zip",
                                           std::move (dlRespGui));

                voxrack::SwapPlan guiPlan;
                int guiSwapCalls = 0;
                voxrack::CliUpdateHooks guiHooks;
                guiHooks.transport = guiTransport;
                guiHooks.platformOverride = voxrack::UpdatePlatform::WindowsX64;
                guiHooks.launchSwapOverride = [&guiPlan, &guiSwapCalls] (const voxrack::SwapPlan& plan, juce::String&)
                {
                    ++guiSwapCalls;
                    guiPlan = plan;
                    return true;
                };

                juce::String outGui, errGui;
                const int rcGui = runCliHelper ({ "update", "--yes", "--no-restart" },
                                                guiStorage, standaloneCli, {}, &guiHooks, outGui, errGui);
                expectEquals (rcGui, 0);
                expect (errGui.isEmpty(), errGui);
                expectEquals (guiSwapCalls, 1);
                expectEquals (guiPlan.targetRoot.getFullPathName(), guiDir.getFullPathName());
                expectEquals (guiPlan.stagedPath.getFullPathName(), guiDir.getChildFile (".voxrack-staged").getFullPathName());
                expect (guiDir.getChildFile (".voxrack-staged/VoxRack.exe").existsAsFile());
                expect (! standaloneDir.getChildFile (".voxrack-staged").exists());

                bool guiGotQuit = false;
                for (int attempt = 0; attempt < 100; ++attempt)
                {
                    if (guiQuitFired.load (std::memory_order_acquire))
                    {
                        guiGotQuit = true;
                        break;
                    }
                    juce::Thread::sleep (10);
                }
                expect (guiGotQuit, "prepareUpdateQuit must fire for standalone CLI targeting GUI install dir");
                guiServer.stop();
            }

            // launchSwapOverride failure cleans up stagedPath
            {
                const juce::File failStorage = tempDir.getChildFile ("storage_swap_fail");
                expect (failStorage.createDirectory());

                auto failTransport = std::make_shared<MockHttpTransport>();
                ScriptedHopResponse apiRespFail;
                apiRespFail.statusCode = 200;
                apiRespFail.chunks = {
                    makeReleaseJsonWithSizes ("sha256:" + zipSha, 1024, "sha256:" + zipSha,
                                              static_cast<juce::int64> (zipBytes.getSize()), "v99.0.0")
                };
                failTransport->setResponse (voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, std::move (apiRespFail));

                ScriptedHopResponse dlRespFail;
                dlRespFail.statusCode = 200;
                dlRespFail.binaryChunks = { zipBytes };
                failTransport->setResponse ("https://github.com/zq940222/VoxRack/releases/download/v99.0.0/VoxRack-Windows-x64.zip",
                                            std::move (dlRespFail));

                juce::File attemptedStagedPath;
                voxrack::CliUpdateHooks failHooks;
                failHooks.transport = failTransport;
                failHooks.platformOverride = voxrack::UpdatePlatform::WindowsX64;
                failHooks.launchSwapOverride = [&attemptedStagedPath] (const voxrack::SwapPlan& plan, juce::String& errorOut)
                {
                    attemptedStagedPath = plan.stagedPath;
                    errorOut = "Simulated swap launch failure";
                    return false;
                };

                juce::String outFail, errFail;
                const int rcFail = runCliHelper ({ "update", "--yes" }, failStorage, winCli, {}, &failHooks, outFail, errFail);
                expectEquals (rcFail, 1);
                expect (errFail.contains ("Simulated swap launch failure"), errFail);
                expect (attemptedStagedPath != juce::File());
                expect (! attemptedStagedPath.exists(), "Failed swap launch must remove stagedPath");
            }

#if ! JUCE_WINDOWS
            // Standalone voxrack-cli.exe with read-only GUI install dir triggers FallbackManualReveal without staging in CLI dir
            if (::geteuid() != 0)
            {
                const juce::File standaloneDir = tempDir.getChildFile ("StandaloneRoBin");
                const juce::File lockedGuiDir = tempDir.getChildFile ("LockedProgramDir");
                const juce::File roGuiStorage = tempDir.getChildFile ("storage_standalone_ro_gui");
                expect (standaloneDir.createDirectory());
                expect (lockedGuiDir.createDirectory());
                expect (roGuiStorage.createDirectory());

                const juce::File standaloneCli = standaloneDir.getChildFile ("voxrack-cli.exe");
                const juce::File lockedGui = lockedGuiDir.getChildFile ("VoxRack.exe");
                expect (standaloneCli.replaceWithText ("standalone-cli-0.1.0"));
                expect (lockedGui.replaceWithText ("locked-gui-0.1.0"));

                ScopedDirModeGuard roGuard { lockedGuiDir, 0755 };
                expectEquals (::chmod (lockedGuiDir.getFullPathName().toRawUTF8(), 0555), 0);

                voxrack::VoxRackEngine roEngine;
                roEngine.prepareForTesting (48000.0, 512);
                voxrack::SceneManager roScenes;
                voxrack::AgentTuningSession roTuning;
                voxrack::LocalControlServer roServer (roEngine, roScenes, nullptr, roTuning);
                roServer.setExecutablePathOverride (lockedGui.getFullPathName());
                std::atomic<bool> roQuitFired { false };
                roServer.onPrepareQuitForUpdate = [&roQuitFired]()
                {
                    roQuitFired.store (true, std::memory_order_release);
                };
                expect (roServer.start (roGuiStorage, 0));

                auto roWinTransport = std::make_shared<MockHttpTransport>();
                ScriptedHopResponse apiRespRoWin;
                apiRespRoWin.statusCode = 200;
                apiRespRoWin.chunks = {
                    makeReleaseJsonWithSizes ("sha256:" + zipSha, 1024, "sha256:" + zipSha,
                                              static_cast<juce::int64> (zipBytes.getSize()), "v99.0.0")
                };
                roWinTransport->setResponse (voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, std::move (apiRespRoWin));

                ScriptedHopResponse dlRespRoWin;
                dlRespRoWin.statusCode = 200;
                dlRespRoWin.binaryChunks = { zipBytes };
                roWinTransport->setResponse ("https://github.com/zq940222/VoxRack/releases/download/v99.0.0/VoxRack-Windows-x64.zip",
                                             std::move (dlRespRoWin));

                juce::File revealedWinPkg;
                bool roWinSwapCalled = false;
                voxrack::CliUpdateHooks roWinHooks;
                roWinHooks.transport = roWinTransport;
                roWinHooks.platformOverride = voxrack::UpdatePlatform::WindowsX64;
                roWinHooks.revealPackageOverride = [&revealedWinPkg] (const juce::File& pkg)
                {
                    revealedWinPkg = pkg;
                };
                roWinHooks.launchSwapOverride = [&roWinSwapCalled] (const voxrack::SwapPlan&, juce::String&)
                {
                    roWinSwapCalled = true;
                    return true;
                };

                juce::String outRoWin, errRoWin;
                const int rcRoWin = runCliHelper ({ "update", "--yes" },
                                                  roGuiStorage, standaloneCli, {}, &roWinHooks, outRoWin, errRoWin);
                expectEquals (rcRoWin, 1);
                expect (! roWinSwapCalled);
                expect (! roQuitFired.load (std::memory_order_acquire));
                expect (! standaloneDir.getChildFile (".voxrack-staged").exists());
                expectEquals (revealedWinPkg.getFullPathName(),
                              roGuiStorage.getChildFile ("updates/VoxRack-Windows-x64.zip").getFullPathName());
                expect (revealedWinPkg.existsAsFile());

                roServer.stop();
            }
#endif

            // Relative or malformed executablePath in runtime.json safely falls back to selfExe without asserting
            {
                const juce::File fallbackDir = tempDir.getChildFile ("RelPathFallback");
                const juce::File fallbackStorage = tempDir.getChildFile ("storage_rel_fallback");
                expect (fallbackDir.createDirectory());
                expect (fallbackStorage.createDirectory());

                const juce::File fallbackCli = fallbackDir.getChildFile ("voxrack-cli.exe");
                expect (fallbackCli.replaceWithText ("cli-0.1.0"));

                voxrack::VoxRackEngine relEngine;
                relEngine.prepareForTesting (48000.0, 512);
                voxrack::SceneManager relScenes;
                voxrack::AgentTuningSession relTuning;
                voxrack::LocalControlServer relServer (relEngine, relScenes, nullptr, relTuning);
                relServer.setExecutablePathOverride ("VoxRack.exe");
                expect (relServer.start (fallbackStorage, 0));

                auto relTransport = std::make_shared<MockHttpTransport>();
                ScriptedHopResponse apiRespRel;
                apiRespRel.statusCode = 200;
                apiRespRel.chunks = {
                    makeReleaseJsonWithSizes ("sha256:" + zipSha, 1024, "sha256:" + zipSha,
                                              static_cast<juce::int64> (zipBytes.getSize()), "v99.0.0")
                };
                relTransport->setResponse (voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, std::move (apiRespRel));

                ScriptedHopResponse dlRespRel;
                dlRespRel.statusCode = 200;
                dlRespRel.binaryChunks = { zipBytes };
                relTransport->setResponse ("https://github.com/zq940222/VoxRack/releases/download/v99.0.0/VoxRack-Windows-x64.zip",
                                           std::move (dlRespRel));

                voxrack::SwapPlan relPlan;
                int relSwapCalls = 0;
                voxrack::CliUpdateHooks relHooks;
                relHooks.transport = relTransport;
                relHooks.platformOverride = voxrack::UpdatePlatform::WindowsX64;
                relHooks.launchSwapOverride = [&relPlan, &relSwapCalls] (const voxrack::SwapPlan& plan, juce::String&)
                {
                    ++relSwapCalls;
                    relPlan = plan;
                    return true;
                };

                juce::String outRel, errRel;
                const int rcRel = runCliHelper ({ "update", "--yes", "--no-restart" },
                                                fallbackStorage, fallbackCli, {}, &relHooks, outRel, errRel);
                expectEquals (rcRel, 0);
                expect (errRel.isEmpty(), errRel);
                expectEquals (relSwapCalls, 1);
                expectEquals (relPlan.targetRoot.getFullPathName(), fallbackDir.getFullPathName());
                expectEquals (relPlan.stagedPath.getFullPathName(), fallbackDir.getChildFile (".voxrack-staged").getFullPathName());

                // Also verify macOS relative/malformed runtime.json path falls back cleanly to selfExe
                relServer.setExecutablePathOverride ("relative/VoxRack.app/Contents/MacOS/VoxRack");
                relTransport->setResponse (voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, ScriptedHopResponse {
                    200, {}, {
                        makeReleaseJsonWithSizes ("sha256:" + zipSha, static_cast<juce::int64> (zipBytes.getSize()),
                                                  "sha256:" + zipSha, static_cast<juce::int64> (zipBytes.getSize()), "v99.0.0")
                    }, {}, -1, false, false, {}
                });
                relTransport->setResponse ("https://github.com/zq940222/VoxRack/releases/download/v99.0.0/VoxRack-macOS.dmg", ScriptedHopResponse {
                    200, {}, {}, { zipBytes }, -1, false, false, {}
                });

                bool macRelRevealCalled = false;
                bool macRelSwapCalled = false;
                voxrack::CliUpdateHooks macRelHooks;
                macRelHooks.transport = relTransport;
                macRelHooks.platformOverride = voxrack::UpdatePlatform::MacOS;
                macRelHooks.revealPackageOverride = [&macRelRevealCalled] (const juce::File&)
                {
                    macRelRevealCalled = true;
                };
                macRelHooks.launchSwapOverride = [&macRelSwapCalled] (const voxrack::SwapPlan&, juce::String&)
                {
                    macRelSwapCalled = true;
                    return true;
                };

                juce::String outMacRel, errMacRel;
                const int rcMacRel = runCliHelper ({ "update", "--yes" },
                                                   fallbackStorage, fallbackCli, {}, &macRelHooks, outMacRel, errMacRel);
                expectEquals (rcMacRel, 1);
                expect (macRelRevealCalled);
                expect (! macRelSwapCalled);

                relServer.stop();
            }
        }

#if JUCE_MAC
        // 2. Real macOS .dmg end-to-end staging + FallbackManualReveal on /Volumes
        {
            const juce::File mntRoot = tempDir.getChildFile ("mac_dmg_src");
            const juce::File mntGui = mntRoot.getChildFile ("VoxRack.app/Contents/MacOS/VoxRack");
            const juce::File mntCli = mntRoot.getChildFile ("VoxRack.app/Contents/MacOS/voxrack-cli");
            expect (mntGui.getParentDirectory().createDirectory());
            expect (mntGui.replaceWithText ("gui-99.0.0"));
            expect (mntCli.replaceWithText ("cli-99.0.0"));

            const juce::File dmgFile = tempDir.getChildFile ("VoxRack-test-99.dmg");
            if (! createTestDmg (mntRoot, dmgFile, "VoxRackTest99", "UDZO"))
            {
                tempDir.deleteRecursively();
                return;
            }

            juce::MemoryBlock dmgBytes;
            expect (dmgFile.loadFileAsData (dmgBytes));
            const juce::String dmgSha = voxrack::UpdateManager::computeFileSha256Hex (dmgFile);

            const juce::File storageDir = tempDir.getChildFile ("storage_mac");
            const juce::File appsDir = tempDir.getChildFile ("Apps");
            const juce::File appBundle = appsDir.getChildFile ("VoxRack.app");
            const juce::File appGui = appBundle.getChildFile ("Contents/MacOS/VoxRack");
            const juce::File appCli = appBundle.getChildFile ("Contents/MacOS/voxrack-cli");
            expect (storageDir.createDirectory());
            expect (appGui.getParentDirectory().createDirectory());
            expect (appGui.replaceWithText ("gui-0.1.0"));
            expect (appCli.replaceWithText ("cli-0.1.0"));

            voxrack::VoxRackEngine engine;
            engine.prepareForTesting (48000.0, 512);
            voxrack::SceneManager sceneManager;
            voxrack::AgentTuningSession tuningSession;
            voxrack::LocalControlServer server (engine, sceneManager, nullptr, tuningSession);
            server.setExecutablePathOverride (appGui.getFullPathName());
            std::atomic<bool> macQuitFired { false };
            server.onPrepareQuitForUpdate = [&macQuitFired]()
            {
                macQuitFired.store (true, std::memory_order_release);
            };
            expect (server.start (storageDir, 0));

            voxrack::RuntimeEndpointInfo endpoint;
            juce::String discoverErr;
            expect (voxrack::LocalControlClient::discoverEndpoint (storageDir, endpoint, discoverErr), discoverErr);

            auto transport = std::make_shared<MockHttpTransport>();
            {
                ScriptedHopResponse apiResp;
                apiResp.statusCode = 200;
                apiResp.chunks = {
                    makeReleaseJsonWithSizes ("sha256:" + dmgSha, static_cast<juce::int64> (dmgBytes.getSize()),
                                              "sha256:" + dmgSha, 2048, "v99.0.0")
                };
                transport->setResponse (voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, std::move (apiResp));

                ScriptedHopResponse dlResp;
                dlResp.statusCode = 200;
                dlResp.binaryChunks = { dmgBytes };
                transport->setResponse ("https://github.com/zq940222/VoxRack/releases/download/v99.0.0/VoxRack-macOS.dmg",
                                        std::move (dlResp));
            }

            voxrack::SwapPlan macPlan;
            int macSwapCalls = 0;
            voxrack::CliUpdateHooks hooks;
            hooks.transport = transport;
            hooks.platformOverride = voxrack::UpdatePlatform::MacOS;
            hooks.launchSwapOverride = [&macPlan, &macSwapCalls] (const voxrack::SwapPlan& plan, juce::String&)
            {
                ++macSwapCalls;
                macPlan = plan;
                return true;
            };

            juce::String out, err;
            const int rc = runCliHelper ({ "update", "--yes", "--no-restart" }, storageDir, appCli, {}, &hooks, out, err);
            expectEquals (rc, 0);
            expect (err.isEmpty(), err);
            expectEquals (macSwapCalls, 1);
            expect (macPlan.platform == voxrack::UpdatePlatform::MacOS);
            expect (! macPlan.relaunchGui);
            expectEquals (macPlan.waitGuiPid, endpoint.pid);
            expectEquals (macPlan.targetRoot.getFullPathName(), appBundle.getFullPathName());
            expectEquals (macPlan.stagedPath.getFullPathName(), appsDir.getChildFile (".VoxRack.app.staged").getFullPathName());
            expectEquals (macPlan.stagedPath.getChildFile ("Contents/MacOS/VoxRack").loadFileAsString(), juce::String ("gui-99.0.0"));

            bool gotMacQuit = false;
            for (int attempt = 0; attempt < 100; ++attempt)
            {
                if (macQuitFired.load (std::memory_order_acquire))
                {
                    gotMacQuit = true;
                    break;
                }
                juce::Thread::sleep (10);
            }
            expect (gotMacQuit, "prepareUpdateQuit callback must fire on macOS update");

            server.stop();

            // Read-only /Volumes path triggers FallbackManualReveal without launching swap
            {
                const juce::File roStorage = tempDir.getChildFile ("storage_ro");
                expect (roStorage.createDirectory());

                auto roTransport = std::make_shared<MockHttpTransport>();
                ScriptedHopResponse apiRespRo;
                apiRespRo.statusCode = 200;
                apiRespRo.chunks = {
                    makeReleaseJsonWithSizes ("sha256:" + dmgSha, static_cast<juce::int64> (dmgBytes.getSize()),
                                              "sha256:" + dmgSha, 2048, "v99.0.0")
                };
                roTransport->setResponse (voxrack::UpdateManager::kDefaultLatestReleaseApiUrl, std::move (apiRespRo));

                ScriptedHopResponse dlRespRo;
                dlRespRo.statusCode = 200;
                dlRespRo.binaryChunks = { dmgBytes };
                roTransport->setResponse ("https://github.com/zq940222/VoxRack/releases/download/v99.0.0/VoxRack-macOS.dmg",
                                          std::move (dlRespRo));

                juce::File revealedFile;
                bool roSwapCalled = false;
                voxrack::CliUpdateHooks roHooks;
                roHooks.transport = roTransport;
                roHooks.platformOverride = voxrack::UpdatePlatform::MacOS;
                roHooks.revealPackageOverride = [&revealedFile] (const juce::File& pkg)
                {
                    revealedFile = pkg;
                };
                roHooks.launchSwapOverride = [&roSwapCalled] (const voxrack::SwapPlan&, juce::String&)
                {
                    roSwapCalled = true;
                    return true;
                };

                juce::String outRo, errRo;
                const juce::File volCli ("/Volumes/VoxRack/VoxRack.app/Contents/MacOS/voxrack-cli");
                const int rcRo = runCliHelper ({ "update", "--yes" }, roStorage, volCli, {}, &roHooks, outRo, errRo);
                expectEquals (rcRo, 1);
                expect (! roSwapCalled);
                expectEquals (revealedFile.getFullPathName(),
                              roStorage.getChildFile ("updates/VoxRack-macOS.dmg").getFullPathName());
                expect (revealedFile.existsAsFile());
            }
        }
#endif

        tempDir.deleteRecursively();
    }

    void testUiSettingsAndMessageThreadQuitCoordination()
    {
        beginTest ("UpdaterSettings skip-version preservation/clearing and MessageManager quit dispatch");

        const juce::File tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("voxrack_ui_coord_test_" + juce::Uuid().toString());
        expect (tempDir.createDirectory());

        // 1. Settings Tab 3 toggle preserves skippedVersion; manual check clears skippedVersion while preserving autoCheckOnStartup
        {
            const juce::File storageDir = tempDir.getChildFile ("settings");
            expect (storageDir.createDirectory());

            voxrack::UpdaterSettings initial;
            initial.autoCheckOnStartup = false;
            initial.skippedVersion = "0.2.0";
            expect (voxrack::UpdateManager::saveSettings (storageDir, initial));

            // Toggle autoCheckOnStartup ON (like VersionUpdateTab::autoCheckToggle_)
            auto toggled = voxrack::UpdateManager::loadSettings (storageDir);
            toggled.autoCheckOnStartup = true;
            expect (voxrack::UpdateManager::saveSettings (storageDir, toggled));

            const auto afterToggle = voxrack::UpdateManager::loadSettings (storageDir);
            expect (afterToggle.autoCheckOnStartup);
            expectEquals (afterToggle.skippedVersion, juce::String ("0.2.0"));

            // Clear skippedVersion on manual check (like VersionUpdateTab::handleCheckNowClicked)
            auto cleared = voxrack::UpdateManager::loadSettings (storageDir);
            cleared.skippedVersion.clear();
            expect (voxrack::UpdateManager::saveSettings (storageDir, cleared));

            const auto afterClear = voxrack::UpdateManager::loadSettings (storageDir);
            expect (afterClear.autoCheckOnStartup);
            expectEquals (afterClear.skippedVersion, juce::String());
        }

        // 2. MainComponent-style onPrepareQuitForUpdate marshals cleanly onto MessageManager thread
        {
            if (auto* mm = juce::MessageManager::getInstanceWithoutCreating();
                mm != nullptr && mm->hasStopMessageBeenSent())
            {
                juce::MessageManager::deleteInstance();
                juce::MessageManager::getInstance();
            }

            const juce::File ipcStorage = tempDir.getChildFile ("ipc");
            const juce::File recDir = tempDir.getChildFile ("rec");
            expect (ipcStorage.createDirectory());

            voxrack::VoxRackEngine engine;
            engine.prepareForTesting (48000.0, 512);
            voxrack::SceneManager sceneManager;
            voxrack::AgentTuningSession tuningSession;
            voxrack::LocalControlServer server (engine, sceneManager, nullptr, tuningSession);

            std::atomic<bool> quitExecutedOnMessageThread { false };
            std::atomic<int> messageThreadQuitCount { 0 };

            server.onPrepareQuitForUpdate = [&engine, &quitExecutedOnMessageThread, &messageThreadQuitCount]()
            {
                juce::MessageManager::callAsync ([&engine, &quitExecutedOnMessageThread, &messageThreadQuitCount]()
                {
                    if (engine.getRecorder().isRecording())
                        return;

                    if (auto* mm = juce::MessageManager::getInstanceWithoutCreating())
                        quitExecutedOnMessageThread.store (mm->isThisTheMessageThread(), std::memory_order_release);

                    messageThreadQuitCount.fetch_add (1, std::memory_order_acq_rel);
                });
            };

            expect (server.start (ipcStorage, 0));

            voxrack::RuntimeEndpointInfo endpoint;
            juce::String discoverErr;
            expect (voxrack::LocalControlClient::discoverEndpoint (ipcStorage, endpoint, discoverErr), discoverErr);
            voxrack::LocalControlClient client (endpoint);

            // Recording active => 409 and no quit dispatched
            voxrack::RecordStemSelection sel {};
            sel.recordDry = true;
            expect (engine.getRecorder().startRecording (recDir, sel, 0));
            const auto recQuitRes = client.prepareUpdateQuit();
            expect (! recQuitRes.ok);
            expectEquals (recQuitRes.httpStatus, 409);
            engine.getRecorder().stopRecording();

            // Recording stopped => 200 and quit runs on MessageManager thread when message loop pumps
            const auto okQuitRes = client.prepareUpdateQuit();
            expect (okQuitRes.ok, okQuitRes.error);
            expectEquals (okQuitRes.httpStatus, 200);

            const double deadlineMs = juce::Time::getMillisecondCounterHiRes() + 3000.0;
            while (messageThreadQuitCount.load (std::memory_order_acquire) == 0
                   && juce::Time::getMillisecondCounterHiRes() < deadlineMs)
            {
               #if JUCE_MAC
                CFRunLoopRunInMode (kCFRunLoopDefaultMode, 0.005, true);
               #elif JUCE_WINDOWS
                MSG msg {};
                while (PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE))
                {
                    TranslateMessage (&msg);
                    DispatchMessageW (&msg);
                }
               #else
                juce::Thread::sleep (5);
               #endif
            }

            expectEquals (messageThreadQuitCount.load (std::memory_order_acquire), 1);
            expect (quitExecutedOnMessageThread.load (std::memory_order_acquire));

            server.stop();
        }

        tempDir.deleteRecursively();
    }
};

static UpdaterTests updaterTests;

} // namespace
