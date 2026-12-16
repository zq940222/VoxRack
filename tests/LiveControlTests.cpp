#include "state/LiveControl.h"
#include "state/Setlist.h"
#include "agent/PhoneRemote.h"
#include "audio/VoxRackEngine.h"

namespace voxrack {
namespace {
struct LiveControlTests : juce::UnitTest
{
    LiveControlTests() : UnitTest ("Live control", "Live") {}
    void runTest() override
    {
        using A = LiveAction;
        using M = juce::MidiMessage;
        beginTest ("Learn channel-specific CC, soft takeover and inverted range");
        MidiMap map;
        auto cc = [] (int v) { return M::controllerEvent (2, 7, v); };
        expect (map.learn (cc (0), A::vocal));
        expect (! map.read (M::controllerEvent (1,7,0), 0));
        expect (! map.read (cc (20), 0));
        auto cmd = map.read (cc (115), 0);
        expect (cmd && cmd->action == A::vocal);
        map.rows[0].invert = true;
        map.rows[0].pickup = false;
        cmd = map.read (cc (127), 0);
        expect (cmd && cmd->value < -59);
        beginTest ("Learn footswitch edge, notes and program changes without duplicate bindings");
        expect (map.learn (cc (0), A::mute));
        expectEquals (static_cast<int> (map.rows.size()), 1);
        expect (! map.read (cc (0), 0));
        expect (map.read (cc (127), 0).has_value());
        expect (! map.read (cc (110), 0));
        expect (! map.read (cc (0), 0));
        expect (map.read (cc (127), 0).has_value());
        auto note = M::noteOn (1, 61, 0.7f);
        expect (map.learn (note, A::pad1));
        expect (! map.read (M::noteOff (1, 61), 0));
        cmd = map.read (note, 0);
        expect (cmd && cmd->action == A::pad1);
        expect (map.learn (M::programChange (1, 8), A::nextScene));
        expect (! map.learn (note, A::vocal));
        auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (juce::Uuid().toString());
        dir.createDirectory();
        map.device = "test";
        auto file = dir.getChildFile ("midi.json");
        expect (map.save (file));
        MidiMap loaded;
        expect (loaded.load (file));
        expect (loaded.device == "test" && loaded.rows.size() == 3);
        expect (loaded.read (M::programChange (1,8), 0).has_value());
        beginTest ("Automation interpolates, steps, chases seeks, loops and persists with setlist");
        Setlist list;
        list.songs.emplace_back();
        list.current = 0;
        list.active()->path = dir.getChildFile ("test.wav").getFullPathName();
        auto& lane = list.active()->automation;
        lane.enabled = true;
        expect (lane.put ({ 2, A::backing, -12, true, {} }));
        expect (lane.put ({ 2.00000001, A::backing, -12, true, {} }));
        expectEquals (static_cast<int> (lane.points.size()), 1);
        expect (lane.put ({ 6, A::backing, -4, false, {} }));
        expect (lane.put ({ 8, A::backing, -8, false, {} }));
        expect (lane.put ({ 1, A::scene, 0, false, "studio" }));
        expect (! lane.put ({ 1, A::panic, 0, false, {} }));
        expect (! lane.put ({ 1, A::stream, 0, false, {} }));
        expect (! lane.put ({ -1, A::vocal, 0, false, {} }));
        expect (lane.at (A::backing, 0) == nullptr);
        expectWithinAbsoluteError (lane.value (A::backing, 4), -8.f, 0.001f);
        expectWithinAbsoluteError (lane.value (A::backing, 7), -4.f, 0.001f);
        file = dir.getChildFile ("set.json");
        expect (list.save (file));
        Setlist another;
        expect (another.load (file));
        expect (another.active() && another.active()->automation.enabled && another.active()->automation.points.size() == 4);
        VoxRackEngine engine;
        AutomationPlayer player;
        int switches = 0;
        player.scene = [&] (auto id) { if (id == "studio") ++switches; };
        player.run (engine, lane, 4);
        expectWithinAbsoluteError (engine.getMixerParams().bgmFaderDb, -8.f, 0.01f);
        player.run (engine, lane, 7);
        expectEquals (switches, 1);
        player.run (engine, lane, 0.5);
        expectWithinAbsoluteError (engine.getMixerParams().bgmFaderDb, 0.f, 0.01f);
        player.run (engine, lane, 5);
        expectEquals (switches, 2);
        player.stop (engine);
        expectWithinAbsoluteError (engine.getMixerParams().bgmFaderDb, 0.f, 0.01f);
        beginTest ("Show lock freezes input, master and limiter, panic silences outputs without stopping recording");
        engine.prepareForTesting (48000, 128);
        engine.lockShow (true);
        auto m = engine.getMixerParams();
        m.streamVolumeDb = 8;
        m.streamLimiterEnabled = false;
        m.micGainDb = 10;
        m.bgmFaderDb = -5;
        engine.setMixerParams (m);
        m = engine.getMixerParams();
        expect (m.streamLimiterEnabled && m.streamVolumeDb < 1 && m.micGainDb < 1 && m.bgmFaderDb < -4);
        juce::AudioBuffer<float> in (2, 2048), out (2, 2048), mix (2, 2048);
        for (int i=0; i<2048; ++i) in.setSample (0, i, 0.2f);
        engine.processBlockForTesting (in,out,mix);
        expectGreaterThan (mix.getMagnitude (0,2048), 0.01f);
        expect (engine.getRecorder().startRecording (dir, {true,true,true},0));
        engine.panic (true);
        engine.soundboard().trigger (0);
        engine.processBlockForTesting (in,out,mix);
        expect (engine.getRecorder().isRecording());
        expect (! engine.soundboard().playing (0));
        expectLessThan (out.getMagnitude (0,2048) + mix.getMagnitude (0,2048), 0.0001f);
        engine.panic (false);
        engine.processBlockForTesting (in,out,mix);
        expectGreaterThan (mix.getMagnitude (0,2048), 0.01f);
        engine.getRecorder().stopRecording();
        beginTest ("Phone remote starts off, authenticates, filters invalid messages and revokes sessions");
        PhoneRemote phone;
        expect (! phone.running());
        expect (! phone.start ("0.0.0.0"));
        expect (phone.start ("127.0.0.1"));
        auto send = [&] (juce::String route, juce::String auth)
        {
            juce::StreamingSocket socket;
            if (! socket.connect ("127.0.0.1", phone.port(), 1000)) return juce::String();
            auto req = "POST " + route + " HTTP/1.1\r\nHost: 127.0.0.1:" + juce::String (phone.port())
                + "\r\nAuthorization: Bearer " + auth + "\r\nContent-Length: 0\r\n\r\n";
            socket.write (req.toRawUTF8(), static_cast<int> (req.getNumBytesAsUTF8()));
            char data[4096];
            if (socket.waitUntilReady (true, 2000) != 1) return juce::String();
            const int n = socket.read (data, 4096, false);
            return n > 0 ? juce::String::fromUTF8 (data,n) : juce::String();
        };
        expect (PhoneRemote::local ("192.168.1.24"));
        expect (PhoneRemote::local ("172.31.10.1"));
        expect (! PhoneRemote::local ("172.32.10.1"));
        auto wrong = send ("/action/mute", "wrong");
        expect (wrong.contains ("403"));
        auto token = phone.code();
        expect (send ("/action/mute", token).contains ("200"));
        expect (send ("/action/unlock", token).contains ("400"));
        expect (send ("/action/vocal/NaN", token).contains ("400"));
        auto commands = phone.take();
        expect (commands.size() == 1 && commands.front().action == A::mute);
        expect (send ("/action/backing/-13.5", token).contains ("200"));
        expect (send ("/action/backing/-13.5.3", token).contains ("400"));
        expect (send ("/action/stream/7", token).contains ("400"));
        expect (send ("/action/panic", token).contains ("200"));
        commands = phone.take();
        expect (commands.size() == 1 && commands.front().action == A::panic);
        expect (send ("/action/play", token).contains ("200"));
        phone.rotate();
        expect (phone.take().empty());
        expect (send ("/action/mute", token).contains ("403"));
        phone.stop();
        expect (! phone.running());
        expect (phone.start ("127.0.0.1"));
        expect (send ("/action/mute", token).contains ("403"));
        phone.stop();
        dir.deleteRecursively();
    }
};
static LiveControlTests controlTests;
}
}
