#include "audio/VocalScore.h"
#include "dsp/Pitch.h"
#include "ui/StudioComponent.h"
#include "state/VoxProject.h"

namespace {
using namespace voxrack;
using File = juce::File;
using Buffer = juce::AudioBuffer<float>;

class VocalScoreTests final : public juce::UnitTest
{
public:
    VocalScoreTests() : UnitTest ("Vocal notes", "Studio") {}

    void runTest() override
    {
        beginTest ("Detect voiced pitches and backing transients, reject silence and cancel safely");
        const auto root = File::getSpecialLocation (File::tempDirectory).getChildFile (juce::Uuid().toString());
        const int rate = 48000;
        MultiStemRecorder rec;
        rec.prepare (rate, 512);
        expect (rec.startRecording (root, RecordStemSelection::fromMask (9), 0));
        Buffer dry (2, 2 * rate), music (2, 2 * rate);
        dry.clear();
        music.clear();
        for (int i = 0; i < 2 * rate; ++i)
        {
            const double t = static_cast<double> (i) / rate;
            const double hz = t >= .15 && t < .47 ? 220 : t >= .685 && t < 1.04 ? 326 : t >= 1.29 && t < 1.75 ? 440 : 0;
            const float v = .25f * static_cast<float> (std::sin (juce::MathConstants<double>::twoPi * hz * t));
            for (int c = 0; c < 2; ++c)
            {
                dry.setSample (c, i, v);
                if (i % 24000 < 960) music.setSample (c, i, static_cast<float> (.4 * std::sin (i * .35)));
            }
        }
        Stem::Inputs sources {};
        sources[Stem::backing] = &music;
        rec.pushAudioBlock (dry, dry, dry, 0, sources);
        rec.stopRecording();
        auto t = StudioTake::scan (root).at (0);
        VocalScore score;
        StudioJob job;
        expect (score.analyse (t, 0, 0, 4800, job).failed());
        expect (score.analyse (t, 1, 0, t.frames, job).failed());
        job.cancel = true;
        expect (score.analyse (t, 0, 0, t.frames, job).failed());
        job.cancel = false;
        expect (score.analyse (t, 0, 0, t.frames, job).wasOk());
        expectEquals (static_cast<int> (score.notes.size()), 3);
        if (score.notes.size() != 3) { root.deleteRecursively(); return; }
        expectEquals (static_cast<int> (score.beats.size()), 4);
        expectWithinAbsoluteError (score.notes[0].centre, 5700, 4);
        expectWithinAbsoluteError (score.notes[1].centre, 6381, 5);
        expectWithinAbsoluteError (score.notes[2].centre, 6900, 4);
        expect (! score.changed());
        expect (score.split (0, 14400) && score.notes.size() == 4);
        expect (! score.split (0, score.notes[0].start));
        expect (score.merge (0) && score.notes.size() == 3);
        expect (! score.merge (2));

        beginTest ("Align onsets against beat, anchor and backing while preserving monotone time");
        auto timing = score;
        timing.align (1, 0, 12000, 1);
        expect (timing.notes[1].onset() == 36000);
        timing.align (1, 1200, 12000, 1);
        expect (timing.notes[1].onset() == 37200);
        timing.align (1, 0, 12000, .5);
        expectWithinAbsoluteError (timing.notes[1].onset(), (score.notes[1].start + 36000) / 2, Frame (1));
        timing.beats = { 8000, 30800, 63000 };
        timing.alignBacking (0, 1);
        expect (timing.notes[0].onset() == 8000);
        timing.alignBacking (1, 1);
        expect (timing.notes[1].onset() == 30800);
        timing.beats = { 30000 };
        timing.move (0, -6000);
        const auto moved = timing.notes[0].onset();
        timing.alignBacking (0, 1);
        expect (timing.notes[0].onset() == moved && moved > 0);
        timing.move (2, -999999);
        const auto map = timing.warp();
        expect (map.inputAt (0) == 0 && map.outputAt (t.frames) == t.frames);
        for (const auto& n : timing.notes) expect (map.inputAt (n.onset()) == n.start);
        for (Frame p = 0; p < t.frames; p += 701)
            expectWithinAbsoluteError (map.inputAt (map.outputAt (p)), p, Frame (1));

        beginTest ("Render target pitch and time, bypass unchanged audio, roundtrip timeline and stems");
        const auto original = t;
        const auto baseline = score;
        const auto before = t.edit.timeline;
        score.notes[0].shift = 300;
        score.align (1, 0, 12000, 1);
        File printed;
        job.cancel = true;
        expect (job.printNotes (t, score, printed).failed() && printed == File() && t.edit.timeline == before);
        job.cancel = false;
        const auto result = job.printNotes (t, score, printed);
        expect (result.wasOk(), result.getErrorMessage());
        expect (printed.existsAsFile() && t.save());
        auto after = StudioTake::scan (root).at (0);
        expect (after.frames == t.frames && after.edit.timeline.lanes.size() == 1);
        StudioReader reader;
        after.edit.solo = 1;
        expect (reader.open (after));
        Buffer out (2, 2 * rate);
        expect (reader.read (out, 0, out.getNumSamples()));
        auto frequency = [&] (int start)
        {
            PitchTracker tracker;
            tracker.prepare (rate);
            for (int i = start; i < start + 4800; ++i) tracker.push (out.getSample (0, i));
            return tracker.hz;
        };
        expectWithinAbsoluteError (frequency (12000), 261.63f, 2.5f);
        expectWithinAbsoluteError (frequency (39800), 326.f, 3.f);
        expectWithinAbsoluteError (frequency (72000), 440.f, 1.f);
        int onset = 28000;
        while (onset < 45000 && std::abs (out.getSample (0, onset)) < .07f) ++onset;
        expectWithinAbsoluteError (onset, 36000, 1000);
        out.addFrom (0, 70000, dry, 0, 70000, 10000, -1);
        expectLessThan (out.getMagnitude (0, 70000, 10000), .00001f);
        after.edit.solo = 8;
        expect (reader.open (after) && reader.read (out, 0, 2 * rate));
        out.addFrom (0, 0, music, 0, 0, 2 * rate, -1);
        expectLessThan (out.getMagnitude (0, 0, 2 * rate), .00001f);
        const auto stems = root.getChildFile ("Rendered");
        expect (job.renderStems (t, stems).wasOk());
        const auto imported = root.getChildFile ("Copy");
        expect (VoxProject::copyTake (t.folder, imported).wasOk());
        auto copy = StudioTake::scan (imported).at (0);
        copy.edit.solo = 1;
        expect (reader.open (copy) && reader.read (out, 0, 2 * rate));
        expectWithinAbsoluteError (frequency (12000), 261.63f, 2.5f);
        reader = {};
        beginTest ("Diatonic harmonies follow edited notes, root, mode and octave boundaries");
        auto melodyEdit = baseline;
        auto& first = melodyEdit.notes[0];
        first.above = first.below = 2;
        first.centre = 6000;
        expectEquals (first.interval (StudioLane::upper), 400);
        expectEquals (first.interval (StudioLane::lower), -300);
        first.minor = true;
        expectEquals (first.interval (StudioLane::upper), 300);
        expectEquals (first.interval (StudioLane::lower), -400);
        first.root = 9;
        first.centre = 6900;
        expectEquals (first.interval (StudioLane::upper), 300);
        first.shift = 200;
        expectEquals (first.interval (StudioLane::upper), 300);
        first.above = 7;
        expectEquals (first.interval (StudioLane::upper), 1200);
        melodyEdit.tune (1, 0, false, 1.);
        expectEquals (melodyEdit.notes[1].centre + melodyEdit.notes[1].shift, 6400);
        first.stability = 50;
        expectWithinAbsoluteError (melodyEdit.correction (first, 69.4f), 1.8f, .001f);
        expectWithinAbsoluteError (melodyEdit.correction (first, 0), 2.f, .001f);

        beginTest ("Tempo and phase fit, independent release anchors and legato limits");
        const auto tempo = baseline.detectTempo();
        expect (tempo.has_value());
        if (tempo)
        {
            expectWithinAbsoluteError (tempo->bpm, 120., .1);
            expectWithinAbsoluteError (tempo->phase, Frame (0), Frame (1));
        }
        auto elastic = baseline;
        elastic.beats = { 1450, 31440, 61460, 91450 };
        const auto slower = elastic.detectTempo();
        expect (slower.has_value());
        if (slower)
        {
            expectWithinAbsoluteError (slower->bpm, 96., .1);
            expectWithinAbsoluteError (slower->phase, Frame (1450), Frame (10));
        }
        elastic.beats.resize (3);
        expect (! elastic.detectTempo());
        elastic.quantizeEnd (0, 0, 12000, 1);
        expectEquals (elastic.warp().outputAt (first.end), Frame (24000));
        expectEquals (elastic.notes[1].onset(), baseline.notes[1].start);
        expect (elastic.split (0, 14400));
        elastic.moveEnd (0, 2400);
        expectEquals (elastic.notes[1].onset(), Frame (16800));
        expectEquals (elastic.warp().outputAt (14400), Frame (16800));
        expect (elastic.merge (0));
        expectEquals (elastic.warp().outputAt (first.end), Frame (24000));
        elastic.moveEnd (0, 999999);
        elastic.move (0, -999999);
        const auto clamped = elastic.warp();
        for (size_t i = 1; i < clamped.anchors.size(); ++i)
        {
            const auto a = clamped.anchors[i-1], b = clamped.anchors[i];
            expect (a.output < b.output && 2*(b.output-a.output) >= b.source-a.source &&
                    b.output-a.output <= 2*(b.source-a.source));
        }

        beginTest ("Printed harmonies are separate, follow note timing and level, leave rests silent and export intact");
        auto trio = baseline;
        auto session = original;
        trio.notes[0].above = trio.notes[0].below = 2;
        trio.notes[2].above = trio.notes[2].below = 2;
        trio.notes[0].level = -60;
        trio.moveEnd (0, -4800);
        std::vector<File> created;
        job.cancel = true;
        expect (job.printVoices (session, trio, created).failed() && created.empty() && session.edit.timeline == before);
        job.cancel = false;
        auto printedVoices = job.printVoices (session, trio, created);
        expect (printedVoices.wasOk(), printedVoices.getErrorMessage());
        expectEquals (static_cast<int> (created.size()), 3);
        expectEquals (session.mask, original.mask | StudioLane::harmonies);
        expect (session.frames == original.frames && session.save());
        auto savedTrio = StudioTake::scan (root).at (0);
        expectEquals (savedTrio.mask, session.mask);
        expect (! savedTrio.invalidTimeline);
        for (int lane : { int (Stem::dry), int (StudioLane::upper), int (StudioLane::lower) })
        {
            savedTrio.edit.solo = 1 << lane;
            expect (reader.open (savedTrio) && reader.read (out, 0, 2 * rate));
            const bool high = lane == StudioLane::upper;
            const bool lead = lane == Stem::dry;
            expectWithinAbsoluteError (frequency (10200), lead ? 220.f : high ? 261.63f : 174.61f, 3.f);
            expectWithinAbsoluteError (frequency (72000), lead ? 440.f : high ? 523.25f : 349.23f, 3.f);
            const float expected = .25f * juce::Decibels::decibelsToGain (lead ? -6.f : -15.f);
            expectWithinAbsoluteError (out.getMagnitude (0, 11500, 2400), expected, .025f);
            expectLessThan (out.getMagnitude (0, 20000, 2000), .01f);
            if (! lead) expectLessThan (out.getMagnitude (0, 34000, 12500), .00001f);
        }
        reader = {};
        const auto exportDir = root.getChildFile ("HarmonyStems");
        expect (job.renderStems (session, exportDir).wasOk());
        expectEquals (exportDir.getNumberOfChildFiles (File::findFiles, "*.wav"), 4);
        const auto copyFolder = root.getChildFile ("HarmonyCopy");
        expect (VoxProject::copyTake (session.folder, copyFolder).wasOk());
        auto migrated = StudioTake::scan (copyFolder).at (0);
        expectEquals (migrated.mask, session.mask);
        migrated.edit.solo = 1 << StudioLane::upper;
        expect (reader.open (migrated) && reader.read (out, 0, 2 * rate));
        expectWithinAbsoluteError (frequency (72000), 523.25f, 3.f);
        reader = {};
        auto harmonyOnly = baseline;
        harmonyOnly.notes[1].above = 4;
        session = original;
        created.clear();
        expect (job.printVoices (session, harmonyOnly, created).wasOk());
        expectEquals (static_cast<int> (created.size()), 1);
        expect (! session.edit.timeline.lanes.count (Stem::dry));
        expectEquals (session.mask, original.mask | (1 << StudioLane::upper));
        session.apply (original.edit);
        expectEquals (session.mask, original.mask);

        beginTest ("Stability reduces measured vibrato on a sustained tone without moving its centre");
        const auto vibrato = root.getChildFile ("Vibrato");
        expect (rec.startRecording (vibrato, RecordStemSelection::fromMask (1), 0));
        double carrier = 0;
        for (int i = 0; i < dry.getNumSamples(); ++i)
        {
            const auto angle = juce::MathConstants<double>::twoPi * i / rate;
            carrier += juce::MathConstants<double>::twoPi * 330 * std::exp2 (.025 * std::sin (angle * 5)) / rate;
            for (int channel = 0; channel < 2; ++channel) dry.setSample (channel, i, static_cast<float> (.25 * std::sin (carrier)));
        }
        rec.pushAudioBlock (dry, dry, dry, 0, {});
        rec.stopRecording();
        auto sustained = StudioTake::scan (vibrato).at (0);
        VocalScore steady;
        expect (steady.analyse (sustained, 0, 0, sustained.frames, job).wasOk());
        expectEquals (static_cast<int> (steady.notes.size()), 1);
        for (auto& note : steady.notes) note.stability = 100;
        File adjusted;
        expect (job.printNotes (sustained, steady, adjusted).wasOk());
        VocalScore measured;
        expect (measured.analyse (sustained, 0, 0, sustained.frames, job).wasOk());
        auto spread = [] (const VocalScore& data)
        {
            double sum = 0;
            int count = 0;
            for (const auto& point : data.curve)
                if (point.time >= 9600 && point.time < 86400 && point.midi > 0)
                {
                    const double error = point.midi - PitchTracker::midi (330);
                    sum += error * error;
                    ++count;
                }
            return count >= 150 ? std::sqrt (sum / count) : 100.;
        };
        expectGreaterThan (spread (steady), .15);
        expectLessThan (spread (measured), spread (steady) * .65);
        beginTest ("Note editor gestures, preview cancellation, Apply and studio undo");
        const auto demo = root.getChildFile ("Example");
        expect (rec.startRecording (demo, RecordStemSelection::fromMask (9), 0));
        double phase = 0;
        const double melody[] { 220, 247, 294, 329, 293, 261, 277, 247 };
        for (int j = 0; j < dry.getNumSamples(); ++j)
        {
            const double t0 = static_cast<double> (j) / rate;
            const double hz = melody[j / 12000] * (1 + .012 * std::sin (t0 * 30) + .015 * std::sin (t0 * 16));
            phase += juce::MathConstants<double>::twoPi * hz / rate;
            float v = j % 12000 > 1500 ? static_cast<float> (.24 * std::sin (phase) + .07 * std::sin (phase*2)) : 0;
            for (int c = 0; c < 2; ++c) dry.setSample (c, j, v);
        }
        rec.pushAudioBlock (dry, dry, dry, 0, sources);
        rec.stopRecording();
        {
            VoxRackEngine engine;
            engine.prepareForTesting (rate, 128);
            PluginManager plugins;
            StudioComponent studio (engine, plugins, demo);
            studio.setSize (1120, 640);
            studio.refresh();
            auto* open = dynamic_cast<juce::TextButton*> (studio.findChildWithID ("editNotes"));
            expect (open && open->isEnabled());
            if (! open) return;
            auto await = [&] (const auto& ready)
            {
                for (int i = 0; i < 500 && ! ready(); ++i) { juce::Thread::sleep (5); studio.tick(); }
                expect (ready());
            };
            for (int pass = 0; pass < 2; ++pass)
            {
                open->onClick();
                auto* editor = studio.findChildWithID ("vocalEditor");
                expect (editor && studio.busy());
                if (! editor) return;
                auto* cents = dynamic_cast<juce::Slider*> (editor->findChildWithID ("noteCents"));
                auto* time = dynamic_cast<juce::Slider*> (editor->findChildWithID ("noteTime"));
                auto* preview = dynamic_cast<juce::TextButton*> (editor->findChildWithID ("previewNotes"));
                auto* finish = dynamic_cast<juce::TextButton*> (editor->findChildWithID (pass ? "applyNotes" : "discardNotes"));
                expect (cents && time && preview && finish);
                if (! cents || ! time || ! preview || ! finish) return;
                await ([&] { return cents->isEnabled(); });
                auto gesture = [&] (int x, int dx, int dy)
                {
                    auto event = [&] (int deltaX, int deltaY)
                    {
                        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                            { static_cast<float> (x + deltaX), static_cast<float> (300 + deltaY) }, juce::ModifierKeys::leftButtonModifier,
                            1.f, 0.f, 0.f, 0.f, 0.f, editor, editor, juce::Time::getCurrentTime(),
                            { static_cast<float> (x), 300.f }, juce::Time::getCurrentTime(), 1, true);
                    };
                    editor->mouseDown (event (0, 0));
                    editor->mouseDrag (event (dx, dy));
                    editor->mouseUp (event (dx, dy));
                };
                gesture (272, 0, -55);
                expect (cents->getValue() >= 100);
                gesture (525, 22, 0);
                expect (time->getValue() > 20);
                expect (editor->keyPressed (juce::KeyPress (juce::KeyPress::upKey, 0, 0)));
                expectWithinAbsoluteError (cents->getValue(), 100., .01);
                auto button = [&] (const char* id) { return dynamic_cast<juce::TextButton*> (editor->findChildWithID (id)); };
                auto slider = [&] (const char* id) { return dynamic_cast<juce::Slider*> (editor->findChildWithID (id)); };
                expect (button ("harmonyAll") && button ("detectTempo") && slider ("noteGain") && slider ("noteTail"));
                button ("detectTempo")->onClick();
                expectWithinAbsoluteError (slider ("tempo")->getValue(), 120., .1);
                slider ("noteGain")->setValue (-3.0, juce::sendNotificationSync);
                slider ("noteStability")->setValue (30., juce::sendNotificationSync);
                slider ("noteTail")->setValue (-20., juce::sendNotificationSync);
                button ("tuneScale")->onClick();
                button ("harmonyAll")->onClick();
                expect (button ("soloHarmony")->isEnabled());
                button ("clearHarmony")->onClick();
                expect (! button ("soloHarmony")->isEnabled());
                expect (editor->keyPressed (juce::KeyPress ('Z', juce::ModifierKeys::commandModifier, 0)));
                expect (button ("soloHarmony")->isEnabled());
                studio.setSize (1012, 512);
                for (auto* child : editor->getChildren())
                {
                    expect (editor->getLocalBounds().contains (child->getBounds()) && child->getHeight() >= 22);
                    for (auto* other : editor->getChildren())
                        if (child != other && child->getBounds().intersects (other->getBounds()))
                            expect (false, "Overlapping editor controls");
                }
                studio.setSize (1120, 640);
                const auto snapshot = studio.createComponentSnapshot (studio.getLocalBounds());
                expect (snapshot.isValid());
                expect (preview->isEnabled());
                preview->onClick();
                await ([&] { return engine.studio().playing(); });
                expect (StudioTake::scan (demo).at (0).edit.timeline.lanes.empty());
                if (pass)
                {
                    slider ("noteGain")->setValue (-5.0, juce::sendNotificationSync);
                    expect (! engine.studio().playing());
                    expectEquals (rec.getLastRecordingDirectory().getNumberOfChildFiles (File::findFiles, "clip_*.wav"), 0);
                    button ("soloHarmony")->setToggleState (true, juce::dontSendNotification);
                    button ("soloHarmony")->onClick();
                    await ([&] { return engine.studio().playing(); });
                }
                finish->onClick();
                studio.tick();
                expect (! studio.busy() && ! engine.studio().playing());
                const auto saved = StudioTake::scan (demo).at (0);
                expectEquals (saved.folder.getNumberOfChildFiles (File::findFiles, "clip_*.wav"), 3 * pass);
                expect (saved.edit.timeline.lanes.empty() == ! pass);
                expectEquals (saved.mask, pass ? 9 | StudioLane::harmonies : 9);
                if (pass)
                {
                    expectEquals (saved.edit.audible (saved.mask), saved.mask);
                    auto sample = saved;
                    sample.edit.solo = 1 | StudioLane::harmonies;
                    const auto mixFile = demo.getChildFile ("trio.wav");
                    expect (job.render (sample, mixFile, false, 0).wasOk());
                    juce::AudioFormatManager formats;
                    formats.registerBasicFormats();
                    std::unique_ptr<juce::AudioFormatReader> mix (formats.createReaderFor (mixFile));
                    expect (mix && mix->lengthInSamples == sample.frames && mix->numChannels == 2);
                    Buffer rendered (2, 2 * rate);
                    if (mix && mix->read (&rendered, 0, 2 * rate, 0, true, true))
                    {
                        expect (reader.open (sample) && reader.read (out, 0, 2 * rate));
                        out.addFrom (0, 0, rendered, 0, 0, 2 * rate, -1);
                        expectLessThan (out.getMagnitude (0, 0, 2 * rate), .00001f);
                        sample.edit.solo = 1;
                        expect (reader.open (sample) && reader.read (out, 0, 2 * rate));
                        out.addFrom (0, 0, rendered, 0, 0, 2 * rate, -1);
                        expectGreaterThan (out.getMagnitude (0, 0, 2 * rate), .02f);
                        reader = {};
                    }
                    else expect (false, "Unable to read trio WAV");
                }
            }
            expect (studio.keyPressed (juce::KeyPress ('Z', juce::ModifierKeys::commandModifier, 0)));
            expect (StudioTake::scan (demo).at (0).edit.timeline.lanes.empty());
            expectEquals (StudioTake::scan (demo).at (0).mask, 9);
            expect (studio.keyPressed (juce::KeyPress ('Z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0)));
            expectEquals (StudioTake::scan (demo).at (0).mask, 9 | StudioLane::harmonies);
        }
        beginTest ("Closing a take with imported harmony waveforms releases its audio files");
        {
            VoxRackEngine engine;
            PluginManager plugins;
            StudioComponent studio (engine, plugins, demo);
            studio.refresh (rec.getLastRecordingDirectory());
        }
        expect (demo.deleteRecursively());
        root.deleteRecursively();
    }
};
static VocalScoreTests vocalScoreTests;
}
