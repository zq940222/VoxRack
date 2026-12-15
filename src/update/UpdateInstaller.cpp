#include "update/UpdateInstaller.h"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <string>
#include <vector>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#else
 #include <fcntl.h>
 #include <sys/resource.h>
 #include <sys/statvfs.h>
 #include <sys/wait.h>
 #include <unistd.h>
#endif

namespace voxrack {
namespace {

constexpr juce::int64 kMaxExtractedFileBytes = 512LL * 1024LL * 1024LL;
constexpr juce::int64 kMaxTotalExtractedBytes = 1024LL * 1024LL * 1024LL;

#if JUCE_MAC
constexpr int kHdiutilAttachTimeoutMs = 30000;
constexpr int kHdiutilDetachTimeoutMs = 15000;
constexpr int kDittoTimeoutMs = 30000;
constexpr int kXattrTimeoutMs = 15000;
#endif

template <typename Fn>
class ScopedExit
{
public:
    explicit ScopedExit (Fn&& fn) : fn_ (std::move (fn)) {}
    ScopedExit (const ScopedExit&) = delete;
    ScopedExit& operator= (const ScopedExit&) = delete;

    ~ScopedExit()
    {
        if (active_)
            fn_();
    }

    void release() noexcept { active_ = false; }

private:
    Fn fn_;
    bool active_ = true;
};

template <typename Fn>
ScopedExit<Fn> makeScopedExit (Fn&& fn)
{
    return ScopedExit<Fn> (std::forward<Fn> (fn));
}

bool isDirectoryWritableAndNotReadOnlyFs (const juce::File& dir, juce::String& reasonOut)
{
    if (! dir.exists() || ! dir.isDirectory())
    {
        reasonOut = "Install directory does not exist";
        return false;
    }

   #if ! JUCE_WINDOWS
    struct statvfs vfs = {};
    if (::statvfs (dir.getFullPathName().toRawUTF8(), &vfs) == 0)
    {
        if ((vfs.f_flag & ST_RDONLY) != 0)
        {
            reasonOut = "Install volume is mounted read-only";
            return false;
        }
    }
   #endif

    if (! dir.hasWriteAccess())
    {
        reasonOut = "Install directory is not writable";
        return false;
    }

    return true;
}

juce::File findMacOsAppBundle (const juce::File& executableOrBundle)
{
    if (executableOrBundle == juce::File())
        return {};

    if (executableOrBundle.getFileName().endsWithIgnoreCase (".app"))
        return executableOrBundle;

    juce::File current = executableOrBundle.getParentDirectory();
    while (current != juce::File())
    {
        if (current.getFileName().endsWithIgnoreCase (".app"))
            return current;

        const juce::File parent = current.getParentDirectory();
        if (parent == current)
            break;

        current = parent;
    }

    return {};
}

juce::File resolveWindowsTargetRoot (const juce::File& executableOrBundle)
{
    if (executableOrBundle == juce::File())
        return {};

    if (executableOrBundle.isDirectory())
        return executableOrBundle;

    if (executableOrBundle.getFileName().endsWithIgnoreCase (".exe")
        || executableOrBundle.existsAsFile())
    {
        return executableOrBundle.getParentDirectory();
    }

    return executableOrBundle;
}

struct ParsedZipEntry
{
    int index = -1;
    bool isDir = false;
    juce::int64 expectedSize = 0;
    juce::String rawName;
    juce::StringArray segments;
};

bool validateAndNormalizeZipEntries (const juce::ZipFile& zip,
                                     std::vector<ParsedZipEntry>& outEntries,
                                     juce::String& errorOut)
{
    const int numEntries = zip.getNumEntries();
    if (numEntries <= 0)
    {
        errorOut = "Update ZIP archive is empty or unreadable";
        return false;
    }

    outEntries.clear();
    outEntries.reserve (static_cast<size_t> (numEntries));
    juce::int64 totalDeclaredBytes = 0;

    for (int i = 0; i < numEntries; ++i)
    {
        const auto* entry = zip.getEntry (i);
        if (entry == nullptr)
        {
            errorOut = "ZIP archive contains null entry metadata";
            return false;
        }

        const juce::uint32 posixMode = entry->externalFileAttributes >> 16;
        if (entry->isSymbolicLink || ((posixMode & 0170000u) == 0120000u))
        {
            errorOut = "ZIP archive contains forbidden symbolic link entry: " + entry->filename;
            return false;
        }

        const juce::String& rawName = entry->filename;
        if (rawName.isEmpty())
        {
            errorOut = "ZIP archive contains an empty entry name";
            return false;
        }

        if (rawName.startsWithChar ('/') || rawName.startsWithChar ('\\') || rawName.containsChar (':'))
        {
            errorOut = "ZIP archive contains unsafe absolute or drive path: " + rawName;
            return false;
        }

        auto ptr = rawName.getCharPointer();
        while (! ptr.isEmpty())
        {
            const juce::juce_wchar ch = ptr.getAndAdvance();
            if (ch < 0x20)
            {
                errorOut = "ZIP archive contains control character in entry name";
                return false;
            }
        }

        const bool isDir = rawName.endsWithChar ('/') || rawName.endsWithChar ('\\');
        const juce::String slashPath = rawName.replaceCharacter ('\\', '/');
        const int len = slashPath.length();
        const int effectiveLen = (isDir && len > 0 && slashPath[len - 1] == '/') ? (len - 1) : len;

        juce::StringArray segments;
        int start = 0;
        while (start <= effectiveLen)
        {
            const int slashPos = slashPath.indexOfChar (start, '/');
            const int end = (slashPos >= 0 && slashPos < effectiveLen) ? slashPos : effectiveLen;
            const juce::String seg = slashPath.substring (start, end);

            if (seg == "..")
            {
                errorOut = "ZIP archive contains unsafe path traversal segment: " + rawName;
                return false;
            }

            if (seg.isEmpty())
            {
                if (! isDir || start < effectiveLen)
                {
                    errorOut = "ZIP archive contains malformed path segment: " + rawName;
                    return false;
                }
            }
            else if (seg != ".")
            {
                segments.add (seg);
            }

            if (slashPos < 0 || slashPos >= effectiveLen)
                break;

            start = slashPos + 1;
        }

        if (! isDir && segments.isEmpty())
        {
            errorOut = "ZIP archive contains invalid file entry name: " + rawName;
            return false;
        }

        if (! isDir)
        {
            if (entry->uncompressedSize < 0 || entry->uncompressedSize > kMaxExtractedFileBytes)
            {
                errorOut = "ZIP entry exceeds maximum allowed file size: " + rawName;
                return false;
            }

            if (entry->uncompressedSize > kMaxTotalExtractedBytes - totalDeclaredBytes)
            {
                errorOut = "ZIP archive exceeds maximum total extracted size";
                return false;
            }

            totalDeclaredBytes += entry->uncompressedSize;
        }

        ParsedZipEntry parsed;
        parsed.index = i;
        parsed.isDir = isDir;
        parsed.expectedSize = entry->uncompressedSize;
        parsed.rawName = rawName;
        parsed.segments = std::move (segments);
        outEntries.push_back (std::move (parsed));
    }

    // Unwrap a single top-level wrapper folder if every non-empty entry resides inside it.
    juce::String commonTopFolder;
    bool canUnwrapTopFolder = true;
    for (const auto& item : outEntries)
    {
        if (item.segments.isEmpty())
            continue;

        if (! item.isDir && item.segments.size() < 2)
        {
            canUnwrapTopFolder = false;
            break;
        }

        if (commonTopFolder.isEmpty())
        {
            commonTopFolder = item.segments[0];
        }
        else if (item.segments[0] != commonTopFolder)
        {
            canUnwrapTopFolder = false;
            break;
        }
    }

    auto isReservedTopLevelSegment = [] (const juce::String& seg)
    {
        return seg.equalsIgnoreCase (".voxrack-staged")
            || seg.endsWithIgnoreCase (".bak");
    };

    if (canUnwrapTopFolder && commonTopFolder.isNotEmpty() && ! isReservedTopLevelSegment (commonTopFolder))
    {
        for (auto& item : outEntries)
        {
            if (! item.segments.isEmpty())
                item.segments.remove (0);
        }
    }

    for (const auto& item : outEntries)
    {
        if (item.segments.isEmpty())
            continue;

        if (isReservedTopLevelSegment (item.segments[0]))
        {
            errorOut = "ZIP archive contains reserved top-level entry name: " + item.rawName;
            return false;
        }
    }

    return true;
}

bool hasSymbolicParent (const juce::File& root, const juce::File& dir)
{
    for (juce::File current = dir;
         current != root && current.isAChildOf (root);
         current = current.getParentDirectory())
    {
        if (current.isSymbolicLink())
            return true;
    }

    return false;
}

juce::String escapePowerShellSingleQuoted (const juce::String& value)
{
    return value.replace ("'", "''");
}

} // namespace

int UpdateInstaller::currentProcessId() noexcept
{
   #if JUCE_WINDOWS
    return static_cast<int> (GetCurrentProcessId());
   #else
    return static_cast<int> (::getpid());
   #endif
}

InstallTargetInfo UpdateInstaller::inspectInstallTarget (const juce::File& executableOrBundle,
                                                         UpdatePlatform platform)
{
    InstallTargetInfo info;
    info.platform = platform;

    if (executableOrBundle == juce::File())
    {
        info.readOnlyReason = "Install target path is empty";
        return info;
    }

    if (platform == UpdatePlatform::MacOS)
    {
        const juce::File appBundle = findMacOsAppBundle (executableOrBundle);
        if (appBundle == juce::File())
        {
            info.targetRoot = executableOrBundle;
            info.readOnlyReason = "VoxRack is not running inside a macOS .app bundle";
            return info;
        }

        info.targetRoot = appBundle;
        info.guiExecutable = appBundle.getChildFile ("Contents").getChildFile ("MacOS").getChildFile ("VoxRack");

        const juce::String execPath = executableOrBundle.getFullPathName();
        const juce::String bundlePath = appBundle.getFullPathName();

        if (execPath.containsIgnoreCase ("/AppTranslocation/")
            || bundlePath.containsIgnoreCase ("/AppTranslocation/"))
        {
            info.readOnlyReason = "Application is running from a read-only macOS App Translocation path";
            return info;
        }

        if (execPath.startsWith ("/Volumes/") || bundlePath.startsWith ("/Volumes/"))
        {
            info.readOnlyReason = "Application is running from a mounted disk image (/Volumes)";
            return info;
        }

        const juce::File parentDir = appBundle.getParentDirectory();
        if (! isDirectoryWritableAndNotReadOnlyFs (parentDir, info.readOnlyReason))
            return info;

        if (appBundle.exists() && ! appBundle.hasWriteAccess())
        {
            info.readOnlyReason = "Target application bundle is not writable";
            return info;
        }

        info.isWritable = true;
        return info;
    }

    const juce::File targetDir = resolveWindowsTargetRoot (executableOrBundle);
    info.targetRoot = targetDir;
    info.guiExecutable = targetDir.getChildFile ("VoxRack.exe");

    if (! isDirectoryWritableAndNotReadOnlyFs (targetDir, info.readOnlyReason))
        return info;

    if (info.guiExecutable.exists() && ! info.guiExecutable.hasWriteAccess())
    {
        info.readOnlyReason = "Target executable VoxRack.exe is not writable";
        return info;
    }

    const juce::File cliExecutable = targetDir.getChildFile ("voxrack-cli.exe");
    if (cliExecutable.exists() && ! cliExecutable.hasWriteAccess())
    {
        info.readOnlyReason = "Target executable voxrack-cli.exe is not writable";
        return info;
    }

    info.isWritable = true;
    return info;
}

bool UpdateInstaller::extractWindowsZipToStaging (const juce::File& zipFile,
                                                  const juce::File& stagingDir,
                                                  juce::String& errorOut,
                                                  std::atomic<bool>* cancelFlag)
{
    errorOut.clear();

    if (cancelFlag != nullptr && cancelFlag->load (std::memory_order_acquire))
    {
        errorOut = "Cancelled";
        return false;
    }

    if (stagingDir == juce::File())
    {
        errorOut = "Invalid staging directory";
        return false;
    }

    if (stagingDir.exists() && ! stagingDir.deleteRecursively())
    {
        errorOut = "Failed to remove stale staging directory";
        return false;
    }

    if (! zipFile.existsAsFile())
    {
        errorOut = "Update ZIP archive does not exist";
        return false;
    }

    if (! stagingDir.createDirectory())
    {
        errorOut = "Failed to create staging directory";
        return false;
    }

    auto cleanupOnFailure = makeScopedExit ([&stagingDir]
    {
        stagingDir.deleteRecursively();
    });

    juce::ZipFile zip (zipFile);
    std::vector<ParsedZipEntry> entries;
    if (! validateAndNormalizeZipEntries (zip, entries, errorOut))
        return false;

    juce::int64 totalWritten = 0;
    std::vector<juce::uint8> copyBuffer (32768);

    for (const auto& item : entries)
    {
        if (cancelFlag != nullptr && cancelFlag->load (std::memory_order_acquire))
        {
            errorOut = "Cancelled";
            return false;
        }

        if (item.segments.isEmpty())
            continue;

        const juce::String relPath = item.segments.joinIntoString ("/");
        juce::File dest = stagingDir;
        for (const auto& seg : item.segments)
            dest = dest.getChildFile (seg);

        if (! dest.isAChildOf (stagingDir))
        {
            errorOut = "ZIP entry resolved outside staging directory: " + item.rawName;
            return false;
        }

        if (item.isDir)
        {
            if (hasSymbolicParent (stagingDir, dest))
            {
                errorOut = "ZIP directory traverses a symbolic link: " + item.rawName;
                return false;
            }

            if (! dest.createDirectory() || dest.isSymbolicLink())
            {
                errorOut = "Failed to create staged directory: " + relPath;
                return false;
            }
            continue;
        }

        const juce::File parentDir = dest.getParentDirectory();
        if (! parentDir.createDirectory())
        {
            errorOut = "Failed to create parent directory for staged file: " + relPath;
            return false;
        }

        if (hasSymbolicParent (stagingDir, parentDir))
        {
            errorOut = "ZIP file path traverses a symbolic link: " + item.rawName;
            return false;
        }

        if (dest.exists())
        {
            errorOut = "ZIP archive contains duplicate or conflicting entry: " + relPath;
            return false;
        }

        std::unique_ptr<juce::InputStream> in (zip.createStreamForEntry (item.index));
        if (in == nullptr)
        {
            errorOut = "Failed to open ZIP entry stream: " + item.rawName;
            return false;
        }

        juce::FileOutputStream out (dest);
        if (out.failedToOpen())
        {
            errorOut = "Failed to open staged destination file: " + relPath;
            return false;
        }

        juce::int64 entryWritten = 0;
        while (! in->isExhausted())
        {
            if (cancelFlag != nullptr && cancelFlag->load (std::memory_order_acquire))
            {
                errorOut = "Cancelled";
                return false;
            }

            const int bytesRead = in->read (copyBuffer.data(), static_cast<int> (copyBuffer.size()));
            if (bytesRead < 0)
            {
                errorOut = "Error reading compressed ZIP entry: " + item.rawName;
                return false;
            }
            if (bytesRead == 0)
                break;

            if (bytesRead > kMaxExtractedFileBytes - entryWritten)
            {
                errorOut = "Extracted ZIP entry exceeds maximum allowed file size: " + item.rawName;
                return false;
            }

            if (bytesRead > kMaxTotalExtractedBytes - totalWritten)
            {
                errorOut = "Extracted ZIP archive exceeds maximum total size";
                return false;
            }

            if (! out.write (copyBuffer.data(), static_cast<size_t> (bytesRead)))
            {
                errorOut = "Failed writing staged file: " + relPath;
                return false;
            }

            entryWritten += bytesRead;
            totalWritten += bytesRead;
        }

        out.flush();
        if (out.getStatus().failed())
        {
            errorOut = "Failed flushing staged file: " + relPath;
            return false;
        }

        if (item.expectedSize >= 0 && entryWritten != item.expectedSize)
        {
            errorOut = "Corrupt or truncated ZIP entry: " + item.rawName;
            return false;
        }
    }

    const juce::File guiExe = stagingDir.getChildFile ("VoxRack.exe");
    const juce::File cliExe = stagingDir.getChildFile ("voxrack-cli.exe");

    if (! guiExe.existsAsFile() || guiExe.getSize() <= 0)
    {
        errorOut = "Staged Windows archive is missing a valid VoxRack.exe";
        return false;
    }

    if (! cliExe.existsAsFile() || cliExe.getSize() <= 0)
    {
        errorOut = "Staged Windows archive is missing a valid voxrack-cli.exe";
        return false;
    }

    cleanupOnFailure.release();
    return true;
}

bool UpdateInstaller::runProcessWithTimeout (const juce::StringArray& args,
                                             int timeoutMs,
                                             juce::String& errorOut,
                                             std::atomic<bool>* cancelFlag)
{
    errorOut.clear();

    if (args.isEmpty())
    {
        errorOut = "Empty process arguments";
        return false;
    }

    if (cancelFlag != nullptr && cancelFlag->load (std::memory_order_acquire))
    {
        errorOut = "Cancelled";
        return false;
    }

    juce::ChildProcess proc;
    if (! proc.start (args, juce::ChildProcess::wantStdErr))
    {
        errorOut = "Failed to launch process: " + args[0];
        return false;
    }

    const juce::uint32 startMs = juce::Time::getMillisecondCounter();
    const juce::uint32 maxWaitMs = static_cast<juce::uint32> (std::max (0, timeoutMs));

    while (proc.isRunning())
    {
        if (cancelFlag != nullptr && cancelFlag->load (std::memory_order_acquire))
        {
            proc.kill();
            proc.waitForProcessToFinish (1000);
            errorOut = "Cancelled";
            return false;
        }

        const juce::uint32 elapsedMs = juce::Time::getMillisecondCounter() - startMs;
        if (elapsedMs >= maxWaitMs)
        {
            proc.kill();
            proc.waitForProcessToFinish (1000);
            errorOut = "Timed out waiting for " + args[0];
            return false;
        }

        const juce::uint32 remainingMs = maxWaitMs - elapsedMs;
        juce::Thread::sleep (static_cast<int> (std::min<juce::uint32> (10u, remainingMs)));
    }

    if (cancelFlag != nullptr && cancelFlag->load (std::memory_order_acquire))
    {
        errorOut = "Cancelled";
        return false;
    }

    const juce::uint32 exitCode = proc.getExitCode();
    if (exitCode != 0)
    {
        const juce::String stderrText = proc.readAllProcessOutput().trim();
        errorOut = args[0] + " failed with exit code " + juce::String (static_cast<int> (exitCode));
        if (stderrText.isNotEmpty())
            errorOut += ": " + stderrText;
        return false;
    }

    return true;
}

bool UpdateInstaller::stageMacOsBundleFromVolume (const juce::File& mountedVolumeRoot,
                                                  const juce::File& stagedBundlePath,
                                                  juce::String& errorOut,
                                                  std::atomic<bool>* cancelFlag)
{
    errorOut.clear();

    if (cancelFlag != nullptr && cancelFlag->load (std::memory_order_acquire))
    {
        errorOut = "Cancelled";
        return false;
    }

   #if JUCE_MAC
    const juce::File sourceBundle = mountedVolumeRoot.getChildFile ("VoxRack.app");
    if (! sourceBundle.exists() || ! sourceBundle.isDirectory())
    {
        errorOut = "Mounted volume does not contain VoxRack.app";
        return false;
    }

    if (stagedBundlePath == juce::File())
    {
        errorOut = "Invalid staged bundle path";
        return false;
    }

    if (stagedBundlePath.exists() && ! stagedBundlePath.deleteRecursively())
    {
        errorOut = "Failed to remove stale staged app bundle";
        return false;
    }

    auto cleanupOnFailure = makeScopedExit ([&stagedBundlePath]
    {
        stagedBundlePath.deleteRecursively();
    });

    if (! runProcessWithTimeout (juce::StringArray { "/usr/bin/ditto",
                                                     sourceBundle.getFullPathName(),
                                                     stagedBundlePath.getFullPathName() },
                                 kDittoTimeoutMs,
                                 errorOut,
                                 cancelFlag))
    {
        return false;
    }

    const juce::File stagedGui = stagedBundlePath.getChildFile ("Contents").getChildFile ("MacOS").getChildFile ("VoxRack");
    if (! stagedGui.existsAsFile() || stagedGui.getSize() <= 0)
    {
        errorOut = "Staged VoxRack.app is missing Contents/MacOS/VoxRack";
        return false;
    }

    if (! runProcessWithTimeout (juce::StringArray { "/usr/bin/xattr",
                                                     "-dr",
                                                     "com.apple.quarantine",
                                                     stagedBundlePath.getFullPathName() },
                                 kXattrTimeoutMs,
                                 errorOut,
                                 cancelFlag))
    {
        return false;
    }

    cleanupOnFailure.release();
    return true;
   #else
    juce::ignoreUnused (mountedVolumeRoot, stagedBundlePath, cancelFlag);
    errorOut = "macOS bundle staging is only supported on macOS";
    return false;
   #endif
}

StageResult UpdateInstaller::stageUpdateBeforeQuit (const juce::File& verifiedPackageFile,
                                                    const juce::File& executableOrBundle,
                                                    UpdatePlatform platform,
                                                    std::atomic<bool>* cancelFlag)
{
    StageResult result;
    result.downloadedPackage = verifiedPackageFile;

    if (cancelFlag != nullptr && cancelFlag->load (std::memory_order_acquire))
    {
        result.outcome = StageOutcome::Failed;
        result.message = "Cancelled";
        return result;
    }

    result.target = inspectInstallTarget (executableOrBundle, platform);

    if (! result.target.isWritable)
    {
        result.outcome = StageOutcome::FallbackManualReveal;
        result.message = result.target.readOnlyReason.isNotEmpty()
            ? result.target.readOnlyReason
            : "Install target is not writable";
        return result;
    }

    if (! verifiedPackageFile.existsAsFile())
    {
        result.outcome = StageOutcome::Failed;
        result.message = "Verified update package file does not exist";
        return result;
    }

    if (platform == UpdatePlatform::WindowsX64)
    {
        const juce::File stagedDir = result.target.targetRoot.getChildFile (".voxrack-staged");
        juce::String extractError;
        if (! extractWindowsZipToStaging (verifiedPackageFile, stagedDir, extractError, cancelFlag))
        {
            result.outcome = StageOutcome::Failed;
            result.message = extractError;
            return result;
        }

        result.outcome = StageOutcome::StagedReadyToSwap;
        result.stagedPath = stagedDir;
        result.message = "Staged Windows update ready for atomic swap";
        return result;
    }

   #if JUCE_MAC
    const juce::File stagedBundle = result.target.targetRoot.getParentDirectory().getChildFile (".VoxRack.app.staged");
    const juce::File mountDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
        .getChildFile ("voxrack-dmg-mnt-" + juce::Uuid().toString());

    if (! mountDir.createDirectory())
    {
        result.outcome = StageOutcome::Failed;
        result.message = "Failed to create temporary DMG mount point";
        return result;
    }

    bool attached = false;
    auto detachAndCleanup = makeScopedExit ([&attached, &mountDir]
    {
        if (attached)
        {
            juce::String detachErr;
            (void) runProcessWithTimeout (juce::StringArray { "/usr/bin/hdiutil",
                                                              "detach",
                                                              mountDir.getFullPathName(),
                                                              "-force" },
                                          kHdiutilDetachTimeoutMs,
                                          detachErr);
        }

        if (! mountDir.deleteRecursively() && ! attached && mountDir.exists())
        {
            juce::String detachErr;
            (void) runProcessWithTimeout (juce::StringArray { "/usr/bin/hdiutil",
                                                              "detach",
                                                              mountDir.getFullPathName(),
                                                              "-force" },
                                          kHdiutilDetachTimeoutMs,
                                          detachErr);
            mountDir.deleteRecursively();
        }
    });

    // Killing hdiutil during attach can leave its helper mounting the image
    // after our cleanup has run. Let the bounded attach finish, then let
    // stageMacOsBundleFromVolume observe cancellation under the detach guard.
    juce::String hdiutilErr;
    if (! runProcessWithTimeout (juce::StringArray { "/usr/bin/hdiutil",
                                                     "attach",
                                                     "-nobrowse",
                                                     "-readonly",
                                                     "-noidme",
                                                     "-mountpoint",
                                                     mountDir.getFullPathName(),
                                                     verifiedPackageFile.getFullPathName() },
                                 kHdiutilAttachTimeoutMs,
                                 hdiutilErr))
    {
        result.outcome = StageOutcome::Failed;
        result.message = hdiutilErr;
        return result;
    }

    attached = true;

    juce::String stageErr;
    if (! stageMacOsBundleFromVolume (mountDir, stagedBundle, stageErr, cancelFlag))
    {
        result.outcome = StageOutcome::Failed;
        result.message = stageErr;
        return result;
    }

    result.outcome = StageOutcome::StagedReadyToSwap;
    result.stagedPath = stagedBundle;
    result.message = "Staged macOS bundle ready for atomic swap";
    return result;
   #else
    result.outcome = StageOutcome::Failed;
    result.message = "macOS DMG staging is only supported on macOS";
    return result;
   #endif
}

juce::String UpdateInstaller::buildPosixSwapScript()
{
    return
        "wait_pid() {\n"
        "  p=\"$1\"\n"
        "  [ -z \"$p\" ] || [ \"$p\" -le 0 ] 2>/dev/null && return 0\n"
        "  i=0\n"
        "  while kill -0 \"$p\" 2>/dev/null; do\n"
        "    i=$((i + 1))\n"
        "    [ \"$i\" -ge 150 ] && return 1\n"
        "    sleep 0.1\n"
        "  done\n"
        "  return 0\n"
        "}\n"
        "wait_pid \"$1\" || exit 1\n"
        "wait_pid \"$2\" || exit 1\n"
        "APP=\"$3\"\n"
        "STAGED=\"$4\"\n"
        "RELAUNCH=\"$5\"\n"
        "BAK=\"${APP}.bak\"\n"
        "[ -d \"$STAGED\" ] || exit 1\n"
        "rm -rf \"$BAK\" || exit 1\n"
        "[ ! -e \"$BAK\" ] || exit 1\n"
        "if [ -e \"$APP\" ]; then\n"
        "  mv \"$APP\" \"$BAK\" || exit 1\n"
        "fi\n"
        "if ! mv \"$STAGED\" \"$APP\"; then\n"
        "  if [ -e \"$BAK\" ] && [ ! -e \"$APP\" ]; then\n"
        "    mv \"$BAK\" \"$APP\"\n"
        "  fi\n"
        "  exit 1\n"
        "fi\n"
        "rm -rf \"$BAK\"\n"
        "if [ \"$RELAUNCH\" = \"1\" ]; then\n"
        "  /usr/bin/open \"$APP\" >/dev/null 2>&1 &\n"
        "fi\n"
        "exit 0\n";
}

juce::String UpdateInstaller::buildWindowsSwapPowerShellScript (const SwapPlan& plan)
{
    const juce::String escapedTarget = escapePowerShellSingleQuoted (plan.targetRoot.getFullPathName());
    const juce::String escapedStaged = escapePowerShellSingleQuoted (plan.stagedPath.getFullPathName());

    juce::String script;
    script << "$ErrorActionPreference = 'Stop'\n"
           << "function Wait-VoxRackPid([int]$procId) {\n"
           << "    if ($procId -le 0) { return $true }\n"
           << "    for ($i = 0; $i -lt 150; $i++) {\n"
           << "        if (-not (Get-Process -Id $procId -ErrorAction SilentlyContinue)) { return $true }\n"
           << "        Start-Sleep -Milliseconds 100\n"
           << "    }\n"
           << "    return $false\n"
           << "}\n"
           << "if (-not (Wait-VoxRackPid " << plan.waitGuiPid << ")) { exit 1 }\n"
           << "if (-not (Wait-VoxRackPid " << plan.waitCliPid << ")) { exit 1 }\n"
           << "$targetDir = '" << escapedTarget << "'\n"
           << "$stagedDir = '" << escapedStaged << "'\n"
           << "$relaunch = " << (plan.relaunchGui ? "$true" : "$false") << "\n"
           << "if (-not (Test-Path -LiteralPath $stagedDir -PathType Container)) { exit 1 }\n"
           << "$requiredFiles = @('VoxRack.exe', 'voxrack-cli.exe')\n"
           << "foreach ($req in $requiredFiles) {\n"
           << "    if (-not (Test-Path -LiteralPath (Join-Path $stagedDir $req) -PathType Leaf)) { exit 1 }\n"
           << "}\n"
           << "$stagedItems = @(Get-ChildItem -LiteralPath $stagedDir -Force)\n"
           << "$backedUp = New-Object System.Collections.Generic.List[string]\n"
           << "$installed = New-Object System.Collections.Generic.List[string]\n"
           << "try {\n"
           << "    foreach ($item in $stagedItems) {\n"
           << "        $name = $item.Name\n"
           << "        $dest = Join-Path $targetDir $name\n"
           << "        $bak = \"$dest.bak\"\n"
           << "        if (Test-Path -LiteralPath $bak) {\n"
           << "            Remove-Item -LiteralPath $bak -Recurse -Force\n"
           << "        }\n"
           << "        if (Test-Path -LiteralPath $dest) {\n"
           << "            Move-Item -LiteralPath $dest -Destination $bak -Force\n"
           << "            $backedUp.Add($name)\n"
           << "        }\n"
           << "    }\n"
           << "    foreach ($item in $stagedItems) {\n"
           << "        $name = $item.Name\n"
           << "        $dest = Join-Path $targetDir $name\n"
           << "        Move-Item -LiteralPath $item.FullName -Destination $dest -Force\n"
           << "        $installed.Add($name)\n"
           << "    }\n"
           << "} catch {\n"
           << "    foreach ($name in $installed) {\n"
           << "        $dest = Join-Path $targetDir $name\n"
           << "        if (Test-Path -LiteralPath $dest) {\n"
           << "            Remove-Item -LiteralPath $dest -Recurse -Force -ErrorAction SilentlyContinue\n"
           << "        }\n"
           << "    }\n"
           << "    foreach ($name in $backedUp) {\n"
           << "        $dest = Join-Path $targetDir $name\n"
           << "        $bak = \"$dest.bak\"\n"
           << "        if ((Test-Path -LiteralPath $bak) -and (-not (Test-Path -LiteralPath $dest))) {\n"
           << "            Move-Item -LiteralPath $bak -Destination $dest -Force -ErrorAction SilentlyContinue\n"
           << "        }\n"
           << "    }\n"
           << "    exit 1\n"
           << "}\n"
           << "foreach ($name in $backedUp) {\n"
           << "    $bak = (Join-Path $targetDir $name) + '.bak'\n"
           << "    if (Test-Path -LiteralPath $bak) {\n"
           << "        Remove-Item -LiteralPath $bak -Recurse -Force -ErrorAction SilentlyContinue\n"
           << "    }\n"
           << "}\n"
           << "Remove-Item -LiteralPath $stagedDir -Recurse -Force -ErrorAction SilentlyContinue\n"
           << "if ($relaunch) {\n"
           << "    $guiExe = Join-Path $targetDir 'VoxRack.exe'\n"
           << "    if (Test-Path -LiteralPath $guiExe -PathType Leaf) {\n"
           << "        Start-Process -FilePath $guiExe -WorkingDirectory $targetDir\n"
           << "    }\n"
           << "}\n"
           << "exit 0\n";

    return script;
}

juce::String UpdateInstaller::encodePowerShellBase64Utf16Le (const juce::String& script)
{
    if (script.isEmpty())
        return {};

    std::vector<juce::uint8> utf16LeBytes;
    utf16LeBytes.reserve (static_cast<size_t> (script.length()) * 2u);

    auto appendUnit = [&utf16LeBytes] (juce::uint16 codeUnit)
    {
        utf16LeBytes.push_back (static_cast<juce::uint8> (codeUnit & 0xFFu));
        utf16LeBytes.push_back (static_cast<juce::uint8> ((codeUnit >> 8) & 0xFFu));
    };

    auto ptr = script.getCharPointer();
    while (! ptr.isEmpty())
    {
        const juce::uint32 cp = static_cast<juce::uint32> (ptr.getAndAdvance());
        if (cp <= 0xFFFFu)
        {
            appendUnit (static_cast<juce::uint16> (cp));
        }
        else if (cp <= 0x10FFFFu)
        {
            const juce::uint32 offset = cp - 0x10000u;
            appendUnit (static_cast<juce::uint16> (0xD800u + (offset >> 10)));
            appendUnit (static_cast<juce::uint16> (0xDC00u + (offset & 0x3FFu)));
        }
    }

    return juce::Base64::toBase64 (utf16LeBytes.data(), utf16LeBytes.size());
}

bool UpdateInstaller::launchDetachedSwap (const SwapPlan& plan, juce::String& errorOut)
{
    errorOut.clear();

    if (plan.platform != UpdateManager::currentPlatform())
    {
        errorOut = "Swap plan platform does not match current OS";
        return false;
    }

    if (plan.targetRoot == juce::File() || plan.stagedPath == juce::File())
    {
        errorOut = "Invalid swap target or staged path";
        return false;
    }

    if (! plan.stagedPath.exists() || ! plan.stagedPath.isDirectory())
    {
        errorOut = "Staged update path does not exist";
        return false;
    }

   #if JUCE_WINDOWS
    const juce::String psScript = buildWindowsSwapPowerShellScript (plan);
    const juce::String encoded = encodePowerShellBase64Utf16Le (psScript);
    if (encoded.isEmpty())
    {
        errorOut = "Failed to encode Windows swap PowerShell command";
        return false;
    }

    wchar_t sysDir[MAX_PATH] = {};
    const UINT sysLen = GetSystemDirectoryW (sysDir, MAX_PATH);
    if (sysLen == 0 || sysLen >= MAX_PATH)
    {
        errorOut = "Failed to locate Windows system directory for PowerShell";
        return false;
    }

    const juce::File candidate = juce::File (juce::String (sysDir))
        .getChildFile ("WindowsPowerShell")
        .getChildFile ("v1.0")
        .getChildFile ("powershell.exe");
    if (! candidate.existsAsFile())
    {
        errorOut = "Windows PowerShell executable not found at: " + candidate.getFullPathName();
        return false;
    }

    const juce::String psExe = candidate.getFullPathName();

    const juce::String cmdLine = "\"" + psExe
        + "\" -NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -EncodedCommand "
        + encoded;
    std::wstring mutableCmdLine (cmdLine.toWideCharPointer());

    STARTUPINFOW si = {};
    si.cb = sizeof (si);
    PROCESS_INFORMATION pi = {};

    const DWORD creationFlags = CREATE_NO_WINDOW | DETACHED_PROCESS | CREATE_UNICODE_ENVIRONMENT;
    if (! CreateProcessW (psExe.toWideCharPointer(),
                          mutableCmdLine.data(),
                          nullptr,
                          nullptr,
                          FALSE,
                          creationFlags,
                          nullptr,
                          nullptr,
                          &si,
                          &pi))
    {
        errorOut = "CreateProcessW failed with Win32 error "
            + juce::String (static_cast<unsigned long> (GetLastError()));
        return false;
    }

    CloseHandle (pi.hThread);
    CloseHandle (pi.hProcess);
    return true;
   #else
    const juce::String wrappedScript = "( " + buildPosixSwapScript() + "\n) </dev/null >/dev/null 2>&1 &";

    std::string shPath = "/bin/sh";
    std::string flagC = "-c";
    std::string scriptArg = wrappedScript.toStdString();
    std::string progArg = "_";
    std::string guiPidArg = juce::String (plan.waitGuiPid).toStdString();
    std::string cliPidArg = juce::String (plan.waitCliPid).toStdString();
    std::string targetArg = plan.targetRoot.getFullPathName().toStdString();
    std::string stagedArg = plan.stagedPath.getFullPathName().toStdString();
    std::string relaunchArg = plan.relaunchGui ? "1" : "0";

    long maxFd = 4096;
    struct rlimit rl = {};
    if (::getrlimit (RLIMIT_NOFILE, &rl) == 0 && rl.rlim_cur != RLIM_INFINITY)
        maxFd = std::clamp<long> (static_cast<long> (rl.rlim_cur), 256L, 16384L);
    else
    {
        const long sysMax = ::sysconf (_SC_OPEN_MAX);
        if (sysMax > 0)
            maxFd = std::clamp<long> (sysMax, 256L, 16384L);
    }

    const pid_t firstPid = ::fork();
    if (firstPid < 0)
    {
        errorOut = "Failed to fork detached swapper";
        return false;
    }

    if (firstPid == 0)
    {
        if (::setsid() < 0) {}

        const pid_t secondPid = ::fork();
        if (secondPid != 0)
            _exit (secondPid < 0 ? 1 : 0);

        const int devNull = ::open ("/dev/null", O_RDWR);
        if (devNull >= 0)
        {
            if (::dup2 (devNull, STDIN_FILENO) < 0) {}
            if (::dup2 (devNull, STDOUT_FILENO) < 0) {}
            if (::dup2 (devNull, STDERR_FILENO) < 0) {}
            if (devNull > STDERR_FILENO)
                ::close (devNull);
        }

        for (int fd = 3; fd < static_cast<int> (maxFd); ++fd)
            ::close (fd);

        char* const argv[] = {
            shPath.data(),
            flagC.data(),
            scriptArg.data(),
            progArg.data(),
            guiPidArg.data(),
            cliPidArg.data(),
            targetArg.data(),
            stagedArg.data(),
            relaunchArg.data(),
            nullptr
        };

        ::execv (shPath.c_str(), argv);
        _exit (127);
    }

    int status = 0;
    while (::waitpid (firstPid, &status, 0) < 0 && errno == EINTR)
    {
    }

    if (! WIFEXITED (status) || WEXITSTATUS (status) != 0)
    {
        errorOut = "Detached swapper helper failed to initialize";
        return false;
    }

    return true;
   #endif
}

} // namespace voxrack
