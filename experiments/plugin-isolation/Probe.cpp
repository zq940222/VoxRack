// Standalone macOS experiment. No audio device, app preferences or plug-in cache.
#include <juce_audio_processors_headless/juce_audio_processors_headless.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <new>
#include <string>
#include <thread>
#include <cerrno>
#include <csignal>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr int rate = 48000, maxFrames = 256, depth = 8, faultAt = 500;
constexpr int sharedFd = 3;
using Audio = std::array<std::array<float, maxFrames>, 2>;
enum Phase : unsigned { idle, pending, complete };
struct alignas (64) Slot
{
    std::atomic<unsigned> phase { idle };
    int sequence = -1;
    Audio samples {};
};
struct Shared
{
    std::atomic<unsigned> ready { 0 }, injected { 0 };
    Slot slots[depth];
};
static_assert (std::atomic<unsigned>::is_always_lock_free);

Shared* mapAudio (int fd)
{
    auto* p = mmap (nullptr, sizeof (Shared), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    return p == MAP_FAILED ? nullptr : static_cast<Shared*> (p);
}

int worker (int frames, bool hang, bool jitter)
{
    alarm (20); // Bound this experiment even if its parent disappears.
    auto* link = mapAudio (sharedFd);
    if (! link || frames <= 0 || frames > maxFrames) return 2;
    close (sharedFd);
    juce::ScopedJuceInitialiser_GUI init;
    juce::AudioUnitPluginFormatHeadless format;
    juce::OwnedArray<juce::PluginDescription> found;
    format.findAllTypesForFile (found, "AudioUnit:Effects/aufx,lpas,appl");
    if (found.isEmpty()) return 3;
    juce::String error;
    auto au = format.createInstanceFromDescription (*found[0], rate, frames, error);
    if (! au) { std::fprintf (stderr, "%s\n", error.toRawUTF8()); return 4; }
    au->setPlayConfigDetails (2, 2, rate, frames);
    au->prepareToPlay (rate, frames);
    if (au->getLatencySamples() != 0) return 5; // Probe only models zero plug-in latency.
    juce::AudioBuffer<float> block (2, frames);
    juce::MidiBuffer midi;
    link->ready.store (1, std::memory_order_release);
    for (int i = 0; ; ++i)
    {
        auto& slot = link->slots[i % depth];
        while (slot.phase.load (std::memory_order_acquire) != pending)
            usleep (50); // Only the worker polls. No real-time priority in this experiment.
        if (slot.sequence != i) return 6;
        if (i == faultAt)
        {
            link->injected.store (1, std::memory_order_release);
            if (hang) for (;;) pause();
            raise (SIGKILL); // Abrupt death of this test worker only.
            return 7;
        }
        // 25 isolated spikes. At 128 frames each is longer than one nominal period.
        if (jitter && i % 20 == 10) usleep (3500);
        for (int c = 0; c < 2; ++c) block.copyFrom (c, 0, slot.samples[c].data(), frames);
        midi.clear();
        au->processBlock (block, midi);
        for (int c = 0; c < 2; ++c)
            std::copy_n (block.getReadPointer (c), frames, slot.samples[c].data());
        slot.phase.store (complete, std::memory_order_release);
    }
}

// Host-owned delay history. Only this method models the audio callback.
struct Bridge
{
    Shared& link;
    int delay;
    std::array<Audio, 2> history {};
    bool detached = false;

    bool render (int i, const Audio& input, Audio& output) noexcept
    {
        auto& dry = history[i % delay];
        output = dry;
        dry = input;
        if (detached) return false;

        bool wet = false;
        if (i >= delay)
        {
            auto& old = link.slots[(i - delay) % depth];
            if (old.phase.load (std::memory_order_acquire) == complete && old.sequence == i - delay)
            {
                output = old.samples;
                wet = true;
            }
        }

        auto& next = link.slots[i % depth];
        if (next.phase.load (std::memory_order_acquire) == pending)
        {
            detached = true; // Never overwrite a slot still owned by a stalled worker.
            return wet;
        }
        next.samples = input;
        next.sequence = i;
        next.phase.store (pending, std::memory_order_release);
        return wet;
    }
};

Audio signal (int sequence, int frames)
{
    Audio a {};
    if (sequence >= 0)
        for (int j = 0; j < frames; ++j)
            a[0][j] = -(a[1][j] = (j % 2 ? .2f : -.2f) + .00001f * sequence);
    return a;
}

bool trial (char* exe, int frames, int delay, bool hang, bool jitter = false)
{
    // Unnamed temporary mapping inherited only by this worker.
    auto* file = std::tmpfile();
    if (! file) return false;
    const int fd = fileno (file);
    auto* p = ftruncate (fd, sizeof (Shared)) == 0 ? mapAudio (fd) : nullptr;
    if (! p) { std::fclose (file); return false; }
    auto& link = *new (p) Shared {};
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init (&actions);
    posix_spawn_file_actions_adddup2 (&actions, fd, sharedFd);
    if (fd != sharedFd) posix_spawn_file_actions_addclose (&actions, fd);
    std::string arg = std::to_string (frames);
    char mode[] = "--worker", stop[] = "hang", die[] = "kill", spikes[] = "jitter";
    char* args[] = { exe, mode, arg.data(), jitter ? spikes : hang ? stop : die, nullptr };
    pid_t pid = -1;
    const auto rc = posix_spawn (&pid, exe, &actions, nullptr, args, environ);
    posix_spawn_file_actions_destroy (&actions);
    std::fclose (file);
    if (rc != 0) { munmap (p, sizeof (Shared)); return false; }

    // The harness paces synthetic callbacks and supervises the child outside render().
    int status = 0;
    bool reaped = false, timedOut = false;
    auto pollExit = [&]
    {
        if (! reaped) reaped = waitpid (pid, &status, WNOHANG) == pid;
        return reaped;
    };
    const auto deadline = Clock::now() + 5s;
    while (! link.ready.load() && ! pollExit() && Clock::now() < deadline) usleep (1000);
    bool ok = link.ready.load() != 0;
    Bridge bridge { link, delay };
    int wet = 0, changed = 0, fallback = 0, late = 0;
    const auto period = std::chrono::nanoseconds (1000000000LL * frames / rate);
    auto lastWet = Clock::now();
    for (int i = 0; ok && i < faultAt + delay + 100; ++i)
    {
        const auto tick = Clock::now();
        Audio output;
        const auto input = signal (i, frames);
        const bool processed = bridge.render (i, input, output);
        const auto reference = signal (i - delay, frames);
        if (processed)
        {
            lastWet = tick;
            ++wet;
            if (output != reference) ++changed;
            if (i >= faultAt + delay) ok = false;
            for (const auto& channel : output)
                for (float sample : channel) if (! std::isfinite (sample)) ok = false;
        }
        else
        {
            if (output != reference) ok = false;
            if (i >= faultAt + delay) ++fallback;
            else if (i >= delay) ++late;
        }
        if (! pollExit() && ! timedOut && tick - lastWet > 100ms)
        {
            timedOut = true;
            kill (pid, SIGKILL);
        }
        std::this_thread::sleep_until (tick + period);
    }

    if (! pollExit())
    {
        kill (pid, SIGKILL);
        while (waitpid (pid, &status, 0) < 0 && errno == EINTR) {}
    }
    ok = ok && link.injected.load() && wet + late == faultAt && changed >= 450 && fallback == 100
         && timedOut == hang && WIFSIGNALED (status) && WTERMSIG (status) == SIGKILL;
    std::printf ("%s frames=%d delay=%d fault=%s wet=%d/%d late=%d changed=%d aligned_fallback=%d/100 watchdog=%d\n",
                 ok ? "PASS" : "FAIL", frames, delay, args[3],
                 wet, faultAt, late, changed, fallback, int (timedOut));
    munmap (p, sizeof (Shared));
    return ok;
}
} // namespace

int main (int argc, char** argv)
{
    if (argc == 4 && std::string (argv[1]) == "--worker")
        return worker (std::atoi (argv[2]), std::string (argv[3]) == "hang", std::string (argv[3]) == "jitter");
    bool ok = true;
    for (int frames : { 64, 128, 256 })
        for (int delay : { 1, 2 })
            for (bool hang : { false, true })
                ok &= trial (argv[0], frames, delay, hang);
    for (int delay : { 1, 2 })
        ok &= trial (argv[0], 128, delay, false, true);
    return ok ? 0 : 1;
}
