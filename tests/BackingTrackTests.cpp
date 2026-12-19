#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include "audio/BackingTrackPlayer.h"
#include "state/ReleaseSupport.h"
#include "ui/LiveDesk.h"
#include "ui/ChannelStripComponents.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <thread>

namespace {

constexpr double kDeviceSampleRate = 48000.0;
constexpr int kBlockSize = 256;

bool writeTestWavFile (const juce::File& file,
                       double sampleRate,
                       int numChannels,
                       double durationSeconds,
                       double freqHz,
                       float amplitude)
{
    if (file.existsAsFile())
        file.deleteFile();

    std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
    if (stream == nullptr)
        return false;

    const auto channelSet = (numChannels == 1)
                                ? juce::AudioChannelSet::mono()
                                : juce::AudioChannelSet::stereo();

    juce::WavAudioFormat wavFormat;
    const auto options = juce::AudioFormatWriterOptions{}
                             .withSampleRate (sampleRate)
                             .withChannelLayout (channelSet)
                             .withBitsPerSample (24);

    auto writer = wavFormat.createWriterFor (stream, options);
    if (writer == nullptr)
        return false;

    const int numSamples = static_cast<int> (std::llround (sampleRate * durationSeconds));
    juce::AudioBuffer<float> buffer (numChannels, numSamples);
    const double phaseInc = juce::MathConstants<double>::twoPi * freqHz / sampleRate;

    for (int i = 0; i < numSamples; ++i)
    {
        const float sample = (freqHz <= 0.0) ? amplitude : amplitude * static_cast<float> (std::sin (phaseInc * static_cast<double> (i)));
        for (int ch = 0; ch < numChannels; ++ch)
            buffer.setSample (ch, i, sample);
    }

    return writer->writeFromAudioSampleBuffer (buffer, 0, numSamples);
}

class BackingTrackTests final : public juce::UnitTest
{
public:
    BackingTrackTests()
        : juce::UnitTest ("BackingTrackTests", "Audio")
    {
    }

    void runTest() override
    {
        testTransitions();
        testLiveDesk();
        testStage();
        testSetlistPlayback();
        testHomeTransport();
        testLoadPlayPauseStopAndLength();
        testLoopingPastTrackBoundary();
        testHotSwapLoadWhilePlaying();
        testMonoToStereoAndResampling();
        testUnpreparedUnloadSeekAndInvalidFile();
        testConcurrentRenderAndReleaseSafety();
    }

private:
    static juce::File makeTempDir (const juce::String& suffix)
    {
        auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                       .getChildFile ("VoxRackBackingTrackTests_" + suffix + "_" + juce::Uuid().toString());
        dir.createDirectory();
        return dir;
    }

    void testHomeTransport()
    {
        using namespace voxrack;
        beginTest ("Home waveform only seeks loaded media and stays in sync with transport");
        juce::TemporaryFile track (".wav");
        expect (writeTestWavFile (track.getFile(), 48000, 1, 2, 440, 0.3f));
        VoxRackEngine engine;
        engine.prepareForTesting (48000, 256);
        BgmChannelStrip strip (engine);
        strip.setSize (255, 336);
        strip.syncFromEngine();
        auto* seek = dynamic_cast<juce::Slider*> (strip.findChildWithID ("backingPosition"));
        expect (seek != nullptr);
        if (seek == nullptr) return;
        expect (! seek->isEnabled());
        StageComponent stage (engine);
        stage.onSync = [&] { strip.syncFromEngine(); };
        strip.onSeek = [&] (double seconds) { stage.seek (seconds); };
        stage.onWaveform = [&] (const auto& bins) { strip.setWaveform (bins); };
        stage.importTrack (track.getFile());
        expect (seek->isEnabled() && seek->getHeight() >= 30);
        auto& player = engine.getBackingTrackPlayer();
        seek->setValue (0.25, juce::sendNotificationSync);
        expectWithinAbsoluteError (player.getPositionSeconds(), 0.5, 0.001);
        player.setPositionSeconds (1.5);
        strip.updateRealtime (-18, 0);
        expectWithinAbsoluteError (seek->getValue(), 0.75, 0.001);

        beginTest ("Stage seeks only when the left click starts and ends on its waveform");
        stage.setSize (1012, 572);
        auto release = [&] (int modifiers, float startY)
        {
            const juce::Point<float> end { 638, 150 };
            stage.mouseUp ({ juce::Desktop::getInstance().getMainMouseSource(), end,
                             juce::ModifierKeys (modifiers), 1, 0, 0, 0, 0, &stage, &stage,
                             {}, { end.x, startY }, {}, 1, false });
        };
        release (juce::ModifierKeys::rightButtonModifier, 150);
        release (juce::ModifierKeys::leftButtonModifier, 50);
        expectWithinAbsoluteError (player.getPositionSeconds(), 1.5, 0.001);
        release (juce::ModifierKeys::leftButtonModifier, 150);
        expectWithinAbsoluteError (player.getPositionSeconds(), 1.0, 0.01);

        beginTest ("Rack seeks outside A-B leave the loop and keep the song's markers");
        auto& options = stage.songs().active()->options;
        options = { 0, 1, 0.5, 1.0, true };
        expect (player.configure (options));
        player.play();
        seek->setValue (0.375, juce::sendNotificationSync);
        expectWithinAbsoluteError (player.getPositionSeconds(), 0.75, 0.001);
        expect (player.options().ab);
        player.stop();
        expect (player.options().ab);
        expectWithinAbsoluteError (player.getPositionSeconds(), 0.5, 0.001);
        player.play();
        seek->setValue (0.8, juce::sendNotificationSync);
        stage.tick();
        expectWithinAbsoluteError (player.getPositionSeconds(), 1.6, 0.001);
        expect (player.isPlaying() && ! player.options().ab && ! options.ab);
        expectWithinAbsoluteError (options.a, 0.5, 0.001);
        expectWithinAbsoluteError (options.b, 1.0, 0.001);
        player.unload();
        strip.syncFromEngine();
        expect (! seek->isEnabled());
    }

    void testTransitions()
    {
        using namespace voxrack;
        beginTest ("Gapless handover within a callback, linear overlap and manual switch");
        juce::TemporaryFile one (".wav"), two (".wav"), three (".wav"), missing (".wav");
        expect (writeTestWavFile (one.getFile(), 48000, 1, .1, 0, .25f));
        expect (writeTestWavFile (two.getFile(), 48000, 2, .2, 0, .5f));
        expect (writeTestWavFile (three.getFile(), 44100, 1, .05, 0, .125f));
        BackingParts a { { one.getFile().getFullPathName() } }, b { { two.getFile().getFullPathName() } };
        BackingTrackPlayer player;
        player.prepare (48000, 256);
        juce::AudioBuffer<float> out (2, 5100);
        auto check = [&] (int ch, int i, float value)
        { expectWithinAbsoluteError (out.getSample (ch, i), value, .0005f, "sample " + juce::String (i)); };
        expect (player.loadParts (a, {}, false));
        expect (player.queue (b, {}, false, 0, 0, false));
        expect (! player.queue ({ { missing.getFile().getFullPathName() } }, {}, false, 0, 1, true));
        player.play();
        player.renderNextBlock (out);
        check (0, 4799, .25f);
        check (1, 4800, .50f);
        expect (player.takeTransition() && ! player.takeTransition() && ! player.takeFinished());
        expectEquals (player.getTrackPath(), b.front().path);
        expectWithinAbsoluteError (player.getPositionSeconds(), 300./48000, .000001);
        expect (player.loadParts (a, {}, false));
        expect (player.queue (b, {}, false, 0, .02, false));
        player.play();
        player.renderNextBlock (out);
        check (0, 3839, .25f);
        check (0, 4319, .375f);
        check (0, 4799, .50f);
        check (0, 4800, .50f);
        expect (player.takeTransition());
        expectWithinAbsoluteError (player.getPositionSeconds(), 1260./48000, .000001);
        expect (player.loadParts (a, {}, true));
        expect (! player.queue (b, {}, false, 0, 0, false));
        expect (player.queue (b, {}, false, 0, .01, true));
        player.play();
        player.renderNextBlock (out);
        check (1, 239, .375f);
        check (1, 479, .5f);
        expect (player.takeTransition() && ! player.isLooping());
        expect (player.queue (a, {}, false, 0, 0, true));
        player.cancelQueue();
        expect (! player.queued() && player.getTrackPath() == b.front().path);
        expect (player.queue (a, {}, false, -6.0206, 0, false));
        expect (player.triggerQueued());
        player.renderNextBlock (out);
        check (0, 0, .125f);
        expect (player.takeTransition() && player.takeFinished());
        player.setTrimDb (0);
        expect (player.loadParts (a, { 0, 1, .02, .08, true }, false));
        expect (! player.queue (b, {}, false, 0, 0, false));
        player.play();
        player.renderNextBlock (out);
        expect (player.isPlaying() && ! player.takeTransition());

        beginTest ("Eight tracks to eight tracks across unaligned 127-frame callbacks");
        auto eight = [] (BackingPart p)
        {
            p.db = juce::Decibels::gainToDecibels (1.f/8);
            return BackingParts (8, p);
        };
        expect (player.loadParts (eight (a.front()), {}, false));
        expect (player.queue (eight (b.front()), {}, false, 0, .02, false));
        player.play();
        juce::AudioBuffer<float> block (2, 127);
        float worst = 0;
        int transitions = 0;
        for (int i = 0; i < 50; ++i)
        {
            player.renderNextBlock (block);
            if (player.takeTransition()) ++transitions;
            for (int j = 0; j < 127; ++j)
            {
                const auto t = std::clamp (float (i*127+j+1-3840)/960.f, 0.f, 1.f);
                for (int ch = 0; ch < 2; ++ch)
                    worst = std::max (worst, std::abs (block.getSample (ch, j) - (.25f + .25f*t)));
            }
        }
        expectLessThan (worst, .0005f);
        expectEquals (transitions, 1);
        expect (player.partCount() == 8 && player.isPlaying());

        beginTest ("Synchronized parts with different lengths and rates, pan, mute, solo and seek");
        BackingParts parts { { three.getFile().getFullPathName(), 0, -1 }, { b[0].path, 0, 1 } };
        expect (player.loadParts (parts, {}, false));
        expectEquals (player.partCount(), 2);
        expectWithinAbsoluteError (player.getLengthSeconds(), .2, .00001);
        player.play();
        player.renderNextBlock (out);
        check (0, 500, .125f);
        check (1, 500, .5f);
        check (0, 2500, 0);
        check (1, 2500, .5f);
        expect (player.setPositionSeconds (.02));
        parts[0].solo = true;
        expect (player.setMix (parts));
        player.renderNextBlock (out);
        check (0, 600, .125f);
        check (1, 600, 0);
        parts[0].solo = false;
        parts[0].mute = true;
        parts[1].db = -6.0206f;
        expect (player.setMix (parts));
        expect (player.setPositionSeconds (.01));
        player.renderNextBlock (out);
        check (0, 600, 0);
        check (1, 600, .25f);
        parts[0].path = missing.getFile().getFullPathName();
        expect (! player.setMix (parts) && ! player.loadParts (parts, {}, false));
        expect (! player.loadParts (BackingParts (9, a.front()), {}, false));
        expect (player.isPlaying() && player.partCount() == 2);
    }

    void testLiveDesk()
    {
        using namespace voxrack;
        beginTest ("Stage preloads stems, changes the song after rendering and records live macros");
        juce::TemporaryFile one (".wav"), two (".wav");
        expect (writeTestWavFile (one.getFile(), 48000, 1, .1, 0, .25f));
        expect (writeTestWavFile (two.getFile(), 48000, 2, .5, 0, .5f));
        VoxRackEngine engine;
        engine.prepareForTesting (48000, 256);
        auto& player = engine.getBackingTrackPlayer();
        StageComponent stage (engine);
        stage.setSize (1012, 572);
        stage.importTrack (one.getFile());
        auto& list = stage.songs();
        list.active()->after = Song::advance;
        Song next;
        next.path = two.getFile().getFullPathName();
        next.parts = { { next.path }, { one.getFile().getFullPathName(), -6, -.5f } };
        list.songs.push_back (next);
        stage.tick();
        expect (player.queued());
        player.play();
        juce::AudioBuffer<float> out (2, 5056);
        player.renderNextBlock (out);
        expect (player.isPlaying() && player.partCount() == 2);
        stage.tick();
        expectEquals (list.current, 1);
        auto* button = dynamic_cast<juce::Button*> (stage.findChildWithID ("partsButton"));
        if (! button) { expect (false); return; }
        button->onClick();
        auto* layers = stage.findChildWithID ("backingPanel");
        if (! layers || ! layers->isVisible()) { expect (false); return; }
        auto* mute = dynamic_cast<juce::Button*> (layers->findChildWithID ("partMute1"));
        if (! mute || ! mute->isVisible()) { expect (false); return; }
        mute->setToggleState (true, juce::sendNotificationSync);
        expect (list.active()->parts[1].mute);
        LiveDesk desk (engine, stage, one.getFile().withFileExtension ("test"));
        desk.setSize (1012, 572);
        desk.setVisible (true);
        auto* tab = dynamic_cast<juce::Button*> (desk.findChildWithID ("macroTab"));
        auto* panel = desk.findChildWithID ("macroPanel");
        if (! tab || ! panel) { expect (false); return; }
        tab->onClick();
        auto* macro = dynamic_cast<juce::Slider*> (panel->findChildWithID ("macro2"));
        auto* record = dynamic_cast<juce::Button*> (panel->findChildWithID ("recordMacro"));
        if (! macro || ! record || ! record->isEnabled()) { expect (false); return; }
        record->setToggleState (true, juce::sendNotificationSync);
        macro->setValue (75, juce::sendNotificationSync);
        player.renderNextBlock (out);
        stage.tick();
        expect (list.active()->automation.enabled && list.active()->automation.points.size() == 1);
        expectWithinAbsoluteError (engine.getMixerParams().bgmFaderDb, -6.75f, .01f);
        player.pause();
        desk.tick ({});
        stage.tick();
        expect (! record->getToggleState());
        expectWithinAbsoluteError (engine.getMixerParams().bgmFaderDb, 0.f, .01f);
        stage.setVisible (true);
        stage.tick();
        expect (desk.createComponentSnapshot (desk.getLocalBounds()).isValid());
        expect (stage.createComponentSnapshot (stage.getLocalBounds()).isValid());
        player.play();
        desk.tick ({});
        record->setToggleState (true, juce::sendNotificationSync);
        engine.lockShow (true);
        desk.tick ({});
        expect (! record->getToggleState() && ! record->isEnabled());
        engine.lockShow (false);
        desk.tick ({});
        record->setToggleState (true, juce::sendNotificationSync);
        expect (stage.chooseSong (0));
        juce::AudioBuffer<float> start (2, 256);
        player.renderNextBlock (start);
        stage.tick();
        desk.tick ({});
        expect (! record->getToggleState() && list.current == 0);
    }

    void testSetlistPlayback()
    {
        using namespace voxrack;
        beginTest ("Restoring a paused song applies its reverb without overwriting the session mix");
        juce::TemporaryFile one (".wav"), two (".wav"), config (".json"), missing (".wav");
        expect (writeTestWavFile (one.getFile(), 44100, 1, 0.5, 220, 0.2f));
        expect (writeTestWavFile (two.getFile(), 48000, 2, 0.5, 440, 0.2f));
        Setlist songs;
        Song s;
        s.path = one.getFile().getFullPathName();
        s.overrideReverb = true;
        s.reverbDb = -10;
        s.after = Song::advance;
        songs.songs.push_back (s);
        s.path = two.getFile().getFullPathName();
        s.overrideReverb = false;
        s.options = { -2, 0.8 };
        songs.songs.push_back (s);
        s.path = missing.getFile().getFullPathName();
        songs.songs.push_back (s);
        songs.current = 0;
        expect (songs.save (config.getFile()));

        VoxRackEngine engine;
        engine.prepareForTesting (48000, 256);
        auto& player = engine.getBackingTrackPlayer();
        expect (player.loadFile (one.getFile()));
        auto m = engine.getMixerParams();
        m.reverbSendDb = -21;
        m.micMute = true;
        engine.setMixerParams (m);
        StageComponent stage (engine);
        stage.restore (config.getFile());
        expect (! player.isPlaying());
        expectWithinAbsoluteError (engine.getMixerParams().reverbSendDb, -10.0f, 0.01f);
        expect (engine.getReverbParams().enabled);
        auto snapshot = SceneManager::capture (engine);
        stage.excludeSongOverrides (snapshot);
        expectWithinAbsoluteError (snapshot.mixer.reverbSendDb, -21.0f, 0.01f);
        expect (! snapshot.reverb.enabled);

        beginTest ("Session checkpoints exclude automation before removing song reverb, without changing playback");
        auto& lane = stage.songs().active()->automation;
        lane.enabled = true;
        expect (lane.put ({ 0, LiveAction::reverb, -3, false, {} }));
        expect (lane.put ({ 0, LiveAction::backing, -15, false, {} }));
        expect (lane.put ({ 0, LiveAction::tune, 90, false, {} }));
        expect (lane.put ({ 0, LiveAction::pads, -18, false, {} }));
        const auto beforeTune = engine.getVocalChainParams().tune.amount;
        player.play();
        stage.tick();
        expect (Control::set (engine, LiveAction::pads, -5));
        const auto dir = makeTempDir ("checkpoint");
        ReleaseSession session (dir);
        SessionState state, recovered;
        expect (! session.begin (state));
        state.snapshot = SceneManager::capture (engine, false);
        stage.excludeSongOverrides (state.snapshot);
        expect (session.checkpoint (state));
        ReleaseSession restart (dir);
        expect (restart.begin (recovered) && restart.recovery);
        dir.deleteRecursively();
        expectWithinAbsoluteError (recovered.snapshot.mixer.bgmFaderDb, m.bgmFaderDb, 0.01f);
        expectWithinAbsoluteError (recovered.snapshot.mixer.reverbSendDb, -21.0f, 0.01f);
        expect (! recovered.snapshot.reverb.enabled);
        expectWithinAbsoluteError (recovered.snapshot.vocal.tune.amount, beforeTune, 0.01f);
        expectWithinAbsoluteError (recovered.snapshot.mixer.padFaderDb, -5.0f, 0.01f);
        expectWithinAbsoluteError (engine.getMixerParams().reverbSendDb, -3.0f, 0.01f);
        expectWithinAbsoluteError (engine.getMixerParams().bgmFaderDb, -15.0f, 0.01f);
        expectWithinAbsoluteError (engine.getVocalChainParams().tune.amount, 90.0f, 0.01f);
        expect (player.isPlaying());
        player.stop();
        stage.tick();
        expectWithinAbsoluteError (engine.getMixerParams().reverbSendDb, -10.0f, 0.01f);
        beginTest ("Automatic advance restores the pre-song mix and stops at missing media");
        expectEquals (player.getTrackPath(), one.getFile().getFullPathName());
        juce::AudioBuffer<float> out (2, 256);
        auto finish = [&]
        {
            player.setPositionSeconds (0.499);
            player.play();
            player.renderNextBlock (out);
            stage.tick();
        };
        finish();
        expectEquals (player.getTrackPath(), two.getFile().getFullPathName());
        expect (player.isPlaying() && player.options().semitones == -2);
        expectWithinAbsoluteError (engine.getMixerParams().reverbSendDb, -21.0f, 0.01f);
        expect (! engine.getReverbParams().enabled && engine.getMixerParams().micMute);
        finish();
        expect (! player.isPlaying());
        expectEquals (player.getTrackPath(), two.getFile().getFullPathName());
        stage.save();
        Setlist reopened;
        expect (reopened.load (config.getFile()));
        expectEquals (reopened.current, 1);
    }

    void testStage()
    {
        using namespace voxrack;
        beginTest ("Stage preserves source time, transposes a 440Hz tone and changes speed independently");
        juce::TemporaryFile track (".wav");
        expect (writeTestWavFile (track.getFile(), 48000, 1, 2, 440, 0.3f));
        BackingTrackPlayer player;
        player.prepare (48000, 256);
        expect (player.loadFile (track.getFile()));
        juce::AudioBuffer<float> block (2, 256);
        for (const int shift : { 0, 12, -12 })
        {
            player.stop();
            expect (player.configure ({ shift, shift == 12 ? 1.0 : 0.75 }));
            player.play();
            int crossings = 0;
            float prev = 0;
            for (int b = 0; b < 80; ++b)
            {
                player.renderNextBlock (block);
                if (b >= 20)
                    for (int n = 0; n < 256; ++n)
                    {
                        float sample = block.getSample (0, n);
                        if (prev <= 0 && sample > 0) ++crossings;
                        prev = sample;
                    }
            }
            expectWithinAbsoluteError (crossings / 0.32, shift == 0 ? 440.0 : shift == 12 ? 880.0 : 220.0, 6.0);
            expectWithinAbsoluteError (player.getPositionSeconds(), shift == 12 ? 0.426667 : 0.32, 0.001);
            expect (player.isPlaying());
        }

        beginTest ("Per-song trim attenuates backing audio independently of the live mixer");
        player.stop();
        expect (player.configure ({}));
        player.setTrimDb (-60);
        player.play();
        player.renderNextBlock (block);
        expectLessThan (block.getMagnitude (0, 256), 1.0e-6f, "Muted song must be silent from its first sample");
        player.setTrimDb (-12);
        for (int b = 0; b < 10; ++b) player.renderNextBlock (block);
        expectWithinAbsoluteError (block.getMagnitude (0, 256), 0.075f, 0.002f);
        player.setTrimDb (0);
        beginTest ("A-B loops use the original timeline, natural end fires once and manual stop never advances");
        player.stop();
        expect (! player.takeFinished());
        expect (player.configure ({ 0, 1.5, 0.2, 0.4, true }));
        player.play();
        for (int i = 0; i < 40; ++i) player.renderNextBlock (block);
        expectWithinAbsoluteError (player.getPositionSeconds(), 0.32, 0.001);
        expectGreaterThan (block.getMagnitude (0, 256), 0.01f);
        expect (! player.takeFinished());
        expect (! player.configure ({ 0, 1, 0.4, 0.1, true }));
        expect (player.configure ({ 0, 1, 0.2, 0.25, true }), "Exactly 50 ms should be accepted");
        expect (! player.configure ({ 0, 1, 0.2, 0.24999, true }));
        expect (player.configure ({}));
        player.setPositionSeconds (1.99);
        player.renderNextBlock (block);
        player.renderNextBlock (block);
        expect (player.takeFinished());
        expect (! player.takeFinished() && ! player.isPlaying());
        player.play();
        expectWithinAbsoluteError (player.getPositionSeconds(), 0.0, 0.001);

        beginTest ("Missing file, invalid transform or seek cannot replace a playing song");
        expect (! player.loadFile (juce::File()));
        expect (! player.configure ({ 13, 1.0 }));
        expect (! player.configure ({ 0, std::numeric_limits<double>::quiet_NaN() }));
        player.setPositionSeconds (std::numeric_limits<double>::infinity());
        expect (player.isPlaying() && player.getTrackPath() == track.getFile().getFullPathName());
        player.renderNextBlock (block);
        expectGreaterThan (block.getMagnitude (0, 256), 0.1f);

        beginTest ("LRC supports multiple timestamps, thousandths, offset, out of order lines and seeking");
        const auto lyrics = Lyrics::parse ("[ar:a]\n[00:03.005]late\n[00:01.5][00:02.50]one\n[offset:100]\n[00:77]bad");
        expectEquals (static_cast<int> (lyrics.lines.size()), 3);
        expectEquals (lyrics.at (1.35), -1);
        expectEquals (lyrics.at (1.41), 0);
        expectEquals (lyrics.at (2.45), 1);
        expectEquals (lyrics.at (2.91), 2);
        expectEquals (lyrics.at (2.91, -0.1), 1);
        expectEquals (lyrics.lines.back().text, juce::String ("late"));
        auto peaks = Song::waveform (track.getFile());
        expectGreaterThan (static_cast<int> (peaks.size()), 200);
        expectWithinAbsoluteError (peaks.at (120), 0.30f, 0.01f);

        beginTest ("Song list round-trips order, scenes, markers, loop, gain and lyrics settings");
        juce::TemporaryFile lyricFile (".lrc"), missingTrack (".wav");
        Setlist set;
        Song song;
        song.path = track.getFile().getFullPathName();
        song.scene = "factory-live-chat";
        song.options = { -3, 0.9, 0.2, 0.6, true };
        song.markers = { { 0.2, "verse" }, { 0.6, "chorus" } };
        song.gainDb = -5;
        song.reverbDb = -14;
        song.lyricOffset = 0.3;
        song.lyricPath = lyricFile.getFile().getFullPathName();
        song.after = Song::advance;
        set.songs.push_back (song);
        song.path = missingTrack.getFile().getFullPathName();
        song.options.b = 0.25;
        set.songs.push_back (song);
        set.current = 0;
        set.move (0, 1);
        expectEquals (set.current, 1);
        juce::TemporaryFile list (".json");
        expect (set.save (list.getFile()));
        Setlist restored;
        expect (restored.load (list.getFile()));
        expectEquals (restored.current, 1);
        expectEquals (static_cast<int> (restored.songs.size()), 2);
        if (restored.songs.size() != 2) return;
        expectEquals (restored.songs.front().path, missingTrack.getFile().getFullPathName());
        expect (restored.songs.front().options.ab, "Exactly 50 ms should survive a setlist round trip");
        const auto& loaded = restored.songs.at (1);
        expectEquals (loaded.path, track.getFile().getFullPathName());
        expect (loaded.scene == "factory-live-chat" && loaded.options.semitones == -3 && loaded.options.ab);
        expect (juce::approximatelyEqual (loaded.options.a, 0.2) && juce::approximatelyEqual (loaded.options.b, 0.6) && juce::approximatelyEqual (loaded.options.speed, 0.9));
        expect (juce::approximatelyEqual (loaded.gainDb, -5.0) && juce::approximatelyEqual (loaded.reverbDb, -14.0) && loaded.after == Song::advance);
        expect (juce::approximatelyEqual (loaded.lyricOffset, 0.3) && loaded.lyricPath == lyricFile.getFile().getFullPathName());
        expect (loaded.markers.size() == 2 && loaded.markers.back().text == "chorus");
        expect (list.getFile().replaceWithText ("{}"));
        expect (! restored.load (list.getFile()) && restored.songs.size() == 2);
    }

    void testLoadPlayPauseStopAndLength()
    {
        beginTest ("0.5s 48kHz WAV reports length 0.49-0.51s and renders audio while playing, silence while paused/stopped");

        const juce::File tempDir = makeTempDir ("basic");
        const juce::File wavFile = tempDir.getChildFile ("track_48k.wav");
        expect (writeTestWavFile (wavFile, 48000.0, 2, 0.5, 440.0, 0.5f), "Should write 0.5s 48kHz WAV");

        voxrack::BackingTrackPlayer player;
        player.prepare (kDeviceSampleRate, kBlockSize);

        expect (player.loadFile (wavFile), "loadFile should return true for valid WAV");
        expectEquals (player.getCurrentTrackName(), juce::String ("track_48k.wav"));

        const double length = player.getLengthSeconds();
        expect (length >= 0.49 && length <= 0.51, "Length should be within 0.49-0.51s");
        expect (! player.isPlaying(), "Should not be playing before play()");

        juce::AudioBuffer<float> outBuffer (2, kBlockSize);
        outBuffer.clear();

        // Stopped/initial state renders silence
        player.renderNextBlock (outBuffer);
        expectEquals (outBuffer.getMagnitude (0, kBlockSize), 0.0f, "Initial non-playing render must be silent");

        // Playing renders non-zero audio
        player.play();
        expect (player.isPlaying(), "isPlaying() must be true after play()");

        float playingPeak = 0.0f;
        for (int b = 0; b < 4; ++b)
        {
            player.renderNextBlock (outBuffer);
            playingPeak = std::max (playingPeak, outBuffer.getMagnitude (0, kBlockSize));
        }
        expect (playingPeak > 0.1f, "Playing should render non-zero audio");

        // Pausing preserves position > 0, emits click-free fade-out block, then renders silence
        player.pause();
        expect (! player.isPlaying(), "isPlaying() must be false after pause()");
        expect (player.getPositionSeconds() > 0.0, "pause() should preserve non-zero position");

        // Drain AudioTransportSource's 256-sample fade-out block and verify taper
        player.renderNextBlock (outBuffer);
        expect (outBuffer.getMagnitude (0, kBlockSize) > 0.01f,
                "First block after pause should preserve AudioTransportSource fade-out");
        expect (std::abs (outBuffer.getSample (0, kBlockSize - 1)) < 0.01f,
                "Fade-out block should taper near zero at end");

        outBuffer.setSample (0, 0, 0.99f); // ensure renderNextBlock clears buffer
        player.renderNextBlock (outBuffer);
        expectEquals (outBuffer.getMagnitude (0, kBlockSize), 0.0f, "Paused render after fade-out must be silence");

        // Resume play renders non-zero again, then stop() resets position and renders silence after drain
        player.play();
        expect (player.isPlaying(), "isPlaying() must be true after resuming");
        player.renderNextBlock (outBuffer);
        expect (outBuffer.getMagnitude (0, kBlockSize) > 0.1f, "Resumed playback should render non-zero audio");

        player.stop();
        expect (! player.isPlaying(), "isPlaying() must be false after stop()");
        expectWithinAbsoluteError (player.getPositionSeconds(), 0.0, 1.0e-3);

        // Drain stop fade-out blocks before asserting silence
        for (int b = 0; b < 2; ++b)
            player.renderNextBlock (outBuffer);
        expectEquals (outBuffer.getMagnitude (0, kBlockSize), 0.0f, "Stopped render after fade-out must be silence");

        player.unload();
        player.release();
        tempDir.deleteRecursively();
    }

    void testLoopingPastTrackBoundary()
    {
        beginTest ("setLooping(true) renders continuous non-zero audio across 1.0s past the 0.5s boundary");

        const juce::File tempDir = makeTempDir ("loop");
        const juce::File wavFile = tempDir.getChildFile ("loop_48k.wav");
        expect (writeTestWavFile (wavFile, 48000.0, 2, 0.5, 330.0, 0.6f), "Should write 0.5s 48kHz WAV");

        voxrack::BackingTrackPlayer player;
        player.prepare (kDeviceSampleRate, kBlockSize);
        expect (player.loadFile (wavFile), "loadFile should succeed");

        player.setLooping (true);
        expect (player.isLooping(), "isLooping() should be true");
        player.play();

        juce::AudioBuffer<float> outBuffer (2, kBlockSize);
        const int totalBlocksForOneSecond = static_cast<int> (std::ceil (kDeviceSampleRate * 1.0 / kBlockSize));
        const int halfSecondBlock = totalBlocksForOneSecond / 2;

        float firstHalfPeak = 0.0f;
        float pastBoundaryPeak = 0.0f;
        int silentBlocksPastBoundary = 0;

        for (int b = 0; b < totalBlocksForOneSecond; ++b)
        {
            player.renderNextBlock (outBuffer);
            const float mag = outBuffer.getMagnitude (0, kBlockSize);

            if (b < halfSecondBlock)
            {
                firstHalfPeak = std::max (firstHalfPeak, mag);
            }
            else if (b > halfSecondBlock + 4)
            {
                pastBoundaryPeak = std::max (pastBoundaryPeak, mag);
                if (mag < 1.0e-4f)
                    ++silentBlocksPastBoundary;
            }

            // Pace at ~real-time (~5.3ms per 256-sample block at 48kHz) so TimeSliceThread read-ahead keeps up
            juce::Thread::sleep (5);
        }

        expect (firstHalfPeak > 0.1f, "First 0.5s should contain non-zero audio");
        expect (pastBoundaryPeak > 0.1f, "Audio past 0.5s boundary should remain non-zero when looping");
        expectEquals (silentBlocksPastBoundary, 0, "Should have no silent dropout blocks past 0.5s boundary");
        expect (player.isPlaying(), "Looping player should still be playing after 1.0s");

        player.stop();
        player.unload();
        player.release();
        tempDir.deleteRecursively();
    }

    void testHotSwapLoadWhilePlaying()
    {
        beginTest ("Calling loadFile with a second file while playing swaps cleanly without crashing");

        const juce::File tempDir = makeTempDir ("hotswap");
        const juce::File wav1 = tempDir.getChildFile ("first.wav");
        const juce::File wav2 = tempDir.getChildFile ("second.wav");
        expect (writeTestWavFile (wav1, 48000.0, 2, 0.5, 440.0, 0.5f), "Write first WAV");
        expect (writeTestWavFile (wav2, 48000.0, 2, 0.75, 880.0, 0.5f), "Write second WAV");

        voxrack::BackingTrackPlayer player;
        player.prepare (kDeviceSampleRate, kBlockSize);
        player.setLooping (true);

        expect (player.loadFile (wav1), "Load first WAV");
        player.play();

        juce::AudioBuffer<float> outBuffer (2, kBlockSize);
        for (int b = 0; b < 4; ++b)
            player.renderNextBlock (outBuffer);

        expect (player.loadFile (wav2), "Hot-swapping second WAV while playing must succeed");
        expectEquals (player.getCurrentTrackName(), juce::String ("second.wav"));
        expect (player.isLooping(), "Looping state should be preserved across hot-swap");
        expect (player.getLengthSeconds() >= 0.74 && player.getLengthSeconds() <= 0.76,
                "Second track length should be ~0.75s");

        // Rendering right after swap (even before/after play) must not crash
        player.renderNextBlock (outBuffer);
        player.play();

        float secondPeak = 0.0f;
        for (int b = 0; b < 4; ++b)
        {
            player.renderNextBlock (outBuffer);
            secondPeak = std::max (secondPeak, outBuffer.getMagnitude (0, kBlockSize));
        }
        expect (secondPeak > 0.1f, "Second track should render non-zero audio after swap");

        player.stop();
        player.unload();
        player.release();
        tempDir.deleteRecursively();
    }

    void testMonoToStereoAndResampling()
    {
        beginTest ("44.1kHz mono WAV resamples cleanly to 48kHz and duplicates mono into stereo channels");

        const juce::File tempDir = makeTempDir ("resample_mono");
        const juce::File wavMono44k = tempDir.getChildFile ("mono_44100.wav");
        expect (writeTestWavFile (wavMono44k, 44100.0, 1, 0.5, 440.0, 0.5f), "Write 44.1kHz mono WAV");

        voxrack::BackingTrackPlayer player;
        player.prepare (48000.0, kBlockSize);

        expect (player.loadFile (wavMono44k), "Load 44.1kHz mono WAV");
        const double length = player.getLengthSeconds();
        expect (length >= 0.49 && length <= 0.51, "Resampled length should remain ~0.5s");

        player.play();

        juce::AudioBuffer<float> stereoOut (2, kBlockSize);
        float peakL = 0.0f;
        float peakR = 0.0f;

        for (int b = 0; b < 8; ++b)
        {
            player.renderNextBlock (stereoOut);
            peakL = std::max (peakL, stereoOut.getMagnitude (0, 0, kBlockSize));
            peakR = std::max (peakR, stereoOut.getMagnitude (1, 0, kBlockSize));
        }

        expect (peakL > 0.1f, "Left channel should have non-zero resampled mono audio");
        expect (peakR > 0.1f, "Right channel should also receive mono audio in stereo buffer");
        expectWithinAbsoluteError (peakL, peakR, 1.0e-4f);

        player.stop();
        player.unload();
        player.release();
        tempDir.deleteRecursively();
    }

    void testUnpreparedUnloadSeekAndInvalidFile()
    {
        beginTest ("Unprepared render clears buffer, invalid file fails safely, seek clamps, unload resets state");

        const juce::File tempDir = makeTempDir ("edge");
        const juce::File wavFile = tempDir.getChildFile ("valid.wav");
        const juce::File missingFile = tempDir.getChildFile ("does_not_exist.wav");
        expect (writeTestWavFile (wavFile, 48000.0, 2, 0.5, 440.0, 0.5f), "Write valid WAV");

        voxrack::BackingTrackPlayer player;
        juce::AudioBuffer<float> outBuffer (2, kBlockSize);
        outBuffer.setSample (0, 0, 0.8f);
        outBuffer.setSample (1, 10, -0.8f);

        // Render before prepare must clear outBuffer
        player.renderNextBlock (outBuffer);
        expectEquals (outBuffer.getMagnitude (0, kBlockSize), 0.0f, "Unprepared render must clear outBuffer");

        player.prepare (kDeviceSampleRate, kBlockSize);
        expect (! player.loadFile (missingFile), "Missing file must return false");
        expectEquals (player.getCurrentTrackName(), juce::String());

        expect (player.loadFile (wavFile), "Valid file must load");
        player.setPositionSeconds (0.25);
        expectWithinAbsoluteError (player.getPositionSeconds(), 0.25, 0.02);

        player.setPositionSeconds (99.0);
        expect (player.getPositionSeconds() <= player.getLengthSeconds() + 1.0e-3, "Seek should clamp to length");

        player.setPositionSeconds (-5.0);
        expectWithinAbsoluteError (player.getPositionSeconds(), 0.0, 1.0e-3);

        player.unload();
        expect (! player.isPlaying(), "isPlaying must be false after unload");
        expectEquals (player.getCurrentTrackName(), juce::String());
        expectEquals (player.getLengthSeconds(), 0.0);
        expectEquals (player.getPositionSeconds(), 0.0);

        outBuffer.setSample (0, 0, 0.5f);
        player.renderNextBlock (outBuffer);
        expectEquals (outBuffer.getMagnitude (0, kBlockSize), 0.0f, "Unloaded render must output silence");

        player.release();
        tempDir.deleteRecursively();
    }

    void testConcurrentRenderAndReleaseSafety()
    {
        beginTest ("Concurrent renderNextBlock and prepare/release/loadFile/unload stay race-free");

        const juce::File tempDir = makeTempDir ("concurrent");
        const juce::File wavFile = tempDir.getChildFile ("concurrent.wav");
        expect (writeTestWavFile (wavFile, 48000.0, 2, 0.5, 440.0, 0.5f), "Write WAV for concurrency test");

        voxrack::BackingTrackPlayer player;
        player.prepare (kDeviceSampleRate, kBlockSize);
        player.setLooping (true);
        expect (player.loadFile (wavFile), "Load WAV");
        player.play();

        std::atomic<bool> keepRunning { true };
        std::thread audioThread ([&]
        {
            juce::AudioBuffer<float> buf (2, kBlockSize);
            while (keepRunning.load (std::memory_order_acquire))
                player.renderNextBlock (buf);
        });

        for (int iter = 0; iter < 5; ++iter)
        {
            juce::Thread::sleep (5);
            player.takeTransition();
            const voxrack::BackingParts pair { { wavFile.getFullPathName() }, { wavFile.getFullPathName(), -18 } };
            expect (player.queue (pair, {}, true, -3, .01, true));
            juce::Thread::sleep (1);
            player.cancelQueue();
            player.release();
            player.prepare (kDeviceSampleRate, kBlockSize);
            player.play();
            juce::Thread::sleep (5);
            player.unload();
            expect (player.loadFile (wavFile), "Reload WAV");
            player.play();
        }

        keepRunning.store (false, std::memory_order_release);
        audioThread.join();

        player.stop();
        player.unload();
        player.release();
        tempDir.deleteRecursively();
    }
};

static BackingTrackTests backingTrackTests;

} // namespace
