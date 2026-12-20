#include "audio/VocalScore.h"
#include "dsp/Pitch.h"
#include <signalsmith-stretch/signalsmith-stretch.h>
#include <algorithm>
#include <cmath>

namespace voxrack {
namespace {
using Result = juce::Result;
using Buffer = juce::AudioBuffer<float>;
Result fail (const char* s) { return Result::fail (juce::String::fromUTF8 (s)); }
bool openLane (StudioReader& reader, StudioTake& t, int track)
{
    if (track < 0 || track >= StudioLane::count || !(t.mask & (1 << track))) return false;
    t.edit.solo = 1 << track;
    t.edit.gain[track] = 0;
    t.edit.start = t.edit.fadeIn = t.edit.fadeOut = 0;
    t.edit.end = t.frames;
    return reader.open (t, false);
}

void segment (VocalScore& score)
{
    const auto& points = score.curve;
    const Frame halfHop = std::llround (score.rate * .005);
    const Frame minNote = std::llround (score.rate * .05);
    size_t i = 0;
    while (i < points.size())
    {
        if (points[i].midi <= 0) { ++i; continue; }
        const size_t start = i;
        float pitch = points[i].midi;
        size_t lastGood = i++;
        while (i < points.size())
        {
            const auto& p = points[i];
            if (p.midi <= 0)
            {
                if (i - lastGood >= 3) break;
            }
            else if (std::abs (p.midi - pitch) > .7f)
            {
                // A sustained pitch step, not a single tracker error or vibrato.
                const float direction = p.midi > pitch ? 1.f : -1.f;
                size_t j = i;
                while (j < points.size() && j < i + 4 && points[j].midi > 0
                       && (points[j].midi - pitch) * direction > .55f) ++j;
                if (j == i + 4) break;
            }
            else
            {
                pitch += .09f * (p.midi - pitch);
                lastGood = i;
            }
            ++i;
        }
        Frame a = std::max (score.first, points[start].time - halfHop);
        const auto b = std::min (score.last, points[lastGood].time + halfHop);
        if (! score.notes.empty()) a = std::max (a, score.notes.back().end);
        // Reconnect the consonant just before the first stable pitch estimate.
        for (size_t j = start; j > 0 && j + 3 > start; --j)
        {
            if (points[j-1].peak < .012f || points[j-1].midi > 0) break;
            const auto earlier = std::max (score.first, points[j-1].time - halfHop);
            if (! score.notes.empty() && earlier < score.notes.back().end) break;
            a = earlier;
        }
        if (b - a >= minNote)
        {
            VocalNote note;
            note.start = a;
            note.end = b;
            note.centre = score.centre (a, b);
            score.notes.push_back (note);
        }
    }
}

Frame mapFrame (const VocalScore::Warp& map, Frame p, bool reverse)
{
    const auto from = [reverse] (const auto& a) { return reverse ? a.output : a.source; };
    const auto to = [reverse] (const auto& a) { return reverse ? a.source : a.output; };
    const auto it = std::upper_bound (map.anchors.begin(), map.anchors.end(), p,
        [&] (Frame x, const auto& a) { return x < from (a); });
    if (it == map.anchors.end() || it == map.anchors.begin()) return p;
    const auto& l = *(it - 1);
    const auto& r = *it;
    if (l.source == l.output && r.source == r.output) return p;
    const auto t = static_cast<double> (p - from (l)) / static_cast<double> (from (r) - from (l));
    return to (l) + std::llround (t * static_cast<double> (to (r) - to (l)));
}
}

Result VocalScore::analyse (StudioTake take, int lane, Frame begin, Frame end, StudioJob& job)
{
    StudioReader reader;
    if (begin < 0 || end <= begin || end > take.frames || !(take.rate >= 8000 && take.rate <= 384000)
        || ! openLane (reader, take, lane)) return fail ("请检查选区和人声轨文件");
    VocalScore next;
    next.first = begin;
    next.last = end;
    next.track = lane;
    next.rate = take.rate;
    next.chords = take.edit.music.chords;
    PitchTracker tracker;
    tracker.prepare (take.rate);
    StudioReader backing;
    bool reference = lane != Stem::backing && openLane (backing, take, Stem::backing);
    Buffer audio (2, 4096), music (2, 4096);
    float transient = 0, average = 0, previousSample = 0;
    const int bin = juce::roundToInt (take.rate * .01);
    int samples = 0;
    float peak = 0;
    Frame previous = begin;
    for (Frame pos = begin; pos < end; pos += audio.getNumSamples())
    {
        if (job.cancel) return fail ("已取消分析");
        const int n = static_cast<int> (std::min<Frame> (audio.getNumSamples(), end - pos));
        if (! reader.read (audio, pos, n)) return fail ("无法读取人声轨");
        if (reference && ! backing.read (music, pos, n)) { next.beats.clear(); reference = false; }
        for (int k = 0; k < n; ++k)
        {
            if (reference)
            {
                const float s = .5f * (music.getSample (0, k) + music.getSample (1, k));
                transient += std::abs (s - previousSample) + .1f * std::abs (s);
                previousSample = s;
                if (++samples == bin)
                {
                    const auto onset = pos + k + 1 - bin;
                    transient /= static_cast<float> (bin);
                    if (transient > .004f && transient > average * 2.6f &&
                        (next.beats.empty() || onset - next.beats.back() >= 10 * bin)) next.beats.push_back (onset);
                    average += .2f * (transient - average);
                    samples = 0;
                    transient = 0;
                }
            }
            const auto x = (audio.getSample (0, k) + audio.getSample (1, k)) * .5f;
            peak = std::max (peak, std::abs (x));
            if (! tracker.push (x)) continue;
            const bool voiced = peak > .005f && tracker.confidence >= .83f && tracker.hz >= 60 && tracker.hz <= 1150;
            next.curve.push_back ({ (previous + pos + k + 1) / 2, voiced ? PitchTracker::midi (tracker.hz) : 0.f, peak });
            previous = pos + k + 1;
            peak = 0;
        }
        job.progress = static_cast<float> (pos + n - begin) / static_cast<float> (end - begin);
    }
    segment (next);
    if (next.notes.empty()) return fail ("未检测到稳定音符，请选择有清晰单人演唱的干声或湿声");
    next.detected = next.notes;
    *this = std::move (next);
    return Result::ok();
}

int VocalScore::centre (Frame a, Frame b) const
{
    auto it = std::lower_bound (curve.begin(), curve.end(), a, [] (const Point& p, Frame x) { return p.time < x; });
    std::vector<float> pitches;
    for (; it != curve.end() && it->time < b; ++it) if (it->midi > 0) pitches.push_back (it->midi);
    if (pitches.empty()) return 0;
    auto middle = pitches.begin() + static_cast<std::ptrdiff_t> (pitches.size() / 2);
    std::nth_element (pitches.begin(), middle, pitches.end());
    return juce::roundToInt (100.f * *middle);
}

int VocalNote::interval (int lane, Chord chord) const
{
    const int steps = lane == StudioLane::upper ? above : lane == StudioLane::lower ? -below : 0;
    if (! steps || std::abs (steps) > 7) return 0;
    TuneSettings scale;
    scale.root = std::clamp (root, 0, 11);
    scale.scale = minor ? 2 : 1;
    const int pitch = centre + shift;
    auto target = scale.target (static_cast<float> (pitch) * .01f);
    for (int count = 0; count < std::abs (steps);)
    {
        target += steps > 0 ? 1 : -1;
        if (scale.allows (target)) ++count;
    }
    if (follow && chord.root >= 0)
    {
        // Search from the requested voicing, favouring the smaller leap on ties.
        const int direction = steps > 0 ? 1 : -1;
        for (int d = 0; d <= 12; ++d)
            for (int candidate : { target - d * direction, target + d * direction })
                if ((candidate * 100 - pitch) * direction >= 50 && chord.contains (candidate))
                    return candidate * 100 - pitch;
    }
    return target * 100 - pitch;
}

int VocalScore::interval (const VocalNote& note, int lane, Frame output) const
{
    return note.interval (lane, note.follow && lane >= 0 ? chords.at (double (output) / rate) : Chord {});
}

int VocalScore::harmonyMask() const
{
    int mask = 0;
    for (const auto& note : notes)
    {
        if (note.above) mask |= 1 << StudioLane::upper;
        if (note.below) mask |= 1 << StudioLane::lower;
    }
    return mask;
}

void VocalScore::tune (size_t i, int root, bool minor, double amount)
{
    if (i >= notes.size() || ! std::isfinite (amount)) return;
    TuneSettings scale;
    scale.root = std::clamp (root, 0, 11);
    scale.scale = minor ? 2 : 1;
    auto& n = notes[i];
    const int pitch = n.centre + n.shift;
    const int target = scale.target (static_cast<float> (pitch) * .01f) * 100;
    n.shift = std::clamp (n.shift + juce::roundToInt ((target - pitch) * std::clamp (amount, 0., 1.)), -1200, 1200);
}

float VocalNote::bendAt (Frame time) const
{
    if (bends.empty() || time < start || time > end) return 0;
    const auto right = bends.lower_bound (time);
    if (right != bends.end() && right->first == time) return static_cast<float> (right->second);
    const auto a = right == bends.begin() ? start : std::prev (right)->first;
    const auto b = right == bends.end() ? end : right->first;
    const auto leftValue = right == bends.begin() ? 0 : std::prev (right)->second;
    const auto rightValue = right == bends.end() ? 0 : right->second;
    return std::lerp (static_cast<float> (leftValue), static_cast<float> (rightValue),
                      static_cast<float> (time - a) / static_cast<float> (b - a));
}

float VocalScore::pitchAt (const VocalNote& note, Frame time) const
{
    if (curve.empty()) return 0;
    auto it = std::lower_bound (curve.begin(), curve.end(), time, [] (const Point& pt, Frame p) { return pt.time < p; });
    if (it == curve.end() || (it != curve.begin() && time - (it-1)->time < it->time - time)) --it;
    return it->time >= note.start && it->time < note.end ? it->midi : 0.f;
}

float VocalScore::correction (const VocalNote& n, float midi, Frame source) const
{
    // Keep unvoiced consonants and outlying tracker frames out of the pitch servo.
    const auto deviation = static_cast<float> (n.centre) * .01f - midi;
    const float adjust = midi > 0 && std::abs (deviation) < 1.5f ? deviation * static_cast<float> (n.stability) * .01f : 0;
    return (static_cast<float> (n.shift) + (midi > 0 ? n.bendAt (source) : 0.f)) * .01f + adjust;
}

std::optional<VocalScore::Tempo> VocalScore::detectTempo (int minBpm, int maxBpm) const
{
    if (beats.size() < 4 || rate <= 0 || minBpm < 1 || maxBpm > 960) return {};
    // Fit a constant beat to the first 128 attacks. Count missing beats
    // against a candidate and reject sparse or inconsistent patterns.
    const auto count = std::min<size_t> (128, beats.size());
    const auto origin = beats.front();
    double best = 0;
    Tempo estimate {};
    for (int tenth = minBpm * 10; tenth <= maxBpm * 10; ++tenth)
    {
        const double period = 600. * rate / tenth;
        double sx = 0, sy = 0, xx = 0, xy = 0, quality = 0;
        int hits = 0, lastIndex = -1;
        for (size_t i = 0; i < count; ++i)
        {
            const double pos = static_cast<double> (beats[i] - origin);
            const int x = juce::roundToInt (pos / period);
            const double error = std::abs (pos - x * period) / period;
            if (error > .12 || x == lastIndex) continue;
            sx += x; sy += pos; xx += static_cast<double> (x) * x; xy += x * pos;
            quality += 1. - error * 3;
            lastIndex = x;
            ++hits;
        }
        if (hits < 4 || hits * 5 < static_cast<int> (count) * 3 || lastIndex > hits * 2) continue;
        quality /= static_cast<double> (count) + .35 * (lastIndex + 1 - hits);
        if (quality <= best) continue;
        const auto fitted = (hits * xy - sx * sy) / (hits * xx - sx * sx);
        const auto phase = origin + std::llround ((sy - fitted * sx) / hits);
        estimate = { 60. * rate / fitted, std::clamp (phase, first, last - 1) };
        best = quality;
    }
    if (best < .5) return {};
    return estimate;
}

bool VocalScore::changed() const
{
    if (! detected.empty()) return notes != detected;
    return std::any_of (notes.begin(), notes.end(), [] (const auto& n) { return n.edited() || n.above || n.below; });
}

size_t VocalScore::find (Frame p) const
{
    const auto it = std::upper_bound (notes.begin(), notes.end(), p, [] (Frame t, const VocalNote& n) { return t < n.start; });
    if (it == notes.begin() || (it - 1)->end <= p) return notes.size();
    return static_cast<size_t> (it - notes.begin() - 1);
}

void VocalScore::move (size_t i, Frame offset)
{
    if (i >= notes.size()) return;
    const auto limit = std::llround (rate * .25);
    auto& n = notes[i];
    const auto* left = i ? &notes[i-1] : nullptr;
    const auto* right = i + 1 < notes.size() ? &notes[i+1] : nullptr;
    const Frame prev = left ? (left->tail ? left->end : left->start) : first;
    const Frame next = n.tail ? n.end : right ? right->start : last;
    // The neighbouring anchors may be manual releases.
    const Frame a = left ? left->tail.value_or (left->offset) : 0;
    const Frame b = n.tail.value_or (right ? right->offset : 0);
    const auto low = std::max<Frame> ({ -limit, a - (n.start - prev)/2, b - (next - n.start) });
    const auto high = std::min<Frame> ({ limit, a + (n.start - prev), b + (next - n.start)/2 });
    if (low <= high) n.offset = std::clamp (offset, low, high);
}

void VocalScore::moveEnd (size_t i, Frame offset)
{
    if (i >= notes.size() || notes[i].end >= last) return;
    auto& n = notes[i];
    const bool following = i + 1 < notes.size();
    const auto next = following ? notes[i+1].start : last;
    // Legato notes share one anchor at the boundary.
    if (n.end == next) return move (i+1, offset);
    const Frame b = following ? notes[i+1].offset : 0;
    const auto limit = std::llround (rate * .25);
    const auto low = std::max<Frame> ({ -limit, n.offset - (n.end - n.start)/2, b - (next - n.end) });
    const auto high = std::min<Frame> ({ limit, n.offset + (n.end - n.start), b + (next - n.end)/2 });
    if (low <= high) n.tail = std::clamp (offset, low, high);
    if (n.tail && ! *n.tail && ! n.offset && ! b) n.tail.reset();
}

int VocalScore::alignDouble (const VocalScore& reference, double strength, bool releases)
{
    if (! (strength > 0 && strength <= 1) || ! juce::approximatelyEqual (rate, reference.rate)) return 0;
    const auto& guide = reference.notes;
    const auto limit = std::llround (rate * .25);
    // Sparse sequence alignment. For each possible ending guide index retain
    // only paths that improve on every earlier end. Gaps need no dummy notes.
    struct Match { size_t voice, ref, previous; double value; };
    std::vector<Match> paths { { 0, 0, 0, 0 } };
    std::map<size_t, size_t> best { { 0, 0 } };
    size_t firstCandidate = 0;
    for (size_t i = 0; i < notes.size(); ++i)
    {
        const auto& n = notes[i];
        while (firstCandidate < guide.size() && guide[firstCandidate].start < n.start - limit) ++firstCandidate;
        const auto pending = paths.size();
        for (size_t j = firstCandidate; j < guide.size() && guide[j].start <= n.start + limit; ++j)
        {
            const auto& g = guide[j];
            const auto cents = std::abs (std::remainder (double (g.centre - n.centre), 1200.));
            if (cents > 180) continue;
            const double timing = double (std::abs (g.start - n.start)) / double (limit);
            const double length = double (std::abs ((n.end - n.start) - (g.end - g.start))) / rate;
            const double weight = 1. - .65 * timing - cents / 300. - std::min (.3, length);
            if (weight <= 0) continue;
            const auto prev = std::prev (best.upper_bound (j))->second;
            paths.push_back ({ i, j, prev, paths[prev].value + weight });
        }
        // Commit as a group so one note cannot match two guide notes.
        for (auto k = pending; k < paths.size(); ++k)
        {
            const auto end = paths[k].ref + 1;
            if (paths[std::prev (best.upper_bound (end))->second].value >= paths[k].value) continue;
            best[end] = k;
            auto it = best.upper_bound (end);
            while (it != best.end() && paths[it->second].value <= paths[k].value) it = best.erase (it);
        }
    }
    std::vector<size_t> matches;
    for (auto k = best.rbegin()->second; k; k = paths[k].previous) matches.push_back (k);
    auto blend = [strength] (Frame from, Frame to) { return from + std::llround (double (to - from) * strength); };
    const auto old = warp();
    for (const auto k : matches)
    {
        const auto& m = paths[k];
        const auto& n = notes[m.voice];
        move (m.voice, blend (n.offset, guide[m.ref].start - n.start));
    }
    if (releases)
        for (const auto k : matches)
        {
            const auto& m = paths[k];
            const auto& n = notes[m.voice];
            if (m.voice + 1 < notes.size() && n.end == notes[m.voice+1].start) continue;
            moveEnd (m.voice, blend (old.outputAt (n.end), guide[m.ref].end) - n.end);
        }
    return int (matches.size());
}

void VocalScore::quantizeEnd (size_t i, Frame origin, double grid, double strength)
{
    if (i >= notes.size() || !(grid >= 1 && grid <= rate * 10) || ! std::isfinite (strength)) return;
    const auto& n = notes[i];
    if (i + 1 < notes.size() && n.end == notes[i+1].start) return;
    const auto delta = static_cast<double> (n.end - origin);
    moveEnd (i, std::llround ((std::round (delta / grid) * grid - delta) * std::clamp (strength, 0., 1.)));
}

void VocalScore::align (size_t i, Frame origin, double grid, double strength)
{
    if (i >= notes.size() || ! (grid >= 1 && grid <= rate * 10) || ! std::isfinite (strength)) return;
    const auto delta = static_cast<double> (notes[i].start - origin);
    move (i, std::llround ((std::round (delta / grid) * grid - delta) * std::clamp (strength, 0., 1.)));
}

void VocalScore::alignBacking (size_t i, double strength)
{
    if (i >= notes.size() || beats.empty() || ! std::isfinite (strength)) return;
    auto it = std::lower_bound (beats.begin(), beats.end(), notes[i].start);
    if (it == beats.end() || (it != beats.begin() && notes[i].start - *(it-1) < *it - notes[i].start)) --it;
    const auto delta = *it - notes[i].start;
    if (std::abs (delta) <= std::llround (rate * .12))
        move (i, std::llround (static_cast<double> (delta) * std::clamp (strength, 0., 1.)));
}

bool VocalScore::split (size_t i, Frame p)
{
    if (i >= notes.size()) return false;
    auto right = notes[i];
    const auto margin = std::llround (rate * .04);
    if (p < right.start + margin || p > right.end - margin) return false;
    const int a = centre (right.start, p), b = centre (p, right.end);
    if (! a || ! b) return false;
    if (! right.bends.empty())
    {
        const auto atCut = juce::roundToInt (right.bendAt (p));
        auto& left = notes[i].bends;
        left.erase (left.lower_bound (p), left.end());
        right.bends.erase (right.bends.begin(), right.bends.upper_bound (p));
        left[p] = right.bends[p] = atCut;
    }
    right.offset = warp().outputAt (p) - p;
    right.start = p;
    right.centre = b;
    notes[i].centre = a;
    notes[i].end = p;
    notes[i].tail.reset();
    notes.insert (notes.begin() + static_cast<std::ptrdiff_t> (i + 1), right);
    return true;
}

bool VocalScore::merge (size_t i)
{
    if (i >= notes.size() || i + 1 >= notes.size()) return false;
    auto& left = notes[i];
    const auto& right = notes[i+1];
    if (left.level != right.level || left.formant != right.formant || left.stability != right.stability
        || left.above != right.above || left.below != right.below || left.follow != right.follow
        || ((left.above || left.below) && (left.root != right.root || left.minor != right.minor))) return false;

    // Preserve independent transpositions as a step in the combined contour.
    const int delta = right.shift - left.shift;
    if (delta || ! left.bends.empty() || ! right.bends.empty())
    {
        auto combined = left.bends;
        const int a = juce::roundToInt (left.bendAt (left.end));
        const int b = juce::roundToInt (right.bendAt (right.start)) + delta;
        if (left.end == right.start && a != b)
            combined[left.end - 1] = juce::roundToInt (left.bendAt (left.end - 1));
        else combined[left.end] = a;
        combined[right.start] = b;
        for (const auto& [time, cents] : right.bends) combined[time] = cents + delta;
        combined[right.end] = juce::roundToInt (right.bendAt (right.end)) + delta;
        for (const auto& point : combined) if (std::abs (point.second) > 1200) return false;
        left.bends = std::move (combined);
    }
    left.end = right.end;
    left.tail = right.tail;
    left.centre = centre (left.start, left.end);
    notes.erase (notes.begin() + static_cast<std::ptrdiff_t> (i + 1));
    return true;
}

Frame VocalScore::Warp::inputAt (Frame p) const { return mapFrame (*this, p, true); }
Frame VocalScore::Warp::outputAt (Frame p) const { return mapFrame (*this, p, false); }

VocalScore::Warp VocalScore::warp() const
{
    Warp map;
    map.anchors.push_back ({ first, first });
    const auto add = [&] (Frame source, Frame dest)
    {
        const auto prev = map.anchors.back();
        if (source == prev.source) return;
        const Frame half = std::llround (rate * .55);
        if (source - prev.source > 2 * half)
        {
            map.anchors.push_back ({ prev.source + half, prev.source + half });
            map.anchors.push_back ({ source - half, source - half });
        }
        map.anchors.push_back ({ source, dest });
    };
    for (const auto& n : notes)
    {
        add (n.start, n.onset());
        if (n.tail) add (n.end, n.end + *n.tail);
    }
    add (last, last);
    return map;
}

juce::Range<Frame> VocalScore::changedRange (int harmony) const
{
    Frame a = last, b = first;
    if (harmony >= 0)
    {
        const auto timing = warp();
        for (const auto& n : notes)
            if (n.interval (harmony))
            {
                a = std::min (a, n.onset());
                b = std::max (b, timing.outputAt (n.end));
            }
        return { a, std::max (a, b) };
    }
    for (const auto& n : notes)
        if (n.pitchEdited() || n.level) { a = std::min (a, n.start); b = std::max (b, n.end); }
    const auto map = warp();
    for (size_t i = 1; i + 1 < map.anchors.size(); ++i)
        if (map.anchors[i].source != map.anchors[i].output)
        {
            a = std::min (a, map.anchors[i-1].source);
            b = std::max (b, map.anchors[i+1].source);
        }
    return { a, std::max (a, b) };
}

Result VocalScore::render (StudioTake take, juce::AudioFormatWriter& writer, StudioJob& job, int harmony,
                           juce::Range<float> progress) const
{
    StudioReader lane, dry;
    if (! openLane (lane, take, track) || ! openLane (dry, take, track)) return fail ("无法读取待修正的人声");
    const auto span = changedRange (harmony);
    const auto map = warp();
    const auto start = span.getStart(), end = span.getEnd();
    std::vector<juce::Range<Frame>> regions;
    struct Level { Frame first, end; float gain; };
    std::vector<Level> levels;
    for (const auto& n : notes)
    {
        const auto stop = map.outputAt (n.end);
        if (harmony >= 0 ? n.interval (harmony) != 0 : n.pitchEdited())
            regions.emplace_back (n.onset(), stop);
        if (n.level) levels.push_back ({ n.onset(), stop, juce::Decibels::decibelsToGain (static_cast<float> (n.level) * .1f) });
    }
    for (size_t i = 1; harmony < 0 && i + 1 < map.anchors.size(); ++i)
        if (map.anchors[i].source != map.anchors[i].output)
            regions.emplace_back (map.anchors[i-1].output, map.anchors[i+1].output);
    std::sort (regions.begin(), regions.end(), [] (auto a, auto b) { return a.getStart() < b.getStart(); });
    std::vector<juce::Range<Frame>> active;
    for (const auto& r : regions)
        if (! active.empty() && active.back().getEnd() >= r.getStart())
            active.back() = active.back().getUnionWith (r);
        else active.push_back (r);

    signalsmith::stretch::SignalsmithStretch<float> stretch (1);
    stretch.configure (2, juce::roundToInt (rate * .064), juce::roundToInt (rate * .008));
    const int hop = juce::roundToInt (rate * .005);
    Buffer input (2, std::max (stretch.inputLatency(), hop * 3)), output (2, hop), original (2, hop);
    if (! lane.read (input, map.inputAt (start), stretch.inputLatency())) return fail ("无法读取人声起点");
    stretch.seek (input.getArrayOfReadPointers(), stretch.inputLatency(), 1);
    // Advance on the synthesis clock, providing inputLatency frames of lookahead.
    // Drop the synthesis pre-roll, then drain with lookahead past the last anchor.
    size_t region = 0, level = 0;
    for (Frame time = start; time < end + stretch.outputLatency();)
    {
        if (job.cancel) return fail ("已取消修正");
        const Frame out = time - stretch.outputLatency();
        // Process a complete hop even for the last partial write. A one-frame
        // output slice can otherwise round to zero input frames during stretch.
        const int n = hop;
        const int written = static_cast<int> (std::min<Frame> (hop, end - out));
        const auto source = map.inputAt (time);
        const auto next = map.inputAt (time + n);
        const auto count = static_cast<int> (next - source);
        if (count < 1 || count > input.getNumSamples() || ! lane.read (input, source + stretch.inputLatency(), count))
            return fail ("节奏范围无效或人声读取失败");
        const auto index = find (source + count/2);
        float semitones = 0, formant = 0;
        if (index < notes.size())
        {
            const auto& note = notes[index];
            const float midi = note.stability || ! note.bends.empty() ? pitchAt (note, source + count/2) : 0.f;
            formant = static_cast<float> (note.formant) * .01f;
            semitones = correction (note, midi, source + count/2) + static_cast<float> (interval (note, harmony, time + n/2)) * .01f;
            stretch.setFormantBase (440.f * std::exp2 (static_cast<float> (note.centre - 6900) / 1200.f) / static_cast<float> (rate));
        }
        stretch.setFormantSemitones (formant, true);
        stretch.setTransposeSemitones (semitones);
        stretch.process (input.getArrayOfReadPointers(), count, output.getArrayOfWritePointers(), n);
        time += n;
        if (out + written <= start) continue;
        const int skip = static_cast<int> (std::max<Frame> (0, start - out));
        if (harmony < 0 && ! dry.read (original, out + skip, written - skip)) return fail ("无法读取原始片段");
        for (int i = skip; i < written; ++i)
        {
            const auto p = out + i;
            while (region < active.size() && p >= active[region].getEnd()) ++region;
            float wet = 0;
            if (region < active.size() && active[region].contains (p))
            {
                const auto distance = std::min (p - active[region].getStart(), active[region].getEnd() - p - 1);
                wet = std::min (1.f, static_cast<float> (distance) / static_cast<float> (hop));
            }
            while (level < levels.size() && p >= levels[level].end) ++level;
            float gain = 1;
            if (level < levels.size() && p >= levels[level].first)
            {
                const auto& l = levels[level];
                const auto distance = std::min (p - l.first, l.end - p - 1);
                gain = std::lerp (1.f, l.gain, std::min (1.f, static_cast<float> (distance) / static_cast<float> (hop)));
            }
            for (int ch = 0; ch < 2; ++ch)
            {
                const float clean = harmony < 0 ? original.getSample (ch, i - skip) : 0.f;
                const auto value = gain * std::lerp (clean, output.getSample (ch, i), wet);
                if (! std::isfinite (value)) return fail ("处理结果异常，保留原片段");
                output.setSample (ch, i, value);
            }
        }
        if (! writer.writeFromAudioSampleBuffer (output, skip, written - skip)) return fail ("无法写入修正片段");
        const auto fraction = static_cast<float> (out + written - start) / static_cast<float> (end - start);
        job.progress = std::lerp (progress.getStart(), progress.getEnd(), fraction);
    }
    return Result::ok();
}
}
