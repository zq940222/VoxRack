#include "update/UpdateInstaller.h"
#include "VoxRackVersion.h"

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

#if JUCE_WINDOWS
bool isReparsePoint (const juce::File&);
#endif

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

   #if JUCE_WINDOWS
    if (isReparsePoint (stagingDir))
    {
        errorOut = "Refusing to replace a linked staging directory";
        return false;
    }
   #endif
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

#if JUCE_WINDOWS
namespace {
constexpr const char* payload[] = { "voxrack-cli.exe", "VoxRack.exe", "vrlinear-LICENSE.txt", "vrstretch-LICENSE.txt" };

bool isReparsePoint (const juce::File& path)
{
    const auto attrs = GetFileAttributesW (path.getFullPathName().toWideCharPointer());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
}

// A rename on the same volume can move an in-use Windows image to a new
// name. Never overwrite a pre-existing backup, or fall back to copy/delete.
bool renameUpdateFile (const juce::File& from, const juce::File& to, juce::String& error)
{
    for (int i = 0;; ++i)
    {
        if (MoveFileW (from.getFullPathName().toWideCharPointer(), to.getFullPathName().toWideCharPointer()))
            return true;
        const auto code = GetLastError();
        if (i == 10 || (code != ERROR_SHARING_VIOLATION && code != ERROR_LOCK_VIOLATION && code != ERROR_ACCESS_DENIED))
        {
            error = from.getFileName() + " (Win32 " + juce::String ((int) code) + ")";
            return false;
        }
        Sleep (80);
    }
}

juce::String eventName (const juce::String& token)
{
    return "Local\\VoxRackUpdate-" + token;
}

bool startFinaliser (const SwapPlan& plan, const juce::String& token, juce::String& error)
{
    const auto name = eventName (token);
    const auto ready = CreateEventW (nullptr, TRUE, FALSE, name.toWideCharPointer());
    const auto commit = CreateEventW (nullptr, TRUE, FALSE, (name + "-commit").toWideCharPointer());
    auto closeEvents = makeScopedExit ([&] { if (ready) CloseHandle (ready); if (commit) CloseHandle (commit); });
    if (! ready || ! commit)
    {
        error = "Cannot initialise update confirmation";
        return false;
    }

    const auto cli = plan.targetRoot.getChildFile ("voxrack-cli.exe").getFullPathName();
    std::wstring cmd ((cli.quoted() + " --finish-update " + token + " " + juce::String (plan.waitGuiPid)
                   + " " + juce::String (plan.waitCliPid) + (plan.relaunchGui ? " 1" : " 0")).toWideCharPointer());
    STARTUPINFOW startup {};
    startup.cb = sizeof (startup);
    PROCESS_INFORMATION process {};
    if (! CreateProcessW (cli.toWideCharPointer(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                          nullptr, plan.targetRoot.getFullPathName().toWideCharPointer(), &startup, &process))
    {
        const auto code = GetLastError();
        error = "voxrack-cli.exe (Win32 " + juce::String ((int) code) + ")";
        return false;
    }
    CloseHandle (process.hThread);
    auto closeProcess = makeScopedExit ([&] { CloseHandle (process.hProcess); });
    const HANDLE signals[] = { process.hProcess, ready };
    if (WaitForMultipleObjects (2, signals, FALSE, 6000) != WAIT_OBJECT_0 + 1 || ! SetEvent (commit))
    {
        error = "Update helper did not confirm startup";
        return false;
    }
    return true;
}

bool installWindowsPayload (const SwapPlan& plan, juce::String& error)
{
    const auto& root = plan.targetRoot;
    const auto& stage = plan.stagedPath;
    if (stage != root.getChildFile (".voxrack-staged") || isReparsePoint (stage))
    {
        error = "Invalid Windows update directory";
        return false;
    }

    struct Change { juce::File source, dest, saved; bool moved = false, installed = false; };
    const auto token = juce::Uuid().toString();
    const auto backup = root.getChildFile (".voxrack-rollback-" + token);
    std::vector<Change> changes;
    for (const auto* name : payload)
    {
        const auto source = stage.getChildFile (name);
        const auto dest = root.getChildFile (name);
        if (isReparsePoint (source) || isReparsePoint (dest) || dest.isDirectory()
            || (source.exists() && (! source.existsAsFile() || source.getSize() <= 0))
            || (! source.exists() && juce::String (name).endsWith (".exe")))
        {
            error = "Invalid update file: " + juce::String (name);
            return false;
        }
        if (source.exists()) changes.push_back ({ source, dest, backup.getChildFile (name) });
    }
    DWORD type = 0;
    if (! GetBinaryTypeW (stage.getChildFile ("VoxRack.exe").getFullPathName().toWideCharPointer(), &type)
        || type != SCS_64BIT_BINARY)
    {
        error = "Invalid Windows x64 application: VoxRack.exe";
        return false;
    }
    if (! CreateDirectoryW (backup.getFullPathName().toWideCharPointer(), nullptr))
    {
        error = "Cannot create rollback directory";
        return false;
    }

    // Run the critical section before the caller quits. Failures are now
    // observable by both the update dialog and the command-line client.
    auto rollback = makeScopedExit ([&]
    {
        juce::String failure;
        for (auto i = changes.rbegin(); i != changes.rend(); ++i)
        {
            if (i->installed && ! renameUpdateFile (i->dest, i->source, failure)) continue;
            if (i->moved) renameUpdateFile (i->saved, i->dest, failure);
        }
        if (failure.isNotEmpty())
            error += ". Rollback incomplete: " + failure + ". Backup: " + backup.getFullPathName();
        else
            RemoveDirectoryW (backup.getFullPathName().toWideCharPointer());
    });

    for (auto& f : changes)
    {
        if (f.dest.exists())
        {
            if (! renameUpdateFile (f.dest, f.saved, error)) return false;
            f.moved = true;
        }
        if (! renameUpdateFile (f.source, f.dest, error)) return false;
        f.installed = true;
    }
    if (! startFinaliser (plan, token, error)) return false;
    rollback.release();
    RemoveDirectoryW (stage.getFullPathName().toWideCharPointer());
    return true;
}
} // namespace

// The freshly installed CLI only handles cleanup and restart. Paths never
// come from command-line input and the caller must confirm the transaction.
int UpdateInstaller::finishWindowsUpdate (const juce::StringArray& args)
{
    if (args.size() != 5 || args[1].length() != 32 || ! args[1].containsOnly ("0123456789abcdef"))
        return 1;
    const auto name = eventName (args[1]);
    const auto ready = OpenEventW (EVENT_MODIFY_STATE, FALSE, name.toWideCharPointer());
    const auto commit = OpenEventW (SYNCHRONIZE, FALSE, (name + "-commit").toWideCharPointer());
    auto closeEvents = makeScopedExit ([&] { if (ready) CloseHandle (ready); if (commit) CloseHandle (commit); });
    if (! ready || ! commit) return 1;

    HANDLE parents[2] {};
    DWORD count = 0;
    auto closeParents = makeScopedExit ([&] { for (DWORD i = 0; i < count; ++i) CloseHandle (parents[i]); });
    for (int i : { 2, 3 })
    {
        const auto pid = args[i].getIntValue();
        if (pid <= 0) continue;
        if (const auto process = OpenProcess (SYNCHRONIZE, FALSE, static_cast<DWORD> (pid)))
            parents[count++] = process;
        else if (GetLastError() != ERROR_INVALID_PARAMETER)
            return 1;
    }
    if (! SetEvent (ready) || WaitForSingleObject (commit, 10000) != WAIT_OBJECT_0) return 1;
    const auto root = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
    const auto backup = root.getChildFile (".voxrack-rollback-" + args[1]);
    const bool restart = args[4] == "1";
    const auto report = [&] (const juce::String& message)
    {
        root.getChildFile ("VoxRack-update.log").appendText (juce::Time::getCurrentTime().toISO8601 (true) + " " + message + "\n");
        if (restart) MessageBoxW (nullptr, message.toWideCharPointer(), L"VoxRack", MB_ICONWARNING | MB_OK);
        return 1;
    };
    if (count && WaitForMultipleObjects (count, parents, TRUE, 60000) != WAIT_OBJECT_0)
        return report (juce::String::fromUTF8 ("更新已安装。旧程序尚未退出，请退出后手动打开 VoxRack。"));

    // Portable copies must not change a separate Inno Setup installation.
    const juce::String key = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\VoxRack_is1\\";
    auto installed = juce::WindowsRegistry::getValue (key + "InstallLocation");
    if (installed.isNotEmpty() && juce::File::isAbsolutePath (installed) && juce::File (installed) == root)
    {
        const auto oldVersion = juce::WindowsRegistry::getValue (key + "DisplayVersion");
        const auto title = juce::WindowsRegistry::getValue (key + "DisplayName");
        const juce::String version (getAppVersion());
        if (oldVersion.isNotEmpty() && title.endsWith (oldVersion))
            juce::WindowsRegistry::setValue (key + "DisplayName", title.dropLastCharacters (oldVersion.length()) + version);
        juce::WindowsRegistry::setValue (key + "DisplayVersion", version);
    }

    if (! isReparsePoint (backup))
    {
        for (const auto* file : payload)
            DeleteFileW (backup.getChildFile (file).getFullPathName().toWideCharPointer());
        RemoveDirectoryW (backup.getFullPathName().toWideCharPointer());
    }
    if (restart)
    {
        const auto exe = root.getChildFile ("VoxRack.exe").getFullPathName();
        STARTUPINFOW startup {};
        startup.cb = sizeof (startup);
        PROCESS_INFORMATION process {};
        if (! CreateProcessW (exe.toWideCharPointer(), nullptr, nullptr, nullptr, FALSE, 0,
                              nullptr, root.getFullPathName().toWideCharPointer(), &startup, &process))
            return report (juce::String::fromUTF8 ("更新已安装，请手动打开 ") + exe);
        CloseHandle (process.hThread);
        CloseHandle (process.hProcess);
    }
    return 0;
}
#endif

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
    return installWindowsPayload (plan, errorOut);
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
