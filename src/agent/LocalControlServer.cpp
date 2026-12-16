#include "agent/LocalControlServer.h"

#include "VoxRackVersion.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <random>
#include <string>
#include <utility>
#include <vector>

#if JUCE_WINDOWS
 #include <process.h>
#else
 #include <sys/stat.h>
 #include <unistd.h>
#endif

namespace voxrack {

namespace {

constexpr size_t kMaxHeaderBytes = 16384; // 16 KB
constexpr int kHeaderReadTimeoutMs = 2000;
constexpr int kBodyReadTimeoutMs = 3000;
constexpr int kWriteTimeoutMs = 2000;

inline double sanitizeFiniteDouble (double value, double fallback) noexcept
{
    return std::isfinite (value) ? value : fallback;
}

inline double sanitizeFiniteFloat (float value, float fallback) noexcept
{
    return std::isfinite (value) ? static_cast<double> (value) : static_cast<double> (fallback);
}

int getCurrentProcessId() noexcept
{
   #if JUCE_WINDOWS
    return static_cast<int> (::_getpid());
   #else
    return static_cast<int> (::getpid());
   #endif
}

juce::String generateRandomHexToken32()
{
    std::random_device rd;
    juce::Random swRng (juce::Time::getHighResolutionTicks()
                        ^ (juce::Time::currentTimeMillis() << 17)
                        ^ static_cast<juce::int64> (getCurrentProcessId()));

    std::array<std::uint8_t, 16> bytes {};
    for (size_t wordIdx = 0; wordIdx < 4; ++wordIdx)
    {
        const auto hw = static_cast<std::uint32_t> (rd());
        const auto sw = static_cast<std::uint32_t> (swRng.nextInt());
        const std::uint32_t mixed = hw ^ (sw + 0x9e3779b9u + (hw << 6) + (hw >> 2));
        bytes[wordIdx * 4 + 0] = static_cast<std::uint8_t> ((mixed >> 24) & 0xffu);
        bytes[wordIdx * 4 + 1] = static_cast<std::uint8_t> ((mixed >> 16) & 0xffu);
        bytes[wordIdx * 4 + 2] = static_cast<std::uint8_t> ((mixed >> 8) & 0xffu);
        bytes[wordIdx * 4 + 3] = static_cast<std::uint8_t> (mixed & 0xffu);
    }

    static constexpr char kHexDigits[] = "0123456789abcdef";
    char hex[33];
    for (size_t i = 0; i < bytes.size(); ++i)
    {
        hex[i * 2 + 0] = kHexDigits[(bytes[i] >> 4) & 0x0fu];
        hex[i * 2 + 1] = kHexDigits[bytes[i] & 0x0fu];
    }
    hex[32] = '\0';
    return juce::String (hex);
}

bool constantTimeTokenEquals (const juce::String& candidate, const juce::String& expected) noexcept
{
    const char* a = candidate.toRawUTF8();
    const char* b = expected.toRawUTF8();
    const size_t aLen = std::strlen (a);
    const size_t bLen = std::strlen (b);
    const size_t maxLen = std::max (aLen, bLen);

    unsigned int diff = (aLen == bLen) ? 0u : 1u;
    for (size_t i = 0; i < maxLen; ++i)
    {
        const unsigned char ca = (i < aLen) ? static_cast<unsigned char> (a[i]) : 0u;
        const unsigned char cb = (i < bLen) ? static_cast<unsigned char> (b[i]) : 0u;
        diff |= static_cast<unsigned int> (ca ^ cb);
    }

    return (diff == 0u) && (bLen > 0u);
}

bool parseStrictContentLength (const juce::String& raw, juce::int64& outLength) noexcept
{
    const juce::String trimmed = raw.trim();
    if (trimmed.isEmpty())
        return false;

    constexpr juce::int64 kMaxAllowedParse = 1024LL * 1024LL * 1024LL;
    juce::int64 acc = 0;
    for (auto ptr = trimmed.getCharPointer(); ! ptr.isEmpty(); ++ptr)
    {
        const auto ch = *ptr;
        if (ch < '0' || ch > '9')
            return false;

        const juce::int64 digit = static_cast<juce::int64> (ch - '0');
        if (acc > (kMaxAllowedParse - digit) / 10)
        {
            outLength = kMaxAllowedParse;
            return true;
        }
        acc = acc * 10 + digit;
    }

    outLength = acc;
    return true;
}

bool writeRuntimeFileAtomically (const juce::File& storageDir,
                                 const juce::File& runtimeFile,
                                 int port,
                                 const juce::String& token,
                                 const juce::String& executablePath)
{
    if (! storageDir.createDirectory())
        return false;

    auto* obj = new juce::DynamicObject();
    obj->setProperty ("pid", getCurrentProcessId());
    obj->setProperty ("port", port);
    obj->setProperty ("token", token);
    obj->setProperty ("version", juce::String (getAppVersion()));
    obj->setProperty ("executablePath", executablePath);

    const juce::String jsonText = juce::JSON::toString (juce::var (obj), false);
    const juce::File tempFile = storageDir.getChildFile (".runtime.json.tmp." + token.substring (0, 12));

    if (! tempFile.replaceWithText (jsonText, false, false, "\n"))
    {
        tempFile.deleteFile();
        return false;
    }

   #if ! JUCE_WINDOWS
    ::chmod (tempFile.getFullPathName().toRawUTF8(), 0600);
   #endif

    if (! tempFile.moveFileTo (runtimeFile))
    {
        tempFile.deleteFile();
        return false;
    }

   #if ! JUCE_WINDOWS
    ::chmod (runtimeFile.getFullPathName().toRawUTF8(), 0600);
   #endif

    return true;
}

void writeHttpResponse (juce::StreamingSocket& client,
                        int statusCode,
                        const char* statusReason,
                        const juce::var& jsonPayload)
{
    const juce::String jsonBody = juce::JSON::toString (jsonPayload, true);
    const std::string bodyUtf8 = jsonBody.toStdString();

    std::string response;
    response.reserve (256 + bodyUtf8.size());
    response += "HTTP/1.1 " + std::to_string (statusCode) + " " + statusReason + "\r\n";
    response += "Content-Type: application/json; charset=utf-8\r\n";
    response += "Content-Length: " + std::to_string (bodyUtf8.size()) + "\r\n";
    response += "Cache-Control: no-store\r\n";
    response += "X-Content-Type-Options: nosniff\r\n";
    response += "Connection: close\r\n\r\n";
    response += bodyUtf8;

    const double deadlineMs = juce::Time::getMillisecondCounterHiRes() + static_cast<double> (kWriteTimeoutMs);
    size_t totalSent = 0;
    while (totalSent < response.size())
    {
        const double remainingMs = deadlineMs - juce::Time::getMillisecondCounterHiRes();
        if (remainingMs <= 0.0)
            break;

        const int waitMs = std::clamp (static_cast<int> (remainingMs), 1, 100);
        const int ready = client.waitUntilReady (false, waitMs);
        if (ready < 0)
            break;
        if (ready == 0)
            continue;

        const int toWrite = static_cast<int> (std::min<size_t> (response.size() - totalSent, 65536u));
        const int written = client.write (response.data() + totalSent, toWrite);
        if (written <= 0)
            break;
        totalSent += static_cast<size_t> (written);
    }
}

void writeHttpError (juce::StreamingSocket& client,
                     int statusCode,
                     const char* statusReason,
                     const juce::String& message)
{
    auto* obj = new juce::DynamicObject();
    obj->setProperty ("ok", false);
    obj->setProperty ("error", message);
    writeHttpResponse (client, statusCode, statusReason, juce::var (obj));
}

} // namespace

class LocalControlServer::ClientConnectionJob final : public juce::ThreadPoolJob
{
public:
    ClientConnectionJob (LocalControlServer& owner, std::unique_ptr<juce::StreamingSocket> clientSocket)
        : juce::ThreadPoolJob ("VoxRackControlRequest"),
          owner_ (owner),
          client_ (std::move (clientSocket))
    {
    }

    ~ClientConnectionJob() override
    {
        if (client_ != nullptr)
            client_->close();
    }

    JobStatus runJob() override
    {
        if (client_ != nullptr && ! owner_.shouldAbortRequest (this))
            owner_.handleClientConnection (*client_, this);

        if (client_ != nullptr)
            client_->close();

        return jobHasFinished;
    }

private:
    LocalControlServer& owner_;
    std::unique_ptr<juce::StreamingSocket> client_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ClientConnectionJob)
};

LocalControlServer::LocalControlServer (VoxRackEngine& engine,
                                        SceneManager& sceneManager,
                                        PluginManager* pluginManager,
                                        AgentTuningSession& tuningSession)
    : juce::Thread ("VoxRackLocalControlAccept"),
      engine_ (engine),
      sceneManager_ (sceneManager),
      pluginManager_ (pluginManager),
      tuningSession_ (tuningSession),
      useMessageThreadForSceneOps_ (juce::JUCEApplicationBase::getInstance() != nullptr)
{
}

LocalControlServer::~LocalControlServer()
{
    stop();
}

bool LocalControlServer::start (const juce::File& storageDir, int preferredPort)
{
    stop();

    const juce::ScopedLock lifecycleLock (lifecycleMutex_);

    if (storageDir == juce::File())
        return false;

    bool bound = false;
    if (preferredPort > 0)
        bound = listener_.createListener (preferredPort, "127.0.0.1");

    if (! bound)
    {
        listener_.close();
        bound = listener_.createListener (0, "127.0.0.1");
    }

    const int actualPort = bound ? listener_.getBoundPort() : -1;
    if (! bound || actualPort <= 0)
    {
        listener_.close();
        return false;
    }

    const juce::String newToken = generateRandomHexToken32();
    const juce::File newRuntimeFile = storageDir.getChildFile ("runtime.json");
    const juce::String exePath = getResolvedExecutablePath();

    if (! writeRuntimeFileAtomically (storageDir, newRuntimeFile, actualPort, newToken, exePath))
    {
        listener_.close();
        return false;
    }

    {
        const juce::ScopedLock infoLock (stateInfoMutex_);
        storageDir_ = storageDir;
        runtimeFile_ = newRuntimeFile;
        authToken_ = newToken;
        callbackGate_ = std::make_shared<CallbackGate>();
    }

    stopping_.store (false, std::memory_order_seq_cst);
    stopEvent_.reset();
    analyzeInFlight_.store (false, std::memory_order_release);
    quitDispatched_.store (false, std::memory_order_release);

    workerPool_ = std::make_unique<juce::ThreadPool> (
        juce::ThreadPool::Options {}.withThreadName ("VoxRackControlWorker")
                                    .withNumberOfThreads (kWorkerPoolThreads));
    boundPort_.store (actualPort, std::memory_order_release);
    running_.store (true, std::memory_order_release);

    startThread();
    return true;
}

void LocalControlServer::stop()
{
    // Set stopping_ BEFORE acquiring locks or joining worker threads so any worker waiting
    // on MessageManager::callAsync aborts within <= 20 ms and never deadlocks the Message Thread.
    stopping_.store (true, std::memory_order_seq_cst);
    stopEvent_.signal();

    {
        const juce::ScopedLock lifecycleLock (lifecycleMutex_);

        const int ownedPort = boundPort_.load (std::memory_order_acquire);
        juce::String ownedToken;
        juce::File ownedRuntimeFile;
        std::shared_ptr<CallbackGate> oldGate;

        {
            const juce::ScopedLock infoLock (stateInfoMutex_);
            ownedToken = authToken_;
            ownedRuntimeFile = runtimeFile_;
            oldGate = callbackGate_;
            callbackGate_.reset();
        }

        if (oldGate != nullptr)
        {
            const juce::ScopedLock gateLock (oldGate->mutex);
            oldGate->alive = false;
        }

        signalThreadShouldExit();
        notify();

        if (isThreadRunning())
            stopThread (4000);

        listener_.close();

        if (workerPool_ != nullptr)
        {
            workerPool_->removeAllJobs (true, 4000);
            workerPool_.reset();
        }

        running_.store (false, std::memory_order_release);
        boundPort_.store (0, std::memory_order_release);

        if (ownedRuntimeFile != juce::File()
            && ownedRuntimeFile.existsAsFile()
            && ownedPort > 0
            && ownedToken.isNotEmpty())
        {
            juce::var parsed;
            if (juce::JSON::parse (ownedRuntimeFile.loadFileAsString(), parsed).wasOk())
            {
                if (const auto* obj = parsed.getDynamicObject())
                {
                    const int filePort = static_cast<int> (obj->getProperty ("port"));
                    const juce::String fileToken = obj->getProperty ("token").toString();
                    if (filePort == ownedPort && fileToken == ownedToken)
                        ownedRuntimeFile.deleteFile();
                }
            }
        }

        {
            const juce::ScopedLock infoLock (stateInfoMutex_);
            authToken_.clear();
            runtimeFile_ = juce::File();
        }
    }

    // Join outside lifecycleMutex_ so an onPrepareQuitForUpdate callback calling stop() never AB-BA deadlocks.
    std::thread threadToJoin;
    {
        const juce::ScopedLock threadLock (quitThreadMutex_);
        if (quitThread_.joinable() && quitThread_.get_id() != std::this_thread::get_id())
            threadToJoin = std::move (quitThread_);
    }

    if (threadToJoin.joinable())
        threadToJoin.join();
}

bool LocalControlServer::isRunning() const noexcept
{
    return running_.load (std::memory_order_acquire);
}

int LocalControlServer::getBoundPort() const noexcept
{
    return boundPort_.load (std::memory_order_acquire);
}

juce::String LocalControlServer::getAuthToken() const
{
    const juce::ScopedLock infoLock (stateInfoMutex_);
    return authToken_;
}

void LocalControlServer::setActiveSceneId (const juce::String& sceneId)
{
    const juce::ScopedLock lock (controlMutex_);
    activeSceneId_ = sceneId;
}

juce::String LocalControlServer::getActiveSceneId() const
{
    const juce::ScopedLock lock (controlMutex_);
    return activeSceneId_;
}

void LocalControlServer::setUseMessageThreadForSceneOps (bool enabled) noexcept
{
    useMessageThreadForSceneOps_.store (enabled, std::memory_order_release);
}

bool LocalControlServer::getUseMessageThreadForSceneOps() const noexcept
{
    return useMessageThreadForSceneOps_.load (std::memory_order_acquire);
}

void LocalControlServer::setExecutablePathOverride (const juce::String& path)
{
    const juce::ScopedLock infoLock (stateInfoMutex_);
    executablePathOverride_ = path;
}

juce::String LocalControlServer::getResolvedExecutablePath() const
{
    {
        const juce::ScopedLock infoLock (stateInfoMutex_);
        if (executablePathOverride_.isNotEmpty())
            return executablePathOverride_;
    }

    return juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName();
}

bool LocalControlServer::shouldAbortRequest (const juce::ThreadPoolJob* job) const noexcept
{
    if (stopping_.load (std::memory_order_acquire) || threadShouldExit())
        return true;

    return (job != nullptr) && job->shouldExit();
}

bool LocalControlServer::executeSceneOp (const juce::ThreadPoolJob* job, std::function<void()> op)
{
    if (shouldAbortRequest (job))
        return false;

    auto* mm = juce::MessageManager::getInstanceWithoutCreating();
    const bool marshalToMessageThread =
        useMessageThreadForSceneOps_.load (std::memory_order_acquire)
        && (mm != nullptr)
        && (! mm->isThisTheMessageThread());

    if (! marshalToMessageThread)
    {
        op();
        return true;
    }

    struct AsyncSceneTask
    {
        juce::CriticalSection mutex;
        juce::WaitableEvent doneEvent;
        std::function<void()> operation;
        bool cancelled = false;
        bool completed = false;
    };

    auto task = std::make_shared<AsyncSceneTask>();
    task->operation = std::move (op);

    if (! juce::MessageManager::callAsync ([task]()
        {
            {
                const juce::ScopedLock lock (task->mutex);
                if (task->cancelled || ! task->operation)
                    return;

                task->operation();
                task->operation = nullptr;
                task->completed = true;
            }
            task->doneEvent.signal();
        }))
    {
        return false;
    }

    while (! task->doneEvent.wait (20))
    {
        if (shouldAbortRequest (job))
        {
            const juce::ScopedLock lock (task->mutex);
            if (! task->completed)
            {
                task->cancelled = true;
                task->operation = nullptr;
                return false;
            }
            return true;
        }
    }

    const juce::ScopedLock lock (task->mutex);
    return task->completed;
}

void LocalControlServer::notifyExternalStateMutated (const std::shared_ptr<CallbackGate>& gate)
{
    if (gate == nullptr)
        return;

    if (juce::MessageManager::getInstanceWithoutCreating() != nullptr)
    {
        juce::MessageManager::callAsync ([this, gate]()
        {
            const juce::ScopedLock gateLock (gate->mutex);
            if (gate->alive && onExternalStateMutated)
                onExternalStateMutated();
        });
    }
}

void LocalControlServer::dispatchPrepareQuitForUpdate (const std::shared_ptr<CallbackGate>& gate)
{
    if (gate == nullptr || stopping_.load (std::memory_order_acquire))
        return;

    if (useMessageThreadForSceneOps_.load (std::memory_order_acquire)
        && juce::MessageManager::getInstanceWithoutCreating() != nullptr)
    {
        if (quitDispatched_.exchange (true, std::memory_order_acq_rel))
            return;

        juce::MessageManager::callAsync ([this, gate]()
        {
            std::function<void()> cb;
            {
                const juce::ScopedLock gateLock (gate->mutex);
                if (gate->alive)
                    cb = onPrepareQuitForUpdate;
            }
            if (cb)
                cb();
        });
        return;
    }

    // Headless / console-test mode: dispatch at most once per server run off workerPool_,
    // and never call join() from a workerPool_ thread (quitThread_ is joined in stop() outside lifecycleMutex_).
    const juce::ScopedLock threadLock (quitThreadMutex_);
    if (stopping_.load (std::memory_order_acquire)
        || quitThread_.joinable()
        || quitDispatched_.exchange (true, std::memory_order_acq_rel))
    {
        return;
    }

    quitThread_ = std::thread ([this, gate]()
    {
        std::function<void()> cb;
        {
            const juce::ScopedLock gateLock (gate->mutex);
            if (gate->alive)
                cb = onPrepareQuitForUpdate;
        }
        if (cb)
            cb();
    });
}

void LocalControlServer::run()
{
    while (! threadShouldExit() && ! stopping_.load (std::memory_order_acquire))
    {
        const int ready = listener_.waitUntilReady (true, 40);
        if (threadShouldExit() || stopping_.load (std::memory_order_acquire))
            break;

        if (ready <= 0)
            continue;

        std::unique_ptr<juce::StreamingSocket> client (listener_.waitForNextConnection());
        if (client == nullptr)
            continue;

        if (threadShouldExit() || stopping_.load (std::memory_order_acquire) || workerPool_ == nullptr)
        {
            client->close();
            break;
        }

        workerPool_->addJob (new ClientConnectionJob (*this, std::move (client)), true);
    }
}

void LocalControlServer::handleClientConnection (juce::StreamingSocket& client,
                                                 const juce::ThreadPoolJob* job)
{
    std::shared_ptr<CallbackGate> gate;
    juce::String expectedToken;
    {
        const juce::ScopedLock infoLock (stateInfoMutex_);
        gate = callbackGate_;
        expectedToken = authToken_;
    }

    // 1. Read HTTP request headers with bounded timeout & size cap
    std::string rawBuf;
    rawBuf.reserve (4096);
    size_t headerEndPos = std::string::npos;
    size_t headerSepLen = 0;

    char chunk[4096];
    const double headerDeadlineMs = juce::Time::getMillisecondCounterHiRes()
                                    + static_cast<double> (kHeaderReadTimeoutMs);

    while (! shouldAbortRequest (job))
    {
        const double remainingMs = headerDeadlineMs - juce::Time::getMillisecondCounterHiRes();
        if (remainingMs <= 0.0)
        {
            writeHttpError (client, 408, "Request Timeout", "Timed out waiting for HTTP request headers.");
            return;
        }

        const int waitMs = std::clamp (static_cast<int> (remainingMs), 1, 50);
        const int ready = client.waitUntilReady (true, waitMs);
        if (ready < 0)
            return;
        if (ready == 0)
            continue;

        const int bytesRead = client.read (chunk, static_cast<int> (sizeof (chunk)), false);
        if (bytesRead <= 0)
            return;

        rawBuf.append (chunk, static_cast<size_t> (bytesRead));

        const size_t crlfPos = rawBuf.find ("\r\n\r\n");
        if (crlfPos != std::string::npos)
        {
            headerEndPos = crlfPos;
            headerSepLen = 4;
            break;
        }

        const size_t lfPos = rawBuf.find ("\n\n");
        if (lfPos != std::string::npos)
        {
            headerEndPos = lfPos;
            headerSepLen = 2;
            break;
        }

        if (rawBuf.size() > kMaxHeaderBytes)
        {
            writeHttpError (client, 431, "Request Header Fields Too Large", "HTTP headers exceed 16 KB limit.");
            return;
        }
    }

    if (shouldAbortRequest (job) || headerEndPos == std::string::npos)
        return;

    const juce::String headerBlock = juce::String::fromUTF8 (rawBuf.data(), static_cast<int> (headerEndPos));
    juce::StringArray headerLines;
    headerLines.addLines (headerBlock);
    if (headerLines.isEmpty())
    {
        writeHttpError (client, 400, "Bad Request", "Empty HTTP request.");
        return;
    }

    juce::StringArray reqLineTokens;
    reqLineTokens.addTokens (headerLines[0].trim(), " ", "");
    if (reqLineTokens.size() < 2)
    {
        writeHttpError (client, 400, "Bad Request", "Malformed HTTP request line.");
        return;
    }

    const juce::String method = reqLineTokens[0].toUpperCase();
    const juce::String rawTarget = reqLineTokens[1];
    const juce::String path = rawTarget.containsChar ('?')
                                  ? rawTarget.upToFirstOccurrenceOf ("?", false, false)
                                  : rawTarget;

    std::map<juce::String, juce::String> headers;
    for (int i = 1; i < headerLines.size(); ++i)
    {
        const juce::String line = headerLines[i].trimEnd();
        if (line.isEmpty())
            continue;

        const int colonIdx = line.indexOfChar (':');
        if (colonIdx <= 0)
        {
            writeHttpError (client, 400, "Bad Request", "Malformed HTTP header line.");
            return;
        }

        const juce::String key = line.substring (0, colonIdx).trim().toLowerCase();
        const juce::String val = line.substring (colonIdx + 1).trim();
        headers[key] = val;
    }

    // 2. Reject ANY request carrying an Origin header BEFORE checking anything else (CSRF / DNS-rebinding defense)
    if (headers.find ("origin") != headers.end())
    {
        writeHttpError (client, 403, "Forbidden", "Cross-origin browser requests are forbidden.");
        return;
    }

    // 3. Require Authorization: Bearer <token> (constant-time check) on ALL endpoints
    {
        const auto authIt = headers.find ("authorization");
        if (authIt == headers.end() || ! authIt->second.startsWithIgnoreCase ("Bearer "))
        {
            writeHttpError (client, 401, "Unauthorized", "Missing Bearer authentication token.");
            return;
        }

        const juce::String candidateToken = authIt->second.substring (7).trim();
        if (! constantTimeTokenEquals (candidateToken, expectedToken))
        {
            writeHttpError (client, 401, "Unauthorized", "Invalid Bearer authentication token.");
            return;
        }
    }

    // 4. Reject chunked Transfer-Encoding and enforce Content-Length <= 256 KB
    if (headers.find ("transfer-encoding") != headers.end())
    {
        writeHttpError (client, 400, "Bad Request", "Chunked Transfer-Encoding is not supported; provide Content-Length.");
        return;
    }

    size_t contentLength = 0;
    if (const auto clIt = headers.find ("content-length"); clIt != headers.end())
    {
        juce::int64 parsedLength = 0;
        if (! parseStrictContentLength (clIt->second, parsedLength) || parsedLength < 0)
        {
            writeHttpError (client, 400, "Bad Request", "Invalid Content-Length header.");
            return;
        }

        if (static_cast<size_t> (parsedLength) > kMaxRequestBodyBytes)
        {
            writeHttpError (client, 413, "Payload Too Large", "Request payload exceeds 256 KB limit.");
            return;
        }

        contentLength = static_cast<size_t> (parsedLength);
    }

    // 5. Read remaining body bytes up to Content-Length with bounded timeout
    const size_t bodyOffset = headerEndPos + headerSepLen;
    if (contentLength > 0)
    {
        const double bodyDeadlineMs = juce::Time::getMillisecondCounterHiRes()
                                      + static_cast<double> (kBodyReadTimeoutMs);

        while (! shouldAbortRequest (job) && (rawBuf.size() - bodyOffset) < contentLength)
        {
            const double remainingMs = bodyDeadlineMs - juce::Time::getMillisecondCounterHiRes();
            if (remainingMs <= 0.0)
            {
                writeHttpError (client, 408, "Request Timeout", "Timed out reading HTTP request body.");
                return;
            }

            const int waitMs = std::clamp (static_cast<int> (remainingMs), 1, 50);
            const int ready = client.waitUntilReady (true, waitMs);
            if (ready < 0)
                return;
            if (ready == 0)
                continue;

            const size_t bytesNeeded = contentLength - (rawBuf.size() - bodyOffset);
            const int toRead = static_cast<int> (std::min<size_t> (bytesNeeded, sizeof (chunk)));
            const int bytesRead = client.read (chunk, toRead, false);
            if (bytesRead <= 0)
            {
                writeHttpError (client, 400, "Bad Request", "Unexpected EOF before Content-Length bytes arrived.");
                return;
            }

            rawBuf.append (chunk, static_cast<size_t> (bytesRead));
        }

        if (shouldAbortRequest (job))
            return;
    }

    const juce::String bodyStr = (contentLength > 0)
                                     ? juce::String::fromUTF8 (rawBuf.data() + bodyOffset,
                                                               static_cast<int> (contentLength))
                                     : juce::String();

    if (method == "POST" && engine_.showLocked())
    {
        writeHttpError (client, 423, "Locked", "Show lock is active.");
        return;
    }

    // 6. Dispatch routes
    if (path == "/v1/status")
    {
        if (method != "GET")
        {
            writeHttpError (client, 405, "Method Not Allowed", "Expected GET for /v1/status.");
            return;
        }
        handleGetStatus (client);
        return;
    }

    if (path == "/v1/state")
    {
        if (method != "GET")
        {
            writeHttpError (client, 405, "Method Not Allowed", "Expected GET for /v1/state.");
            return;
        }
        handleGetState (client);
        return;
    }

    if (path == "/v1/analysis/latest")
    {
        if (method != "GET")
        {
            writeHttpError (client, 405, "Method Not Allowed", "Expected GET for /v1/analysis/latest.");
            return;
        }
        handleGetLatestAnalysis (client);
        return;
    }

    if (path == "/v1/analyze")
    {
        if (method != "POST")
        {
            writeHttpError (client, 405, "Method Not Allowed", "Expected POST for /v1/analyze.");
            return;
        }
        handlePostAnalyze (client, bodyStr, job);
        return;
    }

    if (path == "/v1/patch" || path == "/v1/patch/apply")
    {
        if (method != "POST")
        {
            writeHttpError (client, 405, "Method Not Allowed", "Expected POST for " + path + ".");
            return;
        }
        handlePostPatch (client, bodyStr, gate);
        return;
    }

    if (path == "/v1/ab" || path == "/v1/patch/toggle-ab")
    {
        if (method != "POST")
        {
            writeHttpError (client, 405, "Method Not Allowed", "Expected POST for " + path + ".");
            return;
        }
        handlePostToggleAb (client, gate);
        return;
    }

    if (path == "/v1/undo" || path == "/v1/patch/undo")
    {
        if (method != "POST")
        {
            writeHttpError (client, 405, "Method Not Allowed", "Expected POST for " + path + ".");
            return;
        }
        handlePostUndo (client, gate);
        return;
    }

    if (path == "/v1/scenes")
    {
        if (method != "GET")
        {
            writeHttpError (client, 405, "Method Not Allowed", "Expected GET for /v1/scenes.");
            return;
        }
        handleGetScenes (client);
        return;
    }

    if (path == "/v1/scenes/apply")
    {
        if (method != "POST")
        {
            writeHttpError (client, 405, "Method Not Allowed", "Expected POST for /v1/scenes/apply.");
            return;
        }
        handlePostSceneApply (client, bodyStr, gate, job);
        return;
    }

    if (path == "/v1/scenes/save")
    {
        if (method != "POST")
        {
            writeHttpError (client, 405, "Method Not Allowed", "Expected POST for /v1/scenes/save.");
            return;
        }
        handlePostSceneSave (client, bodyStr, gate, job);
        return;
    }

    if (path == "/v1/prepare-update-quit")
    {
        if (method != "POST")
        {
            writeHttpError (client, 405, "Method Not Allowed", "Expected POST for /v1/prepare-update-quit.");
            return;
        }
        handlePostPrepareUpdateQuit (client, gate);
        return;
    }

    writeHttpError (client, 404, "Not Found", "Unknown endpoint: " + path);
}

void LocalControlServer::handleGetStatus (juce::StreamingSocket& client)
{
    const bool isRecording = engine_.getRecorder().isRecording();

    auto* root = new juce::DynamicObject();
    root->setProperty ("ok", true);
    root->setProperty ("running", true);
    root->setProperty ("pid", getCurrentProcessId());
    root->setProperty ("port", getBoundPort());
    root->setProperty ("version", juce::String (getAppVersion()));
    root->setProperty ("executablePath", getResolvedExecutablePath());
    root->setProperty ("deviceName", engine_.getCurrentPrimaryDeviceName());
    root->setProperty ("sampleRate", sanitizeFiniteDouble (engine_.getCurrentSampleRate(), 48000.0));
    root->setProperty ("bufferSize", engine_.getCurrentBufferSize());
    root->setProperty ("pluginLatencySamples", engine_.getPluginRack().getTotalLatencySamples());
    root->setProperty ("recording", isRecording);
    root->setProperty ("isRecording", isRecording);
    root->setProperty ("droppedSamples", static_cast<juce::int64> (engine_.getRecorder().getDroppedSamples()));
    root->setProperty ("recordingWriteError", engine_.getRecorder().hasWriteError());
    root->setProperty ("recordedSeconds", sanitizeFiniteDouble (engine_.getRecorder().getRecordedSeconds(), 0.0));
    root->setProperty ("capturingVoice", engine_.getVoiceAnalyzer().isCapturing());
    root->setProperty ("activeSceneId", getActiveSceneId());

    const auto meters = engine_.getMeterLevels();
    auto* metersObj = new juce::DynamicObject();
    metersObj->setProperty ("micPeakDb", sanitizeFiniteFloat (meters.micPeakDb, -100.0f));
    metersObj->setProperty ("bgmPeakDb", sanitizeFiniteFloat (meters.bgmPeakDb, -100.0f));
    metersObj->setProperty ("fxPeakDb", sanitizeFiniteFloat (meters.fxPeakDb, -100.0f));
    metersObj->setProperty ("monitorPeakDb", sanitizeFiniteFloat (meters.monitorPeakDb, -100.0f));
    metersObj->setProperty ("streamPeakDb", sanitizeFiniteFloat (meters.streamPeakDb, -100.0f));
    metersObj->setProperty ("compGrDb", sanitizeFiniteFloat (meters.compGrDb, 0.0f));
    metersObj->setProperty ("duckGrDb", sanitizeFiniteFloat (meters.duckGrDb, 0.0f));
    const auto& analysis = engine_.analysis();
    metersObj->setProperty ("shortTermLufs", sanitizeFiniteFloat (analysis.shortTerm(), -100.0f));
    metersObj->setProperty ("integratedLufs", sanitizeFiniteFloat (analysis.integrated(), -100.0f));
    metersObj->setProperty ("truePeakDbtp", sanitizeFiniteFloat (analysis.truePeak(), -100.0f));
    root->setProperty ("meters", juce::var (metersObj));

    const bool hasHistory = tuningSession_.hasHistory();
    const bool showingBefore = tuningSession_.isShowingBefore();
    const juce::String lastSummary = tuningSession_.getLastSummary();

    auto* tuningObj = new juce::DynamicObject();
    tuningObj->setProperty ("hasHistory", hasHistory);
    tuningObj->setProperty ("showingBefore", showingBefore);
    tuningObj->setProperty ("lastSummary", lastSummary);
    root->setProperty ("tuningSession", juce::var (tuningObj));

    writeHttpResponse (client, 200, "OK", juce::var (root));
}

void LocalControlServer::handleGetState (juce::StreamingSocket& client)
{
    EngineStateSnapshot snapshot {};
    {
        const juce::ScopedLock lock (controlMutex_);
        snapshot = VocalPatchProtocol::captureFromEngine (engine_);
    }
    writeHttpResponse (client, 200, "OK", VocalPatchProtocol::snapshotToVar (snapshot));
}

void LocalControlServer::handleGetLatestAnalysis (juce::StreamingSocket& client)
{
    // A cache lookup must never finalize another caller's pending capture.
    const auto latest = engine_.getVoiceAnalyzer().getLatestReport();
    writeHttpResponse (client, 200, "OK", VoiceAnalyzer::reportToVar (latest));
}

void LocalControlServer::handlePostAnalyze (juce::StreamingSocket& client,
                                            const juce::String& body,
                                            const juce::ThreadPoolJob* job)
{
    double seconds = 5.0;
    const juce::String trimmedBody = body.trim();
    if (trimmedBody.isNotEmpty())
    {
        juce::var parsed;
        const juce::Result res = juce::JSON::parse (trimmedBody, parsed);
        const auto* obj = parsed.getDynamicObject();
        if (res.failed() || obj == nullptr)
        {
            writeHttpError (client, 400, "Bad Request", "Expected JSON object body for /v1/analyze.");
            return;
        }

        if (obj->hasProperty ("seconds"))
        {
            const auto& secProp = obj->getProperty ("seconds");
            if (! secProp.isDouble() && ! secProp.isInt() && ! secProp.isInt64())
            {
                writeHttpError (client, 400, "Bad Request", "Field 'seconds' must be a numeric value.");
                return;
            }

            const double rawSeconds = static_cast<double> (secProp);
            if (! std::isfinite (rawSeconds))
            {
                writeHttpError (client, 400, "Bad Request", "Field 'seconds' must be finite.");
                return;
            }
            seconds = rawSeconds;
        }
    }

    seconds = std::clamp (seconds, 0.2, 15.0);

    bool expectedInFlight = false;
    if (! analyzeInFlight_.compare_exchange_strong (expectedInFlight, true, std::memory_order_acq_rel))
    {
        writeHttpError (client, 409, "Conflict", "A live voice analysis capture is already in progress.");
        return;
    }

    struct AnalyzeInFlightGuard
    {
        std::atomic<bool>& flag;
        ~AnalyzeInFlightGuard() { flag.store (false, std::memory_order_release); }
    } flightGuard { analyzeInFlight_ };

    auto& analyzer = engine_.getVoiceAnalyzer();
    constexpr auto owner = VoiceAnalyzer::Owner::remote;
    if (! analyzer.startCapture (seconds, owner))
    {
        writeHttpError (client, 409, "Conflict", "A voice capture is active or awaiting finalization.");
        return;
    }

    const double timeoutMs = (seconds + 3.0) * 1000.0;
    const double startMs = juce::Time::getMillisecondCounterHiRes();

    while (! shouldAbortRequest (job))
    {
        VoiceAnalysisReport report;
        if (analyzer.pollAndFinalizeIfComplete (report, owner))
        {
            writeHttpResponse (client, 200, "OK", VoiceAnalyzer::reportToVar (report));
            return;
        }

        if (! analyzer.ownsCapture (owner))
        {
            writeHttpError (client, 409, "Conflict", "Voice capture was cancelled before completion.");
            return;
        }

        if ((juce::Time::getMillisecondCounterHiRes() - startMs) >= timeoutMs)
        {
            analyzer.cancelCapture (owner);
            writeHttpError (client,
                            504,
                            "Gateway Timeout",
                            "Timed out waiting for live audio blocks during voice capture. Ensure an audio device is active.");
            return;
        }

        if (stopEvent_.wait (25))
            break;
    }

    analyzer.cancelCapture (owner);
    writeHttpError (client, 503, "Service Unavailable", "VoxRack server is shutting down.");
}

void LocalControlServer::handlePostPatch (juce::StreamingSocket& client,
                                          const juce::String& body,
                                          const std::shared_ptr<CallbackGate>& gate)
{
    juce::String rawPatchText = body;

    // Unwrap {"patchText": "..."} envelope sent by LocalControlClient while also accepting raw JSON/Markdown patches
    {
        juce::var parsedEnvelope;
        if (juce::JSON::parse (body, parsedEnvelope).wasOk())
        {
            if (const auto* obj = parsedEnvelope.getDynamicObject())
            {
                if (obj->hasProperty ("patchText"))
                {
                    if (! obj->getProperty ("patchText").isString())
                    {
                        writeHttpError (client, 400, "Bad Request", "Field 'patchText' must be a JSON/Markdown string.");
                        return;
                    }
                    rawPatchText = obj->getProperty ("patchText").toString();
                }
            }
        }
    }

    PatchApplyOutcome outcome;
    bool applied = false;
    bool hasHistory = false;
    bool showingBefore = false;
    {
        const juce::ScopedLock lock (controlMutex_);
        applied = tuningSession_.applyTextPatch (engine_, rawPatchText, outcome) && outcome.ok;
        if (applied)
        {
            hasHistory = tuningSession_.hasHistory();
            showingBefore = tuningSession_.isShowingBefore();
        }
    }

    if (! applied)
    {
        writeHttpError (client,
                        400,
                        "Bad Request",
                        outcome.error.isNotEmpty() ? outcome.error : "Failed to apply tuning patch.");
        return;
    }

    notifyExternalStateMutated (gate);

    auto* resp = new juce::DynamicObject();
    resp->setProperty ("ok", true);
    resp->setProperty ("summary", outcome.summary);

    juce::Array<juce::var> clampedArr;
    for (const auto& field : outcome.clampedFields)
        clampedArr.add (field);
    resp->setProperty ("clampedFields", juce::var (clampedArr));
    resp->setProperty ("hasHistory", hasHistory);
    resp->setProperty ("showingBefore", showingBefore);
    resp->setProperty ("state", VocalPatchProtocol::snapshotToVar (outcome.appliedState));

    writeHttpResponse (client, 200, "OK", juce::var (resp));
}

void LocalControlServer::handlePostToggleAb (juce::StreamingSocket& client,
                                             const std::shared_ptr<CallbackGate>& gate)
{
    bool toggled = false;
    bool hasHistory = false;
    bool showingBefore = false;
    juce::String lastSummary;
    EngineStateSnapshot currentState {};
    {
        const juce::ScopedLock lock (controlMutex_);
        toggled = tuningSession_.toggleAb (engine_);
        if (toggled)
        {
            hasHistory = tuningSession_.hasHistory();
            showingBefore = tuningSession_.isShowingBefore();
            lastSummary = tuningSession_.getLastSummary();
            currentState = VocalPatchProtocol::captureFromEngine (engine_);
        }
    }

    if (! toggled)
    {
        writeHttpError (client, 409, "Conflict", "No AI tuning history available for A/B comparison.");
        return;
    }

    notifyExternalStateMutated (gate);

    auto* resp = new juce::DynamicObject();
    resp->setProperty ("ok", true);
    resp->setProperty ("hasHistory", hasHistory);
    resp->setProperty ("showingBefore", showingBefore);
    resp->setProperty ("mode", juce::String (showingBefore ? "before" : "after"));
    resp->setProperty ("lastSummary", lastSummary);
    resp->setProperty ("state", VocalPatchProtocol::snapshotToVar (currentState));

    writeHttpResponse (client, 200, "OK", juce::var (resp));
}

void LocalControlServer::handlePostUndo (juce::StreamingSocket& client,
                                         const std::shared_ptr<CallbackGate>& gate)
{
    bool undone = false;
    bool hasHistory = false;
    bool showingBefore = false;
    EngineStateSnapshot currentState {};
    {
        const juce::ScopedLock lock (controlMutex_);
        undone = tuningSession_.undoToBefore (engine_);
        if (undone)
        {
            hasHistory = tuningSession_.hasHistory();
            showingBefore = tuningSession_.isShowingBefore();
            currentState = VocalPatchProtocol::captureFromEngine (engine_);
        }
    }

    if (! undone)
    {
        writeHttpError (client, 409, "Conflict", "No AI tuning history available to undo.");
        return;
    }

    notifyExternalStateMutated (gate);

    auto* resp = new juce::DynamicObject();
    resp->setProperty ("ok", true);
    resp->setProperty ("hasHistory", hasHistory);
    resp->setProperty ("showingBefore", showingBefore);
    resp->setProperty ("state", VocalPatchProtocol::snapshotToVar (currentState));

    writeHttpResponse (client, 200, "OK", juce::var (resp));
}

void LocalControlServer::handleGetScenes (juce::StreamingSocket& client)
{
    const auto factoryPresets = SceneManager::createFactoryPresets();
    std::vector<ScenePreset> userPresetsCopy;
    juce::String currentActiveId;

    {
        const juce::ScopedLock lock (controlMutex_);
        userPresetsCopy = sceneManager_.getUserPresets();
        currentActiveId = activeSceneId_;
    }

    juce::Array<juce::var> scenesArr;
    auto appendPresetSummary = [&scenesArr, &currentActiveId] (const ScenePreset& p)
    {
        auto* sObj = new juce::DynamicObject();
        sObj->setProperty ("id", p.id);
        sObj->setProperty ("name", p.name);
        sObj->setProperty ("isFactory", p.isFactory);
        sObj->setProperty ("category", p.category);
        sObj->setProperty ("favorite", p.favorite);
        sObj->setProperty ("recall", p.recall);
        sObj->setProperty ("active", p.id == currentActiveId);
        scenesArr.add (juce::var (sObj));
    };

    for (const auto& p : factoryPresets)
        appendPresetSummary (p);
    for (const auto& p : userPresetsCopy)
        appendPresetSummary (p);

    auto* resp = new juce::DynamicObject();
    resp->setProperty ("ok", true);
    resp->setProperty ("activeSceneId", currentActiveId);
    resp->setProperty ("scenes", juce::var (scenesArr));

    writeHttpResponse (client, 200, "OK", juce::var (resp));
}

void LocalControlServer::handlePostSceneApply (juce::StreamingSocket& client,
                                               const juce::String& body,
                                               const std::shared_ptr<CallbackGate>& gate,
                                               const juce::ThreadPoolJob* job)
{
    juce::var parsed;
    const juce::Result parseRes = juce::JSON::parse (body, parsed);
    const auto* obj = parsed.getDynamicObject();
    if (parseRes.failed() || obj == nullptr)
    {
        writeHttpError (client, 400, "Bad Request", "Expected JSON object body for /v1/scenes/apply.");
        return;
    }

    juce::String target = obj->getProperty ("idOrName").toString().trim();
    if (target.isEmpty())
        target = obj->getProperty ("id").toString().trim();
    if (target.isEmpty())
        target = obj->getProperty ("name").toString().trim();

    if (target.isEmpty())
    {
        writeHttpError (client, 400, "Bad Request", "Missing 'idOrName' for scene selection.");
        return;
    }

    ScenePreset matchedPreset {};
    bool found = false;
    bool applied = false;
    juce::String applyError;
    EngineStateSnapshot appliedState {};

    const bool completed = executeSceneOp (job, [&]()
    {
        const auto factoryPresets = SceneManager::createFactoryPresets();
        const juce::ScopedLock lock (controlMutex_);
        const auto& userPresets = sceneManager_.getUserPresets();

        // 1. Exact ID match
        for (const auto& p : factoryPresets)
        {
            if (p.id == target)
            {
                matchedPreset = p;
                found = true;
                break;
            }
        }
        if (! found)
        {
            for (const auto& p : userPresets)
            {
                if (p.id == target)
                {
                    matchedPreset = p;
                    found = true;
                    break;
                }
            }
        }

        // 2. Exact name match (user presets checked first so custom user names take priority)
        if (! found)
        {
            for (const auto& p : userPresets)
            {
                if (p.name == target)
                {
                    matchedPreset = p;
                    found = true;
                    break;
                }
            }
        }
        if (! found)
        {
            for (const auto& p : factoryPresets)
            {
                if (p.name == target)
                {
                    matchedPreset = p;
                    found = true;
                    break;
                }
            }
        }

        // 3. Case-insensitive name/ID fallback
        if (! found)
        {
            for (const auto& p : userPresets)
            {
                if (p.name.equalsIgnoreCase (target) || p.id.equalsIgnoreCase (target))
                {
                    matchedPreset = p;
                    found = true;
                    break;
                }
            }
        }
        if (! found)
        {
            for (const auto& p : factoryPresets)
            {
                if (p.name.equalsIgnoreCase (target) || p.id.equalsIgnoreCase (target))
                {
                    matchedPreset = p;
                    found = true;
                    break;
                }
            }
        }

        if (! found)
            return;

        applied = sceneManager_.applySceneToEngine (matchedPreset, engine_, pluginManager_, applyError);
        if (applied)
        {
            activeSceneId_ = matchedPreset.id;
            appliedState = VocalPatchProtocol::captureFromEngine (engine_);
        }
    });

    // controlMutex_ is released before any HTTP socket writes
    if (! completed)
    {
        writeHttpError (client, 503, "Service Unavailable", "VoxRack server is shutting down.");
        return;
    }

    if (! found)
    {
        writeHttpError (client, 404, "Not Found", "Scene not found: " + target);
        return;
    }

    if (! applied)
    {
        writeHttpError (client, 409, "Conflict", applyError);
        return;
    }

    notifyExternalStateMutated (gate);

    auto* resp = new juce::DynamicObject();
    resp->setProperty ("ok", true);
    resp->setProperty ("id", matchedPreset.id);
    resp->setProperty ("name", matchedPreset.name);
    resp->setProperty ("isFactory", matchedPreset.isFactory);
    resp->setProperty ("activeSceneId", matchedPreset.id);
    resp->setProperty ("state", VocalPatchProtocol::snapshotToVar (appliedState));

    writeHttpResponse (client, 200, "OK", juce::var (resp));
}

void LocalControlServer::handlePostSceneSave (juce::StreamingSocket& client,
                                              const juce::String& body,
                                              const std::shared_ptr<CallbackGate>& gate,
                                              const juce::ThreadPoolJob* job)
{
    juce::var parsed;
    const juce::Result parseRes = juce::JSON::parse (body, parsed);
    const auto* obj = parsed.getDynamicObject();
    if (parseRes.failed() || obj == nullptr)
    {
        writeHttpError (client, 400, "Bad Request", "Expected JSON object body for /v1/scenes/save.");
        return;
    }

    const juce::String name = obj->getProperty ("name").toString().trim();
    if (name.isEmpty())
    {
        writeHttpError (client, 400, "Bad Request", "Scene 'name' must not be empty.");
        return;
    }

    juce::File currentStorageDir;
    {
        const juce::ScopedLock infoLock (stateInfoMutex_);
        currentStorageDir = storageDir_;
    }

    ScenePreset savedPreset {};
    auto saved = juce::Result::fail ("No scene storage directory.");
    const bool completed = executeSceneOp (job, [&]()
    {
        const juce::ScopedLock lock (controlMutex_);

        auto preset = SceneManager::capture (engine_);
        preset.id.clear();
        preset.name = name;

        for (const auto& existing : sceneManager_.getUserPresets())
        {
            if (existing.name == name)
            {
                preset.id = existing.id;
                preset.favorite = existing.favorite;
                preset.category = existing.category;
                preset.recall = existing.recall;
                break;
            }
        }

        if (preset.id.isEmpty())
            preset.id = "user_" + juce::Uuid().toString();

        if (currentStorageDir != juce::File())
            saved = sceneManager_.storePreset (currentStorageDir.getChildFile ("scenes.json"), preset);
        if (saved.failed())
            return;

        activeSceneId_ = preset.id;
        savedPreset = std::move (preset);
    });

    // controlMutex_ is released before any HTTP socket writes
    if (! completed)
    {
        writeHttpError (client, 503, "Service Unavailable", "VoxRack server is shutting down.");
        return;
    }

    if (saved.failed())
    {
        writeHttpError (client, 500, "Internal Server Error", saved.getErrorMessage());
        return;
    }
    notifyExternalStateMutated (gate);

    auto* resp = new juce::DynamicObject();
    resp->setProperty ("ok", true);
    resp->setProperty ("id", savedPreset.id);
    resp->setProperty ("name", savedPreset.name);
    resp->setProperty ("isFactory", false);
    resp->setProperty ("activeSceneId", savedPreset.id);

    writeHttpResponse (client, 200, "OK", juce::var (resp));
}

void LocalControlServer::handlePostPrepareUpdateQuit (juce::StreamingSocket& client,
                                                      const std::shared_ptr<CallbackGate>& gate)
{
    if (engine_.getRecorder().isRecording())
    {
        auto* root = new juce::DynamicObject();
        root->setProperty ("ok", false);
        root->setProperty ("isRecording", true);
        root->setProperty ("error", "Cannot quit VoxRack while recording is active. Please stop recording first.");
        writeHttpResponse (client, 409, "Conflict", juce::var (root));
        return;
    }

    auto* root = new juce::DynamicObject();
    root->setProperty ("ok", true);
    root->setProperty ("pid", getCurrentProcessId());
    root->setProperty ("executablePath", getResolvedExecutablePath());
    writeHttpResponse (client, 200, "OK", juce::var (root));
    client.close();

    dispatchPrepareQuitForUpdate (gate);
}

} // namespace voxrack
