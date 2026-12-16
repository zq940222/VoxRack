#pragma once

#include <juce_core/juce_core.h>

#include <atomic>
#include <functional>
#include <memory>

namespace voxrack {

enum class UpdatePlatform
{
    MacOS,
    WindowsX64
};

struct ReleaseAssetInfo
{
    juce::String name;
    juce::String downloadUrl;
    juce::int64 sizeBytes = 0;
    juce::String sha256Hex; // lowercase 64-char hex, empty if unverified
};

struct UpdateCheckResult
{
    bool ok = false;
    bool updateAvailable = false;
    bool hasVerifiedDigest = false;
    juce::String currentVersion;
    juce::String latestVersion;
    juce::String tagName;
    juce::String releaseName;
    juce::String releaseNotes;
    juce::String htmlUrl;
    juce::String publishedAt;
    ReleaseAssetInfo asset;
    juce::String error;
};

struct UpdaterSettings
{
    bool autoCheckOnStartup = true;
    juce::String skippedVersion;
};

class HttpTransport
{
public:
    virtual ~HttpTransport() = default;
    using ChunkCallback = std::function<bool (const void* data, size_t numBytes, juce::int64 contentLength)>;

    // Executes a SINGLE HTTP GET hop (MUST NOT auto-follow redirects).
    virtual bool getSingleHop (const juce::String& url,
                               std::atomic<bool>& cancelFlag,
                               int& outStatusCode,
                               juce::StringPairArray& outHeaders,
                               const ChunkCallback& onChunk,
                               juce::String& errorOut) = 0;
};

class JuceWebHttpTransport final : public HttpTransport
{
public:
    explicit JuceWebHttpTransport (int connectionTimeoutMs = 15000);
    bool getSingleHop (const juce::String& url,
                       std::atomic<bool>& cancelFlag,
                       int& outStatusCode,
                       juce::StringPairArray& outHeaders,
                       const ChunkCallback& onChunk,
                       juce::String& errorOut) override;

private:
    int timeoutMs_;
};

class UpdateManager
{
public:
    static constexpr const char* kDefaultLatestReleaseApiUrl =
        "https://api.github.com/repos/zq940222/VoxRack/releases/latest";
    static constexpr const char* kDefaultReleasesPageUrl =
        "https://github.com/zq940222/VoxRack/releases";
    static constexpr int kMaxRedirects = 5;

    UpdateManager();
    explicit UpdateManager (std::shared_ptr<HttpTransport> transport,
                            juce::String latestReleaseApiUrl = kDefaultLatestReleaseApiUrl,
                            juce::String mirrorOrigin = {});

    static UpdatePlatform currentPlatform() noexcept;
    static bool isTrustedGitHubHttpsUrl (const juce::String& url) noexcept;
    static bool isValidSha256Hex (const juce::String& hex) noexcept;
    static juce::String computeFileSha256Hex (const juce::File& file);
    static juce::String parseSha256SumsForAsset (const juce::String& sumsText,
                                                 const juce::String& assetFileName);
    static UpdateCheckResult parseGitHubReleaseJson (const juce::String& jsonText,
                                                     const juce::String& currentVersion,
                                                     UpdatePlatform platform,
                                                     juce::String* outSha256SumsUrl = nullptr);

    static UpdaterSettings loadSettings (const juce::File& storageDir);
    static bool saveSettings (const juce::File& storageDir, const UpdaterSettings& settings);

    UpdateCheckResult checkForUpdatesSync (std::atomic<bool>& cancelFlag,
                                           UpdatePlatform platform = currentPlatform(),
                                           const juce::String& currentVersionOverride = {});

    using ProgressCallback = std::function<void (juce::int64 downloadedBytes, juce::int64 totalBytes)>;
    bool downloadAndVerifyAssetSync (const ReleaseAssetInfo& asset,
                                     const juce::File& destinationFile,
                                     std::atomic<bool>& cancelFlag,
                                     const ProgressCallback& onProgress,
                                     juce::String& errorOut,
                                     bool allowUnverifiedManualDownload = false);

private:
    bool fetchWithVerifiedRedirects (const juce::String& initialUrl,
                                     std::atomic<bool>& cancelFlag,
                                     juce::int64 maxBytes,
                                     int& outStatusCode,
                                     const HttpTransport::ChunkCallback& onChunk,
                                     juce::String& errorOut);

    std::shared_ptr<HttpTransport> transport_;
    juce::String latestReleaseApiUrl_;
    juce::String mirrorOrigin_;
    bool downloadOnce (const ReleaseAssetInfo&, const juce::String& url, const juce::File&,
                       std::atomic<bool>&, const ProgressCallback&, juce::String&);
};

} // namespace voxrack
