#include "ui/SpatialPanel.h"
#include "audio/SpatialPost.h"
#include "ui/StudioComponent.h"
#include "dsp/LiveAnalysis.h"

namespace {
using namespace voxrack;
using File = juce::File;
using Buffer = juce::AudioBuffer<float>;

struct SpatialTests final : juce::UnitTest
{
    SpatialTests() : UnitTest ("Spatial audio and post", "Studio") {}
    void runTest() override
    {
        beginTest ("The studio opens a dedicated spatial post panel for native recordings");
        const auto root = File::getSpecialLocation (File::tempDirectory).getChildFile (juce::Uuid().toString());
        juce::ScopeGuard cleanup ([root] { root.deleteRecursively(); });
        auto folder = root.getChildFile ("Scene 01");
        expect (folder.createDirectory().wasOk());
        SampleData signal;
        signal.rate = 48000;
        signal.audio.setSize (1, 96000);
        for (int i = 0; i < 96000; ++i)
            signal.audio.setSample (0, i, .1f * std::sin (float (i) * juce::MathConstants<float>::twoPi / 48.f));
        expect (signal.write (folder.getChildFile (Stem::fileName (0))));
        VoxRackEngine engine;
        engine.prepareForTesting (48000, 256);
        PluginManager plugins;
        VoxRackLookAndFeel look;
        StudioComponent studio (engine, plugins, root);
        studio.setLookAndFeel (&look);
        studio.setSize (1012, 512);
        studio.refresh();
        auto* entry = dynamic_cast<juce::Button*> (studio.findChildWithID ("openSpatial"));
        expect (entry && entry->isEnabled() && entry->isVisible(), "Missing spatial post panel");
        studio.setLookAndFeel (nullptr);
        auto takes = StudioTake::scan (root);
        if (takes.empty()) { expect (false); return; }
        auto t = takes.front();
        beginTest ("Old stereo projects preserve L/R, surround routing is isolated and LFE defaults off");
        SpatialRenderer r;
        Buffer out (8, 1024);
        expect (r.open (t) && r.read (out, 0, 1024));
        expectWithinAbsoluteError (out.getMagnitude (0, 0, 1024), .1f, .00001f);
        expectWithinAbsoluteError (out.getMagnitude (1, 0, 1024), .1f, .00001f);
        for (int i = 2; i < 8; ++i) expectEquals (out.getMagnitude (i, 0, 1024), 0.f);
        auto& pos = t.edit.strips[0].spatial;
        pos.width = 0;
        pos.role = 1;
        for (int layout : { 6, 8 })
        {
            t.edit.spatial.channels = layout;
            for (int ch = 0; ch < layout; ++ch)
            {
                if (ch == 3) continue;
                pos.x = ch == 2 ? 0 : (ch % 2 ? 100 : -100);
                pos.y = ch < 3 ? 0 : ch >= 6 ? 50 : 100;
                expect (r.open (t) && r.read (out, 0, 1024));
                for (int i = 0; i < layout; ++i)
                    expectWithinAbsoluteError (out.getMagnitude (i, 0, 1024), i == ch ? .1f : 0.f, .00001f);
            }
        }
        beginTest ("Interpolated motion is sample based, independent of seeks and block boundaries");
        pos.path = { { 0, { -100, 0 } }, { 48000, { 100, 0 } } };
        expect (r.open (t) && r.read (out, 24000, 512));
        expectWithinAbsoluteError (out.getSample (2, 12), .1f, .0001f);
        expect (r.read (out, 48000, 512));
        expectWithinAbsoluteError (out.getSample (1, 12), .1f, .0001f);
        pos.lfe = 0;
        expect (r.open (t) && r.read (out, 0, 1024));
        expectGreaterThan (out.getMagnitude (3, 0, 1024), .0001f);
        expectLessThan (out.getMagnitude (3, 512, 512), .003f);
        beginTest ("Spatial mix, keyframes, roles and broadcast origin survive save, reject invalid data");
        t.edit.spatial.originSeconds = 3600;
        t.edit.spatial.target = -23;
        expect (t.save());
        auto saved = StudioTake::scan (root).front();
        expect (! saved.invalidTimeline && saved.edit.spatial == t.edit.spatial && saved.edit.strips.at (0).spatial == pos);
        auto bad = pos.encode();
        bad.getDynamicObject()->setProperty ("x", 101);
        SpatialTrack invalid;
        expect (! invalid.decode (bad));
        beginTest ("Surround loudness ignores LFE while true peak includes it");
        LiveAnalysis meter;
        auto measure = [&] (int channel)
        {
            meter.prepare (48000);
            Buffer b (8, 48000);
            b.clear();
            b.copyFrom (channel, 0, signal.audio, 0, 0, 48000);
            meter.measureSurround (b);
            return meter.integrated();
        };
        const auto centre = measure (2);
        expectWithinAbsoluteError (centre, -23.f, .15f);
        expectWithinAbsoluteError (measure (6), centre + 1.49f, .02f);
        expectEquals (measure (3), -100.f);
        expectWithinAbsoluteError (meter.truePeak(), -20.f, .1f);

        beginTest ("Headphone preview delays the far ear, stereo fold-down preserves side separation");
        pos.path.clear();
        pos.x = -100;
        pos.y = 100;
        pos.lfe = -60;
        expect (r.open (t) && r.preview (out, 0, 1024));
        expectGreaterThan (out.getMagnitude (0, 0, 10), .001f);
        expectEquals (out.getMagnitude (1, 0, 10), 0.f);
        expectGreaterThan (out.getMagnitude (1, 128, 512), .001f);
        expect (r.open (t, SpatialMonitor::stereo) && r.preview (out, 0, 1024));
        expectWithinAbsoluteError (out.getMagnitude (0, 0, 1024), .05f, .00001f);
        expectEquals (out.getMagnitude (1, 0, 1024), 0.f);

        beginTest ("Print synchronized 24-bit 5.1 and 7.1 BWF deliveries and reconstruct the mix");
        pos.x = pos.y = 0;
        for (int i = 0; i < 2; ++i)
        {
            const int id = t.edit.addTrack (i == 0 ? "Music" : "Footsteps");
            auto& p = t.edit.strips.at (id).spatial;
            p.width = 0;
            p.role = i+2;
            p.x = i == 0 ? -100 : 100;
            p.y = i == 0 ? 0 : 100;
            StudioClip clip;
            clip.file = "clip_" + juce::Uuid().toString() + ".wav";
            clip.length = 96000;
            expect (signal.write (folder.getChildFile (clip.file)));
            t.edit.timeline.lanes[id] = { clip };
        }
        t.apply (t.edit);
        const auto snapshot = juce::SystemStats::getEnvironmentVariable ("VOXRACK_SPATIAL_SNAPSHOT", {});
        for (const int layout : { 6, 8 })
        {
            t.edit.spatial.channels = layout;
            auto dir = root.getChildFile (layout == 6 ? "Surround51" : "Surround71");
            SpatialJob job;
            const auto result = job.deliver (t, dir, 12000, 84123);
            expect (result.wasOk(), result.getErrorMessage());
            if (! result.wasOk()) continue;
            expectWithinAbsoluteError (job.lufs, -23.f, .12f);
            expectLessThan (job.peak, -.99f);
            auto report = juce::JSON::parse (dir.getChildFile ("post.json"));
            expectEquals (int (report["channels"]), layout);
            expectEquals (int (report["frames"]), 72123);
            expectEquals (int (report["files"].size()), 7);
            Buffer sum (layout, 512), me (layout, 512);
            sum.clear();
            me.clear();
            for (auto name : { "Mix", "ME", "DX", "MX", "FX", "Stereo", "Headphones" })
            {
                auto input = dir.getChildFile (juce::String (name) + ".wav").createInputStream();
                if (! input) { expect (false, name); continue; }
                juce::WavAudioFormat wav;
                std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (input.release(), true));
                if (! reader) { expect (false, name); continue; }
                const juce::String bus (name);
                expectEquals (int (reader->bitsPerSample), 24);
                expectEquals (reader->lengthInSamples, Frame (72123));
                expectEquals (reader->metadataValues.getValue (juce::WavAudioFormat::bwavTimeReference, {}).getLargeIntValue(),
                              Frame (3600 * 48000 + 12000));
                if (bus == "Stereo" || bus == "Headphones") { expectEquals (int (reader->numChannels), 2); continue; }
                expectEquals (int (reader->numChannels), layout);
                expectEquals (reader->metadataValues.getValue ("ChannelMask", {}).getIntValue(), layout == 6 ? 63 : 1599);
                expect (reader->read (out.getArrayOfWritePointers(), layout, 0, 512));
                if (bus == "ME") expectEquals (out.getMagnitude (2, 0, 512), 0.f);
                if (bus == "DX") expectGreaterThan (out.getMagnitude (2, 0, 512), .01f);
                for (int ch = 0; ch < layout; ++ch)
                {
                    if (bus != "ME") sum.addFrom (ch, 0, out, ch, 0, 512, bus == "Mix" ? 1.f : -1.f);
                    if (bus != "Mix" && bus != "DX") me.addFrom (ch, 0, out, ch, 0, 512, bus == "ME" ? 1.f : -1.f);
                }
            }
            expectLessThan (sum.getMagnitude (0, 512), .000001f);
            expectLessThan (me.getMagnitude (0, 512), .000001f);
            if (snapshot.isNotEmpty()) expect (dir.copyDirectoryTo (File (snapshot).getSiblingFile ("v35-" + dir.getFileName())));
            SpatialJob duplicate;
            expect (duplicate.deliver (t, dir, 0, 48000).failed());
        }
        beginTest ("An isolated transient caps common gain without limiting individual buses");
        {
            auto transient = t;
            transient.edit.spatial.target = -10;
            transient.edit.spatial.ceiling = -3;
            transient.edit.solo = 1;
            transient.edit.strips[0].spatial = {};
            SampleData click;
            click.rate = 48000;
            click.audio.setSize (1, 48000);
            click.audio.clear();
            click.audio.setSample (0, 3200, .94f);
            StudioClip clip;
            clip.length = 48000;
            clip.file = "clip_" + juce::Uuid().toString() + ".wav";
            expect (click.write (folder.getChildFile (clip.file)));
            transient.edit.timeline.lanes[0] = { clip };
            SpatialJob limited;
            expect (limited.deliver (transient, root.getChildFile ("Peak"), 0, 48000).wasOk());
            expectWithinAbsoluteError (limited.peak, -3.05f, .01f);
            expectLessThan (limited.lufs, -11.f);
        }
        beginTest ("Empty and cancelled deliveries do not publish partial files");
        SpatialJob stopped, silent;
        stopped.cancel = true;
        const auto destination = root.getChildFile ("Cancel");
        expect (stopped.deliver (t, destination, 0, 48000).failed() && ! destination.exists());
        auto muted = t;
        muted.edit.mute = muted.mask;
        expect (silent.deliver (muted, destination, 0, 48000).failed() && ! destination.exists());

        beginTest ("Position by dragging, automate, audition, print, apply and undo");
        t.edit.strips.at (0).spatial.path = { { 0, { -85, 90 } }, { 36000, { -36, 20 } }, { 84000, { 88, 68 } } };
        expect (t.save());
        studio.setLookAndFeel (&look);
        studio.refresh (folder);
        if (! entry) return;
        entry->onClick();
        auto* panel = dynamic_cast<SpatialPanel*> (studio.findChildWithID ("spatialPanel"));
        if (! panel) { expect (false); return; }
        for (auto size : { juce::Point<int> (950, 460), juce::Point<int> (1440, 780), juce::Point<int> (1012, 512) })
        {
            panel->setSize (size.x, size.y);
            for (auto* c : panel->getChildren())
            {
                expect (panel->getLocalBounds().contains (c->getBounds()) && c->getHeight() >= 22, c->getComponentID());
                for (auto* other : panel->getChildren())
                    if (c != other && c->getBounds().intersects (other->getBounds()))
                        expect (false, "Overlapping controls: " + c->getComponentID() + " " + other->getComponentID());
            }
        }
        auto click = [&] (const char* id)
        {
            auto* b = dynamic_cast<juce::Button*> (panel->findChildWithID (id));
            expect (b && b->isEnabled(), id);
            if (b && b->isEnabled()) b->onClick();
        };
        auto event = [&] (int a, int b)
        {
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                { float (a), float (b) }, juce::ModifierKeys::leftButtonModifier, 1.f, 0.f, 0.f, 0.f, 0.f,
                panel, panel, juce::Time::getCurrentTime(), { float (a), float (b) }, juce::Time::getCurrentTime(), 1, true);
        };
        panel->mouseDown (event (500, 211));
        panel->mouseDrag (event (575, 255));
        panel->mouseUp (event (575, 255));
        const auto& path = panel->result().edit.strips.at (0).spatial.path;
        expect (path.at (0).first > 0 && path.at (0).second > 0);
        click ("deleteSpatialKey");
        expectEquals (int (path.size()), 2);
        click ("addSpatialKey");
        expectEquals (int (path.size()), 3);
        click ("playSpatial");
        expect (engine.studio().playing());
        click ("playSpatial");
        expect (! engine.studio().playing());
        panel->mouseDown (event (366, 282));
        panel->mouseUp (event (366, 282));
        auto committed = path;
        if (snapshot.isNotEmpty())
        {
            juce::FileOutputStream stream { File (snapshot) };
            stream.setPosition (0);
            stream.truncate();
            expect (juce::PNGImageFormat().writeImageToStream (panel->createComponentSnapshot (panel->getLocalBounds()), stream));
        }
        panel->deliverTo (root);
        expect (panel->busy());
        for (int i = 0; i < 2000 && panel->busy(); ++i) { juce::Thread::sleep (10); studio.tick(); }
        expect (panel->output().getChildFile ("post.json").existsAsFile());
        click ("applySpatial");
        studio.tick();
        expect (! studio.busy());
        expect (StudioTake::scan (root).front().edit.strips.at (0).spatial.path == committed);
        studio.keyPressed (juce::KeyPress ('Z', juce::ModifierKeys::commandModifier, 0));
        expect (StudioTake::scan (root).front().edit.strips.at (0).spatial.path == t.edit.strips.at (0).spatial.path);
        studio.setLookAndFeel (nullptr);
    }
};
static SpatialTests spatialTests;
}
