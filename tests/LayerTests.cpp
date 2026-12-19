#include "ui/StudioComponent.h"
#include "state/VoxProject.h"
#include "ui/LayerPanel.h"

namespace {
using namespace voxrack;

class LayerTests final : public juce::UnitTest
{
public:
    LayerTests() : UnitTest ("Recording layers", "Studio") {}
    void runTest() override
    {
        auto root = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (juce::Uuid().toString());
        juce::ScopeGuard cleanup ([root] { root.deleteRecursively(); });
        VoxRackEngine engine;
        engine.prepareForTesting (48000, 128);
        beginTest ("Count-in, PDC and IO correction straddle blocks, with exact loop and tail length");
        auto& rec = engine.getRecorder();
        const auto folder = root.getChildFile ("Punch");
        PunchPlan p;
        p.length = 1001;
        p.passes = 3;
        p.beats = 3;
        p.bpm = 137;
        p.guide.setSize (2, p.lead() + p.length);
        p.guide.clear();
        p.guide.setSample (1, p.lead() + 500, .5f);
        expect (rec.startRecording (folder, RecordStemSelection::fromMask (3), 5, {}, std::make_unique<PunchPlan> (p)));
        juce::AudioBuffer<float> dry (2, 127), wet (2, 127), cue (2, 127);
        float peak = 0;
        for (int frame = -p.lead(); frame < 3400; frame += 127)
        {
            cue.clear();
            for (int i = 0; i < 127; ++i)
                for (int c = 0; c < 2; ++c)
                {
                    dry.setSample (c, i, static_cast<float> (frame + i) * .00001f);
                    wet.setSample (c, i, static_cast<float> (frame + i - 5) * .00001f);
                }
            rec.pushAudioBlock (dry, wet, wet, 5, {}, 7, &cue);
            if (frame < -127) peak = std::max (peak, cue.getMagnitude (0, 127));
            for (int i = 0; i < 127; ++i)
                if (frame + i >= 0 && (frame + i) % p.length == 500)
                    expectWithinAbsoluteError (cue.getSample (1, i) - cue.getSample (0, i), .5f, .00001f);
        }
        expect (peak > .1f && rec.punchDone());
        rec.stopRecording();
        expect (rec.capturedFrames() == 3003 && ! rec.hasWriteError());
        for (int lane = 0; lane < 2; ++lane)
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatReader> r (wav.createReaderFor (folder.getChildFile (p.file (lane)).createInputStream().release(), true));
            expect (r && r->lengthInSamples == 3003);
            if (! r) return;
            juce::AudioBuffer<float> check (2, 3003);
            expect (r->read (&check, 0, 3003, 0, true, true));
            for (int i : { 0, 122, 1000, 1001, 2002, 3002 })
                expectWithinAbsoluteError (check.getSample (1, i), static_cast<float> (i + 7) * .00001f, .000001f);
        }

        beginTest ("Layer offsets, immutable first take and copy with all takes");
        expect (TakeLayer::store (p, folder, 3, 0, p.length, 3003, true));
        auto library = StudioTake::scan (root);
        expect (library.size() == 1);
        if (library.empty()) return;
        auto take = library.front();
        auto rows = TakeLayer::load (take);
        expect (rows.size() == 3 && rows.back().offset == 2002 && take.frames == 1001);
        if (rows.size() != 3) return;
        StudioJob job;
        expect (rows.back().splice (job, take, 100, 900).wasOk());
        expect (take.save());
        auto copy = root.getChildFile ("copy");
        expect (VoxProject::copyTake (folder, copy).wasOk());
        auto copied = StudioTake::scan (copy);
        expect (copied.size() == 1 && TakeLayer::load (copied.front()).size() == 3);
        if (copied.empty()) return;
        take = copied.front();
        for (int i = 0; i < 2; ++i)
        {
            StudioReader read;
            take.edit.solo = 1 << i;
            expect (read.open (take));
            juce::AudioBuffer<float> rendered (2, 1001);
            expect (read.read (rendered, 0, 1001));
            for (int f : { 0, 99, 100, 500, 899, 900, 1000 })
                expectWithinAbsoluteError (rendered.getSample (0, f), static_cast<float> (f + 7 + (f == 500 ? 2002 : 0)) * .00001f, .000001f);
        }
        auto unchanged = take.edit.timeline;
        expect (rows.front().splice (job, take, -1, 100).failed() && take.edit.timeline == unchanged);
        beginTest ("Independent crossfade lengths and curves on just the wet lane");
        for (bool power : { false, true })
        {
            auto target = library.front();
            expect (rows.back().splice (job, target, 100, 900, nullptr, { 0, 2, power, 2 }).wasOk());
            expect (! target.edit.timeline.lanes.count (0) && target.edit.solo == 2);
            StudioReader read;
            juce::AudioBuffer<float> samples (2, 1001);
            if (! read.open (target) || ! read.read (samples, 0, 1001)) { expect (false); return; }
            // A hard cut at frame 100. The right fade lasts 96 frames.
            expectWithinAbsoluteError (samples.getSample (0, 100), .02109f, .000001f);
            expectWithinAbsoluteError (samples.getSample (0, 851), (.00858f + .02860f) * (power ? .70710678f : .5f), .000001f);
            expectWithinAbsoluteError (samples.getSample (0, 899), .00906f, .000001f);
        }

        beginTest ("Context reaches the headphones once around two loops, including the block crossing punch-out");
        PunchPlan context;
        context.bars = 0;
        context.metronome = false;
        context.preRoll = 48;
        context.postRoll = 72;
        context.length = 800;
        context.passes = 2;
        expect (TakeLayer::prepareGuide (context, take, 100, 900));
        const auto rolls = root.getChildFile ("Rolls");
        expect (rec.startRecording (rolls, RecordStemSelection::fromMask (1), 5, {}, std::make_unique<PunchPlan> (context)));
        dry.clear();
        juce::AudioBuffer<float> heard (2, 1778);
        for (int n = 0; n < 1778; n += 127)
        {
            cue.clear();
            rec.pushAudioBlock (dry, dry, dry, 5, {}, 7, &cue);
            heard.copyFrom (0, n, cue, 0, 0, 127);
        }
        expect (rec.punchDone() && rec.capturedFrames() == 1600 && rec.punchPosition() == 1672);
        rec.stopRecording();
        expectWithinAbsoluteError (heard.getSample (0, 0), .00059f, .000001f);
        expectWithinAbsoluteError (heard.getSample (0, 47), .00106f, .000001f);
        expectLessThan (heard.getMagnitude (0, 48, 1600), .000001f);
        expectWithinAbsoluteError (heard.getSample (0, 1648), .00907f, .000001f);
        expectWithinAbsoluteError (heard.getSample (0, 1719), .00978f, .000001f);
        expectLessThan (heard.getMagnitude (0, 1720, 58), .000001f);
        expect (TakeLayer::store (context, rolls, 1, 100, 800, 1600, false));
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> recorded (wav.createReaderFor (rolls.getChildFile (context.file (0)).createInputStream().release(), true));
        expect (recorded && recorded->read (&heard, 0, 1600, 0, true, true) && heard.getMagnitude (0, 1600) < .000001f);
        beginTest ("Independent backing follows the exact selection at a different device rate");
        take.files[Stem::backing] = take.files[0];
        take.mask |= 8;
        PunchPlan guide;
        guide.rate = 44100;
        guide.bars = 0;
        guide.length = 735;
        expect (TakeLayer::prepareGuide (guide, take, 100, 900));
        expect (guide.guide.getNumSamples() == 735);
        expectWithinAbsoluteError (guide.guide.getSample (0, 0), .00107f, .000001f);
        expectWithinAbsoluteError (guide.guide.getSample (0, 441), .00587f, .000001f);

        beginTest ("Continuous capture keeps the 33rd pass and a partial take on every linked channel");
        PunchPlan continuous;
        continuous.bars = continuous.passes = 0;
        continuous.length = 1001;
        const auto multi = root.getChildFile ("Linked");
        Stem::Inputs inputs {};
        inputs[4] = &cue;
        dry.clear();
        wet.clear();
        cue.clear();
        for (int i = 0; i < 127; ++i) cue.setSample (0, i, .375f);
        const bool started = rec.startRecording (multi, RecordStemSelection::fromMask (19), 0, {}, std::make_unique<PunchPlan> (continuous));
        expect (started, "Open-ended recording must accept armed console inputs");
        if (started)
        {
            for (int i = 0; i < 261; ++i) rec.pushAudioBlock (dry, wet, wet, 0, inputs);
            expect (! rec.punchDone() && rec.capturedFrames() == 33147);
            rec.stopRecording();
            expect (TakeLayer::store (continuous, multi, 19, 0, 1001, 33147, true));
            bool found = false;
            for (auto linked : StudioTake::scan (root))
            {
                if (linked.folder != multi) continue;
                found = true;
                const auto layers = TakeLayer::load (linked);
                expect (linked.mask == 19 && layers.size() == 34 && layers.back().length == 114);
                if (layers.size() != 34) continue;
                expect (layers[32].splice (job, linked, 100, 900).wasOk());
                for (int lane : { 0, 1, 4 })
                {
                    const auto clips = linked.edit.timeline.clips (lane, 1001);
                    expect (clips.size() == 3 && clips[1].at == 100 && clips[1].length == 800 && clips[1].label == "Take 33");
                }
                StudioReader reader;
                linked.edit.solo = 16;
                expect (reader.open (linked) && reader.read (dry, 500, 1));
                expectWithinAbsoluteError (dry.getSample (0, 0), .375f, .00001f);
                const auto before = linked.edit.timeline;
                const int files = multi.getNumberOfChildFiles (juce::File::findFiles, "clip_*.wav");
                auto broken = layers[1];
                broken.raw.files[4] = multi.getChildFile ("missing.wav");
                expect (broken.splice (job, linked, 50, 600).failed() && linked.edit.timeline == before);
                expectEquals (multi.getNumberOfChildFiles (juce::File::findFiles, "clip_*.wav"), files);
            }
            expect (found);
        }

        root = root.getChildFile ("empty");
        PluginManager plugins;
        VoxRackLookAndFeel look;
        StudioComponent studio (engine, plugins, root);
        studio.setLookAndFeel (&look);
        studio.setSize (1012, 510);
        studio.refresh();
        beginTest ("Start a layered session even with an empty library");
        auto* b = dynamic_cast<juce::TextButton*> (studio.findChildWithID ("recordLayers"));
        expect (b && b->isVisible() && b->isEnabled());
        if (! b) return;
        b->onClick();
        auto* panel = dynamic_cast<LayerPanel*> (studio.findChildWithID ("layerPanel"));
        expect (panel && studio.busy());
        if (! panel) return;
        auto click = [&] (const char* id)
        {
            auto* button = dynamic_cast<juce::TextButton*> (panel->findChildWithID (id));
            expect (button && button->isVisible() && button->isEnabled(), id);
            if (button && button->isEnabled()) button->onClick();
        };
        auto text = [&] (const char* id, juce::String value)
        {
            auto* field = dynamic_cast<juce::TextEditor*> (panel->findChildWithID (id));
            expect (field != nullptr);
            if (field) field->setText (value, false);
        };
        auto waitForJob = [&]
        {
            for (int i = 0; i < 500 && ! panel->findChildWithID ("leaveLayers")->isEnabled(); ++i)
            {
                juce::Thread::sleep (4);
                studio.tick();
            }
        };
        auto select = [&] (const char* id, int value)
        {
            auto* box = dynamic_cast<juce::ComboBox*> (panel->findChildWithID (id));
            expect (box && box->isVisible() && box->isEnabled() && ! box->getBounds().isEmpty(), id);
            if (box) box->setSelectedId (value, juce::sendNotificationSync);
        };
        beginTest ("Count-in can be cancelled, headphones click without stream or recorded bleed");
        text ("punchOut", ".35");
        juce::AudioBuffer<float> mic (2, 128), mon (2, 128), stream (2, 128);
        mic.clear();
        click ("previewClick");
        engine.processBlockForTesting (mic, mon, stream);
        expect (! rec.isRecording() && mon.getMagnitude (0, 128) > .001f && stream.getMagnitude (0, 128) < .000001f);
        click ("stopLayers");
        engine.processBlockForTesting (mic, mon, stream);
        expect (mon.getMagnitude (0, 128) < .000001f);
        click ("loopRecord");
        engine.processBlockForTesting (mic, mon, stream);
        expect (rec.isRecording() && rec.capturedFrames() == 0);
        expect (mon.getMagnitude (0, 128) > .001f && stream.getMagnitude (0, 128) < .000001f);
        click ("stopLayers");
        expect (! rec.isRecording() && StudioTake::scan (root).empty());
        auto* count = dynamic_cast<juce::ComboBox*> (panel->findChildWithID ("countIn"));
        if (! count) { expect (false); return; }
        count->setSelectedId (1, juce::dontSendNotification);
        click ("loopRecord");
        for (int j = 0; j < 8; ++j) engine.processBlockForTesting (mic, mon, stream);
        click ("stopLayers");
        expect (panel->result().frames == 1024 && TakeLayer::load (panel->result()).size() == 1);
        for (int i = 0; i < 2; ++i)
        {
            StudioReader reader;
            auto silent = panel->result();
            silent.edit.solo = 1 << i;
            expect (reader.open (silent) && reader.read (mon, 0, 128));
            expect (mon.getMagnitude (0, 128) < .000001f);
        }
        click ("leaveLayers");
        studio.tick();
        expect (! studio.busy());
        beginTest ("Three passes, audition, swipe, undo, apply, reopen and punch into a subrange");
        b->onClick();
        panel = dynamic_cast<LayerPanel*> (studio.findChildWithID ("layerPanel"));
        if (! panel) { expect (false); return; }
        auto* fresh = dynamic_cast<juce::TextButton*> (panel->findChildWithID ("newLayers"));
        if (! fresh) { expect (false); return; }
        click ("newLayers");
        text ("punchOut", "0.35");
        dynamic_cast<juce::ComboBox*> (panel->findChildWithID ("countIn"))->setSelectedId (1, juce::dontSendNotification);
        click ("loopRecord");
        auto sing = [&]
        {
            for (int j = 0; j < 600 && ! rec.punchDone(); ++j)
            {
                for (int k = 0; k < 128; ++k)
                {
                    const auto f = j * 128 + k;
                    auto sample = static_cast<float> ((.25 + .13 * (f / 16800)) * std::sin (f * .04) * (.6 + .4 * std::sin (f * .0006)));
                    for (int c = 0; c < 2; ++c) mic.setSample (c, k, sample);
                }
                engine.processBlockForTesting (mic, mon, stream);
            }
            expect (rec.punchDone());
            studio.tick();
            waitForJob();
            expect (! rec.isRecording());
        };
        sing();
        expect (rec.capturedFrames() == 50400 && TakeLayer::load (panel->result()).size() == 3);
        auto gesture = [&] (int x1, int x2, int y)
        {
            auto event = [&] (int x)
            {
                return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                    { static_cast<float> (x), static_cast<float> (y) }, juce::ModifierKeys::leftButtonModifier,
                    1.f, 0.f, 0.f, 0.f, 0.f, panel, panel, juce::Time::getCurrentTime(),
                    { static_cast<float> (x1), static_cast<float> (y) }, juce::Time::getCurrentTime(), 1, x1 != x2);
            };
            panel->mouseDown (event (x1));
            panel->mouseDrag (event (x2));
            panel->mouseUp (event (x2));
            waitForJob();
        };
        gesture (50, 50, 235);
        expect (engine.studio().playing());
        click ("stopLayers");
        const auto last = panel->result().edit.timeline;
        gesture (640, 390, 235);
        expect (panel->result().edit.timeline != last);
        click ("undoLayer");
        expect (panel->result().edit.timeline == last);
        gesture (240, 530, 235);
        gesture (530, 760, 300);
        for (int i = 0; i < 2; ++i)
        {
            auto clips = panel->result().edit.timeline.clips (i, 16800);
            expect (clips.size() == 4 && clips[1].label == "Take 1" && clips[2].label == "Take 2");
        }
        click ("previewSeams");
        expect (engine.studio().playing());
        click ("stopLayers");
        auto screenshot = juce::SystemStats::getEnvironmentVariable ("VOXRACK_LAYER_SNAPSHOT", {});
        if (screenshot.isNotEmpty())
        {
            juce::Thread::sleep (200);
            auto image = studio.createComponentSnapshot (studio.getLocalBounds());
            juce::FileOutputStream out { juce::File (screenshot) };
            out.setPosition (0);
            out.truncate();
            expect (juce::PNGImageFormat().writeImageToStream (image, out));
        }
        beginTest ("Change a seam without stacking fades, undo and retain linked boundaries");
        auto oldComp = panel->result().edit.timeline;
        select ("blendIn", 1);
        select ("blendOut", 21);
        select ("blendCurve", 2);
        click ("updateBlend");
        waitForJob();
        for (int lane : { 0, 1 })
        {
            auto prev = oldComp.clips (lane, 16800);
            auto now = panel->result().edit.timeline.clips (lane, 16800);
            expect (now.size() == 4 && prev.size() == 4 && now[2].at == prev[2].at && now[2].length == prev[2].length
                && now[2].file != prev[2].file && now[1] == prev[1]);
        }
        click ("undoLayer");
        for (auto id : { "blendIn", "blendOut", "blendCurve" })
        {
            auto* control = dynamic_cast<juce::ComboBox*> (panel->findChildWithID (id));
            expect (control && control->getSelectedId() == (juce::String (id) == "blendCurve" ? 1 : 6), id);
        }
        expect (panel->result().edit.timeline == oldComp);
        beginTest ("Take metadata survives archive, restore, project copy and reopening");
        text ("takeName", "Chorus");
        click ("renameTake");
        click ("starTake");
        click ("archiveTake");
        auto archived = TakeLayer::load (panel->result());
        expect (archived.size() == 3 && archived[1].archived && archived[1].raw.star);
        select ("takeFilter", 3);
        click ("archiveTake");
        select ("takeFilter", 2);
        auto tags = TakeLayer::load (panel->result());
        expect (tags.size() == 3 && tags[1].raw.name == "Chorus" && ! tags[1].archived);
        auto archive = root.getChildFile ("archive");
        expect (VoxProject::copyTake (panel->result().folder, archive).wasOk());
        auto restored = StudioTake::scan (archive);
        if (restored.size() != 1) { expect (false); return; }
        auto copiedTags = TakeLayer::load (restored.front());
        expect (copiedTags.size() == 3 && copiedTags[1].raw.name == "Chorus" && copiedTags[1].raw.star && ! copiedTags[1].archived);
        auto saved = panel->result();
        click ("applyLayers");
        studio.tick();
        studio.refresh (saved.folder);
        b->onClick();
        panel = dynamic_cast<LayerPanel*> (studio.findChildWithID ("layerPanel"));
        if (! panel) { expect (false); return; }
        expect (panel->result().edit.timeline == saved.edit.timeline);
        text ("punchIn", "0.05");
        text ("punchOut", "0.15");
        dynamic_cast<juce::ComboBox*> (panel->findChildWithID ("countIn"))->setSelectedId (1, juce::dontSendNotification);
        beginTest ("Pre and post roll play available context but only A to B reaches the file");
        select ("preRoll", 1);
        select ("postRoll", 1);
        const auto clipCount = saved.folder.getNumberOfChildFiles (juce::File::findFiles, "clip_*.wav");
        click ("punchRecord");
        expect (rec.punchPosition() == -2400);
        for (int j = 0; j < 64; ++j) engine.processBlockForTesting (mic, mon, stream);
        expect (! rec.punchDone() && rec.capturedFrames() == 4800);
        sing();
        auto all = TakeLayer::load (panel->result());
        expect (all.size() == 4 && all.back().at == 2400 && all.back().length == 4800);
        auto clips = panel->result().edit.timeline.clips (0, 16800);
        expect (std::any_of (clips.begin(), clips.end(), [] (const auto& c)
        { return c.at == 2400 && c.end() == 7200 && c.label == "Take 4"; }));
        click ("leaveLayers");
        studio.tick();
        expect (! studio.busy());
        for (auto& item : StudioTake::scan (root))
            if (item.folder == saved.folder) expect (item.edit.timeline == saved.edit.timeline && TakeLayer::load (item).size() == 4);
        expectEquals (saved.folder.getNumberOfChildFiles (juce::File::findFiles, "clip_*.wav"), clipCount);
        beginTest ("Finish the current continuous pass at B and retain only full takes");
        b->onClick();
        panel = dynamic_cast<LayerPanel*> (studio.findChildWithID ("layerPanel"));
        if (! panel) { expect (false); return; }
        click ("newLayers");
        text ("punchOut", "0.025");
        select ("countIn", 1);
        auto console = engine.console().plan();
        int extra = console.add (MixPlan::mic);
        if (extra < 4) { expect (false); return; }
        console.channels[extra].name = "Second";
        console.channels[extra].armed = true;
        console.channels[extra].input = 0;
        engine.console().setPlan (console);
        auto* arm = dynamic_cast<juce::TextButton*> (panel->findChildWithID ("armExtras"));
        if (! arm) { expect (false); return; }
        arm->setToggleState (true, juce::dontSendNotification);
        select ("passes", 100);
        click ("loopRecord");
        for (int j = 0; j < 305; ++j) engine.processBlockForTesting (mic, mon, stream);
        expect (! rec.punchDone());
        click ("finishPass");
        sing();
        expect (rec.capturedFrames() == 39600 && TakeLayer::load (panel->result()).size() == 33);
        const auto& linked = panel->result();
        expect (linked.mask == (3 | (1 << extra)) && linked.titles[static_cast<size_t> (extra)] == "Second");
        expect (linked.edit.timeline.lanes.size() == 3 && linked.edit.timeline.lanes.count (extra));
        auto solo = linked;
        solo.edit.solo = 1 << extra;
        StudioReader reader;
        expect (reader.open (solo) && reader.read (mon, 0, 128) && mon.getMagnitude (0, 128) > .001f);
        click ("leaveLayers");
        studio.tick();
        studio.setLookAndFeel (nullptr);
    }
};
static LayerTests layerTests;
}
