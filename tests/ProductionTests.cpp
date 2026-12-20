#include "ui/WorkspacePanel.h"
#include "audio/ProductionWorkflow.h"
#include "ui/ProductionPanel.h"
#include "ui/StudioComponent.h"
#include "state/VoxProject.h"
#include "dsp/LiveAnalysis.h"
#include <cmath>

namespace {
using namespace voxrack;
using File = juce::File;
using Buffer = juce::AudioBuffer<float>;
using Str = juce::String;

struct ProductionTests final : juce::UnitTest
{
    ProductionTests() : UnitTest ("Vocal production", "Studio") {}

    static bool write (const File& file, int track, int rate = 48000)
    {
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        juce::WavAudioFormat format;
        auto writer = format.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (rate)
                                             .withNumChannels (2).withBitsPerSample (24));
        if (! writer) return false;
        Buffer data (2, 2*rate);
        for (int i = 0; i < 2*rate; ++i)
        {
            const double t = double (i) / rate;
            const double lead = (t < .5 ? .001 : .08) * std::sin (juce::MathConstants<double>::twoPi * 880 * t);
            for (int ch = 0; ch < 2; ++ch)
            {
                const double bed = .32 * std::sin (juce::MathConstants<double>::twoPi * (220 + ch*110) * t);
                double x = track == 0 ? lead*.6 : track == 1 ? lead : track == 2 ? lead + bed : bed;
                if (i == rate && track == 3) x = .95;
                data.setSample (ch, i, track < 0 ? 0 : float (x));
            }
        }
        return writer->writeFromAudioSampleBuffer (data, 0, data.getNumSamples());
    }

    void runTest() override
    {
        const auto root = File::getSpecialLocation (File::tempDirectory).getChildFile (juce::Uuid().toString());
        const auto library = root.getChildFile ("Recordings");
        const auto folder = library.getChildFile ("session");
        const juce::ScopeGuard cleanup { [&] { root.deleteRecursively(); } };
        beginTest ("Adaptive clusters separate a quiet intro from active phrases and exclude duplicate taps");
        expect (folder.createDirectory().wasOk());
        for (int i = 0; i < 4; ++i) expect (write (folder.getChildFile (Stem::fileName (i)), i));
        auto rows = StudioTake::scan (library);
        if (rows.size() != 1) { expect (false); return; }
        auto t = rows.front();
        const auto original = t.files[1].getLastModificationTime();
        StudioJob job;
        MixAnalysis mix;
        expectEquals (t.edit.audible (t.mask), 4);
        expect (job.suggestMix (t, mix, true, 0).wasOk());
        expectEquals (t.edit.audible (t.mask), 10);
        expectEquals (mix.measured, 15);
        expectWithinAbsoluteError (mix.tracks[1].activeDb, -24.95f, .1f);
        expect (mix.tracks[1].presence > mix.tracks[3].presence);
        expectGreaterThan (t.edit.gain[1] - t.edit.gain[3], 13.f);
        auto focused = t;
        expect (job.suggestMix (focused, mix, true, 3).wasOk());
        expectGreaterThan (focused.edit.gain[1] - focused.edit.gain[3], t.edit.gain[1] - t.edit.gain[3] + 2.f);
        auto solo = t;
        solo.edit.solo = 1;
        expect (job.suggestMix (solo, mix, false, 0).wasOk());
        expectEquals (solo.edit.audible (solo.mask), 1);
        auto corrected = t;
        expect (corrected.edit.timeline.split (1, t.frames, 12000));
        expect (job.suggestMix (corrected, mix, true, 0).wasOk());
        expectEquals (corrected.edit.audible (corrected.mask), 9);

        beginTest ("Optional AI refinement excludes paths and rejects partial, duplicated or excessive edits");
        t.name = Str::fromUTF8 ("工作室测试录音");
        auto prompt = ProductionPanel::prompt (t, mix);
        expect (! prompt.contains (root.getFullPathName()) && ! prompt.contains (t.name) && prompt.contains ("id=2"));
        auto patch = t;
        patch.edit.gain[1] = 0;
        expect (ProductionPanel::refine (patch, R"(Suggested {"tracks":[{"id":2,"gainDb":1.5}]})"));
        expect (! ProductionPanel::refine (patch, R"({"tracks":[{"id":2,"gainDb":3},{"id":3,"gainDb":1}]})"));
        expect (! ProductionPanel::refine (patch, R"({"tracks":[{"id":2,"gainDb":3},{"id":2,"gainDb":4}]})"));
        expect (! ProductionPanel::refine (patch, R"({"tracks":[{"id":2,"gainDb":10}]})"));
        expect (! ProductionPanel::refine (patch, R"({"tracks":[{"id":2,"gainDb":"0"}]})"));
        expectWithinAbsoluteError (patch.edit.gain[1], 1.5f, .001f);

        beginTest ("Master settings persist with take, portable copy, and safe legacy defaults");
        t.edit.master = { -16, -1.5f, 2, 110, 65, "VoxRack", "Soundcheck" };
        expect (t.save());
        const auto copy = root.getChildFile ("Portable.voxproject/Recordings");
        expect (VoxProject::copyTake (folder, copy).wasOk());
        auto saved = StudioTake::scan (copy);
        if (saved.empty()) { expect (false); return; }
        expectEquals (saved.front().edit.master.artist, Str ("VoxRack"));
        expectWithinAbsoluteError (saved.front().edit.master.width, 110.f, .01f);
        expectWithinAbsoluteError (saved.front().edit.master.target, -16.f, .01f);
        expectEquals (saved.front().edit.audible (saved.front().mask), 10);
        auto bad = t.edit.master.encode();
        bad.getDynamicObject()->setProperty ("width", 999);
        expectWithinAbsoluteError (MasterSettings::decode (bad).width, 100.f, .01f);
        expectWithinAbsoluteError (MasterSettings::decode ({}).ceiling, -1.f, .01f);

        beginTest ("Master WAV reopens at exact selection, measured LUFS and true peak match report");
        job.rangeStart = 12345;
        job.rangeEnd = 81543;
        const int n = int (job.rangeEnd - job.rangeStart);
        MasterReport report;
        const auto target = root.getChildFile ("test.wav");
        auto result = job.master (t, target, report);
        expect (result.wasOk(), result.getErrorMessage());
        if (result.failed()) return;
        expect (! job.master (t, target, report).wasOk());
        expectGreaterThan (report.compressionDb, .1f);
        expectWithinAbsoluteError (report.outputLufs, -16.f, .4f);
        expect (report.outputPeak <= -1.5f);
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        auto read = [&] (const File& file, Buffer& buffer, unsigned bits)
        {
            std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (file));
            if (! r || r->numChannels != 2 || r->lengthInSamples != n || r->bitsPerSample != bits ||
                ! juce::approximatelyEqual (r->sampleRate, 48000.) || (bits == 32 && ! r->usesFloatingPointData)) return false;
            return r->read (&buffer, 0, n, 0, true, true);
        };
        Buffer decoded (2,n), flac (2,n), wav (2,n);
        expect (read (target, decoded, 24));
        LiveAnalysis meter;
        meter.prepare (48000);
        meter.measure (decoded);
        Buffer pad (2,24);
        pad.clear();
        meter.measure (pad);
        expectWithinAbsoluteError (meter.integrated(), report.outputLufs, .01f);
        expectWithinAbsoluteError (meter.truePeak(), report.outputPeak, .01f);
        auto hot = t;
        hot.edit.master = { -9, -3, 4, 130, 0, {}, {} };
        expect (job.master (hot, root.getChildFile ("hot.wav"), report).wasOk());
        expect (report.outputPeak <= -3 && report.limitingDb > 1);

        beginTest ("Atomic delivery from verified master, aligned floating stems reconstruct the mix");
        const auto package = root.getChildFile ("Delivery");
        const bool mp3 = StudioJob::encoder() != File();
        result = job.deliver (t, package, report, mp3, true);
        expect (result.wasOk(), result.getErrorMessage());
        if (result.failed()) return;
        expect (package.getChildFile ("Listen.mp3").existsAsFile() == mp3);

        expect (read (package.getChildFile ("Master.wav"), wav, 24));
        expect (read (package.getChildFile ("Master.flac"), flac, 24));
        Buffer sum (2,n), wet (2,n), backing (2,n);
        expect (read (package.getChildFile ("Mix.wav"), sum, 32));
        expect (read (package.getChildFile ("Stems/02.wav"), wet, 32));
        expect (read (package.getChildFile ("Stems/04.wav"), backing, 32));
        expect (! package.getChildFile ("Stems/03.wav").exists());
        for (int c = 0; c < 2; ++c)
        {
            flac.addFrom (c, 0, wav, c, 0, n, -1);
            wav.addFrom (c, 0, decoded, c, 0, n, -1);
            sum.addFrom (c, 0, wet, c, 0, n, -1);
            sum.addFrom (c, 0, backing, c, 0, n, -1);
        }
        expectEquals (flac.getMagnitude (0,n), 0.f);
        expectLessThan (wav.getMagnitude (0,n), .000001f);
        expectLessThan (sum.getMagnitude (0,n), .000001f);
        const auto manifest = package.getChildFile ("Delivery.json");
        const auto json = juce::JSON::parse (manifest);
        expect (json["tracks"].size() == 2 && int (json["frames"]) == n && json["title"].toString() == "Soundcheck");
        expectWithinAbsoluteError (float (json["masterLUFS"]), report.outputLufs, .001f);
        expect (! manifest.loadFileAsString().contains (root.getFullPathName()));
        expect (job.rangeStart == 12345 && job.rangeEnd == 81543);
        expect (job.deliver (t, package, report, false, false).failed());
        expect (t.files[1].getLastModificationTime() == original);

        beginTest ("Lossless masters preserve every bit above half scale");
        const auto loud = root.getChildFile ("Loud");
        expect (job.deliver (hot, loud, report, false, false).wasOk());
        expect (read (loud.getChildFile ("Master.wav"), wav, 24));
        expect (read (loud.getChildFile ("Master.flac"), flac, 24));
        expectGreaterThan (wav.getMagnitude (0,n), .5f);
        for (int c = 0; c < 2; ++c) flac.addFrom (c, 0, wav, c, 0, n, -1);
        expectEquals (flac.getMagnitude (0,n), 0.f);

        beginTest ("Cancelled, silent, and missing sources leave no staged or partial delivery");
        const auto fail = root.getChildFile ("Failed");
        job.cancel = true;
        expect (job.deliver (t, fail, report, false, false).failed());
        expect (job.suggestMix (t, mix, true, 0).failed());
        job.cancel = false;
        auto empty = t;
        empty.edit.solo = 1;
        empty.files[0] = folder.getChildFile ("missing.wav");
        expect (job.deliver (empty, fail, report, false, false).failed());
        expect (write (empty.files[0], -1));
        expect (job.deliver (empty, fail, report, false, false).failed());
        expect (job.suggestMix (empty, mix, false, 0).failed());
        expect (! fail.exists() && root.findChildFiles (File::findDirectories, false, ".voxrack-*").isEmpty());
        testPanel (library, folder);
        beginTest ("Fragmented reads preserve boundaries and reject invalid in-memory regions");
        auto fragmented = rows.front();
        fragmented.edit.solo = 1;
        StudioReader baseline, reader;
        expect (baseline.open (fragmented));
        auto& clips = fragmented.edit.timeline.lanes[0];
        for (int i = 0; i < 1000; ++i)
        {
            StudioClip clip;
            clip.at = clip.offset = i * 96;
            clip.length = 96;
            clips.push_back (clip);
        }
        expect (reader.open (fragmented));
        Buffer contiguous (2, 4096), sliced (2, 4096);
        for (int pos : { 91904, 0, 960, 24575 })
        {
            expect (baseline.read (contiguous, pos, 4096) && reader.read (sliced, pos, 4096));
            for (int ch = 0; ch < 2; ++ch)
            {
                contiguous.addFrom (ch, 0, sliced, ch, 0, 4096, -1.f);
                expectLessThan (contiguous.getMagnitude (ch, 0, 4096), .0000001f);
            }
        }
        clips.back().at--;
        expect (! reader.open (fragmented), "Reject overlapping clips before indexed lookup");
        expect (! reader.read (sliced, 0, 128), "Do not play after a failed open");
        beginTest ("Non-finite float recordings never enter the monitor queue");
        auto damaged = rows.front();
        damaged.edit.solo = 1;
        damaged.files[0] = folder.getChildFile ("invalid.wav");
        {
            std::unique_ptr<juce::OutputStream> out = damaged.files[0].createOutputStream();
            juce::WavAudioFormat format;
            auto writer = format.createWriterFor (out, juce::AudioFormatWriterOptions().withSampleRate (damaged.rate)
                                                   .withNumChannels (2).withBitsPerSample (32));
            sliced.clear();
            sliced.setSample (1, 54, std::numeric_limits<float>::quiet_NaN());
            expect (writer && writer->writeFromAudioSampleBuffer (sliced, 0, 4096));
        }
        StudioTransport transport;
        transport.prepare (48000);
        expect (! transport.play (damaged, 0, 4096, 0, false), "Reject NaN before playback");
        transport.stop();
        testSmart (root);
        testWorkflow (root);

        beginTest ("Low-rate delivery retains native WAV and produces MPEG-1 320k preview when encoder is available");
        const auto low = root.getChildFile ("low-rate/voice");
        expect (low.createDirectory().wasOk());
        expect (write (low.getChildFile (Stem::fileName (0)), 0, 24000));
        const auto takes = StudioTake::scan (low.getParentDirectory());
        if (takes.empty()) { expect (false); return; }
        StudioJob run;
        const auto lowPack = root.getChildFile ("native");
        const auto lowResult = run.deliver (takes.front(), lowPack, report, mp3, false);
        expect (lowResult.wasOk(), lowResult.getErrorMessage());
        expect (! lowPack.getChildFile ("Stems").exists());
        std::unique_ptr<juce::AudioFormatReader> native (formats.createReaderFor (lowPack.getChildFile ("Master.wav")));
        expect (native && native->lengthInSamples == 48000 && juce::approximatelyEqual (native->sampleRate, 24000.));
        if (mp3)
        {
            const auto file = lowPack.getChildFile ("Listen.mp3");
            std::unique_ptr<juce::AudioFormatReader> listen (formats.createReaderFor (file));
            expect (listen && juce::approximatelyEqual (listen->sampleRate, 48000.));
            expect (file.getSize() >= 79500 && file.getSize() < 85000);
        }
    }

    void testWorkflow (const File& root)
    {
        beginTest ("Practice take to tempo, chords, vocal, harmony, adaptive mix and verified master");
        const auto demo = root.getChildFile ("Workflow.voxproject");
        expect (VoxProject::createPractice (demo).wasOk());
        const auto library = VoxProject::recordings (demo);
        auto takes = StudioTake::scan (library);
        if (takes.empty()) { expect (false); return; }
        const auto& source = takes.front();
        const auto clips = [&] { return source.folder.findChildFiles (File::findFiles, false, "clip_*.wav").size(); };
        StudioJob job;
        ProductionPlan plan;
        plan.harmony = true;
        File preview;
        {
            ProductionDraft draft;
            const auto result = draft.build (job, source, plan);
            expect (result.wasOk(), result.getErrorMessage());
            const auto& edit = draft.take.edit;
            expect (edit.music.enabled, "Tempo");
            expect (! edit.music.chords.events.empty(), "Chords");
            expect (edit.vocalEdits.size() == 1, draft.voiceSummary);
            expect ((draft.take.mask & StudioLane::harmonies) != 0, "Harmony");
            expect (edit.strips.contains (0) && edit.strips.at (0).smart.learned);
            expect (draft.report.outputPeak <= -.99f && draft.report.outputLufs > -24);
            expect (clips() >= 2 && source.edit.vocalEdits.empty());
            preview = draft.preview;
            expect (preview.existsAsFile());
            ProductionDraft again;
            expect (again.build (job, draft.take, plan).wasOk());
            expect (again.take.edit.vocalEdits == edit.vocalEdits && again.take.edit.music == edit.music);
            expect (again.take.edit.timeline == edit.timeline);
        }
        expect (clips() == 0 && ! preview.exists());
        job.cancel = true;
        ProductionDraft cancelled;
        expect (cancelled.build (job, source, plan).failed() && clips() == 0);
        job.cancel = false;
        auto broken = source;
        broken.files[Stem::backing] = source.folder.getChildFile ("lost.wav");
        ProductionDraft failed;
        expect (failed.build (job, broken, plan).failed() && clips() == 0);
        auto mixed = source;
        mixed.mask = 15;
        mixed.edit.solo = 4;
        expectEquals (ProductionDraft::sources (mixed, false), 4);
        expectEquals (ProductionDraft::sources (mixed, true), 9);

        beginTest ("Workspace round trip, cancellation, preview invalidation, delivery and one-step undo");
        VoxRackEngine engine;
        engine.prepareForTesting (48000, 256);
        PluginManager plugins;
        VoxRackLookAndFeel look;
        StudioComponent studio (engine, plugins, library);
        studio.setLookAndFeel (&look);
        studio.setSize (1012, 512);
        studio.setVisible (true);
        studio.refresh (source.folder);
        auto click = [&] (juce::Component& parent, const char* id)
        {
            auto* b = dynamic_cast<juce::Button*> (parent.findChildWithID (id));
            expect (b && b->isEnabled() && b->isVisible(), id);
            if (b && b->isEnabled()) b->onClick();
        };
        const auto workspace = [&] { return dynamic_cast<WorkspacePanel*> (studio.findChildWithID ("workspace")); };
        click (studio, "productionWorkspace");
        if (! workspace()) { expect (false); return; }
        for (auto* item : workspace()->getChildren())
        {
            expect (workspace()->getLocalBounds().contains (item->getBounds()) && item->getHeight() >= 22, item->getComponentID());
            for (auto* other : workspace()->getChildren())
                if (item != other && item->getBounds().intersects (other->getBounds()))
                    expect (false, "Overlapping workspace controls");
        }
        click (*workspace(), "openProduction");
        studio.tick();
        auto* production = studio.findChildWithID ("production");
        if (! production) { expect (false); return; }
        click (*production, "cancelProduction");
        studio.tick();
        studio.tick();
        auto* panel = workspace();
        if (! panel) { expect (false); return; }
        const auto wait = [&]
        {
            for (int i = 0; panel->running() && i < 5000; ++i)
            {
                juce::Thread::sleep (2);
                studio.tick();
            }
            expect (! panel->running());
        };
        click (*panel, "generateDraft");
        expect (panel->running() && ! panel->findChildWithID ("leaveWorkspace")->isEnabled());
        click (*panel, "stopWorkflow");
        wait();
        expect (! panel->result() && ! clips());
        click (*panel, "generateDraft");
        wait();
        if (! panel->result()) { expect (false); return; }
        const auto oldPreview = panel->result()->preview;
        click (*panel, "listenOriginal");
        expect (engine.studio().playing());
        click (*panel, "listenDraft");
        expect (engine.studio().playing());
        auto* target = dynamic_cast<juce::ComboBox*> (panel->findChildWithID ("workflowTarget"));
        if (! target) { expect (false); return; }
        target->setSelectedId (2, juce::sendNotificationSync);
        expect (! engine.studio().playing() && ! panel->result() && ! oldPreview.exists() && ! clips());
        auto* harmony = dynamic_cast<juce::ToggleButton*> (panel->findChildWithID ("workflowHarmony"));
        if (! harmony) { expect (false); return; }
        harmony->setToggleState (true, juce::sendNotificationSync);
        click (*panel, "generateDraft");
        wait();
        if (! panel->result()) { expect (false); return; }
        studio.setSize (1120, 640);
        const auto path = juce::SystemStats::getEnvironmentVariable ("VOXRACK_WORKSPACE_SNAPSHOT", {});
        if (path.isNotEmpty())
        {
            juce::FileOutputStream stream { File (path) };
            stream.setPosition (0);
            stream.truncate();
            expect (juce::PNGImageFormat().writeImageToStream (studio.createComponentSnapshot (studio.getLocalBounds()), stream));
        }
        const auto packages = root.getChildFile ("WorkspaceOutput");
        expect (packages.createDirectory().wasOk());
        panel->deliverTo (packages);
        wait();
        auto folders = packages.findChildFiles (File::findDirectories, false);
        if (folders.size() != 1) { expect (false); return; }
        const auto package = folders[0];
        expect (package.getChildFile ("Master.wav").hasIdenticalContentTo (panel->result()->preview));
        expect (package.getChildFile ("Master.flac").existsAsFile() && package.getChildFile ("Mix.wav").existsAsFile());
        expect (package.getChildFile ("Stems").getNumberOfChildFiles (File::findFiles, "*.wav") == 3);
        expect (juce::JSON::parse (package.getChildFile ("Delivery.json"))["tracks"].size() == 3);
        expect (StudioTake::scan (library).front().edit.vocalEdits.empty());
        preview = panel->result()->preview;
        const auto files = source.folder.findChildFiles (File::findFiles, false, "clip_*.wav");
        if (files.isEmpty()) { expect (false); return; }
        const auto moved = root.getChildFile ("relocated.wav");
        expect (files[0].moveFileTo (moved));
        click (*panel, "applyDraft");
        studio.tick();
        expect (studio.busy() && StudioTake::scan (library).front().edit.vocalEdits.empty(),
                "A missing staged clip must not replace the saved take");
        expect (moved.moveFileTo (files[0]));
        if (! workspace()) return;
        click (*panel, "applyDraft");
        studio.tick();
        expect (! studio.busy() && ! preview.exists() && clips() == 2);
        const auto applied = StudioTake::scan (library).front();
        expect (applied.edit.vocalEdits.size() == 1 && applied.edit.music.enabled && ! applied.edit.music.chords.events.empty());
        expect (applied.edit.strips.contains (0) && applied.edit.strips.at (0).smart.learned);
        expectWithinAbsoluteError (applied.edit.master.target, -16.f, .01f);
        expect (studio.keyPressed (juce::KeyPress ('Z', juce::ModifierKeys::commandModifier, 0)));
        const auto undone = StudioTake::scan (library).front();
        expect (undone.edit.timeline == source.edit.timeline && undone.edit.music == source.edit.music
                && undone.edit.strips.empty() && undone.edit.vocalEdits.empty());
        expect (studio.keyPressed (juce::KeyPress ('Z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0)));
        StudioReader reader;
        const auto redone = StudioTake::scan (library).front();
        expect (redone.edit.timeline == applied.edit.timeline && reader.open (redone));
        studio.setRoot (root.getChildFile ("EmptyLibrary"));
        click (studio, "productionWorkspace");
        if (! workspace()) { expect (false); return; }
        expect (workspace()->findChildWithID ("openLayers")->isEnabled()
                && workspace()->findChildWithID ("openSeparation")->isEnabled()
                && ! workspace()->findChildWithID ("generateDraft")->isEnabled());
        click (*workspace(), "leaveWorkspace");
        studio.tick();
        expect (! studio.busy());
        studio.setLookAndFeel (nullptr);
    }

    void testSmart (const File& root)
    {
        beginTest ("Learn tone, noise and dynamics from the selected track without rewriting audio");
        const auto directory = root.getChildFile ("Smart/song");
        expect (directory.createDirectory().wasOk());
        auto generate = [&] (const File& path, int sr, bool reference)
        {
            Buffer samples (2, sr*3);
            for (int i = 0; i < sr*3; ++i)
            {
                const double t = double (i) / sr;
                auto sine = [t] (int hz) { return std::sin (juce::MathConstants<double>::twoPi * t * hz); };
                const double scale = t < .5 ? 0. : t < 1.5 ? .23 : 1.;
                const double value = scale * ((reference ? .045 : .26) * sine (80) + .08 * sine (900)
                                           + (reference ? .18 : .035) * sine (6800)) + .002 * sine (4300);
                samples.setSample (0, i, float (value));
                samples.setSample (1, i, float (value * .8));
            }
            std::unique_ptr<juce::OutputStream> out = path.createOutputStream();
            juce::WavAudioFormat format;
            auto writer = format.createWriterFor (out, juce::AudioFormatWriterOptions().withSampleRate (sr)
                                                 .withNumChannels (2).withBitsPerSample (24));
            return writer && writer->writeFromAudioSampleBuffer (samples, 0, samples.getNumSamples());
        };
        const auto file = directory.getChildFile (Stem::fileName (0));
        const auto ref = root.getChildFile ("reference-private.wav");
        expect (generate (file, 48000, false) && generate (ref, 44100, true));
        auto song = StudioTake::scan (directory.getParentDirectory()).at (0);
        const auto original = file.getLastModificationTime();
        StudioJob job;
        constexpr int size = 144000;
        auto render = [&] (const StudioTake& t, bool withMix = true)
        {
            Buffer b (2, size);
            StudioReader reader;
            expect (reader.open (t, withMix) && reader.read (b, 0, size));
            return b;
        };
        auto raw = render (song);
        expect (job.learnTrack (song, 0).wasOk());
        auto& smart = song.edit.strips[0].smart;
        const auto learned = smart;
        expect (smart.valid() && smart.learned && smart.eqDb.front() < 0 && smart.denoise > 0);
        smart.eq = smart.compression = smart.denoise = 0;
        auto bypass = render (song);
        bypass.addFrom (0, 0, raw, 0, 0, size, -1);
        expectEquals (bypass.getMagnitude (0, 0, size), 0.f);
        auto band = [] (const Buffer& b, int hz)
        {
            double a = 0, c = 0;
            for (int i = 96000; i < 120000; ++i)
            {
                const double phase = juce::MathConstants<double>::twoPi * hz * i / 48000.;
                a += b.getSample (0, i) * std::cos (phase);
                c += b.getSample (0, i) * std::sin (phase);
            }
            return std::hypot (a,c) / 12000.;
        };
        smart.eq = 100;
        auto eq = render (song);
        expectLessThan (band (eq, 80) / band (eq, 900), .9 * band (raw, 80) / band (raw, 900));
        smart.eq = 0;
        smart.denoise = 100;
        auto clean = render (song);
        expectLessThan (clean.getRMSLevel (0, 12000, 9000), raw.getRMSLevel (0, 12000, 9000) * .5f);
        expectGreaterThan (band (clean, 900), .90 * band (raw, 900));
        smart.denoise = 0;
        smart.compression = 100;
        auto compressed = render (song);
        auto dynamics = [] (const Buffer& b) { return b.getRMSLevel (0, 96000, 24000) / b.getRMSLevel (0, 48000, 12000); };
        expectLessThan (dynamics (compressed), .85f * dynamics (raw));
        smart = learned;
        smart.bypass = true;
        auto dryCompare = render (song);
        dryCompare.addFrom (0, 0, raw, 0, 0, size, -1);
        expectEquals (dryCompare.getMagnitude (0, 0, size), 0.f);
        expect (SmartTrack::decode (smart.encode()).bypass);
        smart.bypass = false;
        auto isolated = render (song, false);
        isolated.addFrom (0, 0, raw, 0, 0, size, -1);
        expectEquals (isolated.getMagnitude (0, 0, size), 0.f);
        expect (job.learnTrack (song, 0).wasOk() && song.edit.strips[0].smart == learned);
        auto frozen = song;
        expect (job.freeze (frozen, 0).wasOk());
        auto frozenAudio = render (frozen);
        auto processed = render (song);
        frozenAudio.addFrom (0, 0, processed, 0, 0, size, -1);
        expectLessThan (frozenAudio.getMagnitude (0, 0, size), .00001f);

        beginTest ("Smart track profiles respect selections, reject silence and reset filter memory on seek");
        auto part = song;
        job.rangeStart = 96000;
        job.rangeEnd = 144000;
        expect (job.learnTrack (part, 0).wasOk());
        expectWithinAbsoluteError (part.edit.strips.at (0).smart.denoise, 0.f, .01f);
        job.rangeStart = job.rangeEnd = 0;
        const auto silent = directory.getChildFile ("silent.wav");
        expect (write (silent, -1));
        part.files[0] = silent;
        const auto previous = part.edit.strips[0].smart;
        expect (job.learnTrack (part, 0).failed() && previous == part.edit.strips.at (0).smart);
        expect (job.matchReference (song, silent).failed() && ! song.edit.master.reference.loaded);
        auto invalid = learned.encode();
        invalid.getDynamicObject()->setProperty ("denoise", 150);
        expect (! SmartTrack::decode (invalid).learned);
        StudioReader streaming;
        Buffer chunk (2, 1739);
        expect (streaming.open (song) && streaming.read (chunk, 83040, 1739));
        expect (streaming.read (chunk, 0, 1739));
        chunk.addFrom (0, 0, processed, 0, 0, 1739, -1);
        expectLessThan (chunk.getMagnitude (0, 0, 1739), .000001f);

        beginTest ("Native-rate reference matching changes the measured master, bypass is exact, and no path is saved");
        const auto baseline = root.getChildFile ("baseline.wav");
        const auto matched = root.getChildFile ("matched.wav");
        MasterReport report;
        expect (job.master (song, baseline, report).wasOk());
        expect (job.matchReference (song, ref).wasOk());
        auto& settings = song.edit.master;
        expect (settings.reference.loaded && settings.reference.correction.front() < 0 && settings.reference.correction.back() > 0);
        settings.reference.amount = 100;
        expect (job.master (song, matched, report).wasOk() && report.outputPeak <= settings.ceiling);
        auto read = [&] (const File& path)
        {
            juce::WavAudioFormat format;
            std::unique_ptr<juce::AudioFormatReader> reader (format.createReaderFor (path.createInputStream().release(), true));
            Buffer b (2, size);
            expect (reader && reader->lengthInSamples == size && reader->read (&b, 0, size, 0, true, true));
            return b;
        };
        auto ratio = [&] (const Buffer& b) { return band (b, 6800) / band (b, 80); };
        expectGreaterThan (ratio (read (matched)), ratio (read (baseline)) * 1.3);
        settings.reference.amount = 0;
        const auto off = root.getChildFile ("off.wav");
        expect (job.master (song, off, report).wasOk() && off.hasIdenticalContentTo (baseline));
        settings.enhance = 85;
        const auto enhanced = root.getChildFile ("enhance.wav");
        expect (job.master (song, enhanced, report).wasOk() && report.outputPeak <= settings.ceiling);
        expect (! enhanced.hasIdenticalContentTo (baseline));
        settings.reference.amount = 65;
        expect (song.save());
        const auto snapshot = juce::JSON::toString (settings.encode());
        expect (! snapshot.contains ("reference-private") && ! snapshot.contains (root.getFullPathName()));
        job.cancel = true;
        expect (job.matchReference (song, ref).failed() && job.learnTrack (song, 0).failed());
        job.cancel = false;
        expect (ref.deleteFile() && job.matchReference (song, ref).failed());
        expectEquals (juce::JSON::toString (settings.encode()), snapshot);
        auto loaded = StudioTake::scan (directory.getParentDirectory()).at (0);
        expect (loaded.edit.strips[0].smart.learned && loaded.edit.master.reference.loaded);
        expectWithinAbsoluteError (loaded.edit.master.enhance, 85.f, .01f);
        const auto preview = root.getChildFile ("preview.wav");
        const auto delivery = root.getChildFile ("SmartDelivery");
        expect (job.master (loaded, preview, report).wasOk() && job.deliver (loaded, delivery, report, false, true).wasOk());
        expect (delivery.getChildFile ("Master.wav").hasIdenticalContentTo (preview));
        const auto manifest = juce::JSON::parse (delivery.getChildFile ("Delivery.json"));
        expect (manifest["tracks"][0]["smart"].isObject() && manifest["reference"].isObject());
        expect (file.getLastModificationTime() == original);
    }

    void testPanel (const File& library, const File& folder)
    {
        beginTest ("Production workspace, background analysis and preview, apply, undo and cancel");
        VoxRackEngine engine;
        engine.prepareForTesting (48000, 256);
        PluginManager plugins;
        VoxRackLookAndFeel look;
        StudioComponent studio (engine, plugins, library);
        studio.setLookAndFeel (&look);
        studio.setSize (1012, 572);
        studio.setVisible (true);
        studio.refresh (folder);
        const auto click = [&] (juce::Component& parent, const char* id)
        {
            auto* b = dynamic_cast<juce::Button*> (parent.findChildWithID (id));
            expect (b && b->isEnabled() && b->isVisible(), id);
            if (b && b->isEnabled()) b->onClick();
        };
        expect (studio.findChildWithID ("productionWorkspace") != nullptr, "Unified workspace entry");
        click (studio, "produce");
        auto* panel = dynamic_cast<ProductionPanel*> (studio.findChildWithID ("production"));
        if (! panel) { expect (false); return; }
        const auto wait = [&]
        {
            for (int i = 0; panel->running() && i < 3000; ++i)
            {
                juce::Thread::sleep (2);
                studio.tick();
            }
            expect (! panel->running());
        };
        for (auto id : { "smartProcessing", "smartEQ", "smartCompressor", "smartDenoise", "matchReference", "masterEnhance" })
            expect (panel->findChildWithID (id) != nullptr, id);
        click (*panel, "analyseMix");
        wait();
        expectEquals (panel->result().edit.audible (15), 10);
        expect (panel->result().edit.strips.contains (1) && panel->result().edit.strips.at (1).smart.learned);
        click (*panel, "smartProcessing");
        auto* lane = dynamic_cast<juce::ComboBox*> (panel->findChildWithID ("smartLane"));
        auto* enhance = dynamic_cast<juce::Slider*> (panel->findChildWithID ("masterEnhance"));
        auto* eq = dynamic_cast<juce::Slider*> (panel->findChildWithID ("smartEQ"));
        auto* amount = dynamic_cast<juce::Slider*> (panel->findChildWithID ("referenceAmount"));
        if (! lane || ! enhance || ! eq || ! amount) { expect (false); return; }
        expect (lane->getSelectedId() == 2 && ! amount->isEnabled() && eq->isEnabled());
        click (*panel, "clearSmartTrack");
        expect (! eq->isEnabled());
        click (*panel, "learnTrack");
        wait();
        expect (eq->isEnabled());
        eq->setValue (42, juce::sendNotificationSync);
        click (*panel, "bypassSmartTrack");
        expect (! eq->isEnabled());
        click (*panel, "bypassSmartTrack");
        expect (eq->isEnabled());
        lane->setSelectedId (4, juce::sendNotificationSync);
        expect (! juce::approximatelyEqual (eq->getValue(), 42.));
        lane->setSelectedId (2, juce::sendNotificationSync);
        expectWithinAbsoluteError (eq->getValue(), 42., .01);
        const auto reference = folder.getChildFile (Stem::fileName (0));
        panel->matchReference (reference);
        wait();
        expect (amount->isEnabled() && panel->result().edit.master.reference.loaded);
        click (*panel, "clearReference");
        expect (! amount->isEnabled());
        panel->matchReference (reference);
        wait();
        amount->setValue (72, juce::sendNotificationSync);
        enhance->setValue (60, juce::sendNotificationSync);
        click (*panel, "previewMaster");
        wait();
        expect (panel->hasMaster());
        enhance->setValue (65, juce::sendNotificationSync);
        expect (! panel->hasMaster() && ! engine.studio().playing());
        studio.setSize (1012, 512);
        for (auto* item : panel->getChildren())
        {
            if (! item->isVisible()) continue;
            expect (panel->getLocalBounds().contains (item->getBounds()) && item->getHeight() >= 22, item->getComponentID());
            for (auto* other : panel->getChildren())
                if (item != other && other->isVisible() && item->getBounds().intersects (other->getBounds()))
                    expect (false, "Overlapping production controls");
        }
        studio.setSize (1120, 640);
        click (*panel, "smartProcessing");
        auto* target = dynamic_cast<juce::Slider*> (panel->findChildWithID ("masterTarget"));
        if (! target) { expect (false); return; }
        target->setValue (-18, juce::sendNotificationSync);
        click (*panel, "previewMaster");
        click (*panel, "stopProduction");
        wait();
        expect (! engine.studio().playing());
        click (*panel, "previewMaster");
        wait();
        expect (engine.studio().playing());
        click (*panel, "smartProcessing");
        const auto image = studio.createComponentSnapshot (studio.getLocalBounds());
        expect (image.isValid());
        const auto path = juce::SystemStats::getEnvironmentVariable ("VOXRACK_PRODUCTION_SNAPSHOT", {});
        if (path.isNotEmpty())
        {
            juce::FileOutputStream stream { File (path) };
            stream.setPosition (0);
            stream.truncate();
            expect (juce::PNGImageFormat().writeImageToStream (image, stream));
        }

        click (*panel, "applyProduction");
        studio.tick();
        expect (! studio.busy() && ! engine.studio().playing());
        auto savedTarget = [&] { return StudioTake::scan (library).front().edit.master.target; };
        expectWithinAbsoluteError (savedTarget(), -18.f, .01f);
        const auto savedEdit = StudioTake::scan (library).front().edit;
        expect (savedEdit.strips.contains (1) && juce::approximatelyEqual (savedEdit.strips.at (1).smart.eq, 42.f));
        expect (savedEdit.master.reference.loaded && juce::approximatelyEqual (savedEdit.master.reference.amount, 72.f) && juce::approximatelyEqual (savedEdit.master.enhance, 65.f));
        expect (studio.keyPressed (juce::KeyPress ('Z', juce::ModifierKeys::commandModifier, 0)));
        expectWithinAbsoluteError (savedTarget(), -16.f, .01f);
        expect (! StudioTake::scan (library).front().edit.master.reference.loaded);
        click (studio, "produce");
        panel = dynamic_cast<ProductionPanel*> (studio.findChildWithID ("production"));
        if (! panel) { expect (false); return; }
        click (*panel, "cancelProduction");
        studio.tick();
        expectWithinAbsoluteError (savedTarget(), -16.f, .01f);
        studio.setLookAndFeel (nullptr);
    }
};
static ProductionTests tests;
}
