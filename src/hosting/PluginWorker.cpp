#include "hosting/PluginProtocol.h"
#include "hosting/PluginManager.h"

#include <thread>
#include <utility>
#if JUCE_WINDOWS
 #include <windows.h>
#else
 #include <unistd.h>
 #include <sys/mman.h>
 #if JUCE_MAC
  #include <time.h>
 #endif
#endif

namespace voxrack::bridge {
namespace {

bool scan (Shared& mem, const juce::XmlElement& config, juce::AudioPluginFormatManager& formats)
{
    for (auto* format : formats.getFormats())
    {
        if (format->getName() != config.getStringAttribute ("format")) continue;
        juce::OwnedArray<juce::PluginDescription> found;
        format->findAllTypesForFile (found, config.getStringAttribute ("path"));
        juce::XmlElement result ("TYPES");
        for (const auto* d : found) result.addChildElement (d->createXml().release());
        return mem.write (result);
    }
    return false;
}

class Worker final : private juce::Timer
{
public:
    Worker (Shared& m, int slots) : mem (m), rack (slots) {}

    ~Worker() override
    {
        stopTimer();
        mem.requestQuit();
       #if JUCE_MAC
        if (wake.fd >= 0) shutdown (wake.fd, SHUT_RD);
       #endif
        if (audio.joinable()) audio.join();
       #if JUCE_MAC
        if (wake.fd >= 0) close (wake.fd);
       #endif
    }

    bool run (const juce::XmlElement& config, juce::AudioPluginFormatManager& formats)
    {
       #if JUCE_MAC
        if (config.getBoolAttribute ("socketWake"))
        {
            if (fcntl (MacWakePair::childFd, F_SETFD, FD_CLOEXEC) == -1) return false;
            wake.fd = MacWakePair::childFd;
        }
       #endif
        const auto rate = config.getDoubleAttribute ("rate");
        const int frames = config.getIntAttribute ("frames");
        const int pipeline = config.getIntAttribute ("pipeline");
        if (! std::isfinite (rate) || rate < 1 || frames <= 0 || frames > maxFrames
            || pipeline < 0 || pipeline > maxDelay) return false;
        rack.prepare (rate, frames);
        for (auto* item : config.getChildIterator())
        {
            const int i = item->getIntAttribute ("index", -1);
            const auto* type = item->getFirstChildElement();
            juce::PluginDescription d;
            if (! type || ! d.loadFromXml (*type) || i < 0 || i >= rack.getNumSlots()) return false;
            juce::String message;
            auto instance = formats.createPluginInstance (d, rate, frames, message);
            if (! instance || ! rack.setSlotInstance (i, std::move (instance), d.name, d.createIdentifierString())) return false;
            const auto state = item->getStringAttribute ("state");
            if (state.isNotEmpty() && ! rack.restoreSlotState (i, state)) return false;
        }
        updateBypass();
        mem.delay = rack.getTotalLatencySamples();
        if (mem.delay > maxDelay - pipeline) return false;
        audio = std::thread ([this, frames, rate] { process (frames, rate); });
        startTimer (10);
        mem.state = ready;
        juce::MessageManager::getInstance()->runDispatchLoop();
        return true;
    }

private:
    void process (int frames, [[maybe_unused]] double rate)
    {
       #if JUCE_MAC
        // Reserve deadline scheduling for the device callback. Assigning the
        // same hard deadline to every rack can starve other live workers.
        pthread_set_qos_class_self_np (QOS_CLASS_USER_INTERACTIVE, 0);
        uint64_t tid = 0;
        if (pthread_threadid_np (nullptr, &tid) == 0) mem.renderThreadId = tid;
        const auto maxWait = juce::Time::getHighResolutionTicksPerSecond() / 500;
        const auto twoPeriodsNs = static_cast<uint64_t> (256.e9 / rate);
        const auto twoPeriods = juce::Time::secondsToHighResolutionTicks (256.0 / rate);
        const auto period = juce::Time::secondsToHighResolutionTicks (128.0 / rate);
        int64_t peakTicks = 0;
       #elif JUCE_WINDOWS
        SetThreadPriority (GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
       #endif
        int index = 0;
        int sleeps = 0;
        int64_t nextRelease = 0;
        uint64_t nextEpoch = 0;
        while (! mem.quit)
        {
            auto& packet = mem.packets[index];
            // One shot only. After a gap or an interrupted wait use the
            // normal wake path; never keep polling an expired deadline.
            const auto deadline = std::exchange (nextRelease, 0);
            if (packet.phase != pending)
            {
                if (mem.waitForInput (index, deadline, Shared::Wait::input, wake, nextEpoch)
                    || mem.quit || packet.phase == pending) continue;
                if (wake.fd >= 0) { mem.state = error; return; }
                std::this_thread::sleep_for (sleeps > 1000 ? std::chrono::microseconds (1000)
                                                          : std::chrono::microseconds (75));
                if (sleeps <= 1000) ++sleeps;
                continue;
            }
            sleeps = 0;
            if (packet.count <= 0 || packet.count > frames) { mem.state = error; return; }
            const auto sequence = mem.completed.load();
           #if JUCE_MAC
            if (packet.releaseTick > 0)
            {
                const auto next = (index + 1) % depth;
                bool waited = false;
                // Recheck the original absolute deadline on EINTR or a
                // delayed signal for a previous use of the same wait word.
                while (! mem.quit && mem.packets[next].phase != pending && sequence >= mem.discardThrough
                       && mem.currentRelease (packet))
                {
                    const auto now = juce::Time::getHighResolutionTicks();
                    if (packet.releaseTick <= now || packet.releaseTick - now > maxWait) break;
                    waited = true;
                    // A broken wait must not force the full stale offset.
                    if (! mem.waitForInput (next, packet.releaseTick, Shared::Wait::stagger, wake)) break;
                }
                if (mem.quit) return;
                if (waited) ++mem.staggered;
            }
           #endif
            if (sequence < mem.discardThrough)
            {
                // Retire in order without publishing unprocessed audio as wet.
                packet.count = 0;
            }
            else
            {
                // Diagnostic only. The host still reads samples exclusively after done.
                packet.phase.store (processing, std::memory_order_relaxed);
                float* channels[] { packet.audio[0], packet.audio[1] };
                juce::AudioBuffer<float> buffer (channels, 2, packet.count);
                PluginRack::WorkerJob job { mem.discardThrough, sequence };
               #if JUCE_MAC
                const auto cpuStart = packet.postedTick ? clock_gettime_nsec_np (CLOCK_THREAD_CPUTIME_ID) : 0;
                const auto start = packet.postedTick ? juce::Time::getHighResolutionTicks() : 0;
                if (start) mem.activeStart = start;
               #endif
                rack.process (buffer, nullptr, maxDelay, nullptr, &job);
               #if JUCE_MAC
                if (start)
                {
                    mem.activeStart = 0;
                    // Exclude the deliberate offset from queue time. These
                    // peaks have one writer and never drive scheduling.
                    const auto elapsed = juce::Time::getHighResolutionTicks() - start;
                    const auto queued = start - std::max (packet.postedTick, packet.releaseTick);
                    if (queued > mem.peakQueueTicks) mem.peakQueueTicks = queued;
                    if (elapsed > peakTicks || elapsed > twoPeriods)
                    {
                        const auto cpuNs = clock_gettime_nsec_np (CLOCK_THREAD_CPUTIME_ID) - cpuStart;
                        if (elapsed > peakTicks)
                        {
                            peakTicks = elapsed;
                            const auto wallNs = static_cast<uint64_t> (juce::Time::highResolutionTicksToSeconds (elapsed) * 1.e9);
                            mem.peakWallAndCpuNs = (std::min<uint64_t> (wallNs, UINT32_MAX) << 32)
                                                | std::min<uint64_t> (cpuNs, UINT32_MAX);
                            mem.peakStart = start;
                        }
                        if (elapsed > twoPeriods)
                        {
                            ++mem.overTwoPeriods;
                            if (cpuNs > twoPeriodsNs) ++mem.cpuOverTwoPeriods;
                        }
                    }
                }
               #endif
                if (job.truncated)
                {
                    packet.count = 0;
                    ++mem.truncated;
                }
                if (rack.takeFault()) { mem.state = error; return; }
                mem.delay = rack.getTotalLatencySamples();
            }
           #if JUCE_MAC
            // In a stable stagger group, combine the input wait and the
            // next release wait. The host can always advance the release.
            if (packet.count == 128 && frames == 128 && packet.releaseTick > packet.postedTick
                && packet.releaseTick - packet.postedTick <= maxWait && period > 0 && period <= 2 * maxWait
                && mem.currentRelease (packet))
            {
                nextRelease = packet.releaseTick + period;
                nextEpoch = packet.staggerEpoch;
            }
           #endif
            packet.phase = done;
            ++mem.completed;
            index = (index + 1) % depth;
        }
    }

    void updateBypass()
    {
        const int mask = mem.bypassMask;
        if (mask == lastMask) return;
        for (int i = 0; i < rack.getNumSlots(); ++i)
            if (rack.isSlotOccupied (i)) rack.setSlotBypassed (i, (mask & (1 << i)) != 0);
        lastMask = mask;
        mem.delay = rack.getTotalLatencySamples();
    }

    void timerCallback() override
    {
        if (mem.quit)
        {
            stopTimer();
            juce::MessageManager::getInstance()->stopDispatchLoop();
            return;
        }
        ++mem.heartbeat;
        updateBypass();
        const int editors = mem.editors.exchange (0);
        if (editors < 0) rack.closeAllEditorWindows();
        else if (editors)
        {
            juce::Process::makeForegroundProcess();
            for (int i = 0; i < rack.getNumSlots(); ++i)
                if (editors & (1 << i)) rack.openEditorWindow (i);
        }
        for (int i = 0; i < rack.getNumSlots(); ++i)
        {
            const auto perf = rack.performance (i);
            auto& m = mem.meters[i];
            m.load = perf.loadPercent;
            m.latency = perf.latency;
            m.input = perf.inputDb;
            m.output = perf.outputDb;
        }
        const int request = mem.request;
        if (request != mem.reply)
        {
            juce::XmlElement states ("STATE");
            for (const auto& s : rack.captureSnapshots())
                states.createNewChildElement ("S")->setAttribute ("data", s.stateBase64);
            mem.snapshotError = rack.takeSnapshotError() || ! mem.write (states);
            mem.reply = request;
        }
    }

    Shared& mem;
    WakeEndpoint wake;
    PluginRack rack;
    std::thread audio;
    int lastMask = 0;
};
} // namespace
} // namespace voxrack::bridge

namespace voxrack {
int runPluginWorker (const juce::String& token)
{
    using namespace bridge;
    Mapping mapping (token, false);
    if (! mapping.data || mapping.data->protocol != version || mapping.data->attached.exchange (1)) return 2;
    auto& mem = *mapping.data;
   #if ! JUCE_WINDOWS
    shm_unlink (("/vr-" + token).toRawUTF8());
    // Independent of the plug-in's message and render threads.
    const auto parent = getppid();
    if (parent == 1) return 2;
    std::thread ([parent]
    {
        while (getppid() == parent) std::this_thread::sleep_for (std::chrono::seconds (1));
        std::_Exit (1);
    }).detach();
   #endif
    try
    {
        PluginManager manager;
        auto config = mem.read();
        if (config && config->hasTagName ("SCAN"))
        {
            mem.state = scan (mem, *config, manager.getFormatManager()) ? ready : error;
            return mem.state == ready ? 0 : 1;
        }
        if (config && config->hasTagName ("RACK"))
        {
            Worker worker (mem, config->getIntAttribute ("slots"));
            if (worker.run (*config, manager.getFormatManager())) return 0;
        }
    }
    catch (...) {}
    mem.state = error;
    return 1;
}
} // namespace voxrack
