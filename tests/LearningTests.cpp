#include "ui/LessonBar.h"
#include "ui/StageComponent.h"
#include "audio/VocalScore.h"
#include "ui/ProductionPanel.h"
#include "ui/StudioComponent.h"
#include "state/VoxProject.h"

namespace voxrack {
namespace {
using File = juce::File;
using Button = juce::Button;

struct LearningTests final : juce::UnitTest
{
    LearningTests() : UnitTest ("Getting started", "Studio") {}

    void runTest() override
    {
        const auto root = File::getSpecialLocation (File::tempDirectory).getChildFile (juce::Uuid().toString());
        const juce::ScopeGuard cleanup { [&] { root.deleteRecursively(); } };
        ReleaseSession store (root);
        SessionState initial;
        store.begin (initial);
        VoxRackEngine engine;
        GuideComponent guide (engine, store);
        guide.setSize (1012, 510);
        beginTest ("First launch offers offline practice, goal selection and reversible mode choice");
        for (auto id : { "startSample", "startRecord", "startSing", "startLive", "startMix", "toggleMode", "deviceSetup" })
        {
            auto* b = dynamic_cast<Button*> (guide.findChildWithID (id));
            expect (b && b->isVisible() && b->isEnabled() && b->getWidth() > 60 && b->getHeight() >= 26, id);
        }
        beginTest ("Beginner layout keeps record and panic available, professional mode persists on restart");
        TopBarComponent bar;
        bar.setSize (1024, 640);
        guide.modeChanged = [&] (bool beginner) { bar.setBeginner (beginner); };
        bar.setBeginner (store.beginner());
        expect (store.beginner());
        expect (! bar.findChildWithID ("professional")->isVisible());
        for (auto id : { "record", "panic", "stage", "studio", "stems", "guide" })
            expect (bar.findChildWithID (id)->isVisible() && ! bar.findChildWithID (id)->getBounds().isEmpty());
        expect (bar.findChildWithID ("guide")->getWidth() >= 84);
        bar.setSafety (true, false);
        expect (bar.findChildWithID ("live") && bar.findChildWithID ("live")->isVisible(), "Show lock must remain reachable");
        bar.setSafety (false, false);
        guide.toggleMode();
        expect (! ReleaseSession (root).beginner());
        expect (bar.findChildWithID ("professional")->isVisible());
        guide.page (2);
        expect (! guide.findChildWithID ("startSample")->isVisible());
        expectEquals (store.guidePage(), 2);
        guide.home();
        expect (guide.findChildWithID ("startSample")->isVisible());
        expectEquals (store.guidePage(), 2);
        beginTest ("Upgrades keep the professional workspace and completed guide");
        const auto existing = root.getChildFile ("upgrade");
        expect (existing.createDirectory().wasOk());
        ReleaseSession upgrade (existing);
        expect (upgrade.rememberPage (-1));
        upgrade.begin (initial);
        expect (! upgrade.beginner() && upgrade.guidePage() == -1);

        beginTest ("Recording lesson waits for separate stems and a successful take before teaching edits");
        LessonBar lesson;
        LessonBar::Progress state;
        auto check = [&] (const char* id)
        {
            lesson.observe (state);
            expectEquals (lesson.target(), juce::String (id));
        };
        lesson.start (GuideComponent::Goal::record);
        check ("addTrack");
        state.track = true;
        check ("stems");
        state.stems = true;
        check ("record");
        state.recording = true;
        check ("playTrack");
        state.playing = true;
        check ("record");
        state.recording = false;
        state.recorded = true;
        check ("stopTrack");
        state.playing = false;
        check ("studio");
        state.studio = true;
        check ("editNotes");
        state.editing = true;
        check ("tuneScale");
        state.changed = true;
        check ("applyNotes");
        state.editing = state.changed = false;
        check ("editNotes");
        state.applied = true;
        check ("produce");
        state.producing = true;
        check ("analyseMix");
        state.analysed = true;
        check ("previewMaster");
        state.mastered = true;
        check ("deliver");
        check ("deliver");
        state.delivered = true;
        check ("locateDelivery");
        lesson.close();
        expect (! lesson.isVisible());
        beginTest ("Practice bypasses hardware and preview training waits for the user to leave preview");
        state = {};
        lesson.start (GuideComponent::Goal::sample);
        check ("playTake");
        state.playingTake = true;
        check ("editNotes");
        lesson.start (GuideComponent::Goal::live);
        check ("streamPreview");
        state.preview = true;
        check ("streamPreview");
        state.preview = false;
        check ("");
        lesson.start (GuideComponent::Goal::sing);
        check ("addTrack");
        state.track = true;
        check ("playTrack");
        lesson.start (GuideComponent::Goal::mix);
        check ("produce");
        beginTest ("Lesson highlights resolve to the real preparation, monitoring and navigation controls");
        StageComponent stage (engine);
        stage.setSize (1012, 510);
        for (const auto id : { "addTrack", "playTrack", "stopTrack" })
            expect (stage.findChildWithID (id) && stage.findChildWithID (id)->isVisible(), id);
        guide.page (2);
        expect (guide.findChildWithID ("streamPreview") != nullptr);
        beginTest ("An offline example reopens with independent pitched audio and backing and cannot overwrite an existing project");
        const auto example = root.getChildFile ("Summer.voxproject");
        const auto result = VoxProject::createPractice (example);
        expect (result.wasOk(), result.getErrorMessage());
        if (result.failed()) return;
        const auto manifest = example.getChildFile ("project.json");
        const auto before = manifest.loadFileAsString();
        expect (VoxProject::createPractice (example).failed());
        expect (manifest.loadFileAsString() == before && before.isNotEmpty());
        VoxProject doc;
        expect (doc.load (manifest).wasOk());
        expect (! doc.session.snapshot.mixer.softwareMonitorEnabled);
        expect (doc.setlist.active() && File (doc.setlist.active()->path).isAChildOf (example));
        const auto library = VoxProject::recordings (example);
        const auto takes = StudioTake::scan (library);
        expectEquals ((int) takes.size(), 1);
        if (takes.empty()) return;
        auto t = takes.front();
        expectEquals (t.mask, 9);
        expect (static_cast<double> (t.frames) >= 6 * t.rate && ! t.files[0].hasIdenticalContentTo (t.files[3]));
        VocalScore score;
        StudioJob job;
        expect (score.analyse (t, 0, 0, t.frames, job).wasOk());
        expect (score.notes.size() >= 8);
        MixAnalysis mix;
        expect (job.suggestMix (t, mix, true, 0).wasOk() && mix.measured == 9);
        MasterReport report;
        const auto output = root.getChildFile ("Delivery");
        expect (job.deliver (t, output, report, false, true).wasOk());
        expect (output.getChildFile ("Master.wav").getSize() > 1000);
        expect (output.getChildFile ("Master.flac").getSize() > 1000);

        beginTest ("The sample supports the actual studio buttons from playback through pitch correction and mastering");
        engine.prepareForTesting (48000, 128);
        PluginManager plugins;
        StudioComponent studioView (engine, plugins, library);
        studioView.setSize (1012, 510);
        studioView.refresh();
        auto click = [&] (juce::Component& parent, const char* id)
        {
            auto* b = dynamic_cast<Button*> (parent.findChildWithID (id));
            const bool available = b && b->isVisible() && b->isEnabled() && ! b->getBounds().isEmpty();
            expect (available, id);
            if (available) b->onClick();
        };
        auto wait = [&] (const auto& ready)
        {
            for (int i = 0; ! ready() && i < 3500; ++i)
            {
                juce::Thread::sleep (3);
                studioView.tick();
            }
            expect (ready());
        };
        state = {};
        lesson.start (GuideComponent::Goal::sample);
        studioView.onNotesApplied = [&] { state.applied = true; };
        auto step = [&] (const char* target)
        {
            state.readStudio (studioView);
            state.playingTake = engine.studio().playing();
            check (target);
        };
        step ("playTake");
        click (studioView, "playTake");
        step ("editNotes");
        expect (engine.studio().playing());
        click (studioView, "editNotes");
        auto* notes = studioView.findChildWithID ("vocalEditor");
        if (! notes) { expect (false); return; }
        wait ([&] { return notes->findChildWithID ("tuneScale")->isEnabled(); });
        step ("tuneScale");
        click (*notes, "tuneScale");
        step ("applyNotes");
        click (*notes, "applyNotes");
        wait ([&] { return ! studioView.editingNotes(); });
        expect (! StudioTake::scan (library).front().edit.timeline.lanes.empty());
        step ("produce");
        click (studioView, "produce");
        step ("analyseMix");
        auto* panel = dynamic_cast<ProductionPanel*> (studioView.findChildWithID ("production"));
        if (! panel) { expect (false); return; }
        click (*panel, "analyseMix");
        wait ([&] { return ! panel->running(); });
        step ("previewMaster");
        click (*panel, "previewMaster");
        wait ([&] { return ! panel->running(); });
        expect (engine.studio().playing());
        expect (panel->findChildWithID ("deliver") && panel->findChildWithID ("deliver")->isEnabled());
        expect (panel->findChildWithID ("locateDelivery") != nullptr);
        expect (panel->hasAnalysis() && panel->hasMaster());
        panel->deliverTo ({});
        expect (! panel->running() && ! panel->delivered());
        step ("deliver");
        panel->deliverTo (root);
        wait ([&] { return ! panel->running(); });
        expect (panel->delivered());
        step ("locateDelivery");
        expect (root.findChildFiles (File::findFiles, true, "Master.wav").size() == 2);
        click (*panel, "cancelProduction");
        studioView.tick();

        beginTest ("Simulated mic and backing are recorded as independent editable tracks for delivery");
        auto& recorder = engine.getRecorder();
        auto& player = engine.getBackingTrackPlayer();
        stage.importTrack (t.files[Stem::backing]);
        expect (stage.songs().active() != nullptr);
        const auto recordings = root.getChildFile ("Actual takes");
        expect (recorder.startRecording (recordings, RecordStemSelection::fromMask (9), 0));
        click (stage, "playTrack");
        expect (player.isPlaying());
        juce::Thread::sleep (60);
        juce::AudioBuffer<float> mic (2, 128), monitor (2, 128), stream (2, 128);
        for (int block = 0; block < 750; ++block)
        {
            for (int i = 0; i < 128; ++i)
            {
                const auto x = .12 * std::sin (juce::MathConstants<double>::twoPi * (block*128+i) * 220 / 48000.);
                for (int ch = 0; ch < 2; ++ch) mic.setSample (ch, i, static_cast<float> (x));
            }
            engine.processBlockForTesting (mic, monitor, stream);
            if (block % 32 == 0) juce::Thread::sleep (2);
        }
        recorder.stopRecording();
        click (stage, "stopTrack");
        player.unload();
        const auto recorded = StudioTake::scan (recordings);
        expect (recorded.size() == 1 && recorded.front().mask == 9 && recorded.front().frames == 96000);
        if (recorded.empty()) return;
        auto song = recorded.front();
        expect (score.analyse (song, 0, 0, song.frames, job).wasOk() && ! score.notes.empty());
        expect (job.suggestMix (song, mix, true, 0).wasOk() && song.edit.audible (song.mask) == 9);
        expect (job.deliver (song, root.getChildFile ("Recorded delivery"), report, false, false).wasOk());
    }
};
static LearningTests learningTests;
}
}
