#pragma once

#include <atomic>

namespace voxrack::test {

// Shared only by the test runner and its VST3 fixture. Hold the first marked
// render until the host has advanced playback or sampled the worker thread.
struct IsolationGate
{
    std::atomic<int> markers { 0 };
    std::atomic<int> released { 0 };
};
static_assert (std::atomic<int>::is_always_lock_free);

} // namespace voxrack::test
