#include "audio/MidiPattern.h"
#include <algorithm>
#include <cmath>
#include <set>

namespace voxrack {
namespace {
using Message = juce::MidiMessage;
using Result = juce::Result;
Result fail (const char* message) { return Result::fail (juce::String::fromUTF8 (message)); }
}

MidiClockMap::MidiClockMap (const MusicMap& map)
{
    double tick = 0;
    for (const auto& point : map.points)
    {
        if (! segments_.empty())
        {
            const auto& prev = segments_.back();
            tick += std::round ((point.time - prev.time) / prev.secondsPerTick);
        }
        segments_.push_back ({ tick, point.time, 60. / (point.bpm * ppq) });
    }
}

double MidiClockMap::seconds (double tick) const
{
    auto it = std::upper_bound (segments_.begin(), segments_.end(), tick,
                                [] (double t, const Segment& s) { return t < s.tick; });
    const auto& segment = it == segments_.begin() ? *it : *std::prev (it);
    return segment.time + (tick - segment.tick) * segment.secondsPerTick;
}

double MidiClockMap::ticks (double time) const
{
    auto it = std::upper_bound (segments_.begin(), segments_.end(), time,
                                [] (double t, const Segment& s) { return t < s.time; });
    const auto& segment = it == segments_.begin() ? *it : *std::prev (it);
    return segment.tick + (time - segment.time) / segment.secondsPerTick;
}

int MidiPattern::end() const
{
    int last = 0;
    for (const auto& note : notes) last = std::max (last, note.end());
    return last;
}

bool MidiPattern::valid() const
{
    if (notes.size() > capacity) return false;
    auto ordered = notes;
    std::sort (ordered.begin(), ordered.end(), [] (auto& a, auto& b) { return a.start < b.start; });
    std::array<int, 16 * 128> release {};
    std::multiset<int> active;
    for (const auto& n : ordered)
    {
        if (n.start < 0 || n.start >= limit || n.length <= 0 || n.length > limit - n.start
            || n.pitch < 0 || n.pitch > 127 || n.channel < 1 || n.channel > 16
            || n.velocity <= 0 || n.velocity > 127) return false;
        auto& last = release[size_t ((n.channel - 1) * 128 + n.pitch)];
        if (last > n.start) return false;
        last = n.end();
        active.erase (active.begin(), active.upper_bound (n.start));
        active.insert (last);
        if (active.size() > 64) return false;
    }
    return true;
}

juce::var MidiPattern::encode() const
{
    juce::Array<juce::var> rows;
    for (const auto& n : notes)
        rows.add (juce::Array<juce::var> { n.start, n.length, n.pitch, n.velocity, n.channel });
    return rows;
}

bool MidiPattern::decode (const juce::var& data)
{
    if (! data.isArray() || data.size() > capacity) return false;
    MidiPattern next;
    for (const auto& row : *data.getArray())
    {
        if (! row.isArray() || row.size() != 5) return false;
        for (const auto& v : *row.getArray()) if (! v.isInt()) return false;
        next.notes.push_back ({ row[0], row[1], row[2], row[3], row[4] });
    }
    if (! next.valid()) return false;
    notes.swap (next.notes);
    return true;
}

Result MidiPattern::importFile (const juce::File& file)
{
    if (file.getSize() <= 0 || file.getSize() > 4 * 1024 * 1024) return fail ("请选择 4 MB 以内的 MIDI 文件");
    auto stream = file.createInputStream();
    juce::MidiFile midi;
    int type = 0;
    if (! stream || ! midi.readFrom (*stream, false, &type) || type < 0 || type > 1 || midi.getTimeFormat() <= 0)
        return fail ("仅支持按拍计时的标准 MIDI 0 或 1 型文件");
    MidiPattern next;
    for (int i = 0; i < midi.getNumTracks(); ++i)
    {
        std::map<int, MidiNote> pending;
        for (auto* event : *midi.getTrack (i))
        {
            const auto& m = event->message;
            if (! m.isNoteOnOrOff()) continue;
            const auto time = m.getTimeStamp() * MidiClockMap::ppq / midi.getTimeFormat();
            if (!(time >= 0 && time <= limit)) return fail ("MIDI 超出音序器时间范围");
            const int tick = juce::roundToInt (time);
            const int key = m.getChannel() * 128 + m.getNoteNumber();
            if (m.isNoteOn())
            {
                if (pending.contains (key)) return fail ("同通道同音高存在重叠音符");
                pending[key] = { tick, 1, m.getNoteNumber(), m.getVelocity(), m.getChannel() };
            }
            else if (auto it = pending.find (key); it != pending.end())
            {
                it->second.length = std::max (1, tick - it->second.start);
                next.notes.push_back (it->second);
                pending.erase (it);
                if (next.notes.size() > capacity) return fail ("MIDI 音符过多，请先拆分文件");
            }
        }
        if (! pending.empty()) return fail ("MIDI 缺少音符结束事件");
    }
    if (next.notes.empty() || ! next.valid()) return fail ("没有可用音符，或存在同通道同音重叠及超限和弦");
    notes.swap (next.notes);
    return Result::ok();
}

Result MidiPattern::exportFile (const juce::File& file, const MusicMap& map) const
{
    if (notes.empty() || ! valid() || ! file.hasFileExtension ("mid;midi") || file.isSymbolicLink())
        return fail ("请检查音符与 MIDI 文件名");
    juce::MidiFile midi;
    midi.setTicksPerQuarterNote (MidiClockMap::ppq);
    juce::MidiMessageSequence conductor, track;
    MidiClockMap clock (map);
    for (const auto& p : map.points)
    {
        const auto tick = std::round (clock.ticks (p.time));
        if (tick > limit) break;
        conductor.addEvent (Message::tempoMetaEvent (juce::roundToInt (6.e7 / p.bpm)), tick);
        conductor.addEvent (Message::timeSignatureMetaEvent (p.beats, p.unit), tick);
    }
    std::vector<Message> events;
    for (const auto& n : notes)
    {
        events.push_back (Message::noteOn (n.channel, n.pitch, juce::uint8 (n.velocity)).withTimeStamp (n.start));
        events.push_back (Message::noteOff (n.channel, n.pitch).withTimeStamp (n.end()));
    }
    std::sort (events.begin(), events.end(), [] (const auto& a, const auto& b)
    {
        return a.getTimeStamp() < b.getTimeStamp()
            || (int (a.getTimeStamp()) == int (b.getTimeStamp()) && a.isNoteOff() && b.isNoteOn());
    });
    for (const auto& e : events) track.addEvent (e);
    midi.addTrack (conductor);
    midi.addTrack (track);
    juce::TemporaryFile temp (file);
    auto stream = temp.getFile().createOutputStream();
    if (! stream || ! midi.writeTo (*stream)) return fail ("MIDI 文件写入失败");
    stream->flush();
    if (stream->getStatus().failed()) return fail ("无法完成 MIDI 写入");
    stream.reset();
    return temp.overwriteTargetFileWithTemporary() ? Result::ok() : fail ("无法保存 MIDI 文件");
}

bool MidiVoices::prepare (const MidiPattern& pattern, const MusicMap& map, double rate)
{
    voices_.clear();
    if (! pattern.valid()) return false;
    MidiClockMap clock (map);
    rate_ = rate;
    auto notes = pattern.notes;
    std::sort (notes.begin(), notes.end(), [] (auto& a, auto& b) { return a.start < b.start; });
    juce::int64 latest = 0;
    for (const auto& n : notes)
    {
        auto end = clock.frame (n.end(), rate);
        latest = std::max (latest, end);
        const auto step = juce::MathConstants<double>::twoPi * Message::getMidiNoteInHertz (n.pitch) / rate;
        if (step < juce::MathConstants<double>::pi)
            voices_.push_back ({ clock.frame (n.start, rate), end, latest, step, .16f * float (n.velocity) / 127.f });
    }
    return true;
}

void MidiVoices::add (juce::AudioBuffer<float>& audio, juce::int64 first) const
{
    const auto last = first + audio.getNumSamples();
    auto it = std::upper_bound (voices_.begin(), voices_.end(), first,
                                [] (auto pos, const Voice& v) { return pos < v.latest; });
    for (; it != voices_.end() && it->start < last; ++it)
    {
        const auto& v = *it;
        for (auto pos = std::max (first, v.start); pos < std::min (last, v.end); ++pos)
        {
            const double age = double (pos - v.start);
            const double attack = std::min (1., age / (.004 * rate_));
            const double release = std::min (1., double (v.end - 1 - pos) / (.012 * rate_));
            const double phase = age * v.step;
            const double overtone = v.step < 1.55 ? .24 * std::sin (phase * 2.) : 0.;
            const float sample = v.gain * float ((std::sin (phase) + overtone) * attack * release / (1. + age / rate_));
            for (int ch = 0; ch < 2; ++ch) audio.addSample (ch, int (pos - first), sample);
        }
    }
}
}
