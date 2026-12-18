#pragma once

#include "hosting/PluginIsolation.h"
#include "hosting/PluginWake.h"
#include <optional>

namespace voxrack::bridge {

constexpr int maxFrames = 8192, maxDelay = 16384, depth = 16;
constexpr uint32_t version = 0x5652010a;
enum { loading, ready, error };
enum { idle, pending, done, processing };
static_assert (std::atomic<uint64_t>::is_always_lock_free && std::atomic<int>::is_always_lock_free && std::atomic<float>::is_always_lock_free);

struct alignas (64) Packet
{
    std::atomic<int> phase { idle };
    int count = 0;
    int64_t releaseTick = 0, postedTick = 0;
    uint64_t staggerEpoch = 0;
    float audio[2][maxFrames] {};

    enum class Wake { none, signal, scheduled };
};

struct Meter
{
    std::atomic<float> load {}, input {}, output {};
    std::atomic<int> latency {};
};

// Single-writer control mailbox. The host writes the initial configuration before
// spawn. After attachment the worker owns the payload until it publishes a reply.
// The host acknowledges only after copying it to private memory.
struct Shared
{
    uint32_t protocol = version;
    std::atomic<int> attached {}, state {}, quit {}, heartbeat {};
    std::atomic<uint64_t> completed {}, discardThrough {};
    std::atomic<int> editors {}, bypassMask {}, delay {}, request {}, reply {}, snapshotError {};
    Meter meters[PluginRack::kMaxSlots];
    std::atomic<int64_t> peakQueueTicks {};
    // Same invocation, even when the reader races a new maximum.
    std::atomic<uint64_t> peakWallAndCpuNs {}, overTwoPeriods {}, cpuOverTwoPeriods {}, truncated {};
    std::atomic<uint64_t> staggered {};
    std::atomic<uint64_t> renderThreadId {};
    std::atomic<int64_t> activeStart {}, peakStart {};
    Packet packets[depth];
    char payload[4 * 1024 * 1024] {};

    // The entire ring has just one consumer. The kernel waits on this
    // slot number, so the following packet can cancel a delayed head.
    // Socket cancellation stays visible until the consumer leaves its
    // wait. Another producer can rescue a failed or preempted send.
    static constexpr int socketCancelled = -2;
    std::atomic<int> waitSlot { -1 };
    SocketNotice socketNotice;
    std::atomic<int64_t> inputDeadline {};
    std::atomic<uint64_t> staggerEpoch {};

    bool currentRelease (const Packet& packet) const noexcept
    {
        return packet.staggerEpoch == staggerEpoch.load();
    }

    bool cancelWait (int slot, WakeEndpoint wake = {}) noexcept
    {
        // Publish the cancellation before signalling, including when the
        // worker is registered but has not entered its kernel wait yet.
        const int cancelled = wake.fd >= 0 ? socketCancelled : -1;
        if (slot >= 0 && waitSlot.compare_exchange_strong (slot, cancelled))
            return wake.signal (waitSlot, socketNotice);

        // A delayed retry must never cancel a newer registration.
        return slot == socketCancelled && wake.fd >= 0 && waitSlot.load() == socketCancelled
            && wake.signal (waitSlot, socketNotice);
    }

    void requestQuit (WakeEndpoint wake = {}) noexcept
    {
        quit = 1;
        cancelWait (waitSlot.load(), wake);
    }

    void cancelStagger (WakeEndpoint wake = {}) noexcept
    {
        // A quick switch back to two blocks must not revive old releases.
        // An input wait watches the head, an explicit wait its successor.
        ++staggerEpoch;
        const int slot = waitSlot.load();
        if (slot == socketCancelled || (slot >= 0 && slot < depth
            && (inputDeadline > 0 || packets[slot].phase == pending || packets[(slot + depth - 1) % depth].phase == pending)))
            cancelWait (slot, wake);
    }

    Packet::Wake publish (int index, WakeEndpoint wake = {}) noexcept
    {
        auto& packet = packets[index];
        packet.phase = pending;
        // Publish before inspecting the registration. Don't interrupt
        // a worker that has already advanced to the following slot.
        const int slot = waitSlot.load();
        if (slot == index)
        {
            const auto timer = inputDeadline.load();
            if (packet.postedTick > 0 && packet.postedTick < timer && timer <= packet.releaseTick
                && currentRelease (packet))
                return Packet::Wake::scheduled;
        }
        else if (slot != socketCancelled && slot != (index + depth - 1) % depth) return Packet::Wake::none;
        return cancelWait (slot, wake) ? Packet::Wake::signal : Packet::Wake::none;
    }

    enum class Wait { input, stagger };
    bool waitForInput (int index, int64_t deadline = 0, Wait kind = Wait::input, WakeEndpoint wake = {},
                       std::optional<uint64_t> predictionEpoch = {}) noexcept
    {
       #if JUCE_MAC
        // Only a prediction for this exact packet may suppress a wake.
        // A stagger wait watches the NEXT slot for any queued work.
        inputDeadline = kind == Wait::input ? deadline : 0;
        waitSlot = index;
        bool retry = true;
        // The old packet may already have been recycled. Validate the
        // copied epoch after registration instead of reading that packet.
        if (! quit && packets[index].phase != pending
            && (! deadline || ! predictionEpoch || *predictionEpoch == staggerEpoch.load())
            && (kind == Wait::input || currentRelease (packets[(index + depth - 1) % depth])))
            retry = wake.wait (waitSlot, index, deadline, socketNotice);
        waitSlot = -1;
        return retry;
       #else
        juce::ignoreUnused (index, deadline, kind, wake, predictionEpoch);
        return false;
       #endif
    }

    bool write (const juce::XmlElement& xml)
    {
        const auto s = xml.toString (juce::XmlElement::TextFormat().singleLine());
        if (s.getNumBytesAsUTF8() >= sizeof (payload)) return false;
        s.copyToUTF8 (payload, sizeof (payload));
        return true;
    }

    std::unique_ptr<juce::XmlElement> read() const
    {
        const auto* end = static_cast<const char*> (std::memchr (payload, 0, sizeof (payload)));
        return end ? juce::parseXML (juce::String::fromUTF8 (payload, static_cast<int> (end - payload))) : nullptr;
    }
};

struct Mapping
{
    Mapping (const juce::String&, bool create);
    ~Mapping();
    Shared* data = nullptr;

private:
    juce::String name;
    bool owner = false;
   #if JUCE_WINDOWS
    void* handle = nullptr;
   #endif
    JUCE_DECLARE_NON_COPYABLE (Mapping)
};

} // namespace voxrack::bridge
