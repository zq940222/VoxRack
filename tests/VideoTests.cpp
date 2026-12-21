#include "ui/StudioComponent.h"
#include "ui/VideoPanel.h"
#include "ui/SpatialPanel.h"
#include "state/VoxProject.h"

namespace {
using namespace voxrack;
using File = juce::File;
using Str = juce::String;

struct VideoTests final : juce::UnitTest
{
    VideoTests() : UnitTest ("Video and dubbing", "Studio") {}
    void runTest() override
    {
        beginTest ("Fractional rates use absolute sample boundaries without accumulated drift");
        VideoTrack video;
        video.id = juce::Uuid().toString();
        video.num = 30000;
        video.den = 1001;
        video.at = 12345;
        video.frames = video.last = 48000;
        expect (video.valid());
        for (const double rate : { 44100., 48000., 96000. })
            for (int i : { 0, 1, 9, 201, 30000, 47999 })
            {
                const auto pos = video.sample (i, rate);
                expectEquals (pos, video.at + std::llround (i * rate * 1001. / 30000.));
                expectEquals (video.frame (pos, rate), i);
                expectEquals (video.frame (pos - 1, rate), i-1);
            }
        expectEquals (video.frame (video.sample (video.frames, 48000), 48000), video.frames);
        auto json = juce::JSON::parse (juce::JSON::toString (video.encode()));
        expect (VideoTrack::decode (json) == video);
        json.getDynamicObject()->setProperty ("id", "../movie");
        expect (! VideoTrack::decode (json));
        json = video.encode();
        json.getDynamicObject()->setProperty ("den", 0);
        expect (! VideoTrack::decode (json));
        json = video.encode();
        json.getDynamicObject()->setProperty ("last", 0);
        expect (! VideoTrack::decode (json));


        auto root = File::getSpecialLocation (File::tempDirectory).getChildFile (juce::Uuid().toString());
        juce::ScopeGuard cleanup ([root] { root.deleteRecursively(); });
        auto mocks = root.getChildFile ("Mock");
        {
            auto folder = mocks.getChildFile ("Session");
            expect (folder.createDirectory().wasOk());
            StudioTake t;
            t.rate = 48000;
            t.folder = folder;
            t.frames = t.edit.end = 144144;
            auto& v = t.edit.video.emplace();
            v.id = juce::Uuid().toString();
            v.hasAudio = true;
            v.num = 30000;
            v.den = 1001;
            v.frames = v.last = 90;
            SampleData guide;
            guide.rate = 48000;
            guide.audio.setSize (2, int (t.frames));
            for (int ch = 0; ch < 2; ++ch) std::fill_n (guide.audio.getWritePointer (ch), int (t.frames), .125f);
            expect (guide.write (folder.getChildFile (v.guide())));
            int id = t.edit.addTrack ("Reference");
            StudioClip clip;
            clip.file = v.guide();
            clip.length = t.frames;
            t.edit.timeline.lanes[id] = { clip };
            t.apply (t.edit);
            expect (t.save());
            testDubbing (t, mocks, false);
            beginTest ("Invalid video references must be rejected while legacy projects stay readable");
            auto meta = juce::JSON::parse (folder.getChildFile ("studio.json"));
            meta.getDynamicObject()->setProperty ("video", juce::JSON::parse (R"({"id":"../outside","frames":-1})"));
            auto broken = mocks.getChildFile ("Invalid");
            expect (broken.createDirectory().wasOk() && broken.getChildFile ("studio.json").replaceWithText (juce::JSON::toString (meta)));
            auto candidates = StudioTake::scan (mocks);
            expect (std::none_of (candidates.begin(), candidates.end(), [&] (const auto& candidate) { return candidate.folder == broken && ! candidate.invalidTimeline; }),
                    "Malformed video track ignored");
            broken.deleteRecursively();
        }
        if (juce::SystemStats::getEnvironmentVariable ("VOXRACK_TEST_VIDEO", {}) != "1") return;
        beginTest ("Import actual MOV and MP4, index colour frames, resample reference and remux an exact selection");
        auto folder = root.getChildFile ("Takes").getChildFile ("Scene");
        expect (folder.createDirectory().wasOk());
        auto input = root.getChildFile (juce::String::fromUTF8 ("测试 视频.mp4"));
        auto ff = VideoTrack::tool ("ffmpeg");
        if (! ff.existsAsFile()) { expect (false, "ffmpeg not found"); return; }
        juce::ChildProcess process;
        auto make = [&] (const File& file, bool silent, bool delayed = false)
        {
            juce::StringArray args { ff.getFullPathName(), "-nostdin", "-v", "error", "-f", "lavfi",
                "-i", "testsrc2=size=640x360:rate=30000/1001:duration=3" };
            if (delayed) args.addArray ({ "-itsoffset", "0.2" });
            if (! silent) args.addArray ({ "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=44100:duration=3", "-c:a", "aac" });
            args.addArray ({ "-c:v", "libx264", "-pix_fmt", "yuv420p", file.getFullPathName() });
            return process.start (args) && process.waitForProcessToFinish (30000) && ! process.getExitCode();
        };
        expect (make (input, false));
        beginTest ("Empty library imports and cancelling a draft removes only the created assets");
        {
            auto blank = root.getChildFile ("New");
            VoxRackEngine engine;
            engine.prepareForTesting (48000, 256);
            PluginManager plugins;
            StudioComponent studio (engine, plugins, blank);
            studio.setSize (1012, 512);
            studio.refresh();
            auto* open = dynamic_cast<juce::Button*> (studio.findChildWithID ("openVideo"));
            if (! open || ! open->isEnabled()) { expect (false, "Video tool unavailable"); return; }
            open->onClick();
            auto* panel = dynamic_cast<VideoPanel*> (studio.findChildWithID ("videoPanel"));
            if (! panel) { expect (false); return; }
            panel->loadMovie (input);
            for (int i = 0; i < 6000 && panel->busy(); ++i) { juce::Thread::sleep (5); studio.tick(); }
            expect (panel->result().edit.video.has_value());
            auto dir = panel->result().folder;
            expect (dir.isDirectory());
            panel->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
            studio.tick();
            expect (! studio.busy() && ! dir.exists() && input.existsAsFile());
        }
        beginTest ("Video media are portable, and silent sources retain a playback clock");
        StudioJob job;
        StudioTake take;
        take.folder = folder;
        take.rate = 48000;
        auto imported = job.importVideo (take, input, 24000);
        expect (imported.wasOk(), imported.getErrorMessage());
        if (imported.failed()) return;
        const auto v = *take.edit.video;
        expect (v.hasAudio && v.frames == 90 && v.num == 30000 && v.den == 1001);
        expectEquals (take.frames, Frame (168144));
        expect (VideoTrack::place (take, 12000));
        int lane = v.guideLane (take.edit);
        expect (lane >= StudioLane::firstTrack);
        if (lane < 0) return;
        expectEquals (take.edit.timeline.lanes.at (lane).front().at, Frame (12000));
        VideoFrames pictures;
        expect (pictures.open (take.folder, v));
        auto first = pictures.read (0), last = pictures.read (89);
        expect (first.isValid() && last.isValid() && first.getWidth() == 512 && pictures.read (90).isNull());
        pictures.close();
        StudioReader reader;
        juce::AudioBuffer<float> block (2, 24000);
        expect (reader.open (take) && reader.read (block, 0, 24000));
        expectEquals (block.getMagnitude (0, 12000), 0.f);
        expectGreaterThan (block.getMagnitude (12000, 12000), .03f);
        take.edit.video->first = 12;
        take.edit.video->last = 62;
        expect (take.save());
        auto library = root.getChildFile ("Copy");
        expect (VoxProject::copyTake (folder, library).wasOk());
        reader = StudioReader();
        expect (input.deleteFile() && folder.deleteRecursively());
        auto takes = StudioTake::scan (library);
        if (takes.empty()) { expect (false); return; }
        expect (takes.front().edit.video == take.edit.video);
        take = takes.front();
        beginTest ("Post-production preview follows the copied picture and fractional frame boundaries");
        {
            StudioTransport transport;
            transport.prepare (take.rate);
            SpatialPanel post (transport, take, lane, take.edit.video->sample (17, take.rate), 0, take.frames, false);
            post.setSize (1012, 512);
            expect (post.hasPicture());
            expectEquals (post.pictureFrame(), 17);
            for (int step = 0; step < 20; ++step) post.keyPressed (juce::KeyPress (juce::KeyPress::rightKey));
            expectEquals (post.pictureFrame(), 37);
            expect (post.hasPicture());
        }
        auto target = root.getChildFile ("result.mp4");
        auto exported = job.exportVideo (take, target);
        expect (exported.wasOk(), exported.getErrorMessage());
        StudioTake check;
        check.folder = root;
        check.rate = 44100;
        expect (job.importVideo (check, target, 0).wasOk());
        expect (check.edit.video && check.edit.video->frames == 50 && check.edit.video->hasAudio);
        auto original = target.getSize();
        job.cancel = true;
        expect (job.exportVideo (take, target).failed() && target.getSize() == original);
        job.cancel = false;
        auto silent = root.getChildFile ("silent.mov");
        expect (make (silent, true));
        expect (job.importVideo (check, silent, 0).wasOk());
        expect (check.edit.video && ! check.edit.video->hasAudio && check.edit.strips.size() == 1);
        expect (reader.open (check) && reader.read (block, 0, 24000));
        expectEquals (block.getMagnitude (0, 24000), 0.f);
        beginTest ("Original soundtrack keeps a nonzero audio timestamp relative to picture");
        auto delayed = root.getChildFile ("lag.mp4");
        expect (make (delayed, false, true));
        auto lag = job.importVideo (check, delayed, 0);
        expect (lag.wasOk(), lag.getErrorMessage());
        expect (reader.open (check) && reader.read (block, 0, 24000));
        expectLessThan (block.getMagnitude (0, 6600), .001f);
        expectGreaterThan (block.getMagnitude (10100, 11000), .03f);
        testDubbing (take, library, true);
    }
    void testDubbing (StudioTake take, const File& library, bool snapshot)
    {
        beginTest ("Frame stepping, pre-roll, guide isolation, sample-accurate recording and trim edits");
        VoxRackEngine engine;
        engine.prepareForTesting (48000, 256);
        PluginManager plugins;
        VoxRackLookAndFeel look;
        StudioComponent studio (engine, plugins, library);
        studio.setSize (1012, 512);
        studio.setLookAndFeel (&look);
        studio.refresh (take.folder);
        auto click = [&] (juce::Component& parent, const char* id)
        {
            auto* button = dynamic_cast<juce::Button*> (parent.findChildWithID (id));
            expect (button && button->isEnabled() && button->isVisible(), id);
            if (button && button->isEnabled()) button->onClick();
        };
        click (studio, "openVideo");
        auto* panel = dynamic_cast<VideoPanel*> (studio.findChildWithID ("videoPanel"));
        if (! panel || ! panel->result().edit.video) { expect (false); return; }
        auto settle = [&]
        {
            for (int i = 0; i < 6000 && panel->busy(); ++i) { juce::Thread::sleep (5); studio.tick(); }
            expect (! panel->busy());
        };
        for (auto* c : panel->getChildren())
        {
            expect (panel->getLocalBounds().contains (c->getBounds()) && c->getHeight() >= 22, c->getComponentID());
            for (auto* other : panel->getChildren())
                if (c != other && c->getBounds().intersects (other->getBounds()))
                    expect (false, "Overlapping controls " + c->getComponentID() + "/" + other->getComponentID());
        }
        click (*panel, "videoAll");
        click (*panel, "videoOut");
        auto* loop = dynamic_cast<juce::Button*> (panel->findChildWithID ("loopVideo"));
        if (! loop) { expect (false); return; }
        loop->setToggleState (true, juce::dontSendNotification);
        click (*panel, "playVideo");
        juce::AudioBuffer<float> chunk (2, 4096);
        std::vector<float> unity (4096, 1.f);
        engine.studio().monitor (chunk, unity.data(), 1.f);
        studio.tick();
        const auto& one = *panel->result().edit.video;
        expectEquals (panel->currentFrame(), 0);
        expectEquals (engine.studio().position(), one.at + 4096 % (one.sample (1, take.rate)-one.at));
        click (*panel, "stopDub");
        loop->setToggleState (false, juce::dontSendNotification);
        click (*panel, "videoAll");
        click (*panel, "nextFrame");
        expectEquals (panel->currentFrame(), 1);
        click (*panel, "prevFrame");
        expectEquals (panel->currentFrame(), 0);
        for (int i = 0; i < 12; ++i) panel->keyPressed (juce::KeyPress (juce::KeyPress::rightKey));
        click (*panel, "videoIn");
        for (int i = 0; i < 37; ++i) panel->keyPressed (juce::KeyPress (juce::KeyPress::rightKey));
        click (*panel, "videoOut");
        const auto v = *panel->result().edit.video;
        expect (v.first == 12 && v.last == 50);
        auto start = v.sample (v.first, take.rate), stop = v.sample (v.last, take.rate);
        click (*panel, "playVideo");
        expect (engine.studio().playing());
        float trim[256];
        std::fill_n (trim, 256, 1.f);
        juce::AudioBuffer<float> block (2, 256), cue (2, 256);
        for (int i = 0; i < 25; ++i) engine.studio().monitor (block, trim, 1);
        studio.tick();
        expectEquals (panel->currentFrame(), v.frame (start+6400, take.rate));
        click (*panel, "stopDub");
        click (*panel, "muteMovie");
        click (*panel, "playVideo");
        expect (engine.studio().playing(), "Muted video must continue to play without other tracks");
        if (engine.studio().playing())
        {
            engine.studio().monitor (block, trim, 1);
            expectEquals (block.getMagnitude (0, 256), 0.f);
            click (*panel, "stopDub");
        }
        click (*panel, "muteMovie");
        click (*panel, "recordDub");
        settle();
        click (*panel, "stopDub");
        expect (panel->result().edit.strips.size() == 1 && ! engine.getRecorder().isRecording(),
                "Cancelling pre-roll must leave the timeline untouched");
        click (*panel, "recordDub");
        settle();
        auto& rec = engine.getRecorder();
        expect (rec.isRecording() && rec.punchPosition() == -48000);
        if (! rec.isRecording()) return;
        float heard = 0.f;
        for (int i = 0; i < 600 && ! rec.punchDone(); ++i)
        {
            const Frame before = rec.punchPosition();
            block.clear();
            cue.clear();
            for (int j = 0; j < 256; ++j)
                if (before+j >= 7 && before+j < 7807)
                    for (int ch = 0; ch < 2; ++ch) block.setSample (ch, j, .25f * float (std::cos (double (before+j-7) * .08639379797)));
            rec.pushAudioBlock (block, block, block, 5, {}, 7, &cue);
            heard = std::max (heard, cue.getMagnitude (0, 256));
            if (i == 280)
            {
                studio.tick();
                expectEquals (panel->currentFrame(), v.frame (start + rec.punchPosition(), take.rate));
            }
        }
        expectGreaterThan (heard, .02f);
        expect (rec.punchDone());
        studio.tick();
        settle();
        expect (! rec.isRecording());
        const auto& draft = panel->result();
        const int lane = StudioLane::firstTrack + 1;
        if (! draft.edit.timeline.lanes.contains (lane)) { expect (false, "Missing recorded dub"); return; }
        expectEquals (draft.edit.strips.at (lane).name, juce::String::fromUTF8 ("配音 1"));
        const auto clip = draft.edit.timeline.lanes.at (lane).front();
        expectEquals (clip.at, start);
        expectEquals (clip.end(), stop);
        auto isolated = draft;
        isolated.edit.solo = 1 << lane;
        StudioReader reader;
        expect (reader.open (isolated) && reader.read (block, start, 256));
        expectWithinAbsoluteError (block.getSample (0, 0), .25f, .00001f);
        expect (reader.read (block, start+8000, 256));
        expectEquals (block.getMagnitude (0, 256), 0.f, "Reference audio must not leak into the dry recording");
        click (*panel, "dubRight");
        expectEquals (draft.edit.timeline.lanes.at (lane).front().at, start+48);
        click (*panel, "dubLater");
        expectEquals (draft.edit.timeline.lanes.at (lane).front().at, start+48+v.sample (1, take.rate)-v.at);
        for (int i = 1; i < 24; ++i) click (*panel, "dubLater");
        expectEquals (draft.edit.timeline.lanes.at (lane).front().at, v.sample (v.first+24, take.rate)+48,
                      "Frame nudges must not accumulate fractional rounding errors");
        for (int i = 1; i < 24; ++i) click (*panel, "dubEarlier");
        expectEquals (draft.edit.timeline.lanes.at (lane).front().at, v.sample (v.first+1, take.rate)+48);
        if (snapshot)
        {
            beginTest ("Export the nudged dub alone and check its onset after AAC decoding");
            click (*panel, "muteMovie");
            auto mp4 = library.getSiblingFile ("dub.mp4");
            panel->exportMovie (mp4);
            settle();
            expect (mp4.existsAsFile());
            StudioJob verify;
            StudioTake roundTrip;
            roundTrip.folder = library;
            roundTrip.rate = 48000;
            auto check = verify.importVideo (roundTrip, mp4, 0);
            expect (check.wasOk(), check.getErrorMessage());
            if (check.wasOk())
            {
                expectEquals (roundTrip.edit.video->frames, v.last-v.first);
                StudioReader decoded;
                expect (decoded.open (roundTrip));
                expect (decoded.read (block, 0, 256));
                expectLessThan (block.getMagnitude (0, 256), .005f);
                expect (decoded.read (block, 1700, 256));
                expectGreaterThan (block.getMagnitude (0, 256), .12f);
                expect (decoded.read (block, 25000, 256));
                expectLessThan (block.getMagnitude (0, 256), .005f);
            }
            click (*panel, "muteMovie");
        }
        click (*panel, "resetDub");
        expectEquals (draft.edit.timeline.lanes.at (lane).front().at, start);
        click (*panel, "muteMovie");
        expect ((draft.edit.mute & (1 << v.guideLane (draft.edit))) != 0);
        auto path = juce::SystemStats::getEnvironmentVariable ("VOXRACK_VIDEO_SNAPSHOT", {});
        if (snapshot && path.isNotEmpty())
        {
            juce::FileOutputStream out { File (path) };
            out.setPosition (0);
            out.truncate();
            expect (juce::PNGImageFormat().writeImageToStream (panel->createComponentSnapshot (panel->getLocalBounds()), out));
        }
        if (snapshot)
        {
            panel->loadVoice (take.folder.getChildFile (v.guide()));
            settle();
            expectEquals (int (draft.edit.strips.size()), 3);
            const auto& imported = draft.edit.timeline.lanes.at (lane + 1).front();
            expect (imported.at == start && imported.end() == stop);
        }
        click (*panel, "saveVideo");
        studio.tick();
        expect (! studio.busy());
        auto list = StudioTake::scan (library);
        expect (! list.empty() && list.front().edit.video == v && list.front().edit.strips.contains (lane));
        studio.setLookAndFeel (nullptr);
    }
};
static VideoTests videoTests;
}
