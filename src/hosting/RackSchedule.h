#pragma once

#include <cstdint>

namespace voxrack {

// Owned exclusively by the console audio callback. Count only live,
// double-buffered inserts that received a full block last pass.
struct RackSchedule
{
    void begin (int64_t start, int64_t blockTicks, int64_t ticksPerSecond, uint64_t rackSet = 0) noexcept
    {
        // Only the callback touches this state. A newly published set of
        // racks cannot inherit missed deadlines or a hold from retired racks.
        if (rackSet != previousSet)
        {
            *this = {};
            previousSet = rackSet;
        }
        // A paused callback stream cannot supply current pressure evidence.
        if (start < now || start - now >= ticksPerSecond / 10)
            ordinal = unfinished = 0;
        now = start;
        second = ticksPerSecond;
        // Require at least eight active racks. Commit once per callback so
        // a late rack cannot move later channels during the same pass.
        if (ordinal < 8)
        {
            staggerUntil = recentUntil = 0;
            lastRack = 0;
        }
        else if (unfinished >= 3) staggerUntil = now + 5 * second;
        // When the hold expires the first immediate pass still observes
        // intentionally delayed jobs. Sample pressure only after that pass.
        samplePressure = period == 0 && now >= staggerUntil;
        // Leave at least 1.75 periods for the last group to finish.
        period = now < staggerUntil ? blockTicks : 0;
        ordinal = unfinished = 0;
    }

    // Repeated misses from a single faulty insert are not evidence of
    // contention. Distinct misses within 100 ms enable a five-second
    // hold to avoid toggling on every callback.
    void missed (uintptr_t rackId) noexcept
    {
        if (lastRack != rackId && now < recentUntil)
            staggerUntil = now + 5 * second;
        lastRack = rackId;
        recentUntil = now + second / 10;
    }

    int64_t next (uint64_t outstanding, bool headQueued = false) noexcept
    {
        const auto group = ordinal++ % 3;
        // A previous render still in flight has consumed half the pipeline.
        // Count racks, never the number of jobs on one stalled worker.
        if (samplePressure && outstanding) ++unfinished;
        // A follower wakes a queued head. Do not put the worker back to
        // sleep on that very follower as soon as it drains the head.
        if (headQueued) return 0;
        // Same absolute origin for every channel. Zero means run now.
        return outstanding < 2 && group && period > 0 ? now + period * group / 8 : 0;
    }

private:
    int64_t now = 0, period = 0, second = 0, staggerUntil = 0, recentUntil = 0;
    int ordinal = 0, unfinished = 0;
    bool samplePressure = false;
    uintptr_t lastRack = 0;
    uint64_t previousSet = 0;
};

} // namespace voxrack
