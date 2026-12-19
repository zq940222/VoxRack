#include "ui/StudioComponent.h"
#include "audio/Separation.h"
#include "state/VoxProject.h"

namespace {
using namespace voxrack;
using File = juce::File;
using Buffer = juce::AudioBuffer<float>;
using Str = juce::String;

class SeparationTests final : public juce::UnitTest
{
public:
    SeparationTests() : UnitTest ("Offline separation", "Studio") {}

    void runTest() override
    {
        const auto root = File::getSpecialLocation (File::tempDirectory).getChildFile ("Vox separation " + juce::Uuid().toString());
        juce::ScopeGuard clean ([root] { root.deleteRecursively(); });
        const auto library = root.getChildFile (Str::fromUTF8 ("录音库"));
        VoxRackEngine engine;
        engine.prepareForTesting (48000, 128);
        PluginManager plugins;
        VoxRackLookAndFeel look;
        StudioComponent studio (engine, plugins, library);
        studio.setLookAndFeel (&look);
        studio.setSize (1012, 510);
        studio.setVisible (true);
        studio.refresh();
        auto click = [&] (juce::Component& parent, const char* id)
        {
            auto* b = dynamic_cast<juce::TextButton*> (parent.findChildWithID (id));
            if (! b || ! b->isVisible() || ! b->isEnabled() || b->getBounds().isEmpty()) { expect (false, id); return; }
            b->onClick();
        };
        beginTest ("Import is available with an empty library and leaving creates no take");
        click (studio, "separate");
        auto* panel = studio.findChildWithID ("separationPanel");
        expect (panel && studio.busy());
        if (! panel) return;
        auto* start = panel->findChildWithID ("separationRun");
        expect (panel->findChildWithID ("separationFile") && start && ! start->isEnabled());
        click (*panel, "separationBack");
        studio.tick();
        expect (! studio.busy() && StudioTake::scan (library).empty());

        beginTest ("Current mix offers four output choices without modifying the original");
        const auto source = library.getChildFile ("original");
        expect (source.createDirectory().wasOk());
        auto path = source.getChildFile (Stem::fileName (2));
        std::unique_ptr<juce::OutputStream> output = path.createOutputStream();
        auto writer = juce::WavAudioFormat().createWriterFor (output, juce::AudioFormatWriterOptions()
            .withSampleRate (48000).withNumChannels (2).withBitsPerSample (24));
        if (! writer) { expect (false); return; }
        Buffer mix (2, 48000 * 9 + 29);
        for (int ch = 0; ch < 2; ++ch)
            for (int f = 0; f < mix.getNumSamples(); ++f)
                mix.setSample (ch, f, static_cast<float> (.23 * std::sin (f * .009) + .12 * std::sin (f * (.04 + ch * .01))));
        expect (writer->writeFromAudioSampleBuffer (mix, 0, mix.getNumSamples()));
        writer.reset();
        const auto stamp = path.getLastModificationTime();
        studio.refresh (source);
        click (studio, "separate");
        panel = studio.findChildWithID ("separationPanel");
        if (! panel) { expect (false); return; }
        auto* modes = dynamic_cast<juce::ComboBox*> (panel->findChildWithID ("separationMode"));
        if (! modes || modes->getNumItems() != 4) { expect (false); return; }
        modes->setSelectedId (4, juce::sendNotificationSync);
        auto shot = juce::SystemStats::getEnvironmentVariable ("VOXRACK_SEPARATION_SNAPSHOT", {});
        if (shot.isNotEmpty())
        {
            juce::FileOutputStream stream { File (shot) };
            stream.setPosition (0);
            stream.truncate();
            expect (juce::PNGImageFormat().writeImageToStream (studio.createComponentSnapshot (studio.getLocalBounds()), stream));
        }
        beginTest ("Absent runtime and pre-cancelled separation leave the library intact");
        using Mode = Separation::Mode;
        const Separation::Input external { path, {} };
        Separation unavailable;
        expect (unavailable.run (external, Mode::four, library, {}).failed() && unavailable.output == File());
        Separation cancelled;
        cancelled.cancel = true;
        expect (cancelled.run (external, Mode::pair, library).failed() && cancelled.output == File());
        expect (library.getNumberOfChildFiles (File::findDirectories) == 1);

        beginTest ("Invalid selection or unreadable audio fails before launching a process");
        const auto initial = StudioTake::scan (library);
        if (initial.size() != 1) { expect (false); return; }
        const auto& original = initial.front();
        Separation invalid;
        const auto testRuntime = Separation::Runtime { path, path };
        expect (invalid.run ({ {}, original, 802, 801 }, Mode::pair, library, testRuntime).failed());
        expect (invalid.run ({ root.getChildFile ("missing.mp3"), {} }, Mode::vocals, library, testRuntime).failed());
        expect (invalid.output == File() && library.getNumberOfChildFiles (File::findDirectories) == 1);

        if (juce::SystemStats::getEnvironmentVariable ("VOXRACK_TEST_SEPARATION_SETUP", {}) == "1")
        {
            beginTest ("Setup can reuse a verified cached checkpoint without any model network request");
            Separation setup;
            const auto result = setup.install();
            expect (result.wasOk(), result.getErrorMessage());
            expectWithinAbsoluteError (setup.progress.load(), 1.f, .00001f);
        }

        const bool real = juce::SystemStats::getEnvironmentVariable ("VOXRACK_TEST_SEPARATION", {}) == "1";
        if (! real) click (*panel, "separationBack");
        else
        {
            beginTest ("Real offline four-stem inference preserves stereo, sample count and overlap reconstruction");
            click (*panel, "separationRun");
            for (int i = 0; i < 6000 && studio.busy(); ++i)
            {
                studio.tick();
                juce::Thread::sleep (20);
            }
            auto takes = StudioTake::scan (library);
            expect (takes.size() == 2 && ! studio.busy());
            for (const auto& take : takes)
            {
                if (take.folder == source) continue;
                expect (take.mask == 113 && take.frames == mix.getNumSamples() && juce::approximatelyEqual (take.rate, 48000.0));
                StudioReader reader;
                Buffer check (2, mix.getNumSamples());
                if (! reader.open (take) || ! reader.read (check, 0, mix.getNumSamples())) { expect (false); return; }
                for (int c = 0; c < 2; ++c) check.addFrom (c, 0, mix, c, 0, mix.getNumSamples(), -1.f);
                expectLessThan (check.getMagnitude (0, mix.getNumSamples()), .00001f);
                // The 68.75 Hz fundamental should land on bass, while the
                // independent 306/382 Hz tones stay with other instruments.
                for (int lane : { 5, 6 })
                {
                    auto isolated = take;
                    isolated.edit.solo = 1 << lane;
                    if (! reader.open (isolated) || ! reader.read (check, 0, mix.getNumSamples())) { expect (false); return; }
                    for (int c = 0; c < 2; ++c)
                    {
                        double bass = 0, upper = 0;
                        const auto* samples = check.getReadPointer (c);
                        for (int f = 0; f < mix.getNumSamples(); ++f)
                        {
                            bass += samples[f] * std::sin (f * .009);
                            upper += samples[f] * std::sin (f * (.04 + c * .01));
                        }
                        bass *= 2. / mix.getNumSamples();
                        upper *= 2. / mix.getNumSamples();
                        expect (lane == 5 ? bass > .15 && std::abs (upper) < .05
                                          : upper > .07 && std::abs (bass) < .05);
                    }
                }
                StudioJob exportJob;
                const auto destination = root.getChildFile ("export");
                expect (exportJob.renderStems (take, destination).wasOk());
                expectEquals (destination.getNumberOfChildFiles (File::findFiles, "*.wav"), 4);
                expect (destination.getChildFile (Str::fromUTF8 ("06 贝斯.wav")).existsAsFile());
                auto copy = root.getChildFile ("copy");
                expect (VoxProject::copyTake (take.folder, copy).wasOk());
                auto restored = StudioTake::scan (copy);
                expect (restored.size() == 1 && restored[0].titles == take.titles && restored[0].mask == take.mask);
            }
        }
        studio.tick();
        if (real)
        {
            beginTest ("Pair from a timeline range follows trim and gain at the exact original frames");
            auto originals = StudioTake::scan (library);
            const auto it = std::find_if (originals.begin(), originals.end(), [&] (const auto& t) { return t.folder == source; });
            if (it == originals.end()) { expect (false); return; }
            auto edited = *it;
            edited.edit.gain[2] = -6;
            const auto separate = [&] (const Separation::Input& in, Mode m, int mask, Frame frames)
            {
                Separation job;
                auto result = job.run (in, m, library);
                expect (result.wasOk(), result.getErrorMessage());
                for (auto take : StudioTake::scan (library))
                    if (take.folder == job.output)
                    {
                        expect (take.mask == mask && take.frames == frames && juce::approximatelyEqual (job.progress.load(), 1.f));
                        return take;
                    }
                expect (false, "No new take");
                return StudioTake {};
            };
            auto pair = separate ({ {}, edited, 1234, 60873 }, Mode::pair, 9, 59639);
            Buffer data (2, 59639);
            StudioReader read;
            if (! read.open (pair) || ! read.read (data, 0, 59639)) { expect (false); return; }
            for (int c = 0; c < 2; ++c) data.addFrom (c, 0, mix, c, 1234, 59639, -.501187234f);
            expectLessThan (data.getMagnitude (0, 59639), .00001f);

            beginTest ("External file vocal extraction and karaoke complement sum to the original");
            auto voice = separate (external, Mode::vocals, 1, mix.getNumSamples());
            auto bed = separate (external, Mode::instrumental, 8, mix.getNumSamples());
            Buffer karaoke (2, 59639);
            if (! read.open (voice) || ! read.read (data, 10000, 59639)
                || ! read.open (bed) || ! read.read (karaoke, 10000, 59639)) { expect (false); return; }
            for (int c = 0; c < 2; ++c)
            {
                data.addFrom (c, 0, karaoke, c, 0, 59639);
                data.addFrom (c, 0, mix, c, 10000, 59639, -1.f);
            }
            expectLessThan (data.getMagnitude (0, 59639), .00001f);

            beginTest ("Mono FLAC input keeps its 44.1 kHz samples on both channels");
            const auto flac = root.getChildFile ("mono.flac");
            output = flac.createOutputStream();
            writer = juce::FlacAudioFormat().createWriterFor (output, juce::AudioFormatWriterOptions()
                .withSampleRate (44100).withNumChannels (1).withBitsPerSample (24));
            if (! writer || ! writer->writeFromAudioSampleBuffer (mix, 0, 59639)) { expect (false); return; }
            writer.reset();
            auto mono = separate ({ flac, {} }, Mode::pair, 9, 59639);
            expect (juce::approximatelyEqual (mono.rate, 44100.0));
            if (! read.open (mono) || ! read.read (data, 0, 59639)) { expect (false); return; }
            for (int c = 0; c < 2; ++c) data.addFrom (c, 0, mix, 0, 0, 59639, -1.f);
            expectLessThan (data.getMagnitude (0, 59639), .00001f);

            beginTest ("Invalid model and cancellation during inference do not publish or leave scratch files");
            const auto count = library.getNumberOfChildFiles (File::findDirectories);
            auto env = Separation::Runtime::local();
            env.model = root.getChildFile ("bad.th");
            expect (env.model.replaceWithText ("not a checkpoint"));
            Separation bad;
            expect (bad.run (external, Mode::vocals, library, env).failed());
            Separation active;
            auto status = juce::Result::ok();
            std::thread worker ([&] { status = active.run (external, Mode::four, library); });
            for (int i = 0; i < 100 && active.progress < .08f; ++i) juce::Thread::sleep (20);
            juce::Thread::sleep (200);
            active.cancel = true;
            worker.join();
            expect (status.failed() && active.output == File());
            expectEquals (library.getNumberOfChildFiles (File::findDirectories), count);
        }
        expect (stamp == path.getLastModificationTime() && ! studio.busy());
        studio.setLookAndFeel (nullptr);
    }
};
static SeparationTests separationTests;
}
