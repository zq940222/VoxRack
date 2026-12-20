#include "audio/VocalScore.h"
#include <algorithm>
#include <cmath>

namespace voxrack {
namespace {
using Result = juce::Result;
using Var = juce::var;
Result fail (const char* s) { return Result::fail (juce::String::fromUTF8 (s)); }

juce::int64 signature (const VocalScore& score)
{
    if (std::none_of (score.notes.begin(), score.notes.end(), [] (const auto& n) { return n.follow && (n.above || n.below); }))
        return 0;
    const auto map = score.warp();
    ChordTrack used;
    for (const auto& n : score.notes)
    {
        if (! n.follow || !(n.above || n.below)) continue;
        const double start = double (n.onset()) / score.rate;
        const auto stop = ChordTrack::key (double (map.outputAt (n.end)) / score.rate);
        const auto first = ChordTrack::key (start);
        used.events[first] = score.chords.at (start);
        for (auto it = score.chords.events.upper_bound (first); it != score.chords.events.end() && it->first < stop; ++it)
            used.events.insert (*it);
    }
    return juce::JSON::toString (used.encode(), true).hashCode64();
}

StudioTimeline::Lane window (const StudioTimeline& timeline, Frame original, int lane, Frame first, Frame last, bool crop)
{
    StudioTimeline::Lane result;
    for (const auto& clip : timeline.clips (lane, original))
        if (clip.end() > first && clip.at < last)
            result.push_back (crop ? clip.slice (std::max (first, clip.at), std::min (last, clip.end())) : clip);
    return result;
}
}

Result VocalScore::validate() const
{
    if (notes.empty() || notes.size() > 100000 || !(rate >= 8000 && rate <= 384000)
        || first < 0 || last <= first || last > (Frame (1) << 40))
        return fail ("音符数据无效");
    const auto limit = std::llround (rate * .25);
    Frame previous = first;
    for (const auto& note : notes)
    {
        if (note.start < previous || note.end <= note.start || note.end > last || note.shift < -1200
            || note.shift > 1200 || note.offset < -limit || note.offset > limit
            || note.level < -240 || note.level > 120 || note.stability < 0 || note.stability > 100
            || note.above < 0 || note.above > 7 || note.below < 0 || note.below > 7
            || note.formant < -1200 || note.formant > 1200 || note.centre < 1200 || note.centre > 12700 || note.root < 0 || note.root > 11
            || (note.tail && (*note.tail < -limit || *note.tail > limit || note.end + *note.tail > last))
            || note.onset() < first || note.onset() >= last)
            return fail ("音符超出选区");
        for (const auto& [time, cents] : note.bends)
            if (time < note.start || time > note.end || cents < -1200 || cents > 1200)
                return fail ("音高控制点超出范围");
        previous = note.end;
    }
    const auto timing = warp();
    if (timing.anchors.back().output != last) return fail ("选区边界不可移动");
    for (const auto& note : notes)
        if (timing.outputAt (note.start) != note.onset()) return fail ("相邻音符的位置冲突");
    for (size_t i = 1; i < timing.anchors.size(); ++i)
    {
        const auto a = timing.anchors[i-1], b = timing.anchors[i];
        if (b.output <= a.output || b.output - a.output > 2 * (b.source - a.source) + 1
            || b.source - a.source > 2 * (b.output - a.output) + 1) return fail ("音符间距过小，请减小节奏偏移");
    }
    return Result::ok();
}

VocalEdit::VocalEdit (const StudioTake& take, const VocalScore& score, const StudioTimeline& printed)
    : first (score.first), last (score.last), track (score.track), rate (score.rate),
      source (take.source (track).getFileName()), chordSignature (signature (score)), notes (score.notes)
{
    const auto mask = (1 << track) | score.harmonyMask();
    for (int lane = 0; lane < StudioLane::count; ++lane)
        if (mask & (1 << lane))
        {
            before.lanes[lane] = window (take.edit.timeline, take.original(), lane, first, last, false);
            after.lanes[lane] = window (printed, take.original(), lane, first, last, true);
        }
}

int VocalEdit::matchingLanes (const StudioTake& take) const
{
    if (take.source (track).getFileName() != source || last > take.frames
        || ! juce::approximatelyEqual (take.rate, rate)) return 0;
    int mask = 0;
    for (const auto& [lane, expected] : after.lanes)
        if (window (take.edit.timeline, take.original(), lane, first, last, true) == expected) mask |= 1 << lane;
    return mask;
}

Result VocalScore::open (StudioTake& source, int lane, Frame begin, Frame end, StudioJob& job)
{
    if (lane < 0 || lane >= StudioLane::count || begin < 0 || begin >= end || end > source.frames)
        return fail ("请检查人声轨和选区");
    std::shared_ptr<const VocalEdit> found;
    bool stale = false;
    int matched = 0;
    for (const auto& edit : source.edit.vocalEdits)
    {
        if (edit->track != lane || edit->last <= begin || edit->first >= end) continue;
        const auto active = edit->matchingLanes (source);
        if (!(active & (1 << lane))) { stale = true; continue; }
        matched = active;
        if (found) return fail ("选区包含多段独立修音，请缩小选区后重新打开");
        found = edit;
    }
    if (! found)
    {
        auto result = analyse (source, lane, begin, end, job);
        if (stale && result.wasOk()) editOrigin = Origin::stale;
        return result;
    }

    auto restored = source;
    auto& timeline = restored.edit.timeline;
    for (const auto& [trackId, input] : found->before.lanes)
    {
        if (!(matched & (1 << trackId))) continue;
        auto a = found->first, b = found->last;
        if (window (timeline, source.original(), trackId, a, b, true)
            == window (found->before, source.original(), trackId, a, b, true)) continue;

        // Rejoin untouched edges of clips crossed by the selection. If either
        // side was edited separately, retain it and restore only our window.
        if (! input.empty() && input.front().at < a
            && window (timeline, source.original(), trackId, input.front().at, a, true)
                == StudioTimeline::Lane { input.front().slice (input.front().at, a) })
            a = input.front().at;
        if (! input.empty() && input.back().end() > b
            && window (timeline, source.original(), trackId, b, input.back().end(), true)
                == StudioTimeline::Lane { input.back().slice (b, input.back().end()) })
            b = input.back().end();
        if (! timeline.erase (1 << trackId, source.original(), a, b, false)
            && ! window (timeline, source.original(), trackId, a, b, true).empty()) return fail ("无法还原人声范围");
        for (const auto& clip : window (found->before, source.original(), trackId, a, b, true))
            if (! timeline.put (trackId, source.original(), clip)) return fail ("无法还原人声片段");
        if (timeline.clips (trackId, source.original()) == StudioTimeline().clips (trackId, source.original()))
            timeline.lanes.erase (trackId);
    }
    std::erase (restored.edit.vocalEdits, found);
    restored.apply (std::move (restored.edit));
    if (auto result = analyse (restored, lane, found->first, found->last, job); result.failed()) return result;
    notes = found->notes;
    editOrigin = Origin::saved;
    // A separately edited harmony is now independent. Do not replace it when
    // subsequently changing the lead, unless the user explicitly regenerates it.
    if (harmonyMask() & ~matched)
    {
        editOrigin = Origin::partial;
        for (auto& note : notes)
        {
            if (!(matched & (1 << StudioLane::upper))) note.above = 0;
            if (!(matched & (1 << StudioLane::lower))) note.below = 0;
            if (! note.above && ! note.below) { note.root = 0; note.minor = note.follow = false; }
        }
    }
    refreshHarmony = harmonyMask() && found->chordSignature != signature (*this);
    source = std::move (restored);
    return Result::ok();
}

Var VocalEdit::encode() const
{
    Var data (new juce::DynamicObject());
    auto& obj = *data.getDynamicObject();
    obj.setProperty ("schema", 1);
    obj.setProperty ("first", first);
    obj.setProperty ("last", last);
    obj.setProperty ("track", track);
    obj.setProperty ("rate", rate);
    obj.setProperty ("source", source);
    obj.setProperty ("before", before.encode());
    obj.setProperty ("after", after.encode());
    juce::Array<Var> rows, following;
    for (const auto& n : notes)
    {
        juce::Array<Var> bends;
        for (const auto& [time, cents] : n.bends) { bends.add (time); bends.add (cents); }
        if (n.follow) following.add (rows.size());
        rows.add (juce::Array<Var> { n.start, n.end, n.centre, n.shift, n.offset, n.tail ? Var (*n.tail) : Var(),
                                     n.level, n.stability, n.formant, n.root, int (n.minor), n.above, n.below, bends });
    }
    obj.setProperty ("notes", rows);
    if (! following.isEmpty())
    {
        obj.setProperty ("followChords", following);
        obj.setProperty ("chordSignature", chordSignature);
    }
    return data;
}

std::shared_ptr<const VocalEdit> VocalEdit::decode (const Var& data, const StudioTake& take)
{
    const auto integer = [] (const Var& v) { return v.isInt() || v.isInt64(); };
    auto* rows = data["notes"].getArray();
    if (! rows || rows->isEmpty() || rows->size() > 100000 || int (data["schema"]) != 1
        || ! data["track"].isInt() || ! integer (data["first"]) || ! integer (data["last"])) return {};
    VocalScore score;
    score.first = data["first"];
    score.last = data["last"];
    score.rate = data["rate"];
    score.track = data["track"];
    if (score.track < 0 || score.track >= StudioLane::count || score.last > take.frames
        || ! juce::approximatelyEqual (score.rate, take.rate)) return {};
    for (const auto& row : *rows)
    {
        if (! row.isArray() || row.size() != 14 || ! row[13].isArray() || row[13].size() % 2) return {};
        for (int k = 0; k < 13; ++k)
        {
            if (k == 5 && row[k].isVoid()) continue;
            const auto isFrame = k == 0 || k == 1 || k == 4 || k == 5;
            if (isFrame ? ! integer (row[k]) : ! row[k].isInt()) return {};
        }
        VocalNote n;
        n.start = row[0]; n.end = row[1]; n.centre = row[2]; n.shift = row[3]; n.offset = row[4];
        if (! row[5].isVoid()) n.tail = Frame (row[5]);
        n.level = row[6]; n.stability = row[7]; n.formant = row[8];
        n.root = row[9]; n.minor = row[10]; n.above = row[11]; n.below = row[12];
        const auto& bends = row[13];
        for (int k = 0; k < bends.size(); k += 2)
            if (! integer (bends[k]) || ! bends[k+1].isInt()
                || ! n.bends.emplace (Frame (bends[k]), int (bends[k+1])).second) return {};
        score.notes.push_back (std::move (n));
    }
    if (data.hasProperty ("followChords"))
    {
        const auto* following = data["followChords"].getArray();
        if (! following || following->size() > rows->size() || ! integer (data["chordSignature"])) return {};
        for (const auto& index : *following)
        {
            if (! index.isInt() || int (index) < 0 || int (index) >= rows->size()) return {};
            auto& n = score.notes[size_t (int (index))];
            if (n.follow || !(n.above || n.below)) return {};
            n.follow = true;
        }
    }
    if (score.validate().failed() || (StudioLane::harmony (score.track) && score.harmonyMask())) return {};
    auto edit = std::make_shared<VocalEdit>();
    if (! edit->before.decode (data["before"], take.mask, take.original())
        || ! edit->after.decode (data["after"], take.mask, take.original())) return {};
    const int mask = (1 << score.track) | score.harmonyMask();
    for (int lane = 0; lane < StudioLane::count; ++lane)
    {
        const bool needed = (mask & (1 << lane)) != 0;
        if (edit->before.lanes.contains (lane) != needed || edit->after.lanes.contains (lane) != needed) return {};
    }
    edit->first = score.first;
    edit->last = score.last;
    edit->track = score.track;
    edit->rate = score.rate;
    edit->chordSignature = data["chordSignature"];
    edit->source = data["source"].toString();
    edit->notes = std::move (score.notes);
    return edit;
}
}
