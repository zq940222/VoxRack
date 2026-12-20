#include "audio/RecordingStudio.h"
#include "audio/VocalScore.h"
#include <algorithm>
#include <cmath>
#include <thread>

namespace voxrack {
namespace {
using Buffer = juce::AudioBuffer<float>;
bool safeVersion (const juce::String& name)
{
    return name.startsWith ("studio_") && name.endsWithIgnoreCase (".wav") &&
           ! name.containsAnyOf ("/\\:") && ! name.contains ("..");
}

std::unique_ptr<juce::AudioFormatReader> readerFor (const juce::File& f)
{
    juce::WavAudioFormat wav;
    auto input = f.createInputStream();
    if (! input) return {};
    return std::unique_ptr<juce::AudioFormatReader> (wav.createReaderFor (input.release(), true));
}
}

int StudioEdit::audible (int mask) const { return (solo & mask) ? solo & mask : mask & ~mute; }

void StudioEdit::validate (Frame length, int mask)
{
    if (start < 0 || start >= length || end <= start || end > length) { start = 0; end = length; }
    fadeIn = std::clamp<Frame> (fadeIn, 0, end - start);
    fadeOut = std::clamp<Frame> (fadeOut, 0, end - start);
    mute &= mask;
    solo &= mask;
    for (auto& db : gain) db = std::isfinite (db) ? std::clamp (db, -60.0f, 12.0f) : 0;
    if (! master.valid()) master = {};
    if (! safeVersion (version)) version.clear();
    if (version.isEmpty() || !(mask & 1)) useVersion = false;
}

float StudioEdit::envelope (Frame pos) const noexcept
{
    if (pos < start || pos >= end) return 0;
    float v = 1;
    if (fadeIn && pos - start < fadeIn) v = static_cast<float> (pos - start) / static_cast<float> (fadeIn);
    if (fadeOut && end - pos <= fadeOut)
        v *= static_cast<float> (end - pos - 1) / static_cast<float> (fadeOut);
    return v;
}

juce::File StudioTake::source (int i) const
{
    if (i == 0 && edit.useVersion && safeVersion (edit.version)) return folder.getChildFile (edit.version);
    return i >= 0 && i < Stem::count ? files[i] : juce::File();
}

std::vector<StudioTake> StudioTake::scan (const juce::File& root, const juce::File& exclude)
{
    std::vector<StudioTake> takes;
    if (! root.isDirectory()) return takes;
    for (const auto& dir : root.findChildFiles (juce::File::findDirectories, false))
    {
        if (dir == exclude) continue;
        StudioTake t;
        t.folder = dir;
        t.name = dir.getFileName();
        const auto titles = juce::JSON::parse (dir.getChildFile ("tracks.json"));
        for (int i = 0; i < Stem::count; ++i)
        {
            auto f = dir.getChildFile (Stem::fileName (i));
            if (! f.existsAsFile()) continue;
            auto r = readerFor (f);
            if (! r || r->lengthInSamples <= 0 || !(r->sampleRate >= 8000 && r->sampleRate <= 384000)
                || r->numChannels == 0 || (t.rate > 0 && ! juce::approximatelyEqual (r->sampleRate, t.rate))) continue;
            t.rate = r->sampleRate;
            t.frames = std::max (t.frames, r->lengthInSamples);
            t.mask |= 1 << i;
            t.files[i] = f;
            auto& name = t.titles[static_cast<size_t> (i)];
            if (titles.isArray() && i < titles.size()) name = titles[i].toString().substring (0, 48);
            if (name.isEmpty()) name = Stem::title (i);
        }
        if (! t.mask) continue;
        t.originalFrames = t.frames;
        auto& edit = t.edit;
        // Prefer the finished mix. Without it play the separate parts, never both vocal taps.
        edit.mute = (t.mask & 4) ? t.mask & ~4 : (t.mask & 2) ? t.mask & 1 : 0;
        edit.end = t.frames;
        const auto meta = juce::JSON::parse (dir.getChildFile ("studio.json"));
        if (meta.isObject() && static_cast<int> (meta["schema"]) == 1)
        {
            const auto title = meta["name"].toString().trim();
            if (title.isNotEmpty()) t.name = title;
            t.star = meta["star"];
            if (meta.hasProperty ("timeline"))
            {
                t.invalidTimeline = ! edit.timeline.decode (meta["timeline"], t.mask, t.originalFrames);
                t.frames = edit.timeline.duration (t.originalFrames);
            }
            if (auto* entries = meta["vocalEdits"].getArray())
                for (const auto& entry : *entries)
                    if (auto saved = VocalEdit::decode (entry, t)) edit.vocalEdits.push_back (std::move (saved));
            edit.start = meta["start"];
            edit.end = meta["end"];
            edit.fadeIn = meta["fadeIn"];
            edit.fadeOut = meta["fadeOut"];
            if (meta.hasProperty ("music")) edit.music.decode (meta["music"]);
            edit.master = MasterSettings::decode (meta["master"]);
            edit.solo = meta["solo"];
            edit.mute = meta["mute"];
            edit.version = meta["version"].toString();
            edit.useVersion = meta["useVersion"];
            if (const auto* levels = meta["levels"].getArray(); levels)
                for (int i = 0; i < StudioLane::count && i < levels->size(); ++i) edit.gain[i] = levels->getReference (i);
        }
        t.apply (std::move (edit));
        if (edit.useVersion && ! t.source (0).existsAsFile()) edit.useVersion = false;
        takes.push_back (std::move (t));
    }
    std::sort (takes.begin(), takes.end(), [] (const StudioTake& a, const StudioTake& b)
    { return a.folder.getFileName().compareNatural (b.folder.getFileName()) > 0; });
    return takes;
}

bool StudioTake::save() const
{
    if (! folder.isDirectory() || invalidTimeline) return false;
    juce::var root (new juce::DynamicObject());
    auto& o = *root.getDynamicObject();
    o.setProperty ("schema", 1);
    if (! edit.timeline.lanes.empty()) o.setProperty ("timeline", edit.timeline.encode());
    if (! edit.vocalEdits.empty())
    {
        juce::Array<juce::var> entries;
        for (const auto& saved : edit.vocalEdits) entries.add (saved->encode());
        o.setProperty ("vocalEdits", entries);
    }
    o.setProperty ("name", name);
    o.setProperty ("star", star);
    o.setProperty ("start", edit.start);
    o.setProperty ("end", edit.end);
    o.setProperty ("fadeIn", edit.fadeIn);
    o.setProperty ("fadeOut", edit.fadeOut);
    o.setProperty ("mute", edit.mute);
    o.setProperty ("master", edit.master.encode());
    o.setProperty ("music", edit.music.encode());
    o.setProperty ("solo", edit.solo);
    o.setProperty ("version", edit.version);
    o.setProperty ("useVersion", edit.useVersion);
    juce::Array<juce::var> values;
    for (float db : edit.gain) values.add (db);
    o.setProperty ("levels", values);
    juce::TemporaryFile temp (folder.getChildFile ("studio.json"));
    return temp.getFile().replaceWithText (juce::JSON::toString (root)) && temp.overwriteTargetFileWithTemporary();
}

bool StudioReader::open (const StudioTake& t)
{
    edit_ = t.edit;
    edit_.validate (t.frames, t.mask);
    const int active = edit_.audible (t.mask);
    readers_.clear();
    regions_.clear();
    if (! active || t.frames < 1 || t.rate < 8000 || t.invalidTimeline) return false;
    for (int i = 0; i < StudioLane::count; ++i)
    {
        if (! (active & (1 << i))) continue;
        for (const auto& clip : edit_.timeline.clips (i, t.original()))
        {
            auto file = clip.file.isEmpty() ? t.source (i) : t.folder.getChildFile (clip.file);
            if (file.isSymbolicLink() || file.getParentDirectory() != t.folder) return false;
            auto& reader = readers_[file.getFileName()];
            if (! reader) reader = readerFor (file);
            if (! reader || ! juce::approximatelyEqual (t.rate, reader->sampleRate)
                || (clip.file.isNotEmpty() && clip.offset + clip.length > reader->lengthInSamples)) return false;
            const auto gain = juce::Decibels::decibelsToGain (edit_.gain[i], -60.f)
                            * juce::Decibels::decibelsToGain (clip.db, -60.f);
            regions_.push_back ({ clip, reader.get(), gain });
        }
    }
    return true;
}

bool StudioReader::read (Buffer& out, Frame first, int count)
{
    if (out.getNumChannels() < 2 || count > out.getNumSamples() || first < 0 || count <= 0) return false;
    if (scratch_.getNumSamples() < count) scratch_.setSize (2, count);
    out.clear (0, count);
    for (const auto& region : regions_)
    {
        const auto& c = region.clip;
        const auto begin = std::max (first, c.at);
        const auto stop = std::min (first + count, c.end());
        if (begin >= stop) continue;
        const auto source = c.offset + begin - c.at;
        auto* r = region.reader;
        const int n = static_cast<int> (std::min (stop - begin, r->lengthInSamples - source));
        if (n <= 0) continue; // A partially recovered take can have shorter stems.
        if (! r->read (&scratch_, 0, n, source, true, true)) return false;
        for (int ch = 0; ch < 2; ++ch)
        {
            auto* dst = out.getWritePointer (ch, static_cast<int> (begin - first));
            const auto* src = scratch_.getReadPointer (r->numChannels > 1 ? ch : 0);
            for (int j = 0; j < n; ++j) dst[j] += src[j] * region.gain * c.envelope (begin + j);
        }
    }
    for (int i = 0; i < count; ++i)
    {
        const float scale = edit_.envelope (first + i);
        for (int ch = 0; ch < 2; ++ch) out.getWritePointer (ch)[i] *= scale;
    }
    return true;
}

struct StudioTransport::Stream final : juce::Thread, juce::AudioSource
{
    static constexpr int chunk = 1024, capacity = 65536;
    StudioReader mix;
    Frame first, end, cursor, origin, written = 0, consumed = 0, limit;
    double step;
    bool repeat;
    std::atomic<bool> failed {};
    Buffer ring { 2, capacity }, block { 2, chunk }, decoded;
    juce::AbstractFifo fifo { capacity };
    juce::ResamplingAudioSource resampler { this, false, 2 };

    Stream (Frame a, Frame b, Frame from, bool loop, double ratio)
        : juce::Thread ("VoxRack Studio"), first (a), end (b), cursor (from), origin (from),
          limit (std::max<Frame> (1, std::llround (static_cast<double> (b - from) / ratio))),
          step (ratio), repeat (loop) {}
    ~Stream() override { stopThread (-1); }
    void prepareToPlay (int, double) override {}
    void releaseResources() override {}

    void getNextAudioBlock (const juce::AudioSourceChannelInfo& info) override
    {
        int left = info.numSamples, dest = info.startSample;
        while (left > 0)
        {
            if (cursor == end && repeat)
            {
                cursor = first;
                // Once a full cycle is in this block, repeat it in memory. Even a
                // one-frame selection must not issue one disk read per sample.
                const auto cycle = end - first;
                if (cycle <= dest - info.startSample)
                {
                    const int length = static_cast<int> (cycle);
                    for (int ch = 0; ch < 2; ++ch)
                    {
                        auto* p = info.buffer->getWritePointer (ch, dest);
                        for (int i = 0; i < left; ++i) p[i] = p[i - length];
                    }
                    cursor += left % length;
                    return;
                }
            }
            const int n = static_cast<int> (std::min<Frame> (left, end - cursor));
            if (decoded.getNumSamples() < n) decoded.setSize (2, n);
            if (! n || ! mix.read (decoded, cursor, n))
            {
                if (n) failed = true;
                info.buffer->clear (dest, left);
                return;
            }
            for (int ch = 0; ch < 2; ++ch) info.buffer->copyFrom (ch, dest, decoded, ch, 0, n);
            left -= n;
            dest += n;
            cursor += n;
        }
    }

    bool fill()
    {
        const int n = repeat ? chunk : static_cast<int> (std::min<Frame> (chunk, limit - written));
        if (n <= 0 || fifo.getFreeSpace() < n) return false;
        resampler.getNextAudioBlock ({ &block, 0, n });
        if (failed) return false;
        const auto region = fifo.write (n);
        for (int ch = 0; ch < 2; ++ch)
        {
            ring.copyFrom (ch, region.startIndex1, block, ch, 0, region.blockSize1);
            ring.copyFrom (ch, region.startIndex2, block, ch, region.blockSize1, region.blockSize2);
        }
        written += n;
        return true;
    }
    void run() override
    {
        while (! threadShouldExit() && ! failed && (repeat || written < limit))
            if (! fill()) wait (3);
    }
};

StudioTransport::StudioTransport() = default;
StudioTransport::~StudioTransport() { stop(); }
void StudioTransport::prepare (double rate)
{
    const juce::ScopedLock lock (control_);
    stop();
    rate_ = rate;
}
void StudioTransport::stop()
{
    const juce::ScopedLock lock (control_);
    playing_ = false;
    while (readers_.load()) std::this_thread::yield();
    stream_.reset();
}

bool StudioTransport::play (const StudioTake& take, Frame a, Frame b, Frame from, bool loop)
{
    const juce::ScopedLock lock (control_);
    if (a < 0 || b > take.frames || b <= a || !(take.rate > 0 && rate_ > 0)) return false;
    if (from < a || from >= b) from = a;
    auto next = std::make_unique<Stream> (a, b, from, loop, take.rate / rate_);
    if (! next->mix.open (take)) return false;
    next->resampler.setResamplingRatio (next->step);
    next->resampler.prepareToPlay (Stream::chunk, rate_);
    while (next->fifo.getNumReady() < 16384 && next->fill()) {}
    if (next->failed || ! next->startThread()) return false;
    stop();
    stream_ = std::move (next);
    position_ = from;
    failed_ = false;
    playing_ = true;
    return true;
}

void StudioTransport::monitor (Buffer& out, const float* trim, float ceiling) noexcept
{
    ++readers_;
    if (playing_)
    {
        auto& s = *stream_;
        const int n = out.getNumSamples();
        const auto r = s.fifo.read (n);
        const int ready = r.blockSize1 + r.blockSize2;
        out.clear();
        for (int ch = 0; ch < 2; ++ch)
        {
            auto* dst = out.getWritePointer (ch);
            const auto* src = s.ring.getReadPointer (ch);
            for (int i = 0; i < ready; ++i)
            {
                const int k = i < r.blockSize1 ? r.startIndex1 + i : r.startIndex2 + i - r.blockSize1;
                dst[i] = std::clamp (src[k] * trim[i], -ceiling, ceiling);
            }
        }
        s.consumed += ready;
        const auto pos = s.origin + std::llround (static_cast<double> (s.consumed) * s.step);
        position_ = s.repeat ? s.first + (pos - s.first) % (s.end - s.first) : std::min<Frame> (s.end, pos);
        if (s.failed) { failed_ = true; playing_ = false; }
        else if (! s.repeat && s.consumed >= s.limit) { position_ = s.end; playing_ = false; }
    }
    --readers_;
}
}
