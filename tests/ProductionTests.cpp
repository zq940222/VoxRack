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
        click (*panel, "analyseMix");
        wait();
        expectEquals (panel->result().edit.audible (15), 10);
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
        const auto image = studio.createComponentSnapshot (studio.getLocalBounds());
        expect (image.isValid());

        click (*panel, "applyProduction");
        studio.tick();
        expect (! studio.busy() && ! engine.studio().playing());
        auto savedTarget = [&] { return StudioTake::scan (library).front().edit.master.target; };
        expectWithinAbsoluteError (savedTarget(), -18.f, .01f);
        expect (studio.keyPressed (juce::KeyPress ('Z', juce::ModifierKeys::commandModifier, 0)));
        expectWithinAbsoluteError (savedTarget(), -16.f, .01f);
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
