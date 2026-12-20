#include "audio/RecordingStudio.h"
#include "audio/StudioPlugins.h"
#include "audio/VoxRackEngine.h"
#include "state/SceneManager.h"
#include "state/VoxProject.h"
#include "ui/StudioComponent.h"

namespace {
using namespace voxrack;

class StudioTests final : public juce::UnitTest
{
public:
    StudioTests() : UnitTest ("Recording Studio", "Studio") {}

    void runTest() override
    {
        const auto root = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (juce::Uuid().toString());
        beginTest ("Create multi-stem and dry-only fixture recordings");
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
        beginTest ("17 sparse-compatible stem IDs survive editing, solo, gain, and export");
        const auto multi = root.getChildFile ("multitrack");
        Stem::Names titles;
        titles[15] = "Second singer";
        const int fullMask = (1 << Stem::count) - 1;
        expect (rec.startRecording (multi, RecordStemSelection::fromMask (fullMask), 13, titles));
        Stem::Inputs sources {};
        for (int i = Stem::backing; i < Stem::count; ++i) sources[static_cast<size_t> (i)] = &wet;
        wet.clear();
        wet.setSample (0, 20, .25f);
        wet.setSample (1, 20, .125f);
        rec.pushAudioBlock (dry, wet, mix, 13, sources, 47);
        rec.stopRecording();
        auto rows = StudioTake::scan (multi);
        expectEquals (static_cast<int> (rows.size()), 1);
        if (rows.empty()) { root.deleteRecursively(); return; }
        auto take = rows.front();
        expectEquals (take.mask, fullMask);
        expectEquals (take.titles[15], juce::String ("Second singer"));
        expectEquals (take.edit.audible (take.mask), 4);
        take.edit.solo = 1 << 15;
        take.edit.gain[15] = -6.0206f;
        expect (take.save());
        take = StudioTake::scan (multi).front();
        expect (reader.open (take) && reader.read (buf, 0, 128));
        expectWithinAbsoluteError (buf.getSample (0, 20), .125f, .00001f);
        expectWithinAbsoluteError (buf.getSample (1, 20), .0625f, .00001f);
        take.edit.solo = 8;
        expect (reader.open (take) && reader.read (buf, 0, 128));
        expectWithinAbsoluteError (buf.getSample (0, 80), .25f, .00001f);
        expect (job.render (take, take.source (Stem::backing), false, 0).failed());
        expect (job.render (take, take.source (15), false, 0).failed());
        expect (job.render (take, multi.getChildFile ("backing-only.wav"), false, 0).wasOk());
        reader = {};
        beginTest ("Batch export keeps identical ranges for all stems and never overwrites a folder");
        StudioJob batch;
        batch.rangeStart = 10;
        batch.rangeEnd = 2048;
        const auto stems = multi.getChildFile ("Stems");
        expect (batch.renderStems (take, stems).wasOk());
        expect (batch.renderStems (take, stems).failed());
        const auto files = stems.findChildFiles (juce::File::findFiles, false, "*.wav");
        expectEquals (files.size(), static_cast<int> (Stem::count));
        for (const auto& file : files)
        {
            std::unique_ptr<juce::AudioFormatReader> stem (formats.createReaderFor (file));
            expect (stem && stem->lengthInSamples == 2038 && stem->bitsPerSample == 24);
        }
        batch.cancel = true;
        const auto cancelled = multi.getChildFile ("Cancelled");
        expect (batch.renderStems (take, cancelled).failed() && ! cancelled.exists());

        beginTest ("Dynamic tracks, serial inserts and sample-accurate automation survive save, freeze and thaw");
        {
            const auto independent = root.getChildFile ("MixerCopy");
            expect (VoxProject::copyTake (take.folder, independent).wasOk());
            auto session = StudioTake::scan (independent).front();
            StudioJob work;
            auto edit = session.edit;
            const int id = edit.addTrack ("Doubles");
            expectEquals (id, int (StudioLane::firstTrack));
            expect (! edit.removeTrack (0));
            edit.solo = 1 << id;
            session.apply (edit);
            expect (session.mask & (1 << id));
            expect (work.splice (take, 15, 0, take.frames, session, id, 0, 0).wasOk());
            auto& strip = session.edit.strips.at (id);
            TrackInsert level, drive;
            level.value = -60;
            drive.kind = TrackInsert::drive;
            drive.value = 60;
            strip.inserts = { level, drive };
            strip.volume = { { 0, -120 }, { 40, 0 } };
            strip.balance = { { 0, -100 }, { 40, 0 } };
            expectWithinAbsoluteError (TrackStrip::at (strip.volume, 20), -60.f, .001f);
            expectWithinAbsoluteError (TrackStrip::at (strip.balance, 400), 0.f, .001f);
            const float expected = std::tanh (.25f) * juce::Decibels::decibelsToGain (-6.f);
            expect (reader.open (session) && reader.read (buf, 0, 128));
            expectWithinAbsoluteError (buf.getSample (0, 20), expected, .00001f);
            expectWithinAbsoluteError (buf.getSample (1, 20), std::tanh (.125f) * .5f * juce::Decibels::decibelsToGain (-6.f), .00001f);
            std::reverse (strip.inserts.begin(), strip.inserts.end());
            expect (reader.open (session) && reader.read (buf, 12, 32));
            expectGreaterThan (expected - buf.getSample (0, 8), .003f);
            std::reverse (strip.inserts.begin(), strip.inserts.end());
            strip.inserts[1].bypass = true;
            expect (reader.open (session) && reader.read (buf, 0, 128));
            expectWithinAbsoluteError (buf.getSample (0, 20), .25f * juce::Decibels::decibelsToGain (-12.f), .00001f);
            strip.inserts[1].bypass = false;
            work.cancel = true;
            expect (work.freeze (session, id).failed() && strip.frozen.isEmpty());
            work.cancel = false;
            expect (work.freeze (session, id).wasOk() && session.save());
            auto frozen = StudioTake::scan (independent).front();
            expect (! frozen.invalidTimeline && frozen.mask == session.mask);
            expect (frozen.edit.strips == session.edit.strips && frozen.titles[size_t (id)] == "Doubles");
            expect (reader.open (frozen) && reader.read (buf, 0, 128));
            expectWithinAbsoluteError (buf.getSample (0, 20), expected, .00001f);
            frozen.edit.gain[id] = -6;
            expect (reader.open (frozen) && reader.read (buf, 18, 32));
            expectWithinAbsoluteError (buf.getSample (0, 2), expected * juce::Decibels::decibelsToGain (-6.f), .00001f);
            const auto bounce = multi.getChildFile ("dynamic.wav");
            expect (work.render (frozen, bounce, false, 0).wasOk());
            std::unique_ptr<juce::AudioFormatReader> file (formats.createReaderFor (bounce));
            expect (file && file->read (&buf, 0, 128, 0, true, true));
            expectWithinAbsoluteError (buf.getSample (0, 20), expected * juce::Decibels::decibelsToGain (-6.f), .00001f);
            auto split = frozen.edit;
            expect (split.timeline.split (1 << id, frozen.original(), 1200));
            frozen.apply (split);
            expect (frozen.edit.strips.at (id).frozen.isEmpty());
            reader = {};
            expect (session.folder.getChildFile (strip.frozen).deleteFile());
            auto missing = StudioTake::scan (independent).front();
            expect (missing.edit.strips.at (id).frozen.isEmpty());
            expect (reader.open (missing) && reader.read (buf, 0, 128));
            expectWithinAbsoluteError (buf.getSample (0, 20), expected, .00001f);
            auto malformed = missing.edit.encodeStrips();
            malformed[0].getDynamicObject()->setProperty ("pan", 101);
            expect (! missing.edit.decodeStrips (malformed));
            expect (missing.edit.removeTrack (id));
            missing.apply (missing.edit);
            expect (missing.mask == take.mask && ! missing.edit.timeline.lanes.contains (id));
            for (int i = StudioLane::firstTrack; i < StudioLane::count; ++i) expectEquals (missing.edit.addTrack ({}), i);
            expectEquals (missing.edit.addTrack ({}), -1);
            reader = {};
        }

        beginTest ("Isolated VST3 delay is compensated and frozen playback works without the plugin");
        {
            PluginManager catalog;
            juce::OwnedArray<juce::PluginDescription> found;
            for (auto* format : catalog.getFormatManager().getFormats())
                if (format->getName() == "VST3")
                    catalog.getKnownPlugins().scanAndAddFile (juce::String::fromUTF8 (VR_TEST_EFFECT), false, found, *format);
            expect (! found.isEmpty());
            if (! found.isEmpty())
            {
                auto session = take;
                session.edit.solo = 1 << 15;
                session.edit.gain[15] = 0;
                auto& fx = session.edit.strips[15];
                fx.inserts.push_back ({ TrackInsert::external, 0, false, found[0]->createIdentifierString(), found[0]->name, {} });
                expect (! reader.open (session));
                session.plugins = std::make_shared<StudioPlugins> (StudioPlugins { catalog.getKnownPlugins().getTypes() });
                expect (reader.open (session) && reader.read (buf, 0, 128));
                expectWithinAbsoluteError (buf.getSample (0, 20), .125f, .00001f);
                reader = {};
                StudioJob work;
                expect (work.freeze (session, 15).wasOk());
                session.plugins.reset();
                expect (reader.open (session) && reader.read (buf, 0, 128));
                expectWithinAbsoluteError (buf.getSample (0, 20), .125f, .00001f);
                fx.thaw();
                expect (! reader.open (session));
                reader = {};
            }
        }

        beginTest ("Studio pages through all recorded tracks and restores the last track solo");
        {
            PluginManager manager;
            StudioComponent studio (e, manager, multi);
            studio.setSize (1024, 540);
            studio.refresh (take.folder);
            auto* next = dynamic_cast<juce::TextButton*> (studio.findChildWithID ("nextTracks"));
            auto* last = dynamic_cast<juce::TextButton*> (studio.findChildWithID ("solo-16"));
            expect (next && last && next->isVisible() && ! last->isVisible());
            for (int i = 0; next && next->isEnabled() && i < Stem::count; ++i) next->onClick();
            expect (last && last->isVisible() && last->isEnabled());
            if (last) last->onClick();
            const auto after = StudioTake::scan (multi);
            expect (! after.empty() && after[0].edit.solo == ((1 << 15) | (1 << 16)));
            if (last) last->onClick();
            beginTest ("Studio mixer creates an editable track with inserts, automation and reversible freeze");
            auto* mixer = dynamic_cast<juce::TextButton*> (studio.findChildWithID ("trackMixer"));
            expect (mixer && mixer->isEnabled(), "Track mixer must be reachable on a populated take");
            if (mixer)
            {
                mixer->onClick();
                auto* panel = studio.findChildWithID ("trackPanel");
                expect (panel && studio.busy());
                if (panel)
                {
                    for (auto id : { "addTrack", "duplicateTrack", "deleteTrack", "addInsert", "addPoint", "freezeTrack", "applyMixer" })
                        expect (panel->findChildWithID (id) != nullptr, id);
                    const auto click = [&] (const char* name)
                    {
                        auto* button = dynamic_cast<juce::TextButton*> (panel->findChildWithID (name));
                        expect (button && button->isEnabled(), name);
                        if (button && button->isEnabled()) button->onClick();
                    };
                    const auto waitForRender = [&]
                    {
                        for (int i = 0; i < 500 && ! panel->findChildWithID ("applyMixer")->isEnabled(); ++i)
                        { juce::Thread::sleep (5); studio.tick(); }
                        expect (panel->findChildWithID ("applyMixer")->isEnabled());
                    };
                    const auto clipsBefore = take.folder.getNumberOfChildFiles (juce::File::findFiles, "clip_*.wav");
                    auto* drop = dynamic_cast<juce::FileDragAndDropTarget*> (panel);
                    expect (drop != nullptr, "Drop audio files onto mixer");
                    if (drop)
                    {
                        expect (drop->isInterestedInFileDrag ({ flac.getFullPathName() }));
                        drop->filesDropped ({ flac.getFullPathName() }, 32, 64);
                        waitForRender();
                        expect (panel->findChildWithID ("deleteTrack")->isEnabled());
                        expectEquals (take.folder.getNumberOfChildFiles (juce::File::findFiles, "clip_*.wav"), clipsBefore + 1);
                        click ("deleteTrack");
                    }
                    click ("addTrack");
                    expect (panel->findChildWithID ("deleteTrack")->isEnabled());
                    click ("deleteTrack");
                    click ("duplicateTrack");
                    waitForRender();
                    auto* title = dynamic_cast<juce::TextEditor*> (panel->findChildWithID ("trackName"));
                    expect (title && ! title->isReadOnly());
                    if (title) { title->setText (juce::String::fromUTF8 ("副歌叠唱"), false); title->onReturnKey(); }
                    auto* type = dynamic_cast<juce::ComboBox*> (panel->findChildWithID ("insertType"));
                    auto* param = dynamic_cast<juce::Slider*> (panel->findChildWithID ("insertValue"));
                    auto* pan = dynamic_cast<juce::Slider*> (panel->findChildWithID ("trackPan"));
                    if (pan) pan->setValue (24, juce::sendNotificationSync);
                    if (type && param)
                    {
                        for (const int choice : { 1, 3, 2 })
                        {
                            type->setSelectedId (choice, juce::dontSendNotification);
                            click ("addInsert");
                            if (choice == 1) param->setValue (-3., juce::sendNotificationSync);
                        }
                    }
                    click ("bypassInsert");
                    studio.setSize (1136, 646);
                    const auto drag = [&] (int x1, int y1, int x2, int y2)
                    {
                        const auto event = [&] (int x, int y)
                        {
                            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                                { float (x), float (y) }, juce::ModifierKeys::leftButtonModifier,
                                1.f, 0.f, 0.f, 0.f, 0.f, panel, panel, juce::Time::getCurrentTime(),
                                { float (x1), float (y1) }, juce::Time::getCurrentTime(), 1, true);
                        };
                        panel->mouseDown (event (x1, y1));
                        panel->mouseDrag (event (x2, y2));
                        panel->mouseUp (event (x2, y2));
                    };
                    drag (410, 530, 440, 520);
                    drag (590, 475, 590, 475);
                    drag (725, 495, 725, 495);
                    drag (860, 460, 860, 460);
                    drag (1080, 535, 1080, 535);
                    drag (960, 480, 960, 480);
                    expect (panel->findChildWithID ("deletePoint")->isEnabled());
                    const auto path = juce::SystemStats::getEnvironmentVariable ("VOXRACK_MIXER_SNAPSHOT", {});
                    if (path.isNotEmpty())
                    {
                        juce::FileOutputStream stream { juce::File (path) };
                        stream.setPosition (0);
                        stream.truncate();
                        expect (juce::PNGImageFormat().writeImageToStream (panel->createComponentSnapshot (panel->getLocalBounds()), stream));
                    }
                    studio.setSize (1012, 512);
                    for (auto* child : panel->getChildren())
                    {
                        if (! child->isVisible()) continue;
                        expect (panel->getLocalBounds().contains (child->getBounds()) && child->getHeight() >= 22);
                        for (auto* other : panel->getChildren())
                            if (child != other && other->isVisible() && child->getBounds().intersects (other->getBounds()))
                                expect (false, "Overlapping mixer controls");
                    }
                    click ("previewMixer");
                    expect (e.studio().playing());
                    click ("previewMixer");
                    expect (! e.studio().playing());
                    click ("freezeTrack");
                    waitForRender();
                    expect (! panel->findChildWithID ("addInsert")->isEnabled());
                    click ("freezeTrack");
                    expect (panel->findChildWithID ("addInsert")->isEnabled());
                    click ("discardMixer");
                    studio.tick();
                    expect (! studio.busy());
                    expectEquals (take.folder.getNumberOfChildFiles (juce::File::findFiles, "clip_*.wav"), clipsBefore);
                    mixer->onClick();
                    panel = studio.findChildWithID ("trackPanel");
                    click ("duplicateTrack");
                    waitForRender();
                    click ("addInsert");
                    studio.setSize (1136, 646);
                    drag (410, 530, 440, 520);
                    drag (590, 475, 590, 475);
                    drag (440, 520, 590, 475);
                    auto* curve = dynamic_cast<juce::ComboBox*> (panel->findChildWithID ("curveType"));
                    if (curve) curve->setSelectedId (2, juce::sendNotificationSync);
                    drag (560, 510, 650, 490);
                    click ("freezeTrack");
                    waitForRender();
                    click ("applyMixer");
                    studio.tick();
                    const auto active = StudioTake::scan (multi).front();
                    const auto entry = active.edit.strips.find (StudioLane::firstTrack);
                    expect (entry != active.edit.strips.end() && entry->second.inserts.size() == 1
                        && entry->second.volume.size() == 2 && entry->second.balance.size() == 1 && entry->second.frozen.isNotEmpty(), "Moving a point across another must not erase its neighbour");
                    expect (studio.keyPressed (juce::KeyPress ('Z', juce::ModifierKeys::commandModifier, 0)));
                    expectEquals (StudioTake::scan (multi).front().mask, fullMask);
                }
            }
            studio.setRoot (root.getChildFile ("empty"));
            expect (last && ! last->isVisible());
        }
        beginTest ("Move a whole project with setlist, lyrics, automation, desk, pads and take edits");
        VoxProject doc;
        doc.session.snapshot = SceneManager::capture (e);
        doc.session.snapshot.vocal.tune.enabled = true;
        doc.session.deviceXml = "LOCAL-HARDWARE";
        doc.session.stems = RecordStemSelection::fromMask (15);
        doc.session.trackPath = wav.getFullPathName();
        doc.session.pads[0].path = wav.getFullPathName();
        doc.session.position = .12;
        Song song;
        song.path = doc.session.trackPath;
        auto stem = root.getChildFile ("stem.wav");
        expect (wav.copyFileTo (stem));
        song.parts = { { song.path }, { stem.getFullPathName(), -8.f, .5f, false, true } };
        song.crossfade = 2.5;
        doc.setlist.macros.routes[2][0] = { true, -8, 1 };
        song.options.semitones = -3;
        song.markers.push_back ({ .1, "Verse" });
        song.automation.enabled = true;
        song.automation.put ({ .12, LiveAction::vocal, -7, false, {} });
        song.scene = doc.session.snapshot.id;
        doc.scenes.push_back (doc.session.snapshot);
        doc.setlist.songs.push_back (song);
        doc.setlist.current = 0;
        expect (wav.withFileExtension ("lrc").replaceWithText ("[00:00.10]Hello"));
        auto plan = e.console().plan();
        const auto index = plan.add (MixPlan::music);
        plan.channels[index].armed = true;
        plan.returnEnabled = true;
        e.console().setPlan (plan);
        expect (e.console().player (index).loadFile (wav));
        doc.console = e.console().snapshot();
        const auto package = root.getChildFile ("First.voxproject");
        auto saved = doc.save (package);
        expect (saved.wasOk(), saved.getErrorMessage());
        expect (VoxProject::copyTake (take.folder, VoxProject::recordings (package)).wasOk());
        doc.session.position = .18;
        expect (doc.save (package).wasOk());
        expect (doc.save (package).wasOk()); // Repeated save retains the previous distinct revision.
        doc.session.position = .21;
        expect (doc.save (package, true).wasOk());
        const auto moved = root.getChildFile ("Moved.voxproject");
        expect (package.moveFileTo (moved));
        const auto manifest = moved.getChildFile ("project.json");
        expect (! manifest.loadFileAsString().contains (root.getFullPathName()));
        expect (! manifest.loadFileAsString().contains ("LOCAL-HARDWARE"));
        VoxProject loaded;
        expect (loaded.load (moved.getChildFile ("previous.json")).wasOk());
        expectWithinAbsoluteError (loaded.session.position, .12, .0001);
        expect (loaded.load (moved.getChildFile ("autosave.json")).wasOk());
        expectWithinAbsoluteError (loaded.session.position, .21, .0001);
        auto opened = loaded.load (manifest);
        expect (opened.wasOk(), opened.getErrorMessage());
        expectWithinAbsoluteError (loaded.session.position, .18, .0001);
        expect (loaded.session.snapshot.vocal.tune.enabled && ! loaded.session.snapshot.mixer.softwareMonitorEnabled);
        expectEquals (loaded.session.stems.mask(), 15);
        expect (loaded.scenes.size() == 1 && loaded.setlist.active());
        if (auto* active = loaded.setlist.active())
        {
            expect (juce::File (active->path).isAChildOf (moved));
            expect (juce::File (active->lyricPath).loadFileAsString().contains ("Hello"));
            expect (active->markers.size() == 1 && active->options.semitones == -3 && active->automation.points.size() == 1);
            expect (active->path == loaded.session.pads[0].path);
            expectWithinAbsoluteError (active->crossfade, 2.5, .001);
            expect (active->parts.size() == 2 && active->parts[0].path == active->path && active->parts[1].solo
                    && juce::File (active->parts[1].path).isAChildOf (moved)
                    && juce::File (active->parts[1].path).hasIdenticalContentTo (stem));
            expect (loaded.setlist.macros.routes[2][0].enabled);
        }
        juce::String error;
        expect (e.console().restore (loaded.console, nullptr, error), error);
        expect (e.console().plan().channels[index].armed && ! e.console().plan().returnEnabled);
        expect (e.console().player (index).getTrackPath() == loaded.session.trackPath);
        auto imported = StudioTake::scan (VoxProject::recordings (moved));
        expect (imported.size() == 1 && imported.front().edit.solo == (1 << 15));
        beginTest ("Failed save and unsafe or missing media leave previous document recoverable");
        const auto good = manifest.loadFileAsString();
        loaded.session.trackPath = root.getChildFile ("missing.wav").getFullPathName();
        expect (loaded.save (moved).failed());
        expect (manifest.loadFileAsString() == good);
        auto invalid = juce::JSON::parse (manifest);
        invalid["session"].getDynamicObject()->setProperty ("trackPath", "Media/../outside.wav");
        const auto malformed = moved.getChildFile ("invalid.json");
        expect (malformed.replaceWithText (juce::JSON::toString (invalid)));
        expect (loaded.load (malformed).failed());
        const auto lyrics = moved.findChildFiles (juce::File::findFiles, true, "*.lrc");
        if (! lyrics.isEmpty())
        {
            expect (lyrics[0].deleteFile());
            juce::File missing;
            expect (loaded.load (manifest, &missing).failed() && missing == lyrics[0]);
        }
        e.console().player (index).unload();
        root.deleteRecursively();
    }
};
static StudioTests studioTests;
}

namespace {
class TimelineTests final : public juce::UnitTest
{
public:
    TimelineTests() : UnitTest ("Studio timeline", "Studio") {}

    void runTest() override
    {
        using File = juce::File;
        const auto root = File::getSpecialLocation (File::tempDirectory).getChildFile (juce::Uuid().toString());
        const auto library = root.getChildFile ("Takes");
        MultiStemRecorder recorder;
        auto record = [&] (int rate, float level)
        {
            recorder.prepare (rate, 512);
            juce::AudioBuffer<float> vocal (2, rate), backing (2, rate);
            for (int i = 0; i < rate; ++i)
                for (int ch = 0; ch < 2; ++ch)
                {
                    vocal.setSample (ch, i, ch ? -level : level);
                    backing.setSample (ch, i, .05f);
                }
            expect (recorder.startRecording (library, RecordStemSelection::fromMask (9), 0));
            Stem::Inputs inputs {};
            inputs[Stem::backing] = &backing;
            recorder.pushAudioBlock (vocal, vocal, vocal, 0, inputs);
            recorder.stopRecording();
            return recorder.getLastRecordingDirectory();
        };
        beginTest ("Independent lanes, linked cuts, gaps, ripple, move and clip envelopes");
        const auto original = record (48000, .25f);
        const auto alternate = record (44100, .75f);
        auto scan = [&] { return StudioTake::scan (library, alternate).at (0); };
        auto base = scan();
        auto other = StudioTake::scan (library, original).at (0);
        auto edit = base.edit;
        edit.solo = 1;
        expect (edit.timeline.split (9, base.frames, 12000));
        expect (! edit.timeline.split (9, base.frames, 12000));
        expect (edit.timeline.lanes.at (3).size() == 2);
        expect (edit.timeline.erase (1, base.frames, 12000, 24000, false));
        base.apply (edit);
        StudioReader reader;
        juce::AudioBuffer<float> audio (2, 48000);
        expect (reader.open (base) && reader.read (audio, 0, 48000));
        expectWithinAbsoluteError (audio.getSample (0, 11999), .25f, .00001f);
        expectWithinAbsoluteError (audio.getMagnitude (12000, 12000), 0.f, .00001f);
        expectWithinAbsoluteError (audio.getSample (1, 24000), -.25f, .00001f);
        base.edit.solo = 8;
        expect (reader.open (base) && reader.read (audio, 12000, 12000));
        expectWithinAbsoluteError (audio.getSample (0, 347), .05f, .00001f);
        expect (edit.timeline.erase (9, base.frames, 12000, 24000, true));
        for (int lane : { 0, 3 })
        {
            const auto& piece = edit.timeline.lanes.at (lane).back();
            expect (piece.at == 12000 && piece.offset == 24000 && piece.end() == 36000);
        }
        auto clip = edit.timeline.lanes.at (0).back().slice (15000, 33000);
        expect (clip.offset == 27000 && clip.length == 18000);
        clip.at = 39000;
        clip.db = -6.0206f;
        clip.fadeIn = clip.fadeOut = 100;
        expect (edit.timeline.put (0, base.frames, clip, 1));
        base.apply (edit);
        expect (base.frames == 57000);
        base.edit.end = base.frames;
        expect (reader.open (base) && reader.read (audio, 39000, 18000));
        expectWithinAbsoluteError (audio.getSample (0, 0), 0.f, .00001f);
        expectWithinAbsoluteError (audio.getSample (0, 100), .125f, .00001f);
        expectWithinAbsoluteError (audio.getSample (0, 17999), 0.f, .00001f);

        expect (base.edit.timeline.split (1, base.original(), 39050));
        expect (base.edit.timeline.split (1, base.original(), 56950));
        expect (reader.open (base) && reader.read (audio, 39000, 18000));
        for (int j : { 49, 50, 51, 17949, 17950, 17951 })
            expectWithinAbsoluteError (audio.getSample (0, j), .125f * clip.envelope (39000 + j), .00001f);

        beginTest ("Comp another sample rate, crossfade boundaries, preserve backing and render exact selected frames");
        juce::MemoryBlock before, after;
        expect (original.getChildFile (Stem::fileName (0)).loadFileAsData (before));
        base = scan();
        base.edit.solo = 1;
        StudioJob comp;
        auto result = comp.splice (other, 0, 11025, 33075, base, 0, 12000, 240);
        expect (result.wasOk(), result.getErrorMessage());
        expect (base.edit.timeline.lanes.size() == 1 && base.edit.timeline.lanes.at (0).size() == 3);
        auto check = [&] (const StudioTake& take)
        {
            expect (reader.open (take) && reader.read (audio, 0, 48000));
            for (int p : { 0, 11999, 12000, 35999, 36000, 47999 })
                expectWithinAbsoluteError (audio.getSample (0, p), .25f, .00001f);
            expectWithinAbsoluteError (audio.getSample (0, 12120), .50f, .005f);
            expectWithinAbsoluteError (audio.getSample (0, 24000), .75f, .001f);
            expectWithinAbsoluteError (audio.getSample (1, 24000), -.75f, .001f);
        };
        check (base);
        expect (base.save());
        base = scan();
        check (base);
        expect (original.getChildFile (Stem::fileName (0)).loadFileAsData (after) && after == before);
        const auto asset = base.folder.getChildFile (base.edit.timeline.lanes.at (0)[1].file);
        expect (asset.existsAsFile());
        StudioJob output;
        expect (output.render (base, asset, false, 0).failed());
        output.rangeStart = 10000;
        output.rangeEnd = 38000;
        const auto mix = root.getChildFile ("output.wav");
        expect (output.render (base, mix, false, 0).wasOk());
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> file (fm.createReaderFor (mix));
        expect (file && file->lengthInSamples == 28000 && file->read (&audio, 0, 28000, 0, true, true));
        expectWithinAbsoluteError (audio.getSample (0, 14000), .75f, .00001f);
        expectWithinAbsoluteError (audio.getSample (0, 27500), .25f, .00001f);
        file.reset();
        const auto folder = root.getChildFile ("Batch");
        expect (output.renderStems (base, folder).wasOk());
        const auto stems = folder.findChildFiles (File::findFiles, false, "*.wav");
        expectEquals (stems.size(), 2);
        for (const auto& stem : stems)
        {
            file.reset (fm.createReaderFor (stem));
            expect (file && file->lengthInSamples == 28000 && file->read (&audio, 0, 28000, 0, true, true));
            expectWithinAbsoluteError (audio.getSample (0, 14000), stem.getFileName().startsWith ("01") ? .75f : .05f, .00001f);
        }
        file.reset();
        beginTest ("Append and transport survive independent project import, cancellation and missing assets");
        expect (comp.splice (other, 0, 0, 44100, base, 0, base.frames, 0).wasOk());
        expect (base.frames == 96000 && base.edit.end == base.frames && base.save());
        StudioTransport transport;
        transport.prepare (48000);
        expect (transport.play (base, 47800, 49000, 47800, false));
        float trim[1024];
        std::fill_n (trim, 1024, 1.f);
        juce::AudioBuffer<float> headphones (2, 1024);
        transport.monitor (headphones, trim, 1);
        expectWithinAbsoluteError (headphones.getSample (0, 100), .25f, .001f);
        expectWithinAbsoluteError (headphones.getSample (0, 500), .75f, .001f);
        transport.stop();
        const auto moved = root.getChildFile ("Imported");
        expect (VoxProject::copyTake (original, moved).wasOk());
        auto imported = StudioTake::scan (moved).at (0);
        expect (imported.frames == 96000 && imported.original() == 48000);
        comp.cancel = true;
        const auto count = original.getNumberOfChildFiles (File::findFiles);
        expect (comp.splice (other, 0, 0, 44100, base, 0, 0, 0).failed());
        expect (original.getNumberOfChildFiles (File::findFiles) == count);
        reader = {};
        expect (asset.deleteFile());
        expect (! reader.open (base));
        check (imported);
        reader = {};
        auto malformed = imported.edit.timeline.encode();
        malformed[0]["clips"][0].getDynamicObject()->setProperty ("file", "../external.wav");
        StudioTimeline decoded;
        expect (! decoded.decode (malformed, 9, 48000));
        malformed = imported.edit.timeline.encode();
        malformed[0]["clips"][1].getDynamicObject()->setProperty ("at", 1);
        expect (! decoded.decode (malformed, 9, 48000));
        beginTest ("Studio gestures select, split linked tracks, drag, trim, undo, redo, copy across takes and paste");
        {
            VoxRackEngine engine;
            PluginManager plugins;
            base.apply ({});
            expect (base.save());
            StudioComponent studio (engine, plugins, library);
            studio.setSize (1120, 640);
            studio.refresh (alternate);
            const auto click = [&] (const char* id)
            {
                auto* b = dynamic_cast<juce::TextButton*> (studio.findChildWithID (id));
                expect (b && b->isEnabled() && b->isVisible());
                if (! b) return;
                if (b->getClickingTogglesState()) b->setToggleState (! b->getToggleState(), juce::dontSendNotification);
                b->onClick();
            };
            auto gesture = [&] (int x1, int x2, int y)
            {
                const auto event = [&] (int x)
                {
                    return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                        { static_cast<float> (x), static_cast<float> (y) }, juce::ModifierKeys::leftButtonModifier,
                        1.f, 0.f, 0.f, 0.f, 0.f, &studio, &studio, juce::Time::getCurrentTime(),
                        { static_cast<float> (x1), static_cast<float> (y) }, juce::Time::getCurrentTime(), 1, x1 != x2);
                };
                studio.mouseDown (event (x1));
                if (x1 != x2) studio.mouseDrag (event (x2));
                studio.mouseUp (event (x2));
            };
            const auto command = [] (int code, int extra = 0)
            {
                return juce::KeyPress (code, juce::ModifierKeys::commandModifier | extra, 0);
            };
            const auto current = [&] { return StudioTake::scan (library, original).at (0); };
            gesture (750, 750, 260);
            click ("linkedCuts");
            click ("splitClip");
            auto split = current();
            expect (split.edit.timeline.lanes.size() == 2 && split.edit.timeline.lanes.at (0).size() == 2);
            expect (studio.keyPressed (command ('Z')));
            expect (current().edit.timeline.lanes.empty());
            expect (studio.keyPressed (command ('Z', juce::ModifierKeys::shiftModifier)));
            expect (current().edit.timeline.lanes.size() == 2);
            gesture (748, 708, 200);
            const auto trimmed = current();
            expect (trimmed.edit.timeline.lanes.at (0).front().length < split.edit.timeline.lanes.at (0).front().length);
            expect (trimmed.edit.timeline.lanes.at (3) == split.edit.timeline.lanes.at (3));
            gesture (900, 950, 200);
            expect (current().frames > 44100);
            expect (studio.keyPressed (command ('Z')));
            gesture (500, 650, 270);
            click ("copyClip");
            studio.refresh (original);
            gesture (500, 500, 270);
            click ("pasteClip");
            for (int i = 0; studio.busy() && i < 500; ++i)
            {
                juce::Thread::sleep (5);
                studio.tick();
            }
            expect (! studio.busy());
            const auto pasted = scan();
            expect (pasted.edit.timeline.lanes.size() == 1);
            const auto image = studio.createComponentSnapshot (studio.getLocalBounds());
            expect (image.isValid());
            expect (studio.keyPressed (command ('Z')));
            expect (scan().edit.timeline.lanes.empty());
            gesture (540, 650, 265);
            expect (studio.keyPressed (juce::KeyPress (juce::KeyPress::deleteKey, 0, 0)));
            expect (scan().edit.timeline.lanes.size() == 2);
            expect (studio.keyPressed (command ('Z')));
            expect (scan().edit.timeline.lanes.empty());
            studio.refresh (alternate);
            expect (current().edit.timeline.lanes.size() == 2);
        }
        root.deleteRecursively();
    }
};
static TimelineTests timelineTests;
}
