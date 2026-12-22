#include "hosting/PluginManager.h"
#include "hosting/PluginIsolation.h"
#include "hosting/PluginProtocol.h"
#include "hosting/RackSchedule.h"
#include "audio/VoxRackEngine.h"
#include "audio/MultiStemRecorder.h"
#include "RenderProbe.h"
#include "IsolationGate.h"

#include <chrono>
#include <ctime>
#include <iostream>
#include <thread>

namespace {
using namespace voxrack;
using Buffer = juce::AudioBuffer<float>;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

struct FixtureMode
{
    explicit FixtureMode (const juce::String& mode) { set (mode); }
    ~FixtureMode() { set (previous); }

    static void set (const juce::String& mode)
    {
       #if JUCE_WINDOWS
        _wputenv_s (L"VOXRACK_TEST_EFFECT", mode.toWideCharPointer());
       #else
        if (mode.isNotEmpty()) setenv ("VOXRACK_TEST_EFFECT", mode.toRawUTF8(), 1);
        else unsetenv ("VOXRACK_TEST_EFFECT");
       #endif
    }
    juce::String previous = juce::SystemStats::getEnvironmentVariable ("VOXRACK_TEST_EFFECT", {});
};

bool eventually (std::function<bool()> condition)
{
    const auto deadline = Clock::now() + 4s;
    while (! condition())
    {
        if (Clock::now() >= deadline) return false;
        std::this_thread::sleep_for (10ms);
    }
    return true;
}

struct GatedEffect
{
    explicit GatedEffect (const juce::String& mode)
        : fixture (mode + "|" + file.getFile().getFullPathName())
    {
        const char zero[sizeof (test::IsolationGate)] {};
        if (! file.getFile().replaceWithData (zero, sizeof (zero))) return;
        mapping = std::make_unique<juce::MemoryMappedFile> (file.getFile(), juce::MemoryMappedFile::readWrite);
        if (mapping->getData() && mapping->getSize() == sizeof (test::IsolationGate))
            state = new (mapping->getData()) test::IsolationGate();
    }

    bool entered() const
    {
        return state && eventually ([&] { return state->markers.load() == 1; });
    }

    void releaseAndCheck (juce::UnitTest& testCase, PluginRack& rack, uint64_t packets)
    {
        if (! state) { testCase.expect (false, "Could not map the fixture gate"); return; }
        state->released = 1;
        const auto retired = eventually ([&] { return rack.lateBlocks().completed == packets; });
        testCase.expect (retired, "Worker retired " + juce::String (rack.lateBlocks().completed)
                                   + " of " + juce::String (packets) + " packets");
        testCase.expectEquals (state->markers.load(), 1, "An expired marker reached the effect");
    }

    juce::TemporaryFile file;
    FixtureMode fixture;
    std::unique_ptr<juce::MemoryMappedFile> mapping;
    test::IsolationGate* state = nullptr;
};

void fill (Buffer& b, float value)
{
    for (int c = 0; c < 2; ++c) std::fill_n (b.getWritePointer (c), b.getNumSamples(), value);
}

class SchedulingTests final : public juce::UnitTest
{
public:
    SchedulingTests() : UnitTest ("Rack scheduling", "Scheduling") {}

    void runTest() override
    {
        beginTest ("Stagger only contended racks and stop when healthy or below capacity");
        {
            RackSchedule sched;
            auto block = [&] (int64_t start, int count, int lateRack, int behind = -1)
            {
                std::array<int64_t, 12> ticks {};
                sched.begin (start, 2400, 900000);
                for (int i = 0; i < count; ++i)
                {
                    ticks[static_cast<size_t> (i)] = sched.next (i == behind ? 2 : 0);
                    if (i == lateRack) sched.missed (static_cast<uintptr_t> (i));
                }
                return ticks;
            };
            expect (block (10000, 12, 3)[1] == 0);
            expect (block (12400, 12, 3)[1] == 0, "One faulty rack must not delay healthy neighbours");
            expect (block (14800, 12, 5)[1] == 0, "Never change groups halfway through a callback");
            const auto active = block (17200, 12, -1, 7);
            for (size_t i = 0; i < active.size(); ++i)
                expect (active[i] == (i % 3 == 0 || i == 7 ? 0 : 17200 + static_cast<int64_t> (i % 3) * 300));
            expect (block (5000000, 12, 1)[1] == 0, "Quiet periods must restore immediate scheduling");
            expect (block (5200000, 12, 3)[1] == 0);
            expect (block (5202400, 12, 5)[1] == 0, "Isolated misses must not accumulate indefinitely");
            expect (block (5204800, 3, -1)[1] > 0);
            expect (block (5207200, 3, -1)[1] == 0);
        }

        beginTest ("Spread work before multiple unfinished renders exhaust the second block");
        {
            RackSchedule sched;
            auto block = [&] (int64_t start, int unfinished)
            {
                sched.begin (start, 2400, 900000);
                int waits = 0;
                for (int i = 0; i < 12; ++i)
                    waits += sched.next (i < unfinished ? 1 : 0) != 0;
                return waits;
            };
            expectEquals (block (10000, 1), 0);
            expectEquals (block (12400, 3), 0);
            expectEquals (block (14800, 4), 8);
            expectEquals (block (5000000, 4), 0);
            expectEquals (block (5002400, 0), 0, "A planned delay cannot feed back into the next window");
            expectEquals (block (5004800, 3), 0);
            sched.begin (5007200, 3600, 900000);
            for (int i = 0; i < 4; ++i)
                expect (sched.next (0) == (i % 3 == 0 ? 0 : 5007200 + (i % 3) * 450), "Scale the offsets with the device period at 32 kHz");
        }

        beginTest ("A queued head advances only its own follower and a rack switch resets pressure");
        {
            RackSchedule sched;
            sched.begin (10000, 2400, 900000, 7);
            for (int i = 0; i < 8; ++i) sched.next (i < 3 ? 1 : 0);
            sched.begin (12400, 2400, 900000, 7);
            expect (sched.next (0) == 0);
            expect (sched.next (1, true) == 0, "Do not wait again after waking the queued head");
            expect (sched.next (1, false) == 13000, "Keep the neighbour in its original group");
            for (int i = 3; i < 8; ++i) sched.next (0);
            sched.missed (1);
            sched.begin (14800, 2400, 900000, 8);
            for (int i = 0; i < 8; ++i) expect (sched.next (0) == 0);
            sched.missed (2);
            sched.begin (17200, 2400, 900000, 8);
            for (int i = 0; i < 8; ++i) expect (sched.next (0) == 0);
        }

        beginTest ("A callback pause clears unfinished work and old group delays");
        {
            RackSchedule sched;
            sched.begin (10000, 2400, 900000);
            for (int i = 0; i < 9; ++i) sched.next (i < 3 ? 1 : 0);
            sched.begin (9010000, 2400, 900000);
            for (int i = 0; i < 9; ++i) expect (sched.next (0) == 0);
            sched.missed (1);
            sched.missed (2);
            sched.begin (9012400, 2400, 900000);
            for (int i = 0; i < 9; ++i) sched.next (0);
            sched.begin (9102400, 2400, 900000);
            for (int i = 0; i < 9; ++i) expect (sched.next (0) == 0);
        }

       #if JUCE_MAC
        beginTest ("Legacy notifications coalesce when input wins the race into the kernel");
        {
            bridge::MacWakePair pair;
            if (! pair.openPair()) { expect (false); return; }
            auto mem = std::make_unique<bridge::Shared>();
            const auto tx = pair.writer(), rx = pair.reader();
            // Three registrations across wrap. The consumer sees pending
            // before entering pselect, so it never reads the wake bytes.
            for (int slot : { bridge::depth - 1, 0, 1 })
            {
                mem->waitSlot = slot;
                mem->publish (slot, tx);
                mem->waitSlot = -1;
                mem->packets[slot].phase = bridge::done;
            }
            char bytes[8];
            expect (recv (rx.fd, bytes, sizeof (bytes), MSG_PEEK | MSG_DONTWAIT) == 1);
            const auto end = juce::Time::getHighResolutionTicks() + juce::Time::secondsToHighResolutionTicks (0.002);
            expect (mem->waitForInput (2, end, bridge::Shared::Wait::input, rx));
            expect (juce::Time::getHighResolutionTicks() >= end);
            expect (recv (rx.fd, bytes, sizeof (bytes), MSG_PEEK | MSG_DONTWAIT) < 0 && errno == EAGAIN);
            mem->waitSlot = 2;
            mem->publish (2, tx);
            expect (recv (rx.fd, bytes, sizeof (bytes), MSG_PEEK | MSG_DONTWAIT) == 1);
        }

        beginTest ("A failed socket write leaves the wake retryable by a follower, mode change or quit");
        {
            bridge::MacWakePair broken;
            if (! broken.openPair()) { expect (false); return; }
            broken.closeReader();
            for (int action : { 0, 1, 2 })
            {
                bridge::MacWakePair pair;
                if (! pair.openPair()) { expect (false); return; }
                auto mem = std::make_unique<bridge::Shared>();
                // Substitute a closed endpoint for just the first write.
                // No scheduling assumption about a thread inside pselect.
                mem->waitSlot = bridge::depth - 1;
                expect (mem->publish (bridge::depth - 1, broken.writer()) == bridge::Packet::Wake::none);
                if (action == 0) mem->publish (0, pair.writer());
                if (action == 1) mem->cancelStagger (pair.writer());
                if (action == 2) mem->requestQuit (pair.writer());
                char byte;
                expect (recv (pair.reader().fd, &byte, 1, MSG_DONTWAIT) == 1);
            }
        }

        beginTest ("A delayed retry cannot disturb a newer registration");
        {
            bridge::MacWakePair pair;
            if (! pair.openPair()) { expect (false); return; }
            auto mem = std::make_unique<bridge::Shared>();
            mem->waitSlot = 1;
            expect (! mem->cancelWait (bridge::Shared::socketCancelled, pair.writer()));
            char byte;
            expect (mem->waitSlot == 1 && recv (pair.reader().fd, &byte, 1, MSG_DONTWAIT) < 0 && errno == EAGAIN);
        }

        beginTest ("Legacy macOS socket waits survive stale bytes, wrap, buffering changes and quit");
        {
            using Wake = bridge::Packet::Wake;
            using Wait = bridge::Shared::Wait;
            bridge::MacWakePair sockets;
            if (! sockets.openPair()) { expect (false); return; }
            const auto writer = sockets.writer(), reader = sockets.reader();
            auto shared = std::make_unique<bridge::Shared>();
            auto& m = *shared;
            const auto ticks = [] { return juce::Time::getHighResolutionTicks(); };
            constexpr int last = bridge::depth - 1;
            auto& head = m.packets[last];
            auto& next = m.packets[0];
            // A notification can arrive after the consumer has already
            // seen the packet and moved on to another slot.
            expect (writer.signal (m.waitSlot, m.socketNotice));
            const auto limit = ticks() + juce::Time::secondsToHighResolutionTicks (0.002);
            expect (m.waitForInput (last, limit, Wait::input, reader));
            expect (ticks() >= limit && m.waitSlot == -1);
            for (bool predicted : { false, true })
            {
                for (bool changeMode : { false, true })
                {
                    const auto deadline = ticks() + juce::Time::secondsToHighResolutionTicks (0.1);
                    const auto index = predicted ? last : 0;
                    head.staggerEpoch = m.staggerEpoch.load();
                    head.phase = predicted ? bridge::idle : bridge::pending;
                    next.phase = bridge::idle;
                    head.releaseTick = deadline;
                    bool ok = false;
                    std::thread worker ([&]
                    {
                        ok = m.waitForInput (index, deadline, predicted ? Wait::input : Wait::stagger, reader)
                          && ticks() < deadline;
                    });
                    while (m.waitSlot != index && ticks() < deadline) std::this_thread::sleep_for (100us);
                    if (predicted)
                    {
                        head.postedTick = ticks();
                        expect (m.publish (last, writer) == Wake::scheduled);
                    }
                    if (changeMode) m.cancelStagger (writer);
                    else expect (m.publish (0, writer) == Wake::signal);
                    worker.join();
                    expect (ok && m.waitSlot == -1 && head.phase == bridge::pending);
                    expect (m.currentRelease (head) != changeMode);
                }
            }
            beginTest ("Switching buffering cancels a prediction even before the input is posted");
            head.phase = next.phase = bridge::idle;
            const auto oldEpoch = m.staggerEpoch.load();
            const auto predictedEnd = ticks() + juce::Time::secondsToHighResolutionTicks (0.1);
            std::thread predictedWait ([&] { m.waitForInput (0, predictedEnd, Wait::input, reader, oldEpoch); });
            while (m.waitSlot != 0 && ticks() < predictedEnd) std::this_thread::sleep_for (100us);
            m.cancelStagger (writer);
            predictedWait.join();
            expect (ticks() < predictedEnd && m.waitSlot == -1);
            // A prediction computed just before cancellation must not be
            // installed afterwards, even if its source packet was recycled.
            const auto staleEnd = ticks() + juce::Time::secondsToHighResolutionTicks (0.1);
            expect (m.waitForInput (0, staleEnd, Wait::input, reader, oldEpoch) && ticks() < staleEnd);

            // Publish before registration, then quit during a registered wait.
            head.phase = bridge::idle;
            expect (m.publish (last, writer) == Wake::none);
            expect (m.waitForInput (last, 0, Wait::input, reader) && m.waitSlot == -1);
            head.phase = bridge::idle;
            const auto until = ticks() + juce::Time::secondsToHighResolutionTicks (0.1);
            std::thread sleeper ([&] { m.waitForInput (last, until, Wait::input, reader); });
            while (m.waitSlot != last && ticks() < until) std::this_thread::sleep_for (100us);
            m.requestQuit (writer);
            sleeper.join();
            expect (ticks() < until && m.waitSlot == -1);

            beginTest ("A closed worker cannot signal its replacement or terminate the host");
            sockets.closeReader();
            bridge::MacWakePair replacement;
            if (! replacement.openPair()) { expect (false); return; }
            // Use an unnotified registration so this tries the closed fd.
            bridge::SocketNotice empty;
            expect (! writer.signal (m.waitSlot, empty));
            const auto end = ticks() + juce::Time::secondsToHighResolutionTicks (0.002);
            m.waitSlot = 0;
            expect (replacement.reader().wait (m.waitSlot, 0, end, m.socketNotice) && ticks() >= end);
        }
       #endif

       #if JUCE_MAC && __has_include(<os/os_sync_wait_on_address.h>)
        if (__builtin_available (macOS 14.4, *))
        {
            beginTest ("Only signal a sleeping worker when its timer cannot serve this release");
            using Wake = bridge::Packet::Wake;
            const auto key = juce::Uuid().toString().substring (0, 24);
            bridge::Mapping producer (key, true), consumer (key, false);
            expect (producer.data && consumer.data);
            if (! producer.data || ! consumer.data) return;
            auto& host = *producer.data;
            auto& child = *consumer.data;
            auto& out = host.packets[0];
            auto post = [&] (int64_t waiting, int64_t release)
            {
                out.phase = bridge::idle;
                host.inputDeadline = waiting > 0 ? waiting : 0;
                host.waitSlot = waiting == 0 ? -1 : 0;
                out.postedTick = 1000;
                out.releaseTick = release;
                const auto result = host.publish (0);
                expect (out.phase == bridge::pending);
                return result;
            };
            expect (post (0, 0) == Wake::none, "Busy worker does not need a kernel wake");
            expect (post (-1, 1200) == Wake::signal, "First delayed packet needs a wake");
            expect (post (1200, 1200) == Wake::scheduled, "Do not wake twice for an unchanged offset");
            expect (post (1190, 1200) == Wake::scheduled);
            expect (post (1210, 1200) == Wake::signal, "An earlier group must wake immediately");
            expect (post (1200, 0) == Wake::signal, "Catch-up and partial buffers bypass prediction");
            expect (post (990, 1200) == Wake::signal, "Never rely on an expired timer");

            beginTest ("A shared input wait cannot lose a publish or carry a stale timer into the next packet");
            const auto ticks = [] { return juce::Time::getHighResolutionTicks(); };
            for (const bool immediate : { false, true })
            {
                out.phase = bridge::idle;
                const auto timer = ticks() + juce::Time::secondsToHighResolutionTicks (0.1);
                bool woke = false;
                int64_t returned = 0;
                std::thread worker ([&] {
                    woke = child.waitForInput (0, timer) && child.packets[0].phase == bridge::pending;
                    returned = ticks();
                });
                while (host.waitSlot != 0 && ticks() < timer)
                    std::this_thread::sleep_for (100us);
                out.postedTick = ticks();
                out.releaseTick = immediate ? 0 : timer;
                const auto action = host.publish (0);
                worker.join();
                expect (action == (immediate ? Wake::signal : Wake::scheduled));
                expect (woke && host.waitSlot == -1);
                if (immediate) expect (returned < timer, "An immediate packet waited for the old timer");
                expect (child.waitForInput (0, timer) && host.waitSlot == -1, "Publish first must bypass sleep");
            }
            out.phase = bridge::idle;
            expect (child.waitForInput (0, ticks() + juce::Time::secondsToHighResolutionTicks (0.001)));
            expect (out.phase == bridge::idle && host.waitSlot == -1);

            beginTest ("A queued follower breaks both predicted and explicit release waits across wrap");
            for (int head : { 0, bridge::depth - 1 })
            {
                const int next = (head + 1) % bridge::depth;
                for (bool predicted : { true, false })
                {
                    auto& first = host.packets[head];
                    auto& second = host.packets[next];
                    first.phase = predicted ? bridge::idle : bridge::pending;
                    second.phase = bridge::idle;
                    const int slot = predicted ? head : next;
                    const auto timer = ticks() + juce::Time::secondsToHighResolutionTicks (0.1);
                    using Wait = bridge::Shared::Wait;
                    int64_t returned = 0;
                    std::thread worker ([&] {
                        child.waitForInput (slot, timer, predicted ? Wait::input : Wait::stagger);
                        returned = ticks();
                    });
                    while (host.waitSlot != slot && ticks() < timer)
                        std::this_thread::sleep_for (100us);
                    if (predicted)
                    {
                        first.postedTick = ticks();
                        first.releaseTick = timer;
                        expect (host.publish (head) == Wake::scheduled);
                    }
                    second.postedTick = ticks();
                    // Even a later release must interrupt an explicit wait
                    // on its predecessor; the queue now needs to catch up.
                    second.releaseTick = predicted ? 0 : timer + 1;
                    expect (host.publish (next) == Wake::signal);
                    worker.join();
                    expect (returned < timer && host.waitSlot == -1, "Follower waited for the old release");
                    expect (first.phase == bridge::pending && second.phase == bridge::pending);
                }
            }

            beginTest ("Shortening the pipeline cancels scheduled and explicit waits without reviving old packets");
            for (bool predicted : { true, false })
            {
                constexpr int last = bridge::depth - 1;
                auto& head = host.packets[last];
                head.staggerEpoch = host.staggerEpoch.load();
                head.phase = predicted ? bridge::idle : bridge::pending;
                out.phase = bridge::idle;
                const int watched = predicted ? last : 0;
                const auto timer = ticks() + juce::Time::secondsToHighResolutionTicks (0.1);
                head.releaseTick = timer;
                using Wait = bridge::Shared::Wait;
                int64_t returned = 0;
                std::thread worker ([&]
                {
                    child.waitForInput (watched, timer, predicted ? Wait::input : Wait::stagger);
                    returned = ticks();
                });
                while (host.waitSlot != watched && ticks() < timer) std::this_thread::sleep_for (100us);
                if (predicted)
                {
                    head.postedTick = ticks();
                    expect (host.publish (last) == Wake::scheduled);
                }
                host.cancelStagger();
                worker.join();
                expect (returned < timer && host.waitSlot == -1);
                expect (! child.currentRelease (head) && head.phase == bridge::pending);
                // Cancellation before registration must prevent re-arming.
                expect (child.waitForInput (0, timer, Wait::stagger) && ticks() < timer);
                // An old producer paused mid-submit cannot reuse a timer.
                head.phase = bridge::idle;
                host.inputDeadline = timer;
                host.waitSlot = last;
                head.postedTick = ticks();
                expect (host.publish (last) == Wake::signal);
                head.phase = bridge::idle;
                head.staggerEpoch = host.staggerEpoch.load();
                host.waitSlot = last;
                expect (host.publish (last) == Wake::scheduled);
                host.waitSlot = -1;
            }

            beginTest ("Concurrent notification and shutdown cannot strand the last slot at wrap");
            {
                constexpr int last = bridge::depth - 1;
                child.packets[last].phase = bridge::pending;
                out.phase = bridge::idle;
                out.postedTick = ticks();
                out.releaseTick = 0;
                const auto until = ticks() + juce::Time::secondsToHighResolutionTicks (0.1);
                child.inputDeadline = until;
                child.waitSlot = last;
                juce::WaitableEvent start (true);
                std::thread shutdown ([&] { start.wait(); host.requestQuit(); });
                start.signal();
                const auto action = host.publish (0);
                shutdown.join();
                expect (action == Wake::none || action == Wake::signal);
                expect (child.quit == 1 && child.waitSlot == -1 && out.phase == bridge::pending);
                child.packets[last].phase = bridge::idle;
                expect (child.waitForInput (last, until) && child.waitSlot == -1 && ticks() < until);
                host.quit = 0;
            }

            beginTest ("Quit cancels a registered wait and prevents rearming");
            out.phase = bridge::idle;
            const auto end = ticks() + juce::Time::secondsToHighResolutionTicks (0.1);
            std::thread sleeper ([&] { child.waitForInput (0, end); });
            while (host.waitSlot != 0 && ticks() < end) std::this_thread::sleep_for (100us);
            host.requestQuit();
            sleeper.join();
            expect (host.waitSlot == -1 && ticks() < end);
            expect (child.waitForInput (0, end) && ticks() < end);
        }
       #endif
    }
};
static SchedulingTests schedulingTests;

class PluginIsolationTests final : public juce::UnitTest
{
public:
    PluginIsolationTests() : UnitTest ("Plugin isolation", "Isolation") {}

    void runTest() override
    {
        PluginManager manager;
        auto& list = manager.getKnownPlugins();
        const auto path = juce::String::fromUTF8 (VR_TEST_EFFECT);
        auto scan = [&] (const juce::String& name, const juce::String& file)
        {
            juce::OwnedArray<juce::PluginDescription> found;
            for (auto* format : manager.getFormatManager().getFormats())
                if (format->getName() == name) list.scanAndAddFile (file, false, found, *format);
            return found.isEmpty() ? PluginSlotSnapshot() :
                PluginSlotSnapshot { found[0]->createIdentifierString(), found[0]->name, false, {} };
        };

        beginTest ("Scanner crash is contained and blacklisted, rescan succeeds");
        expect (juce::File (path).exists(), path);
        {
            FixtureMode mode ("scan");
            expect (scan ("VST3", path).identifierString.isEmpty());
            expect (list.getBlacklistedFiles().contains (path), "worker failed before attaching, or scanner did not run");
        }
        list.removeFromBlacklist (path);
        const auto slot = scan ("VST3", path);
        expect (slot.identifierString.isNotEmpty(), "VST3 scan returned no effect");

       #if JUCE_MAC
        beginTest ("Identify the active render and its peak without including idle waits");
        for (auto injection : { "late", "spin" })
        {
            GatedEffect gate (injection);
            PluginRack rack;
            rack.prepare (48000, 128);
            rack.setStableBuffering (true);
            expect (rack.applySnapshots ({ slot }, &manager, true));
            test::RenderProbe observer;
            observer.add (0, rack);
            observer.start (48000);
            Buffer b (2, 128);
            fill (b, 0.25f);
            b.setSample (0, 0, -0.875f);
            rack.process (b);
            PluginRack::LateBlocks active;
            expect (eventually ([&] {
                active = rack.lateBlocks();
                return active.renderThreadId && active.activeStart && observer.observedStart() == active.activeStart;
            }), "No active render identified by the probe");
            gate.releaseAndCheck (*this, rack, 1);
            const auto done = rack.lateBlocks();
            expect (done.peakRenderUs > 60000);
            expect (done.activeStart == 0 && done.peakStart == active.activeStart && done.peakStart > 0);
            observer.report();
            const auto observed = observer.peak();
            if (juce::String (injection) == "late")
                expect (observed.waiting > 1 && done.peakBlockCpuUs < 35000);
            else
                expect (observed.runnable > 1 && done.peakBlockCpuUs > 5000);
        }

        beginTest ("Apple AULowpass processes audio and serializes state outside VoxRack");
        {
            const auto au = scan ("AudioUnit", "AudioUnit:Effects/aufx,lpas,appl");
            expect (au.identifierString.isNotEmpty());
            PluginRack rack;
            rack.prepare (48000, 128);
            expect (rack.applySnapshots ({ au }, &manager, true));
            expect (rack.workerProcessId() > 0);
            expectEquals (rack.getTotalLatencySamples(), 128);
            Buffer b (2, 128);
            b.clear();
            b.setSample (0, 0, 0.5f);
            rack.process (b);
            std::this_thread::sleep_for (30ms);
            b.clear();
            rack.process (b);
            expect (b.getMagnitude (0, 128) > 0 && b.getSample (0, 0) != 0.5f);
            expect (rack.captureSnapshots()[0].stateBase64.isNotEmpty());
        }
       #endif

        if (slot.identifierString.isEmpty()) return;

        beginTest ("Async inserts respect publication guards and double buffering in the real engine");
        {
            auto engine = std::make_unique<VoxRackEngine>();
            engine->prepareForTesting (48000, 128);
            auto& rack = engine->getPluginRack();
            engine->setStablePluginBuffering (true);
            const auto type = list.getTypeForIdentifierString (slot.identifierString);
            if (! type) { expect (false); return; }
            bool finished = false, loaded = false;
            auto publish = [&] (bool permitted)
            {
                finished = false;
                rack.insertAsync (0, *type, [permitted] { return permitted; },
                                  [&] (bool success) { finished = true; loaded = success; });
                expect (eventually ([&] { juce::Timer::callPendingTimersSynchronously(); return finished; }));
            };
            publish (false);
            expect (! loaded && ! rack.isSlotOccupied (0));
            publish (true);
            expect (loaded && rack.isSlotOccupied (0));
            expectEquals (rack.getTotalLatencySamples(), 263);
            auto& console = engine->console().rack (1);
            expect (console.applySnapshots ({ slot, slot }, &manager, true));
            expectEquals (console.getTotalLatencySamples(), 270);
            const int id = rack.workerProcessId();
            expect (id > 0 && id != console.workerProcessId());
            auto mixer = engine->getMixerParams();
            mixer.lowLatency = true;
            engine->setMixerParams (mixer);
            Buffer in (1, 128), monitor (2, 128), out (2, 128);
            std::fill_n (in.getWritePointer (0), 128, 0.2f);
            int processed = 0;
            for (int i = 0; i < 512; ++i)
            {
                engine->processBlockForTesting (in, monitor, out);
                if (monitor.getSample (0, 100) > 0.1f &&
                    std::abs (out.getSample (0, 100) * 2 - monitor.getSample (0, 100)) < 0.0001f) ++processed;
                std::this_thread::sleep_for (2667us);
            }
            logMessage ("512 blocks at 48 kHz / 128, double-buffered voice misses = " +
                        juce::String (static_cast<juce::int64> (rack.missedBlocks())) + ", console misses = " +
                        juce::String (static_cast<juce::int64> (console.missedBlocks())));
            expect (processed > 450, juce::String (processed) + " processed");
            expect (! rack.takeFault() && ! console.takeFault());
            engine->setStablePluginBuffering (false);
            expectEquals (rack.getTotalLatencySamples(), 135);
            expectEquals (console.getTotalLatencySamples(), 142);
            expectEquals (rack.workerProcessId(), id);
            const auto snapshot = engine->console().snapshot();
            juce::String message;
            expect (engine->console().restore (snapshot, &manager, message), message);
            expectEquals (engine->console().rack (1).getTotalLatencySamples(), 142);
        }

        beginTest ("Recording master runs in an isolated worker and survives console snapshot restore");
        {
            auto engine = std::make_unique<VoxRackEngine>();
            engine->prepareForTesting (48000, 128);
            engine->setStablePluginBuffering (true);
            auto& desk = engine->console();
            expect (desk.masterRack (2).applySnapshots ({ slot }, &manager, true));
            const auto oldPid = desk.masterRack (2).workerProcessId();
            expectGreaterThan (oldPid, 0);
            expectEquals (desk.masterRack (2).getTotalLatencySamples(), 263);
            juce::String error;
            expect (desk.restore (desk.snapshot(), &manager, error), error);
            auto& master = desk.masterRack (2);
            expect (master.workerProcessId() > 0 && master.workerProcessId() != oldPid);
            expectEquals (master.getTotalLatencySamples(), 263);
            auto mixer = engine->getMixerParams();
            mixer.streamLimiterEnabled = false;
            engine->setMixerParams (mixer);
            Buffer in (1, 128), monitor (2, 128), out (2, 128);
            std::fill_n (in.getWritePointer (0), 128, .2f);
            int processed = 0;
            for (int i = 0; i < 128; ++i)
            {
                engine->processBlockForTesting (in, monitor, out);
                if (std::abs (out.getSample (0, 100) - .2f) < .0001f &&
                    std::abs (desk.record().getSample (0, 100) - .1f) < .0001f) ++processed;
                std::this_thread::sleep_for (2667us);
            }
            expectGreaterThan (processed, 100);
            expect (! master.takeFault());
            engine->setStablePluginBuffering (false);
            expectEquals (master.getTotalLatencySamples(), 135);
        }

        beginTest ("Queue saturation must not replay pre-gap audio from a delayed insert");
        {
            GatedEffect gate ("late");
            PluginRack rack;
            rack.prepare (48000, 128);
            expect (rack.applySnapshots ({ slot }, &manager, true));
            Buffer b (2, 128);
            // Force a gap larger than the shared queue, then allow all queued work to drain.
            for (int i = 0; i < 40; ++i)
            {
                fill (b, 0.75f);
                if (i == 0) b.setSample (0, 0, -0.875f);
                else if (i >= 30) fill (b, 0.0f);
                rack.process (b);
                if (i == 0) expect (gate.entered(), "First marker did not enter the effect");
            }
            gate.releaseAndCheck (*this, rack, bridge::depth);
            float ghost = 0.0f;
            for (int i = 0; i < 8; ++i)
            {
                b.clear();
                rack.process (b);
                ghost = std::max (ghost, b.getMagnitude (0, 128));
                std::this_thread::sleep_for (6ms);
            }
            expectEquals (ghost, 0.0f, "A stale delayed sample escaped after a dropped input packet");
            expect (! rack.takeFault());
            for (int i = 0; i < 6; ++i)
            {
                fill (b, 0.25f);
                rack.process (b);
                std::this_thread::sleep_for (6ms);
            }
            expectEquals (b.getSample (1, 20), 0.125f);
        }

        beginTest ("After queue overflow, expired slow packets cannot delay fresh audio");
        {
            GatedEffect gate ("late");
            PluginRack rack;
            rack.prepare (48000, 128);
            rack.setStableBuffering (true);
            expect (rack.applySnapshots ({ slot }, &manager, true));
            Buffer b (2, 128);
            // Each marker costs 75 ms. Saturate the queue and let every old
            // deadline expire. Processing all 16 would leave us dry for >1 s.
            for (int i = 0; i < 40; ++i)
            {
                fill (b, 0.75f);
                b.setSample (0, 0, -0.875f);
                rack.process (b);
                if (i == 0) expect (gate.entered(), "First marker did not enter the effect");
            }
            expect (rack.missedBlocks() > 0);
            gate.releaseAndCheck (*this, rack, bridge::depth);
            bool clean = true;
            for (int i = 0; i < 12; ++i)
            {
                fill (b, 0.25f);
                rack.process (b);
                if (i >= 3)
                    for (int j = 0; j < 128; ++j)
                        clean &= b.getSample (1, j) == 0.125f || b.getSample (1, j) == 0.25f;
                std::this_thread::sleep_for (8ms);
            }
            expect (clean, "Stale audio from before the gap escaped");
            expectEquals (b.getSample (1, 20), 0.125f, "Expired work is still blocking fresh packets");
            expect (! rack.slotFailed (0));
        }

        beginTest ("Expired jobs below queue capacity cannot hold up still-playable packets");
        {
            GatedEffect gate ("late");
            PluginRack rack;
            rack.prepare (48000, 128);
            rack.setStableBuffering (true);
            expect (rack.applySnapshots ({ slot }, &manager, true));
            Buffer b (2, 128);
            // Ten slow packets followed by two useful ones. All twelve fit in
            // the queue. Only the first ten have passed their playback deadline.
            for (int i = 0; i < 12; ++i)
            {
                fill (b, i < 10 ? 0.75f : 0.25f);
                if (i < 10) b.setSample (0, 0, -0.875f);
                rack.process (b);
                if (i == 0) expect (gate.entered(), "First marker did not enter the effect");
            }
            gate.releaseAndCheck (*this, rack, 12);
            b.clear();
            rack.process (b);
            expectEquals (b.getSample (1, 20), 0.125f, "An expired packet delayed the first valid block");
            // A skipped input must not expose the previous delay-line contents.
            expectEquals (b.getSample (1, 0), 0.75f, "A stale wet prefix escaped instead of aligned dry");
            b.clear();
            rack.process (b);
            expectEquals (b.getSample (1, 0), 0.125f);
            expect (! rack.slotFailed (0));
        }

        beginTest ("Skip downstream inserts once a second packet expires during processing");
        {
            GatedEffect gate ("expireChain");
            PluginRack rack;
            rack.prepare (48000, 128);
            rack.setStableBuffering (true);
            expect (rack.applySnapshots ({ slot, slot, slot, slot }, &manager, true));
            Buffer b (2, 128);
            fill (b, 0.75f);
            b.setSample (0, 0, -0.875f);
            rack.process (b);
            expect (gate.entered(), "First marker did not enter the effect");
            for (int i = 1; i <= 3; ++i)
            {
                fill (b, i == 1 ? 0.75f : 0.25f);
                rack.process (b);
            }
            const auto stalled = rack.lateBlocks();
            expect (stalled.processing > 0 && stalled.completed == 0);
            expectEquals (b.getSample (1, 28), 0.75f, "The stalled chain must supply aligned dry audio");
            gate.releaseAndCheck (*this, rack, 4);
            b.clear();
            rack.process (b);
            expectEquals (b.getSample (1, 0), 0.75f, "Discard partial output and mask the delay line");
            expectEquals (b.getSample (1, 28), 0.015625f, "The first valid sample did not pass through all four inserts");
            const auto stats = rack.lateBlocks();
            expect (stats.truncated == 1);
           #if JUCE_MAC
            expect (stats.peakRenderUs >= 70000 && stats.peakBlockCpuUs < stats.peakRenderUs / 2);
            expect (stats.overTwoPeriods >= 1 && stats.cpuOverTwoPeriods == 0);
           #endif
            expect (! rack.slotFailed (0));
        }

        beginTest ("A partially expired packet still supplies its playable suffix");
        {
            GatedEffect gate ("late");
            PluginRack rack;
            rack.prepare (48000, 128);
            rack.setStableBuffering (true);
            expect (rack.applySnapshots ({ slot }, &manager, true));
            Buffer b (2, 128);
            for (int i = 0; i < 8; ++i)
            {
                fill (b, i < 6 ? 0.75f : 0.25f);
                if (i < 6) b.setSample (0, 0, -0.875f);
                rack.process (b);
                if (i == 0) expect (gate.entered(), "First marker did not enter the effect");
            }
            // Advance halfway into the seventh packet before the worker catches up.
            Buffer half (2, 64);
            half.clear();
            rack.process (half);
            gate.releaseAndCheck (*this, rack, 9);
            half.clear();
            rack.process (half);
            expectEquals (half.getSample (1, 0), 0.125f);
            expectEquals (half.getSample (1, 63), 0.125f);
            expect (! rack.slotFailed (0));
        }

        beginTest ("A saturated short-block queue keeps packets still inside the delay window");
        {
            GatedEffect gate ("late");
            PluginRack rack;
            rack.prepare (48000, 512);
            rack.setStableBuffering (true);
            expect (rack.applySnapshots ({ slot }, &manager, true));
            Buffer b (2, 32);
            // Fill 16 packets but stay inside the 1024-frame transport delay.
            // The first 512 frames are all still useful despite the input gap.
            for (int i = 0; i < 24; ++i)
            {
                fill (b, 0.5f);
                if (! i) b.setSample (0, 0, -0.875f);
                rack.process (b);
                if (i == 0) expect (gate.entered(), "First marker did not enter the effect");
            }
            gate.releaseAndCheck (*this, rack, bridge::depth);
            int processed = 0;
            for (int i = 24; i < 48; ++i)
            {
                b.clear();
                rack.process (b);
                if (i >= 32 && b.getSample (1, 20) == 0.25f) ++processed;
            }
            expectEquals (processed, 16);
        }

        beginTest ("Short callbacks do not starve a healthy double-buffered rack");
        {
            PluginRack rack;
            rack.prepare (48000, 512);
            rack.setStableBuffering (true);
            expect (rack.applySnapshots ({ slot }, &manager, true));
            Buffer b (2, 32);
            int wet = 0;
            for (int i = 0; i < 160; ++i)
            {
                fill (b, 0.25f);
                rack.process (b);
                if (i >= 40 && b.getSample (1, 20) == 0.125f) ++wet;
                std::this_thread::sleep_for (1ms);
            }
            expect (wet > 115, juce::String (wet) + " of 120 short blocks received effects");
        }

        beginTest ("Partial callbacks, low latency tap, state recall and transport delay");
        {
            PluginRack rack;
            rack.prepare (48000, 128);
            expect (rack.applySnapshots ({ slot }, &manager, true));
            const auto id = rack.workerProcessId();
            expect (id > 0);
            expectEquals (rack.getTotalLatencySamples(), 135);
            int t = 0;
            bool matches = true;
            for (int n : { 17, 64, 89, 128, 55, 23, 1, 128, 128, 17, 64, 89, 128 })
            {
                Buffer b (2, n), cue (2, n);
                fill (b, 0.5f);
                expect (rack.process (b, &cue));
                for (int i = 0; i < n; ++i)
                    matches &= cue.getSample (0, i) == 0.5f && juce::approximatelyEqual (b.getSample (1, i), t++ < 135 ? 0.0f : 0.25f);
                std::this_thread::sleep_for (10ms);
            }
            expect (matches, "sample timeline mismatch");
            auto saved = rack.captureSnapshots();
            expect (saved[0].stateBase64.isNotEmpty());
            auto bad = saved;
            bad[0].stateBase64 = "!!";
            expect (! rack.applySnapshots (bad, &manager, true));
            expectEquals (rack.workerProcessId(), id);
            expect (rack.moveSlot (0, 2));
            expect (rack.isSlotOccupied (2) && ! rack.isSlotOccupied (0));
            rack.setSlotBypassed (2, true);
            expect (eventually ([&] { return rack.getTotalLatencySamples() == 128; }));
            expect (rack.restoreSlotState (2, saved[0].stateBase64));
            rack.setSlotBypassed (2, false);
            rack.prepare (44100, 64);
            expect (eventually ([&] { return rack.getTotalLatencySamples() == 71; }));
            rack.clearSlot (2);
            expectEquals (rack.workerProcessId(), 0);
            expectEquals (rack.getTotalLatencySamples(), 0);
        }

        beginTest ("Combined tuning and insert latency cannot silently exceed the PDC budget");
        {
            PluginRack rack;
            rack.prepare (48000, 128);
            expect (rack.applySnapshots ({ slot }, &manager, true));
            Buffer b (2, 128);
            fill (b, 0.25f);
            rack.process (b, nullptr, 96);
            expectEquals (b.getSample (0, 96), 0.25f);
            expectEquals (rack.getTotalLatencySamples(), 96);
            expect (eventually ([&] { return rack.slotFailed (0) && ! rack.workerProcessId(); }));
            rack.prepare (44100, 64);
            expect (rack.slotFailed (0) && ! rack.workerProcessId());
            expectEquals (rack.getTotalLatencySamples(), 71);
        }

        beginTest ("Slow control-thread state capture cannot stall the worker render loop");
        {
            FixtureMode mode ("slowState");
            PluginRack rack;
            rack.prepare (48000, 128);
            expect (rack.applySnapshots ({ slot }, &manager, true));
            Buffer b (2, 128);
            std::thread snapshot ([&] { rack.captureSnapshots(); });
            int live = 0;
            for (int i = 0; i < 60; ++i)
            {
                fill (b, 0.25f);
                rack.process (b);
                if (b.getSample (0, 20) == 0.125f) ++live;
                std::this_thread::sleep_for (4ms);
            }
            snapshot.join();
            expect (live > 50, juce::String (live) + " of 60 callbacks had processed audio");
            expect (rack.takeSnapshotError() && ! rack.takeFault());
        }

        beginTest ("Editing a failed rack must not relaunch the crashed plug-in until explicit retry");
        {
            PluginRack rack;
            rack.prepare (48000, 128);
            {
                FixtureMode mode ("exit");
                expect (rack.applySnapshots ({ slot, slot }, &manager, true));
            }
            const auto states = rack.captureSnapshots();
            Buffer b (2, 128);
            fill (b, -0.875f);
            rack.process (b);
            expect (eventually ([&] { return rack.slotFailed (0) && ! rack.workerProcessId(); }));
            expect (rack.moveSlot (0, 3));
            expect (! rack.workerProcessId() && rack.slotFailed (3), "Reordering relaunched the failed rack");
            rack.clearSlot (1);
            expect (! rack.workerProcessId() && rack.slotFailed (3), "Removal relaunched the failed rack");
            expect (! rack.isSlotOccupied (1) && rack.isSlotOccupied (3));
            expectEquals (rack.captureSnapshots()[3].stateBase64, states[0].stateBase64);
            rack.setSlotBypassed (3, false);
            expect (rack.workerProcessId() > 0 && ! rack.slotFailed (3));
            expectEquals (rack.getTotalLatencySamples(), 135);
        }

        beginTest ("A pending insert cannot silently resurrect a rack that failed during load");
        {
            PluginRack rack;
            rack.prepare (48000, 128);
            {
                FixtureMode mode ("exit");
                expect (rack.applySnapshots ({ slot }, &manager, true));
            }
            const auto type = list.getTypeForIdentifierString (slot.identifierString);
            if (! type) { expect (false); return; }
            bool finished = false, published = false;
            rack.insertAsync (1, *type, [] { return true; }, [&] (bool ok) { published = ok; finished = true; });
            Buffer b (2, 128);
            fill (b, -0.875f);
            rack.process (b);
            expect (eventually ([&] { return rack.slotFailed (0); }));
            expect (eventually ([&] { juce::Timer::callPendingTimersSynchronously(); return finished; }));
            expect (! published && rack.slotFailed (0) && ! rack.isSlotOccupied (1));
        }

        beginTest ("Repeated crashes recover the saved gain and preserve intentional bypass");
        {
            FixtureMode mode ("stateExit");
            PluginRack rack;
            rack.prepare (48000, 128);
            auto disabled = slot;
            disabled.bypassed = true;
            expect (rack.applySnapshots ({ slot, disabled }, &manager, true));
            Buffer b (2, 128);
            fill (b, -0.625f);
            rack.process (b);
            std::this_thread::sleep_for (40ms);
            const auto saved = rack.captureSnapshots();
            expect (saved[0].stateBase64.isNotEmpty());
            for (int attempt = 0; attempt < 4; ++attempt)
            {
                const auto pid = rack.workerProcessId();
                fill (b, -0.875f);
                rack.process (b);
                expect (eventually ([&] { return rack.slotFailed (0) && ! rack.workerProcessId(); }));
                expect (rack.takeFault());
                expectEquals (rack.captureSnapshots()[0].stateBase64, saved[0].stateBase64);
                rack.setSlotBypassed (0, false);
                expect (rack.workerProcessId() > 0 && rack.workerProcessId() != pid);
                expect (rack.isSlotBypassed (1) && ! rack.isSlotBypassed (0));
                int processed = 0;
                for (int i = 0; i < 24; ++i)
                {
                    fill (b, 0.5f);
                    rack.process (b);
                    if (i >= 10 && b.getSample (1, 80) == 0.125f) ++processed;
                    std::this_thread::sleep_for (5ms);
                }
                expect (processed >= 12, "Restored gain was not applied to the actual output");
            }
        }

        beginTest ("Offline render waits for real samples and fails on worker exit");
        {
            FixtureMode mode ("exit");
            PluginRack offline;
            offline.setOffline();
            offline.prepare (48000, 2048);
            expect (offline.applySnapshots ({ slot }, &manager, true));
            expectEquals (offline.getTotalLatencySamples(), 7);
            Buffer b (2, 2048);
            for (int i = 0; i < 32; ++i)
            {
                fill (b, 0.25f);
                expect (offline.processOffline (b));
                expectEquals (b.getSample (0, 8), 0.125f);
            }
            fill (b, -0.875f);
            expect (! offline.processOffline (b));
        }

        beginTest ("Editor crash is contained");
        {
            FixtureMode mode ("editor");
            PluginRack rack;
            expect (rack.applySnapshots ({ slot }, &manager, true));
            rack.openEditorWindow (0);
            expect (eventually ([&] { return rack.slotFailed (0); }));
        }

        beginTest ("Stalled editor is reaped even with no audio callbacks");
        {
            FixtureMode mode ("frozenUi");
            PluginRack rack;
            expect (rack.applySnapshots ({ slot }, &manager, true));
            rack.openEditorWindow (0);
            expect (eventually ([&] { return rack.slotFailed (0) && ! rack.workerProcessId(); }));
        }

        MixConsole desk;
        desk.prepare (48000, 128);
        auto& healthy = desk.rack (1);
        expect (healthy.applySnapshots ({ slot }, &manager, true));
        const int other = healthy.workerProcessId();
        for (const char* injection : { "exit", "hang", "busy", "late" })
        {
            beginTest ("Aligned fallback, continuous WAVs and independent console channel / " + juce::String (injection));
            PluginRack rack;
            rack.prepare (48000, 128);
            {
                FixtureMode mode (injection);
                expect (rack.applySnapshots ({ slot }, &manager, true));
            }
            const int original = rack.workerProcessId();
            expect (original > 0 && original != other);
            const auto root = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (juce::Uuid().toString());
            MultiStemRecorder recorder;
            recorder.prepare (48000, 128);
            expect (recorder.startRecording (root, { true, true, true }, rack.getTotalLatencySamples()));
            Buffer b (2, 128), dry (2, 128), mix (2, 128);
            bool aligned = true;
            int live = 0;
            const auto start = Clock::now();
            for (int i = 0; i < 48; ++i)
            {
                fill (dry, static_cast<float> (i + 1) / 128.0f);
                if (i == 4) dry.setSample (0, 0, -0.875f);
                b.makeCopyOf (dry);
                rack.process (b);
                fill (mix, 0.5f);
                healthy.process (mix);
                if (mix.getSample (0, 10) == 0.25f) ++live;
                recorder.pushAudioBlock (dry, b, mix, rack.getTotalLatencySamples());
                if (i >= 5 && (juce::String (injection) != "late" || i < 8))
                    for (int j = 0; j < 128; ++j)
                        aligned &= juce::approximatelyEqual (b.getSample (1, j), static_cast<float> (i - (j < 7 ? 1 : 0)) / 128.0f);
                std::this_thread::sleep_for (4ms);
            }
            expect (Clock::now() - start < 2s, "audio callbacks stalled");
            recorder.stopRecording();
            expect (aligned);
            if (juce::String (injection) != "exit") expect (rack.missedBlocks() > 0);
            if (juce::String (injection) == "busy" || juce::String (injection) == "hang")
            {
                const auto late = rack.lateBlocks();
                expect (late.processing > 0, "A stuck render was not identified");
                expect (late.queued > 0, "Blocks waiting behind a stuck render were not identified");
            }
            expect (live > 30 && healthy.workerProcessId() == other && ! healthy.takeFault());
            expect (! recorder.hasWriteError() && recorder.getDroppedSamples() == 0);
            for (auto* name : { "voxrack_dry.wav", "voxrack_wet.wav", "voxrack_mix.wav" })
            {
                juce::WavAudioFormat wav;
                auto file = recorder.getLastRecordingDirectory().getChildFile (name);
                std::unique_ptr<juce::AudioFormatReader> r (wav.createReaderFor (file.createInputStream().release(), true));
                expect (r && r->lengthInSamples == 48 * 128);
            }
            root.deleteRecursively();
            if (juce::String (injection) == "late")
            {
                expect (! rack.slotFailed (0));
                expectEquals (b.getSample (1, 10), 47.0f / 256);
                continue;
            }
            expect (eventually ([&] { return rack.slotFailed (0) && rack.workerProcessId() == 0; }));
            expect (rack.takeFault() && ! rack.takeFault());
            const auto misses = rack.missedBlocks();
            for (int i = 0; i < 8; ++i) rack.process (b);
            expect (rack.missedBlocks() == misses, "Latched failure is not a new deadline miss");
            expect (rack.isSlotBypassed (0));
            expectEquals (rack.getTotalLatencySamples(), 135);
            rack.setSlotBypassed (0, false);
            expect (rack.workerProcessId() > 0 && rack.workerProcessId() != original && ! rack.slotFailed (0));
        }
    }
};
static PluginIsolationTests tests;
} // namespace

namespace {
struct TempTake
{
    const juce::File root = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (juce::Uuid().toString());
    ~TempTake() { root.deleteRecursively(); }
};

PluginSlotSnapshot scanFixture (PluginManager& manager)
{
    juce::OwnedArray<juce::PluginDescription> found;
    for (auto* format : manager.getFormatManager().getFormats())
        if (format->getName() == "VST3")
            manager.getKnownPlugins().scanAndAddFile (juce::String::fromUTF8 (VR_TEST_EFFECT), false, found, *format);
    if (found.isEmpty()) return {};
    return { found[0]->createIdentifierString(), found[0]->name, false, {} };
}

class RecoveryTests final : public juce::UnitTest
{
public:
    RecoveryTests() : UnitTest ("Rack recovery", "Recovery") {}
    void runTest() override
    {
        beginTest ("Failure during the publish check must cancel an asynchronous insert");
        PluginManager manager;
        const auto slot = scanFixture (manager);
        const auto type = manager.getKnownPlugins().getTypeForIdentifierString (slot.identifierString);
        if (! type) { expect (false); return; }
        PluginRack rack;
        rack.setStableBuffering (true);
        rack.prepare (48000, 128);
        {
            FixtureMode mode ("exit");
            if (! rack.applySnapshots ({ slot }, &manager, true)) { expect (false); return; }
        }
        const int original = rack.workerProcessId();
        const auto saved = rack.captureSnapshots()[0].stateBase64;
        expect (saved.isNotEmpty());
        bool checked = false, finished = false, published = false;
        rack.insertAsync (1, *type, [&]
        {
            Buffer b (2, 128);
            fill (b, -0.875f);
            rack.process (b);
            checked = eventually ([&] { return rack.slotFailed (0) && ! rack.workerProcessId(); });
            return true;
        }, [&] (bool ok) { published = ok; finished = true; });
        expect (eventually ([&] { juce::Timer::callPendingTimersSynchronously(); return finished; }));
        expect (checked && ! published && rack.slotFailed (0) && ! rack.isSlotOccupied (1));
        expect (rack.takeFault());
        expect (! rack.restoreSlotState (0, saved), "A/B restore must not retry a failed worker");
        expect (rack.slotFailed (0) && ! rack.workerProcessId());
        rack.setSlotBypassed (0, false);
        expect (rack.workerProcessId() > 0 && rack.workerProcessId() != original && ! rack.slotFailed (0));
        expectEquals (rack.getTotalLatencySamples(), 263);
        // Step past the 20 ms swap fade with ample time between individual
        // packets. Check actual wet audio, not just the process identifier.
        Buffer audio (2, 128);
        for (int i = 0; i < 9; ++i)
        {
            fill (audio, 0.25f);
            rack.process (audio);
            if (i != 8) std::this_thread::sleep_for (10ms);
        }
        expectEquals (audio.getSample (1, 64), 0.125f);

        beginTest ("An insert requested during publication supersedes the older candidate");
        bool firstDone = false, secondDone = false, firstOk = false, secondOk = false;
        rack.insertAsync (1, *type, [&]
        {
            rack.insertAsync (2, *type, [] { return true; },
                              [&] (bool ok) { secondOk = ok; secondDone = true; });
            return true;
        }, [&] (bool ok) { firstOk = ok; firstDone = true; });
        expect (eventually ([&] { juce::Timer::callPendingTimersSynchronously(); return firstDone && secondDone; }));
        expect (! firstOk && secondOk && rack.isSlotOccupied (0) && ! rack.isSlotOccupied (1) && rack.isSlotOccupied (2));

        beginTest ("Changing pipeline length keeps the pending insert but cannot revive a stale edit");
        bool loaded = false;
        finished = false;
        rack.insertAsync (1, *type, [] { return true; }, [&] (bool ok) { loaded = ok; finished = true; });
        rack.setStableBuffering (false);
        expect (eventually ([&] { juce::Timer::callPendingTimersSynchronously(); return finished; }));
        expect (loaded && rack.isSlotOccupied (1));
        expectEquals (rack.getTotalLatencySamples(), 128 + 3 * 7);
        finished = false;
        rack.insertAsync (3, *type, [] { return true; }, [&] (bool ok) { loaded = ok; finished = true; });
        rack.setSlotBypassed (0, true);
        rack.setStableBuffering (true);
        expect (eventually ([&] { juce::Timer::callPendingTimersSynchronously(); return finished; }));
        expect (! loaded && ! rack.isSlotOccupied (3) && rack.isSlotBypassed (0));

        beginTest ("A first insert uses the buffering selected during its publish check");
        PluginRack fresh;
        fresh.prepare (48000, 128);
        finished = false;
        fresh.insertAsync (0, *type, [&] { fresh.setStableBuffering (true); return true; },
                           [&] (bool ok) { loaded = ok; finished = true; });
        expect (eventually ([&] { juce::Timer::callPendingTimersSynchronously(); return finished; }));
        expect (loaded);
        expectEquals (fresh.getTotalLatencySamples(), 263);

        beginTest ("Two inserts before the timer fires each deliver one completion");
        int rejected = 0, accepted = 0, unexpected = 0;
        fresh.insertAsync (1, *type, [] { return true; }, [&] (bool ok) { ++(ok ? unexpected : rejected); });
        fresh.insertAsync (2, *type, [] { return true; }, [&] (bool ok) { ++(ok ? accepted : unexpected); });
        expect (eventually ([&] { juce::Timer::callPendingTimersSynchronously(); return accepted > 0; }));
        expect (rejected == 1 && accepted == 1 && unexpected == 0);
        expect (! fresh.isSlotOccupied (1) && fresh.isSlotOccupied (2));

        beginTest ("A newer failed load cannot let an older insert publish after re-entry");
        {
            PluginRack nested;
            nested.prepare (48000, 128);
            bool oldDone = false, oldOk = false, newDone = false, newOk = false;
            nested.insertAsync (0, *type, [&]
            {
                // The newer candidate exits in its constructor. Run its
                // completion before the older UI check returns.
                FixtureMode crash ("scan");
                nested.insertAsync (1, *type, [] { return true; },
                                    [&] (bool ok) { newOk = ok; newDone = true; });
                return eventually ([&] { juce::Timer::callPendingTimersSynchronously(); return newDone; });
            }, [&] (bool ok) { oldOk = ok; oldDone = true; });
            expect (eventually ([&] { juce::Timer::callPendingTimersSynchronously(); return oldDone; }));
            expect (newDone && ! newOk && ! oldOk && ! nested.workerProcessId());
        }

        beginTest ("Repeating a bypass setting must not discard an otherwise valid insert");
        finished = false;
        fresh.insertAsync (1, *type, [] { return true; }, [&] (bool ok) { loaded = ok; finished = true; });
        fresh.setSlotBypassed (0, false);
        expect (eventually ([&] { juce::Timer::callPendingTimersSynchronously(); return finished; }));
        expect (loaded && fresh.isSlotOccupied (1));

        beginTest ("Removing the rack during its UI check cannot publish a detached worker");
        {
            auto removed = std::make_unique<PluginRack>();
            removed->prepare (48000, 128);
            bool installed = false;
            removed->insertAsync (0, *type, [&] { removed.reset(); return true; },
                                  [&] (bool ok) { installed = ok; });
            expect (eventually ([&] { juce::Timer::callPendingTimersSynchronously(); return ! removed; }));
            expect (! installed);
        }

        beginTest ("Worker exit during snapshot wakes the caller and permits an explicit retry");
        {
            PluginRack saving;
            saving.setOffline();
            saving.prepare (48000, 128);
            {
                FixtureMode failure ("snapshotExit");
                if (! saving.applySnapshots ({ slot }, &manager, true)) { expect (false); return; }
            }
            // VST3 can request state while opening. Arm the exit only after
            // one acknowledged marker, then request the actual snapshot.
            Buffer marker (2, 128);
            fill (marker, -0.625f);
            expect (saving.processOffline (marker));
            const auto state = saving.captureSnapshots();
            expect (saving.slotFailed (0) && state[0].bypassed);
            expect (saving.takeSnapshotError() && saving.takeFault());
            saving.setStableBuffering (true);
            saving.setSlotBypassed (0, false);
            expect (! saving.slotFailed (0) && saving.workerProcessId() > 0);
            expectEquals (saving.getTotalLatencySamples(), 263);
            expect (saving.captureSnapshots()[0].stateBase64.isNotEmpty());
        }

        beginTest ("Ordered 128-frame packets across wrap leave no delay history in a rebuilt worker");
        {
            PluginRack ordered;
            ordered.setOffline();
            ordered.prepare (48000, 128);
            if (! ordered.applySnapshots ({ slot }, &manager, true)) { expect (false); return; }
            const auto pid = ordered.workerProcessId();
            Buffer packet (2, 128);
            // One packet at a time. The fixture delays seven samples, then
            // halves the level, making the boundary between packets visible.
            for (int i = 0; i <= bridge::depth; ++i)
            {
                fill (packet, static_cast<float> (i + 1) / 32);
                expect (ordered.processOffline (packet));
                expectEquals (packet.getSample (0, 6), static_cast<float> (i) / 64);
                expectEquals (packet.getSample (0, 7), static_cast<float> (i + 1) / 64);
            }
            ordered.prepare (44100, 128);
            expect (eventually ([&] { return ordered.getTotalLatencySamples() == 7; }));
            expect (ordered.workerProcessId() > 0 && ordered.workerProcessId() != pid);
            fill (packet, 0.25f);
            expect (ordered.processOffline (packet));
            expectEquals (packet.getSample (1, 6), 0.0f);
            expectEquals (packet.getSample (1, 7), 0.125f);
        }

        beginTest ("A device rebuild cancels an obsolete insert without waiting for its slow startup");
        PluginRack obsolete;
        obsolete.prepare (48000, 128);
        FixtureMode slow ("slowStart");
        finished = false;
        bool consulted = false;
        obsolete.insertAsync (0, *type, [&] { consulted = true; return true; },
                              [&] (bool ok) { loaded = ok; finished = true; });
        obsolete.prepare (44100, 128);
        const auto start = Clock::now();
        expect (eventually ([&] { juce::Timer::callPendingTimersSynchronously(); return finished; }));
        expect (! consulted && ! loaded && ! obsolete.workerProcessId());
        expect (Clock::now() - start < 1s, "Waited for an incompatible worker to finish opening");
    }
};
static RecoveryTests recoveryTests;
}

// Opt-in accelerated 4h10m run. Use the offline IPC path for determinism and
// the live recorder (including its writer thread, FIFO, PDC and header flushes).
int runLongRecording();
int runLongRecording()
{
    constexpr int block = 8192, frames = 720000000;
    TempTake tmp;
    if (tmp.root.getParentDirectory().getBytesFreeOnVolume() < 16000000000LL) return 2;
    PluginManager manager;
    const auto slot = scanFixture (manager);
    PluginRack rack;
    rack.setOffline();
    rack.prepare (48000, block);
    if (slot.identifierString.isEmpty() || ! rack.applySnapshots ({ slot }, &manager, true)) return 3;
    MultiStemRecorder writer;
    writer.prepare (48000, block);
    if (! writer.startRecording (tmp.root, { true, true, true }, rack.getTotalLatencySamples())) return 4;
    const auto take = writer.getLastRecordingDirectory();
    const auto last = take.getChildFile ("voxrack_mix.wav");
    Buffer dry (2, block), wet (2, block), mix (2, block);
    const auto sample = [] (int t, int ch)
    {
        return static_cast<float> ((static_cast<unsigned> (t) * 17u + static_cast<unsigned> (ch) * 11u) % 997u) / 2048.0f;
    };
    for (int pos = 0; pos < frames; pos += block)
    {
        const int n = std::min (block, frames - pos);
        Buffer d (dry.getArrayOfWritePointers(), 2, n), w (wet.getArrayOfWritePointers(), 2, n);
        Buffer m (mix.getArrayOfWritePointers(), 2, n);
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < n; ++i)
                d.setSample (ch, i, sample (pos + i, ch));
        for (int ch = 0; ch < 2; ++ch) w.copyFrom (ch, 0, d, ch, 0, n);
        if (! rack.processOffline (w)) return 5;
        for (int ch = 0; ch < 2; ++ch) m.copyFrom (ch, 0, w.getReadPointer (ch), n, -1.0f);
        const auto deadline = Clock::now() + 10s;
        while (last.getSize() < (pos - 65536LL) * 6)
        {
            if (Clock::now() > deadline || writer.hasWriteError()) return 6;
            std::this_thread::sleep_for (250us);
        }
        writer.pushAudioBlock (d, w, m);
        if (pos % (block * 16384) == 0) std::cout << "Written frames " << pos << std::endl;
    }
    writer.stopRecording();
    if (writer.hasWriteError() || writer.getDroppedSamples() || rack.takeFault()) return 7;
    juce::WavAudioFormat wav;
    for (const auto* name : { "voxrack_dry.wav", "voxrack_wet.wav", "voxrack_mix.wav" })
    {
        const auto file = take.getChildFile (name);
        std::unique_ptr<juce::AudioFormatReader> r (wav.createReaderFor (file.createInputStream().release(), true));
        if (! r || r->lengthInSamples != frames || r->numChannels != 2 || r->bitsPerSample != 24) return 8;
        const float gain = file == last ? -0.5f : file.getFileName().contains ("wet") ? 0.5f : 1.0f;
        for (int pos = 0; pos < frames; pos += block)
        {
            const int n = std::min (block, frames - pos);
            if (! r->read (&dry, 0, n, pos, true, true)) return 9;
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < n; ++i)
                {
                    const int t = pos + i - 7;
                    if (std::abs (dry.getSample (ch, i) - (t < 0 ? 0.0f : sample (t, ch) * gain)) > 2.e-7f)
                    {
                        std::cerr << name << " mismatched frame " << pos + i << std::endl;
                        return 10;
                    }
                }
        }
        std::cout << name << " exact timeline, " << file.getSize() << " bytes, " << r->lengthInSamples << " frames" << std::endl;
    }
    return 0;
}

// Explicit opt-in. Exercise the actual vocal chain, console, PDC and recorder
// with independent test VST3s. Do not open the user's device or preset library.
int runIsolationStress (int seconds, bool realtime);
int runIsolationStress (int seconds, bool realtime)
{
    if (seconds < 6 || seconds > 600) return 1;
    constexpr int count = 12, block = 128, rate = 48000, fps = rate / block;
    constexpr int pipeline = 2 * block, delay = pipeline + 4 * 7;
    const int callbacks = fps * seconds;
    TempTake tmp;
    PluginManager manager;
    const auto effect = scanFixture (manager);
    if (effect.identifierString.isEmpty()) return 2;
    auto engine = std::make_unique<VoxRackEngine>();
    engine->prepareForTesting (rate, block);
    engine->setStablePluginBuffering (true);
    auto& desk = engine->console();
    MixPlan plan;
    for (int i = 1; i < count; ++i)
        if (plan.add (MixPlan::mic) != i + 3) return 3;
    desk.setPlan (plan);
    PluginRack* racks[count] { &engine->getPluginRack() };
    for (int i = 1; i < count; ++i) racks[i] = &desk.rack (i + 3);
    for (int i = 0; i < count; ++i)
    {
        FixtureMode mode (i == 0 ? "loadExit" : i == 1 ? "loadHang" : "load");
        if (! racks[i]->applySnapshots (std::vector<PluginSlotSnapshot> (4, effect), &manager, true)
            || racks[i]->getTotalLatencySamples() != delay) return 4;
    }
    auto& writer = engine->getRecorder();
    if (! writer.startRecording (tmp.root, { true, true, true }, delay)) return 5;
    const auto take = writer.getLastRecordingDirectory();
    const int crash = callbacks / 2;
    // Before the first nonzero input reaches the output, silence matches
    // both gain hypotheses. The packet with the crash never supplies wet.
    const int wetEnd = crash * block + pipeline;
    const int eligibleSamples = 2 * (wetEnd - delay);
    auto voice = [crash] (int sample)
    {
        if (sample < 0) return 0.0f;
        if (sample == crash * block) return -0.875f;
        return static_cast<float> (1 + sample % 251) / 1024.0f;
    };
    Buffer in (count, block), cue (2, block), out (2, block), stream (2, callbacks * block);
    struct Timing
    {
        double startUs, cpuUs;
        int queued;
        uint64_t late;
    };
    std::vector<Timing> timings (static_cast<size_t> (callbacks));
    std::vector<double> durations (static_cast<size_t> (callbacks));
    auto threadUs = [] () -> double
    {
       #if JUCE_MAC
        return static_cast<double> (clock_gettime_nsec_np (CLOCK_THREAD_CPUTIME_ID)) / 1000.0;
       #else
        return 0;
       #endif
    };
    std::cout << "Starting " << seconds << "s, 48 kHz, 128 frames, 12 racks x 4 VST3" << std::endl;
    stream.clear();
    // Align independent drivers to the same first callback for contention
    // tests. Use wall time just for rendezvous, never for periodic scheduling.
    const auto epochUs = juce::SystemStats::getEnvironmentVariable ("VOXRACK_TEST_START_US", "0").getLargeIntValue();
    const auto target = std::chrono::system_clock::time_point (std::chrono::microseconds (epochUs));
    const auto until = target - std::chrono::system_clock::now();
    if (epochUs && (until <= 0s || until > 30s)) return 15;
    const auto first = Clock::now() + std::chrono::duration_cast<Clock::duration> (until);
    auto render = [&]
    {
        if (epochUs) std::this_thread::sleep_until (first);
        const auto start = epochUs ? first : Clock::now();
        for (int i = 0; i < callbacks; ++i)
        {
            for (int j = 0; j < block; ++j) in.setSample (0, j, voice (i * block + j));
            for (int c = 1; c < count; ++c) std::fill_n (in.getWritePointer (c), block, 0.00390625f);
            if (i == crash) in.setSample (1, 0, -0.875f);
            const auto cpu = threadUs();
            const auto before = Clock::now();
            engine->processBlockForTesting (in, cue, out);
            durations[static_cast<size_t> (i)] = std::chrono::duration<double, std::micro> (Clock::now() - before).count();
            auto& t = timings[static_cast<size_t> (i)];
            t.cpuUs = threadUs() - cpu;
            t.startUs = std::chrono::duration<double, std::micro> (before - start).count();
            t.queued = writer.getQueuedFrames();
            // The diagnostic getter takes the control lock. Keep it off the
            // realtime driver and collect totals after the loop in both cases.
            if (! realtime)
                for (int r = 2; r < count; ++r) t.late += racks[r]->missedBlocks();
            for (int c = 0; c < 2; ++c) stream.copyFrom (c, i * block, out, c, 0, block);
            if (! realtime && (i + 1) % (fps * 30) == 0) std::cout << "Elapsed audio " << (i + 1) / fps << "s" << std::endl;
            std::this_thread::sleep_until (start + std::chrono::nanoseconds ((i + 1) * 1000000000LL / fps));
        }
    };
   #if JUCE_MAC
    test::RenderProbe probe;
    if (juce::SystemStats::getEnvironmentVariable ("VOXRACK_TEST_TRACE", {}) == "1")
    {
        for (int i = 2; i < count; ++i) probe.add (i, *racks[i]);
        probe.start (rate);
    }
   #endif
    if (realtime)
    {
        struct Driver final : juce::Thread
        {
            explicit Driver (std::function<void()> f) : Thread ("VoxRack test audio"), callback (std::move (f)) {}
            void run() override { callback(); }
            std::function<void()> callback;
        };
        Driver driver (render);
        const auto options = juce::Thread::RealtimeOptions().withPeriodHz (fps)
            .withProcessingTimeMs (0.4).withApproximateAudioProcessingTime (block, rate);
        if (! driver.startRealtimeThread (options)) return 14;
        std::cout << "Realtime test thread started" << std::endl;
        driver.waitForThreadToExit (-1);
    }
    else
    {
        render();
    }
    writer.stopRecording();
   #if JUCE_MAC
    probe.report();
   #endif
    constexpr double periodUs = 1.e6 / fps;
    int peakQueued = 0, lateStarts = 0, lateFinishes = 0, events = 0;
    double maxSlip = 0, maxCpu = 0;
    uint64_t compressed = 0;
    for (size_t i = 0; i < timings.size(); ++i)
    {
        const auto& t = timings[i];
        const auto slip = t.startUs - static_cast<double> (i) * periodUs;
        const auto elapsed = i >= 2 ? t.startUs - timings[i - 2].startUs : 2 * periodUs;
        const auto misses = t.late - (i ? timings[i - 1].late : 0);
        if (elapsed < periodUs) compressed += misses;
        if (slip > periodUs) ++lateStarts;
        if (slip + durations[i] > periodUs) ++lateFinishes;
        peakQueued = std::max (peakQueued, t.queued);
        maxSlip = std::max (maxSlip, slip);
        maxCpu = std::max (maxCpu, t.cpuUs);
        if ((misses || durations[i] > periodUs) && ++events <= 16)
            std::cout << "Block " << i << " start slip us=" << slip << " two-block interval us=" << elapsed
                      << " wall us=" << durations[i] << " thread us=" << t.cpuUs << " queued frames=" << t.queued
                      << " new misses=" << misses << std::endl;
    }
    std::cout << "Max start slip us=" << maxSlip << " late starts=" << lateStarts << " late finishes=" << lateFinishes
              << " max thread us=" << maxCpu << " peak queued frames=" << peakQueued << std::endl;
    if (! realtime) std::cout << "Misses with less than one period for two blocks=" << compressed << std::endl;
    std::sort (durations.begin(), durations.end());
    std::cout << "Callback us p99=" << durations[durations.size() * 99 / 100] << " max=" << durations.back()
              << " over budget=" << std::count_if (durations.begin(), durations.end(), [] (double v) { return v > 1.e6 / fps; })
              << " dropped frames=" << writer.getDroppedSamples() << std::endl;
    if (writer.hasWriteError() || writer.getDroppedSamples()) return 6;
    PluginRack::LateBlocks late;
    for (int i = 0; i < count; ++i)
    {
        if (racks[i]->slotFailed (0) != (i < 2) || racks[i]->getTotalLatencySamples() != delay) return 7;
        if (i >= 2)
        {
            const auto stats = racks[i]->lateBlocks();
            late.queued += stats.queued;
            late.processing += stats.processing;
            late.gap += stats.gap;
            std::cout << "Rack " << i << " queued=" << stats.queued << " processing=" << stats.processing
                      << " gap=" << stats.gap << " staggered=" << stats.staggered
                      << " scheduled wakes=" << stats.scheduledWakes
                      << " peak queue us=" << stats.peakQueueUs << " peak render us=" << stats.peakRenderUs
                      << " same block CPU us=" << stats.peakBlockCpuUs << " over two periods=" << stats.overTwoPeriods
                      << " CPU over=" << stats.cpuOverTwoPeriods << " truncated=" << stats.truncated << std::endl;
        }
    }
    const auto missed = late.total();
    std::cout << "Healthy rack misses " << missed << " / " << (count - 2) * callbacks
              << " queued=" << late.queued << " processing=" << late.processing << " gap=" << late.gap << std::endl;
    for (int i = 0; i < 2; ++i)
    {
        racks[i]->setSlotBypassed (0, false);
        if (racks[i]->slotFailed (0) || ! racks[i]->workerProcessId()) return 8;
    }
    for (int j = 0; j < 24; ++j)
    {
        fill (out, 0.25f);
        fill (cue, 0.25f);
        racks[0]->process (out);
        racks[1]->process (cue);
        std::this_thread::sleep_for (5ms);
    }
    if (out.getSample (0, 100) != 0.015625f || cue.getSample (0, 100) != 0.015625f) return 9;
    engine.reset();

    juce::WavAudioFormat wav;
    int kind = 0;
    for (const auto* name : { "voxrack_dry.wav", "voxrack_wet.wav", "voxrack_mix.wav" })
    {
        std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (take.getChildFile (name).createInputStream().release(), true));
        if (! reader || reader->lengthInSamples != callbacks * block) return 10;
        int mismatches = 0, processed = 0;
        Buffer recorded (2, 8192);
        for (int pos = 0; pos < callbacks * block; pos += 8192)
        {
            const int n = std::min (8192, callbacks * block - pos);
            if (! reader->read (&recorded, 0, n, pos, true, true)) return 11;
            for (int c = 0; c < 2; ++c)
                for (int j = 0; j < n; ++j)
                {
                    const int t = pos + j;
                    const auto x = recorded.getSample (c, j);
                    const float dry = voice (t - delay);
                    const float expected = kind == 2 ? stream.getSample (c, t) : dry;
                    const bool wet = kind == 1 && t >= delay && t < wetEnd && std::abs (x - dry / 16) < 2.e-7f;
                    if (wet) ++processed;
                    if (! std::isfinite (expected) || (! wet && std::abs (x - expected) > 2.e-7f))
                    {
                        if (mismatches == 0) std::cerr << name << " at " << t << " expected=" << expected << " got=" << x << std::endl;
                        ++mismatches;
                    }
                }
        }
        std::cout << name << " frames=" << reader->lengthInSamples << " mismatches=" << mismatches << std::endl;
        if (kind == 1)
            std::cout << "Wet matches before fault=" << processed << " / " << eligibleSamples << std::endl;
        if (mismatches || (kind == 1 && processed * 10 < eligibleSamples * 9)) return 12;
        ++kind;
    }
    return missed < static_cast<uint64_t> (callbacks) ? 0 : 13;
}
