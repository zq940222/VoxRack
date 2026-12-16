#include "audio/VoxRackEngine.h"

namespace {
using namespace voxrack;
class ConsoleTests final : public juce::UnitTest
{
public:
    ConsoleTests() : UnitTest ("Multi-channel console", "Live") {}
    void runTest() override
    {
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
};
static ConsoleTests consoleTests;
}
