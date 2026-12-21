#include "audio/RecordingStudio.h"
#include <algorithm>
#include <cmath>

namespace voxrack {
namespace {
constexpr Frame limit = Frame (1) << 40;
constexpr size_t maxClips = 4096;

bool valid (const StudioClip& c, Frame original)
{
    if (c.at < 0 || c.at >= limit || c.offset < 0 || c.offset >= limit || c.length < 1 || c.length >= limit
        || c.end() > limit || c.offset + c.length > limit || c.fadeIn < 0 || c.fadeOut < 0
        || c.head < 0 || c.head > limit || c.tail < 0 || c.tail > limit
        || c.fadeIn > c.length + c.head + c.tail || c.fadeOut > c.length + c.head + c.tail
        || ! std::isfinite (c.db) || c.db < -60 || c.db > 12)
        return false;
    if (c.file.isEmpty()) return c.offset + c.length <= original;
    return c.file.length() == 41 && c.file.startsWith ("clip_") && c.file.endsWith (".wav")
        && c.file.substring (5, 37).containsOnly ("0123456789abcdef");
}
}

StudioClip StudioClip::slice (Frame begin, Frame stop) const
{
    auto piece = *this;
    piece.at = begin;
    piece.offset += begin - at;
    piece.length = stop - begin;
    if (fadeIn || fadeOut)
    {
        piece.head += begin - at;
        piece.tail += end() - stop;
    }
    return piece;
}

float StudioClip::envelope (Frame p) const
{
    if (p < at || p >= end()) return 0;
    float gain = 1;
    if (head + p - at < fadeIn) gain *= static_cast<float> (head + p - at) / static_cast<float> (fadeIn);
    if (tail + end() - p <= fadeOut) gain *= static_cast<float> (tail + end() - p - 1) / static_cast<float> (fadeOut);
    return gain;
}

StudioTimeline::Lane StudioTimeline::clips (int track, Frame original) const
{
    if (auto it = lanes.find (track); it != lanes.end()) return it->second;
    if (track >= StudioLane::upper) return {};
    StudioClip full;
    full.length = original;
    return { full };
}

Frame StudioTimeline::duration (Frame original) const
{
    for (const auto& lane : lanes)
        if (! lane.second.empty()) original = std::max (original, lane.second.back().end());
    return original;
}

bool StudioTimeline::split (int mask, Frame original, Frame at)
{
    bool changed = false;
    for (int i = 0; i < StudioLane::count; ++i)
    {
        if (! (mask & (1 << i))) continue;
        auto lane = clips (i, original);
        if (lane.size() >= maxClips) continue;
        for (auto it = lane.begin(); it != lane.end(); ++it)
        {
            if (it->at >= at || it->end() <= at) continue;
            const auto right = it->slice (at, it->end());
            *it = it->slice (it->at, at);
            lane.insert (it + 1, right);
            lanes[i] = std::move (lane);
            changed = true;
            break;
        }
    }
    return changed;
}

bool StudioTimeline::erase (int mask, Frame original, Frame begin, Frame stop, bool closeGap)
{
    if (begin < 0 || stop <= begin || stop > limit) return false;
    std::map<int, Lane> changes;
    for (int i = 0; i < StudioLane::count; ++i)
    {
        if (! (mask & (1 << i))) continue;
        const auto before = clips (i, original);
        Lane after;
        for (const auto& c : before)
        {
            if (c.at < begin) after.push_back (c.slice (c.at, std::min (c.end(), begin)));
            if (c.end() > stop)
            {
                auto right = c.slice (std::max (c.at, stop), c.end());
                if (closeGap) right.at -= stop - begin;
                after.push_back (right);
            }
        }
        if (after.size() > maxClips) return false;
        if (before != after) changes[i] = std::move (after);
    }
    for (auto& entry : changes) lanes[entry.first] = std::move (entry.second);
    return ! changes.empty();
}

bool StudioTimeline::put (int track, Frame original, StudioClip clip, int replaceIndex)
{
    if (track < 0 || track >= StudioLane::count || (track >= StudioLane::upper && clip.file.isEmpty()) || ! valid (clip, original)) return false;
    // Overwrite only the destination interval. Moving leaves a gap at the old location.
    auto lane = clips (track, original);
    if (replaceIndex >= 0)
    {
        if (static_cast<size_t> (replaceIndex) >= lane.size()) return false;
        lane.erase (lane.begin() + replaceIndex);
    }
    Lane result;
    for (const auto& c : lane)
    {
        if (c.at < clip.at) result.push_back (c.slice (c.at, std::min (c.end(), clip.at)));
        if (c.end() > clip.end()) result.push_back (c.slice (std::max (c.at, clip.end()), c.end()));
    }
    if (result.size() >= maxClips) return false;
    result.insert (std::lower_bound (result.begin(), result.end(), clip.at,
                   [] (const StudioClip& c, Frame p) { return c.at < p; }), clip);
    lanes[track] = std::move (result);
    return true;
}

juce::var StudioTimeline::encode() const
{
    juce::Array<juce::var> rows;
    for (const auto& [track, lane] : lanes)
    {
        juce::Array<juce::var> items;
        for (const auto& c : lane)
        {
            juce::var item (new juce::DynamicObject());
            auto& o = *item.getDynamicObject();
            o.setProperty ("at", c.at);
            o.setProperty ("offset", c.offset);
            o.setProperty ("length", c.length);
            o.setProperty ("file", c.file);
            o.setProperty ("label", c.label);
            o.setProperty ("gain", c.db);
            o.setProperty ("head", c.head);
            o.setProperty ("tail", c.tail);
            o.setProperty ("fadeIn", c.fadeIn);
            o.setProperty ("fadeOut", c.fadeOut);
            items.add (item);
        }
        juce::var row (new juce::DynamicObject());
        row.getDynamicObject()->setProperty ("track", track);
        row.getDynamicObject()->setProperty ("clips", items);
        rows.add (row);
    }
    return rows;
}

bool StudioTimeline::decode (const juce::var& data, int mask, Frame original)
{
    const auto* rows = data.getArray();
    if (! rows || rows->size() > StudioLane::count) return false;
    StudioTimeline next;
    for (const auto& row : *rows)
    {
        const int i = row["track"];
        const auto* items = row["clips"].getArray();
        if (! row["track"].isInt() || i < 0 || i >= StudioLane::count || (i < StudioLane::upper && !(mask & (1 << i))) || next.lanes.count (i)
            || ! items || items->size() > static_cast<int> (maxClips)) return false;
        auto& lane = next.lanes[i];
        for (const auto& item : *items)
        {
            StudioClip c;
            c.at = item["at"];
            c.offset = item["offset"];
            c.length = item["length"];
            c.file = item["file"].toString();
            c.label = item["label"].toString().substring (0, 80);
            c.db = item["gain"];
            c.head = item["head"];
            c.tail = item["tail"];
            c.fadeIn = item["fadeIn"];
            c.fadeOut = item["fadeOut"];
            if ((i >= StudioLane::upper && c.file.isEmpty()) || ! valid (c, original) || (! lane.empty() && c.at < lane.back().end())) return false;
            lane.push_back (std::move (c));
        }
    }
    lanes.swap (next.lanes);
    return true;
}

void StudioTake::apply (StudioEdit next)
{
    originalFrames = original();
    const auto previousLength = frames;
    const auto audioLength = next.timeline.duration (originalFrames);
    frames = audioLength;
    if (next.video && next.video->valid()) frames = std::max (frames, next.video->sample (next.video->frames, rate));
    const MidiClockMap clock (next.music);
    for (const auto& [id, strip] : next.strips)
        if (strip.midi) frames = std::max (frames, strip.midi->endFrame (clock, rate));
    // Extend a full-range edit only on an existing take. A saved trim may
    // deliberately end at the original recording even if MIDI continues.
    if (edit.end == previousLength && next.end == previousLength && (frames > audioLength || frames < previousLength))
        next.end = frames;
    mask &= (1 << Stem::count) - 1;
    for (int i = StudioLane::upper; i < StudioLane::firstTrack; ++i)
    {
        titles[static_cast<size_t> (i)] = juce::String::fromUTF8 (i == StudioLane::upper ? "高和声" : "低和声");
        if (auto it = next.timeline.lanes.find (i); it != next.timeline.lanes.end() && ! it->second.empty())
            mask |= 1 << i;
    }
    for (int i = StudioLane::firstTrack; i < StudioLane::count; ++i)
    {
        const auto it = next.strips.find (i);
        titles[static_cast<size_t> (i)] = it == next.strips.end() ? juce::String() : it->second.name;
        if (it != next.strips.end()) mask |= 1 << i;
    }
    next.validate (frames, mask);
    edit = std::move (next);
    for (auto& [lane, strip] : edit.strips)
        if (strip.frozen.isNotEmpty() && (strip.freezeKey != freezeKey (lane)
            || ! folder.getChildFile (strip.frozen).existsAsFile())) strip.thaw();
}
}
