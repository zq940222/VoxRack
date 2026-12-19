#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_core/juce_core.h>

#include "audio/VoxRackEngine.h"
#include "state/SceneManager.h"

#include <atomic>
#include <cmath>
#include <memory>
#include <thread>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;

void fillSine (juce::AudioBuffer<float>& buffer,
               double sampleRate,
               double freqHz,
               float amplitude,
               double& phase)
{
    const int numChannels = buffer.getNumChannels();
    const int numSamples = buffer.getNumSamples();
    const double phaseInc = 2.0 * kPi * freqHz / sampleRate;

    for (int i = 0; i < numSamples; ++i)
    {
        const float sample = amplitude * static_cast<float> (std::sin (phase));
        phase += phaseInc;
        if (phase >= 2.0 * kPi)
            phase -= 2.0 * kPi;

        for (int ch = 0; ch < numChannels; ++ch)
            buffer.setSample (ch, i, sample);
    }
}

float computeToneDb (const juce::AudioBuffer<float>& buffer,
                     int channel,
                     double sampleRate,
                     double targetFreqHz)
{
    const int n = buffer.getNumSamples();
    if (n <= 0 || channel < 0 || channel >= buffer.getNumChannels())
        return -120.0f;

    const float* data = buffer.getReadPointer (channel);
    double cosSum = 0.0;
    double sinSum = 0.0;
    const double omega = 2.0 * kPi * targetFreqHz / sampleRate;

    for (int i = 0; i < n; ++i)
    {
        cosSum += static_cast<double> (data[i]) * std::cos (omega * static_cast<double> (i));
        sinSum += static_cast<double> (data[i]) * std::sin (omega * static_cast<double> (i));
    }

    const double mag = (2.0 / static_cast<double> (n)) * std::sqrt (cosSum * cosSum + sinSum * sinSum);
    return juce::Decibels::gainToDecibels (static_cast<float> (mag), -120.0f);
}

bool writeSineWavFile (const juce::File& file,
                       double sampleRate,
                       double durationSeconds,
                       double freqHz,
                       float amplitude)
{
    juce::WavAudioFormat wavFormat;
    std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());
    if (stream == nullptr)
        return false;

    const auto options = juce::AudioFormatWriterOptions()
                             .withSampleRate (sampleRate)
                             .withNumChannels (2)
                             .withBitsPerSample (24);
    auto writer = wavFormat.createWriterFor (stream, options);
    if (writer == nullptr)
        return false;

    const int totalSamples = static_cast<int> (std::round (sampleRate * durationSeconds));
    juce::AudioBuffer<float> buf (2, totalSamples);
    double phase = 0.0;
    fillSine (buf, sampleRate, freqHz, amplitude, phase);
    return writer->writeFromAudioSampleBuffer (buf, 0, totalSamples);
}

bool writeImpulseWavFile (const juce::File& file,
                           double sampleRate,
                           int totalSamples,
                           int impulseSampleIndex,
                           float impulseAmplitude)
{
    juce::WavAudioFormat wavFormat;
    std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());
    if (stream == nullptr)
        return false;

    const auto options = juce::AudioFormatWriterOptions()
                             .withSampleRate (sampleRate)
                             .withNumChannels (2)
                             .withBitsPerSample (24);
    auto writer = wavFormat.createWriterFor (stream, options);
    if (writer == nullptr)
        return false;

    juce::AudioBuffer<float> buf (2, totalSamples);
    buf.clear();
    if (impulseSampleIndex >= 0 && impulseSampleIndex < totalSamples)
    {
        buf.setSample (0, impulseSampleIndex, impulseAmplitude);
        buf.setSample (1, impulseSampleIndex, impulseAmplitude);
    }
    return writer->writeFromAudioSampleBuffer (buf, 0, totalSamples);
}

class LatencyStubPlugin : public juce::AudioPluginInstance
{
public:
    explicit LatencyStubPlugin (int latencySamples, float scale = 1)
        : juce::AudioPluginInstance (BusesProperties()
                                         .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                         .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
    {
        gain = scale;
        setLatencySamples (latencySamples);
    }

    void fillInPluginDescription (juce::PluginDescription& desc) const override
    {
        desc.name = "LatencyStub";
        desc.descriptiveName = "LatencyStub";
        desc.pluginFormatName = "Mock";
        desc.category = "Effect";
        desc.manufacturerName = "VoxRackTests";
        desc.version = "1.0.0";
        desc.fileOrIdentifier = "mock://LatencyStub";
        desc.uniqueId = 999111;
        desc.isInstrument = false;
        desc.numInputChannels = 2;
        desc.numOutputChannels = 2;
    }

    const juce::String getName() const override { return "LatencyStub"; }
    void prepareToPlay (double, int) override {}
    void releaseResources() override {}
    float gain = 1;
    void processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer&) override { audio.applyGain (gain); }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}
};

class Delay128Plugin final : public LatencyStubPlugin
{
public:
    Delay128Plugin() : LatencyStubPlugin (128) {}
    void processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer&) override
    {
        for (int n = 0; n < audio.getNumSamples(); ++n)
        {
            for (int ch = 0; ch < 2; ++ch)
                std::swap (audio.getWritePointer (ch)[n], history[static_cast<size_t> (ch)][cursor]);
            cursor = (cursor + 1) % 128;
        }
    }
private:
    std::array<std::array<float, 128>, 2> history {};
    size_t cursor = 0;
};

class EngineAndSceneTest final : public juce::UnitTest
{
public:
    EngineAndSceneTest()
        : juce::UnitTest ("EngineAndSceneTest", "EngineAndScene")
    {
    }

    void runTest() override
    {
        testConsoleRecording();
        testMasterInserts();
        testProfessionalChain();
        testLiveMix();
        testImpulseTiming();
        testSoundboard();
        testPadChanges();
        testDynamicLatency();
        testPresetProtection();
        testSteadyMicGain();
        testMonoToStereoMic();
        testDualBusMonitorVsStreamIsolation();
        testSampleRateChangeWhileRecording();
        testFactoryPresetsAndJsonRoundTrip();
        testRecordingActiveSceneGuard();
        testMutedMicDoesNotDuckBgm();
        testBgmPdcLatencyAlignment();
        testBgmPdcLatencyAlignment (347);
        testCalibration();
        testGainSmoothingEliminatesStepClicks();
        testConcurrentCallbackAndSecondaryToggleSafety();
    }

private:
    void testMasterInserts()
    {
        using namespace voxrack;
        beginTest ("Master inserts isolate destinations and align WAVs through cascaded track and record delays");
        VoxRackEngine engine;
        engine.prepareForTesting (48000, 64);
        auto m = engine.getMixerParams();
        m.streamLimiterEnabled = false;
        engine.setMixerParams (m);
        auto& desk = engine.console();
        auto plan = desk.plan();
        const int keys = plan.add (MixPlan::instrument);
        plan.channels[keys].input = 2;
        plan.channels[keys].routes = MixPlan::recording;
        plan.channels[0].routes = MixPlan::program | MixPlan::recording;
        desk.setPlan (plan);
        desk.rack (keys).setSlotInstance (0, std::make_unique<Delay128Plugin>(), "delay", "delay");
        desk.masterRack (1).setSlotInstance (0, std::make_unique<LatencyStubPlugin> (0, .5f), "half", "half");
        desk.masterRack (2).setSlotInstance (0, std::make_unique<Delay128Plugin>(), "record", "record");
        desk.setPlan (plan);
        juce::AudioBuffer<float> in (3, 4096), out (6, 4096);
        auto render = [&] {
            engine.audioDeviceIOCallbackWithContext (in.getArrayOfReadPointers(), 3, out.getArrayOfWritePointers(), 6, 4096, {});
        };
        in.clear();
        render();
        expectEquals (desk.busLatency (2), 128);
        expectEquals (desk.busLatency (1), 0);
        juce::TemporaryFile temp;
        auto& recorder = engine.getRecorder();
        expect (recorder.startRecording (temp.getFile(), RecordStemSelection::fromMask (7 | (1 << keys)), 0));
        in.setSample (0, 3, .125f);
        in.setSample (2, 3, .25f);
        render();
        recorder.stopRecording();
        expectWithinAbsoluteError (out.getSample (2, 131), .0625f, .0001f);
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        for (int id : { int (Stem::dry), int (Stem::wet), int (Stem::mix), keys })
        {
            const auto file = recorder.getLastRecordingDirectory().getChildFile (Stem::fileName (id));
            std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
            expect (reader != nullptr);
            if (! reader) continue;
            expect (reader->read (&in, 0, 4096, 0, true, true));
            expectLessThan (in.getMagnitude (0, 0, 259), .0001f);
            expectWithinAbsoluteError (in.getSample (0, 259), id == Stem::mix ? .375f : id == keys ? .25f : .125f, .0001f);
            expectLessThan (in.getMagnitude (0, 260, 3836), .0001f);
        }
        temp.getFile().deleteRecursively();
        auto snapshot = desk.snapshot();
        juce::String error;
        expect (snapshot["masterInserts"][1][0]["id"].toString() == "half");
        expect (! desk.restore (snapshot, nullptr, error));
        expect (desk.masterRack (2).isSlotOccupied (0));
        desk.masterRack (1).setSlotBypassed (0, true);
        in.clear();
        render(); // Let the rack's 20 ms swap fade complete before comparing gain.
        in.setSample (0, 3, .125f);
        render();
        expectWithinAbsoluteError (out.getSample (2, 131), .125f, .0001f);
    }

    void testConsoleRecording()
    {
        using namespace voxrack;
        beginTest ("Independent record matrix, delayed insert and preview route to actual WAV stems");
        VoxRackEngine engine;
        engine.prepareForTesting (48000, 64);
        auto m = engine.getMixerParams();
        m.streamLimiterEnabled = false;
        engine.setMixerParams (m);
        auto& desk = engine.console();
        auto p = desk.plan();
        const int keys = p.add (MixPlan::instrument);
        p.channels[keys].input = 2;
        p.channels[keys].routes = MixPlan::recording;
        p.channels[0].routes = MixPlan::program;
        p.returnEnabled = true;
        desk.setPlan (p);
        desk.rack (keys).setSlotInstance (0, std::make_unique<Delay128Plugin>(), "delay", "delay");
        juce::AudioBuffer<float> in (3, 4096), out (6, 4096);
        auto run = [&] {
            engine.audioDeviceIOCallbackWithContext (in.getArrayOfReadPointers(), 3,
                out.getArrayOfWritePointers(), 6, 4096, {});
        };
        in.clear();
        run();
        juce::TemporaryFile song (".wav");
        expect (writeSineWavFile (song.getFile(), 48000, 1, 440, 0.15f));
        expect (desk.player (3).loadFile (song.getFile()));
        desk.player (3).play();
        auto& recorder = engine.getRecorder();
        const auto folder = song.getFile().getSiblingFile (juce::Uuid().toString());
        expect (recorder.startRecording (folder, { true, true, true }, 0));
        in.setSample (0, 3, 0.125f);
        in.setSample (2, 3, 0.25f);
        run();
        recorder.stopRecording();
        expectGreaterThan (out.getMagnitude (0, 1200, 2800), 0.1f);
        expectWithinAbsoluteError (out.getSample (2, 131), 0.125f, 0.0001f);
        expectLessThan (out.getMagnitude (2, 200, 3800), 0.0001f);
        expectLessThan (out.getMagnitude (4, 0, 4096), 0.0001f);
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        for (auto stem : { "*_dry.wav", "*_wet.wav", "*_mix.wav" })
        {
            const auto files = recorder.getLastRecordingDirectory().findChildFiles (juce::File::findFiles, false, stem);
            expectEquals (files.size(), 1);
            if (files.isEmpty()) continue;
            std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (files[0]));
            expect (reader != nullptr);
            if (! reader) continue;
            expect (reader->read (&in, 0, 4096, 0, true, true));
            expectLessThan (in.getMagnitude (0, 0, 131), 0.0001f);
            expectWithinAbsoluteError (in.getSample (0, 131), juce::String (stem).contains ("mix") ? 0.25f : 0.125f, 0.0001f);
            expectLessThan (in.getMagnitude (0, 132, 3900), 0.0001f);
        }
        desk.player (3).unload();
        beginTest ("Arm a muted input with no bus routes plus clean backing, without printing the lead or preview");
        p.channels[keys].mute = true;
        p.channels[keys].routes = 0;
        desk.setPlan (p);
        m.bgmMute = true;
        engine.setMixerParams (m);
        in.clear();
        run();
        expect (engine.getBackingTrackPlayer().loadFile (song.getFile()));
        engine.getBackingTrackPlayer().play();
        juce::Thread::sleep (50);
        const int selected = (1 << keys) | 8;
        expect (recorder.startRecording (folder, RecordStemSelection::fromMask (selected), 0));
        in.setSample (2, 3, 0.25f);
        run();
        recorder.stopRecording();
        expectLessThan (out.getMagnitude (0, 4096), 0.001f);
        auto recorded = StudioTake::scan (folder);
        expectEquals (static_cast<int> (recorded.size()), 2);
        for (auto& take : recorded)
        {
            if (take.folder != recorder.getLastRecordingDirectory()) continue;
            expectEquals (take.mask, selected);
            expectEquals (take.edit.audible (take.mask), selected);
            StudioReader source;
            take.edit.solo = 1 << keys;
            expect (source.open (take) && source.read (in, 0, 4096));
            expectWithinAbsoluteError (in.getSample (0, 131), .25f, .0001f);
            take.edit.solo = 8;
            expect (source.open (take) && source.read (in, 0, 4096));
            expectLessThan (in.getMagnitude (0, 128), .0001f);
            expectGreaterThan (in.getMagnitude (1024, 2048), .12f);
        }
        engine.getBackingTrackPlayer().unload();
        folder.deleteRecursively();
    }

    void testProfessionalChain()
    {
        using namespace voxrack;
        beginTest ("Loudness match compensates the whole insert path, respects latency, and bypass leaves plug-ins intact");
        VoxRackEngine engine;
        engine.prepareForTesting (48000, 128);
        auto& rack = engine.getPluginRack();
        rack.setSlotInstance (0, std::make_unique<LatencyStubPlugin> (0, 2.0f), "loud", "loud");
        juce::AudioBuffer<float> in (1, 4800), mon (2, 4800), out (2, 4800);
        double phase = 0;
        auto run = [&] {
            fillSine (in, 48000, 1000, 0.1f, phase);
            engine.processBlockForTesting (in, mon, out);
            return out.getMagnitude (0, 4800);
        };
        const auto loud = run();
        const auto pluginMeter = rack.performance (0);
        expectWithinAbsoluteError (pluginMeter.outputDb - pluginMeter.inputDb, 6.02f, 0.05f);
        auto p = engine.getVocalChainParams();
        p.match = true;
        engine.setVocalChainParams (p);
        for (int i = 0; i < 28; ++i) run();
        expectWithinAbsoluteError (engine.comparison().gainDb(), -6.02f, 0.25f);
        expectWithinAbsoluteError (run(), loud / 2, 0.004f);
        p.match = false;
        p.bypass = true;
        engine.setVocalChainParams (p);
        run();
        expectWithinAbsoluteError (run(), loud / 2, 0.004f);
        expect (! rack.isSlotBypassed (0));
        rack.setSlotInstance (1, std::make_unique<Delay128Plugin>(), "delay", "delay");
        auto mix = engine.getMixerParams();
        mix.lowLatency = true;
        engine.setMixerParams (mix);
        in.clear();
        engine.processBlockForTesting (in, mon, out);
        in.setSample (0, 0, 0.1f);
        engine.processBlockForTesting (in, mon, out);
        expectGreaterThan (mon.getSample (0, 0), 0.05f);
        expectLessThan (std::abs (out.getSample (0, 0)), 1.0e-5f);
        expectGreaterThan (out.getSample (0, 128), 0.05f);
        p.bypass = false;
        engine.setVocalChainParams (p);
        run();
        expectWithinAbsoluteError (run(), loud, 0.005f);

        beginTest ("Vocal chain round trip restores band parameters, order and matching without overwriting mixer");
        p.dynamicEq.enabled = p.multi.enabled = p.match = true;
        p.dynamicEq.bands[1].freqHz = 1432;
        p.multi.bands[2].ratio = 7;
        p.multi.lowHz = 305;
        p.move (5, 0);
        engine.setVocalChainParams (p);
        juce::TemporaryFile file (".json");
        auto preset = SceneManager::capture (engine);
        preset.name = "Chain";
        preset.id = "chain";
        preset.recall = ScenePreset::voice;
        expect (SceneManager::exportScene (file.getFile(), preset));
        ScenePreset loaded;
        expect (SceneManager::importScene (file.getFile(), loaded));
        engine.setVocalChainParams ({});
        mix.micMute = true;
        engine.setMixerParams (mix);
        SceneManager manager;
        juce::String error;
        expect (manager.applySceneToEngine (loaded, engine, nullptr, error));
        const auto restored = engine.getVocalChainParams();
        expect (restored.match && restored.dynamicEq.enabled && restored.multi.enabled);
        expect (restored.order == p.order && engine.getMixerParams().micMute);
        expectWithinAbsoluteError (restored.dynamicEq.bands[1].freqHz, 1432.0f, 0.01f);
        expectWithinAbsoluteError (restored.multi.bands[2].ratio, 7.0f, 0.01f);
        expectWithinAbsoluteError (restored.multi.lowHz, 305.0f, 0.01f);

        beginTest ("Chain recall fails atomically when an insert is unavailable");
        loaded.recall = ScenePreset::voice | ScenePreset::effects | ScenePreset::rack;
        loaded.plugins = { { "missing", "Missing", false, {} } };
        loaded.vocal.match = false;
        loaded.mixer.reverbSendDb = -7;
        const auto beforeMix = engine.getMixerParams();
        expect (! manager.applySceneToEngine (loaded, engine, nullptr, error, true));
        expect (error.isNotEmpty());
        expect (engine.getVocalChainParams().match);
        expect (rack.getSlotIdentifier (0) == "loud" && rack.getSlotIdentifier (1) == "delay");
        expectEquals (engine.getMixerParams().reverbSendDb, beforeMix.reverbSendDb);

        beginTest ("Legacy and malformed vocal chains default safely");
        auto json = juce::JSON::parse (file.getFile());
        auto& vocal = *json["vocal"].getDynamicObject();
        for (auto key : { "match", "bypass", "order", "multi", "dynamicEq" }) vocal.removeProperty (key);
        expect (file.getFile().replaceWithText (juce::JSON::toString (json)));
        expect (SceneManager::importScene (file.getFile(), loaded));
        expect (! loaded.vocal.match && ! loaded.vocal.bypass && ! loaded.vocal.multi.enabled && ! loaded.vocal.dynamicEq.enabled);
        expect (loaded.vocal.order == VocalChainParams::defaultOrder);
        vocal.setProperty ("order", juce::JSON::parse ("[4,1,2,3,5,99]"));
        vocal.setProperty ("multi", juce::JSON::parse (R"({"lowHz":-500,"bands":[{},{"ratio":1000}]})"));
        expect (file.getFile().replaceWithText (juce::JSON::toString (json)));
        expect (SceneManager::importScene (file.getFile(), loaded));
        expect (loaded.vocal.order == VocalChainParams::defaultOrder);
        expectEquals (loaded.vocal.multi.lowHz, 60.0f);
        expectEquals (loaded.vocal.multi.bands[1].ratio, 20.0f);
    }

    void testLiveMix()
    {
        using namespace voxrack;
        beginTest ("Monitor faders unlink, relink and audition the final mix without touching the stream");
        VoxRackEngine engine;
        engine.prepareForTesting (48000, 128);
        juce::AudioBuffer<float> in (1, 2048), mon (2, 2048), out (2, 2048);
        std::fill_n (in.getWritePointer (0), 2048, 0.2f);
        auto run = [&] { engine.processBlockForTesting (in, mon, out); };
        // Existing JUCE master limiters add makeup below threshold. Check ratios against
        // each bus at unity and demand sample equality only for post-limiter preview.
        run();
        const float unityMon = mon.getSample (0, 2047);
        const float unityOut = out.getSample (0, 2047);
        expectGreaterThan (unityMon, 0.1f);
        expectGreaterThan (unityOut, 0.1f);
        auto mix = engine.getMixerParams();
        mix.micFaderDb = -6.0206f;
        mix.streamVolumeDb = -6.0206f;
        mix.cue[Cue::voice] = { false, 0 };
        engine.setMixerParams (mix);
        run();
        expectWithinAbsoluteError (mon.getSample (0, 2047), unityMon, 0.0001f);
        expectWithinAbsoluteError (out.getSample (0, 2047), unityOut * 0.25f, 0.0001f);
        engine.setStreamPreview (true);
        run();
        expectWithinAbsoluteError (mon.getSample (0, 2047), unityOut * 0.25f, 0.0001f);
        expectWithinAbsoluteError (out.getSample (0, 2047), unityOut * 0.25f, 0.0001f);
        for (int n = 1024; n < 2048; ++n)
            expectWithinAbsoluteError (mon.getSample (0, n), out.getSample (0, n), 1.0e-6f);
        engine.setStreamPreview (false);
        mix.cue[Cue::voice].linked = true;
        engine.setMixerParams (mix);
        run();
        expectWithinAbsoluteError (mon.getSample (0, 2047), unityMon * 0.5f, 0.0001f);
        mix.cue[Cue::voice] = { false, 6 };
        mix.micMute = true;
        engine.setMixerParams (mix);
        run();
        expectWithinAbsoluteError (mon.getSample (0, 2047), 0.0f, 0.0001f);

        beginTest ("Low latency retains zero-latency prefix while the stream keeps the delayed rack and PDC");
        auto& rack = engine.getPluginRack();
        rack.setSlotInstance (0, std::make_unique<LatencyStubPlugin> (0, 0.5f), "prefix", "prefix");
        rack.setSlotInstance (1, std::make_unique<LatencyStubPlugin> (512, 0.25f), "slow", "slow");
        mix = {};
        mix.lowLatency = true;
        engine.setMixerParams (mix);
        run();
        expectWithinAbsoluteError (mon.getSample (0, 2047), unityMon * 0.5f, 0.0001f);
        expectWithinAbsoluteError (out.getSample (0, 2047), unityOut * 0.125f, 0.0001f);
        expectEquals (rack.getTotalLatencySamples(), 512);
        expect (! rack.isSlotBypassed (1));
        engine.setStreamPreview (true);
        run();
        expectWithinAbsoluteError (mon.getSample (0, 2047), unityOut * 0.125f, 0.0001f);
        engine.setStreamPreview (false);
        mix.lowLatency = false;
        engine.setMixerParams (mix);
        run();
        expectWithinAbsoluteError (mon.getSample (0, 2047), unityOut * 0.125f, 0.0001f);

        beginTest ("Monitor-only delay send cannot leak into stream and follows software monitor gate");
        rack.clearSlot (0);
        rack.clearSlot (1);
        mix.micFaderDb = -60;
        mix.cue[Cue::delay] = { false, 0 };
        engine.setDelayParams ({ true, 20, 0, 5000, 1 });
        engine.setMixerParams (mix);
        run();
        run();
        expectGreaterThan (mon.getMagnitude (0, 2048), 0.1f);
        expectLessThan (out.getMagnitude (0, 2048), 1.0e-6f);
        mix.softwareMonitorEnabled = false;
        engine.setMixerParams (mix);
        run();
        expectLessThan (mon.getMagnitude (1024, 1024), 1.0e-6f);

        beginTest ("Unlinked backing fader remains audible when the stream fader is down");
        juce::TemporaryFile music (".wav");
        expect (writeSineWavFile (music.getFile(), 48000, 1, 440, 0.15f));
        auto& player = engine.getBackingTrackPlayer();
        expect (player.loadFile (music.getFile()));
        mix.bgmFaderDb = -60;
        mix.cue[Cue::backing] = { false, 0 };
        engine.setMixerParams (mix);
        run();
        player.play();
        run();
        expectGreaterThan (mon.getMagnitude (0, 2048), 0.12f);
        expectLessThan (out.getMagnitude (0, 2048), 0.0001f);
        player.unload();
    }

    void testImpulseTiming()
    {
        using namespace voxrack;
        beginTest ("Low-latency cue leads the delayed voice and the PDC-aligned soundboard by 128 samples");
        VoxRackEngine engine;
        engine.prepareForTesting (48000, 64);
        engine.getPluginRack().setSlotInstance (0, std::make_unique<Delay128Plugin>(), "slow", "slow");
        auto mix = engine.getMixerParams();
        mix.lowLatency = true;
        engine.setMixerParams (mix);
        juce::TemporaryFile clip (".wav");
        expect (writeImpulseWavFile (clip.getFile(), 48000, 2048, 512, 0.1f));
        expect (engine.soundboard().load (0, clip.getFile()));
        juce::AudioBuffer<float> in (1, 2048), mon (2, 2048), out (2, 2048);
        in.clear();
        auto run = [&] { engine.processBlockForTesting (in, mon, out); };
        run();
        in.setSample (0, 0, 0.1f);
        engine.soundboard().trigger (0);
        run();
        for (const int n : { 0, 512 })
        {
            expectGreaterThan (mon.getSample (0, n), 0.05f);
            expectLessThan (std::abs (out.getSample (0, n)), 1.0e-6f);
            expectGreaterThan (out.getSample (0, n + 128), 0.05f);
            expectLessThan (std::abs (mon.getSample (0, n + 128)), 1.0e-6f);
        }
        mix.lowLatency = false;
        engine.setMixerParams (mix);
        run();
        run();
        expectLessThan (std::abs (mon.getSample (0, 0)), 1.0e-6f);
        expectGreaterThan (mon.getSample (0, 128), 0.05f);
    }

    void testSoundboard()
    {
        using namespace voxrack;
        beginTest ("Soundboard resamples custom clips and routes them independently of software sidetone");
        VoxRackEngine engine;
        engine.prepareForTesting (48000, 128);
        auto& board = engine.soundboard();
        juce::TemporaryFile file (".wav");
        expect (writeSineWavFile (file.getFile(), 24000, 0.25, 1000, 0.2f));
        expect (board.load (0, file.getFile()));
        expect (! board.load (0, juce::File()));
        auto mix = engine.getMixerParams();
        mix.softwareMonitorEnabled = false;
        mix.cue[Cue::pads] = { false, -6.0206f };
        engine.setMixerParams (mix);
        juce::AudioBuffer<float> in (1, 4800), mon (2, 4800), out (2, 4800);
        in.clear();
        auto run = [&] { engine.processBlockForTesting (in, mon, out); };
        run();
        board.setRoute (0, Soundboard::both);
        board.trigger (0);
        run();
        const auto reference = computeToneDb (out, 0, 48000, 1000);
        expectGreaterThan (reference, -18.0f);
        board.setRoute (0, Soundboard::monitor);
        board.trigger (0);
        run();
        expectWithinAbsoluteError (computeToneDb (mon, 0, 48000, 1000), reference - 6.0206f, 0.3f);
        expectLessThan (out.getMagnitude (0, 4800), 0.00001f);
        board.stopAll();
        run();
        expect (! board.playing (0));
        expectLessThan (mon.getMagnitude (1024, 3700), 0.00001f);
        board.setRoute (0, Soundboard::stream);
        board.setGain (0, -6.0206f);
        board.trigger (0);
        run();
        expectWithinAbsoluteError (computeToneDb (out, 0, 48000, 1000), reference - 6.0206f, 0.3f);
        expectLessThan (mon.getMagnitude (0, 4800), 0.00001f);
        run();
        expect (board.playing (0));
        run();
        expect (! board.playing (0));

        beginTest ("Pads record to mix only and audition never writes to dry or wet stems");
        const auto folder = file.getFile().getSiblingFile (juce::Uuid().toString());
        auto& recorder = engine.getRecorder();
        expect (recorder.startRecording (folder, { true, true, true }, 0));
        board.trigger (0);
        engine.setStreamPreview (true);
        run();
        expectGreaterThan (mon.getMagnitude (1024, 3700), 0.08f);
        recorder.stopRecording();
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        for (auto stem : { "*_dry.wav", "*_wet.wav", "*_mix.wav" })
        {
            const auto files = recorder.getLastRecordingDirectory().findChildFiles (juce::File::findFiles, false, stem);
            expectEquals (files.size(), 1);
            if (files.isEmpty()) continue;
            std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (files[0]));
            expect (reader != nullptr);
            if (! reader) continue;
            expect (reader->read (&mon, 0, 4800, 0, true, true));
            if (juce::String (stem).contains ("mix"))
                expectGreaterThan (mon.getMagnitude (0, 4800), 0.08f);
            else
                expectLessThan (mon.getMagnitude (0, 4800), 1.0e-5f);
        }
        folder.deleteRecursively();

        beginTest ("Pad assignments and mix restore without triggering playback or preview");
        SessionState state;
        state.snapshot = SceneManager::capture (engine);
        state.snapshot.mixer.lowLatency = true;
        state.pads = board.settings();
        juce::TemporaryFile config (".json");
        expect (state.save (config.getFile()));
        SessionState loaded;
        expect (loaded.load (config.getFile()));
        expect (loaded.snapshot.mixer.lowLatency && ! loaded.snapshot.mixer.cue[Cue::pads].linked);
        expectWithinAbsoluteError (loaded.snapshot.mixer.cue[Cue::pads].db, -6.0206f, 0.001f);
        Soundboard second;
        expect (second.restore (loaded.pads).isEmpty());
        expect (second.settings()[0].path == file.getFile().getFullPathName());
        expect (second.settings()[0].route == Soundboard::stream && ! second.playing (0));
        expectWithinAbsoluteError (second.settings()[0].gainDb, -6.0206f, 0.001f);
    }

    void testPadChanges()
    {
        using namespace voxrack;
        beginTest ("Missing pads stay silent and concurrent playback survives repeated replacement and stop");
        Soundboard board;
        auto settings = board.settings();
        settings[0] = { "missing.wav", -4, Soundboard::monitor };
        expectEquals (board.restore (settings).size(), 1);
        expect (board.name (0).contains ("missing"));
        expect (board.settings()[0].route == Soundboard::monitor);
        juce::AudioBuffer<float> cue (2, 64), program (2, 64);
        board.trigger (0);
        board.render (cue, program);
        expect (! board.playing (0));
        expectEquals (cue.getMagnitude (0, 64), 0.0f);
        juce::TemporaryFile file (".wav");
        expect (writeSineWavFile (file.getFile(), 44100, 0.02, 440, 0.2f));
        std::atomic<int> blocks { 0 };
        std::atomic<bool> done { false }, finite { true };
        std::thread audio ([&]
        {
            do
            {
                board.render (cue, program);
                for (int n = 0; n < 64; ++n)
                    if (! std::isfinite (cue.getSample (0, n) + program.getSample (0, n)))
                        finite = false;
                ++blocks;
            } while (! done);
        });
        for (int i = 0; i < 128; ++i)
        {
            if (i % 2 == 0) board.useDefault (0);
            else expect (board.load (0, file.getFile()));
            board.trigger (0);
            board.trigger (i % Soundboard::count);
            if (i % 5 == 0) board.stopAll();
            const int previous = blocks.load();
            while (previous == blocks.load()) std::this_thread::yield();
        }
        done = true;
        audio.join();
        expect (finite.load());
        board.stopAll();
        for (int i = 0; i < 4; ++i) board.render (cue, program);
        for (int i = 0; i < Soundboard::count; ++i) expect (! board.playing (i));
        expectEquals (cue.getMagnitude (0, 64) + program.getMagnitude (0, 64), 0.0f);
    }

    void testDynamicLatency()
    {
        beginTest ("Plugin latency changes reach PDC without republishing the chain");
        voxrack::VoxRackEngine engine;
        engine.prepareForTesting (48000, 256);
        auto& rack = engine.getPluginRack();
        auto plugin = std::make_unique<LatencyStubPlugin> (64);
        auto* instance = plugin.get();
        rack.setSlotInstance (0, std::move (plugin), "Stub", "stub");
        juce::AudioBuffer<float> block (2, 256);
        block.clear();
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile (juce::Uuid().toString());
        auto& recorder = engine.getRecorder();
        expect (recorder.startRecording (dir, { true, false, false }, 64));
        instance->setLatencySamples (1024);
        juce::AudioBuffer<float> monitor (2, 256), stream (2, 256);
        block.setSample (0, 0, 0.5f);
        for (int n = 0; n < 5; ++n)
        {
            engine.processBlockForTesting (block, monitor, stream);
            block.clear();
        }
        recorder.stopRecording();
        const auto dry = recorder.getLastRecordingDirectory().getChildFile ("voxrack_dry.wav");
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        {
            std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (dry));
            expect (reader != nullptr);
            if (reader)
            {
                expect (reader->read (&block, 0, 256, 1024, true, true));
                expectWithinAbsoluteError (block.getSample (0, 0), 0.5f, 0.0001f);
            }
        }
        dir.deleteRecursively();
        expectEquals (rack.getTotalLatencySamples(), 1024);
        rack.setSlotBypassed (0, true);
        instance->setLatencySamples (512);
        rack.process (block);
        expectEquals (rack.getTotalLatencySamples(), 0);
    }

    void testPresetProtection()
    {
        beginTest ("Invalid preset files survive load and shutdown");
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile (juce::Uuid().toString());
        dir.createDirectory();
        const auto file = dir.getChildFile ("scenes.json");
        for (const auto* broken : { R"({"presets":[)", R"({"presets":[{}]})" })
        {
            expect (file.replaceWithText (broken));
            voxrack::SceneManager manager;
            expect (manager.loadUserPresets (file).failed());
            expect (manager.saveUserPresets (file).failed());
            expectEquals (file.loadFileAsString(), juce::String (broken));
        }
        file.deleteFile();

        beginTest ("A stale instance cannot overwrite another instance's presets");
        voxrack::SceneManager first, second, reader;
        first.loadUserPresets (file);
        second.loadUserPresets (file);
        voxrack::ScenePreset preset;
        preset.id = "a";
        preset.name = "A";
        first.addOrUpdateUserPreset (preset);
        first.saveUserPresets (file);
        second.saveUserPresets (file);
        reader.loadUserPresets (file);
        expectEquals (static_cast<int> (reader.getUserPresets().size()), 1);
        preset.id = "b";
        second.addOrUpdateUserPreset (preset);
        expect (second.saveUserPresets (file).failed());
        reader.loadUserPresets (file);
        expect (! reader.getUserPresets().empty() && reader.getUserPresets().front().id == "a");

        beginTest ("A successful edit backs up the previous scene file");
        const auto previous = file.loadFileAsString();
        expect (first.storePreset (file, preset).wasOk());
        expectEquals (dir.getChildFile ("scenes.json.bak").loadFileAsString(), previous);
        expect (first.removeStoredPreset (file, "a").wasOk());
        expect (reader.loadUserPresets (file).wasOk());
        expectEquals (static_cast<int> (reader.getUserPresets().size()), 1);
        expect (! reader.getUserPresets().empty() && reader.getUserPresets().front().id == "b");
        dir.deleteRecursively();
    }

    void testSteadyMicGain()
    {
        beginTest ("Mic gain remains applied after the smoothing ramp ends");
        voxrack::VoxRackEngine engine;
        engine.prepareForTesting (48000.0, 256);
        juce::AudioBuffer<float> input (1, 256), monitor (2, 256), stream (2, 256);
        std::fill_n (input.getWritePointer (0), 256, 0.125f);
        auto mixer = engine.getMixerParams();
        mixer.streamLimiterEnabled = false;
        for (const auto gain : { 6.0f, -12.0f })
        {
            mixer.micGainDb = gain;
            engine.setMixerParams (mixer);
            for (int block = 0; block < 8; ++block)
                engine.processBlockForTesting (input, monitor, stream);
            for (int ch = 0; ch < 2; ++ch)
                expectWithinAbsoluteError (stream.getSample (ch, 255),
                                           gain > 0 ? 0.249408f : 0.031399f, 0.00001f);
        }
    }

    void testMonoToStereoMic()
    {
        beginTest ("Mono-to-Stereo Mic produces equal non-zero L and R on streamOut");

        voxrack::VoxRackEngine engine;
        constexpr double sampleRate = 48000.0;
        constexpr int blockSize = 256;
        engine.prepareForTesting (sampleRate, blockSize);

        voxrack::MixerParams mixer {};
        mixer.micGainDb = 0.0f;
        mixer.micMonoToStereo = true;
        mixer.micFaderDb = 0.0f;
        mixer.micMute = false;
        mixer.micSolo = false;
        mixer.reverbSendDb = -60.0f;
        mixer.delaySendDb = -60.0f;
        mixer.bgmFaderDb = 0.0f;
        mixer.bgmMute = true;
        mixer.fxFaderDb = 0.0f;
        mixer.fxMute = true;
        mixer.monitorVolumeDb = 0.0f;
        mixer.softwareMonitorEnabled = true;
        mixer.streamVolumeDb = 0.0f;
        mixer.streamLimiterEnabled = true;
        mixer.streamLimiterCeilingDb = -1.0f;
        engine.setMixerParams (mixer);

        juce::AudioBuffer<float> micIn (1, blockSize);
        juce::AudioBuffer<float> monitorOut (2, blockSize);
        juce::AudioBuffer<float> streamOut (2, blockSize);

        const float amp = juce::Decibels::decibelsToGain (-6.0f);
        double phase = 0.0;

        for (int b = 0; b < 4; ++b)
        {
            fillSine (micIn, sampleRate, 1000.0, amp, phase);
            monitorOut.clear();
            streamOut.clear();
            engine.processBlockForTesting (micIn, monitorOut, streamOut);
        }

        const float peakL = streamOut.getMagnitude (0, 0, blockSize);
        const float peakR = streamOut.getMagnitude (1, 0, blockSize);

        expectGreaterThan (peakL, 0.35f);
        expectGreaterThan (peakR, 0.35f);
        expectWithinAbsoluteError (peakL, peakR, 1.0e-5f);

        const float* left = streamOut.getReadPointer (0);
        const float* right = streamOut.getReadPointer (1);
        for (int i = 0; i < blockSize; ++i)
        {
            expect (std::isfinite (left[i]) && std::isfinite (right[i]));
            expectWithinAbsoluteError (left[i], right[i], 1.0e-5f);
        }
    }

    void testDualBusMonitorVsStreamIsolation()
    {
        beginTest ("Dual-Bus Monitor vs. Stream Isolation");

        const juce::File tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                       .getChildFile ("voxrack_test_dualbus_" + juce::Uuid().toString());
        expect (tempDir.createDirectory().wasOk());
        const juce::File bgmFile = tempDir.getChildFile ("bgm_440hz.wav");

        constexpr double sampleRate = 48000.0;
        constexpr int blockSize = 512;
        constexpr double bgmFreqHz = 5.0 * (sampleRate / static_cast<double> (blockSize));   // 468.75 Hz (exact DFT bin 5)
        constexpr double micFreqHz = 16.0 * (sampleRate / static_cast<double> (blockSize));  // 1500.0 Hz (exact DFT bin 16)
        const float bgmAmp = juce::Decibels::decibelsToGain (-12.0f);
        expect (writeSineWavFile (bgmFile, sampleRate, 2.0, bgmFreqHz, bgmAmp));

        voxrack::VoxRackEngine engine;
        engine.prepareForTesting (sampleRate, blockSize);

        expect (engine.getBackingTrackPlayer().loadFile (bgmFile));
        engine.getBackingTrackPlayer().setLooping (true);
        engine.getBackingTrackPlayer().play();

        voxrack::ReverbParams rev {};
        rev.enabled = true;
        rev.roomSize = 0.5f;
        rev.damping = 0.5f;
        rev.preDelayMs = 10.0f;
        rev.wetLevel = 0.4f;
        engine.setReverbParams (rev);

        voxrack::MixerParams mixer {};
        mixer.micGainDb = 0.0f;
        mixer.micMonoToStereo = true;
        mixer.micFaderDb = 0.0f;
        mixer.micMute = false;
        mixer.micSolo = false;
        mixer.reverbSendDb = -6.0f;
        mixer.delaySendDb = -60.0f;
        mixer.bgmFaderDb = 0.0f;
        mixer.bgmMute = true; // First verify Mic+FX isolation directly when BGM is muted
        mixer.fxFaderDb = 0.0f;
        mixer.fxMute = false;
        mixer.monitorVolumeDb = 0.0f;
        mixer.softwareMonitorEnabled = false;
        mixer.streamVolumeDb = 0.0f;
        mixer.streamLimiterEnabled = true;
        mixer.streamLimiterCeilingDb = -1.0f;
        engine.setMixerParams (mixer);

        juce::AudioBuffer<float> micIn (1, blockSize);
        juce::AudioBuffer<float> monitorOut (2, blockSize);
        juce::AudioBuffer<float> streamOut (2, blockSize);

        const float micAmp = juce::Decibels::decibelsToGain (-6.0f);
        double micPhase = 0.0;

        for (int b = 0; b < 8; ++b)
        {
            fillSine (micIn, sampleRate, micFreqHz, micAmp, micPhase);
            engine.processBlockForTesting (micIn, monitorOut, streamOut);
        }

        const float monitorSilentPeakDb = juce::Decibels::gainToDecibels (
            monitorOut.getMagnitude (0, blockSize), -120.0f);
        const float streamVocalPeakDb = juce::Decibels::gainToDecibels (
            streamOut.getMagnitude (0, blockSize), -120.0f);

        expectLessThan (monitorSilentPeakDb, -90.0f);
        expectGreaterThan (streamVocalPeakDb, -12.0f);

        // Now unmute BGM while keeping softwareMonitorEnabled = false.
        // Compare monitorOut with active Mic+FX vs. silent Mic from identical BGM position
        // to prove Mic+FX contribution in monitorOut is < -90 dBFS while BGM is present.
        mixer.bgmMute = false;
        mixer.softwareMonitorEnabled = false;
        engine.setMixerParams (mixer);

        engine.getBackingTrackPlayer().setPositionSeconds (0.0);
        juce::Thread::sleep (50);
        for (int b = 0; b < 16; ++b)
        {
            fillSine (micIn, sampleRate, micFreqHz, micAmp, micPhase);
            engine.processBlockForTesting (micIn, monitorOut, streamOut);
        }

        const juce::AudioBuffer<float> monitorWithMic (monitorOut);
        const float monBgmDb = computeToneDb (monitorWithMic, 0, sampleRate, bgmFreqHz);
        const float strBgmDb = computeToneDb (streamOut, 0, sampleRate, bgmFreqHz);
        const float strMicDb = computeToneDb (streamOut, 0, sampleRate, micFreqHz);

        // Repeat from the same BGM position with silent mic to measure pure BGM on monitorOut
        juce::AudioBuffer<float> silentMic (1, blockSize);
        silentMic.clear();
        engine.prepareForTesting (sampleRate, blockSize);
        engine.setReverbParams (rev);
        engine.setMixerParams (mixer);
        engine.getBackingTrackPlayer().setPositionSeconds (0.0);
        engine.getBackingTrackPlayer().play();
        juce::Thread::sleep (50);

        juce::AudioBuffer<float> monitorPureBgm (2, blockSize);
        juce::AudioBuffer<float> streamPureBgm (2, blockSize);
        for (int b = 0; b < 16; ++b)
            engine.processBlockForTesting (silentMic, monitorPureBgm, streamPureBgm);

        float maxDiff = 0.0f;
        for (int ch = 0; ch < 2; ++ch)
        {
            const float* a = monitorWithMic.getReadPointer (ch);
            const float* bPtr = monitorPureBgm.getReadPointer (ch);
            for (int i = 0; i < blockSize; ++i)
                maxDiff = std::max (maxDiff, std::abs (a[i] - bPtr[i]));
        }
        const float micLeakInMonitorDb = juce::Decibels::gainToDecibels (maxDiff, -120.0f);

        expectGreaterThan (monBgmDb, -20.0f);
        expectLessThan (micLeakInMonitorDb, -90.0f);
        expectGreaterThan (strBgmDb, -20.0f);
        expectGreaterThan (strMicDb, -15.0f);

        // Now enable softwareMonitorEnabled = true: both Monitor and Stream contain Mic+FX+BGM
        mixer.softwareMonitorEnabled = true;
        engine.setMixerParams (mixer);

        for (int b = 0; b < 8; ++b)
        {
            fillSine (micIn, sampleRate, micFreqHz, micAmp, micPhase);
            engine.processBlockForTesting (micIn, monitorOut, streamOut);
        }

        const float monOnBgmDb = computeToneDb (monitorOut, 0, sampleRate, bgmFreqHz);
        const float monOnMicDb = computeToneDb (monitorOut, 0, sampleRate, micFreqHz);
        const float strOnBgmDb = computeToneDb (streamOut, 0, sampleRate, bgmFreqHz);
        const float strOnMicDb = computeToneDb (streamOut, 0, sampleRate, micFreqHz);

        expectGreaterThan (monOnBgmDb, -20.0f);
        expectGreaterThan (monOnMicDb, -15.0f);
        expectGreaterThan (strOnBgmDb, -20.0f);
        expectGreaterThan (strOnMicDb, -15.0f);

        engine.getBackingTrackPlayer().unload();
        tempDir.deleteRecursively();
    }

    void testSampleRateChangeWhileRecording()
    {
        beginTest ("Sample-rate change while recording stops recording cleanly with zero NaN/Inf");

        const juce::File tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                       .getChildFile ("voxrack_test_srchange_" + juce::Uuid().toString());
        expect (tempDir.createDirectory().wasOk());

        voxrack::VoxRackEngine engine;
        engine.prepareForTesting (48000.0, 256);

        voxrack::RecordStemSelection sel {};
        sel.recordDry = true;
        sel.recordWet = true;
        sel.recordMix = true;
        expect (engine.getRecorder().startRecording (tempDir, sel, 0));
        expect (engine.getRecorder().isRecording());

        juce::AudioBuffer<float> micIn48 (1, 256);
        juce::AudioBuffer<float> monOut48 (2, 256);
        juce::AudioBuffer<float> strOut48 (2, 256);
        double phase = 0.0;

        for (int b = 0; b < 4; ++b)
        {
            fillSine (micIn48, 48000.0, 440.0, 0.5f, phase);
            engine.processBlockForTesting (micIn48, monOut48, strOut48);
        }

        // Re-prepare at 44100 Hz while recording is active
        engine.prepareForTesting (44100.0, 512);

        expect (! engine.getRecorder().isRecording());
        expectWithinAbsoluteError (engine.getCurrentSampleRate(), 44100.0, 1.0e-6);
        expectEquals (engine.getCurrentBufferSize(), 512);
        expectWithinAbsoluteError (engine.getRecorder().getRecordedSeconds(), 1024.0 / 48000, 1.0e-8);

        juce::AudioBuffer<float> micIn44 (1, 512);
        juce::AudioBuffer<float> monOut44 (2, 512);
        juce::AudioBuffer<float> strOut44 (2, 512);

        for (int b = 0; b < 6; ++b)
        {
            fillSine (micIn44, 44100.0, 440.0, 0.5f, phase);
            engine.processBlockForTesting (micIn44, monOut44, strOut44);

            for (int ch = 0; ch < 2; ++ch)
            {
                const float* mon = monOut44.getReadPointer (ch);
                const float* str = strOut44.getReadPointer (ch);
                for (int i = 0; i < 512; ++i)
                {
                    expect (std::isfinite (mon[i]));
                    expect (std::isfinite (str[i]));
                }
            }
        }

        beginTest ("A device stop and immediate restart disarm monitoring before the next UI tick");
        auto mix = engine.getMixerParams();
        mix.softwareMonitorEnabled = true;
        engine.setMixerParams (mix);
        engine.setStreamPreview (true);
        expect (engine.getRecorder().startRecording (tempDir, sel, 0));
        engine.processBlockForTesting (micIn44, monOut44, strOut44);
        engine.audioDeviceStopped();
        expect (! engine.getRecorder().isRecording() && ! engine.streamPreview());
        expectWithinAbsoluteError (engine.takeInputPeak(), 0.f, 0.0001f);
        expectLessThan (engine.getMeterLevels().streamPeakDb, -90.f);
        engine.audioDeviceAboutToStart (nullptr);
        expect (! engine.getMixerParams().softwareMonitorEnabled);
        engine.processBlockForTesting (micIn48, monOut48, strOut48);
        expectLessThan (monOut48.getMagnitude (0, 256), 1.e-6f);
        expectGreaterThan (strOut48.getMagnitude (0, 256), 0.01f);
        expectWithinAbsoluteError (engine.getRecorder().getRecordedSeconds(), 512.0 / 44100, 1.0e-8);

        beginTest ("A device error without a stop notification finalises the take and disarms monitoring");
        engine.takeMonitorDisarmed();
        engine.setMixerParams (mix);
        engine.setStreamPreview (true);
        expect (engine.getRecorder().startRecording (tempDir, sel, 0));
        engine.processBlockForTesting (micIn48, monOut48, strOut48);
        engine.audioDeviceError ("CoreAudio input disappeared");
        expect (! engine.getRecorder().isRecording(), "error left a recording running without callbacks");
        expect (! engine.getMixerParams().softwareMonitorEnabled && ! engine.streamPreview());
        expect (engine.takeMonitorDisarmed());
        engine.audioDeviceStopped(); // Some backends also send a late stop.
        expectWithinAbsoluteError (engine.getRecorder().getRecordedSeconds(), 256.0 / 48000, 1.0e-8);

        beginTest ("An off-thread error followed by immediate reconnection cannot rearm the monitor");
        engine.setMixerParams (mix);
        engine.setStreamPreview (true);
        std::thread driver ([&engine] { engine.audioDeviceError ("device removed"); });
        driver.join();
        engine.audioDeviceAboutToStart (nullptr);
        expect (! engine.getMixerParams().softwareMonitorEnabled && ! engine.streamPreview());
        expect (engine.takeMonitorDisarmed());
        tempDir.deleteRecursively();
    }

    void testFactoryPresetsAndJsonRoundTrip()
    {
        beginTest ("Factory presets & JSON round-trip preserve all fields and plugin snapshots");

        const auto factory = voxrack::SceneManager::createFactoryPresets();
        expectEquals (static_cast<int> (factory.size()), 4);

        const juce::StringArray expectedNames {
            juce::String::fromUTF8 ("直播聊天"),
            juce::String::fromUTF8 ("流行唱歌"),
            juce::String::fromUTF8 ("清唱录制"),
            juce::String::fromUTF8 ("纯干声")
        };

        for (int i = 0; i < expectedNames.size(); ++i)
        {
            expectEquals (factory[static_cast<size_t> (i)].name, expectedNames[i]);
            expect (factory[static_cast<size_t> (i)].isFactory);
            expect (factory[static_cast<size_t> (i)].id.isNotEmpty());
        }

        // Build a fully populated custom user preset
        voxrack::ScenePreset custom {};
        custom.id = "user-custom-1";
        custom.name = juce::String::fromUTF8 ("我的专属预设");
        custom.isFactory = false;

        custom.mixer.micGainDb = 6.5f;
        custom.mixer.micMonoToStereo = false;
        custom.mixer.micFaderDb = -1.5f;
        custom.mixer.micMute = true;
        custom.mixer.micSolo = true;
        custom.mixer.reverbSendDb = -9.5f;
        custom.mixer.delaySendDb = -15.25f;
        custom.mixer.bgmFaderDb = -4.0f;
        custom.mixer.bgmMute = true;
        custom.mixer.fxFaderDb = -2.5f;
        custom.mixer.fxMute = true;
        custom.mixer.monitorVolumeDb = -3.0f;
        custom.mixer.softwareMonitorEnabled = false;
        custom.mixer.streamVolumeDb = -0.5f;
        custom.mixer.streamLimiterEnabled = false;
        custom.mixer.streamLimiterCeilingDb = -2.0f;

        custom.vocal.gate = { true, -38.0f, 3.0f, 120.0f, 45.0f, -36.0f };
        custom.vocal.eq.enabled = true;
        custom.vocal.eq.hpfHz = 95.0f;
        custom.vocal.eq.lowShelf = { 130.0f, -1.5f, 0.8f };
        custom.vocal.eq.mid1 = { 650.0f, -2.0f, 1.4f };
        custom.vocal.eq.mid2 = { 3200.0f, 3.0f, 1.2f };
        custom.vocal.eq.highShelf = { 9500.0f, 2.5f, 0.75f };
        custom.vocal.comp = { true, -16.5f, 4.2f, 8.0f, 95.0f, 3.5f };
        custom.vocal.deEsser = { true, 6800.0f, -21.0f, 9.0f };

        custom.reverb = { true, 0.72f, 0.41f, 28.0f, 0.48f };
        custom.delay = { true, 310.0f, 0.32f, 3500.0f, 0.27f };
        custom.ducker = { true, -28.0f, -14.0f, 180.0f };

        voxrack::PluginSlotSnapshot snap0 {};
        snap0.identifierString = "vst3://Vendor/AutoTune";
        snap0.name = "AutoTune";
        snap0.bypassed = false;
        snap0.stateBase64 = "SGVsbG9Wb3hSYWNr";

        voxrack::PluginSlotSnapshot snap1 {};
        snap1.identifierString = "au://Vendor/WarmEQ";
        snap1.name = "WarmEQ";
        snap1.bypassed = true;
        snap1.stateBase64 = "V2FybUVRU3RhdGU=";

        custom.plugins.push_back (snap0);
        custom.plugins.push_back (snap1);

        const juce::File tempFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                        .getChildFile ("voxrack_presets_" + juce::Uuid().toString() + ".json");

        voxrack::SceneManager writerMgr;
        writerMgr.addOrUpdateUserPreset (custom);
        writerMgr.saveUserPresets (tempFile);
        expect (tempFile.existsAsFile());

        voxrack::SceneManager readerMgr;
        readerMgr.loadUserPresets (tempFile);
        expectEquals (static_cast<int> (readerMgr.getUserPresets().size()), 1);

        const auto& loaded = readerMgr.getUserPresets()[0];
        expectEquals (loaded.id, custom.id);
        expectEquals (loaded.name, custom.name);
        expect (! loaded.isFactory);

        expectWithinAbsoluteError (loaded.mixer.micGainDb, custom.mixer.micGainDb, 1.0e-5f);
        expect (loaded.mixer.micMonoToStereo == custom.mixer.micMonoToStereo);
        expectWithinAbsoluteError (loaded.mixer.micFaderDb, custom.mixer.micFaderDb, 1.0e-5f);
        expect (loaded.mixer.micMute == custom.mixer.micMute);
        expect (loaded.mixer.micSolo == custom.mixer.micSolo);
        expectWithinAbsoluteError (loaded.mixer.reverbSendDb, custom.mixer.reverbSendDb, 1.0e-5f);
        expectWithinAbsoluteError (loaded.mixer.delaySendDb, custom.mixer.delaySendDb, 1.0e-5f);
        expectWithinAbsoluteError (loaded.mixer.bgmFaderDb, custom.mixer.bgmFaderDb, 1.0e-5f);
        expect (loaded.mixer.bgmMute == custom.mixer.bgmMute);
        expectWithinAbsoluteError (loaded.mixer.fxFaderDb, custom.mixer.fxFaderDb, 1.0e-5f);
        expect (loaded.mixer.fxMute == custom.mixer.fxMute);
        expectWithinAbsoluteError (loaded.mixer.monitorVolumeDb, custom.mixer.monitorVolumeDb, 1.0e-5f);
        expect (loaded.mixer.softwareMonitorEnabled == custom.mixer.softwareMonitorEnabled);
        expectWithinAbsoluteError (loaded.mixer.streamVolumeDb, custom.mixer.streamVolumeDb, 1.0e-5f);
        expect (loaded.mixer.streamLimiterEnabled == custom.mixer.streamLimiterEnabled);
        expectWithinAbsoluteError (loaded.mixer.streamLimiterCeilingDb, custom.mixer.streamLimiterCeilingDb, 1.0e-5f);

        expect (loaded.vocal.gate.enabled == custom.vocal.gate.enabled);
        expectWithinAbsoluteError (loaded.vocal.gate.thresholdDb, custom.vocal.gate.thresholdDb, 1.0e-5f);
        expect (loaded.vocal.eq.enabled == custom.vocal.eq.enabled);
        expectWithinAbsoluteError (loaded.vocal.eq.hpfHz, custom.vocal.eq.hpfHz, 1.0e-5f);
        expectWithinAbsoluteError (loaded.vocal.eq.mid2.gainDb, custom.vocal.eq.mid2.gainDb, 1.0e-5f);
        expect (loaded.vocal.comp.enabled == custom.vocal.comp.enabled);
        expectWithinAbsoluteError (loaded.vocal.comp.ratio, custom.vocal.comp.ratio, 1.0e-5f);
        expect (loaded.vocal.deEsser.enabled == custom.vocal.deEsser.enabled);
        expectWithinAbsoluteError (loaded.vocal.deEsser.maxReductionDb, custom.vocal.deEsser.maxReductionDb, 1.0e-5f);

        expect (loaded.reverb.enabled == custom.reverb.enabled);
        expectWithinAbsoluteError (loaded.reverb.roomSize, custom.reverb.roomSize, 1.0e-5f);
        expect (loaded.delay.enabled == custom.delay.enabled);
        expectWithinAbsoluteError (loaded.delay.timeMs, custom.delay.timeMs, 1.0e-5f);
        expect (loaded.ducker.enabled == custom.ducker.enabled);
        expectWithinAbsoluteError (loaded.ducker.depthDb, custom.ducker.depthDb, 1.0e-5f);

        expectEquals (static_cast<int> (loaded.plugins.size()), 2);
        expectEquals (loaded.plugins[0].identifierString, snap0.identifierString);
        expectEquals (loaded.plugins[0].name, snap0.name);
        expect (loaded.plugins[0].bypassed == snap0.bypassed);
        expectEquals (loaded.plugins[0].stateBase64, snap0.stateBase64);
        expectEquals (loaded.plugins[1].identifierString, snap1.identifierString);
        expectEquals (loaded.plugins[1].name, snap1.name);
        expect (loaded.plugins[1].bypassed == snap1.bypassed);
        expectEquals (loaded.plugins[1].stateBase64, snap1.stateBase64);

        // Test rename and delete
        expect (readerMgr.renameUserPreset (custom.id, juce::String::fromUTF8 ("重命名预设")));
        expectEquals (readerMgr.getUserPresets()[0].name, juce::String::fromUTF8 ("重命名预设"));
        expect (readerMgr.deleteUserPreset (custom.id));
        expectEquals (static_cast<int> (readerMgr.getUserPresets().size()), 0);

        tempFile.deleteFile();
    }

    void testRecordingActiveSceneGuard()
    {
        beginTest ("Recording-active scene guard blocks plugin changes but allows DSP-only switches");

        const juce::File tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                       .getChildFile ("voxrack_test_sceneguard_" + juce::Uuid().toString());
        expect (tempDir.createDirectory().wasOk());

        voxrack::VoxRackEngine engine;
        engine.prepareForTesting (48000.0, 256);

        voxrack::RecordStemSelection sel {};
        sel.recordDry = false;
        sel.recordWet = true;
        sel.recordMix = true;
        expect (engine.getRecorder().startRecording (tempDir, sel, 0));
        expect (engine.getRecorder().isRecording());

        voxrack::SceneManager sceneManager;
        juce::String errorOut;

        // 1. DSP-only preset switch while recording -> MUST succeed
        auto factory = voxrack::SceneManager::createFactoryPresets();
        const auto& popSinging = factory[1]; // 流行唱歌 (no third-party plugins)
        expect (sceneManager.applySceneToEngine (popSinging, engine, nullptr, errorOut));
        expect (errorOut.isEmpty());
        expectWithinAbsoluteError (engine.getMixerParams().reverbSendDb, popSinging.mixer.reverbSendDb, 1.0e-5f);
        expect (engine.getReverbParams().enabled == popSinging.reverb.enabled);

        // 2. Preset that changes third-party plugin slots while recording -> MUST fail with errorOut
        voxrack::ScenePreset pluginPreset = factory[0];
        pluginPreset.id = "plugin-change-preset";
        pluginPreset.mixer.reverbSendDb = -3.0f;
        voxrack::PluginSlotSnapshot plug {};
        plug.identifierString = "vst3://TestVendor/TestPitch";
        plug.name = "TestPitch";
        plug.bypassed = false;
        plug.stateBase64 = "AQIDBA==";
        pluginPreset.plugins.push_back (plug);

        errorOut.clear();
        expect (! sceneManager.applySceneToEngine (pluginPreset, engine, nullptr, errorOut));
        expect (errorOut.isNotEmpty());

        // Engine state must remain untouched from popSinging
        expectWithinAbsoluteError (engine.getMixerParams().reverbSendDb, popSinging.mixer.reverbSendDb, 1.0e-5f);

        engine.getRecorder().stopRecording();
        tempDir.deleteRecursively();
    }

    void testMutedMicDoesNotDuckBgm()
    {
        beginTest ("Muted mic does not duck BGM via AutoDucker");

        const juce::File tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                       .getChildFile ("voxrack_test_muteduck_" + juce::Uuid().toString());
        expect (tempDir.createDirectory().wasOk());
        const juce::File bgmFile = tempDir.getChildFile ("bgm.wav");

        constexpr double sampleRate = 48000.0;
        constexpr int blockSize = 512;
        const float bgmAmp = juce::Decibels::decibelsToGain (-12.0f);
        expect (writeSineWavFile (bgmFile, sampleRate, 2.0, 440.0, bgmAmp));

        voxrack::VoxRackEngine engine;
        engine.prepareForTesting (sampleRate, blockSize);
        // Stay within JUCE's initial 250 ms prefill. Changing loop mode after
        // loading invalidates it, and offline rendering can outrun the reader.
        expect (engine.getBackingTrackPlayer().loadFile (bgmFile));
        engine.getBackingTrackPlayer().play();

        voxrack::AutoDuckerParams ducker {};
        ducker.enabled = true;
        ducker.thresholdDb = -30.0f;
        ducker.depthDb = -12.0f;
        ducker.releaseMs = 40.0f;
        engine.setAutoDuckerParams (ducker);

        voxrack::MixerParams mixer {};
        mixer.micGainDb = 0.0f;
        mixer.micMonoToStereo = true;
        mixer.micFaderDb = 0.0f;
        mixer.micMute = false;
        mixer.bgmFaderDb = 0.0f;
        mixer.bgmMute = false;
        mixer.softwareMonitorEnabled = false; // monitorOut carries BGM only
        engine.setMixerParams (mixer);

        juce::AudioBuffer<float> micIn (1, blockSize);
        juce::AudioBuffer<float> monitorOut (2, blockSize);
        juce::AudioBuffer<float> streamOut (2, blockSize);
        const float micAmp = juce::Decibels::decibelsToGain (-6.0f);
        double micPhase = 0.0;

        // 1. Active (unmuted) mic MUST duck BGM
        for (int b = 0; b < 4; ++b) // 43 ms, over eight attack time constants
        {
            fillSine (micIn, sampleRate, 1000.0, micAmp, micPhase);
            engine.processBlockForTesting (micIn, monitorOut, streamOut);
        }

        const float duckedGrDb = engine.getMeterLevels().duckGrDb;
        const float duckedBgmPeakDb = juce::Decibels::gainToDecibels (
            monitorOut.getMagnitude (0, blockSize), -120.0f);
        expectLessThan (duckedGrDb, -6.0f);
        expectGreaterThan (duckedBgmPeakDb, -26.0f);
        expectLessThan (duckedBgmPeakDb, -18.0f);

        // 2. Muted mic MUST NOT duck BGM (ducking recovers to ~0 dB despite loud mic input)
        mixer.micMute = true;
        engine.setMixerParams (mixer);

        for (int b = 0; b < 18; ++b) // 192 ms, over four release time constants
        {
            fillSine (micIn, sampleRate, 1000.0, micAmp, micPhase);
            engine.processBlockForTesting (micIn, monitorOut, streamOut);
        }

        const float recoveredGrDb = engine.getMeterLevels().duckGrDb;
        const float recoveredMonPeakDb = juce::Decibels::gainToDecibels (
            monitorOut.getMagnitude (0, blockSize), -120.0f);
        const float recoveredStrPeakDb = juce::Decibels::gainToDecibels (
            streamOut.getMagnitude (0, blockSize), -120.0f);

        expectGreaterThan (recoveredGrDb, -0.5f);
        expectGreaterThan (recoveredMonPeakDb, -14.0f);
        expectGreaterThan (recoveredStrPeakDb, -14.0f);

        engine.getBackingTrackPlayer().unload();
        tempDir.deleteRecursively();
    }

    // Drive the actual device callback with a simulated, inverted cable return.
    void loopback (voxrack::VoxRackEngine& engine, int lag, int secondLag)
    {
        constexpr int block = 97;
        const int frames = static_cast<int> (engine.getCurrentSampleRate() * 0.8);
        std::vector<float> sent (static_cast<size_t> (frames + block));
        juce::AudioBuffer<float> outputs (6, block);
        juce::Random random (1337);
        float input[block];
        const float* channel = input;
        bool isolated = true;
        for (int pos = 0; pos < frames; pos += block)
        {
            const int delay = pos < frames * 0.44 ? lag : secondLag;
            for (int i = 0; i < block; ++i)
            {
                const float value = pos+i >= delay ? sent[static_cast<size_t> (pos+i-delay)] : 0;
                input[i] = -value * 0.3f + 0.0005f * (random.nextFloat() - 0.5f);
            }
            engine.audioDeviceIOCallbackWithContext (&channel, 1, outputs.getArrayOfWritePointers(), 6, block, {});
            std::copy_n (outputs.getReadPointer (0), block, sent.data()+pos);
            for (int c = 1; c < 6; ++c)
                isolated = isolated && outputs.getMagnitude (c, 0, block) < 1.e-9f;
        }
        expect (isolated);
        expect (*std::max_element (sent.begin(), sent.end()) <= 0.032f);
    }

    void testCalibration()
    {
        beginTest ("Round-trip calibration rejects inconsistent repeats, observes safety locks and invalidates on restart");
        voxrack::VoxRackEngine engine;
        engine.prepareForTesting (44100, 97);
        auto quiet = engine.getMixerParams();
        quiet.softwareMonitorEnabled = false;
        engine.setMixerParams (quiet);
        expect (engine.startCalibration());
        expectEquals (engine.finishCalibration(), -2);
        loopback (engine, 761, 761);
        expectEquals (engine.finishCalibration(), 761);
        expectEquals (engine.deviceRoundTrip(), 761);
        expect (! engine.backingCompensation());
        expect (engine.startCalibration());
        loopback (engine, 761, 850);
        expectEquals (engine.finishCalibration(), -1);
        expectEquals (engine.measuredRoundTrip(), 761);
        expect (engine.setBackingCompensation (true));
        engine.prepareForTesting (96000, 128);
        expectEquals (engine.measuredRoundTrip(), -1);
        expect (! engine.backingCompensation());
        engine.lockShow (true);
        expect (! engine.startCalibration());
        engine.lockShow (false);
        expect (engine.startCalibration());
        engine.panic (true);
        expect (! engine.calibrating() && ! engine.startCalibration());
        engine.panic (false);
        auto mixer = engine.getMixerParams();
        mixer.softwareMonitorEnabled = true;
        engine.setMixerParams (mixer);
        expect (! engine.startCalibration());
        mixer.softwareMonitorEnabled = false;
        engine.setMixerParams (mixer);
        expect (engine.startCalibration());
        engine.cancelCalibration();
        expect (! engine.calibrating());
        voxrack::LoopbackProbe probe;
        probe.arm (48000);
        std::vector<float> muted (48000), left (48000);
        probe.process (muted.data(), left.data(), 48000);
        expectEquals (probe.measure(), -1);
    }

    void testBgmPdcLatencyAlignment (int io = 0)
    {
        beginTest (io ? "Calibrated backing delay adds to plug-in PDC only on program" : "BGM PDC aligns streamOut by PluginRack latency (L=256) while keeping monitorOut un-delayed");

        const juce::File tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                       .getChildFile ("voxrack_test_pdc_" + juce::Uuid().toString());
        expect (tempDir.createDirectory().wasOk());
        const juce::File bgmFile = tempDir.getChildFile ("bgm_impulse.wav");

        constexpr double sampleRate = 48000.0;
        constexpr int blockSize = 128;
        constexpr int expectedLatency = 256;
        constexpr int wavSamples = 48000;
        constexpr int impulseIdx = 1024;
        constexpr float impulseAmp = 0.25f;
        expect (writeImpulseWavFile (bgmFile, sampleRate, wavSamples, impulseIdx, impulseAmp));

        voxrack::VoxRackEngine engine;
        engine.prepareForTesting (sampleRate, blockSize);
        engine.getPluginRack().setSlotInstance (
            0, std::make_unique<LatencyStubPlugin> (expectedLatency), "LatencyStub", "mock://LatencyStub");
        expectEquals (engine.getPluginRack().getTotalLatencySamples(), expectedLatency);

        if (io)
        {
            auto quiet = engine.getMixerParams();
            quiet.softwareMonitorEnabled = false;
            engine.setMixerParams (quiet);
            expect (engine.startCalibration());
            loopback (engine, io, io);
            expectEquals (engine.finishCalibration(), io);
            expect (engine.setBackingCompensation (true));
        }
        expect (engine.getBackingTrackPlayer().loadFile (bgmFile));
        engine.getBackingTrackPlayer().setLooping (false);

        voxrack::MixerParams mixer {};
        mixer.micMute = true;
        mixer.bgmMute = false;
        mixer.bgmFaderDb = 0.0f;
        mixer.fxMute = true;
        mixer.softwareMonitorEnabled = false;
        mixer.monitorVolumeDb = 0.0f;
        mixer.streamVolumeDb = 0.0f;
        mixer.streamLimiterEnabled = false;
        engine.setMixerParams (mixer);

        juce::AudioBuffer<float> silentMic (1, blockSize);
        silentMic.clear();
        juce::AudioBuffer<float> monitorBlock (2, blockSize);
        juce::AudioBuffer<float> streamBlock (2, blockSize);

        // Settle 20 ms smoothers before starting BGM playback
        for (int b = 0; b < 12; ++b)
            engine.processBlockForTesting (silentMic, monitorBlock, streamBlock);

        engine.getBackingTrackPlayer().play();
        juce::Thread::sleep (100);

        constexpr int totalBlocks = 24; // 3072 samples > impulseIdx + expectedLatency
        constexpr int totalSamples = totalBlocks * blockSize;
        juce::AudioBuffer<float> monitorAll (2, totalSamples);
        juce::AudioBuffer<float> streamAll (2, totalSamples);

        for (int b = 0; b < totalBlocks; ++b)
        {
            engine.processBlockForTesting (silentMic, monitorBlock, streamBlock);
            for (int ch = 0; ch < 2; ++ch)
            {
                monitorAll.copyFrom (ch, b * blockSize, monitorBlock, ch, 0, blockSize);
                streamAll.copyFrom (ch, b * blockSize, streamBlock, ch, 0, blockSize);
            }
        }

        for (int ch = 0; ch < 2; ++ch)
        {
            const float* mon = monitorAll.getReadPointer (ch);
            const float* str = streamAll.getReadPointer (ch);

            int monPeakIdx = -1;
            float monPeakVal = 0.0f;
            int strPeakIdx = -1;
            float strPeakVal = 0.0f;

            for (int i = 0; i < totalSamples; ++i)
            {
                if (std::abs (mon[i]) > monPeakVal)
                {
                    monPeakVal = std::abs (mon[i]);
                    monPeakIdx = i;
                }
                if (std::abs (str[i]) > strPeakVal)
                {
                    strPeakVal = std::abs (str[i]);
                    strPeakIdx = i;
                }
            }

            expectGreaterThan (monPeakVal, 0.15f);
            expectGreaterThan (strPeakVal, 0.15f);
            expectEquals (strPeakIdx - monPeakIdx, expectedLatency + io);
            expectLessThan (std::abs (mon[strPeakIdx]), 1.0e-4f);
            expectLessThan (std::abs (str[monPeakIdx]), 1.0e-4f);
        }

        engine.getBackingTrackPlayer().unload();
        tempDir.deleteRecursively();
    }

    void testGainSmoothingEliminatesStepClicks()
    {
        beginTest ("VoxRackEngine 20 ms gain smoothing eliminates step jumps on mute/fader transitions");

        voxrack::VoxRackEngine engine;
        constexpr double sampleRate = 48000.0;
        constexpr int blockSize = 256;
        engine.prepareForTesting (sampleRate, blockSize);

        voxrack::MixerParams mixer {};
        mixer.micGainDb = 0.0f;
        mixer.micMonoToStereo = true;
        mixer.micFaderDb = -60.0f;
        mixer.micMute = true;
        mixer.bgmMute = true;
        mixer.fxMute = true;
        mixer.softwareMonitorEnabled = true;
        mixer.monitorVolumeDb = 0.0f;
        mixer.streamVolumeDb = 0.0f;
        mixer.streamLimiterEnabled = false;
        engine.setMixerParams (mixer);

        juce::AudioBuffer<float> micIn (1, blockSize);
        juce::AudioBuffer<float> monitorOut (2, blockSize);
        juce::AudioBuffer<float> streamOut (2, blockSize);
        for (int i = 0; i < blockSize; ++i)
            micIn.setSample (0, i, 0.5f);

        // Settle initial muted state (> 20 ms)
        for (int b = 0; b < 6; ++b)
            engine.processBlockForTesting (micIn, monitorOut, streamOut);

        expectLessThan (streamOut.getMagnitude (0, blockSize), 1.0e-5f);

        // Unmute and bring mic fader to 0 dB
        mixer.micMute = false;
        mixer.micFaderDb = 0.0f;
        engine.setMixerParams (mixer);

        engine.processBlockForTesting (micIn, monitorOut, streamOut);
        const float* strFirst = streamOut.getReadPointer (0);
        expectLessThan (strFirst[0], 0.02f);

        float prev = 0.0f;
        float maxStep = 0.0f;
        for (int i = 0; i < blockSize; ++i)
        {
            maxStep = std::max (maxStep, std::abs (strFirst[i] - prev));
            prev = strFirst[i];
        }
        expectLessThan (maxStep, 0.01f);

        // Run past 20 ms -> streamOut (limiter off) should reach exact 0.5f; monitorOut (limiter active) should be smooth and steady
        for (int b = 0; b < 6; ++b)
            engine.processBlockForTesting (micIn, monitorOut, streamOut);

        expectWithinAbsoluteError (streamOut.getSample (0, blockSize - 1), 0.5f, 1.0e-3f);
        expectGreaterThan (monitorOut.getSample (0, blockSize - 1), 0.4f);
        expectLessThan (monitorOut.getSample (0, blockSize - 1), 0.7f);

        // Toggle softwareMonitorEnabled off -> monitorOut ramps down smoothly to 0
        mixer.softwareMonitorEnabled = false;
        engine.setMixerParams (mixer);

        engine.processBlockForTesting (micIn, monitorOut, streamOut);
        const float* monFirst = monitorOut.getReadPointer (0);
        expectGreaterThan (monFirst[0], 0.4f);
        float prevMon = monFirst[0];
        float maxMonStep = 0.0f;
        for (int i = 1; i < blockSize; ++i)
        {
            maxMonStep = std::max (maxMonStep, std::abs (monFirst[i] - prevMon));
            prevMon = monFirst[i];
        }
        expectLessThan (maxMonStep, 0.01f);

        for (int b = 0; b < 6; ++b)
            engine.processBlockForTesting (micIn, monitorOut, streamOut);

        expectLessThan (monitorOut.getMagnitude (0, blockSize), 1.0e-5f);
        expectWithinAbsoluteError (streamOut.getSample (0, blockSize - 1), 0.5f, 1.0e-3f);
    }

    void testConcurrentCallbackAndSecondaryToggleSafety()
    {
        beginTest ("Concurrent audio callbacks, secondary output toggles, and re-prepare stay safe");

        voxrack::VoxRackEngine engine;
        constexpr double sr = 48000.0;
        constexpr int blockSize = 256;
        engine.prepareForTesting (sr, blockSize);

        std::atomic<bool> stopAudio { false };
        std::atomic<bool> hadNonFinite { false };

        std::thread audioThread ([&]
        {
            juce::AudioBuffer<float> inBuf (1, blockSize);
            juce::AudioBuffer<float> outBuf (4, blockSize);
            double phase = 0.0;
            const juce::AudioIODeviceCallbackContext ctx {};

            while (! stopAudio.load (std::memory_order_acquire))
            {
                fillSine (inBuf, sr, 440.0, 0.25f, phase);
                outBuf.clear();

                const float* inPtrs[1] = { inBuf.getReadPointer (0) };
                float* outPtrs[4] = {
                    outBuf.getWritePointer (0),
                    outBuf.getWritePointer (1),
                    outBuf.getWritePointer (2),
                    outBuf.getWritePointer (3)
                };

                engine.audioDeviceIOCallbackWithContext (inPtrs, 1, outPtrs, 4, blockSize, ctx);

                for (int ch = 0; ch < 4; ++ch)
                {
                    const float* p = outBuf.getReadPointer (ch);
                    for (int i = 0; i < blockSize; ++i)
                    {
                        if (! std::isfinite (p[i]))
                            hadNonFinite.store (true, std::memory_order_relaxed);
                    }
                }
            }
        });

        // Concurrently toggle secondary output (including empty deviceTypeName fallback) and mixer params
        for (int i = 0; i < 15; ++i)
        {
            voxrack::MixerParams m = engine.getMixerParams();
            m.micMute = (i % 2 == 0);
            engine.setMixerParams (m);

            auto v = engine.getVocalChainParams();
            v.comp.makeupDb = static_cast<float> (i % 4);
            engine.setVocalChainParams (v);

            auto r = engine.getReverbParams();
            r.wetLevel = 0.25f + 0.02f * static_cast<float> (i % 5);
            engine.setReverbParams (r);

            auto d = engine.getDelayParams();
            d.timeMs = 150.0f + 10.0f * static_cast<float> (i % 4);
            engine.setDelayParams (d);

            auto duck = engine.getAutoDuckerParams();
            duck.depthDb = -10.0f - static_cast<float> (i % 3);
            engine.setAutoDuckerParams (duck);

            // Empty deviceTypeName should fall back safely and return false for a bogus device name
            const bool opened = engine.enableSecondaryStreamOutput ("", "VoxRack_NonExistent_Device_XYZ");
            expect (! opened);
            expect (! engine.isSecondaryStreamOutputEnabled());
            engine.disableSecondaryStreamOutput();
        }

        stopAudio.store (true, std::memory_order_release);
        audioThread.join();
        expect (! hadNonFinite.load (std::memory_order_acquire));

        // Re-prepare across multiple sample rates and block sizes cleanly
        const std::pair<double, int> configs[] = {
            { 44100.0, 512 },
            { 96000.0, 128 },
            { 48000.0, 256 }
        };

        for (const auto& [rate, bs] : configs)
        {
            engine.prepareForTesting (rate, bs);
            expectWithinAbsoluteError (engine.getCurrentSampleRate(), rate, 1.0e-6);
            expectEquals (engine.getCurrentBufferSize(), bs);

            juce::AudioBuffer<float> inBuf (1, bs);
            juce::AudioBuffer<float> monOut (2, bs);
            juce::AudioBuffer<float> strOut (2, bs);
            double phase = 0.0;
            fillSine (inBuf, rate, 440.0, 0.25f, phase);
            engine.processBlockForTesting (inBuf, monOut, strOut);

            for (int ch = 0; ch < 2; ++ch)
            {
                const float* m = monOut.getReadPointer (ch);
                const float* s = strOut.getReadPointer (ch);
                for (int i = 0; i < bs; ++i)
                {
                    expect (std::isfinite (m[i]));
                    expect (std::isfinite (s[i]));
                }
            }
        }
    }
};

static EngineAndSceneTest engineAndSceneTest;

} // namespace
