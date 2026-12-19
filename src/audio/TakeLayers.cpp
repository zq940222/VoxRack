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

bool TakeLayer::store (const PunchPlan& p, const File& folder, int mask, Frame first, Frame length, Frame captured, bool newTake)
{
    if (captured <= 0 || captured > Frame (p.length) * p.passes || first < 0 || length < 1 || mask < 1 || mask > 3)
        return false;
    std::unique_ptr<Reader> readers[2];
    for (int i = 0; i < 2; ++i)
        if (mask & (1 << i))
        {
            auto& r = readers[i];
            r = openWave (folder.getChildFile (p.file (i)));
            if (! r || r->lengthInSamples != captured || ! juce::approximatelyEqual (r->sampleRate, p.rate)) return false;
        }
    if (newTake)
        for (int i = 0; i < 2; ++i)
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
    std::vector<std::pair<Frame, TakeLayer>> batches;
    for (const auto& file : take.folder.findChildFiles (File::findFiles, false, "layer_*.json"))
    {
        PunchPlan p;
        p.id = file.getFileNameWithoutExtension().substring (6);
        if (file.isSymbolicLink() || file.getSize() > 4096 || p.id.length() != 32 || ! p.id.containsOnly ("0123456789abcdef")) continue;
        const auto meta = juce::JSON::parse (file);
        TakeLayer batch;
        batch.at = meta["at"];
        batch.length = meta["length"];
        batch.count = meta["period"];
        auto& raw = batch.raw;
        raw.frames = meta["frames"];
        raw.mask = meta["mask"];
        raw.folder = take.folder;
        if (batch.at < 0 || batch.at >= take.frames || batch.length <= 0 || batch.length > std::llround (take.rate * 120)
            || batch.count < 1 || batch.count > 384000 * 120 || raw.frames <= 0 || raw.frames > 32 * batch.count
            || raw.mask <= 0 || raw.mask != (take.mask & 3)) continue;
        bool valid = true;
        for (int i = 0; i < 2; ++i)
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
        raw.edit.solo = raw.mask & 2 ? 2 : 1;
        batches.emplace_back (static_cast<Frame> (meta["created"]), std::move (batch));
    }
    std::stable_sort (batches.begin(), batches.end(), [] (const auto& a, const auto& b) { return a.first < b.first; });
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
            rows.push_back (std::move (pass));
        }
    }
    return rows;
}

Frame TakeLayer::sourceAt (Frame f) const
{
    return offset + std::llround (static_cast<double> (f - at) * static_cast<double> (count) / static_cast<double> (length));
}

juce::Result TakeLayer::splice (StudioJob& job, StudioTake& draft, Frame first, Frame last,
                                std::vector<File>* created) const
{
    if (first < at || last > end() || last <= first || last > draft.frames || (draft.mask & 3) != raw.mask)
        return juce::Result::fail (juce::String::fromUTF8 ("划选范围超出录音层"));
    auto next = draft;
    std::vector<File> rendered;
    for (int i = 0; i < 2; ++i)
        if (raw.mask & (1 << i))
        {
            auto result = job.splice (raw, i, sourceAt (first), sourceAt (last), next, i, first,
                                      std::llround (draft.rate * .005), last - first);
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
    const int vocal = (audible & 3) == 1 ? 1 : (raw.mask & 2) ? 2 : 1;
    next.edit.solo = (audible & ~7) | vocal | ((audible & 4) ? draft.mask & 8 : 0);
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

// Prepare the lead-in and one guide loop outside the audio callback. Only
// the independent backing stem repeats, never the previous lead or mix.
bool TakeLayer::prepareGuide (PunchPlan& plan, const StudioTake& take, Frame first, Frame last)
{
    if (! (take.mask & 8)) return true;
    auto bed = take;
    bed.edit.solo = 8;
    StudioReader reader;
    if (! reader.open (bed)) return false;
    const auto before = std::min<Frame> (first, std::llround (plan.lead() * take.rate / plan.rate));
    const auto size = static_cast<int> (last - first + before);
    const auto start = first - before;
    plan.guide.setSize (2, plan.lead() + plan.length);
    plan.guide.clear();
    // Chunked reads keep scratch space bounded even at high device rates.
    Buffer part (2, 4097);
    int dst = std::max (0, plan.lead() - juce::roundToInt (static_cast<double> (before) * plan.rate / take.rate));
    for (int i = 0; i < size; i += 4096)
    {
        const int n = std::min (4097, size - i);
        if (! reader.read (part, start + i, n)) return false;
        while (dst < plan.guide.getNumSamples())
        {
            const double x = static_cast<double> (before) + (dst - plan.lead()) * take.rate / plan.rate - i;
            if (x >= 4096) break;
            const int a = std::clamp (static_cast<int> (x), 0, n - 1);
            for (int c = 0; c < 2; ++c)
                plan.guide.setSample (c, dst, std::lerp (part.getSample (c, a), part.getSample (c, std::min (a + 1, n - 1)),
                                                        static_cast<float> (std::max (0., x - a))));
            ++dst;
        }
    }
    return true;
}
}
