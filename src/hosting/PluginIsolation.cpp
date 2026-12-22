#include "hosting/PluginProtocol.h"
#include "hosting/RackSchedule.h"

#include <chrono>
#include <condition_variable>
#include <thread>
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#else
 #include <fcntl.h>
 #include <spawn.h>
 #include <sys/mman.h>
 #include <sys/stat.h>
 #include <sys/wait.h>
 #include <unistd.h>
 #if JUCE_MAC
  #include <crt_externs.h>
 #endif
#endif

namespace voxrack::bridge {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

Mapping::Mapping (const juce::String& token, bool create)
{
    if (token.length() != 24 || ! token.containsOnly ("0123456789abcdef")) return;
   #if JUCE_WINDOWS
    name = "Local\\VoxRack-" + token;
    handle = create ? CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof (Shared), name.toWideCharPointer())
                    : OpenFileMappingW (FILE_MAP_ALL_ACCESS, FALSE, name.toWideCharPointer());
    if (! handle || (create && GetLastError() == ERROR_ALREADY_EXISTS)) return;
    data = static_cast<Shared*> (MapViewOfFile (handle, FILE_MAP_ALL_ACCESS, 0, 0, sizeof (Shared)));
   #else
    name = "/vr-" + token;
    const auto fd = shm_open (name.toRawUTF8(), create ? O_RDWR | O_CREAT | O_EXCL : O_RDWR, 0600);
    if (fd < 0) return;
    owner = create;
    // Darwin reports the page-rounded mapping size.
    struct stat info {};
    if (create ? ftruncate (fd, sizeof (Shared)) == 0
               : (fstat (fd, &info) == 0 && info.st_size >= static_cast<off_t> (sizeof (Shared))))
    {
        void* p = mmap (nullptr, sizeof (Shared), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (p != MAP_FAILED) data = static_cast<Shared*> (p);
    }
    close (fd);
   #endif
    if (create && data) new (data) Shared();
}

Mapping::~Mapping()
{
   #if JUCE_WINDOWS
    if (data) UnmapViewOfFile (data);
    if (handle) CloseHandle (handle);
   #else
    if (owner) shm_unlink (name.toRawUTF8());
    if (data) munmap (data, sizeof (Shared));
   #endif
}

// This object is owned only by the supervisor, never by the render callback.
class Child
{
public:
    const juce::String token = juce::Uuid().toString().substring (0, 24);
    Mapping map { token, true };
    Shared* const mem = map.data;
    std::atomic<int> pid {};
    WakeEndpoint wake;
   #if JUCE_MAC
    MacWakePair sockets;
   #endif

    bool start (const juce::XmlElement& config)
    {
        if (! mem || ! mem->write (config)) return false;
        auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
       #if JUCE_WINDOWS
        exe = exe.getSiblingFile ("voxrack-cli.exe");
        std::wstring command ((exe.getFullPathName().quoted() + " --plugin-worker " + token).toWideCharPointer());
        job = CreateJobObjectW (nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits {};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (! job || ! SetInformationJobObject (job, JobObjectExtendedLimitInformation, &limits, sizeof (limits))) return false;
        STARTUPINFOW startup {};
        startup.cb = sizeof (startup);
        PROCESS_INFORMATION info {};
        if (! CreateProcessW (exe.getFullPathName().toWideCharPointer(), command.data(), nullptr, nullptr, FALSE,
                              CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &startup, &info)) return false;
        process = info.hProcess;
        const bool ok = AssignProcessToJobObject (job, process) && ResumeThread (info.hThread) != DWORD (-1);
        CloseHandle (info.hThread);
        if (! ok) { TerminateProcess (process, 1); return false; }
        pid = static_cast<int> (info.dwProcessId);
       #else
        exe = exe.isDirectory() ? exe.getChildFile ("Contents/MacOS/voxrack-cli") : exe.getSiblingFile ("voxrack-cli");
        auto path = exe.getFullPathName().toStdString();
        auto key = token.toStdString();
        char mode[] = "--plugin-worker";
        char* args[] = { path.data(), mode, key.data(), nullptr };
        pid_t id {};
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init (&actions);
        for (int fd = 0; fd < 3; ++fd)
            posix_spawn_file_actions_addopen (&actions, fd, "/dev/null", O_RDWR, 0);
        posix_spawnattr_t attrs;
        posix_spawnattr_init (&attrs);
       #if JUCE_MAC
        if (! sockets.addTo (actions))
        {
            posix_spawnattr_destroy (&attrs);
            posix_spawn_file_actions_destroy (&actions);
            return false;
        }
        posix_spawnattr_setflags (&attrs, POSIX_SPAWN_CLOEXEC_DEFAULT);
        auto env = *_NSGetEnviron();
       #else
        auto env = environ;
       #endif
        const auto result = posix_spawn (&id, args[0], &actions, &attrs, args, env);
        posix_spawnattr_destroy (&attrs);
        posix_spawn_file_actions_destroy (&actions);
       #if JUCE_MAC
        sockets.closeReader();
       #endif
        if (result != 0) return false;
        pid = id;
       #endif
        return true;
    }

    bool running()
    {
        if (! pid.load()) return false;
       #if JUCE_WINDOWS
        if (WaitForSingleObject (process, 0) == WAIT_TIMEOUT) return true;
       #else
        const auto result = waitpid (pid.load(), nullptr, WNOHANG);
        if (result == 0 || (result < 0 && errno == EINTR)) return true;
       #endif
        pid = 0;
        return false;
    }

    void stop()
    {
        if (! running()) return;
        mem->requestQuit (wake);
        for (int i = 0; i < 15 && running(); ++i) std::this_thread::sleep_for (2ms);
        if (! running()) return;
       #if JUCE_WINDOWS
        TerminateProcess (process, 1);
        WaitForSingleObject (process, 100);
       #else
        kill (pid.load(), SIGKILL);
        for (int i = 0; i < 50 && running(); ++i) std::this_thread::sleep_for (2ms);
        if (running())
        {
            // Even an uninterruptible OS wait must not hold up rack teardown.
            std::thread ([id = pid.load()]
            {
                while (waitpid (id, nullptr, 0) < 0 && errno == EINTR) {}
            }).detach();
        }
       #endif
        pid = 0;
    }

    ~Child()
    {
        stop();
       #if JUCE_WINDOWS
        if (process) CloseHandle (process);
        if (job) CloseHandle (job);
       #endif
    }
private:
   #if JUCE_WINDOWS
    HANDLE process = nullptr, job = nullptr;
   #endif
};

class Scanner final : public juce::KnownPluginList::CustomScanner
{
public:
    explicit Scanner (std::function<bool()> stop) : cancelled (std::move (stop)) {}

    bool findPluginTypesFor (juce::AudioPluginFormat& format, juce::OwnedArray<juce::PluginDescription>& found,
                             const juce::String& path) override
    {
        juce::XmlElement request ("SCAN");
        request.setAttribute ("format", format.getName());
        request.setAttribute ("path", path);
        Child child;
        if (! child.start (request))
        {
            juce::Logger::writeToLog ("VoxRack: unable to start isolated plug-in scanner");
            return true;
        }
        const auto deadline = Clock::now() + 15s;
        while (child.mem->state == loading)
        {
            if (cancelled() || shouldExit()) return true;
            if (! child.running() || Clock::now() > deadline)
            {
                // A fast scanner may exit between the state check and waitpid.
                if (child.mem->state == ready) break;
                return ! child.mem->attached.load(); // An incompatible helper is not a plug-in crash.
            }
            std::this_thread::sleep_for (5ms);
        }
        if (child.mem->state != ready) return false;
        auto result = child.mem->read();
        if (! result || ! result->hasTagName ("TYPES")) return false;
        for (auto* type : result->getChildIterator())
        {
            auto d = std::make_unique<juce::PluginDescription>();
            if (d->loadFromXml (*type) && d->pluginFormatName == format.getName()) found.add (d.release());
        }
        return true;
    }
private:
    std::function<bool()> cancelled;
};
} // namespace voxrack::bridge

namespace voxrack {
using namespace bridge;

std::unique_ptr<juce::KnownPluginList::CustomScanner> makeProcessScanner (std::function<bool()> cancelled)
{
    return std::make_unique<Scanner> (std::move (cancelled));
}

struct IsolatedRack::Impl
{
    Child child;
    RackPlan plan;
    int frames;
    std::atomic<int> pipeline;
    std::mutex mutex;
    // Only control callers wait here. Publish the terminal state or reply
    // under the same mutex so a notification cannot race the wait entry.
    std::condition_variable resultChanged;
    std::atomic<Status> status { Status::loading };
    std::atomic<bool> stop {}, fault {}, snapshotError {}, watchingEditor {};
    std::atomic<int> pluginDelay { -1 }, requested {}, received {};
    std::atomic<uint64_t> submitted {}, queuedMisses {}, processingMisses {}, gapMisses {};
    std::atomic<uint64_t> scheduledWakes {};
    std::atomic<unsigned> powerEpoch {};
    std::atomic<int> overflowLimit { -1 };
    // Timestamps and lengths are host-owned. Never trust the worker with a
    // buffer offset, length, or an address inside the host.
    struct Range { int64_t start = 0; int length = 0; };
    Range ranges[depth] {};
    static constexpr int capacity = maxDelay + 1;
    float history[2][capacity] {}, wet[2][capacity] {};
    int64_t wetStamp[capacity] {}; // source frame + 1, zero means empty
    int64_t nextWetFrame = 0, validFrom = 0;
    uint64_t retired = 0;
    int head = 0, tail = 0;
    int64_t time = 0;
    // Control thread only. A snapshot, power change or teardown should not
    // have to wait for the next watchdog poll.
    juce::WaitableEvent controlChanged;
    std::thread supervisor;

    Impl (RackPlan slots, double rate, int n, int blocks)
        : plan (std::move (slots)), frames (n), pipeline (n * blocks)
    {
        if (! child.mem || frames <= 0 || frames > maxFrames || blocks < 0 || blocks > 2)
        {
            fail();
            return;
        }
        juce::XmlElement config ("RACK");
       #if JUCE_MAC
        if (! WakeEndpoint::supportsAddressWait())
        {
            if (! child.sockets.openPair()) { fail(); return; }
            child.wake = child.sockets.writer();
            config.setAttribute ("socketWake", true);
        }
       #endif
        config.setAttribute ("rate", rate);
        config.setAttribute ("frames", frames);
        config.setAttribute ("pipeline", pipeline.load());
        config.setAttribute ("slots", static_cast<int> (plan.size()));
        for (size_t i = 0; i < plan.size(); ++i)
        {
            const auto& s = plan[i];
            if (s.snapshot.identifierString.isEmpty()) continue;
            auto* slot = config.createNewChildElement ("SLOT");
            slot->setAttribute ("index", static_cast<int> (i));
            slot->setAttribute ("state", s.snapshot.stateBase64);
            slot->addChildElement (s.description.createXml().release());
            if (s.snapshot.bypassed) child.mem->bypassMask.fetch_or (1 << i);
        }
        supervisor = std::thread ([this, initial = std::move (config)]
        {
            try { supervise (initial); }
            catch (...) { fail(); }
            child.stop();
        });
    }

    ~Impl()
    {
        stop = true;
        controlChanged.signal();
        if (supervisor.joinable()) supervisor.join();
    }

    void fail()
    {
        {
            const std::lock_guard<std::mutex> lock (mutex);
            fault = true;
            status = Status::failed;
        }
        resultChanged.notify_all();
    }

    void supervise (const juce::XmlElement& config)
    {
        if (! child.start (config)) return fail();
        auto& m = *child.mem;
        auto beatTime = Clock::now(), renderTime = beatTime, saved = beatTime;
        int beat = 0, pendingRequest = 0;
        uint64_t completed = 0;
        unsigned epoch = 0;
        while (! stop)
        {
            const auto now = Clock::now();
            if (! child.running() || m.state == error || overflowLimit >= 0) return fail();
            // If no follower arrives after a failed nonblocking send, the
            // watchdog can retry without polling on the audio thread.
            if (child.wake.fd >= 0 && m.waitSlot == Shared::socketCancelled)
                m.cancelWait (Shared::socketCancelled, child.wake);
            // A sleep/wake pair can happen between two polls. Even then a
            // healthy worker needs a fresh deadline to publish its heartbeat.
            const auto power = powerEpoch.load();
            if (power != epoch)
            {
                epoch = power;
                beatTime = renderTime = now;
            }
            if ((power & 1u) != 0)
            {
                controlChanged.wait (10);
                continue;
            }
            if (m.state == ready)
            {
                const int latency = m.delay.load();
                if (latency < 0 || latency > maxDelay - pipeline) return fail();
                pluginDelay = latency;
                if (status == Status::loading)
                {
                    beatTime = renderTime = now;
                    {
                        const std::lock_guard<std::mutex> lock (mutex);
                        status = Status::ready;
                    }
                    resultChanged.notify_all();
                }
                if (beat != m.heartbeat) { beat = m.heartbeat; beatTime = now; }
                if (completed != m.completed || submitted == completed)
                {
                    completed = m.completed;
                    renderTime = now;
                }
                if (now - beatTime > 2s || now - renderTime > 750ms) return fail();

                if (pendingRequest && m.reply == pendingRequest)
                {
                    const auto xml = m.read();
                    {
                        const std::lock_guard<std::mutex> lock (mutex);
                        if (m.snapshotError || ! xml || ! xml->hasTagName ("STATE")
                            || xml->getNumChildElements() != static_cast<int> (plan.size()))
                            snapshotError = true;
                        else
                            for (size_t i = 0; i < plan.size(); ++i)
                                plan[i].snapshot.stateBase64 = xml->getChildElement (static_cast<int> (i))->getStringAttribute ("data");
                        received = pendingRequest;
                    }
                    resultChanged.notify_all();
                    pendingRequest = 0;
                    saved = now;
                }
                if (! pendingRequest)
                {
                    if (watchingEditor && now - saved > 2s && received == requested) ++requested;
                    if (requested != received)
                    {
                        pendingRequest = requested;
                        m.request = pendingRequest;
                    }
                }
            }
            else if (now - beatTime > 8s) return fail();
            controlChanged.wait (5);
        }
    }

    bool submit (const juce::AudioBuffer<float>& buffer, int64_t releaseTick = 0, uint64_t epoch = 0) noexcept
    {
        if (status != Status::ready || buffer.getNumSamples() > frames) return false;
        auto& p = child.mem->packets[head];
        if (p.phase != idle) return false;
        const int n = buffer.getNumSamples();
        p.count = n;
        p.releaseTick = releaseTick;
        p.staggerEpoch = epoch;
        ranges[head] = { time, n };
        for (int c = 0; c < 2; ++c)
            std::copy_n (buffer.getReadPointer (std::min (c, buffer.getNumChannels() - 1)), n, p.audio[c]);
       #if JUCE_MAC
        p.postedTick = n == 128 ? juce::Time::getHighResolutionTicks() : 0;
       #endif
        if (child.mem->publish (head, child.wake) == Packet::Wake::scheduled) ++scheduledWakes;
        ++submitted;
        head = (head + 1) % depth;
        return true;
    }

    // Return completed packets to the producer immediately. Playback may be
    // many short callbacks in the future, independently of the IPC queue depth.
    int collect (int64_t firstDue, int effect, uint64_t sent) noexcept
    {
        for (int i = 0; i < depth && retired < sent; ++i)
        {
            auto& packet = child.mem->packets[tail];
            const int phase = packet.phase.load();
            if (phase != done) return phase;
            const auto range = ranges[tail];
            const bool rendered = packet.count == range.length;
            // Detect gaps at collection, when we know which queued inputs
            // actually reached the plug-in. Never replay pre-gap delay history.
            if (rendered)
            {
                if (range.start != nextWetFrame) validFrom = range.start + effect;
                nextWetFrame = range.start + range.length;
            }
            if (rendered && nextWetFrame > firstDue)
            {
                const int skip = static_cast<int> (std::clamp<int64_t> (validFrom - range.start, 0, range.length));
                for (int j = skip; j < range.length; ++j)
                {
                    const auto t = range.start + j;
                    const auto k = t % capacity;
                    wet[0][k] = packet.audio[0][j];
                    wet[1][k] = packet.audio[1][j];
                    wetStamp[k] = t + 1;
                }
            }
            packet.phase = idle;
            tail = (tail + 1) % depth;
            ++retired;
        }
        return idle;
    }

    void render (juce::AudioBuffer<float>& buffer, int budget, RackSchedule* schedule, const PluginRack& owner) noexcept
    {
        const int n = buffer.getNumSamples();
        // Read the generation first. If the control thread shortens the
        // pipeline during submission, the old release can no longer wait.
        const auto epoch = schedule && child.mem ? child.mem->staggerEpoch.load() : 0;
        const int transport = pipeline.load();
        const int effect = pluginDelay.load();
        if (! n || ! buffer.getNumChannels() || effect < 0) return;
        const int limit = std::clamp (budget, 0, maxDelay);
        if (transport + effect > limit) overflowLimit = limit;
        const int overflow = overflowLimit.load();
        const int latency = overflow >= 0 ? overflow : transport + effect;
        const bool active = overflow < 0 && status == Status::ready;
        if (transport != 2 * frames || n != frames) schedule = nullptr;
        int blocked = idle;
        if (active)
        {
            const auto sent = submitted.load();
            blocked = collect (time - transport, effect, sent);
            // This callback commits aligned dry for any missing samples. Do
            // not spend another render cycle on packets that expired in full.
            // Only host-owned ranges drive this bounded scan (at most depth).
            auto expired = retired;
            while (expired < sent)
            {
                const auto& range = ranges[expired % depth];
                if (range.start + range.length > time + n - transport) break;
                ++expired;
            }
            if (expired > retired) child.mem->discardThrough = expired;
            // Only use spare time in the live two-block pipeline. A late
            // worker or a variable-size callback must catch up immediately.
            const auto outstanding = sent - retired;
            const auto release = schedule ? schedule->next (outstanding, blocked == pending) : 0;
            const bool posted = submit (buffer, release, epoch);
            // At wrap, the worker can finish the oldest packet between the
            // first collect and submit. Reclaim it even if playback isn't due.
            // Never advance the schedule twice or collect the new input.
            const bool full = ! posted && outstanding == depth;
            if (full || (retired < sent && ranges[tail].start < time + n - transport))
            {
                blocked = collect (time - transport, effect, sent);
                if (full && sent - retired < depth) submit (buffer, release, epoch);
            }
        }
        int64_t firstMissing = -1;
        const int channels = std::min (2, buffer.getNumChannels());
        auto* const* out = buffer.getArrayOfWritePointers();
        for (int j = 0; j < n; ++j)
        {
            const auto t = time + j;
            const auto position = t - transport;
            const auto k = (position + capacity) % capacity;
            const bool readyNow = active && position >= 0 && wetStamp[k] == position + 1;
            if (! readyNow && position >= 0 && firstMissing < 0) firstMissing = position;
            for (int c = 0; c < channels; ++c)
            {
                history[c][t % capacity] = out[c][j];
                const float dry = t >= latency ? history[c][(t - latency) % capacity] : 0.0f;
                out[c][j] = readyNow && std::isfinite (wet[c][k]) ? wet[c][k] : dry;
            }
        }
        time += n;
        if (active && firstMissing >= 0)
        {
            // Classify the first missing sample once. In particular a dry
            // prefix following skipped work is not a new scheduling stall.
            const auto range = ranges[tail];
            if (blocked == idle || firstMissing < range.start) ++gapMisses;
            else
            {
                if (blocked == processing && firstMissing < range.start + range.length) ++processingMisses;
                else ++queuedMisses;
                // Replacing a worker must not turn one late rack into two
                // distinct sources of contention within the same window.
                if (schedule) schedule->missed (reinterpret_cast<uintptr_t> (&owner));
            }
        }
    }

    bool renderOffline (juce::AudioBuffer<float>& buffer)
    {
        const int n = buffer.getNumSamples();
        if (! n || ! buffer.getNumChannels()) return true;
        if (! submit (buffer)) return false;
        auto& packet = child.mem->packets[tail];
        const auto deadline = Clock::now() + 2s;
        while (packet.phase != done)
        {
            if (status != Status::ready || Clock::now() >= deadline) return false;
            std::this_thread::sleep_for (50us);
        }
        if (packet.count != n || status != Status::ready) return false;
        for (int c = 0; c < std::min (2, buffer.getNumChannels()); ++c)
        {
            for (int j = 0; j < n; ++j)
                if (! std::isfinite (packet.audio[c][j])) return false;
            buffer.copyFrom (c, 0, packet.audio[c], n);
        }
        packet.phase = idle;
        tail = (tail + 1) % depth;
        ++retired;
        return true;
    }
};

IsolatedRack::IsolatedRack (RackPlan p, double rate, int n, int blocks)
    : impl (std::make_unique<Impl> (std::move (p), rate, n, blocks)) {}
IsolatedRack::~IsolatedRack() = default;
IsolatedRack::Status IsolatedRack::status() const noexcept { return impl->status; }
bool IsolatedRack::takeFault() noexcept { return impl->fault.exchange (false); }
bool IsolatedRack::takeSnapshotError() noexcept { return impl->snapshotError.exchange (false); }
int IsolatedRack::latency() const noexcept
{
    if (const int limit = impl->overflowLimit.load(); limit >= 0) return limit;
    const int effect = impl->pluginDelay.load();
    return effect < 0 ? 0 : std::min (maxDelay, impl->pipeline.load() + effect);
}

void IsolatedRack::resetFailed (int frames, int blocks) noexcept
{
    // Called only with audio suspended after the supervisor has latched failure.
    impl->time = 0;
    impl->frames = frames;
    impl->overflowLimit = -1;
    setBuffering (blocks);
}

void IsolatedRack::setBuffering (int blocks) noexcept
{
    const int next = impl->frames * blocks;
    if (impl->pipeline.exchange (next) > next && impl->child.mem)
        impl->child.mem->cancelStagger (impl->child.wake);
}
void IsolatedRack::setSystemSleeping (bool sleeping) noexcept
{
    // Single writer under the parent rack's control lock. Odd = asleep.
    if ((impl->powerEpoch.load() & 1u) != static_cast<unsigned> (sleeping))
    {
        ++impl->powerEpoch;
        impl->controlChanged.signal();
    }
}
int IsolatedRack::processId() const noexcept { return impl->child.pid; }
PluginRack::LateBlocks IsolatedRack::lateBlocks() const noexcept
{
    PluginRack::LateBlocks stats { impl->queuedMisses.load(), impl->processingMisses.load(), impl->gapMisses.load() };
    if (const auto* mem = impl->child.mem)
    {
        stats.completed = mem->completed.load();
        stats.staggered = mem->staggered.load();
        stats.scheduledWakes = impl->scheduledWakes.load();
        stats.renderThreadId = mem->renderThreadId.load();
        stats.activeStart = mem->activeStart.load();
        stats.peakStart = mem->peakStart.load();
        stats.peakQueueUs = juce::Time::highResolutionTicksToSeconds (mem->peakQueueTicks.load()) * 1.e6;
        const auto peak = mem->peakWallAndCpuNs.load();
        stats.peakRenderUs = (peak >> 32) / 1000.0;
        stats.peakBlockCpuUs = static_cast<uint32_t> (peak) / 1000.0;
        stats.overTwoPeriods = mem->overTwoPeriods.load();
        stats.cpuOverTwoPeriods = mem->cpuOverTwoPeriods.load();
        stats.truncated = mem->truncated.load();
    }
    return stats;
}
void IsolatedRack::render (juce::AudioBuffer<float>& b, int budget, RackSchedule* schedule, const PluginRack& owner) noexcept
{
    impl->render (b, budget, schedule, owner);
}
bool IsolatedRack::renderOffline (juce::AudioBuffer<float>& b) { return impl->renderOffline (b); }

bool IsolatedRack::waitUntilReady() const
{
    // Legacy synchronous scene/A-B APIs must return an all-or-nothing result.
    // Bound the UI wait more tightly than an asynchronous insert.
    const auto deadline = Clock::now() + (juce::MessageManager::existsAndIsCurrentThread() ? 2s : 8s);
    std::unique_lock<std::mutex> lock (impl->mutex);
    impl->resultChanged.wait_until (lock, deadline, [this] { return status() != Status::loading; });
    return status() == Status::ready;
}

PluginRack::Performance IsolatedRack::performance (int slot) const
{
    if (status() != Status::ready) return {};
    const auto& m = impl->child.mem->meters[slot];
    return { m.load, m.latency, m.input, m.output };
}

RackPlan IsolatedRack::capture (bool fresh)
{
    std::unique_lock<std::mutex> lock (impl->mutex);
    if (fresh && status() == Status::ready)
    {
        const auto id = ++impl->requested;
        impl->controlChanged.signal();
        impl->resultChanged.wait_for (lock, 120ms, [this, id]
        {
            return impl->received >= id || status() != Status::ready;
        });
        if (impl->received < id) impl->snapshotError = true;
    }
    return impl->plan;
}

void IsolatedRack::editFailedPlan (RackPlan plan)
{
    jassert (status() == Status::failed);
    const std::lock_guard<std::mutex> lock (impl->mutex);
    impl->plan = std::move (plan);
}

void IsolatedRack::editor (int slot)
{
    if (! impl->child.mem) return;
    if (slot < 0) impl->child.mem->editors = -1;
    else
    {
        impl->watchingEditor = true;
        impl->child.mem->editors.fetch_or (1 << slot);
    }
}

void IsolatedRack::bypass (int slot, bool bypassed)
{
    const std::lock_guard<std::mutex> lock (impl->mutex);
    impl->plan[static_cast<size_t> (slot)].snapshot.bypassed = bypassed;
    if (! impl->child.mem) return;
    if (bypassed) impl->child.mem->bypassMask.fetch_or (1 << slot);
    else impl->child.mem->bypassMask.fetch_and (~(1 << slot));
}

} // namespace voxrack
