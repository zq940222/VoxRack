#include "ui/ExchangePanel.h"
#include "audio/ProjectExchange.h"
#include "ui/StudioComponent.h"

namespace {
using namespace voxrack;
using File = juce::File;
struct ExchangeTests final : juce::UnitTest
{
    ExchangeTests() : UnitTest ("Project exchange", "Studio") {}
    void runTest() override
    {
        beginTest ("Exchange is accessible in an empty studio");
        auto root = File::getSpecialLocation (File::tempDirectory).getChildFile (juce::Uuid().toString());
        juce::ScopeGuard cleanup ([root] { root.deleteRecursively(); });
        VoxRackEngine engine;
        engine.prepareForTesting (48000, 256);
        PluginManager plugins;
        VoxRackLookAndFeel look;
        StudioComponent studio (engine, plugins, root);
        studio.setSize (1012, 512);
        studio.setLookAndFeel (&look);
        studio.refresh();
        auto* entry = dynamic_cast<juce::Button*> (studio.findChildWithID ("openExchange"));
        expect (entry && entry->isVisible() && entry->isEnabled(), "Missing exchange entry");
        studio.setLookAndFeel (nullptr);
        if (juce::SystemStats::getEnvironmentVariable ("VOXRACK_TEST_AAF", {}) != "1") return;
        beginTest ("DAWproject editable clips and MIDI, embedded AAF PCM, rendered stems");
        StudioTake source;
        source.folder = root.getChildFile ("Source");
        expect (source.folder.createDirectory().wasOk());
        source.rate = 44100;
        source.name = u8 ("对白 & 音乐");
        source.frames = source.edit.end = 176400;
        auto& e = source.edit;
        const int id = e.addTrack (u8 ("主唱"));
        const int keys = e.addTrack ("Keys");
        auto pattern = std::make_shared<MidiPattern>();
        pattern->notes = { { 60, 120, 66, 100, 2 }, { 2000, 220, 60, 78, 1 } };
        e.strips[keys].midi = pattern;
        e.strips[id].pan = -20;
        e.gain[id] = -6;
        e.strips[id].volume = { { 0, 30 }, { 44100, 30 } };
        e.mute = 1 << keys;
        expect (e.music.put ({ 1, 100, 4, 4, .125 }) && e.music.put ({ 2, 90, 3, 4 }));
        expect (e.music.mark (.3, u8 ("主歌")));
        SampleData sound;
        sound.rate = 44100;
        sound.audio.setSize (1, 44100);
        sound.audio.clear();
        sound.audio.setSample (0, 100, .5f);
        StudioClip c;
        c.file = "clip_" + juce::Uuid().toString() + ".wav";
        expect (sound.write (source.folder.getChildFile (c.file)));
        c.at = 4321;
        c.offset = 100;
        c.length = 13050;
        c.label = "A & B";
        c.fadeOut = 210;
        auto copy = c;
        copy.at = 40000;
        copy.fadeOut = 0;
        e.timeline.lanes[id] = { c, copy };
        source.apply (e);
        expect (source.save());
        auto snapshot = juce::SystemStats::getEnvironmentVariable ("VOXRACK_EXCHANGE_SNAPSHOT", {});
        for (int mode = 0; mode < 3; ++mode)
        {
            bool aaf = mode == 1, render = mode == 2;
            const auto file = root.getChildFile (aaf ? "VoxRack.aaf" : render ? "Stems.dawproject" : "VoxRack.dawproject");
            ProjectExchange writer, reader;
            auto saved = writer.write (source, file, render);
            expect (saved.wasOk(), saved.getErrorMessage());
            if (! saved.wasOk()) continue;
            if (snapshot.isNotEmpty()) expect (file.copyFileTo (File (snapshot).getSiblingFile (file.getFileName())));
            auto dest = root.getChildFile ("Imported" + juce::String (mode));
            auto loaded = reader.read (file, dest);
            expect (loaded.wasOk(), loaded.getErrorMessage());
            auto takes = StudioTake::scan (dest);
            if (takes.size() != 1) { expect (false, "Expected one new take"); continue; }
            auto& t = takes.front();
            expect (! t.invalidTimeline && t.folder == reader.output);
            expectEquals (t.rate, 44100.);
            expectEquals (t.mask, source.mask);
            expectEquals (t.titles[size_t (id)], u8 ("主唱"));
            const auto& lane = t.edit.timeline.lanes.at (id);
            expectEquals (int (lane.size()), render ? 1 : 2);
            if (! render && lane.size() == 2)
            {
                expectEquals (lane[0].at, c.at);
                expectEquals (lane[1].at, copy.at);
                expectEquals (lane[1].offset, copy.offset);
                expectEquals (lane[0].length, c.length);
            }
            if (! render && ! aaf)
            {
                expectEquals (lane.front().fadeOut, c.fadeOut);
                expectEquals (lane.front().label, c.label);
                expectEquals (t.edit.strips.at (id).pan, -20);
                expectWithinAbsoluteError (t.edit.gain[id], -6.f, .0001f);
                expectEquals (t.edit.mute, e.mute);
                expect (t.edit.music.points == e.music.points && t.edit.music.sections == e.music.sections);
                const auto midi = t.edit.strips.at (keys).midi;
                expect (midi && midi->notes == pattern->notes);
            }
            else expect (! t.edit.strips.at (keys).midi && ! t.edit.timeline.lanes.at (keys).empty());
            t.edit.solo = 1 << id;
            StudioReader player;
            juce::AudioBuffer<float> audio (2, 64);
            expect (player.open (t) && player.read (audio, c.at-1, 64));
            expectEquals (audio.getSample (0, 0), 0.f);
            expectWithinAbsoluteError (audio.getSample (0, 1), aaf ? .5f : .5f * juce::Decibels::decibelsToGain (render ? -3.f : -6.f), .00001f);
        }
        beginTest ("Cancellation and invalid data leave destination and library intact");
        ProjectExchange cancelled, corrupt, broken;
        auto missing = source;
        missing.edit.timeline.lanes[id].front().file = "clip_" + juce::Uuid().toString() + ".wav";
        auto old = root.getChildFile ("old.aaf");
        expect (old.replaceWithText ("old"));
        expect (broken.write (missing, old, false).failed() && old.loadFileAsString() == "old");
        cancelled.cancel = true;
        expect (cancelled.write (source, old, false).failed() && old.loadFileAsString() == "old");
        auto dest = root.getChildFile ("Bad");
        expect (corrupt.read (old, dest).failed() && StudioTake::scan (dest).empty());
        beginTest ("Import in the background, select the new take and export it through the panel");
        studio.setLookAndFeel (&look);
        studio.setRoot (root.getChildFile ("Library"));
        auto openPanel = [&]() -> ExchangePanel*
        {
            if (entry) entry->onClick();
            return dynamic_cast<ExchangePanel*> (studio.findChildWithID ("exchangePanel"));
        };
        auto wait = [&] (ExchangePanel& panel)
        {
            for (int i = 0; i < 1000 && panel.busy(); ++i)
            {
                juce::Thread::sleep (10);
                studio.tick();
            }
            expect (! panel.busy());
        };
        auto* panel = openPanel();
        if (panel == nullptr) { expect (false); return; }
        expect (studio.busy() && ! panel->findChildWithID ("exportAaf")->isEnabled());
        panel->start (root.getChildFile ("VoxRack.dawproject"), true);
        wait (*panel);
        expect (panel->imported().isDirectory());
        panel->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
        studio.tick();
        expect (! studio.busy() && studio.music().points == e.music.points);
        panel = openPanel();
        if (panel == nullptr) { expect (false); return; }
        expect (panel->findChildWithID ("exportAaf")->isEnabled());
        if (snapshot.isNotEmpty())
        {
            juce::FileOutputStream out { File (snapshot) };
            out.setPosition (0);
            out.truncate();
            expect (juce::PNGImageFormat().writeImageToStream (panel->createComponentSnapshot (panel->getLocalBounds()), out));
        }
        const auto again = root.getChildFile ("export.aaf");
        panel->start (again, false);
        wait (*panel);
        expect (again.getSize() > 0);
        panel->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
        studio.tick();
        expect (! studio.busy());
        studio.setLookAndFeel (nullptr);

        beginTest ("Preserve the active project tempo and realign MIDI in seconds");
        MusicMap project;
        expect (project.put ({ 1, 120, 4, 4 }));
        ProjectExchange aligned;
        auto projectRoot = root.getChildFile ("Project");
        expect (aligned.read (root.getChildFile ("VoxRack.dawproject"), projectRoot, &project).wasOk());
        auto imported = StudioTake::scan (projectRoot);
        if (imported.empty()) { expect (false); return; }
        expect (imported[0].edit.music == project);
        const auto alignedNotes = imported[0].edit.strips.at (keys).midi;
        if (alignedNotes && alignedNotes->notes.size() == 2)
            expectWithinAbsoluteError (MidiClockMap (project).seconds (alignedNotes->notes[1].start),
                                       MidiClockMap (e.music).seconds (pattern->notes[1].start), .001);
        else expect (false);
    }
};
static ExchangeTests exchangeTests;
}
