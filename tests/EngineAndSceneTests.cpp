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

class LatencyStubPlugin final : public juce::AudioPluginInstance
{
public:
    explicit LatencyStubPlugin (int latencySamples)
        : juce::AudioPluginInstance (BusesProperties()
                                         .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                         .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
    {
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
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override {}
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

class EngineAndSceneTest final : public juce::UnitTest
{
public:
    EngineAndSceneTest()
        : juce::UnitTest ("EngineAndSceneTest", "EngineAndScene")
    {
    }

    void runTest() override
    {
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
        testGainSmoothingEliminatesStepClicks();
        testConcurrentCallbackAndSecondaryToggleSafety();
    }

private:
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

    void testBgmPdcLatencyAlignment()
    {
        beginTest ("BGM PDC aligns streamOut by PluginRack latency (L=256) while keeping monitorOut un-delayed");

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
            expectEquals (strPeakIdx - monPeakIdx, expectedLatency);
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
