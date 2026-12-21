#include "audio/TakeLayers.h"

namespace voxrack {
namespace {
using File = juce::File;
using Buffer = juce::AudioBuffer<float>;
using Reader = juce::AudioFormatReader;

std::unique_ptr<Reader> openWave (const File& file)
{
    if (file.isSymbolicLink()) return {};
    auto input = file.createInputStream();
    if (! input) return {};
    return std::unique_ptr<Reader> (juce::WavAudioFormat().createReaderFor (input.release(), true));
}

// A new take has an immutable first pass, readable by older studio versions.
bool saveFirst (Reader& in, const File& file, Frame frames)
{
    if (file.exists() || file.isSymbolicLink()) return false;
    juce::TemporaryFile temp (file);
    std::unique_ptr<juce::OutputStream> output = temp.getFile().createOutputStream();
    auto format = juce::AudioFormatWriterOptions().withNumChannels (2).withSampleRate (in.sampleRate).withBitsPerSample (24);
    auto out = juce::WavAudioFormat().createWriterFor (output, format);
    if (! out || ! out->writeFromAudioReader (in, 0, frames) || ! out->flush()) return false;
    out.reset();
    return temp.overwriteTargetFileWithTemporary();
}
}

bool TakeLayer::store (const PunchPlan& p, const File& folder, int mask, Frame first, Frame length, Frame captured,
                       bool newTake, const Stem::Names& names)
{
    if (p.length <= 0 || captured <= 0 || captured > p.captureLength() || first < 0 || length < 1
        || !(mask & 3) || (mask & ~0xfff3))
        return false;
    std::unique_ptr<Reader> readers[Stem::count];
    for (int i = 0; i < Stem::count; ++i)
        if (mask & (1 << i))
        {
            auto& r = readers[i];
            r = openWave (folder.getChildFile (p.file (i)));
            if (! r || r->lengthInSamples != captured || ! juce::approximatelyEqual (r->sampleRate, p.rate)) return false;
        }
    if (newTake && (mask & 0xfff0))
    {
        juce::Array<juce::var> titles;
        for (const auto& name : names) titles.add (name);
        if (! folder.getChildFile ("tracks.json").replaceWithText (juce::JSON::toString (juce::var (titles)))) return false;
    }
    if (newTake)
        for (int i = 0; i < Stem::count; ++i)
            if (readers[i] && ! saveFirst (*readers[i], folder.getChildFile (Stem::fileName (i)), std::min<Frame> (p.length, captured)))
                return false;

    juce::var record (new juce::DynamicObject());
    auto& obj = *record.getDynamicObject();
    obj.setProperty ("created", juce::Time::currentTimeMillis());
    obj.setProperty ("at", first);
    obj.setProperty ("length", length);
    obj.setProperty ("period", p.length);
    obj.setProperty ("frames", captured);
    obj.setProperty ("mask", mask);
    const auto path = folder.getChildFile ("layer_" + p.id + ".json");
    juce::TemporaryFile tmp (path);
    return tmp.getFile().replaceWithText (juce::JSON::toString (record)) && tmp.overwriteTargetFileWithTemporary();
}

std::vector<TakeLayer> TakeLayer::load (const StudioTake& take)
{
    std::vector<TakeLayer> rows;
    if (take.rate < 8000 || ! take.folder.isDirectory()) return rows;
    std::map<juce::String, File> details;
    std::vector<std::pair<Frame, TakeLayer>> batches;
    for (const auto& file : take.folder.findChildFiles (File::findFiles, false, "layer_*.json"))
    {
        if (file.getFileName().startsWith ("layer_tags_"))
        {
            if (! file.isSymbolicLink() && file.getSize() <= 4096)
                details[file.getFileNameWithoutExtension().substring (11)] = file;
            continue;
        }
        PunchPlan p;
        p.id = file.getFileNameWithoutExtension().substring (6);
        if (file.isSymbolicLink() || file.getSize() > 4096 || p.id.length() != 32 || ! p.id.containsOnly ("0123456789abcdef")) continue;
        const auto meta = juce::JSON::parse (file);
        TakeLayer batch;
        batch.batchId = p.id;
        batch.at = meta["at"];
        batch.length = meta["length"];
        batch.count = meta["period"];
        auto& raw = batch.raw;
        raw.frames = meta["frames"];
        raw.mask = meta["mask"];
        raw.folder = take.folder;
        if (batch.at < 0 || batch.at >= take.frames || batch.length <= 0 || batch.length > std::llround (take.rate * 120)
            || batch.count < 1 || batch.count > 384000 * 120 || raw.frames <= 0 || raw.frames > PunchPlan::maxPasses * batch.count
            || raw.frames > PunchPlan::maxFrames
            || (raw.mask & ~0xfff3) || !(raw.mask & 3) || (raw.mask & take.mask) != raw.mask) continue;
        bool valid = true;
        for (int i = 0; i < Stem::count; ++i)
            if (raw.mask & (1 << i))
            {
                raw.files[i] = raw.folder.getChildFile (p.file (i));
                auto r = openWave (raw.files[i]);
                if (! r || r->lengthInSamples != raw.frames || !(r->sampleRate >= 8000 && r->sampleRate <= 384000)
                    || (raw.rate > 0 && ! juce::approximatelyEqual (raw.rate, r->sampleRate))) { valid = false; break; }
                raw.rate = r->sampleRate;
            }
        if (! valid || batch.count != std::llround (static_cast<double> (batch.length) * raw.rate / take.rate)) continue;
        raw.edit.end = raw.frames;
        raw.edit.solo = (raw.mask & 0xfff0) | (raw.mask & 2 ? 2 : 1);
        batches.emplace_back (static_cast<Frame> (meta["created"]), std::move (batch));
    }
    std::sort (batches.begin(), batches.end(), [] (const auto& a, const auto& b)
    {
        return a.first == b.first ? a.second.batchId < b.second.batchId : a.first < b.first;
    });
    for (const auto& entry : batches)
    {
        const auto& batch = entry.second;
        for (Frame off = 0; off < batch.raw.frames; off += batch.count)
        {
            auto pass = batch;
            pass.offset = off;
            pass.count = std::min (batch.count, batch.raw.frames - off);
            if (pass.count < batch.count)
                pass.length = std::llround (static_cast<double> (pass.count) * take.rate / pass.raw.rate);
            if (pass.length <= 0 || pass.end() > take.frames) continue;
            pass.raw.name = "Take " + juce::String (static_cast<int> (rows.size()) + 1);
            const auto key = pass.batchId + "_" + juce::String (off);
            if (auto it = details.find (key); it != details.end())
            {
                const auto tags = juce::JSON::parse (it->second);
                const auto title = tags["name"].toString().trim().substring (0, 40);
                if (title.isNotEmpty()) pass.raw.name = title;
                pass.raw.star = tags["star"];
                pass.archived = tags["archived"];
            }
            rows.push_back (std::move (pass));
        }
    }
    return rows;
}

bool TakeLayer::setDetails (juce::String name, bool star, bool archive)
{
    name = name.trim();
    if (name.isEmpty() || name.length() > 40 || raw.folder.isSymbolicLink()
        || batchId.length() != 32 || ! batchId.containsOnly ("0123456789abcdef")) return false;
    const auto path = raw.folder.getChildFile ("layer_tags_" + batchId + "_" + juce::String (offset) + ".json");
    if (path.isSymbolicLink()) return false;
    juce::var tags (new juce::DynamicObject());
    tags.getDynamicObject()->setProperty ("name", name);
    tags.getDynamicObject()->setProperty ("star", star);
    tags.getDynamicObject()->setProperty ("archived", archive);
    juce::TemporaryFile tmp (path);
    if (! tmp.getFile().replaceWithText (juce::JSON::toString (tags)) || ! tmp.overwriteTargetFileWithTemporary()) return false;
    raw.name = name;
    raw.star = star;
    archived = archive;
    return true;
}

Frame TakeLayer::sourceAt (Frame f) const
{
    return offset + std::llround (static_cast<double> (f - at) * static_cast<double> (count) / static_cast<double> (length));
}

juce::Result TakeLayer::splice (StudioJob& job, StudioTake& draft, Frame first, Frame last,
                                std::vector<File>* created, LayerBlend blend) const
{
    const int tracks = raw.mask & blend.tracks;
    if (! tracks || (tracks & draft.mask) != tracks || blend.inMs < 0 || blend.outMs < 0
        || blend.inMs > 200 || blend.outMs > 200 || first < at || last > end() || last <= first || last > draft.frames)
        return juce::Result::fail (juce::String::fromUTF8 ("划选范围超出录音层"));
    auto next = draft;
    std::vector<File> rendered;
    for (int i = 0; i < Stem::count; ++i)
        if (tracks & (1 << i))
        {
            auto result = job.splice (raw, i, sourceAt (first), sourceAt (last), next, i, first,
                                      std::llround (draft.rate * blend.inMs / 1000.), last - first,
                                      std::llround (draft.rate * blend.outMs / 1000.), blend.equalPower);
            if (result.failed())
            {
                for (const auto& file : rendered) file.deleteFile();
                return result;
            }
            for (const auto& clip : next.edit.timeline.lanes.at (i))
                if (clip.at == first) rendered.push_back (draft.folder.getChildFile (clip.file));
        }
    // Do not play the frozen mix or two copies of the lead on top of the comp.
    const int audible = draft.edit.audible (draft.mask);
    const int vocal = (tracks & 3) == 3 ? ((audible & 3) == 1 ? 1 : 2) : (tracks & 3);
    next.edit.solo = (audible & ~7) | (vocal ? vocal : (audible & 3)) | (tracks & 0xfff0)
                     | ((audible & 4) ? draft.mask & 8 : 0);
    if (created) created->insert (created->end(), rendered.begin(), rendered.end());
    draft = std::move (next);
    return juce::Result::ok();
}

// Precompute the beat schedule in device samples. A is often a weak beat
// or even between beats, so wrapping must not introduce a new downbeat.
void TakeLayer::prepareClicks (PunchPlan& plan, const MusicMap& map, double begin)
{
    plan.clicks.clear();
    plan.mappedLead = -1;
    if (! map.enabled) return;
    const int bar = map.barAt (begin);
    const double offset = (begin - map.timeOf (bar)) / map.at (begin).duration();
    const double prior = map.timeOf (bar - plan.bars);
    const double start = prior + offset * map.at (prior).duration();
    plan.mappedLead = juce::roundToInt ((begin - start) * plan.rate);
    // Include beats just before the mathematical boundary that round to
    // the same device frame. The integer bounds below exclude the next pass.
    for (auto tick : map.grid (start - .5 / plan.rate, begin + plan.length / plan.rate, 1))
    {
        const int f = juce::roundToInt ((tick.time - begin) * plan.rate);
        if (f >= -plan.mappedLead && f < plan.length) plan.clicks.push_back ({ f, tick.downbeat });
    }
}

// Only the backing loops between A and B. Explicit pre/post-roll uses
// the audible draft, including edits, and is routed solely to the cue.
bool TakeLayer::prepareGuide (PunchPlan& plan, const StudioTake& take, Frame first, Frame last, bool fullMix,
                              const std::atomic<bool>* cancelled)
{
    if (fullMix && ! take.edit.audible (take.mask)) return true;
    if (! fullMix && ! (take.mask & 8) && ! plan.preRoll && ! plan.postRoll) return true;
    const int lead = plan.lead();
    plan.guide.setSize (2, plan.guideLength());
    plan.guide.clear();
    Buffer part (2, 4097);
    const auto read = [&] (StudioReader& reader, Frame anchor, int start, int stop, int origin)
    {
        const double ratio = take.rate / plan.rate;
        int dst = start;
        while (dst < stop)
        {
            if (cancelled && *cancelled) return false;
            const auto x = static_cast<double> (anchor) + (dst - origin) * ratio;
            if (x < 0) { ++dst; continue; }
            const auto base = static_cast<Frame> (x);
            if (base >= take.frames) break;
            if (! reader.read (part, base, 4097)) return false;
            while (dst < stop)
            {
                const auto local = static_cast<double> (anchor - base) + (dst - origin) * ratio;
                if (local >= 4096) break;
                const int i = std::max (0, static_cast<int> (local));
                for (int c = 0; c < 2; ++c)
                    plan.guide.setSample (c, dst, std::lerp (part.getSample (c, i), part.getSample (c, i + 1),
                                                            static_cast<float> (local - i)));
                ++dst;
            }
        }
        return true;
    };
    if (fullMix)
    {
        StudioReader reader;
        return reader.open (take) && read (reader, first, 0, plan.guideLength(), lead);
    }
    if (take.mask & 8)
    {
        auto bed = take;
        bed.edit.solo = 8;
        StudioReader reader;
        if (! reader.open (bed) || ! read (reader, first, 0, lead + plan.length, lead)) return false;
    }
    if (plan.preRoll || plan.postRoll)
    {
        StudioReader reader;
        const auto tail = lead + plan.length;
        if (! reader.open (take) || ! read (reader, first, lead - plan.preRoll, lead, lead)
            || ! read (reader, last, tail, tail + plan.postRoll, tail)) return false;
    }
    return true;
}
}
