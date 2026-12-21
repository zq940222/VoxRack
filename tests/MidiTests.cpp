#include "ui/PianoRoll.h"
#include "ui/StudioComponent.h"
#include "state/VoxProject.h"

namespace {
using namespace voxrack;
using File = juce::File;
using Buffer = juce::AudioBuffer<float>;

struct MidiTests final : juce::UnitTest
{
    MidiTests() : UnitTest ("Piano roll and sequencer", "Studio") {}
    void runTest() override
    {
        auto root = File::getSpecialLocation (File::tempDirectory).getChildFile (juce::Uuid().toString());
        juce::ScopeGuard remove ([root] { root.deleteRecursively(); });
        auto folder = root.getChildFile ("Song");
        beginTest ("A MIDI-only take reopens and sounds only between note-on and note-off");
        expect (folder.createDirectory().wasOk());
        expect (folder.getChildFile ("studio.json").replaceWithText (
            R"({"schema":1,"midiBaseFrames":96000,"strips":[{"id":19,"name":"Keys","pan":0,"inserts":[],"volume":[],"balance":[],"midi":[[480,480,69,100,1]]}]})"));
        auto list = StudioTake::scan (root);
        expectEquals (int (list.size()), 1);
        if (list.empty()) return;
        auto take = list.front();
        auto invalid = take.edit.encodeStrips();
        invalid[0].getDynamicObject()->setProperty ("instrument", juce::JSON::parse (R"({"kind":99,"file":"../external.wav"})"));
        StudioEdit rejected;
        expect (! rejected.decodeStrips (invalid), "Invalid instrument data must not silently revert to reference tone");
        StudioReader reader;
        expect (reader.open (take));
        Buffer b (2, 96000);
        expect (reader.read (b, 0, 96000));
        expectEquals (b.getMagnitude (0, 24000), 0.f);
        expectGreaterThan (b.getMagnitude (24000, 24000), .01f);
        expectEquals (b.getMagnitude (48000, 48000), 0.f);
        beginTest ("Sample accurate seek, wrap, freeze, tempo invalidation and offline MIDI mix");
        Buffer slice (2, 1024);
        expect (reader.read (slice, 29273, 1024));
        expect (std::equal (slice.getReadPointer (0), slice.getReadPointer (0)+1024, b.getReadPointer (0, 29273)));
        StudioTransport transport;
        transport.prepare (48000);
        expect (transport.play (take, 30000, 30256, 30000, true));
        float trim[1024];
        std::fill_n (trim, 1024, 1.f);
        transport.monitor (slice, trim, 1.f);
        expectGreaterThan (slice.getMagnitude (0, 256), .01f);
        expect (std::equal (slice.getReadPointer (0), slice.getReadPointer (0)+256, slice.getReadPointer (0, 256)));
        expectEquals (transport.position(), Frame (30000));
        transport.stop();
        StudioJob job;
        const auto wav = root.getChildFile ("render.wav");
        expect (job.render (take, wav, false, -14).wasOk());
        juce::WavAudioFormat format;
        std::unique_ptr<juce::AudioFormatReader> decoded (format.createReaderFor (wav.createInputStream().release(), true));
        expect (decoded && decoded->lengthInSamples == 96000 && decoded->read (&slice, 0, 1024, 29273, true, true));
        slice.addFrom (0, 0, b, 0, 29273, 1024, -1);
        expectLessThan (slice.getMagnitude (0, 0, 1024), .000001f);
        expect (job.freeze (take, 19).wasOk());
        expect (take.edit.strips.at (19).frozen.isNotEmpty() && reader.open (take) && reader.read (slice, 29273, 1024));
        slice.addFrom (0, 0, b, 0, 29273, 1024, -1);
        expectLessThan (slice.getMagnitude (0, 0, 1024), .000001f);
        auto edit = take.edit;
        edit.music.put ({ 1, 60, 3, 4, .25 });
        edit.music.put ({ 2, 120, 6, 8 });
        take.apply (edit);
        expect (take.edit.strips.at (19).frozen.isEmpty());
        MidiClockMap clock (edit.music);
        expectEquals (clock.frame (1440, 48000), Frame (156000));
        expectEquals (clock.frame (1920, 48000), Frame (180000));
        expectWithinAbsoluteError (clock.ticks (3.75), 1920., .001);
        expect (take.frames == 108000 && take.edit.end == take.frames);
        expect (reader.open (take) && reader.read (b, 0, 96000));
        expectEquals (b.getMagnitude (0, 60000), 0.f);
        expectGreaterThan (b.getMagnitude (60000, 36000), .01f);
        beginTest ("MIDI files preserve channels, velocity, chord overlap, tempo and meter");
        MidiPattern song;
        song.notes = { { 0, 480, 60, 92, 1 }, { 0, 480, 64, 76, 2 }, { 480, 480, 60, 85, 1 },
                       { 960, 960, 60, 95, 1 }, { 960, 720, 60, 62, 16 } };
        const auto mid = root.getChildFile ("Song.mid");
        expect (song.exportFile (mid, edit.music).wasOk());
        juce::MidiFile smf;
        auto stream = mid.createInputStream();
        expect (stream && smf.readFrom (*stream) && smf.getTimeFormat() == 480);
        juce::MidiMessageSequence meters, tempos;
        smf.findAllTimeSigEvents (meters);
        smf.findAllTempoEvents (tempos);
        expect (meters.getNumEvents() == 2 && tempos.getNumEvents() == 2);
        if (tempos.getNumEvents() == 2)
            expectWithinAbsoluteError (tempos.getEventTime (1), 1440., .01);
        MidiPattern loaded;
        expect (loaded.importFile (mid).wasOk());
        expect (std::is_permutation (song.notes.begin(), song.notes.end(), loaded.notes.begin(), loaded.notes.end()));
        const auto before = loaded;
        expect (loaded.importFile (wav).failed() && loaded == before);
        expect (! loaded.decode (juce::JSON::parse ("[[0,20,200,50,1]]")) && loaded == before);
        song.notes.push_back ({ 24, 400, 60, 120, 1 });
        expect (! song.valid() && song.exportFile (mid, edit.music).failed());
        expect (loaded.importFile (mid).wasOk() && loaded == before);
        expect (VoxProject::copyTake (folder, root.getChildFile ("copy")).wasOk());
        expectEquals (int (StudioTake::scan (root.getChildFile ("copy")).size()), 1);
        beginTest ("MIDI and voice share a tempo map, master and aligned delivery stems");
        const auto demo = root.getChildFile ("MIDI.voxproject");
        expect (VoxProject::createPractice (demo).wasOk());
        auto demoTakes = StudioTake::scan (VoxProject::recordings (demo));
        if (demoTakes.empty()) { expect (false); return; }
        auto mixed = demoTakes.front();
        auto mixedEdit = mixed.edit;
        const int newTrack = mixedEdit.addTrack ("Keys");
        mixedEdit.strips.at (newTrack).midi = std::make_shared<MidiPattern> (before);
        mixed.apply (mixedEdit);
        expect (mixed.save());
        const auto package = root.getChildFile ("Delivery");
        MasterReport report;
        auto delivery = job.deliver (mixed, package, report, false, true);
        expect (delivery.wasOk(), delivery.getErrorMessage());
        expectEquals (int (juce::JSON::parse (package.getChildFile ("Delivery.json"))["tracks"].size()), 3);
        expect (package.getChildFile ("Stems/20.wav").getSize() > 0);
        expect (package.getChildFile ("Stems/01.wav").getSize() == package.getChildFile ("Stems/20.wav").getSize());
        beginTest ("A trim ending at the recording boundary survives MIDI extending past it");
        mixedEdit.strips.at (newTrack).midi = std::make_shared<MidiPattern> (MidiPattern { { { 8000,480,64,110,1 } } });
        mixed.apply (mixedEdit);
        expect (mixed.frames > mixed.original() && mixed.edit.end == mixed.frames);
        mixed.edit.end = mixed.original();
        expect (mixed.save());
        expectEquals (StudioTake::scan (VoxProject::recordings (demo)).front().edit.end, mixed.original());
        testPanel (root.getChildFile ("blank"));
    }

    void testPanel (const File& library)
    {
        beginTest ("Draw, resize, transpose, velocity, quantize, multi-track sequence, save and reopen");
        VoxRackEngine engine;
        engine.prepareForTesting (48000, 256);
        PluginManager plugins;
        VoxRackLookAndFeel look;
        StudioComponent studio (engine, plugins, library);
        studio.setLookAndFeel (&look);
        studio.setSize (1012, 512);
        studio.setVisible (true);
        studio.refresh();
        auto click = [&] (juce::Component& parent, const char* id)
        {
            auto* button = dynamic_cast<juce::Button*> (parent.findChildWithID (id));
            expect (button && button->isVisible() && button->isEnabled(), id);
            if (button && button->isEnabled())
            {
                if (button->getClickingTogglesState()) button->setToggleState (! button->getToggleState(), juce::dontSendNotification);
                button->onClick();
            }
        };
        auto open = [&]
        {
            click (studio, "openPianoRoll");
            return dynamic_cast<PianoRoll*> (studio.findChildWithID ("pianoRoll"));
        };
        auto* panel = open();
        if (! panel) { expect (false); return; }
        expect (panel->findChildWithID ("openInstrument") != nullptr, "Instrument editor in piano roll");
        bool overlap = false;
        for (auto* child : panel->getChildren())
        {
            expect (panel->getLocalBounds().contains (child->getBounds()) && child->getHeight() >= 22, child->getComponentID());
            for (auto* other : panel->getChildren())
                if (other != child && child->getBounds().intersects (other->getBounds())) overlap = true;
        }
        expect (! overlap, "control overlap");
        auto drag = [&] (int x, int y, int endX, int endY)
        {
            auto event = [&] (int a, int b)
            {
                return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                    { float (a), float (b) }, juce::ModifierKeys::leftButtonModifier, 1.f, 0.f, 0.f, 0.f, 0.f,
                    panel, panel, juce::Time::getCurrentTime(), { float (x), float (y) }, juce::Time::getCurrentTime(), 1, true);
            };
            panel->mouseDown (event (x,y));
            if (x != endX || y != endY) panel->mouseDrag (event (endX,endY));
            panel->mouseUp (event (endX,endY));
        };
        auto notes = [&] () -> const auto& { return panel->result().edit.strips.at (panel->lane()).midi->notes; };
        drag (79, 278, 193, 278);
        if (notes().empty()) { expect (false); return; }
        expectEquals (notes().front().length, 480);
        drag (189, 278, 250, 278);
        expectEquals (notes().front().length, 720);
        const int pitch = notes().front().pitch;
        drag (100, 278, 158, 248);
        expectEquals (notes().front().pitch, pitch + 2);
        expectEquals (notes().front().start, 240);
        drag (136, 454, 136, 470);
        expect (notes().front().velocity < 60);
        click (*panel, "duplicateMidi");
        expectEquals (int (notes().size()), 2);
        click (*panel, "undoMidi");
        expectEquals (int (notes().size()), 1);
        click (*panel, "redoMidi");
        expectEquals (int (notes().size()), 2);
        click (*panel, "deleteMidi");
        click (*panel, "snapMidi");
        drag (100, 230, 100, 230);
        expect (notes().back().start % 120 != 0);
        click (*panel, "quantizeMidi");
        expectEquals (notes().back().start, 120);
        click (*panel, "snapMidi");
        click (*panel, "stepMidi");
        click (*panel, "rewindMidi");
        panel->inputNote (juce::MidiMessage::noteOn (8, 48, juce::uint8 (74)), 0);
        expect (notes().back() == MidiNote { 0,120,48,74,8 });
        click (*panel, "newMidiTrack");
        expect (panel->lane() == 20 && notes().empty());
        auto* tracks = dynamic_cast<juce::ComboBox*> (panel->findChildWithID ("midiTrack"));
        if (! tracks) { expect (false); return; }
        tracks->setSelectedId (20, juce::sendNotificationSync);
        expect (panel->lane() == 19 && ! notes().empty(), "Switch back to first MIDI track");
        tracks->setSelectedId (21, juce::sendNotificationSync);
        expect (panel->lane() == 20 && notes().empty());
        MidiPattern melody;
        constexpr int pitches[] = { 60,64,67,72,71,67,64,62,57,60,64,69,67,64,62,60 };
        for (int i = 0; i < 16; ++i) melody.notes.push_back ({ i * 240, i%4 == 3 ? 234 : 180, pitches[i], 70 + i*13%55, 1 });
        auto file = library.getSiblingFile ("melody.mid");
        expect (melody.exportFile (file, {}).wasOk());
        panel->importMidi (file);
        expect (notes() == melody.notes);
        drag (79, 138, 539, 138);
        expect (dynamic_cast<juce::Button*> (panel->findChildWithID ("loopMidi"))->getToggleState());
        click (*panel, "playMidi");
        expect (engine.studio().playing());
        click (*panel, "playMidi");
        expect (! engine.studio().playing());
        const auto path = juce::SystemStats::getEnvironmentVariable ("VOXRACK_MIDI_SNAPSHOT", {});
        if (path.isNotEmpty())
        {
            studio.setSize (1160, 620);
            juce::FileOutputStream stream { File (path) };
            stream.setPosition (0);
            stream.truncate();
            expect (juce::PNGImageFormat().writeImageToStream (studio.createComponentSnapshot (studio.getLocalBounds()), stream));
        }
        beginTest ("Frame-stamped MIDI overdub captures channels, held keys and undo without touching the source");
        // Drive the same transport and input path without requiring a physical controller on CI.
        auto* record = dynamic_cast<juce::Button*> (panel->findChildWithID ("recordMidi"));
        if (! record) { expect (false); return; }
        record->onClick();
        expect (engine.studio().playing());
        panel->inputNote (juce::MidiMessage::noteOn (9, 42, juce::uint8 (86)), 4000);
        panel->inputNote (juce::MidiMessage::noteOn (9, 46, juce::uint8 (90)), 8000);
        panel->inputNote (juce::MidiMessage::noteOff (9, 42), 28000);
        float trim[512];
        std::fill_n (trim, 512, 1.f);
        Buffer block (2, 512);
        for (int i = 0; i < 60; ++i) engine.studio().monitor (block, trim, 1.f);
        click (*panel, "playMidi");
        expectEquals (int (notes().size()), 18);
        if (notes().size() == 18)
        {
            expect (notes()[16] == MidiNote { 80,480,42,86,9 });
            expect (notes()[17].pitch == 46 && notes()[17].length > 100);
        }
        click (*panel, "undoMidi");
        expect (notes() == melody.notes);
        click (*panel, "saveMidi");
        studio.tick();
        expect (! studio.busy());
        auto list = StudioTake::scan (library);
        if (list.empty()) { expect (false); return; }
        expectEquals (list.front().mask, (1<<19) | (1<<20));
        expect (*list.front().edit.strips.at (20).midi == melody);
        panel = open();
        if (! panel) { expect (false); return; }
        expect (notes() == melody.notes);
        panel->keyPressed (juce::KeyPress ('A', juce::ModifierKeys::commandModifier, 0));
        click (*panel, "deleteMidi");
        expect (notes().empty());
        click (*panel, "cancelMidi");
        studio.tick();
        expect (*StudioTake::scan (library).front().edit.strips.at (20).midi == melody);
        panel = open();
        if (! panel) { expect (false); return; }
        click (*panel, "newMidiTrack");
        click (*panel, "saveMidi");
        studio.tick();
        expect (studio.keyPressed (juce::KeyPress ('Z', juce::ModifierKeys::commandModifier, 0)));
        expectEquals (StudioTake::scan (library).front().mask, (1<<19) | (1<<20));
        studio.setLookAndFeel (nullptr);
    }
};
static MidiTests midiTests;
}
