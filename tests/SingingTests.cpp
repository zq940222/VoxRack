#include "dsp/Singing.h"
#include "state/SceneManager.h"

namespace voxrack {
namespace {
using Audio = juce::AudioBuffer<float>;
Audio tone (int rate, double hz, float volume = 0.25f)
{
    Audio b (2, rate);
    for (int i = 0; i < rate; ++i)
    {
        const auto x = juce::MathConstants<double>::twoPi * hz * i / rate;
        const float s = volume * static_cast<float> (std::sin (x) + 0.4 * std::sin (2 * x));
        b.setSample (0, i, s);
        b.setSample (1, i, s);
    }
    return b;
}
double measured (const Audio& b)
{
    const auto* p = b.getReadPointer (0);
    int count = 0;
    for (int i = b.getNumSamples()/2; i < b.getNumSamples(); ++i)
        if (p[i] > 0 && p[i-1] <= 0) ++count;
    return count * 2;
}
struct SingingTests : juce::UnitTest
{
    SingingTests() : UnitTest ("Smart singing", "Singing") {}
    void runTest() override
    {
        beginTest ("Detect pitched input across rates and reject silence without changing bypass samples");
        for (auto rate : { 44100, 48000, 96000 })
        {
            PitchTracker tracker;
            tracker.prepare (rate);
            for (double hz : { 82.4, 220., 447., 880., 0. })
            {
                const auto samples = tone (rate, hz);
                float last = 0;
                for (int i = 0; i < rate; ++i)
                    if (tracker.push (samples.getSample (0, i))) last = tracker.hz;
                expectWithinAbsoluteError (static_cast<double> (last), hz, std::max (0.1, hz * 0.003));
            }
        }
        beginTest ("Reject unpitched noise rather than pulling it to a note");
        PitchTracker noise;
        noise.prepare (48000);
        juce::Random rng (2731);
        int voiced = 0;
        for (int i = 0; i < 48000; ++i)
            if (noise.push (rng.nextFloat()*0.1f - 0.05f) && noise.hz > 0) ++voiced;
        expectEquals (voiced, 0);
        beginTest ("Key, minor and custom scales snap to allowed notes, including across octaves");
        expect (pitchName (69) == "A4" && pitchName (60) == "C4");
        TuneSettings p;
        p.scale = 1;
        expectEquals (p.target (61.2f), 62);
        p.scale = 2;
        expectEquals (p.target (63.8f), 63);
        p.root = 2;
        p.scale = 3;
        p.notes = 1;
        expectEquals (p.target (59.9f), 62);
        beginTest ("Shift real audio through the engine in both latency modes and leave the dry capture unchanged");
        VoxRackEngine e;
        e.prepareForTesting (48000, 128);
        Audio out (2, 48000), mix (2, 48000);
        auto input = tone (48000, 450);
        e.processBlockForTesting (input, out, mix);
        expectWithinAbsoluteError (measured (mix), 450., 2.);
        expectEquals (e.singing().latency(), 0);
        auto params = e.getVocalChainParams();
        auto& tune = params.tune;
        tune.enabled = true;
        tune.applyMode (2);
        int normal = 0;
        for (auto fast : { false, true })
        {
            tune.fast = fast;
            e.setVocalChainParams (params);
            e.processBlockForTesting (input, out, mix);
            expectWithinAbsoluteError (measured (mix), 440., 3.);
            expectGreaterThan (mix.getMagnitude (24000, 24000), 0.08f);
            expectGreaterThan (e.singing().latency(), 0);
            if (fast) expectLessThan (e.singing().latency(), normal);
            else normal = e.singing().latency();
        }
        auto flat = tone (48000, 430);
        e.processBlockForTesting (flat, out, mix);
        expectWithinAbsoluteError (measured (mix), 440., 3.);
        beginTest ("Stage pitch remains readable without correction and mix advice detects masking");
        tune.enabled = false;
        e.setVocalChainParams (params);
        e.singing().stage = true;
        e.processBlockForTesting (input, out, mix);
        expectWithinAbsoluteError (e.singing().frequency(), 450.f, 0.5f);
        expectWithinAbsoluteError (measured (mix), 450., 2.);
        e.singing().stage = false;
        e.singing().monitor = true;
        auto lead = tone (48000, 1500, 0.1f);
        auto backing = tone (48000, 1600, 0.25f);
        e.singing().compareMix (lead, backing);
        expectWithinAbsoluteError (e.singing().balanceDb(), -7.96f, 0.3f);
        expectLessThan (e.singing().presenceDb(), -6.f);
        e.singing().monitor = false;
        tune.enabled = true;
        e.setVocalChainParams (params);
        beginTest ("Persist tuning with scenes, including the scale and correction controls");
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (juce::Uuid().toString());
        dir.createDirectory();
        auto scene = SceneManager::capture (e);
        scene.id = "sing";
        scene.name = "Test";
        scene.vocal.tune = p;
        scene.vocal.tune.enabled = true;
        ScenePreset restored;
        auto file = dir.getChildFile ("scene.json");
        expect (SceneManager::exportScene (file, scene));
        expect (SceneManager::importScene (file, restored));
        expect (restored.vocal.tune.enabled && restored.vocal.tune.target (59.9f) == 62);
        beginTest ("Dry stem stays uncorrected and studio reprocessing trims the tuner latency");
        auto& recorder = e.getRecorder();
        expect (recorder.startRecording (dir, { true, true, true }, 0));
        e.processBlockForTesting (input, out, mix);
        recorder.stopRecording();
        auto takes = StudioTake::scan (dir);
        expectEquals (static_cast<int> (takes.size()), 1);
        if (! takes.empty())
        {
            auto take = takes.front();
            take.edit.solo = 1;
            StudioReader reader;
            expect (reader.open (take) && reader.read (out, 0, 48000));
            expectWithinAbsoluteError (measured (out), 450., 2.);
            take.edit.solo = 2;
            expect (reader.open (take) && reader.read (out, 0, 48000));
            expectWithinAbsoluteError (measured (out), 440., 3.);
            auto print = take.folder.getChildFile ("studio_tuned.wav");
            StudioJob worker;
            expect (worker.prepareChain (SceneManager::capture (e), 48000, nullptr).wasOk());
            expect (worker.reprocess (take, print).wasOk());
            take.edit.solo = 1;
            take.edit.version = print.getFileName();
            take.edit.useVersion = true;
            expect (reader.open (take) && reader.read (out, 0, 48000));
            expectWithinAbsoluteError (measured (out), 440., 3.);
        }
        beginTest ("Song key estimation, range fit and transposition");
        Audio melody (1, 48000 * 12);
        int notes[] { 60, 64, 67, 60, 62, 64, 65, 67, 69, 71, 72, 60 };
        for (int i = 0; i < 12; ++i)
            melody.copyFrom (0, i*48000, tone (48000, juce::MidiMessage::getMidiNoteInHertz (notes[i])), 0, 0, 48000);
        auto song = SongEstimate::analyze (melody.getReadPointer (0), melody.getNumSamples(), 48000);
        expect (song.valid && song.root == 0 && ! song.minor);
        expectEquals (song.shift (57, 69), -3);
        expectEquals (song.shift (60, 75), 0);
        melody.clear();
        expect (! SongEstimate::analyze (melody.getReadPointer (0), melody.getNumSamples(), 48000).valid);
        beginTest ("Dry vocal report locates clipping and off-pitch sections, profile recalls measured range");
        auto voice = tone (48000, 450);
        voice.setSample (0, 30000, 1.0f);
        auto report = SingingReport::analyze (voice.getReadPointer (0), 48000, 48000, TuneSettings());
        expectGreaterThan (report.deviation, 32.f);
        expect (report.low == 69 && report.high == 69);
        expect (report.clips > 0 && report.issues.size() >= 2);
        beginTest ("Identify a late attack following six regular half-second pulses");
        Audio beats (1, 48000*4);
        beats.clear();
        for (int i = 0; i < 7; ++i) beats.copyFrom (0, 4800 + i*24000 + (i == 6 ? 5760 : 0), voice, 0, 0, 9000);
        auto timing = SingingReport::analyze (beats.getReadPointer (0), beats.getNumSamples(), 48000, TuneSettings());
        expect (std::any_of (timing.issues.begin(), timing.issues.end(), [] (const auto& issue)
        {
            return issue.time > 3.2 && issue.time < 3.32 && issue.text.contains ("ms");
        }));
        beginTest ("Restore a measured profile with an independent chain");
        VoiceProfiles profiles;
        profiles.add ("Test", "Microphone", report, scene);
        const auto profilesFile = dir.getChildFile ("profiles.json");
        expect (profiles.save (profilesFile));
        VoiceProfiles reopened;
        expect (reopened.load (profilesFile));
        expect (reopened.items.size() == 1 && reopened.items[0].low == 69 && reopened.items[0].mic == "Microphone"
                && reopened.items[0].scene.vocal.tune.notes == 1);
        dir.deleteRecursively();
    }
};
static SingingTests singingTests;
}
}
