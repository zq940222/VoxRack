#include "ui/StudioComponent.h"
#include "state/VoxProject.h"
#include "audio/TakeLayers.h"
#include "ui/TempoPanel.h"
#include "ui/ChordPanel.h"
#include "ui/StageComponent.h"

namespace {
using namespace voxrack;

class MusicTimeTests final : public juce::UnitTest
{
public:
    MusicTimeTests() : UnitTest ("Musical timeline", "Studio") {}
    void runTest() override
    {
        auto root = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (juce::Uuid().toString());
        juce::ScopeGuard remove ([root] { root.deleteRecursively(); });
        beginTest ("Mixed meter grid and snap across tempo boundaries and a pickup");
        MusicMap map;
        expect (map.put ({ 1, 120, 4, 4, .25 }) && map.put ({ 3, 90, 3, 4 }) && map.put ({ 4, 120, 6, 8 }));
        expect (map.barAt (.2) == 0 && map.barAt (.25) == 1 && map.barAt (4.25) == 3);
        expectWithinAbsoluteError (map.timeOf (5), 7.75, .000001);
        expectWithinAbsoluteError (map.nearest (6.34, 2), 6.375, .000001);
        expectWithinAbsoluteError (map.nearest (4.20, 0), 4.25, .000001);
        expectEquals (map.snapped (static_cast<Frame> (6.49 * 48000), 48000), Frame (312000));
        auto grid = map.grid (4.25, 7.75, 1);
        expect (grid.size() == 10 && grid[0].downbeat && grid[3].bar == 4 && grid[3].downbeat && grid.back().bar == 5);
        expect (map.mark (3., "B") && map.mark (.25, "A") && map.mark (3., "Chorus"));
        MusicMap copy;
        expect (copy.decode (juce::JSON::parse (juce::JSON::toString (map.encode()))) && copy == map);
        expect (! copy.put ({ 0, 0, 0, 0 }) && ! copy.decode (juce::var()) && copy == map);
        copy.erase (3);
        expectWithinAbsoluteError (copy.timeOf (4), 6.25, .000001);
        expect (copy.put ({ 1, 60, 4, 4, .25 }) && copy.timeOf (4) == 12.25 && copy.sections.back().time == 3.);
        beginTest ("A weak beat and an off-beat loop keep their original accent, with tempo changes in the guide");
        PunchPlan plan;
        plan.rate = 48000;
        plan.length = 48000 * 4;
        plan.bars = 1;
        TakeLayer::prepareClicks (plan, map, 3.75);
        expectEquals (plan.lead(), 96000);
        const auto has = [&] (int frame, bool accent)
        {
            return std::any_of (plan.clicks.begin(), plan.clicks.end(), [=] (auto c) { return c.frame == frame && c.accent == accent; });
        };
        expect (has (0, false) && has (24000, true) && has (56000, false) && has (120000, true) && has (132000, false));
        plan.bars = 0;
        TakeLayer::prepareClicks (plan, map, 3.875);
        expect (! plan.clicks.empty() && plan.clicks.front().frame == 18000);
        beginTest ("Render the planned metronome into headphones, not the recorded stem");
        MultiStemRecorder rec;
        rec.prepare (48000, 257);
        plan.length = 24500;
        plan.passes = 2;
        TakeLayer::prepareClicks (plan, map, 3.875);
        const auto raw = root.getChildFile ("capture");
        expect (rec.startRecording (raw, RecordStemSelection::fromMask (1), 0, {}, std::make_unique<PunchPlan> (plan)));
        juce::AudioBuffer<float> dry (2, 257), cue (2, 257), clicks (2, 50000);
        dry.clear();
        for (int n = 0; n < 49000; n += 257)
        {
            cue.clear();
            rec.pushAudioBlock (dry, dry, dry, 0, {}, 0, &cue);
            clicks.copyFrom (0, n, cue, 0, 0, 257);
        }
        rec.stopRecording();
        expect (rec.punchDone() && rec.capturedFrames() == 49000);
        for (int n : { 0, 24500 })
        {
            expectLessThan (clicks.getMagnitude (0, n, 18000), .000001f);
            expectGreaterThan (clicks.getMagnitude (0, n + 18000, 400), .15f);
        }
        beginTest ("Detect 96 BPM after silence, distinguish pickup from first downbeat and reject silence");
        const auto files = root.getChildFile ("beats");
        rec.prepare (48000, 30000);
        juce::AudioBuffer<float> rhythm (2, 30000);
        for (bool silent : { false, true })
        {
            expect (rec.startRecording (files, RecordStemSelection::fromMask (8), 0));
            Stem::Inputs inputs {};
            inputs[Stem::backing] = &rhythm;
            for (int i = 0; i < 13; ++i)
            {
                rhythm.clear();
                if (! silent)
                    for (int j = 0; j < 720; ++j)
                        rhythm.setSample (0, 6000+j, (i % 4 == 1 ? .9f : .2f) * static_cast<float> (std::sin (j * .38)));
                rec.pushAudioBlock (rhythm, rhythm, rhythm, 0, inputs);
                for (int wait = 0; wait < 200 && rec.getQueuedFrames() > 64000; ++wait) juce::Thread::sleep (3);
            }
            rec.stopRecording();
            expectEquals (rec.getDroppedSamples(), int64_t (0));
            const auto tracks = StudioTake::scan (files);
            if (tracks.empty()) { expect (false); return; }
            std::atomic<bool> cancel {};
            auto estimate = MusicMap::analyse (tracks.front(), 4, 4, cancel);
            expect (estimate.has_value() != silent);
            if (silent)
            {
                StudioJob silenceJob;
                ChordTrack chords;
                expect (chords.put (0., { 5, 0 }));
                expect (chords.analyse (tracks.front(), Stem::backing, false, silenceJob).failed());
                expectEquals (chords.at (0).name(), juce::String ("F"));
            }
            if (estimate)
            {
                expect (estimate->accented);
                expectWithinAbsoluteError (estimate->bpm, 96., .1);
                expectWithinAbsoluteError (estimate->first, .75, .006);
            }
            cancel = true;
            expect (! MusicMap::analyse (tracks.front(), 4, 4, cancel));
        }
        beginTest ("Per-beat seventh chords, silence and tempo changes at 44.1 kHz");
        const auto chordDir = root.getChildFile ("chordBeats");
        rec.prepare (44100, 22050);
        expect (rec.startRecording (chordDir, RecordStemSelection::fromMask (8), 0));
        constexpr int tones[][4] { { 48, 52, 55, 59 }, { 0, 0, 0, 0 }, { 43, 47, 50, 53 }, { 45, 48, 52, 55 } };
        for (int beat = 0; beat < 4; ++beat)
        {
            juce::AudioBuffer<float> block (2, beat < 2 ? 22050 : 14700);
            block.clear();
            for (int midi : tones[beat])
                if (midi)
                    for (int i = 0; i < block.getNumSamples(); ++i)
                    {
                        const auto f = 440. * std::exp2 ((midi - 69) / 12.);
                        block.addSample (1, i, float (.15 * std::sin (juce::MathConstants<double>::twoPi * f * i / 44100.)));
                    }
            Stem::Inputs input {};
            input[Stem::backing] = &block;
            rec.pushAudioBlock (block, block, block, 0, input);
        }
        rec.stopRecording();
        auto progression = StudioTake::scan (chordDir).at (0);
        expect (progression.edit.music.put ({ 1, 120, 2, 4 }) && progression.edit.music.put ({ 2, 180, 2, 4 }));
        StudioJob seventhJob;
        ChordTrack sevenths;
        expect (sevenths.analyse (progression, Stem::backing, true, seventhJob).wasOk());
        expectEquals (sevenths.at (0.).name(), juce::String ("Cmaj7"));
        expectEquals (sevenths.at (.75).name(), juce::String ("N.C."));
        expectEquals (sevenths.at (1.3).name(), juce::String ("G7"));
        expectEquals (sevenths.at (1.4).name(), juce::String ("Am7"));
        beginTest ("A rounded 44.1 kHz punch retains the first beat at fractional tempos");
        MusicMap fractional;
        fractional.put ({ 1, 123.4, 4, 4 });
        plan.rate = 44100;
        const double exact = fractional.timeOf (2);
        const auto rounded = static_cast<double> (std::llround (exact * plan.rate)) / plan.rate;
        TakeLayer::prepareClicks (plan, fractional, rounded);
        expect (! plan.clicks.empty() && plan.clicks.front().frame == 0 && plan.clicks.front().accent);
        beginTest ("Open the musical timeline from the practice song");
        const auto project = root.getChildFile ("music.voxproject");
        expect (VoxProject::createPractice (project).wasOk());
        beginTest ("Detect arpeggiated C Am F G on the actual practice backing");
        auto song = StudioTake::scan (VoxProject::recordings (project)).at (0);
        StudioJob chordJob;
        ChordTrack detected;
        auto scan = detected.analyse (song, Stem::backing, false, chordJob);
        expect (scan.wasOk(), scan.getErrorMessage());
        expectEquals (int (detected.events.size()), 4);
        int barIndex = 0;
        for (auto name : { "C", "Am", "F", "G" })
            expectEquals (detected.at (barIndex++ * 2.).name(), juce::String (name));
        auto saved = detected;
        chordJob.cancel = true;
        expect (detected.analyse (song, Stem::backing, true, chordJob).failed() && saved == detected);
        expect (saved.put (3.125, {}) && saved.at (3.125).root == -1);
        expect (! saved.put (-1, { 2, 0 }) && ! saved.put (0, { 12, 1 }) && ! saved.put (1, { 1, 99 }));
        song.edit.music.chords = saved;
        MusicMap loaded;
        auto data = juce::JSON::parse (juce::JSON::toString (song.edit.music.encode()));
        expect (loaded.decode (data) && loaded.chords == saved);
        data.getDynamicObject()->setProperty ("chords", "invalid");
        expect (! loaded.decode (data) && loaded.chords == saved);
        data.getDynamicObject()->removeProperty ("chords");
        expect (loaded.decode (data) && loaded.chords.events.empty());
        VoxRackEngine engine;
        engine.prepareForTesting (48000, 128);
        PluginManager plugins;
        VoxRackLookAndFeel look;
        StudioComponent studio (engine, plugins, VoxProject::recordings (project));
        studio.setLookAndFeel (&look);
        studio.setSize (1012, 512);
        studio.refresh();
        expect (studio.findChildWithID ("openPianoRoll") != nullptr, "MIDI piano roll entry");
        auto* open = dynamic_cast<juce::TextButton*> (studio.findChildWithID ("musicTime"));
        expect (open && open->isVisible() && open->isEnabled());
        if (! open) return;
        open->onClick();
        auto* panel = dynamic_cast<TempoPanel*> (studio.findChildWithID ("tempoTrack"));
        expect (panel && studio.busy());
        if (! panel) return;
        auto press = [&] (juce::Component& parent, const char* id)
        {
            auto* b = dynamic_cast<juce::TextButton*> (parent.findChildWithID (id));
            expect (b && b->isEnabled() && b->isVisible(), id);
            if (b && b->isEnabled()) b->onClick();
        };
        auto input = [&] (const char* id, juce::String value)
        {
            auto* e = dynamic_cast<juce::TextEditor*> (panel->findChildWithID (id));
            expect (e && e->isEnabled(), id);
            if (e) e->setText (value, false);
        };
        auto options = [&] (const char* id, int value)
        {
            auto* box = dynamic_cast<juce::ComboBox*> (panel->findChildWithID (id));
            expect (box != nullptr);
            if (box) box->setSelectedId (value, juce::sendNotificationSync);
        };
        auto snapshot = [&] (juce::String name)
        {
            auto dir = juce::SystemStats::getEnvironmentVariable ("VOXRACK_MUSIC_SNAPSHOT", {});
            if (dir.isEmpty()) return;
            auto image = studio.createComponentSnapshot (studio.getLocalBounds());
            juce::FileOutputStream out (juce::File (dir).getChildFile ("VoxRack-v2.3-" + name + ".png"));
            out.setPosition (0);
            out.truncate();
            expect (juce::PNGImageFormat().writeImageToStream (image, out));
        };
        press (*panel, "analyseBacking");
        for (int i = 0; i < 800 && ! panel->findChildWithID ("applyMusic")->isEnabled(); ++i)
        {
            juce::Thread::sleep (5);
            studio.tick();
        }
        expect (panel->result().enabled);
        expectWithinAbsoluteError (panel->result().points.front().bpm, 120., .3);
        input ("firstBeat", "0");
        input ("projectBpm", "120");
        options ("gridDivision", 3);
        input ("changeBar", "3");
        input ("changeBpm", "90");
        options ("changeMeter", 304);
        press (*panel, "writeTempo");
        input ("changeBar", "4");
        input ("changeBpm", "140");
        options ("changeMeter", 608);
        press (*panel, "writeTempo");
        for (const auto& mark : { std::pair { "0", "主歌" }, { "4", "副歌" }, { "6", "间奏" } })
        {
            input ("sectionTime", mark.first);
            input ("sectionName", u8 (mark.second));
            press (*panel, "writeSection");
        }
        for (auto* c : panel->getChildren())
            expect (panel->getLocalBounds().contains (c->getBounds()) && c->getHeight() >= 22);
        snapshot ("tempo");
        press (*panel, "applyMusic");
        studio.tick();
        expect (! studio.busy() && studio.music().points.size() == 3 && studio.music().sections.size() == 3);
        auto result = studio.music();
        studio.refresh();
        expect (studio.music() == result);
        snapshot ("grid");
        press (studio, "nextSection");
        expectEquals (studio.position(), Frame (192000));
        expect (studio.keyPressed (juce::KeyPress (']')));
        expectEquals (studio.position(), Frame (288000));
        press (studio, "previousSection");
        expectEquals (studio.position(), Frame (192000));
        beginTest ("Click, Alt bypass, tempo map undo and project interchange");
        auto gesture = [&] (int x, bool bypass)
        {
            const juce::Point<float> point { static_cast<float> (x), 185.f };
            juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), point,
                juce::ModifierKeys::leftButtonModifier | (bypass ? juce::ModifierKeys::altModifier : 0),
                1.f, 0.f, 0.f, 0.f, 0.f, &studio, &studio, juce::Time::getCurrentTime(), point, juce::Time::getCurrentTime(), 1, false);
            studio.mouseDown (e);
            studio.mouseUp (e);
        };
        gesture (456, false);
        expectEquals (studio.position(), Frame (48000));
        gesture (456, true);
        expectEquals (studio.position(), static_cast<Frame> (std::llround (77. / 633. * 384000.)));
        press (studio, "toggleSnap");
        expect (! studio.music().snap);
        expect (studio.keyPressed (juce::KeyPress ('Z', juce::ModifierKeys::commandModifier, 0)));
        expect (studio.music() == result);
        beginTest ("Selection, clip edge and clip move use the snapped source edge");
        auto drag = [&] (int x1, int x2, int y)
        {
            auto event = [&] (int x)
            {
                return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                    { static_cast<float> (x), static_cast<float> (y) }, juce::ModifierKeys::leftButtonModifier,
                    1.f, 0.f, 0.f, 0.f, 0.f, &studio, &studio, juce::Time::getCurrentTime(),
                    { static_cast<float> (x1), static_cast<float> (y) }, juce::Time::getCurrentTime(), 1, true);
            };
            studio.mouseDown (event (x1));
            studio.mouseDrag (event (x2));
            studio.mouseUp (event (x2));
        };
        drag (456, 535, 230);
        press (studio, "recordLayers");
        auto* range = studio.findChildWithID ("layerPanel");
        if (! range) { expect (false); return; }
        for (auto id : { "punchIn", "punchOut" })
        {
            auto* value = dynamic_cast<juce::TextEditor*> (range->findChildWithID (id));
            expect (value && value->getText().getIntValue() == (juce::String (id) == "punchIn" ? 1 : 2));
        }
        press (*range, "leaveLayers");
        studio.tick();
        press (studio, "splitClip");
        auto parts = [&] { return StudioTake::scan (VoxProject::recordings (project)).front().edit.timeline.clips (0, 384000); };
        expect (parts().size() == 2 && parts().front().end() == 48000);
        drag (457, 433, 201);
        expectEquals (parts().front().end(), Frame (36000));
        drag (550, 595, 201);
        expectEquals (parts().back().at, Frame (72000));
        for (int i = 0; i < 3; ++i) expect (studio.keyPressed (juce::KeyPress ('Z', juce::ModifierKeys::commandModifier, 0)));
        beginTest ("Detect, audition, correct, delete and commit chord events in the studio");
        studio.setRoot (VoxProject::recordings (project), MusicMap {});
        press (studio, "chordTrack");
        auto* chordPanel = dynamic_cast<ChordPanel*> (studio.findChildWithID ("chordEditor"));
        if (! chordPanel) { expect (false); return; }
        press (*chordPanel, "detectChords");
        for (int i = 0; i < 800 && ! chordPanel->findChildWithID ("applyChords")->isEnabled(); ++i)
        {
            juce::Thread::sleep (5);
            studio.tick();
        }
        expect (chordPanel->result() == detected);
        for (auto* c : chordPanel->getChildren())
        {
            expect (chordPanel->getLocalBounds().contains (c->getBounds()) && c->getHeight() >= 22);
            for (auto* other : chordPanel->getChildren())
                if (other != c && c->getBounds().intersects (other->getBounds())) expect (false, "Overlapping chord controls");
        }
        const auto file = juce::SystemStats::getEnvironmentVariable ("VOXRACK_CHORD_SNAPSHOT", {});
        if (file.isNotEmpty())
        {
            juce::FileOutputStream output { juce::File (file) };
            output.setPosition (0);
            output.truncate();
            expect (juce::PNGImageFormat().writeImageToStream (studio.createComponentSnapshot (studio.getLocalBounds()), output));
        }
        press (*chordPanel, "nextChord");
        expectEquals (chordPanel->cursor(), Frame (96000));
        press (*chordPanel, "playChords");
        expect (engine.studio().playing());
        press (*chordPanel, "playChords");
        auto* type = dynamic_cast<juce::ComboBox*> (chordPanel->findChildWithID ("chordType"));
        if (! type) { expect (false); return; }
        type->setSelectedId (8, juce::sendNotificationSync);
        press (*chordPanel, "writeChord");
        expectEquals (chordPanel->result().at (2).name(), juce::String ("Am7"));
        press (*chordPanel, "deleteChord");
        expectEquals (chordPanel->result().at (2).name(), juce::String ("C"));
        press (*chordPanel, "writeChord");
        press (*chordPanel, "applyChords");
        studio.tick();
        expect (! studio.busy() && studio.music().chords.events.size() == 4);
        expect (studio.keyPressed (juce::KeyPress ('Z', juce::ModifierKeys::commandModifier, 0)));
        expect (studio.music().chords.events.empty());
        expect (studio.keyPressed (juce::KeyPress ('Z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0)));
        result.chords = studio.music().chords;
        expect (result.chords.events.size() == 4);
        expect (StudioTake::scan (VoxProject::recordings (project)).at (0).edit.music.chords == result.chords);
        press (studio, "chordTrack");
        chordPanel = dynamic_cast<ChordPanel*> (studio.findChildWithID ("chordEditor"));
        if (! chordPanel) { expect (false); return; }
        press (*chordPanel, "deleteChord");
        press (*chordPanel, "discardChords");
        studio.tick();
        expect (studio.music().chords == result.chords);
        studio.setRoot (VoxProject::recordings (project), result);

        beginTest ("Project round trip, inherited clock, cancel without edits");
        VoxProject doc, reopen;
        expect (doc.load (project.getChildFile ("project.json")).wasOk());
        doc.music = studio.music();
        expect (doc.save (project).wasOk() && reopen.load (project.getChildFile ("project.json")).wasOk());
        expect (reopen.music == result);
        studio.setRoot (VoxProject::recordings (project), map);
        expect (studio.music() == map);
        press (studio, "recordLayers");
        auto* layer = studio.findChildWithID ("layerPanel");
        if (! layer) { expect (false); return; }
        auto* bpm = dynamic_cast<juce::TextEditor*> (layer->findChildWithID ("tempo"));
        expect (bpm && ! bpm->isEnabled() && bpm->getText().getIntValue() == 120);
        press (*layer, "leaveLayers");
        studio.tick();
        press (studio, "musicTime");
        panel = dynamic_cast<TempoPanel*> (studio.findChildWithID ("tempoTrack"));
        if (! panel) { expect (false); return; }
        input ("projectBpm", "70");
        press (*panel, "cancelMusic");
        studio.tick();
        expect (studio.music() == map);
        press (studio, "editNotes");
        auto* editor = studio.findChildWithID ("vocalEditor");
        if (! editor) { expect (false); return; }
        for (int i = 0; i < 1000 && ! editor->findChildWithID ("noteCents")->isEnabled(); ++i)
        {
            juce::Thread::sleep (5);
            studio.tick();
        }
        auto* tempo = dynamic_cast<juce::Slider*> (editor->findChildWithID ("tempo"));
        expect (tempo && ! tempo->isEnabled() && juce::approximatelyEqual (tempo->getValue(), 120.));
        press (*editor, "discardNotes");
        studio.tick();
        beginTest ("Stage seek follows the project grid with an unsnapped Alt override");
        StageComponent stage (engine);
        stage.setProjectMode (true);
        stage.setSize (1012, 512);
        stage.prepareLesson();
        stage.music = [&studio]() -> const MusicMap& { return studio.music(); };
        stage.importTrack (StudioTake::scan (VoxProject::recordings (project)).front().files[Stem::backing]);
        auto seek = [&] (bool bypass)
        {
            juce::Point<float> p { 407.f, 145.f };
            auto e = juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), p,
                juce::ModifierKeys::leftButtonModifier | (bypass ? juce::ModifierKeys::altModifier : 0),
                1.f, 0.f, 0.f, 0.f, 0.f, &stage, &stage, juce::Time::getCurrentTime(), p, juce::Time::getCurrentTime(), 1, false);
            stage.mouseUp (e);
            return engine.getBackingTrackPlayer().getPositionSeconds();
        };
        expectWithinAbsoluteError (seek (false), 1.25, .001);
        expectWithinAbsoluteError (seek (true), 8. * 126 / 714, .001);
        engine.getBackingTrackPlayer().unload();
        studio.setLookAndFeel (nullptr);
    }
};
static MusicTimeTests musicTimeTests;
}
