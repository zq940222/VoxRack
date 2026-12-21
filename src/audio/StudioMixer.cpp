#include "audio/StudioPlugins.h"
#include "audio/VocalScore.h"
#include <algorithm>
#include <cmath>

namespace voxrack {
namespace {
using Var = juce::var;
using Str = juce::String;
using Buffer = juce::AudioBuffer<float>;
constexpr int blockSize = 2048;
Var chainData (const TrackStrip& strip)
{
    juce::Array<Var> items;
    for (const auto& fx : strip.inserts)
        items.add (juce::Array<Var> { int (fx.kind), fx.value, fx.bypass, fx.identifier, fx.name, fx.state });
    return items;
}
Var points (const TrackStrip::Curve& curve)
{
    juce::Array<Var> data;
    for (const auto& [frame, value] : curve) { data.add (frame); data.add (value); }
    return data;
}
bool readCurve (const Var& data, TrackStrip::Curve& curve, int low, int high)
{
    if (! data.isArray() || data.size() % 2 || data.size() > int (TrackStrip::maxPoints * 2)) return false;
    for (int i = 0; i < data.size(); i += 2)
    {
        if ((! data[i].isInt64() && ! data[i].isInt()) || ! data[i+1].isInt()) return false;
        const Frame frame = data[i];
        const int value = data[i+1];
        if (frame < 0 || frame >= (Frame (1) << 40) || value < low || value > high
            || ! curve.emplace (frame, value).second) return false;
    }
    return true;
}
}

int TrackInsert::minimum() const { return kind == gain ? -600 : kind == compressor ? -480 : 0; }
int TrackInsert::maximum() const { return kind == gain ? 240 : kind == drive ? 300 : kind == width ? 200 : 0; }
Str TrackInsert::label() const
{
    static const char* names[] { "增益", "饱和", "压缩", "立体声宽度" };
    return kind == external ? name : Str::fromUTF8 (names[kind]);
}

float TrackStrip::at (const Curve& curve, Frame pos)
{
    if (curve.empty()) return 0;
    const auto b = curve.upper_bound (pos);
    if (b == curve.begin()) return float (b->second);
    const auto a = std::prev (b);
    if (b == curve.end()) return float (a->second);
    return std::lerp (float (a->second), float (b->second), float (pos - a->first) / float (b->first - a->first));
}

int StudioEdit::addTrack (const Str& title)
{
    for (int i = StudioLane::firstTrack; i < StudioLane::count; ++i)
        if (! strips.contains (i))
        {
            auto& strip = strips[i];
            strip.name = title.trim().substring (0, 48);
            if (strip.name.isEmpty()) strip.name = Str::fromUTF8 ("音轨 ") + Str (i - StudioLane::firstTrack + 1);
            gain[i] = 0;
            mute &= ~(1 << i);
            solo &= ~(1 << i);
            return i;
        }
    return -1;
}

bool StudioEdit::removeTrack (int lane)
{
    if (lane < StudioLane::firstTrack || lane >= StudioLane::count || ! strips.erase (lane)) return false;
    gain[lane] = 0;
    mute &= ~(1 << lane);
    solo &= ~(1 << lane);
    timeline.lanes.erase (lane);
    std::erase_if (vocalEdits, [lane] (const auto& e) { return e->track == lane; });
    return true;
}

Var StudioEdit::encodeStrips() const
{
    juce::Array<Var> rows;
    for (const auto& [id, strip] : strips)
    {
        Var row (new juce::DynamicObject());
        auto& o = *row.getDynamicObject();
        o.setProperty ("id", id);
        o.setProperty ("name", strip.name);
        if (strip.midi) o.setProperty ("midi", strip.midi->encode());
        if (strip.midi && (strip.midi->instrument.kind != Instrument::reference || strip.midi->instrument.swing != 0))
            o.setProperty ("instrument", strip.midi->instrument.encode());
        o.setProperty ("pan", strip.pan);
        if (strip.spatial != SpatialTrack {}) o.setProperty ("spatial", strip.spatial.encode());
        if (strip.smart.learned) o.setProperty ("smart", strip.smart.encode());
        o.setProperty ("inserts", chainData (strip));
        o.setProperty ("volume", points (strip.volume));
        o.setProperty ("balance", points (strip.balance));
        o.setProperty ("frozen", strip.frozen);
        o.setProperty ("key", strip.freezeKey);
        rows.add (row);
    }
    return rows;
}

bool StudioEdit::decodeStrips (const Var& data)
{
    if (! data.isArray() || data.size() > StudioLane::count) return false;
    decltype (strips) next;
    for (const auto& row : *data.getArray())
    {
        const int id = row["id"];
        auto* fx = row["inserts"].getArray();
        if (! row["id"].isInt() || id < 0 || id >= StudioLane::count || next.contains (id)
            || ! fx || fx->size() > int (TrackStrip::slots) || ! row["pan"].isInt()) return false;
        auto& strip = next[id];
        strip.name = row["name"].toString().trim().substring (0, 48);
        if (row.hasProperty ("midi"))
        {
            auto pattern = std::make_shared<MidiPattern>();
            if (id < StudioLane::firstTrack || ! pattern->decode (row["midi"])) return false;
            if (row.hasProperty ("instrument") && ! pattern->instrument.decode (row["instrument"])) return false;
            strip.midi = std::move (pattern);
        }
        else if (row.hasProperty ("instrument")) return false;
        strip.pan = row["pan"];
        if (row.hasProperty ("spatial") && ! strip.spatial.decode (row["spatial"])) return false;
        strip.smart = SmartTrack::decode (row["smart"]);
        if ((id >= StudioLane::firstTrack && strip.name.isEmpty()) || strip.pan < -100 || strip.pan > 100
            || ! readCurve (row["volume"], strip.volume, -600, 120)
            || ! readCurve (row["balance"], strip.balance, -100, 100)) return false;
        for (const auto& item : *fx)
        {
            if (! item.isArray() || item.size() != 6 || ! item[0].isInt() || ! item[1].isInt()
                || ! item[2].isBool() || int (item[0]) < 0 || int (item[0]) > TrackInsert::external) return false;
            TrackInsert insert { static_cast<TrackInsert::Kind> (int (item[0])), int (item[1]), bool (item[2]),
                                 item[3].toString(), item[4].toString(), item[5].toString() };
            if (insert.value < insert.minimum() || insert.value > insert.maximum()
                || (insert.kind == TrackInsert::external && insert.identifier.isEmpty())) return false;
            strip.inserts.push_back (std::move (insert));
        }
        const auto file = row["frozen"].toString();
        if (file.length() == 41 && file.startsWith ("clip_") && file.endsWith (".wav")
            && file.substring (5, 37).containsOnly ("0123456789abcdef"))
        {
            strip.frozen = file;
            strip.freezeKey = row["key"].toString();
        }
    }
    strips.swap (next);
    return true;
}

Str StudioTake::freezeKey (int lane) const
{
    StudioTimeline input;
    input.lanes[lane] = edit.timeline.clips (lane, original());
    juce::Array<Var> key { source (lane).getFileName(), rate, frames, input.encode(), chainData (edit.strips.at (lane)) };
    if (const auto& midi = edit.strips.at (lane).midi)
    {
        key.add (midi->encode());
        if (midi->instrument.kind != Instrument::reference) key.add (midi->instrument.encode());
        key.add (edit.music.encode()["points"]);
        key.add (edit.music.points.front().time);
    }
    return Str (juce::JSON::toString (key, true).hashCode64());
}

std::unique_ptr<IsolatedRack> StudioPlugins::create (const TrackInsert& fx, double rate) const
{
    for (const auto& type : known)
        if ((type.pluginFormatName == "AudioUnit" || type.pluginFormatName == "VST3")
            && type.createIdentifierString() == fx.identifier)
        {
            RackPlan plan { { type, { fx.identifier, fx.name, false, fx.state } } };
            auto worker = std::make_unique<IsolatedRack> (std::move (plan), rate, blockSize, 0);
            if (worker->waitUntilReady()) return worker;
            break;
        }
    return {};
}

struct StudioReader::Channel
{
    struct Region { StudioClip clip; juce::AudioFormatReader* reader; float gain; };
    std::vector<Region> regions;
    TrackStrip strip;
    SmartProcessor smart;
    MidiVoices midi;
    std::shared_ptr<const StudioPlugins> plugins;
    std::vector<std::unique_ptr<IsolatedRack>> workers;
    Frame cursor = -1;
    double rate = 0;
    float fader = 1;
    int delay = 0;

    bool prepare()
    {
        workers.clear();
        delay = 0;
        for (const auto& fx : strip.inserts)
        {
            if (fx.bypass || fx.kind != TrackInsert::external) continue;
            if (! plugins) return false;
            auto worker = plugins->create (fx, rate);
            if (! worker) return false;
            delay += worker->latency();
            if (delay > 16384) return false;
            workers.push_back (std::move (worker));
        }
        return true;
    }

    bool process (Buffer& audio)
    {
        size_t external = 0;
        for (const auto& fx : strip.inserts)
        {
            if (fx.bypass) continue;
            if (fx.kind == TrackInsert::external)
            {
                if (! workers[external++]->renderOffline (audio)) return false;
                continue;
            }
            const float scale = juce::Decibels::decibelsToGain (float (fx.value) * .1f, -60.f);
            if (fx.kind == TrackInsert::gain) { audio.applyGain (scale); continue; }
            auto* l = audio.getWritePointer (0);
            auto* r = audio.getWritePointer (1);
            for (int i = 0; i < audio.getNumSamples(); ++i)
            {
                if (fx.kind == TrackInsert::width)
                {
                    const float mid = (l[i] + r[i]) * .5f;
                    const float side = (l[i] - r[i]) * .005f * float (fx.value);
                    l[i] = mid + side;
                    r[i] = mid - side;
                }
                else if (fx.kind == TrackInsert::drive)
                {
                    l[i] = std::tanh (scale * l[i]);
                    r[i] = std::tanh (scale * r[i]);
                }
                else if (fx.kind == TrackInsert::compressor)
                {
                    // Stereo-linked, instantaneous 4:1 transfer above threshold.
                    const float peak = std::max (std::abs (l[i]), std::abs (r[i]));
                    if (peak <= scale) continue;
                    const auto reduction = std::pow (scale / peak, .75f);
                    l[i] *= reduction;
                    r[i] *= reduction;
                }
            }
        }
        return true;
    }

    bool mix (Buffer& out, Buffer& scratch, Buffer& audio, Frame first, int count)
    {
        // Restart stateful inserts on a seek. Prime their combined latency
        // once and discard pre-roll before advancing the output clock.
        int skip = 0;
        if (first != cursor)
        {
            if (cursor >= 0 && ! workers.empty() && ! prepare()) return false;
            smart.prepare (rate, strip.smart);
            skip = delay;
        }
        int written = 0;
        while (written < count)
        {
            const int frames = std::min (blockSize, count - written + skip);
            const Frame pos = first + written + delay - skip;
            audio.setSize (2, frames, false, false, true);
            audio.clear();
            // Non-overlapping clips have strictly increasing ends, even across gaps.
            auto it = std::upper_bound (regions.begin(), regions.end(), pos,
                [] (Frame p, const Region& r) { return p < r.clip.end(); });
            for (; it != regions.end(); ++it)
            {
                const auto& region = *it;
                const auto& c = region.clip;
                if (c.at >= pos + frames) break;
                const auto begin = std::max (pos, c.at);
                const auto stop = std::min (pos + frames, c.end());
                if (begin >= stop) continue;
                const auto source = c.offset + begin - c.at;
                auto* reader = region.reader;
                const auto length = std::min (stop - begin, reader->lengthInSamples - source);
                if (length <= 0) continue;
                if (! reader->read (&scratch, 0, int (length), source, true, true)) return false;
                for (int ch = 0; ch < 2; ++ch)
                {
                    auto* dst = audio.getWritePointer (ch, int (begin - pos));
                    const auto* src = scratch.getReadPointer (reader->numChannels > 1 ? ch : 0);
                    if (c.fadeIn == 0 && c.fadeOut == 0)
                        juce::FloatVectorOperations::copyWithMultiply (dst, src, region.gain, int (length));
                    else
                        for (int j = 0; j < length; ++j) dst[j] = src[j] * region.gain * c.envelope (begin + j);
                }
            }
            if (strip.midi) midi.add (audio, pos);
            if (! process (audio)) return false;
            smart.process (audio);
            const auto dropped = std::min (frames, skip);
            skip -= dropped;
            if (dropped == frames) continue;
            if (strip.balance.empty() && strip.volume.empty())
            {
                const auto pan = std::clamp (float (strip.pan) * .01f, -1.f, 1.f);
                out.addFrom (0, written, audio, 0, dropped, frames - dropped, fader * (1.f - std::max (pan, 0.f)));
                out.addFrom (1, written, audio, 1, dropped, frames - dropped, fader * (1.f + std::min (pan, 0.f)));
                written += frames - dropped;
                continue;
            }
            for (int j = dropped; j < frames; ++j, ++written)
            {
                const auto p = first + written;
                const auto pan = std::clamp ((float (strip.pan) + TrackStrip::at (strip.balance, p)) * .01f, -1.f, 1.f);
                float gain = fader;
                if (! strip.volume.empty()) gain *= juce::Decibels::decibelsToGain (.1f * TrackStrip::at (strip.volume, p), -60.f);
                out.addSample (0, written, audio.getSample (0, j) * gain * (1.f - std::max (pan, 0.f)));
                out.addSample (1, written, audio.getSample (1, j) * gain * (1.f + std::min (pan, 0.f)));
            }
        }
        cursor = first + count;
        return true;
    }
};

bool StudioReader::open (const StudioTake& t, bool withMix)
{
    channels_.clear();
    readers_.clear();
    edit_ = t.edit;
    edit_.validate (t.frames, t.mask);
    const int active = edit_.audible (t.mask);
    silentVideo_ = false;
    if (t.frames < 1 || !(t.rate >= 8000 && t.rate <= 384000) || t.invalidTimeline) return false;
    // Drive the picture from the audio clock even before the first dub is
    // recorded, with the original soundtrack muted.
    if (! active)
    {
        silentVideo_ = edit_.video && edit_.video->valid();
        return silentVideo_;
    }
    decltype (channels_) ready;
    scratch_.setSize (2, blockSize);
    audio_.setSize (2, blockSize);
    for (int i = 0; i < StudioLane::count; ++i)
    {
        if (!(active & (1 << i))) continue;
        auto channel = std::make_shared<Channel>();
        channel->rate = t.rate;
        channel->plugins = t.plugins;
        channel->fader = withMix ? juce::Decibels::decibelsToGain (edit_.gain[i], -60.f) : 1.f;
        if (auto found = edit_.strips.find (i); found != edit_.strips.end())
        {
            if (withMix) channel->strip = found->second;
            else channel->strip.midi = found->second.midi;
        }
        auto& strip = channel->strip;
        auto clips = edit_.timeline.clips (i, t.original());
        if (strip.frozen.isNotEmpty() && strip.freezeKey == t.freezeKey (i))
        {
            const auto file = t.folder.getChildFile (strip.frozen);
            if (! file.isSymbolicLink() && file.getParentDirectory() == t.folder && file.existsAsFile())
            {
                StudioClip frozen;
                frozen.file = strip.frozen;
                frozen.length = t.frames;
                clips = { frozen };
                strip.inserts.clear();
                strip.midi.reset();
            }
        }
        if (strip.midi && (! clips.empty() || ! channel->midi.prepare (*strip.midi, edit_.music, t.rate, t.folder))) return false;
        channel->regions.reserve (clips.size());
        Frame previousEnd = 0;
        for (const auto& clip : clips)
        {
            if (clip.at < previousEnd || clip.length <= 0 || clip.length > t.frames - clip.at
                || clip.offset < 0 || clip.offset > std::numeric_limits<Frame>::max() - clip.length
                || ! std::isfinite (clip.db)) return false;
            previousEnd = clip.end();
            auto file = clip.file.isEmpty() ? t.source (i) : t.folder.getChildFile (clip.file);
            if (file.isSymbolicLink() || file.getParentDirectory() != t.folder) return false;
            auto& reader = readers_[file.getFileName()];
            if (! reader)
            {
                if (file.hasFileExtension ("wav"))
                {
                    juce::WavAudioFormat wav;
                    auto input = file.createInputStream();
                    if (input) reader.reset (wav.createReaderFor (input.release(), true));
                }
                else
                {
                    juce::AudioFormatManager formats;
                    formats.registerBasicFormats();
                    reader.reset (formats.createReaderFor (file));
                }
            }
            if (! reader || ! juce::approximatelyEqual (t.rate, reader->sampleRate)
                || (clip.file.isNotEmpty() && clip.offset + clip.length > reader->lengthInSamples)) return false;
            channel->regions.push_back ({ clip, reader.get(), juce::Decibels::decibelsToGain (clip.db, -60.f) });
        }
        if (! channel->prepare()) return false;
        ready.push_back (std::move (channel));
    }
    channels_.swap (ready);
    return true;
}

bool StudioReader::read (Buffer& out, Frame first, int count)
{
    if ((channels_.empty() && ! silentVideo_) || out.getNumChannels() < 2 || count > out.getNumSamples() || first < 0 || count <= 0
        || first > std::numeric_limits<Frame>::max() - count - 16384) return false;
    out.clear (0, count);
    for (const auto& channel : channels_)
        if (! channel->mix (out, scratch_, audio_, first, count)) return false;
    if (first >= edit_.start + edit_.fadeIn && first <= edit_.end - edit_.fadeOut - count) return true;
    for (int i = 0; i < count; ++i)
    {
        const float scale = edit_.envelope (first + i);
        for (int ch = 0; ch < 2; ++ch) out.getWritePointer (ch)[i] *= scale;
    }
    return true;
}
}
