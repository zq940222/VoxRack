#include "audio/VocalScore.h"
#include "dsp/Pitch.h"
#include "ui/StudioComponent.h"
#include "state/VoxProject.h"

namespace {
using namespace voxrack;
using File = juce::File;
using Buffer = juce::AudioBuffer<float>;

class VocalScoreTests final : public juce::UnitTest
{
public:
    VocalScoreTests() : UnitTest ("Vocal notes", "Studio") {}

    void runTest() override
    {
        beginTest ("Detect voiced pitches and backing transients, reject silence and cancel safely");
        const auto root = File::getSpecialLocation (File::tempDirectory).getChildFile (juce::Uuid().toString());
        const int rate = 48000;
        MultiStemRecorder rec;
        rec.prepare (rate, 512);
        expect (rec.startRecording (root, RecordStemSelection::fromMask (9), 0));
        Buffer dry (2, 2 * rate), music (2, 2 * rate);
        dry.clear();
        music.clear();
        for (int i = 0; i < 2 * rate; ++i)
        {
            const double t = static_cast<double> (i) / rate;
            const double hz = t >= .15 && t < .47 ? 220 : t >= .685 && t < 1.04 ? 326 : t >= 1.29 && t < 1.75 ? 440 : 0;
            const float v = .25f * static_cast<float> (std::sin (juce::MathConstants<double>::twoPi * hz * t));
            for (int c = 0; c < 2; ++c)
            {
                dry.setSample (c, i, v);
                if (i % 24000 < 960) music.setSample (c, i, static_cast<float> (.4 * std::sin (i * .35)));
            }
        }
        Stem::Inputs sources {};
        sources[Stem::backing] = &music;
        rec.pushAudioBlock (dry, dry, dry, 0, sources);
        rec.stopRecording();
        auto t = StudioTake::scan (root).at (0);
        VocalScore score;
        StudioJob job;
        expect (score.analyse (t, 0, 0, 4800, job).failed());
        expect (score.analyse (t, 1, 0, t.frames, job).failed());
        job.cancel = true;
        expect (score.analyse (t, 0, 0, t.frames, job).failed());
        job.cancel = false;
        expect (score.analyse (t, 0, 0, t.frames, job).wasOk());
        expectEquals (static_cast<int> (score.notes.size()), 3);
        if (score.notes.size() != 3) { root.deleteRecursively(); return; }
        expectEquals (static_cast<int> (score.beats.size()), 4);
        expectWithinAbsoluteError (score.notes[0].centre, 5700, 4);
        expectWithinAbsoluteError (score.notes[1].centre, 6381, 5);
        expectWithinAbsoluteError (score.notes[2].centre, 6900, 4);
        expect (! score.changed());
        expect (score.split (0, 14400) && score.notes.size() == 4);
        expect (score.changed(), "A split must be savable before changing pitch");
        auto incompatible = score;
        incompatible.notes[1].level = -40;
        expect (! incompatible.merge (0), "Never discard a different right-side gain");
        expect (! score.split (0, score.notes[0].start));
        expect (score.merge (0) && score.notes.size() == 3);
        expect (! score.merge (2));
        expect (! score.changed());

        beginTest ("Align onsets against beat, anchor and backing while preserving monotone time");
        auto timing = score;
        timing.align (1, 0, 12000, 1);
        expect (timing.notes[1].onset() == 36000);
        timing.align (1, 1200, 12000, 1);
        expect (timing.notes[1].onset() == 37200);
        timing.align (1, 0, 12000, .5);
        expectWithinAbsoluteError (timing.notes[1].onset(), (score.notes[1].start + 36000) / 2, Frame (1));
        timing.beats = { 8000, 30800, 63000 };
        timing.alignBacking (0, 1);
        expect (timing.notes[0].onset() == 8000);
        timing.alignBacking (1, 1);
        expect (timing.notes[1].onset() == 30800);
        timing.beats = { 30000 };
        timing.move (0, -6000);
        const auto moved = timing.notes[0].onset();
        timing.alignBacking (0, 1);
        expect (timing.notes[0].onset() == moved && moved > 0);
        timing.move (2, -999999);
        const auto map = timing.warp();
        expect (map.inputAt (0) == 0 && map.outputAt (t.frames) == t.frames);
        for (const auto& n : timing.notes) expect (map.inputAt (n.onset()) == n.start);
        for (Frame p = 0; p < t.frames; p += 701)
            expectWithinAbsoluteError (map.inputAt (map.outputAt (p)), p, Frame (1));

        beginTest ("Render target pitch and time, bypass unchanged audio, roundtrip timeline and stems");
        const auto original = t;
        const auto baseline = score;
        const auto before = t.edit.timeline;
        score.notes[0].shift = 300;
        score.align (1, 0, 12000, 1);
        File printed;
        job.cancel = true;
        expect (job.printNotes (t, score, printed).failed() && printed == File() && t.edit.timeline == before);
        job.cancel = false;
        const auto result = job.printNotes (t, score, printed);
        expect (result.wasOk(), result.getErrorMessage());
        expect (printed.existsAsFile() && t.save());
        auto after = StudioTake::scan (root).at (0);
        expect (after.frames == t.frames && after.edit.timeline.lanes.size() == 1);
        StudioReader reader;
        after.edit.solo = 1;
        expect (reader.open (after));
        Buffer out (2, 2 * rate);
        expect (reader.read (out, 0, out.getNumSamples()));
        auto frequency = [&] (int start)
        {
            PitchTracker tracker;
            tracker.prepare (rate);
            for (int i = start; i < start + 4800; ++i) tracker.push (out.getSample (0, i));
            return tracker.hz;
        };
        expectWithinAbsoluteError (frequency (12000), 261.63f, 2.5f);
        expectWithinAbsoluteError (frequency (39800), 326.f, 3.f);
        expectWithinAbsoluteError (frequency (72000), 440.f, 1.f);
        int onset = 28000;
        while (onset < 45000 && std::abs (out.getSample (0, onset)) < .07f) ++onset;
        expectWithinAbsoluteError (onset, 36000, 1000);
        out.addFrom (0, 70000, dry, 0, 70000, 10000, -1);
        expectLessThan (out.getMagnitude (0, 70000, 10000), .00001f);
        after.edit.solo = 8;
        expect (reader.open (after) && reader.read (out, 0, 2 * rate));
        out.addFrom (0, 0, music, 0, 0, 2 * rate, -1);
        expectLessThan (out.getMagnitude (0, 0, 2 * rate), .00001f);
        const auto stems = root.getChildFile ("Rendered");
        expect (job.renderStems (t, stems).wasOk());
        const auto imported = root.getChildFile ("Copy");
        expect (VoxProject::copyTake (t.folder, imported).wasOk());
        auto copy = StudioTake::scan (imported).at (0);
        expect (juce::JSON::parse (copy.folder.getChildFile ("studio.json"))["vocalEdits"].isArray(),
                "Imported projects should retain editable notes");
        copy.edit.solo = 1;
        expect (reader.open (copy) && reader.read (out, 0, 2 * rate));
        expectWithinAbsoluteError (frequency (12000), 261.63f, 2.5f);
        reader = {};
        beginTest ("Curve interpolation, cuts and independent transpositions survive a merge");
        auto bent = baseline;
        bent.notes[0].bends = { { 9600, 0 }, { 12000, 300 }, { 16800, 300 }, { 20400, 0 } };
        expectWithinAbsoluteError (bent.correction (bent.notes[0], 57, 10800), 1.5f, .001f);
        expectWithinAbsoluteError (bent.correction (bent.notes[0], 0, 10800), 0.f, .001f);
        expect (bent.split (0, 14400));
        expectWithinAbsoluteError (bent.notes[0].bendAt (14400), 300.f, .01f);
        expectWithinAbsoluteError (bent.notes[1].bendAt (14400), 300.f, .01f);
        bent.notes[1].shift = -100;
        expect (bent.merge (0));
        expectWithinAbsoluteError (bent.notes[0].bendAt (14399), 300.f, .01f);
        expectWithinAbsoluteError (bent.notes[0].bendAt (14400), 200.f, .01f);
        expectWithinAbsoluteError (bent.notes[0].bendAt (20400), -100.f, .01f);
        auto invalid = bent;
        invalid.notes[0].bends[-1] = 1;
        expect (invalid.validate().failed());
        invalid = bent;
        invalid.notes[0].formant = 1201;
        expect (invalid.validate().failed());

        beginTest ("Save cuts without audio and re-edit from raw samples across project copies");
        VocalScore reopened;
        expect (reopened.open (copy, 0, 10000, 17000, job).wasOk());
        expect (reopened.notes == score.notes && copy.edit.timeline == before && copy.edit.vocalEdits.empty());
        auto cut = baseline;
        expect (cut.split (0, 14400));
        File silent;
        expect (job.printNotes (copy, cut, silent).wasOk() && silent == File() && copy.save());
        auto cuts = StudioTake::scan (imported).at (0);
        expect (cuts.edit.timeline == before && cuts.edit.vocalEdits.size() == 1);
        expect (reopened.open (cuts, 0, 0, cuts.frames, job).wasOk() && reopened.notes == cut.notes);
        expect (reopened.merge (0) && ! reopened.changed());
        auto direct = original;
        auto curveEdit = baseline;
        curveEdit.notes[0].bends = { { 9600, 300 }, { 18000, 300 }, { 21000, 0 } };
        curveEdit.notes[1].formant = -240;
        curveEdit.notes[1].stability = 75;
        curveEdit.moveEnd (1, -1200);
        expect (job.printNotes (cuts, curveEdit, silent).wasOk() && cuts.save());
        auto printedCurve = StudioTake::scan (imported).at (0);
        printedCurve.edit.solo = 1;
        expect (reader.open (printedCurve) && reader.read (out, 0, 2 * rate));
        expectWithinAbsoluteError (frequency (12000), 261.63f, 3.f);
        reader = {};
        auto altered = printedCurve;
        expect (altered.edit.timeline.split (1, altered.original(), 15000));
        expect (altered.edit.vocalEdits.size() == 1 && altered.edit.vocalEdits.front()->matchingLanes (altered) == 0);
        const auto alteredTimeline = altered.edit.timeline;
        expect (reopened.open (altered, 0, 0, altered.frames, job).wasOk());
        expect (reopened.editOrigin == VocalScore::Origin::stale && altered.edit.timeline == alteredTimeline);
        expect (reopened.open (printedCurve, 0, 0, printedCurve.frames, job).wasOk());
        expect (reopened.notes == curveEdit.notes && printedCurve.edit.timeline == before);
        reopened.notes[0].bends[9600] = -100;
        curveEdit.notes[0].bends[9600] = -100;
        expect (job.printNotes (printedCurve, reopened, silent).wasOk());
        expect (job.printNotes (direct, curveEdit, silent).wasOk());
        direct.edit.solo = 1;
        Buffer once (2, 2 * rate);
        expect (reader.open (direct) && reader.read (once, 0, 2 * rate));
        expect (reader.open (printedCurve) && reader.read (out, 0, 2 * rate));
        for (int channel = 0; channel < 2; ++channel)
        {
            once.addFrom (channel, 0, out, channel, 0, 2 * rate, -1);
            expectWithinAbsoluteError (once.getMagnitude (channel, 0, 2 * rate), 0.f, 0.f);
        }
        reader = {};

        beginTest ("Non-overlapping vocal edits preserve one another and ignore malformed metadata");
        auto multiple = original;
        VocalScore verse, chorus;
        expect (verse.open (multiple, 0, 0, rate, job).wasOk());
        verse.notes[0].shift = -125;
        expect (job.printNotes (multiple, verse, silent).wasOk());
        expect (chorus.open (multiple, 0, rate, rate * 2, job).wasOk());
        chorus.notes.back().shift = 200;
        expect (job.printNotes (multiple, chorus, silent).wasOk());
        expectEquals (static_cast<int> (multiple.edit.vocalEdits.size()), 2);
        expect (reopened.open (multiple, 0, 0, multiple.frames, job).failed());
        expect (reopened.open (multiple, 0, 0, rate, job).wasOk() && reopened.notes == verse.notes);
        expect (multiple.edit.vocalEdits.size() == 1 && multiple.edit.vocalEdits.front()->matchingLanes (multiple) == 1);
        if (! multiple.edit.vocalEdits.empty())
        {
            auto bad = multiple.edit.vocalEdits.front()->encode();
            bad.getDynamicObject()->setProperty ("last", -1);
            expect (! VocalEdit::decode (bad, multiple));
        }

        beginTest ("Diatonic harmonies follow edited notes, root, mode and octave boundaries");
        auto melodyEdit = baseline;
        auto& first = melodyEdit.notes[0];
        first.above = first.below = 2;
        first.centre = 6000;
        expectEquals (first.interval (StudioLane::upper), 400);
        expectEquals (first.interval (StudioLane::lower), -300);
        first.minor = true;
        expectEquals (first.interval (StudioLane::upper), 300);
        expectEquals (first.interval (StudioLane::lower), -400);
        first.root = 9;
        first.centre = 6900;
        expectEquals (first.interval (StudioLane::upper), 300);
        first.shift = 200;
        expectEquals (first.interval (StudioLane::upper), 300);
        first.above = 7;
        expectEquals (first.interval (StudioLane::upper), 1200);
        melodyEdit.tune (1, 0, false, 1.);
        expectEquals (melodyEdit.notes[1].centre + melodyEdit.notes[1].shift, 6400);
        first.stability = 50;
        expectWithinAbsoluteError (melodyEdit.correction (first, 69.4f), 1.8f, .001f);
        expectWithinAbsoluteError (melodyEdit.correction (first, 0), 2.f, .001f);

        beginTest ("Tempo and phase fit, independent release anchors and legato limits");
        const auto tempo = baseline.detectTempo();
        expect (tempo.has_value());
        if (tempo)
        {
            expectWithinAbsoluteError (tempo->bpm, 120., .1);
            expectWithinAbsoluteError (tempo->phase, Frame (0), Frame (1));
        }
        auto elastic = baseline;
        elastic.beats = { 1450, 31440, 61460, 91450 };
        const auto slower = elastic.detectTempo();
        expect (slower.has_value());
        if (slower)
        {
            expectWithinAbsoluteError (slower->bpm, 96., .1);
            expectWithinAbsoluteError (slower->phase, Frame (1450), Frame (10));
        }
        elastic.beats.resize (3);
        expect (! elastic.detectTempo());
        elastic.quantizeEnd (0, 0, 12000, 1);
        expectEquals (elastic.warp().outputAt (first.end), Frame (24000));
        expectEquals (elastic.notes[1].onset(), baseline.notes[1].start);
        expect (elastic.split (0, 14400));
        elastic.moveEnd (0, 2400);
        expectEquals (elastic.notes[1].onset(), Frame (16800));
        expectEquals (elastic.warp().outputAt (14400), Frame (16800));
        expect (elastic.merge (0));
        expectEquals (elastic.warp().outputAt (first.end), Frame (24000));
        elastic.moveEnd (0, 999999);
        elastic.move (0, -999999);
        const auto clamped = elastic.warp();
        for (size_t i = 1; i < clamped.anchors.size(); ++i)
        {
            const auto a = clamped.anchors[i-1], b = clamped.anchors[i];
            expect (a.output < b.output && 2*(b.output-a.output) >= b.source-a.source &&
                    b.output-a.output <= 2*(b.source-a.source));
        }

        beginTest ("Align doubles by ordered pitch matches, skip missing notes and preserve edits");
        auto guide = baseline;
        guide.notes.erase (guide.notes.begin()+1);
        for (auto& n : guide.notes) { n.start += 2400; n.end += 1440; n.centre -= 1200; }
        auto aligned = baseline;
        aligned.notes[0].formant = 110;
        expectEquals (aligned.alignDouble (guide, 0., true), 0);
        expectEquals (aligned.alignDouble (guide, .5, false), 2);
        expect (aligned.notes[0].offset == 1200 && ! aligned.notes[0].tail);
        expectEquals (aligned.alignDouble (guide, 1., true), 2);
        expect (aligned.validate().wasOk() && aligned.notes[1] == baseline.notes[1]);
        expect (aligned.notes[2].offset == 2400 && aligned.notes[0].tail == 1440 && aligned.notes[0].formant == 110);

        beginTest ("A chord change inside one held vowel changes the printed harmony and survives reopening");
        auto followTake = original;
        auto& chords = followTake.edit.music.chords;
        expect (chords.put (0., {0, 0}) && chords.put (1.52, {2, 0}));
        auto following = baseline;
        following.chords = chords;
        auto& held = following.notes[2];
        held.above = 2;
        held.follow = true;
        expectEquals (following.interval (held, StudioLane::upper, 70000), 300);
        expectEquals (following.interval (held, StudioLane::upper, 78000), 500);
        std::vector<File> voices;
        expect (job.printVoices (followTake, following, voices).wasOk());
        followTake.edit.solo = 1 << StudioLane::upper;
        expect (reader.open (followTake) && reader.read (out, 0, 2 * rate));
        expectWithinAbsoluteError (frequency (65300), 523.25f, 4.f);
        expectWithinAbsoluteError (frequency (76500), 587.33f, 4.f);
        reader = {};
        expect (followTake.save());
        auto chordTake = StudioTake::scan (root).at (0);
        VocalScore resumed;
        expect (resumed.open (chordTake, 0, 0, chordTake.frames, job).wasOk() && resumed.notes == following.notes && ! resumed.refreshHarmony);
        auto outside = followTake;
        outside.edit.music.chords.put (1.95, { 1, 0 });
        expect (resumed.open (outside, 0, 0, outside.frames, job).wasOk() && ! resumed.refreshHarmony,
                "Changes after a held note should not require another print");
        followTake.edit.music.chords.put (1.52, { 7, 0 });
        expect (resumed.open (followTake, 0, 0, followTake.frames, job).wasOk() && resumed.refreshHarmony);
        expect (resumed.interval (resumed.notes.back(), StudioLane::upper, 78000) == 200);

        std::vector<File> refreshed;
        expect (job.printVoices (followTake, resumed, refreshed).wasOk());
        followTake.edit.solo = 1 << StudioLane::upper;
        expect (reader.open (followTake) && reader.read (out, 0, 2 * rate));
        expectWithinAbsoluteError (frequency (76500), 493.88f, 4.f);
        reader = {};
        if (! followTake.edit.vocalEdits.empty())
        {
            auto legacy = followTake.edit.vocalEdits.front()->encode();
            legacy.getDynamicObject()->removeProperty ("followChords");
            legacy.getDynamicObject()->removeProperty ("chordSignature");
            const auto restored = VocalEdit::decode (legacy, followTake);
            expect (restored && ! restored->notes.back().follow && restored->notes.back().above == 2);
        }

        beginTest ("Printed harmonies are separate, follow note timing and level, leave rests silent and export intact");
        auto trio = baseline;
        auto session = original;
        trio.notes[0].above = trio.notes[0].below = 2;
        trio.notes[2].above = trio.notes[2].below = 2;
        trio.notes[0].level = -60;
        trio.moveEnd (0, -4800);
        std::vector<File> created;
        job.cancel = true;
        expect (job.printVoices (session, trio, created).failed() && created.empty() && session.edit.timeline == before);
        job.cancel = false;
        auto printedVoices = job.printVoices (session, trio, created);
        expect (printedVoices.wasOk(), printedVoices.getErrorMessage());
        expectEquals (static_cast<int> (created.size()), 3);
        expectEquals (session.mask, original.mask | StudioLane::harmonies);
        expect (session.frames == original.frames && session.save());
        auto savedTrio = StudioTake::scan (root).at (0);
        expectEquals (savedTrio.mask, session.mask);
        expect (! savedTrio.invalidTimeline);
        for (int lane : { int (Stem::dry), int (StudioLane::upper), int (StudioLane::lower) })
        {
            savedTrio.edit.solo = 1 << lane;
            expect (reader.open (savedTrio) && reader.read (out, 0, 2 * rate));
            const bool high = lane == StudioLane::upper;
            const bool lead = lane == Stem::dry;
            expectWithinAbsoluteError (frequency (10200), lead ? 220.f : high ? 261.63f : 174.61f, 3.f);
            expectWithinAbsoluteError (frequency (72000), lead ? 440.f : high ? 523.25f : 349.23f, 3.f);
            const float expected = .25f * juce::Decibels::decibelsToGain (lead ? -6.f : -15.f);
            expectWithinAbsoluteError (out.getMagnitude (0, 11500, 2400), expected, .025f);
            expectLessThan (out.getMagnitude (0, 20000, 2000), .01f);
            if (! lead) expectLessThan (out.getMagnitude (0, 34000, 12500), .00001f);
        }
        reader = {};
        const auto exportDir = root.getChildFile ("HarmonyStems");
        expect (job.renderStems (session, exportDir).wasOk());
        expectEquals (exportDir.getNumberOfChildFiles (File::findFiles, "*.wav"), 4);
        const auto copyFolder = root.getChildFile ("HarmonyCopy");
        expect (VoxProject::copyTake (session.folder, copyFolder).wasOk());
        auto migrated = StudioTake::scan (copyFolder).at (0);
        expectEquals (migrated.mask, session.mask);
        migrated.edit.solo = 1 << StudioLane::upper;
        expect (reader.open (migrated) && reader.read (out, 0, 2 * rate));
        expectWithinAbsoluteError (frequency (72000), 523.25f, 3.f);
        reader = {};
        beginTest ("An independently trimmed harmony remains on the timeline when reopening the lead");
        auto trimmed = migrated;
        const auto highBit = 1 << StudioLane::upper;
        expect (trimmed.edit.timeline.erase (highBit, trimmed.original(), 15000, 18000, false));
        const auto independent = trimmed.edit.timeline.lanes.at (StudioLane::upper);
        expect (reopened.open (trimmed, 0, 0, trimmed.frames, job).wasOk());
        expect (reopened.harmonyMask() == (1 << StudioLane::lower));
        expect (reopened.notes[0].level == -60 && ! trimmed.edit.timeline.lanes.count (Stem::dry));
        expect (trimmed.edit.timeline.lanes.at (StudioLane::upper) == independent);
        expect (! trimmed.edit.timeline.lanes.count (StudioLane::lower));
        expect (job.printNotes (trimmed, reopened, silent).failed());
        beginTest ("Harmony-only rendering leaves the lead intact");
        auto harmonyOnly = baseline;
        harmonyOnly.notes[1].above = 4;
        session = original;
        created.clear();
        expect (job.printVoices (session, harmonyOnly, created).wasOk());
        expectEquals (static_cast<int> (created.size()), 1);
        expect (! session.edit.timeline.lanes.count (Stem::dry));
        expectEquals (session.mask, original.mask | (1 << StudioLane::upper));
        session.apply (original.edit);
        expectEquals (session.mask, original.mask);

        beginTest ("Formant shift moves the harmonic envelope without transposing the fundamental");
        const auto vowels = root.getChildFile ("Vowels");
        expect (rec.startRecording (vowels, RecordStemSelection::fromMask (1), 0));
        for (int i = 0; i < 2 * rate; ++i)
        {
            const auto phase0 = juce::MathConstants<double>::twoPi * i * 160 / rate;
            double sample = .13 * std::sin (phase0);
            for (int h = 2; h <= 24; ++h)
                sample += (.007 + .06 * std::exp (-std::pow ((h - 7.) / 2.5, 2))) * std::sin (phase0 * h);
            for (int c = 0; c < 2; ++c) dry.setSample (c, i, static_cast<float> (sample));
        }
        rec.pushAudioBlock (dry, dry, dry, 0, {});
        rec.stopRecording();
        const auto vowel = StudioTake::scan (vowels).at (0);
        VocalScore timbre;
        expect (timbre.analyse (vowel, 0, 0, vowel.frames, job).wasOk());
        auto centroid = [&] (int formant)
        {
            auto voice = vowel;
            for (auto& note : timbre.notes) note.formant = formant;
            if (formant) expect (job.printNotes (voice, timbre, silent).wasOk());
            expect (reader.open (voice) && reader.read (out, 0, 2 * rate));
            expectWithinAbsoluteError (frequency (12000), 160.f, 2.f);
            double mass = 0, moment = 0;
            for (int h = 2; h <= 24; ++h)
            {
                double re = 0, im = 0;
                for (int i = 0; i < 4800; ++i)
                {
                    const double angle = juce::MathConstants<double>::twoPi * 160 * i * h / rate;
                    re += out.getSample (0, i + 12000) * std::cos (angle);
                    im += out.getSample (0, i + 12000) * std::sin (angle);
                }
                mass += re * re + im * im;
                moment += h * 160 * (re * re + im * im);
            }
            return moment / mass;
        };
        const double reference = centroid (0);
        expectLessThan (centroid (-500), reference - 50);
        expectGreaterThan (centroid (500), reference + 50);
        reader = {};

        beginTest ("Stability reduces measured vibrato on a sustained tone without moving its centre");
        const auto vibrato = root.getChildFile ("Vibrato");
        expect (rec.startRecording (vibrato, RecordStemSelection::fromMask (1), 0));
        double carrier = 0;
        for (int i = 0; i < dry.getNumSamples(); ++i)
        {
            const auto angle = juce::MathConstants<double>::twoPi * i / rate;
            carrier += juce::MathConstants<double>::twoPi * 330 * std::exp2 (.025 * std::sin (angle * 5)) / rate;
            for (int channel = 0; channel < 2; ++channel) dry.setSample (channel, i, static_cast<float> (.25 * std::sin (carrier)));
        }
        rec.pushAudioBlock (dry, dry, dry, 0, {});
        rec.stopRecording();
        auto sustained = StudioTake::scan (vibrato).at (0);
        VocalScore steady;
        expect (steady.analyse (sustained, 0, 0, sustained.frames, job).wasOk());
        expectEquals (static_cast<int> (steady.notes.size()), 1);
        for (auto& note : steady.notes) note.stability = 100;
        File adjusted;
        expect (job.printNotes (sustained, steady, adjusted).wasOk());
        VocalScore measured;
        expect (measured.analyse (sustained, 0, 0, sustained.frames, job).wasOk());
        auto spread = [] (const VocalScore& data)
        {
            double sum = 0;
            int count = 0;
            for (const auto& point : data.curve)
                if (point.time >= 9600 && point.time < 86400 && point.midi > 0)
                {
                    const double error = point.midi - PitchTracker::midi (330);
                    sum += error * error;
                    ++count;
                }
            return count >= 150 ? std::sqrt (sum / count) : 100.;
        };
        expectGreaterThan (spread (steady), .15);
        expectLessThan (spread (measured), spread (steady) * .65);
        beginTest ("Shift a recorded double against another lane, audition, undo and re-open");
        {
            const auto folder = root.getChildFile ("Double");
            auto raw = original;
            raw.edit.solo = 1;
            expect (reader.open (raw) && reader.read (dry, 0, 2 * rate));
            reader = {};
            Buffer late (2, 2 * rate);
            late.clear();
            constexpr int delay = 2880;
            for (int c = 0; c < 2; ++c) late.copyFrom (c, delay, dry, c, 0, 2 * rate - delay);
            expect (rec.startRecording (folder, RecordStemSelection::fromMask (3), 0));
            rec.pushAudioBlock (late, dry, dry, 0);
            rec.stopRecording();
            auto take = StudioTake::scan (folder).at (0);
            take.edit.solo = 1;
            take.edit.music.chords.put (0, {0, 0});
            take.edit.music.chords.put (1., {2, 0});
            expect (take.save());
            VoxRackEngine engine;
            engine.prepareForTesting (rate, 128);
            PluginManager plugins;
            VoxRackLookAndFeel look;
            StudioComponent studio (engine, plugins, folder);
            studio.setLookAndFeel (&look);
            studio.setSize (1120, 640);
            studio.refresh();
            auto* open = dynamic_cast<juce::TextButton*> (studio.findChildWithID ("editNotes"));
            if (! open) { expect (false); return; }
            open->onClick();
            auto* editor = studio.findChildWithID ("vocalEditor");
            if (! editor) { expect (false); return; }
            auto waitFor = [&] (const auto& ready)
            {
                for (int k = 0; k < 800 && ! ready(); ++k) { juce::Thread::sleep (5); studio.tick(); }
                expect (ready());
            };
            auto button = [&] (const char* id) { return dynamic_cast<juce::TextButton*> (editor->findChildWithID (id)); };
            auto* align = button ("alignDouble");
            auto* apply = button ("applyNotes");
            auto* referenceBox = dynamic_cast<juce::ComboBox*> (editor->findChildWithID ("referenceVoice"));
            if (! align || ! apply || ! referenceBox) { expect (false); return; }
            waitFor ([&] { return align->isEnabled(); });
            expect (referenceBox->getNumItems() == 1 && referenceBox->getSelectedId() == Stem::wet+1);
            expect (button ("followChords")->getToggleState());
            align->onClick();
            waitFor ([&] { return align->isEnabled(); });
            expect (apply->isEnabled());
            expect (editor->keyPressed (juce::KeyPress ('Z', juce::ModifierKeys::commandModifier, 0)));
            expect (! apply->isEnabled());
            expect (editor->keyPressed (juce::KeyPress ('Z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0)));
            button ("compareVoice")->setToggleState (true, juce::dontSendNotification);
            button ("harmonyAll")->onClick();
            const auto png = juce::SystemStats::getEnvironmentVariable ("VOXRACK_CHORD_SNAPSHOT", {});
            if (png.isNotEmpty())
            {
                juce::FileOutputStream image { File (png).getSiblingFile ("v28-harmony.png") };
                image.setPosition (0);
                image.truncate();
                expect (juce::PNGImageFormat().writeImageToStream (studio.createComponentSnapshot (studio.getLocalBounds()), image));
            }
            button ("previewNotes")->onClick();
            waitFor ([&] { return engine.studio().playing(); });
            apply->onClick();
            waitFor ([&] { return ! studio.busy(); });
            auto resultTake = StudioTake::scan (folder).at (0);
            expect (resultTake.edit.timeline.lanes.count (Stem::wet) == 0);
            resultTake.edit.solo = 1;
            expect (reader.open (resultTake) && reader.read (out, 0, 2 * rate));
            int firstSound = 0;
            while (firstSound < rate && std::abs (out.getSample (0, firstSound)) < .07f) ++firstSound;
            expectWithinAbsoluteError (firstSound, 7200 + delay/5, 700);
            expectWithinAbsoluteError (frequency (11700), 220.f, 3.f);
            reader = {};
            VocalScore reopenedDouble;
            expect (reopenedDouble.open (resultTake, 0, 0, resultTake.frames, job).wasOk());
            expect (reopenedDouble.editOrigin == VocalScore::Origin::saved && ! reopenedDouble.refreshHarmony);
            expect (reopenedDouble.notes.size() == 3 && reopenedDouble.notes.front().follow);
            if (! reopenedDouble.notes.empty()) expectWithinAbsoluteError (reopenedDouble.notes.front().offset, Frame (-2304), Frame (500));
            expect (reader.open (resultTake) && reader.read (out, 0, 2 * rate));
            out.addFrom (0, 0, late, 0, 0, 2 * rate, -1.f);
            expectLessThan (out.getMagnitude (0, 0, 2 * rate), .00001f);
            reader = {};
        }

        beginTest ("Note editor gestures, preview cancellation, Apply and studio undo");
        const auto demo = root.getChildFile ("Example");
        expect (rec.startRecording (demo, RecordStemSelection::fromMask (9), 0));
        double phase = 0;
        const double melody[] { 220, 247, 294, 329, 293, 261, 277, 247 };
        for (int j = 0; j < dry.getNumSamples(); ++j)
        {
            const double t0 = static_cast<double> (j) / rate;
            const double hz = melody[j / 12000] * (1 + .012 * std::sin (t0 * 30) + .015 * std::sin (t0 * 16));
            phase += juce::MathConstants<double>::twoPi * hz / rate;
            float v = j % 12000 > 1500 ? static_cast<float> (.24 * std::sin (phase) + .07 * std::sin (phase*2)) : 0;
            for (int c = 0; c < 2; ++c) dry.setSample (c, j, v);
        }
        rec.pushAudioBlock (dry, dry, dry, 0, sources);
        rec.stopRecording();
        {
            VoxRackEngine engine;
            engine.prepareForTesting (rate, 128);
            PluginManager plugins;
            StudioComponent studio (engine, plugins, demo);
            studio.setSize (1120, 640);
            studio.refresh();
            auto* open = dynamic_cast<juce::TextButton*> (studio.findChildWithID ("editNotes"));
            expect (studio.findChildWithID ("chordTrack") != nullptr, "Open the chord track");
            expect (open && open->isEnabled());
            if (! open) return;
            auto await = [&] (const auto& ready)
            {
                for (int i = 0; i < 500 && ! ready(); ++i) { juce::Thread::sleep (5); studio.tick(); }
                expect (ready());
            };
            for (int pass = 0; pass < 2; ++pass)
            {
                open->onClick();
                auto* editor = studio.findChildWithID ("vocalEditor");
                expect (editor && studio.busy());
                if (! editor) return;
                auto* cents = dynamic_cast<juce::Slider*> (editor->findChildWithID ("noteCents"));
                auto* time = dynamic_cast<juce::Slider*> (editor->findChildWithID ("noteTime"));
                auto* preview = dynamic_cast<juce::TextButton*> (editor->findChildWithID ("previewNotes"));
                auto* finish = dynamic_cast<juce::TextButton*> (editor->findChildWithID (pass ? "applyNotes" : "discardNotes"));
                expect (cents && time && preview && finish);
                if (! cents || ! time || ! preview || ! finish) return;
                await ([&] { return cents->isEnabled(); });
                auto gesture = [&] (int x, int dx, int dy)
                {
                    auto event = [&] (int deltaX, int deltaY)
                    {
                        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                            { static_cast<float> (x + deltaX), static_cast<float> (300 + deltaY) }, juce::ModifierKeys::leftButtonModifier,
                            1.f, 0.f, 0.f, 0.f, 0.f, editor, editor, juce::Time::getCurrentTime(),
                            { static_cast<float> (x), 300.f }, juce::Time::getCurrentTime(), 1, true);
                    };
                    editor->mouseDown (event (0, 0));
                    editor->mouseDrag (event (dx, dy));
                    editor->mouseUp (event (dx, dy));
                };
                gesture (272, 0, -55);
                expect (cents->getValue() >= 100);
                gesture (525, 22, 0);
                expect (time->getValue() > 20);
                expect (editor->keyPressed (juce::KeyPress (juce::KeyPress::upKey, 0, 0)));
                expectWithinAbsoluteError (cents->getValue(), 100., .01);
                auto button = [&] (const char* id) { return dynamic_cast<juce::TextButton*> (editor->findChildWithID (id)); };
                expect (button ("followChords") && button ("alignDouble") && editor->findChildWithID ("referenceVoice"), "Chord following and doubles");
                auto slider = [&] (const char* id) { return dynamic_cast<juce::Slider*> (editor->findChildWithID (id)); };
                expect (button ("harmonyAll") && button ("detectTempo") && slider ("noteGain") && slider ("noteTail"));
                expect (slider ("noteFormant") && button ("editCurve") && button ("resetCurve") && button ("resetAll"),
                        "Pitch control points, formants and restore controls");
                if (auto* formant = slider ("noteFormant"))
                {
                    formant->setValue (2.5, juce::sendNotificationSync);
                    auto* draw = button ("editCurve");
                    draw->setToggleState (true, juce::dontSendNotification);
                    gesture (525, 0, -36);
                    expect (button ("resetCurve")->isEnabled());
                    button ("resetCurve")->onClick();
                    expect (! button ("resetCurve")->isEnabled());
                    editor->keyPressed (juce::KeyPress ('Z', juce::ModifierKeys::commandModifier, 0));
                    expect (button ("resetCurve")->isEnabled());
                    draw->setToggleState (false, juce::dontSendNotification);
                    expect (editor->keyPressed (juce::KeyPress ('S', 0, 0)));
                    expect (editor->keyPressed (juce::KeyPress ('M', 0, 0)));
                }
                button ("detectTempo")->onClick();
                expectWithinAbsoluteError (slider ("tempo")->getValue(), 120., .1);
                slider ("noteGain")->setValue (-3.0, juce::sendNotificationSync);
                slider ("noteStability")->setValue (30., juce::sendNotificationSync);
                slider ("noteTail")->setValue (-20., juce::sendNotificationSync);
                button ("tuneScale")->onClick();
                button ("harmonyAll")->onClick();
                expect (button ("soloHarmony")->isEnabled());
                button ("clearHarmony")->onClick();
                expect (! button ("soloHarmony")->isEnabled());
                expect (editor->keyPressed (juce::KeyPress ('Z', juce::ModifierKeys::commandModifier, 0)));
                expect (button ("soloHarmony")->isEnabled());
                studio.setSize (1012, 512);
                for (auto* child : editor->getChildren())
                {
                    expect (editor->getLocalBounds().contains (child->getBounds()) && child->getHeight() >= 22);
                    for (auto* other : editor->getChildren())
                        if (child != other && child->getBounds().intersects (other->getBounds()))
                            expect (false, "Overlapping editor controls");
                }
                studio.setSize (1120, 640);
                const auto snapshot = studio.createComponentSnapshot (studio.getLocalBounds());
                expect (snapshot.isValid());
                const auto png = juce::SystemStats::getEnvironmentVariable ("VOXRACK_NOTES_SNAPSHOT", {});
                if (pass && png.isNotEmpty())
                {
                    juce::FileOutputStream stream { File (png) };
                    stream.setPosition (0);
                    stream.truncate();
                    expect (juce::PNGImageFormat().writeImageToStream (snapshot, stream));
                }
                expect (preview->isEnabled());
                preview->onClick();
                await ([&] { return engine.studio().playing(); });
                expect (StudioTake::scan (demo).at (0).edit.timeline.lanes.empty());
                if (pass)
                {
                    slider ("noteGain")->setValue (-5.0, juce::sendNotificationSync);
                    expect (! engine.studio().playing());
                    expectEquals (rec.getLastRecordingDirectory().getNumberOfChildFiles (File::findFiles, "clip_*.wav"), 0);
                    button ("soloHarmony")->setToggleState (true, juce::dontSendNotification);
                    button ("soloHarmony")->onClick();
                    await ([&] { return engine.studio().playing(); });
                }
                finish->onClick();
                studio.tick();
                expect (! studio.busy() && ! engine.studio().playing());
                const auto saved = StudioTake::scan (demo).at (0);
                expectEquals (saved.folder.getNumberOfChildFiles (File::findFiles, "clip_*.wav"), 3 * pass);
                expect (saved.edit.timeline.lanes.empty() == ! pass);
                expectEquals (saved.mask, pass ? 9 | StudioLane::harmonies : 9);
                if (pass)
                {
                    expectEquals (saved.edit.audible (saved.mask), saved.mask);
                    auto sample = saved;
                    sample.edit.solo = 1 | StudioLane::harmonies;
                    const auto mixFile = demo.getChildFile ("trio.wav");
                    expect (job.render (sample, mixFile, false, 0).wasOk());
                    juce::AudioFormatManager formats;
                    formats.registerBasicFormats();
                    std::unique_ptr<juce::AudioFormatReader> mix (formats.createReaderFor (mixFile));
                    expect (mix && mix->lengthInSamples == sample.frames && mix->numChannels == 2);
                    Buffer rendered (2, 2 * rate);
                    if (mix && mix->read (&rendered, 0, 2 * rate, 0, true, true))
                    {
                        expect (reader.open (sample) && reader.read (out, 0, 2 * rate));
                        out.addFrom (0, 0, rendered, 0, 0, 2 * rate, -1);
                        expectLessThan (out.getMagnitude (0, 0, 2 * rate), .00001f);
                        sample.edit.solo = 1;
                        expect (reader.open (sample) && reader.read (out, 0, 2 * rate));
                        out.addFrom (0, 0, rendered, 0, 0, 2 * rate, -1);
                        expectGreaterThan (out.getMagnitude (0, 0, 2 * rate), .02f);
                        reader = {};
                    }
                    else expect (false, "Unable to read trio WAV");
                }
            }
            expect (studio.keyPressed (juce::KeyPress ('Z', juce::ModifierKeys::commandModifier, 0)));
            expect (StudioTake::scan (demo).at (0).edit.timeline.lanes.empty());
            expectEquals (StudioTake::scan (demo).at (0).mask, 9);
            expect (studio.keyPressed (juce::KeyPress ('Z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0)));
            expectEquals (StudioTake::scan (demo).at (0).mask, 9 | StudioLane::harmonies);
            beginTest ("Reopen applied notes after studio redo and revert to the original without printing");
            open->onClick();
            auto* reopenedEditor = studio.findChildWithID ("vocalEditor");
            if (! reopenedEditor) { expect (false); return; }
            auto* apply = dynamic_cast<juce::TextButton*> (reopenedEditor->findChildWithID ("applyNotes"));
            auto* reset = dynamic_cast<juce::TextButton*> (reopenedEditor->findChildWithID ("resetAll"));
            auto* formant = dynamic_cast<juce::Slider*> (reopenedEditor->findChildWithID ("noteFormant"));
            await ([&] { return reopenedEditor->findChildWithID ("noteCents")->isEnabled(); });
            expect (reopenedEditor->findChildWithID ("soloHarmony")->isEnabled() && ! apply->isEnabled());
            if (reset && formant)
            {
                for (int i = 0; i < 3; ++i) reopenedEditor->keyPressed (juce::KeyPress (juce::KeyPress::rightKey, 0, 0));
                expectWithinAbsoluteError (formant->getValue(), 2.5, .01);
                expect (reopenedEditor->findChildWithID ("resetCurve")->isEnabled());
                reset->onClick();
                expect (apply->isEnabled());
                apply->onClick();
                await ([&] { return ! studio.busy(); });
                auto reverted = StudioTake::scan (demo).at (0);
                expect (reverted.edit.timeline.lanes.empty() && reverted.mask == 9);
                expectEquals (reverted.folder.getNumberOfChildFiles (File::findFiles, "clip_*.wav"), 3);
            }
        }
        beginTest ("Closing a take with imported harmony waveforms releases its audio files");
        {
            VoxRackEngine engine;
            PluginManager plugins;
            StudioComponent studio (engine, plugins, demo);
            studio.refresh (rec.getLastRecordingDirectory());
        }
        expect (demo.deleteRecursively());
        root.deleteRecursively();
    }
};
static VocalScoreTests vocalScoreTests;
}
