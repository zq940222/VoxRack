#include "audio/VoxRackEngine.h"

namespace {
using namespace voxrack;
class ConsoleTests final : public juce::UnitTest
{
public:
    ConsoleTests() : UnitTest ("Multi-channel console", "Live") {}
    void runTest() override
    {
        testBuses();
        beginTest ("Separate input pairs, guest mix-minus, program, recorder and cue");
        VoxRackEngine e;
        e.prepareForTesting (48000, 128);
        auto m = e.getMixerParams();
        m.streamLimiterEnabled = false;
        e.setMixerParams (m);
        auto& desk = e.console();
        auto p = desk.plan();
        const int guest = p.add (MixPlan::guest);
        const int instrument = p.add (MixPlan::instrument);
        const int system = p.add (MixPlan::system);
        expect (guest >= 4 && instrument > guest && system > instrument);
        p.channels[guest].input = 2;
        p.channels[guest].routes = 15;
        p.channels[instrument].input = 4;
        p.channels[instrument].pan = -1;
        p.channels[system].input = 6;
        p.channels[0].routes = MixPlan::cue | MixPlan::call;
        p.channels[3].routes = 15;
        p.returnEnabled = true;
        desk.setPlan (p);
        expectEquals (desk.plan().channels[guest].routes, 7);
        expectEquals (desk.plan().channels[3].routes, 1);
        juce::AudioBuffer<float> in (8,128), out (6,128);
        in.clear();
        for (int i = 0; i < 128; ++i)
        {
            in.setSample (0, i, 0.01f);
            in.setSample (2, i, 0.02f);
            in.setSample (4, i, 0.04f);
            in.setSample (6, i, 0.08f);
        }
        auto render = [&] {
            for (int n = 0; n < 20; ++n)
                e.audioDeviceIOCallbackWithContext (in.getArrayOfReadPointers(), 8,
                    out.getArrayOfWritePointers(), 6, 128, {});
        };
        render();
        auto near = [this] (float value, float target) { expectWithinAbsoluteError (value, target, 0.0001f); };
        near (out.getSample (2, 127), 0.14f);
        near (out.getSample (3, 127), 0.02f);
        near (out.getSample (4, 127), 0.05f);
        near (out.getSample (5, 127), 0.01f);
        near (desk.record().getSample (0, 127), 0.06f);
        expectGreaterThan (out.getSample (0,127), 0.1f);
        beginTest ("Groups, sends, mute, solo and peak hold never leak guest audio to the return");
        p = desk.plan();
        p.channels[guest].group = p.channels[instrument].group = 1;
        p.channels[guest].send = 0;
        p.groups[0].gain = -6.0206f;
        desk.setPlan (p);
        render();
        near (out.getSample (4,127), 0.03f);
        expectGreaterThan (desk.peak (guest, true), -36.0f);
        p.groups[0].mute = true;
        desk.setPlan (p);
        render();
        near (out.getSample (4,127), 0.01f);
        p.groups[0].mute = false;
        p.channels[instrument].solo = true;
        desk.setPlan (p);
        render();
        near (out.getSample (4,127), 0.02f);
        near (out.getSample (3,127), 0.0f);
        p.returnEnabled = false;
        desk.setPlan (p);
        render();
        near (out.getSample (4,127), 0.0f);
        beginTest ("Mix-minus also protects duplicate hardware input assignments");
        auto duplicate = p;
        duplicate.returnEnabled = true;
        duplicate.channels[instrument].solo = false;
        duplicate.channels[instrument].input = 1;
        duplicate.channels[instrument].stereo = true;
        duplicate.channels[guest].stereo = true;
        desk.setPlan (duplicate);
        render();
        near (out.getSample (4,127), 0.01f);
        near (out.getSample (5,127), 0.01f);
        duplicate.channels[guest].input = 0;
        desk.setPlan (duplicate);
        render();
        near (out.getSample (4,127), 0.0f);
        near (out.getSample (5,127), 0.0f);
        desk.setPlan (p);
        beginTest ("Snapshots persist routing and channel controls, reject bad data and protect preview");
        p.channels[instrument].name = "Keys";
        p.channels[instrument].comp = true;
        p.channels[instrument].eqDb = -7;
        p.channels[instrument].hidden = true;
        p.channels[instrument].pan = -8;
        p.channels[guest].routes = 15;
        MixPlan restored;
        expect (restored.read (juce::JSON::parse (juce::JSON::toString (p.write()))));
        expect (restored.channels[instrument].hidden && restored.channels[instrument].comp);
        expectEquals (restored.channels[instrument].name, juce::String ("Keys"));
        near (restored.channels[instrument].pan, -1);
        near (restored.channels[instrument].eqDb, -7);
        expectEquals (restored.channels[guest].routes, 7);
        expect (! restored.read (juce::JSON::parse (R"({"channels":[]})")));
        expectEquals (restored.channels[instrument].name, juce::String ("Keys"));
        expect (! restored.remove (0));
        expect (restored.remove (guest));
        expectEquals (restored.add (MixPlan::mic), guest);
        while (restored.add (MixPlan::instrument) >= 0) {}
        expectEquals (restored.add (MixPlan::mic), -1);

        beginTest ("Missing audio and plugins do not replace the running mix");
        juce::String error;
        auto broken = desk.snapshot();
        auto* rows = broken["channels"].getArray();
        rows->getReference (3).getDynamicObject()->setProperty ("file", "/missing/preview.wav");
        expect (! desk.restore (broken, nullptr, error));
        expect (error.isNotEmpty());
        expect (desk.plan().channels[instrument].solo);
        broken = desk.snapshot();
        rows = broken["channels"].getArray();
        rows->getReference (instrument).getDynamicObject()->setProperty ("inserts",
            juce::JSON::parse (R"([{"id":"not-installed"}])"));
        expect (! desk.restore (broken, nullptr, error));
        expect (desk.plan().channels[instrument].solo);
        expect (desk.restore (desk.snapshot(), nullptr, error));
    }

    void testBuses()
    {
        using P = MixPlan;
        beginTest ("Per-destination sidechain, group pan and route intersection");
        VoxRackEngine engine;
        engine.prepareForTesting (48000, 128);
        auto m = engine.getMixerParams();
        m.streamLimiterEnabled = false;
        engine.setMixerParams (m);
        auto& desk = engine.console();
        auto plan = desk.plan();
        const int guitar = plan.add (P::instrument);
        const int key = plan.add (P::mic);
        auto& c = plan.channels[guitar];
        auto& trigger = plan.channels[key];
        auto& group = plan.groups[0];
        c.input = 2;
        c.group = 1;
        c.routes = P::program | P::recording;
        trigger.input = 3;
        trigger.pan = -1;
        trigger.routes = P::program;
        group.key = key;
        group.depth = -12;
        juce::AudioBuffer<float> in (4, 128), out (10, 128);
        auto run = [&] (int blocks = 1, int outputs = 10) {
            for (int k = 0; k < blocks; ++k)
                engine.audioDeviceIOCallbackWithContext (in.getArrayOfReadPointers(), 4,
                    out.getArrayOfWritePointers(), outputs, 128, {});
        };
        auto near = [this] (float actual, float target) { expectWithinAbsoluteError (actual, target, .0001f); };
        in.clear();
        for (int k = 0; k < 128; ++k)
        {
            in.setSample (2, k, .08f);
            in.setSample (3, k, .2f);
        }
        desk.setPlan (plan);
        run (40);
        near (desk.reduction (0), -12);
        near (out.getSample (3, 127), .08f * juce::Decibels::decibelsToGain (-12.f));
        near (desk.record().getSample (1, 127), .08f);
        group.routes = P::recording;
        group.pan = 1;
        desk.setPlan (plan);
        run();
        near (out.getSample (3, 127), 0);
        near (desk.record().getSample (0, 127), 0);
        near (desk.record().getSample (1, 127), .08f);
        for (int invalid : { guitar, 3, 15, 32 })
        {
            auto test = plan;
            test.groups[0].key = invalid;
            test.validate();
            expectEquals (test.groups[0].key, -1);
        }
        beginTest ("Pre/post echo impulse, revoked sends and project changes discard tails");
        group = {};
        trigger.routes = 0;
        c.routes = P::program;
        c.echo = 0;
        c.gain = -60;
        plan.echoMs = 20;
        plan.feedback = 0;
        in.clear();
        desk.setPlan (plan);
        run (12);
        auto impulse = [&] {
            in.setSample (2, 0, .25f);
            run();
            near (out.getMagnitude (2, 0, 128), 0);
            in.clear();
        };
        impulse();
        run (7);
        near (out.getMagnitude (2, 0, 128), 0);
        c.preEcho = true;
        desk.setPlan (plan);
        impulse();
        run (7);
        near (out.getSample (2, 64), .25f);
        near (desk.record().getMagnitude (0, 128), 0);
        impulse();
        c.routes = 0;
        desk.setPlan (plan);
        run();
        c.routes = P::program;
        desk.setPlan (plan);
        run (6);
        near (out.getMagnitude (2, 0, 128), 0);
        impulse();
        juce::String error;
        expect (desk.restore (desk.snapshot(), nullptr, error));
        run (7);
        near (out.getMagnitude (2, 0, 128), 0);

        beginTest ("Headphone pairs are independent, pre-fader, limited and silent on missing pairs or panic");
        c.routes = 0;
        c.phones[0] = 0;
        trigger.phones[1] = -6;
        plan.phones[0].enabled = plan.phones[1].enabled = true;
        plan.channels[3].phones[0] = 0;
        plan.channels[3].echo = 0;
        desk.setPlan (plan);
        near (desk.plan().channels[3].phones[0], -60);
        near (desk.plan().channels[3].echo, -60);
        for (int k = 0; k < 128; ++k) in.setSample (2, k, .1f);
        run (24);
        for (int i = 0; i < 10; ++i)
            if (i == 6 || i == 7) expectGreaterThan (out.getSample (i, 127), .01f);
            else near (out.getMagnitude (i, 0, 128), 0);
        for (int k = 0; k < 128; ++k) in.setSample (3, k, .1f);
        run (24);
        near (out.getSample (8, 127), out.getSample (6, 127) * juce::Decibels::decibelsToGain (-6.f));
        run (1, 9);
        near (out.getMagnitude (8, 0, 128), 0);
        group.mute = true;
        desk.setPlan (plan);
        run();
        near (out.getMagnitude (6, 0, 128), 0);
        expectGreaterThan (out.getSample (9, 127), .005f);
        group.mute = false;
        plan.phones[0].gain = 6;
        c.phones[0] = 6;
        desk.setPlan (plan);
        for (int k = 0; k < 128; ++k) in.setSample (2, k, 1.f);
        run (12);
        expectLessThan (out.getMagnitude (6, 0, 128), .708f);
        engine.panic (true);
        run();
        near (out.getMagnitude (0, 128), 0);
        engine.panic (false);

        beginTest ("A-only pad preview and vocal fader never feed musician mixes");
        in.clear();
        auto monitor = desk.plan();
        monitor.channels[2].phones[1] = 0;
        monitor.channels[0].phones[1] = 0;
        desk.setPlan (monitor);
        // Use the continuous bell, since the default applause can contain silent blocks.
        engine.soundboard().setRoute (1, Soundboard::monitor);
        engine.soundboard().trigger (1);
        run (16);
        expectGreaterThan (out.getMagnitude (0, 0, 128), .001f);
        near (out.getMagnitude (8, 0, 128), 0);
        engine.soundboard().setRoute (1, Soundboard::both);
        run (8);
        expectGreaterThan (out.getMagnitude (8, 0, 128), .001f);
        engine.soundboard().stopAll();
        m.cue[Cue::voice] = { false, -60 };
        m.softwareMonitorEnabled = true;
        engine.setMixerParams (m);
        for (int k = 0; k < 128; ++k) in.setSample (0, k, .1f);
        run (24);
        near (out.getMagnitude (0, 0, 128), 0);
        expectGreaterThan (out.getSample (8, 127), .005f);
        m.softwareMonitorEnabled = false;
        engine.setMixerParams (m);
        run (16);
        near (out.getMagnitude (8, 0, 128), 0);
        in.clear();

        beginTest ("Mixer snapshots retain sends and sidechains without activating hardware, including legacy defaults");
        group.key = key;
        group.release = 345;
        plan.feedback = .45f;
        plan.echoReturn = -3;
        desk.setPlan (plan);
        expect (desk.restore (juce::JSON::parse (juce::JSON::toString (desk.snapshot())), nullptr, error));
        const auto saved = desk.plan();
        expect (! saved.phones[0].enabled && ! saved.phones[1].enabled);
        near (saved.phones[0].gain, 6);
        near (saved.channels[key].phones[1], -6);
        expect (saved.channels[guitar].preEcho);
        expectEquals (saved.groups[0].key, key);
        near (saved.groups[0].release, 345);
        near (saved.feedback, .45f);
        near (saved.echoReturn, -3);
        run();
        near (out.getMagnitude (6, 0, 128), 0);
        beginTest ("Restart disarms both musician outputs and rejects pre-restart fader updates");
        auto stale = desk.plan();
        stale.phones[0].enabled = stale.phones[1].enabled = true;
        desk.setPlan (stale);
        engine.audioDeviceStopped();
        engine.audioDeviceAboutToStart (nullptr);
        expect (! desk.plan().phones[0].enabled && ! desk.plan().phones[1].enabled);
        desk.setPlan (stale);
        run (16);
        near (out.getMagnitude (6, 0, 128), 0);
        near (out.getMagnitude (8, 0, 128), 0);
        beginTest ("Legacy mixer snapshots keep routes open, echo and sidechain off");
        auto legacy = saved.write();
        legacy["channels"].getArray()->getReference (guitar).getDynamicObject()->removeProperty ("echo");
        legacy["groups"].getArray()->getReference (0).getDynamicObject()->removeProperty ("key");
        legacy["groups"].getArray()->getReference (0).getDynamicObject()->removeProperty ("routes");
        expect (desk.restore (legacy, nullptr, error));
        near (desk.plan().channels[guitar].echo, -60);
        expectEquals (desk.plan().groups[0].key, -1);
        expectEquals (desk.plan().groups[0].routes, 15);
    }
};
static ConsoleTests consoleTests;
}
