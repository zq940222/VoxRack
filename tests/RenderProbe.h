#pragma once

#include "hosting/PluginRack.h"

#if JUCE_MAC
#include <libproc.h>
#include <pthread.h>
#include <chrono>
#include <iostream>
#include <thread>

namespace voxrack::test {

// Only the opt-in tests poll libproc. Never query the kernel, allocate,
// or take the rack's control lock on the audio callback to sample a stall.
class RenderProbe
{
public:
    struct Samples
    {
        int runnable = 0, waiting = 0, other = 0;
        int64_t first = 0, last = 0;
    };

    void add (int channel, PluginRack& rack)
    {
        entries.push_back ({ channel, &rack });
    }

    void start (double rate)
    {
        if (entries.empty()) return;
        const auto threshold = juce::Time::secondsToHighResolutionTicks (256.0 / rate);
        observer = std::thread ([this, threshold]
        {
            // Match the worker QoS so the observer is less likely to miss
            // the entire stall under contention. No real-time reservation.
            pthread_set_qos_class_self_np (QOS_CLASS_USER_INTERACTIVE, 0);
            while (! quit.load())
            {
                for (auto& entry : entries) entry.poll (threshold);
                if (entries.size() == 1)
                {
                    const auto& entry = entries.front();
                    if (entry.current.waiting > 1 || entry.current.runnable > 1)
                        sampledStart.store (entry.start);
                }
                std::this_thread::sleep_for (std::chrono::microseconds (500));
            }
        });
    }

    ~RenderProbe() { stop(); }

    void stop()
    {
        if (! observer.joinable()) return;
        quit = true;
        observer.join();
        for (auto& entry : entries) entry.finish (entry.rack->lateBlocks());
    }

    // For a single gated render, acknowledge actual libproc observations.
    int64_t observedStart() const { return sampledStart.load(); }
    Samples peak() const { return entries.front().peak; }

    void report()
    {
        stop();
        for (const auto& e : entries)
        {
            const auto& p = e.peak;
            std::cout << "Probe " << e.channel << " run only=" << e.runOnly << " saw wait=" << e.sawWait
                      << " other=" << e.other << " query errors=" << e.errors
                      << " peak samples run/wait/other=" << p.runnable << "/" << p.waiting << "/" << p.other
                      << " span us=" << juce::Time::highResolutionTicksToSeconds (p.last - p.first) * 1.e6 << std::endl;
        }
    }

private:
    struct Entry
    {
        int channel;
        PluginRack* rack;
        int runOnly = 0, sawWait = 0, other = 0, errors = 0;
        int64_t start = 0, peakStart = 0;
        Samples current {}, peak {};

        void finish (const PluginRack::LateBlocks& stats)
        {
            if (start)
            {
                if (current.waiting) ++sawWait;
                else if (current.other) ++other;
                else ++runOnly;
                if (stats.peakStart == start)
                {
                    peak = current;
                    peakStart = start;
                }
                start = 0;
                current = {};
            }
            // A newer maximum may have fallen entirely between observations.
            if (peakStart != stats.peakStart) peak = {};
        }

        void poll (int64_t threshold)
        {
            const auto stats = rack->lateBlocks();
            if (! stats.activeStart || ! stats.renderThreadId) return;
            // The worker clears activeStart before publishing a new peak.
            // Resolve the previous job when the next one starts.
            if (start && start != stats.activeStart) finish (stats);
            const auto now = juce::Time::getHighResolutionTicks();
            if (now - stats.activeStart <= threshold) return;
            proc_threadinfo info {};
            const int pid = rack->workerProcessId();
            if (pid <= 0 || proc_pidinfo (pid, PROC_PIDTHREADID64INFO, stats.renderThreadId, &info, sizeof (info)) != sizeof (info))
            {
                ++errors;
                return;
            }
            // A sample straddling completion could be an idle worker,
            // a deliberate stagger wait, or a completely different job.
            const auto check = rack->lateBlocks();
            if (check.activeStart != stats.activeStart || check.renderThreadId != stats.renderThreadId) return;
            start = stats.activeStart;
            if (! current.first) current.first = now;
            current.last = now;
            if (info.pth_run_state == TH_STATE_RUNNING) ++current.runnable;
            else if (info.pth_run_state == TH_STATE_WAITING || info.pth_run_state == TH_STATE_UNINTERRUPTIBLE)
                ++current.waiting;
            else ++current.other;
        }
    };

    std::vector<Entry> entries;
    std::atomic<int64_t> sampledStart {};
    std::atomic<bool> quit { false };
    std::thread observer;
};

} // namespace voxrack::test
#endif
