#include "update/UpdateManager.h"

#include "VoxRackVersion.h"
#include "update/SemVer.h"

#include <juce_cryptography/juce_cryptography.h>

#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

namespace voxrack {
namespace {

constexpr juce::int64 kMaxMetadataBytes = 2LL * 1024LL * 1024LL;
constexpr juce::int64 kMaxAssetBytes = 512LL * 1024LL * 1024LL;
constexpr const char* kSettingsFileName = "updater_settings.json";

bool isAsciiHexDigit (juce::juce_wchar c) noexcept
{
    return (c >= '0' && c <= '9')
        || (c >= 'a' && c <= 'f')
        || (c >= 'A' && c <= 'F');
}

bool isRedirectStatusCode (int statusCode) noexcept
{
    return statusCode == 301
        || statusCode == 302
        || statusCode == 303
        || statusCode == 307
        || statusCode == 308;
}

bool isSuccessStatusCode (int statusCode) noexcept
{
    return statusCode >= 200 && statusCode < 300;
}

juce::String findHeaderCaseInsensitive (const juce::StringPairArray& headers, const juce::String& targetKey)
{
    const auto& keys = headers.getAllKeys();
    const auto& values = headers.getAllValues();

    for (int i = 0; i < keys.size(); ++i)
    {
        if (keys[i].equalsIgnoreCase (targetKey))
            return values[i].trim();
    }

    return {};
}

juce::String extractUrlOrigin (const juce::String& url)
{
    if (! url.startsWithIgnoreCase ("https://"))
        return {};

    const int schemeLen = 8;
    const juce::String afterScheme = url.substring (schemeLen);
    int authorityEnd = afterScheme.length();

    for (const juce::juce_wchar delim : { juce::juce_wchar ('/'), juce::juce_wchar ('?'), juce::juce_wchar ('#') })
    {
        const int pos = afterScheme.indexOfChar (delim);
        if (pos >= 0 && pos < authorityEnd)
            authorityEnd = pos;
    }

    if (authorityEnd <= 0)
        return {};

    return url.substring (0, schemeLen + authorityEnd);
}

bool isGitHubApiUrl (const juce::String& url) noexcept
{
    const juce::String origin = extractUrlOrigin (url).toLowerCase();
    return origin == "https://api.github.com" || origin == "https://api.github.com:443";
}

juce::String resolveRedirectUrl (const juce::String& currentUrl, const juce::String& location)
{
    const juce::String trimmed = location.trim();
    if (trimmed.isEmpty())
        return {};

    if (trimmed.startsWith ("//"))
        return "https:" + trimmed;

    if (trimmed.startsWithChar ('/'))
    {
        const juce::String origin = extractUrlOrigin (currentUrl);
        if (origin.isEmpty())
            return {};

        return origin + trimmed;
    }

    return trimmed;
}

juce::String readJsonStringProp (const juce::DynamicObject* obj, const juce::Identifier& key)
{
    if (obj == nullptr || ! obj->hasProperty (key))
        return {};

    const juce::var& value = obj->getProperty (key);
    return value.isString() ? value.toString() : juce::String();
}

bool readJsonBoolProp (const juce::DynamicObject* obj, const juce::Identifier& key, bool fallback)
{
    if (obj == nullptr || ! obj->hasProperty (key))
        return fallback;

    const juce::var& value = obj->getProperty (key);
    return value.isBool() ? static_cast<bool> (value) : fallback;
}

juce::int64 readJsonInt64Prop (const juce::DynamicObject* obj, const juce::Identifier& key, juce::int64 fallback)
{
    if (obj == nullptr || ! obj->hasProperty (key))
        return fallback;

    const juce::var& value = obj->getProperty (key);
    if (value.isInt64() || value.isInt())
        return static_cast<juce::int64> (value);

    if (value.isDouble())
    {
        const double asDouble = static_cast<double> (value);
        if (std::isfinite (asDouble) && asDouble >= 0.0 && asDouble < 9223372036854775808.0)
            return static_cast<juce::int64> (asDouble);
    }

    return fallback;
}

bool matchesPlatformAsset (const juce::String& name, UpdatePlatform platform, bool& outIsPreferred)
{
    outIsPreferred = false;

    if (platform == UpdatePlatform::MacOS)
    {
        if (! name.endsWithIgnoreCase (".dmg"))
            return false;

        outIsPreferred = name.containsIgnoreCase ("mac");
        return true;
    }

    if (! name.endsWithIgnoreCase (".zip"))
        return false;

    if (name.containsIgnoreCase ("mac") || name.containsIgnoreCase ("darwin"))
        return false;

    outIsPreferred = name.containsIgnoreCase ("win") || name.containsIgnoreCase ("x64");
    return true;
}

} // namespace

JuceWebHttpTransport::JuceWebHttpTransport (int connectionTimeoutMs)
    : timeoutMs_ (connectionTimeoutMs)
{
}

bool JuceWebHttpTransport::getSingleHop (const juce::String& url,
                                         std::atomic<bool>& cancelFlag,
                                         int& outStatusCode,
                                         juce::StringPairArray& outHeaders,
                                         const ChunkCallback& onChunk,
                                         juce::String& errorOut)
{
    outStatusCode = 0;
    outHeaders.clear();
    errorOut.clear();

    if (cancelFlag.load (std::memory_order_acquire))
    {
        errorOut = "Cancelled";
        return false;
    }

    const juce::String acceptHeader = isGitHubApiUrl (url)
                                          ? juce::String ("application/vnd.github+json")
                                          : juce::String ("*/*");
    const juce::String extraHeaders =
        "User-Agent: VoxRack-Updater/" + juce::String (getAppVersion()) + "\r\n"
        "Accept: " + acceptHeader + "\r\n";

    juce::WebInputStream stream (juce::URL::createWithoutParsing (url), false);
    stream.withExtraHeaders (extraHeaders)
          .withConnectionTimeout (timeoutMs_)
          .withNumRedirectsToFollow (0);

    struct WatcherGuard
    {
        std::atomic<bool> finished { false };
        std::mutex mutex;
        std::condition_variable cv;
        std::thread thread;

        ~WatcherGuard()
        {
            {
                std::lock_guard<std::mutex> lock (mutex);
                finished.store (true, std::memory_order_release);
            }
            cv.notify_all();
            if (thread.joinable())
                thread.join();
        }
    } watcher;

    watcher.thread = std::thread ([&]
    {
        std::unique_lock<std::mutex> lock (watcher.mutex);
        while (! watcher.finished.load (std::memory_order_acquire))
        {
            if (cancelFlag.load (std::memory_order_acquire))
            {
                stream.cancel();
                watcher.cv.wait_for (lock, std::chrono::milliseconds (50), [&]
                {
                    return watcher.finished.load (std::memory_order_acquire);
                });
            }
            else
            {
                watcher.cv.wait_for (lock, std::chrono::milliseconds (25), [&]
                {
                    return watcher.finished.load (std::memory_order_acquire)
                        || cancelFlag.load (std::memory_order_acquire);
                });
            }
        }
    });

    const bool connected = stream.connect (nullptr);
    if (cancelFlag.load (std::memory_order_acquire))
    {
        errorOut = "Cancelled";
        return false;
    }

    if (! connected || stream.isError())
    {
        errorOut = "HTTP connection failed";
        return false;
    }

    outStatusCode = stream.getStatusCode();
    outHeaders = stream.getResponseHeaders();

    if (isRedirectStatusCode (outStatusCode))
        return true;

    const juce::int64 contentLength = stream.getTotalLength();
    constexpr int kChunkSize = 64 * 1024;
    std::vector<char> buffer (static_cast<size_t> (kChunkSize));
    juce::int64 totalRead = 0;

    while (! stream.isExhausted())
    {
        if (cancelFlag.load (std::memory_order_acquire))
        {
            stream.cancel();
            errorOut = "Cancelled";
            return false;
        }

        const int bytesRead = stream.read (buffer.data(), kChunkSize);
        if (cancelFlag.load (std::memory_order_acquire))
        {
            stream.cancel();
            errorOut = "Cancelled";
            return false;
        }

        if (stream.isError() || bytesRead < 0)
        {
            errorOut = "HTTP stream read error";
            return false;
        }

        if (bytesRead == 0)
            break;

        totalRead += static_cast<juce::int64> (bytesRead);

        if (onChunk && ! onChunk (buffer.data(), static_cast<size_t> (bytesRead), contentLength))
        {
            stream.cancel();
            if (errorOut.isEmpty())
                errorOut = cancelFlag.load (std::memory_order_acquire) ? "Cancelled" : "Download aborted by consumer";
            return false;
        }
    }

    const juce::String contentEncoding = findHeaderCaseInsensitive (outHeaders, "Content-Encoding");
    const bool isIdentityEncoding = contentEncoding.isEmpty() || contentEncoding.equalsIgnoreCase ("identity");
    if (isIdentityEncoding && contentLength > 0 && totalRead < contentLength)
    {
        errorOut = "Truncated HTTP response";
        return false;
    }

    return true;
}

#ifndef VOXRACK_SITE_ORIGIN
 #define VOXRACK_SITE_ORIGIN ""
#endif

UpdateManager::UpdateManager()
    : UpdateManager (nullptr, kDefaultLatestReleaseApiUrl, VOXRACK_SITE_ORIGIN)
{
}

UpdateManager::UpdateManager (std::shared_ptr<HttpTransport> transport,
                              juce::String latestReleaseApiUrl, juce::String mirrorOrigin)
    : transport_ (transport != nullptr ? std::move (transport) : std::make_shared<JuceWebHttpTransport>()),
      latestReleaseApiUrl_ (std::move (latestReleaseApiUrl)),
      mirrorOrigin_ (std::move (mirrorOrigin))
{
}

UpdatePlatform UpdateManager::currentPlatform() noexcept
{
#if JUCE_WINDOWS
    return UpdatePlatform::WindowsX64;
#else
    return UpdatePlatform::MacOS;
#endif
}

bool UpdateManager::isTrustedGitHubHttpsUrl (const juce::String& url) noexcept
{
    if (url.isEmpty())
        return false;

    for (auto it = url.begin(); ! it.isEmpty(); ++it)
    {
        const juce::juce_wchar c = *it;
        if (c <= 0x20 || c == 0x7f || c == '\\' || juce::CharacterFunctions::isWhitespace (c))
            return false;
    }

    if (! url.startsWithIgnoreCase ("https://"))
        return false;

    const juce::String afterScheme = url.substring (8);
    int authorityEnd = afterScheme.length();

    for (const juce::juce_wchar delim : { juce::juce_wchar ('/'), juce::juce_wchar ('?'), juce::juce_wchar ('#') })
    {
        const int pos = afterScheme.indexOfChar (delim);
        if (pos >= 0 && pos < authorityEnd)
            authorityEnd = pos;
    }

    const juce::String authority = afterScheme.substring (0, authorityEnd);
    if (authority.isEmpty() || authority.containsChar ('@'))
        return false;

    juce::String host = authority;
    const int colonPos = authority.indexOfChar (':');
    if (colonPos >= 0)
    {
        if (authority.indexOfChar (colonPos + 1, ':') >= 0)
            return false;

        host = authority.substring (0, colonPos);
        const juce::String port = authority.substring (colonPos + 1);
        if (port != "443")
            return false;
    }

    if (host.isEmpty())
        return false;

    const juce::String hostLower = host.toLowerCase();
    static constexpr const char* kTrustedHosts[] = {
        "api.github.com",
        "github.com",
        "objects.githubusercontent.com",
        "release-assets.githubusercontent.com",
        "github-releases.githubusercontent.com"
    };

    for (const char* trusted : kTrustedHosts)
    {
        if (hostLower == trusted)
            return true;
    }

    return false;
}

bool UpdateManager::isValidSha256Hex (const juce::String& hex) noexcept
{
    if (hex.length() != 64)
        return false;

    for (auto it = hex.begin(); ! it.isEmpty(); ++it)
    {
        if (! isAsciiHexDigit (*it))
            return false;
    }

    return true;
}

juce::String UpdateManager::computeFileSha256Hex (const juce::File& file)
{
    if (! file.existsAsFile())
        return {};

    juce::FileInputStream stream (file);
    if (stream.failedToOpen())
        return {};

    juce::BufferedInputStream buffered (&stream, 65536, false);
    return juce::SHA256 (buffered).toHexString().toLowerCase();
}

juce::String UpdateManager::parseSha256SumsForAsset (const juce::String& sumsText,
                                                    const juce::String& assetFileName)
{
    if (sumsText.isEmpty() || assetFileName.isEmpty())
        return {};

    const juce::StringArray lines = juce::StringArray::fromLines (sumsText);
    for (const auto& rawLine : lines)
    {
        const juce::String line = rawLine.trim();
        if (line.isEmpty() || line.startsWithChar ('#'))
            continue;

        int splitPos = -1;
        const int len = line.length();
        for (int i = 0; i < len; ++i)
        {
            if (juce::CharacterFunctions::isWhitespace (line[i]))
            {
                splitPos = i;
                break;
            }
        }

        if (splitPos <= 0)
            continue;

        const juce::String candidateHex = line.substring (0, splitPos);
        if (! isValidSha256Hex (candidateHex))
            continue;

        juce::String entryPath = line.substring (splitPos).trimStart();
        if (entryPath.startsWithChar ('*'))
            entryPath = entryPath.substring (1);

        entryPath = entryPath.trim();
        if (entryPath.isEmpty())
            continue;

        const int lastSlash = std::max (entryPath.lastIndexOfChar ('/'), entryPath.lastIndexOfChar ('\\'));
        const juce::String baseName = lastSlash >= 0 ? entryPath.substring (lastSlash + 1) : entryPath;

        if (baseName == assetFileName)
            return candidateHex.toLowerCase();
    }

    return {};
}

UpdateCheckResult UpdateManager::parseGitHubReleaseJson (const juce::String& jsonText,
                                                         const juce::String& currentVersion,
                                                         UpdatePlatform platform,
                                                         juce::String* outSha256SumsUrl)
{
    if (outSha256SumsUrl != nullptr)
        outSha256SumsUrl->clear();

    UpdateCheckResult result;

    SemVer currentSemVer;
    if (! SemVer::parse (currentVersion, currentSemVer))
    {
        result.ok = false;
        result.error = "Invalid current version: " + currentVersion;
        return result;
    }
    result.currentVersion = currentSemVer.toString (false);

    const juce::var parsed = juce::JSON::parse (jsonText);
    const auto* root = parsed.getDynamicObject();
    if (root == nullptr)
    {
        result.ok = false;
        result.error = "Invalid GitHub release JSON";
        return result;
    }

    const bool isDraft = readJsonBoolProp (root, "draft", false);
    const bool isPrerelease = readJsonBoolProp (root, "prerelease", false);
    if (isDraft || isPrerelease)
    {
        result.ok = true;
        result.updateAvailable = false;
        return result;
    }

    result.tagName = readJsonStringProp (root, "tag_name").trim();
    if (result.tagName.isEmpty())
    {
        const juce::String apiMessage = readJsonStringProp (root, "message").trim();
        result.ok = false;
        result.error = apiMessage.isNotEmpty() ? apiMessage : "GitHub release JSON missing tag_name";
        return result;
    }

    SemVer latestSemVer;
    if (! SemVer::parse (result.tagName, latestSemVer))
    {
        result.ok = false;
        result.error = "Invalid release tag version: " + result.tagName;
        return result;
    }

    result.latestVersion = latestSemVer.toString (false);
    result.releaseName = readJsonStringProp (root, "name");
    result.releaseNotes = readJsonStringProp (root, "body");
    result.htmlUrl = readJsonStringProp (root, "html_url").trim();
    result.publishedAt = readJsonStringProp (root, "published_at").trim();

    if (result.htmlUrl.isNotEmpty() && ! isTrustedGitHubHttpsUrl (result.htmlUrl))
        result.htmlUrl = kDefaultReleasesPageUrl;

    if (latestSemVer <= currentSemVer)
    {
        result.ok = true;
        result.updateAvailable = false;
        return result;
    }

    const auto* assetsArr = root->getProperty ("assets").getArray();
    if (assetsArr == nullptr || assetsArr->isEmpty())
    {
        result.ok = false;
        result.updateAvailable = false;
        result.error = "Release has no downloadable assets";
        return result;
    }

    const juce::DynamicObject* chosenAssetObj = nullptr;
    bool chosenIsPreferred = false;
    juce::String sumsUrl;
    bool sumsExactMatch = false;

    for (const auto& item : *assetsArr)
    {
        const auto* assetObj = item.getDynamicObject();
        if (assetObj == nullptr)
            continue;

        const juce::String name = readJsonStringProp (assetObj, "name").trim();
        const juce::String downloadUrl = readJsonStringProp (assetObj, "browser_download_url").trim();

        if (name.equalsIgnoreCase ("SHA256SUMS.txt") && isTrustedGitHubHttpsUrl (downloadUrl))
        {
            const bool exact = (name == "SHA256SUMS.txt");
            if (sumsUrl.isEmpty() || (exact && ! sumsExactMatch))
            {
                sumsUrl = downloadUrl;
                sumsExactMatch = exact;
            }
        }

        bool isPreferred = false;
        if (matchesPlatformAsset (name, platform, isPreferred))
        {
            if (chosenAssetObj == nullptr || (isPreferred && ! chosenIsPreferred))
            {
                chosenAssetObj = assetObj;
                chosenIsPreferred = isPreferred;
            }
        }
    }

    if (chosenAssetObj == nullptr)
    {
        result.ok = false;
        result.updateAvailable = false;
        result.error = "No compatible installer asset found for current platform";
        return result;
    }

    ReleaseAssetInfo assetInfo;
    assetInfo.name = readJsonStringProp (chosenAssetObj, "name").trim();
    assetInfo.downloadUrl = readJsonStringProp (chosenAssetObj, "browser_download_url").trim();
    assetInfo.sizeBytes = std::max<juce::int64> (0, readJsonInt64Prop (chosenAssetObj, "size", 0));

    if (! isTrustedGitHubHttpsUrl (assetInfo.downloadUrl))
    {
        result.ok = false;
        result.updateAvailable = false;
        result.error = "Untrusted release asset download URL";
        return result;
    }

    const juce::String digestRaw = readJsonStringProp (chosenAssetObj, "digest").trim();
    if (digestRaw.startsWithIgnoreCase ("sha256:"))
    {
        const juce::String hex = digestRaw.substring (7).trim();
        if (isValidSha256Hex (hex))
        {
            assetInfo.sha256Hex = hex.toLowerCase();
            result.hasVerifiedDigest = true;
        }
    }

    result.asset = std::move (assetInfo);
    if (outSha256SumsUrl != nullptr)
        *outSha256SumsUrl = sumsUrl;

    result.ok = true;
    result.updateAvailable = true;
    return result;
}

UpdaterSettings UpdateManager::loadSettings (const juce::File& storageDir)
{
    UpdaterSettings settings;

    if (storageDir == juce::File() || ! storageDir.isDirectory())
        return settings;

    const juce::File file = storageDir.getChildFile (kSettingsFileName);
    if (! file.existsAsFile())
        return settings;

    const juce::var parsed = juce::JSON::parse (file);
    const auto* obj = parsed.getDynamicObject();
    if (obj == nullptr)
        return settings;

    settings.autoCheckOnStartup = readJsonBoolProp (obj, "autoCheckOnStartup", settings.autoCheckOnStartup);
    settings.skippedVersion = readJsonStringProp (obj, "skippedVersion").trim();
    return settings;
}

bool UpdateManager::saveSettings (const juce::File& storageDir, const UpdaterSettings& settings)
{
    if (storageDir == juce::File())
        return false;

    if (! storageDir.exists() && ! storageDir.createDirectory())
        return false;

    if (! storageDir.isDirectory())
        return false;

    auto* root = new juce::DynamicObject();
    root->setProperty ("version", 1);
    root->setProperty ("autoCheckOnStartup", settings.autoCheckOnStartup);
    root->setProperty ("skippedVersion", settings.skippedVersion);

    const juce::String jsonText = juce::JSON::toString (juce::var (root), false) + "\n";
    const juce::File targetFile = storageDir.getChildFile (kSettingsFileName);
    juce::TemporaryFile tempFile (targetFile);

    {
        auto stream = tempFile.getFile().createOutputStream();
        if (stream == nullptr || stream->failedToOpen())
            return false;

        const size_t numBytes = jsonText.getNumBytesAsUTF8();
        if (numBytes > 0 && ! stream->write (jsonText.toRawUTF8(), numBytes))
            return false;

        stream->flush();
    }

    return tempFile.overwriteTargetFileWithTemporary();
}

UpdateCheckResult UpdateManager::checkForUpdatesSync (std::atomic<bool>& cancelFlag,
                                                      UpdatePlatform platform,
                                                      const juce::String& currentVersionOverride)
{
    const juce::String currentVersion = currentVersionOverride.isNotEmpty()
                                            ? currentVersionOverride
                                            : juce::String (getAppVersion());

    UpdateCheckResult errorResult;
    errorResult.currentVersion = currentVersion;

    if (cancelFlag.load (std::memory_order_acquire))
    {
        errorResult.error = "Cancelled";
        return errorResult;
    }

    auto fetchText = [&] (const juce::String& url, juce::String& outText, juce::String& outError) -> bool
    {
        int statusCode = 0;
        juce::MemoryBlock body;

        if (! fetchWithVerifiedRedirects (
                url,
                cancelFlag,
                kMaxMetadataBytes,
                statusCode,
                [&body] (const void* data, size_t numBytes, juce::int64)
                {
                    body.append (data, numBytes);
                    return true;
                },
                outError))
        {
            return false;
        }

        outText = juce::String::fromUTF8 (static_cast<const char*> (body.getData()),
                                          static_cast<int> (body.getSize()));
        return true;
    };

    juce::String jsonText;
    juce::String error;
    if (mirrorOrigin_.isNotEmpty() && fetchText (mirrorOrigin_ + "/downloads/latest.json", jsonText, error))
    {
        auto mirrored = parseGitHubReleaseJson (jsonText, currentVersion, platform);
        if (mirrored.ok && mirrored.tagName.isNotEmpty()
            && (! mirrored.updateAvailable || mirrored.hasVerifiedDigest))
            return mirrored;
    }

    if (! fetchText (latestReleaseApiUrl_, jsonText, error))
    {
        errorResult.error = error;
        return errorResult;
    }

    juce::String sha256SumsUrl;
    UpdateCheckResult result = parseGitHubReleaseJson (jsonText, currentVersion, platform, &sha256SumsUrl);

    if (! result.ok || ! result.updateAvailable)
        return result;

    if (! result.hasVerifiedDigest && sha256SumsUrl.isNotEmpty())
    {
        if (cancelFlag.load (std::memory_order_acquire))
        {
            result.ok = false;
            result.updateAvailable = false;
            result.error = "Cancelled";
            return result;
        }

        juce::String sumsText;
        juce::String sumsError;
        const bool sumsOk = fetchText (sha256SumsUrl, sumsText, sumsError);

        if (cancelFlag.load (std::memory_order_acquire))
        {
            result.ok = false;
            result.updateAvailable = false;
            result.error = "Cancelled";
            return result;
        }

        if (sumsOk)
        {
            const juce::String parsedHex = parseSha256SumsForAsset (sumsText, result.asset.name);
            if (isValidSha256Hex (parsedHex))
            {
                result.asset.sha256Hex = parsedHex;
                result.hasVerifiedDigest = true;
            }
        }
    }

    return result;
}

bool UpdateManager::downloadAndVerifyAssetSync (const ReleaseAssetInfo& asset,
                                                const juce::File& destinationFile,
                                                std::atomic<bool>& cancelFlag,
                                                const ProgressCallback& onProgress,
                                                juce::String& errorOut,
                                                bool allowUnverifiedManualDownload)
{
    errorOut.clear();

    if (destinationFile == juce::File() || destinationFile.isDirectory())
    {
        errorOut = "Invalid destination file path";
        return false;
    }

    if (cancelFlag.load (std::memory_order_acquire))
    {
        errorOut = "Cancelled";
        return false;
    }

    if (! isTrustedGitHubHttpsUrl (asset.downloadUrl))
    {
        errorOut = "Untrusted release asset URL: " + asset.downloadUrl;
        return false;
    }

    const bool hasDigest = isValidSha256Hex (asset.sha256Hex);
    if (! allowUnverifiedManualDownload && ! hasDigest)
    {
        errorOut = "Missing verified SHA-256 digest for release asset";
        return false;
    }

    // Preserve the original GitHub URL and digest for retries, even if a new
    // UpdateManager instance handles the download after the update dialog opens.
    const auto prefix = juce::String (kDefaultReleasesPageUrl) + "/download/";
    if (hasDigest && mirrorOrigin_.isNotEmpty() && asset.downloadUrl.startsWith (prefix))
    {
        const auto path = asset.downloadUrl.substring (prefix.length());
        const auto tag = path.upToFirstOccurrenceOf ("/", false, false);
        if (tag.startsWithChar ('v') && tag.containsOnly ("v0123456789.")
            && (asset.name == "VoxRack-macOS.dmg" || asset.name == "VoxRack-Windows-x64.zip")
            && path == tag + "/" + asset.name)
        {
            if (downloadOnce (asset, mirrorOrigin_ + "/downloads/" + path, destinationFile, cancelFlag, onProgress, errorOut))
                return true;
            if (cancelFlag.load (std::memory_order_acquire))
                return false;
        }
    }
    return downloadOnce (asset, asset.downloadUrl, destinationFile, cancelFlag, onProgress, errorOut);
}

bool UpdateManager::downloadOnce (const ReleaseAssetInfo& asset, const juce::String& url,
                                  const juce::File& destinationFile, std::atomic<bool>& cancelFlag,
                                  const ProgressCallback& onProgress, juce::String& errorOut)
{
    errorOut.clear();
    const bool hasDigest = isValidSha256Hex (asset.sha256Hex);
    const juce::File parentDir = destinationFile.getParentDirectory();
    if (parentDir != juce::File() && ! parentDir.exists() && ! parentDir.createDirectory())
    {
        errorOut = "Failed to create destination directory";
        return false;
    }

    const juce::File partFile = destinationFile.getSiblingFile (destinationFile.getFileName() + ".part");
    if (partFile.exists() && ! partFile.deleteFile())
    {
        errorOut = "Failed to remove stale partial download";
        return false;
    }

    std::unique_ptr<juce::FileOutputStream> partStream;
    juce::int64 downloadedBytes = 0;
    juce::String consumerError;
    int statusCode = 0;

    const bool fetchOk = fetchWithVerifiedRedirects (
        url,
        cancelFlag,
        kMaxAssetBytes,
        statusCode,
        [&] (const void* data, size_t numBytes, juce::int64 contentLength) -> bool
        {
            if (cancelFlag.load (std::memory_order_acquire))
            {
                consumerError = "Cancelled";
                return false;
            }

            if (partStream == nullptr)
            {
                partStream = partFile.createOutputStream (65536);
                if (partStream == nullptr || partStream->failedToOpen())
                {
                    consumerError = "Failed to open partial download file";
                    partStream.reset();
                    return false;
                }
            }

            if (numBytes > 0 && ! partStream->write (data, numBytes))
            {
                consumerError = "Failed to write partial download";
                return false;
            }

            downloadedBytes += static_cast<juce::int64> (numBytes);

            if (onProgress)
            {
                const juce::int64 effectiveTotal = contentLength > 0
                                                       ? contentLength
                                                       : (asset.sizeBytes > 0 ? asset.sizeBytes : -1);
                onProgress (downloadedBytes, effectiveTotal);
            }

            if (cancelFlag.load (std::memory_order_acquire))
            {
                consumerError = "Cancelled";
                return false;
            }

            return true;
        },
        errorOut);

    if (partStream != nullptr)
    {
        partStream->flush();
        partStream.reset();
    }

    if (! fetchOk || cancelFlag.load (std::memory_order_acquire))
    {
        partFile.deleteFile();
        if (consumerError.isNotEmpty())
            errorOut = consumerError;
        else if (cancelFlag.load (std::memory_order_acquire))
            errorOut = "Cancelled";
        return false;
    }

    if (asset.sizeBytes > 0 && downloadedBytes != asset.sizeBytes)
    {
        partFile.deleteFile();
        errorOut = "Downloaded asset size mismatch";
        return false;
    }

    if (downloadedBytes == 0 && ! partFile.existsAsFile())
    {
        auto emptyStream = partFile.createOutputStream();
        if (emptyStream == nullptr || emptyStream->failedToOpen())
        {
            partFile.deleteFile();
            errorOut = "Failed to create empty download file";
            return false;
        }
    }

    if (hasDigest)
    {
        const juce::String actualSha256 = computeFileSha256Hex (partFile);
        if (! actualSha256.equalsIgnoreCase (asset.sha256Hex))
        {
            partFile.deleteFile();
            errorOut = "SHA-256 verification failed";
            return false;
        }
    }

    if (cancelFlag.load (std::memory_order_acquire))
    {
        partFile.deleteFile();
        errorOut = "Cancelled";
        return false;
    }

    if (! partFile.moveFileTo (destinationFile))
    {
        partFile.deleteFile();
        errorOut = "Failed to move verified download to destination";
        return false;
    }

    return true;
}

bool UpdateManager::fetchWithVerifiedRedirects (const juce::String& initialUrl,
                                                std::atomic<bool>& cancelFlag,
                                                juce::int64 maxBytes,
                                                int& outStatusCode,
                                                const HttpTransport::ChunkCallback& onChunk,
                                                juce::String& errorOut)
{
    outStatusCode = 0;
    errorOut.clear();

    const bool isMirror = mirrorOrigin_.startsWith ("https://")
                       && initialUrl.startsWith (mirrorOrigin_ + "/downloads/");
    if (! isMirror && ! isTrustedGitHubHttpsUrl (initialUrl))
    {
        errorOut = "Untrusted update URL: " + initialUrl;
        return false;
    }

    if (transport_ == nullptr)
    {
        errorOut = "HTTP transport is not configured";
        return false;
    }

    juce::String currentUrl = initialUrl;

    for (int redirectCount = 0; redirectCount <= kMaxRedirects; ++redirectCount)
    {
        if (cancelFlag.load (std::memory_order_acquire))
        {
            errorOut = "Cancelled";
            return false;
        }

        int hopStatus = 0;
        juce::StringPairArray hopHeaders;
        juce::String hopError;
        juce::int64 receivedBytes = 0;
        bool sizeLimitExceeded = false;

        const auto wrappedOnChunk = [&] (const void* data, size_t numBytes, juce::int64 contentLength) -> bool
        {
            if (cancelFlag.load (std::memory_order_acquire))
            {
                hopError = "Cancelled";
                return false;
            }

            if (isRedirectStatusCode (hopStatus) || ! isSuccessStatusCode (hopStatus))
                return true;

            if (maxBytes >= 0 && contentLength > maxBytes)
            {
                sizeLimitExceeded = true;
                hopError = "Response exceeds maximum allowed size";
                return false;
            }

            if (maxBytes >= 0)
            {
                const juce::int64 chunkLen = static_cast<juce::int64> (numBytes);
                if (chunkLen > maxBytes - receivedBytes)
                {
                    sizeLimitExceeded = true;
                    hopError = "Response exceeds maximum allowed size";
                    return false;
                }
                receivedBytes += chunkLen;
            }

            return onChunk ? onChunk (data, numBytes, contentLength) : true;
        };

        const bool hopOk = transport_->getSingleHop (currentUrl, cancelFlag, hopStatus, hopHeaders, wrappedOnChunk, hopError);
        if (! hopOk)
        {
            if (sizeLimitExceeded)
                errorOut = "Response exceeds maximum allowed size";
            else if (cancelFlag.load (std::memory_order_acquire))
                errorOut = "Cancelled";
            else
                errorOut = hopError.isNotEmpty() ? hopError : "HTTP request failed";
            return false;
        }

        if (isRedirectStatusCode (hopStatus))
        {
            if (redirectCount >= kMaxRedirects)
            {
                errorOut = "Too many HTTP redirects";
                return false;
            }

            const juce::String location = findHeaderCaseInsensitive (hopHeaders, "Location");
            if (location.isEmpty())
            {
                errorOut = "Redirect response missing Location header";
                return false;
            }

            const juce::String nextUrl = resolveRedirectUrl (currentUrl, location);
            if (! isTrustedGitHubHttpsUrl (nextUrl))
            {
                errorOut = "Untrusted redirect target: " + nextUrl;
                return false;
            }

            currentUrl = nextUrl;
            continue;
        }

        outStatusCode = hopStatus;
        if (! isSuccessStatusCode (hopStatus))
        {
            errorOut = "HTTP request failed with status " + juce::String (hopStatus);
            return false;
        }

        return true;
    }

    errorOut = "Too many HTTP redirects";
    return false;
}

} // namespace voxrack
