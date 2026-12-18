// Explicit hardware tests only. No output to speakers, network or normal user storage.
#import <AVFoundation/AVFoundation.h>
#import <AppKit/AppKit.h>
#import <CoreAudio/CoreAudio.h>
#include <libproc.h>
#include <signal.h>
#include <unistd.h>
#include <array>
#include <chrono>
#include <iostream>
#include <thread>
#include "audio/VoxRackEngine.h"
#include "hosting/PluginManager.h"
#include "RenderProbe.h"

namespace {
using namespace voxrack;
using Clock = std::chrono::steady_clock;

void pump (double seconds)
{
    const auto deadline = Clock::now() + std::chrono::duration<double> (seconds);
    while (Clock::now() < deadline)
        @autoreleasepool { CFRunLoopRunInMode (kCFRunLoopDefaultMode, 0.01, true); }
}

template <typename T>
T property (AudioObjectID id, AudioObjectPropertySelector selector)
{
    const AudioObjectPropertyAddress address { selector, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
    T value {};
    UInt32 size = sizeof (value);
    if (AudioObjectGetPropertyData (id, &address, 0, nullptr, &size, &value) != noErr) return {};
    return value;
}

AudioDeviceID builtInMic()
{
    // A Bluetooth headset or Continuity Mic may be the default. Never
    // switch defaults or fall back to recording another input.
    const AudioObjectPropertyAddress devices { kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal,
                                               kAudioObjectPropertyElementMain };
    const AudioObjectPropertyAddress streams { kAudioDevicePropertyStreams, kAudioObjectPropertyScopeInput,
                                               kAudioObjectPropertyElementMain };
    UInt32 bytes = 0;
    if (AudioObjectGetPropertyDataSize (kAudioObjectSystemObject, &devices, 0, nullptr, &bytes) != noErr
        || bytes == 0 || bytes % sizeof (AudioDeviceID)) return kAudioObjectUnknown;
    std::vector<AudioDeviceID> ids (bytes / sizeof (AudioDeviceID));
    if (AudioObjectGetPropertyData (kAudioObjectSystemObject, &devices, 0, nullptr, &bytes, ids.data()) != noErr)
        return kAudioObjectUnknown;
    for (auto id : ids)
        if (property<UInt32> (id, kAudioDevicePropertyTransportType) == kAudioDeviceTransportTypeBuiltIn
            && AudioObjectGetPropertyDataSize (id, &streams, 0, nullptr, &bytes) == noErr && bytes > 0)
            return id;
    return kAudioObjectUnknown;
}

NSString* deviceString (AudioDeviceID id, AudioObjectPropertySelector key)
{
    return CFBridgingRelease (property<CFStringRef> (id, key));
}

// An input-only probe must leave the microphone at its original block size,
// including after a failed open or an early test failure.
struct InputBuffer
{
    AudioDeviceID device;
    UInt32 original;
    bool changed = false;
    bool restore()
    {
        if (! changed) return true;
        const auto current = property<UInt32> (device, kAudioDevicePropertyBufferFrameSize);
        if (current == original) return true;
        if (current != 128) return false; // another client changed it
        const AudioObjectPropertyAddress address { kAudioDevicePropertyBufferFrameSize,
                                                    kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
        if (AudioObjectSetPropertyData (device, &address, 0, nullptr, sizeof (original), &original) != noErr) return false;
        for (int i = 0; i < 50; ++i)
        {
            if (property<UInt32> (device, kAudioDevicePropertyBufferFrameSize) == original) return true;
            pump (0.01);
        }
        return false;
    }
    ~InputBuffer() { if (! restore()) std::cerr << "Could not restore input block size" << std::endl; }
};

struct PrivateDevice
{
    AudioDeviceID id = kAudioObjectUnknown;
    bool create (AudioDeviceID input, AudioDeviceID output)
    {
        NSString* inUID = deviceString (input, kAudioDevicePropertyDeviceUID);
        NSString* outUID = deviceString (output, kAudioDevicePropertyDeviceUID);
        if (! inUID || ! outUID) return false;
        NSDictionary* config = @{
            @kAudioAggregateDeviceNameKey: @"VoxRack private test",
            @kAudioAggregateDeviceUIDKey: [[NSUUID UUID] UUIDString],
            @kAudioAggregateDeviceIsPrivateKey: @YES,
            @kAudioAggregateDeviceMainSubDeviceKey: outUID,
            @kAudioAggregateDeviceSubDeviceListKey: @[
                @{ @kAudioSubDeviceUIDKey: inUID }, @{ @kAudioSubDeviceUIDKey: outUID }
            ]
        };
        return AudioHardwareCreateAggregateDevice ((__bridge CFDictionaryRef) config, &id) == noErr;
    }
    bool remove()
    {
        if (id == kAudioObjectUnknown) return true;
        if (AudioHardwareDestroyAggregateDevice (id) != noErr) return false;
        id = kAudioObjectUnknown;
        return true;
    }
    ~PrivateDevice() { remove(); }
};

struct TestEngine final : VoxRackEngine
{
    std::atomic<int64_t> callbacks {}, frames {}, overBudget {};
    std::atomic<int> stops {}, errors {}, peakQueued {};
    std::atomic<double> slowest {};
    bool inputOnly = false;
    int wrongSize = 0;
    double minIntervalMs = 0, maxIntervalMs = 0;
    int intervals = 0, compressed = 0;
    Clock::time_point previous {}, penultimate {};
    using Histogram = std::array<int, 10001>;
    Histogram durationUs {}, jitterUs {};

    static size_t p99 (const Histogram& histogram, int64_t total)
    {
        int64_t sum = 0;
        for (size_t i = 0; i < histogram.size(); ++i)
        {
            sum += histogram[i];
            if (sum * 100 >= total * 99) return i;
        }
        return histogram.size() - 1;
    }
    ~TestEngine() override { getPrimaryDeviceManager().closeAudioDevice(); }

    void audioDeviceIOCallbackWithContext (const float* const* in, int ins, float* const* out, int outs,
                                            int n, const juce::AudioIODeviceCallbackContext& context) override
    {
        const auto begin = Clock::now();
        const double periodMs = 1000.0 * n / getCurrentSampleRate();
        if (inputOnly && (n != 128 || outs != 0 || ins < 1)) ++wrongSize;
        if (getRecorder().isRecording())
        {
            if (previous != Clock::time_point())
            {
                const auto ms = std::chrono::duration<double, std::milli> (begin - previous).count();
                minIntervalMs = intervals ? std::min (minIntervalMs, ms) : ms;
                maxIntervalMs = std::max (maxIntervalMs, ms);
                ++intervals;
                ++jitterUs[static_cast<size_t> (std::min (10000.0, std::abs (ms - periodMs) * 1000.0))];
                if (penultimate != Clock::time_point()
                    && std::chrono::duration<double, std::milli> (begin - penultimate).count() < periodMs)
                    ++compressed;
            }
            penultimate = previous;
            previous = begin;
        }
        else penultimate = previous = {};
        VoxRackEngine::audioDeviceIOCallbackWithContext (in, ins, out, outs, n, context);
        for (int i = 0; i < outs; ++i)
            if (out && out[i]) juce::FloatVectorOperations::clear (out[i], n);
        const double ms = std::chrono::duration<double, std::milli> (Clock::now() - begin).count();
        ++durationUs[static_cast<size_t> (std::min (10000.0, ms * 1000.0))];
        const auto queued = getRecorder().getQueuedFrames();
        if (queued > peakQueued) peakQueued = queued;
        if (ms > slowest) slowest = ms;
        if (ms > periodMs) ++overBudget;
        ++callbacks;
        frames += n;
    }
    void audioDeviceStopped() override
    {
        penultimate = previous = {};
        ++stops;
        VoxRackEngine::audioDeviceStopped();
    }
    void audioDeviceError (const juce::String& message) override { ++errors; VoxRackEngine::audioDeviceError (message); }
};

PluginSlotSnapshot scan (PluginManager& manager, const juce::String& format, const juce::String& path)
{
    juce::OwnedArray<juce::PluginDescription> found;
    for (auto* f : manager.getFormatManager().getFormats())
        if (f->getName() == format) manager.getKnownPlugins().scanAndAddFile (path, false, found, *f);
    return found.isEmpty() ? PluginSlotSnapshot() :
        PluginSlotSnapshot { found[0]->createIdentifierString(), found[0]->name, false, {} };
}

bool signalWorker (PluginRack& rack, int signal)
{
    const auto pid = rack.workerProcessId();
    proc_bsdinfo info {};
    char path[PROC_PIDPATHINFO_MAXSIZE] {};
    if (pid <= 1 || proc_pidinfo (pid, PROC_PIDTBSDINFO, 0, &info, sizeof (info)) != sizeof (info)
        || info.pbi_ppid != static_cast<uint32_t> (getpid()) || proc_pidpath (pid, path, sizeof (path)) <= 0
        || juce::File (path) != juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile ("voxrack-cli"))
        return false;
    return rack.workerProcessId() == pid && kill (pid, signal) == 0;
}

struct TempTakes
{
    juce::File root = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (juce::Uuid().toString());
    ~TempTakes() { root.deleteRecursively(); }
};

bool verify (MultiStemRecorder& recorder, double rate, bool injectedFaults = false)
{
    if (recorder.isRecording() || recorder.hasWriteError() || recorder.getDroppedSamples()) return false;
    const auto frames = std::llround (recorder.getRecordedSeconds() * rate);
    juce::WavAudioFormat wav;
    juce::AudioBuffer<float> audio (2, 8192);
    std::cout << "Checking take, frames per stem=" << frames << std::endl;
    if (static_cast<double> (frames) < rate * 0.2) return false;
    constexpr std::array names { "voxrack_dry.wav", "voxrack_wet.wav", "voxrack_mix.wav" };
    std::array<std::unique_ptr<juce::AudioFormatReader>, names.size()> readers;
    for (size_t i = 0; i < names.size(); ++i)
    {
        auto file = recorder.getLastRecordingDirectory().getChildFile (names[i]);
        auto& reader = readers[i];
        reader.reset (wav.createReaderFor (file.createInputStream().release(), true));
        if (! reader || reader->lengthInSamples != frames || ! juce::approximatelyEqual (reader->sampleRate, rate)
            || reader->numChannels != 2 || reader->bitsPerSample != 24) return false;
        for (int64_t t = 0; t < frames; t += audio.getNumSamples())
        {
            const auto n = static_cast<int> (std::min<int64_t> (audio.getNumSamples(), frames - t));
            if (! reader->read (&audio, 0, n, t, true, true)) return false;
        }
    }

    // The two racks get the same mic. The AU filters the wet stem and the
    // fixture halves the signal on the mix stem. Both fall back to aligned dry.
    const int n = static_cast<int> (std::min<int64_t> (frames / 2, audio.getNumSamples()));
    juce::AudioBuffer<float> dry (2, n);
    auto checkWindow = [&] (int64_t start, bool auActive, bool vstActive)
    {
        if (! readers[0]->read (&dry, 0, n, start, true, true) || dry.getMagnitude (0, n) <= 0) return false;
        constexpr float tolerance = 2.0e-7f; // 24-bit WAV quantisation
        if (! readers[1]->read (&audio, 0, n, start, true, true) || audio.getMagnitude (0, n) <= 0) return false;
        for (int ch = 0; ch < 2; ++ch) audio.addFrom (ch, 0, dry, ch, 0, n, -1.0f);
        const auto auDifference = audio.getMagnitude (0, n);
        if (! readers[2]->read (&audio, 0, n, start, true, true) || audio.getMagnitude (0, n) <= 0) return false;
        const auto gain = vstActive ? 0.5f : 1.0f;
        for (int ch = 0; ch < 2; ++ch) audio.addFrom (ch, 0, dry, ch, 0, n, -gain);
        const auto gainError = audio.getMagnitude (0, n);
        std::cout << "Checking frame " << start << " AU active=" << auActive << " difference=" << auDifference
                  << " expected VST gain=" << gain << " max error=" << gainError << std::endl;
        return (auDifference > tolerance) == auActive && gainError <= tolerance;
    };
    if (injectedFaults)
        return checkWindow (frames / 6, true, true) && checkWindow (frames / 2, true, false)
            && checkWindow (frames - n, false, false);
    return checkWindow (frames - n, true, true);
}

int run (const juce::String& mode, int amount)
{
    const bool liveWake = mode == "--coreaudio-wake-live";
    const bool wake = liveWake || mode == "--coreaudio-wake";
    const bool inputOnly = mode == "--coreaudio-128" || wake;
    const bool hotplug = mode == "--coreaudio-hotplug";
    const bool load = inputOnly || mode == "--coreaudio-load";
    const bool rounds = hotplug || (wake && ! liveWake);
    if (amount < (rounds ? 1 : 8) || amount > (rounds ? 20 : 3600)) return 1;
    auto thermalLimit = [load]
    {
        return load && [NSProcessInfo processInfo].thermalState >= NSProcessInfoThermalStateSerious;
    };
    if (thermalLimit()) return 36;
    if ([AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio] != AVAuthorizationStatusAuthorized)
    {
        std::cerr << "Microphone permission required" << std::endl;
        return 2;
    }
    const auto input = inputOnly ? builtInMic()
                                 : property<AudioDeviceID> (kAudioObjectSystemObject, kAudioHardwarePropertyDefaultInputDevice);
    if (input == kAudioObjectUnknown) return 3;
    const auto output = property<AudioDeviceID> (kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice);
    const auto rate = property<double> (input, kAudioDevicePropertyNominalSampleRate);
    InputBuffer buffer { input, property<UInt32> (input, kAudioDevicePropertyBufferFrameSize) };
    const auto block = inputOnly ? 128u : buffer.original;
    for (const auto device : { input, output })
    {
        if (inputOnly && device != input) continue;
        if (property<UInt32> (device, kAudioDevicePropertyTransportType) != kAudioDeviceTransportTypeBuiltIn
            || ! buffer.original || rate <= 0 || property<UInt32> (device, kAudioDevicePropertyBufferFrameSize) != buffer.original
            || ! juce::approximatelyEqual (property<double> (device, kAudioDevicePropertyNominalSampleRate), rate))
            return 3;
    }
    if (inputOnly && (input == output || property<UInt32> (input, kAudioDevicePropertyDeviceIsRunningSomewhere)))
        return 33;

    TempTakes temp;
    PrivateDevice aggregate;
    PluginManager manager;
    const auto au = scan (manager, "AudioUnit", "AudioUnit:Effects/aufx,lpas,appl");
    const auto vst = scan (manager, "VST3", juce::String::fromUTF8 (VR_TEST_EFFECT));
    if (au.identifierString.isEmpty() || vst.identifierString.isEmpty()) return 4;
    auto engine = std::make_unique<TestEngine>();
    engine->inputOnly = inputOnly;
    auto mixer = engine->getMixerParams();
    mixer.softwareMonitorEnabled = false;
    mixer.streamLimiterEnabled = false;
    engine->setMixerParams (mixer);
    auto& dm = engine->getPrimaryDeviceManager();
    auto& recorder = engine->getRecorder();
    auto& voice = engine->getPluginRack();
    MixPlan plan;
    const auto extra = plan.add (MixPlan::mic);
    if (extra < 0) return 6;
    plan.channels[0].routes &= ~MixPlan::recording;
    plan.channels[extra].input = 0;
    plan.channels[extra].routes = MixPlan::recording;
    // Keep the reference stems independently measurable. The ten additional
    // racks mix only into the live program bus, never the speakers.
    std::vector<int> channels;
    if (load)
    {
        if (setenv ("VOXRACK_TEST_EFFECT", "loadHardware", 1) != 0) return 29;
        engine->setStablePluginBuffering (true);
        for (int i = 0; i < 10; ++i)
        {
            const auto channel = plan.add (MixPlan::mic);
            if (channel < 0) return 30;
            plan.channels[channel].input = 0;
            plan.channels[channel].routes = MixPlan::program;
            channels.push_back (channel);
        }
    }
    engine->console().setPlan (plan);
    auto& other = engine->console().rack (extra);
    auto open = [&] (bool combined)
    {
        juce::AudioDeviceManager::AudioDeviceSetup setup;
        setup.inputDeviceName = juce::String::fromCFString ((__bridge CFStringRef) deviceString (combined ? aggregate.id : input, kAudioObjectPropertyName));
        if (! inputOnly) setup.outputDeviceName = juce::String::fromCFString ((__bridge CFStringRef) deviceString (combined ? aggregate.id : output, kAudioObjectPropertyName));
        setup.bufferSize = static_cast<int> (block);
        setup.sampleRate = rate;
        for (auto* type : dm.getAvailableDeviceTypes()) type->scanForDevices();
        if (inputOnly)
        {
            if (builtInMic() != input) return false;
            buffer.changed = buffer.original != block;
        }
        const auto error = dm.initialise (1, inputOnly ? 0 : 2, nullptr, false, {}, &setup);
        if (error.isNotEmpty()) { std::cerr << error << std::endl; return false; }
        const auto before = engine->frames.load();
        pump (0.8);
        auto* dev = dm.getCurrentAudioDevice();
        const auto actual = dm.getAudioDeviceSetup();
        if (actual.inputDeviceName != setup.inputDeviceName || actual.outputDeviceName != setup.outputDeviceName
            || ! dev || ! juce::approximatelyEqual (dev->getCurrentSampleRate(), rate)
            || dev->getCurrentBufferSizeSamples() != setup.bufferSize || ! dev->isPlaying() || engine->frames == before || engine->getMixerParams().softwareMonitorEnabled) return false;
        std::cout << "Started " << (inputOnly ? "built-in mic only" : combined ? "private aggregate" : "built-in duplex") << " " << dev->getCurrentSampleRate()
                  << " Hz, " << dev->getCurrentBufferSizeSamples() << " frames, input signal=" << (engine->takeInputPeak() > 0) << std::endl;
        return true;
    };
    if (! open (false)) return 5;
    if (! voice.applySnapshots ({ au }, &manager, true) || ! other.applySnapshots ({ vst }, &manager, true)) return 6;
    for (const auto i : channels)
        if (! engine->console().rack (i).applySnapshots (std::vector<PluginSlotSnapshot> (4, vst), &manager, true)) return 31;
    pump (0.4);
    const auto snapshots = voice.captureSnapshots();
    if (snapshots.empty() || snapshots[0].stateBase64.isEmpty()) return 7;
    auto record = [&] { return recorder.startRecording (temp.root, { true, true, true }, voice.getTotalLatencySamples()); };
    if (wake)
    {
        auto* center = NSWorkspace.sharedWorkspace.notificationCenter;
        const auto original = dm.getAudioDeviceSetup();
        auto& failed = engine->console().rack (channels.back());
        if (! signalWorker (failed, SIGKILL)) return 37;
        pump (0.25);
        if (! failed.slotFailed (0)) return 38;
        for (int i = 0; i < (liveWake ? 1 : amount); ++i)
        {
            // The test opens zero output channels. Arm both routes internally
            // so the checks after wake actually exercise their disarm path.
            mixer.softwareMonitorEnabled = true;
            engine->setMixerParams (mixer);
            engine->setStreamPreview (true);
            if (! record()) return 39;
            pump (1.0);
            const auto take = recorder.getLastRecordingDirectory();
            const int oldWorker = voice.workerProcessId();
            if (liveWake)
            {
                __block bool slept = false, woke = false;
                id before = [center addObserverForName:NSWorkspaceWillSleepNotification object:nil
                                            queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification*) { slept = true; }];
                id after = [center addObserverForName:NSWorkspaceDidWakeNotification object:nil
                                           queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification*) { woke = true; }];
                std::cout << "Waiting for system sleep and wake" << std::endl;
                const auto deadline = Clock::now() + std::chrono::seconds (amount);
                while (! woke && Clock::now() < deadline && ! thermalLimit()) pump (0.1);
                [center removeObserver:before];
                [center removeObserver:after];
                std::cout << "System sleep=" << slept << " wake=" << woke << std::endl;
                if (! slept || ! woke) return 40;
            }
            else
            {
                // Local delivery exercises the real observers without sleeping the Mac.
                [center postNotificationName:NSWorkspaceWillSleepNotification object:nil];
                [center postNotificationName:NSWorkspaceWillSleepNotification object:nil];
                std::cout << "Software sleep: recording=" << recorder.isRecording()
                          << " device open=" << (dm.getCurrentAudioDevice() != nullptr) << std::endl;
                if (recorder.isRecording() || dm.getCurrentAudioDevice()) return 41;
                if (! signalWorker (voice, SIGSTOP)) return 42;
                pump (2.4);
                if (! signalWorker (voice, SIGCONT) || voice.slotFailed (0)) return 43;
                [center postNotificationName:NSWorkspaceDidWakeNotification object:nil];
                [center postNotificationName:NSWorkspaceDidWakeNotification object:nil];
            }
            if (thermalLimit() || ! verify (recorder, rate)) return 44;
            const auto deadline = Clock::now() + std::chrono::seconds (12);
            while (Clock::now() < deadline && (! dm.getCurrentAudioDevice() || ! voice.workerProcessId()
                   || voice.workerProcessId() == oldWorker || ! other.workerProcessId())) pump (0.1);
            pump (1.0);
            auto* dev = dm.getCurrentAudioDevice();
            if (! dev || ! dev->isPlaying() || dm.getAudioDeviceSetup() != original
                || engine->getMixerParams().softwareMonitorEnabled || engine->streamPreview() || ! engine->takeMonitorDisarmed()
                || recorder.isRecording() || ! failed.slotFailed (0) || failed.workerProcessId()
                || voice.workerProcessId() == oldWorker || voice.slotFailed (0) || other.slotFailed (0)) return 45;
            for (const auto ch : channels)
                if (ch != channels.back() && (engine->console().rack (ch).slotFailed (0)
                    || engine->console().rack (ch).getTotalLatencySamples() != 284)) return 46;
            if (! record() || recorder.getLastRecordingDirectory() == take) return 47;
            pump (1.5);
            recorder.stopRecording();
            if (! verify (recorder, rate)) return 48;
            std::cout << "Wake cycle " << i + 1 << " recovered, failed rack still bypassed" << std::endl;
        }
        failed.setSlotBypassed (0, false);
        pump (0.5);
        if (! failed.workerProcessId() || failed.slotFailed (0) || failed.getTotalLatencySamples() != 284) return 49;
    }
    else if (hotplug)
    {
        for (int i = 0; i < amount; ++i)
        {
            if (! record()) return 8;
            pump (0.65);
            dm.closeAudioDevice();
            if (! verify (recorder, rate)) return 9;
            if (! aggregate.create (input, output)) return 10;
            pump (0.5);
            if (! open (true) || ! record()) return 11;
            pump (0.65);
            const auto stops = engine->stops.load();
            if (! aggregate.remove()) return 12;
            pump (1.5);
            std::cout << "Removal " << i + 1 << " stop events=" << engine->stops - stops << " errors=" << engine->errors
                      << " recording=" << recorder.isRecording() << std::endl;
            if (! verify (recorder, rate)) return 13;
            dm.closeAudioDevice();
            if (! open (false) || voice.slotFailed (0) || other.slotFailed (0)
                || ! voice.workerProcessId() || ! other.workerProcessId()) return 14;
        }
        // Simulate a backend reporting only an error from a driver thread.
        if (! record()) return 24;
        pump (0.65);
        std::thread driver ([&] { engine->audioDeviceError ("Injected driver error"); });
        driver.join();
        pump (0.3);
        std::cout << "Injected driver error, recording=" << recorder.isRecording() << std::endl;
        if (! verify (recorder, rate)) return 25;
        dm.closeAudioDevice();
        if (! open (false) || ! record()) return 26;
        pump (0.65);
        recorder.stopRecording();
        if (! verify (recorder, rate)) return 27;
    }
    else
    {
        test::RenderProbe probe;
        if (inputOnly && juce::SystemStats::getEnvironmentVariable ("VOXRACK_TEST_TRACE", {}) == "1")
        {
            for (auto i : channels) probe.add (i, engine->console().rack (i));
            probe.start (rate);
        }
        if (! record()) return 15;
        auto misses = [&] (bool report = false)
        {
            PluginRack::LateBlocks total;
            for (const auto i : channels)
            {
                const auto late = engine->console().rack (i).lateBlocks();
                total.queued += late.queued;
                total.processing += late.processing;
                total.gap += late.gap;
                total.staggered += late.staggered;
                total.scheduledWakes += late.scheduledWakes;
                total.overTwoPeriods += late.overTwoPeriods;
                total.cpuOverTwoPeriods += late.cpuOverTwoPeriods;
                total.truncated += late.truncated;
                if (late.peakRenderUs > total.peakRenderUs)
                {
                    total.peakRenderUs = late.peakRenderUs;
                    total.peakBlockCpuUs = late.peakBlockCpuUs;
                }
                if (report)
                    std::cout << "Channel " << i << " staggered=" << late.staggered
                              << " scheduled wakes=" << late.scheduledWakes
                              << " peak queue us=" << late.peakQueueUs << " peak render us=" << late.peakRenderUs
                              << " same block CPU us=" << late.peakBlockCpuUs << " over two periods=" << late.overTwoPeriods
                              << " CPU over=" << late.cpuOverTwoPeriods << " truncated=" << late.truncated
                              << " total misses=" << late.total() << std::endl;
            }
            return total;
        };
        const auto initialMisses = misses();
        const auto initialCallbacks = engine->callbacks.load();
        const auto xruns = dm.getXRunCount();
        const auto started = Clock::now();
        for (int t = 1; t <= amount; ++t)
        {
            const auto until = started + std::chrono::seconds (t);
            pump (std::chrono::duration<double> (until - Clock::now()).count());
            if (! recorder.isRecording() || recorder.hasWriteError() || recorder.getDroppedSamples()) return 16;
            // After sleep, expired timers can run back-to-back. Do not inject
            // faults against a take that has stopped advancing.
            if (thermalLimit() || std::abs (recorder.getRecordedSeconds() - t) > 0.5)
            {
                std::cerr << "Stress interrupted at " << t << " s, recorded=" << recorder.getRecordedSeconds()
                          << " thermal state=" << [NSProcessInfo processInfo].thermalState << std::endl;
                recorder.stopRecording();
                return 36;
            }
            for (const auto i : channels)
                if (engine->console().rack (i).slotFailed (0)) return 32;
            if (t == amount / 3 && ! signalWorker (other, SIGSTOP)) return 17;
            if (t == 2 * amount / 3 && ! signalWorker (voice, SIGKILL)) return 18;
            if (t % 30 == 0 || t == amount)
            {
                const auto totals = misses();
                std::cout << "Recorded " << recorder.getRecordedSeconds() << " s, xruns delta=" << dm.getXRunCount() - xruns
                          << " unaffected misses=" << totals.total() - initialMisses.total()
                          << " staggered=" << totals.staggered - initialMisses.staggered
                          << " scheduled wakes=" << totals.scheduledWakes - initialMisses.scheduledWakes
                          << " peak render us=" << totals.peakRenderUs << " same block CPU us=" << totals.peakBlockCpuUs
                          << " over two periods=" << totals.overTwoPeriods - initialMisses.overTwoPeriods
                          << " CPU over=" << totals.cpuOverTwoPeriods - initialMisses.cpuOverTwoPeriods
                          << " truncated=" << totals.truncated - initialMisses.truncated
                          << " over budget=" << engine->overBudget << " VST failed=" << other.slotFailed (0) << " AU failed=" << voice.slotFailed (0) << std::endl;
            }
        }
        const auto lastCallbacks = engine->callbacks.load();
        const auto lastMisses = misses();
        recorder.stopRecording();
        probe.report();
        if (load) misses (true);
        if (load)
            std::cout << "Unaffected racks missed " << lastMisses.total() - initialMisses.total() << " / "
                      << (lastCallbacks - initialCallbacks) * static_cast<int64_t> (channels.size())
                      << " queued=" << lastMisses.queued - initialMisses.queued
                      << " processing=" << lastMisses.processing - initialMisses.processing
                      << " gap=" << lastMisses.gap - initialMisses.gap
                      << " staggered=" << lastMisses.staggered - initialMisses.staggered
                      << " scheduled wakes=" << lastMisses.scheduledWakes - initialMisses.scheduledWakes
                      << " peak queued frames=" << engine->peakQueued << std::endl;
        if (! verify (recorder, rate, true) || std::abs (recorder.getRecordedSeconds() - amount) > 0.5) return 19;
        if (! voice.slotFailed (0) || ! other.slotFailed (0) || voice.workerProcessId() || other.workerProcessId()) return 20;
        // Device recovery must not implicitly retry a crashed rack.
        dm.closeAudioDevice();
        if (! open (false) || ! voice.slotFailed (0) || ! other.slotFailed (0)
            || voice.workerProcessId() || other.workerProcessId()) return 28;
        voice.setSlotBypassed (0, false);
        other.setSlotBypassed (0, false);
        pump (0.4);
        if (! voice.workerProcessId() || ! other.workerProcessId() || voice.slotFailed (0) || other.slotFailed (0)
            || ! record()) return 21;
        pump (1.0);
        recorder.stopRecording();
        if (! verify (recorder, rate)) return 22;
        std::cout << "After recovery, missed blocks AU=" << voice.missedBlocks() << " VST=" << other.missedBlocks() << std::endl;
    }
    dm.closeAudioDevice();
    if (! buffer.restore()) return 34;
    if (inputOnly) std::cout << "Restored built-in mic block=" << buffer.original << std::endl;
    std::cout << "Callback p99 us=" << TestEngine::p99 (engine->durationUs, engine->callbacks)
              << " minimum recording interval ms=" << engine->minIntervalMs
              << " maximum recording interval ms=" << engine->maxIntervalMs
              << " absolute interval jitter p99 us=" << TestEngine::p99 (engine->jitterUs, engine->intervals)
              << " two intervals under one period=" << engine->compressed
              << " unexpected block format=" << engine->wrongSize << std::endl;
    if (engine->wrongSize) return 35;
    std::cout << "Callbacks=" << engine->callbacks << " slowest ms=" << engine->slowest
              << " over budget=" << engine->overBudget << " invalid inputs=" << engine->invalidInputs() << std::endl;
    return engine->invalidInputs() ? 23 : 0;
}
} // namespace

int runCoreAudioTest (const juce::String& mode, int amount);
int runCoreAudioTest (const juce::String& mode, int amount)
{
    @autoreleasepool { return run (mode, amount); }
}
