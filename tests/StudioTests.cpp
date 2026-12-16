#include "audio/RecordingStudio.h"
#include "audio/VoxRackEngine.h"
#include "state/SceneManager.h"

namespace {
using namespace voxrack;

class StudioTests final : public juce::UnitTest
{
public:
    StudioTests() : UnitTest ("Recording Studio", "Studio") {}

    void runTest() override
    {
        const auto root = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (juce::Uuid().toString());
        MultiStemRecorder rec;
        rec.prepare (48000, 512);
        expect (rec.startRecording (root, { true, true, true }, 0));
        juce::AudioBuffer<float> dry (2, 48000), wet (2, 48000), mix (2, 48000);
        for (int i = 0; i < 48000; ++i)
        {
            const float x = 0.1f * std::sin (juce::MathConstants<float>::twoPi * static_cast<float> (i) / 48);
            for (int ch = 0; ch < 2; ++ch)
            {
                dry.setSample (ch, i, x);
                wet.setSample (ch, i, 2*x);
                mix.setSample (ch, i, 3*x);
            }
        }
        rec.pushAudioBlock (dry, wet, mix);
        rec.stopRecording();
        const auto original = rec.getLastRecordingDirectory();
        expect (rec.startRecording (root, { true, false, false }, 0));
        rec.pushAudioBlock (dry, wet, mix);
        rec.stopRecording();
        const auto second = rec.getLastRecordingDirectory();
        beginTest ("Scan legacy and partial takes, keep original recordings immutable across saved edits");
        auto takes = StudioTake::scan (root, second);
        expectEquals (static_cast<int> (takes.size()), 1);
        if (takes.empty()) { root.deleteRecursively(); return; }
        auto a = takes.front();
        expect (a.folder == original && a.frames == 48000);
        expectEquals (a.edit.audible (a.mask), 4);
        auto all = StudioTake::scan (root);
        expectEquals (static_cast<int> (all.size()), 2);
        for (const auto& b : all)
            if (b.folder == second) expectEquals (b.edit.audible (b.mask), 1);
        const auto modified = a.files[0].getLastModificationTime();
        a.name = "Verse 1";
        a.star = true;
        a.edit.start = 12000;
        a.edit.end = 36000;
        a.edit.fadeIn = 4800;
        a.edit.fadeOut = 2400;
        a.edit.solo = 3;
        a.edit.mute = 4;
        a.edit.gain[1] = -6.0206f;
        expect (a.save());
        a = StudioTake::scan (root, second).front();
        expect (a.name == "Verse 1" && a.star && a.edit.start == 12000 && a.edit.end == 36000);
        expectEquals (a.edit.audible (a.mask), 3);
        beginTest ("Stereo stems stay synchronized, sum after solo and gain, trim and fade to zero");
        StudioReader reader;
        expect (reader.open (a));
        juce::AudioBuffer<float> buf (2, 24000);
        expect (reader.read (buf, 12000, 24000));
        expectWithinAbsoluteError (buf.getSample (0, 12), 0.0005f, 0.00002f);
        expectWithinAbsoluteError (buf.getSample (1, 4812), 0.2f, 0.00002f);
        expectWithinAbsoluteError (buf.getSample (1, 23999), 0.0f, 0.00001f);
        beginTest ("Atomic 24-bit WAV and FLAC exports, measured LUFS normalization and source protection");
        StudioJob job;
        const auto wav = root.getChildFile ("out.wav");
        expect (job.render (a, wav, false, -16).wasOk());
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> rendered (formats.createReaderFor (wav));
        expect (rendered && rendered->lengthInSamples == 24000 && rendered->bitsPerSample == 24);
        expect (job.render (a, a.files[0], false, -16).failed());
        expect (a.files[0].getLastModificationTime() == modified);
        a.edit.start = a.edit.fadeIn = a.edit.fadeOut = 0;
        a.edit.end = a.frames;
        const auto flac = root.getChildFile ("out.flac");
        expect (job.render (a, flac, true, -18).wasOk());
        rendered.reset (formats.createReaderFor (flac));
        expect (rendered && rendered->lengthInSamples == 48000);
        if (rendered)
        {
            expect (rendered->read (&wet, 0, 48000, 0, true, true));
            LiveAnalysis meter;
            meter.prepare (48000);
            meter.measure (wet);
            expectWithinAbsoluteError (meter.integrated(), -18.0f, 0.25f);
            expectLessThan (meter.truePeak(), -0.9f);
        }
        beginTest ("Export selection, cancel safely and decode encoded MP3");
        StudioJob slice;
        slice.rangeStart = 12000;
        slice.rangeEnd = 24000;
        const auto cut = root.getChildFile ("cut.wav");
        expect (slice.render (a, cut, false, 0).wasOk());
        rendered.reset (formats.createReaderFor (cut));
        expect (rendered && rendered->lengthInSamples == 12000);
        rendered.reset();
        const auto sentinel = root.getChildFile ("existing.wav");
        expect (sentinel.replaceWithText ("existing"));
        slice.cancel = true;
        expect (slice.render (a, sentinel, true, -14).failed());
        expect (sentinel.loadFileAsString() == "existing");
        if (StudioJob::encoder().existsAsFile())
        {
            const auto mp3 = root.getChildFile ("test song.mp3");
            const auto result = job.render (a, mp3, true, -14);
            expect (result.wasOk(), result.getErrorMessage());
            rendered.reset (formats.createReaderFor (mp3));
            expect (rendered && std::abs (rendered->lengthInSamples - 48000) < 3000);
            if (rendered)
            {
                expect (rendered->read (&wet, 0, 48000, 0, true, true));
                expectGreaterThan (wet.getMagnitude (0, 48000), 0.1f);
            }
        }
        beginTest ("Reprocess dry with an independent compressor without mutating the live scene");
        ScenePreset scene;
        scene.vocal.comp.enabled = true;
        scene.vocal.comp.thresholdDb = -45;
        scene.vocal.comp.ratio = 10;
        StudioJob print;
        expect (print.prepareChain (scene, a.rate, nullptr).wasOk());
        const auto printFile = original.getChildFile ("studio_test.wav");
        expect (print.reprocess (a, printFile).wasOk());
        rendered.reset (formats.createReaderFor (printFile));
        expect (rendered && rendered->lengthInSamples == 48000);
        if (rendered)
        {
            expect (rendered->read (&wet, 0, 48000, 0, true, true));
            expectLessThan (wet.getMagnitude (24000, 24000), 0.05f);
        }
        expect (a.files[0].getLastModificationTime() == modified);
        beginTest ("Missing plugins, stale versions and invalid metadata cannot replace a take");
        expect (print.reprocess (a, printFile).failed());
        scene.plugins.push_back ({ "missing.plugin", "Missing", false, {} });
        expect (print.prepareChain (scene, a.rate, nullptr).failed());
        a.edit.version = "studio_test.wav";
        a.edit.useVersion = true;
        expect (a.save());
        expect (StudioTake::scan (root, second).front().source (0) == printFile);
        rendered.reset();
        expect (printFile.deleteFile());
        auto restored = StudioTake::scan (root, second).front();
        expect (! restored.edit.useVersion && restored.source (0) == a.files[0]);
        a.edit.useVersion = true;
        a.edit.version = "studio_../../bad.wav";
        a.edit.validate (a.frames, a.mask);
        expect (! a.edit.useVersion && a.source (0) == a.files[0]);
        auto loud = a;
        loud.edit.solo = 4;
        loud.edit.mute = 7;
        loud.edit.gain[2] = 12;
        expectEquals (loud.edit.audible (7), 4);
        StudioJob protect;
        protect.rangeStart = 0;
        protect.rangeEnd = 240;
        expect (protect.render (loud, cut, true, -14).wasOk());
        expectWithinAbsoluteError (protect.peak + protect.gainDb, -1.f, 0.001f);
        loud.edit.solo = 0;
        expect (protect.render (loud, cut, false, 0).failed());
        beginTest ("Resampled loop playback reaches headphones only and ends at a non-looping boundary");
        VoxRackEngine e;
        e.prepareForTesting (44100, 128);
        auto& t = e.studio();
        expect (t.play (a, 12000, 16800, 12000, true));
        dry.clear();
        e.processBlockForTesting (dry, wet, mix);
        expectGreaterThan (wet.getMagnitude (0, 12000), 0.1f);
        expectLessThan (mix.getMagnitude (0, 48000), 0.00001f);
        expect (t.playing() && t.position() >= 12000 && t.position() < 16800);
        expect (t.play (a, 0, 4800, 0, false));
        e.processBlockForTesting (dry, wet, mix);
        expect (! t.playing() && t.position() == 4800);
        t.stop();
        e.prepareForTesting (48000, 128);
        expect (t.play (a, 12, 13, 12, true));
        e.processBlockForTesting (dry, wet, mix);
        expectWithinAbsoluteError (wet.getSample (0, 8000), 0.2f, 0.001f);
        expect (t.position() == 12 && t.playing());
        t.stop();
        rendered.reset();
        reader = {};
        root.deleteRecursively();
    }
};
static StudioTests studioTests;
}
