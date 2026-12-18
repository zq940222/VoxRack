#include "state/ReleaseSupport.h"
#include "VoxRackVersion.h"

namespace voxrack {
namespace {
class ReleaseTests final : public juce::UnitTest
{
public:
    ReleaseTests() : juce::UnitTest ("Release readiness") {}
    void runTest() override
    {
        beginTest ("First launch, onboarding progress and clean restart");
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (juce::Uuid().toString());
        ReleaseSession store (dir);
        SessionState session;
        expect (! store.begin (session));
        expect (store.first && ! store.recovery);
        expect (store.guidePage() == 0);
        expect (store.rememberPage (2));
        expectEquals (store.guidePage(), 2);
        expect (store.rememberPage (-1));
        session.snapshot.id = "session";
        session.snapshot.name = "First";
        session.activeId = "A";
        session.stablePlugins = true;
        expect (store.finish (session));
        session.stablePlugins = false;
        ReleaseSession again (dir);
        expect (again.begin (session));
        expect (session.stablePlugins);
        expect (! again.first && ! again.recovery && again.guidePage() == -1);
        beginTest ("Interrupted sessions recover the newest checkpoint without losing the clean snapshot");
        session.activeId = "B";
        expect (again.checkpoint (session));
        ReleaseSession crashed (dir);
        SessionState saved;
        expect (crashed.begin (saved));
        expect (crashed.recovery && saved.activeId == "B");
        expect (crashed.previous (saved) && saved.activeId == "A");
        expect (crashed.finish (saved));
        saved.activeId = "C";
        expect (crashed.finish (saved));
        expect (dir.getChildFile ("session.json").replaceWithText ("invalid"));
        ReleaseSession corrupt (dir);
        expect (corrupt.begin (saved));
        expect (corrupt.recovery && saved.activeId == "A");
        expect (corrupt.finish (saved));
        dir.deleteRecursively();
        beginTest ("Supported rate and block matching, conservative calibration and overload hysteresis");
        expect (AudioHealth::rateFor ({44100., 48000., 96000.}, 48000.) == 48000.);
        expect (AudioHealth::rateFor ({0., 44100., 96000.}, 48000.) == 44100.);
        expect (AudioHealth::rateFor ({}, 48000.) == 0.);
        expect (! AudioHealth::suggestGain (-100.f));
        expect (! AudioHealth::suggestGain (0.f));
        expect (AudioHealth::suggestGain (-18.f).value_or (-1.f) == 6.f);
        expect (AudioHealth::suggestGain (-40.f).value_or (-1.f) == 12.f);
        AudioHealth h;
        h.update (.1, 8);
        expect (! h.busy);
        h.update (.95, 8);
        expect (! h.busy);
        h.update (.95, 8);
        h.update (.95, 9);
        expect (h.busy && h.dropouts == 1);
        for (int i = 0; i < 12; ++i) h.update (.1, 9);
        expect (! h.busy);
        h.update (.1, 0);
        expect (h.dropouts == 1);
        beginTest ("Non-finite microphone data, unconnected first input, irregular blocks and mono output");
        VoxRackEngine e;
        for (const auto rate : { 44100., 48000., 96000. })
        {
            e.prepareForTesting (rate, 127);
            juce::AudioBuffer<float> b (2,1023);
            for (int i = 0; i < 1023; ++i) b.setSample (0,i,0.25f);
            b.setSample (0,5,std::numeric_limits<float>::quiet_NaN());
            b.setSample (0,6,std::numeric_limits<float>::infinity());
            auto* out = b.getWritePointer (1);
            const float* in[] { nullptr, b.getReadPointer (0) };
            e.audioDeviceIOCallbackWithContext (in, 2, &out, 1, 1023, {});
            expect (std::all_of (out, out+1023, [] (float x) { return std::isfinite (x); }));
            expect (b.getMagnitude (1,0,1023) > 0.01f);
            expectWithinAbsoluteError (e.takeInputPeak(), 0.25f, 0.0001f);
            expect (e.takeInputPeak() == 0.f);
        }
        expect (e.invalidInputs() == 6);
        beginTest ("Headphone check cannot leak to program or outlive panic");
        VoxRackEngine check;
        check.prepareForTesting (48000, 128);
        juce::AudioBuffer<float> quiet (2, 1024), cue (2,1024), program (2,1024);
        quiet.clear();
        check.checkHeadphones();
        check.processBlockForTesting (quiet, cue, program);
        expect (cue.getMagnitude (0,0,1024) > .01f && cue.getMagnitude (1,0,1024) < .0001f);
        expect (program.getMagnitude (0,1024) < .0001f);
        check.panic (true);
        check.processBlockForTesting (quiet, cue, program);
        check.panic (false);
        check.processBlockForTesting (quiet, cue, program);
        expect (cue.getMagnitude (0,1024) < .0001f);
        beginTest ("Spectrum only transforms fresh audio and invalidates after device reset");
        LiveAnalysis a;
        a.prepare (44100);
        juce::AudioBuffer<float> signal (1, 2048);
        signal.clear();
        signal.setSample (0, 300, 1.f);
        a.pushEq (signal, false);
        auto frame = a.readSpectrum().pre;
        expect (a.readSpectrum().pre == frame);
        expect (frame[0] > -100.f);
        a.prepare (48000);
        expect (a.readSpectrum().pre[0] <= -100.f);
    }
};
static ReleaseTests releaseTests;
}
}
