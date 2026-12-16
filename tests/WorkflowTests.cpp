#include "state/SceneManager.h"
#include "ui/GlobalHotkeys.h"

namespace {
using namespace voxrack;

class WorkflowTests final : public juce::UnitTest
{
public:
    WorkflowTests() : UnitTest ("Workflow", "Live") {}
    void runTest() override
    {
        beginTest ("Buffer presets choose an available device size and handle missing drivers");
        expectEquals (VoxRackEngine::closestBufferSize ({ 256, 64, 128 }, 128), 128);
        expectEquals (VoxRackEngine::closestBufferSize ({ 512, 192, 320 }, 256), 320);
        expectEquals (VoxRackEngine::closestBufferSize ({ 0, -1, 256 }, 64), 256);
        expectEquals (VoxRackEngine::closestBufferSize ({}, 512), 0);
        beginTest ("Global shortcut configuration rejects duplicate keys and malformed saved bindings");
        expect (GlobalHotkeys::valid ("MRPLENB1234"));
        GlobalHotkeys migrated;
        expect (migrated.configure (false, "MRPLENB1234"));
        expectEquals (migrated.bindings(), juce::String ("MRPLENB1234---------"));
        expect (GlobalHotkeys::valid ("MRPLENB1234ASDFGHJKX"));
        expect (! GlobalHotkeys::valid ("MRPLENB1234ASDFGHJKM"));
        expect (! GlobalHotkeys::valid ("MRPLENB123M"));
        expect (! GlobalHotkeys::valid ("MRPL"));
        expect (! GlobalHotkeys::valid ("MRPLENB123!"));
        expect (GlobalHotkeys::valid ("MRPLENB----"));
        beginTest ("A vocal-only scene survives saving and preserves live mixer settings");
        juce::TemporaryFile file (".json");
        expect (file.getFile().replaceWithText (R"({"version":1,"presets":[
            {"id":"voice","name":"Test","recall":2,"favorite":true,"category":"Jazz",
             "mixer":{"micMute":false,"streamVolumeDb":2},"vocal":{"eq":{"enabled":true}}}]})"));
        SceneManager scenes;
        expect (scenes.loadUserPresets (file.getFile()).wasOk());
        expect (scenes.renameUserPreset ("voice", "Jazz 2"));
        expect (scenes.saveUserPresets (file.getFile()).wasOk());
        SceneManager next;
        expect (next.loadUserPresets (file.getFile()).wasOk());
        auto engine = std::make_unique<VoxRackEngine>();
        MixerParams live;
        live.micMute = true;
        live.streamVolumeDb = -7;
        engine->setMixerParams (live);
        juce::String error;
        expect (next.applySceneToEngine (next.getUserPresets().at (0), *engine, nullptr, error));
        expect (engine->getMixerParams().micMute, "must remain muted");
        expectEquals (engine->getMixerParams().streamVolumeDb, -7.0f);
        expect (engine->getVocalChainParams().eq.enabled);
        const auto& preset = next.getUserPresets().front();
        expect (preset.favorite && preset.category == "Jazz");
        juce::TemporaryFile shared (".json");
        expect (SceneManager::exportScene (shared.getFile(), preset));
        ScenePreset imported;
        expect (SceneManager::importScene (shared.getFile(), imported));
        expect (imported.id != preset.id && imported.recall == 2 && imported.name == "Jazz 2");

        beginTest ("Live protection also keeps factory presets from unmuting the mic");
        next.setLiveProtection (true);
        expect (next.applySceneToEngine (SceneManager::createFactoryPresets().front(), *engine, nullptr, error));
        expect (engine->getMixerParams().micMute);
        expectEquals (engine->getMixerParams().streamVolumeDb, -7.0f);

        beginTest ("Last session includes unsaved changes, devices, stopped backing and recording choices");
        SessionState session;
        session.snapshot = SceneManager::capture (*engine);
        session.activeId = "voice";
        session.deviceXml = "<DEVICESETUP/>";
        session.secondaryName = "Virtual";
        session.secondaryType = "CoreAudio";
        session.trackPath = "/test.wav";
        session.position = 11.2;
        session.loop = session.protect = true;
        session.stems = { true, false, true };
        session.hotkeys = "MRPF";
        juce::TemporaryFile work (".json");
        expect (session.save (work.getFile()));
        SessionState restored;
        expect (restored.load (work.getFile()));
        expect (restored.snapshot.mixer.micMute && restored.activeId == "voice");
        expect (restored.secondaryName == "Virtual" && restored.secondaryType == "CoreAudio");
        expect (restored.deviceXml == "<DEVICESETUP/>" && restored.protect);
        expect (restored.trackPath == "/test.wav" && restored.loop && std::abs (restored.position - 11.2) < 1e-6);
        expect (restored.stems.recordDry && ! restored.stems.recordWet && restored.stems.recordMix);
        expect (restored.hotkeys == "MRPF");
        expect (work.getFile().replaceWithText ("{}"));
        expect (! restored.load (work.getFile()));

        beginTest ("Stream LUFS integrates a calibrated stereo sine and gates prolonged silence");
        LiveAnalysis analysis;
        analysis.prepare (48000);
        juce::AudioBuffer<float> tone (2, 480);
        for (int i = 0; i < 480; ++i)
            for (int ch = 0; ch < 2; ++ch)
                tone.setSample (ch, i, 0.1f * std::sin (juce::MathConstants<float>::twoPi * static_cast<float> (i) / 48.0f));
        for (int n = 0; n < 400; ++n)
            analysis.measure (tone);
        expectWithinAbsoluteError (analysis.shortTerm(), -20.0f, 0.1f);
        expectWithinAbsoluteError (analysis.integrated(), -20.0f, 0.1f);
        expectWithinAbsoluteError (analysis.truePeak(), -20.0f, 0.1f);
        tone.clear();
        for (int n = 0; n < 400; ++n)
            analysis.measure (tone);
        expect (analysis.shortTerm() <= -90.0f);
        expectWithinAbsoluteError (analysis.integrated(), -20.0f, 0.3f);
        analysis.requestReset();
        analysis.measure (tone);
        expect (analysis.integrated() <= -90.0f && analysis.truePeak() <= -90.0f);

        beginTest ("4x intersample peak exceeds raw samples and remains held");
        for (int i = 0; i < 480; ++i)
            tone.setSample (1, i, (i % 4 < 2 ? 0.70710678f : -0.70710678f));
        analysis.measure (tone);
        expect (analysis.truePeak() > -0.2f);
        beginTest ("EQ spectrum detects a bin-centred tone on both sides of EQ");
        engine->prepareForTesting (48000, 480);
        juce::AudioBuffer<float> monitor (2, 480), stream (2, 480);
        VocalChainParams chain;
        chain.eq.enabled = true;
        chain.eq.mid1 = { 1500, -12, 1 };
        engine->setVocalChainParams (chain);
        engine->setMixerParams ({});
        for (int i = 0; i < 480; ++i)
            for (int ch = 0; ch < 2; ++ch)
                tone.setSample (ch, i, 0.1f * std::sin (juce::MathConstants<float>::twoPi * static_cast<float> (i) / 32.0f));
        for (int n = 0; n < 20; ++n)
            engine->processBlockForTesting (tone, monitor, stream);
        const auto& bins = engine->analysis().readSpectrum();
        constexpr int bin = LiveAnalysis::fftSize / 32;
        expectWithinAbsoluteError (bins.pre[bin], -20.0f, 0.2f);
        expectWithinAbsoluteError (bins.post[bin], -32.0f, 0.3f);
        expect (bins.pre[bin] > bins.pre[bin + 5] + 30);
        expect (engine->analysis().truePeak() > -40.0f);

        beginTest ("Device changes discard queued old-rate spectrum samples and reset loudness");
        for (int i = 0; i < 10; ++i)
            engine->processBlockForTesting (tone, monitor, stream);
        engine->prepareForTesting (44100, 128);
        expect (engine->analysis().truePeak() <= -99.0f);
        expect (engine->analysis().readSpectrum().pre[bin] <= -90.0f);

        beginTest ("Relative LUFS gate rejects quiet passages even above the absolute gate");
        analysis.prepare (44100);
        juce::AudioBuffer<float> audio (2, 441);
        for (int i = 0; i < 441; ++i)
            for (int ch = 0; ch < 2; ++ch)
                audio.setSample (ch, i, static_cast<float> (0.1 * std::sin (juce::MathConstants<double>::twoPi * i / 44.1)));
        for (int i = 0; i < 600; ++i) analysis.measure (audio);
        audio.applyGain (0.01f);
        for (int i = 0; i < 600; ++i) analysis.measure (audio);
        expectWithinAbsoluteError (analysis.shortTerm(), -60.0f, 0.15f);
        expectWithinAbsoluteError (analysis.integrated(), -20.0f, 0.2f);
    }
};
static WorkflowTests workflow;
}
