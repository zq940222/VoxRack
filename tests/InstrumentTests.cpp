#include "ui/PianoRoll.h"
#include "state/VoxProject.h"
#include "ui/InstrumentPanel.h"

namespace {
using namespace voxrack;
using Buffer = juce::AudioBuffer<float>;
using File = juce::File;

struct InstrumentTests final : juce::UnitTest
{
    InstrumentTests() : UnitTest ("Track instruments", "Studio") {}
    void runTest() override
    {
        auto folder = File::getSpecialLocation (File::tempDirectory).getChildFile (juce::Uuid().toString());
        juce::ScopeGuard clean ([folder] { folder.deleteRecursively(); });
        expect (folder.createDirectory().wasOk());
        beginTest ("Polyphonic presets preserve release, exact seeks and project settings");
        MidiPattern pattern { { { 0, 240, 60 }, { 120, 120, 67 } } };
        MidiVoices voices;
        Buffer audio (2, 48000), part (2, 512);
        MusicMap map;
        for (int kind = Instrument::piano; kind <= Instrument::lead; ++kind)
        {
            auto& sound = pattern.instrument;
            sound = Instrument::preset (Instrument::Kind (kind));
            sound.release = 320;
            expect (voices.prepare (pattern, map, 48000));
            audio.clear();
            voices.add (audio, 0);
            expectGreaterThan (audio.getMagnitude (0, 12000), .01f);
            expectGreaterThan (audio.getMagnitude (12000, 1000), .001f);
            expectEquals (audio.getMagnitude (27360, 1000), 0.f);
            expectEquals (pattern.endFrame (MidiClockMap (map), 48000), Frame (27360));
            part.clear();
            voices.add (part, 13457);
            expect (std::equal (part.getReadPointer (0), part.getReadPointer (0)+512, audio.getReadPointer (0, 13457)));
            Instrument decoded;
            expect (decoded.decode (juce::JSON::parse (juce::JSON::toString (sound.encode()))) && decoded == sound);
        }

        beginTest ("Drum steps use editable channel ten notes, swing and non-destructive page operations");
        pattern = {};
        pattern.instrument = Instrument::preset (Instrument::drums);
        pattern.notes.push_back ({ 120, 60, 68, 90, 2 });
        expect (DrumGrid::set (pattern, 0, 0, 1, 127));
        expect (DrumGrid::swing (pattern, 40));
        expectEquals (pattern.notes.back().start, 168);
        expect (DrumGrid::copyNext (pattern, 0));
        expectEquals (DrumGrid::velocity (pattern, 1, 0, 1), 127);
        DrumGrid::clear (pattern, 0);
        expectEquals (int (pattern.notes.size()), 2);
        expectEquals (pattern.notes.front().start, 120);
        expect (DrumGrid::fill (pattern, 0, 1));
        expect (voices.prepare (pattern, map, 48000));
        audio.clear();
        voices.add (audio, 0);
        expectGreaterThan (audio.getMagnitude (0, 6000), .05f);
        part.clear();
        voices.add (part, 24612);
        expect (std::equal (part.getReadPointer (0), part.getReadPointer (0)+512, audio.getReadPointer (0, 24612)));

        beginTest ("Stereo sampler resamples at source rate, tunes, trims, reverses and loops");
        auto sample = std::make_shared<SampleData>();
        sample->rate = 24000;
        sample->audio.setSize (2, 2400);
        for (int i = 0; i < 2400; ++i)
        {
            sample->audio.setSample (0, i, float (i)/2400.f);
            sample->audio.setSample (1, i, -.4f);
        }
        auto input = folder.getChildFile ("original.wav");
        expect (sample->write (input));
        pattern = { { { 0, 480, 72 } } };
        auto& s = pattern.instrument;
        expect (s.importSample (input));
        s.mode = Instrument::loop;
        s.trimStart = 250;
        s.trimEnd = 750;
        expect (voices.prepare (pattern, map, 48000));
        audio.clear();
        voices.add (audio, 0);
        expectGreaterThan (audio.getSample (0, 800), audio.getSample (0, 400));
        expectWithinAbsoluteError (audio.getSample (0, 400), audio.getSample (0, 1600), .0001f);
        expectLessThan (audio.getSample (1, 400), -.01f);
        s.mode = Instrument::gate;
        s.release = 3000;
        expect (voices.prepare (pattern, map, 48000));
        part.clear();
        voices.add (part, 0);
        expectWithinAbsoluteError (part.getSample (0, 400), audio.getSample (0, 400), .0001f,
                                   "Long release cannot attenuate a held sample before note-off");
        s.reverse = true;
        s.mode = Instrument::oneShot;
        expect (voices.prepare (pattern, map, 48000));
        audio.clear();
        voices.add (audio, 0);
        expectGreaterThan (audio.getSample (0, 400), audio.getSample (0, 800));
        expectEquals (audio.getMagnitude (1200, 20000), 0.f);
        auto malformed = s.encode();
        malformed.getDynamicObject()->setProperty ("file", "../outside.wav");
        Instrument rejected;
        expect (! rejected.decode (malformed));
        expect (! s.importSample (folder.getChildFile ("missing.wav")));
        expect (s.reverse && s.staged != nullptr);

        beginTest ("Edit drum pages, audition, undo, redo, apply a synth preset and import a sampler");
        StudioTransport transport;
        transport.prepare (48000);
        auto library = folder.getChildFile ("Library");
        VoxRackLookAndFeel look;
        PianoRoll roll (transport, {}, library, -1, 0);
        roll.setLookAndFeel (&look);
        roll.setSize (1012, 512);
        auto click = [this] (juce::Component& parent, const char* id)
        {
            auto* button = dynamic_cast<juce::Button*> (parent.findChildWithID (id));
            expect (button && button->isEnabled() && button->isVisible(), id);
            if (button && button->isEnabled()) button->onClick();
        };
        auto choose = [&] (Instrument::Kind kind)
        {
            click (roll, "openInstrument");
            auto* panel = dynamic_cast<InstrumentPanel*> (roll.findChildWithID ("instrumentPanel"));
            if (panel)
                if (auto* box = dynamic_cast<juce::ComboBox*> (panel->findChildWithID ("instrumentKind")))
                    box->setSelectedId (int (kind)+1, juce::sendNotificationSync);
            return panel;
        };
        auto snapshot = [&] (InstrumentPanel& panel, const char* name)
        {
            for (auto* child : panel.getChildren())
                if (child->isVisible())
                {
                    expect (panel.getLocalBounds().contains (child->getBounds()) && child->getHeight() >= 22, child->getComponentID());
                    for (auto* other : panel.getChildren())
                        if (other != child && other->isVisible() && other->getBounds().intersects (child->getBounds()))
                            expect (false, "Overlapping controls " + child->getComponentID() + " " + other->getComponentID());
                }
            const auto path = juce::SystemStats::getEnvironmentVariable ("VOXRACK_INSTRUMENT_SNAPSHOT", {});
            if (path.isEmpty()) return;
            juce::FileOutputStream stream { File (path).getSiblingFile (name) };
            stream.setPosition (0);
            stream.truncate();
            expect (juce::PNGImageFormat().writeImageToStream (panel.createComponentSnapshot (panel.getLocalBounds()), stream));
        };
        auto* editor = choose (Instrument::drums);
        if (! editor) { expect (false); return; }
        click (*editor, "fillDrums");
        auto* swing = dynamic_cast<juce::Slider*> (editor->findChildWithID ("param0"));
        auto* sounds = dynamic_cast<juce::ComboBox*> (editor->findChildWithID ("instrumentKind"));
        if (! swing || ! sounds) { expect (false); return; }
        swing->setValue (22, juce::sendNotificationSync);
        sounds->setSelectedId (int (Instrument::piano)+1, juce::sendNotificationSync);
        sounds->setSelectedId (int (Instrument::drums)+1, juce::sendNotificationSync);
        expectEquals (DrumGrid::velocity (editor->result(), 0, 4, 15), 68, "Switching sounds keeps swung steps editable");
        click (*editor, "playInstrument");
        expect (transport.playing());
        click (*editor, "copyDrums");
        expect (transport.playing() && DrumGrid::velocity (editor->result(), 1, 0, 0) > 0);
        editor->tick();
        snapshot (*editor, "v32-drums.png");
        click (*editor, "applyInstrument");
        roll.tick();
        expect (! transport.playing());
        auto current = [&] () -> const MidiPattern& { return *roll.result().edit.strips.at (roll.lane()).midi; };
        expect (current().instrument.kind == Instrument::drums && ! current().notes.empty());
        click (roll, "undoMidi");
        expect (current().notes.empty() && current().instrument.kind == Instrument::reference);
        click (roll, "redoMidi");
        expect (current().instrument.kind == Instrument::drums);
        click (roll, "newMidiTrack");
        editor = choose (Instrument::pad);
        if (! editor) { expect (false); return; }
        auto* attack = dynamic_cast<juce::Slider*> (editor->findChildWithID ("param0"));
        if (! attack) { expect (false); return; }
        attack->setValue (211, juce::sendNotificationSync);
        click (*editor, "playInstrument");
        expect (transport.playing());
        snapshot (*editor, "v32-synth.png");
        click (*editor, "applyInstrument");
        roll.tick();
        expect (current().instrument.attack == 211);
        auto mid = folder.getChildFile ("line.mid");
        expect (pattern.exportFile (mid, {}).wasOk());
        roll.importMidi (mid);
        expect (current().instrument.kind == Instrument::pad && current().notes.size() == 1);
        click (roll, "newMidiTrack");
        editor = choose (Instrument::sampler);
        if (! editor) { expect (false); return; }
        editor->importSample (input);
        snapshot (*editor, "v32-sampler.png");
        click (*editor, "cancelInstrument");
        roll.tick();
        expect (current().instrument.kind == Instrument::reference && ! library.exists());
        editor = choose (Instrument::sampler);
        if (! editor) { expect (false); return; }
        editor->importSample (input);
        click (*editor, "applyInstrument");
        roll.tick();
        roll.importMidi (mid);
        expect (current().instrument.staged != nullptr);
        const auto sampleName = current().instrument.file;
        const auto lane = roll.lane();
        click (roll, "saveMidi");
        expect (roll.accepted() && ! current().instrument.staged && roll.result().folder.getChildFile (sampleName).existsAsFile());
        roll.setLookAndFeel (nullptr);

        beginTest ("Portable production survives external file removal, freeze, thaw and offline mix");
        auto copy = folder.getChildFile ("Copy");
        expect (VoxProject::copyTake (roll.result().folder, copy).wasOk());
        expect (input.deleteFile() && library.deleteRecursively());
        auto list = StudioTake::scan (copy);
        if (list.empty()) { expect (false); return; }
        auto take = list.front();
        expect (! take.invalidTimeline && take.edit.strips.size() == 3);
        if (take.invalidTimeline || ! take.edit.strips.contains (lane)) return;
        expect (take.edit.strips.at (lane).midi->instrument == current().instrument);
        StudioReader reader;
        expect (reader.open (take) && reader.read (audio, 0, 48000));
        expectGreaterThan (audio.getMagnitude (0, 48000), .02f);
        StudioJob job;
        const auto asset = take.folder.getChildFile (sampleName);
        expect (job.render (take, asset, false, -14).failed());
        const auto mix = folder.getChildFile ("mix.wav");
        expect (job.render (take, mix, false, -14).wasOk());
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> decoded (wav.createReaderFor (mix.createInputStream().release(), true));
        expect (decoded && decoded->read (&part, 0, 512, 321, true, true));
        for (int ch = 0; ch < 2; ++ch)
        {
            part.addFrom (ch, 0, audio, ch, 321, 512, -1);
            expectLessThan (part.getMagnitude (ch, 0, 512), .000001f);
        }
        expect (job.freeze (take, lane).wasOk() && ! take.edit.strips.at (lane).frozen.isEmpty());
        auto changed = take.edit;
        auto track = std::make_shared<MidiPattern> (*changed.strips.at (lane).midi);
        track->instrument.root = 48;
        changed.strips.at (lane).midi = track;
        take.apply (changed);
        expect (take.edit.strips.at (lane).frozen.isEmpty());
        expect (asset.deleteFile());
        expect (! reader.open (take));
    }
};
static InstrumentTests instrumentTests;
}
