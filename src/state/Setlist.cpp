#include "state/Setlist.h"

namespace voxrack {

Lyrics Lyrics::parse (const juce::String& data)
{
    Lyrics result;
    double offset = 0;
    for (auto line : juce::StringArray::fromLines (data))
    {
        line = line.trimStart();
        std::vector<double> times;
        while (line.startsWithChar ('[') && line.containsChar (']'))
        {
            const auto tag = line.fromFirstOccurrenceOf ("[", false, false).upToFirstOccurrenceOf ("]", false, false);
            line = line.fromFirstOccurrenceOf ("]", false, false).trimStart();
            if (tag.startsWithIgnoreCase ("offset:"))
            {
                offset = tag.substring (7).getIntValue() / 1000.0;
                continue;
            }
            const auto mins = tag.upToFirstOccurrenceOf (":", false, false);
            const auto secs = tag.fromFirstOccurrenceOf (":", false, false);
            if (mins.isEmpty() || ! mins.containsOnly ("0123456789") || mins.length() > 5
                || secs.isEmpty() || ! secs.containsOnly ("0123456789.")
                || ! juce::CharacterFunctions::isDigit (secs[0]) || secs.lastIndexOfChar ('.') != secs.indexOfChar ('.')
                || secs.getDoubleValue() >= 60) continue;
            times.push_back (60.0 * mins.getIntValue() + secs.getDoubleValue());
        }
        for (auto time : times) result.lines.push_back ({ time, line.trimEnd() });
    }
    for (auto& line : result.lines) line.time -= offset;
    std::stable_sort (result.lines.begin(), result.lines.end());
    return result;
}

int Lyrics::at (double seconds, double advance) const
{
    auto it = std::upper_bound (lines.begin(), lines.end(), TimedText { seconds + advance, {} });
    return static_cast<int> (it - lines.begin()) - 1;
}

std::vector<float> Song::waveform (const juce::File& file, const std::function<bool()>& cancelled, double duration)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (file));
    if (! r || r->lengthInSamples <= 0) return {};
    const auto length = std::max<juce::int64> (r->lengthInSamples, std::llround (duration * r->sampleRate));
    constexpr int bins = 2048, chunk = 16384;
    juce::AudioBuffer<float> audio (2, chunk);
    std::vector<float> result (bins);
    for (juce::int64 pos = 0; pos < r->lengthInSamples;)
    {
        const int n = static_cast<int> (std::min<juce::int64> (chunk, r->lengthInSamples - pos));
        if ((cancelled && cancelled()) || ! r->read (&audio, 0, n, pos, true, true)) return {};
        for (int i = 0; i < n;)
        {
            const auto bin = (pos + i) * bins / length;
            const auto until = ((bin + 1) * length + bins - 1) / bins;
            const int count = static_cast<int> (std::min<juce::int64> (n - i, until - pos - i));
            auto& peak = result[static_cast<size_t> (bin)];
            peak = std::max (peak, audio.getMagnitude (i, count));
            i += count;
        }
        pos += n;
    }
    return result;
}

void Setlist::move (int from, int to)
{
    if (from < 0 || to < 0 || from >= size() || to >= size() || from == to) return;
    const auto start = songs.begin();
    if (from < to) std::rotate (start + from, start + from + 1, start + to + 1);
    else std::rotate (start + to, start + from, start + from + 1);
    if (current == from) current = to;
    else if (from < current && current <= to) --current;
    else if (to <= current && current < from) ++current;
}

juce::var Setlist::encode() const
{
    juce::Array<juce::var> items;
    for (const auto& s : songs)
    {
        juce::var obj (new juce::DynamicObject());
        obj.getDynamicObject()->setProperty ("path", s.path);
        auto& d = *obj.getDynamicObject();
        d.setProperty ("lyrics", s.lyricPath);
        d.setProperty ("crossfade", s.crossfade);
        juce::Array<juce::var> layers;
        for (const auto& part : s.parts)
        {
            juce::var item (new juce::DynamicObject());
            auto& row = *item.getDynamicObject();
            row.setProperty ("path", part.path);
            row.setProperty ("db", part.db);
            row.setProperty ("pan", part.pan);
            row.setProperty ("mute", part.mute);
            row.setProperty ("solo", part.solo);
            layers.add (item);
        }
        d.setProperty ("parts", layers);
        d.setProperty ("scene", s.scene);
        d.setProperty ("semitones", s.options.semitones);
        d.setProperty ("speed", s.options.speed);
        d.setProperty ("a", s.options.a);
        d.setProperty ("b", s.options.b);
        d.setProperty ("ab", s.options.ab);
        d.setProperty ("gainDb", s.gainDb);
        d.setProperty ("reverbDb", s.reverbDb);
        d.setProperty ("overrideReverb", s.overrideReverb);
        d.setProperty ("lyricOffset", s.lyricOffset);
        d.setProperty ("after", static_cast<int> (s.after));
        juce::Array<juce::var> marks;
        for (const auto& m : s.markers)
            marks.add (juce::var (juce::Array<juce::var> { m.time, m.text }));
        d.setProperty ("markers", marks);
        d.setProperty ("automation", s.automation.write());
        items.add (obj);
    }
    juce::var root (new juce::DynamicObject());
    root.getDynamicObject()->setProperty ("version", 1);
    root.getDynamicObject()->setProperty ("songs", items);
    root.getDynamicObject()->setProperty ("macros", macros.write());
    root.getDynamicObject()->setProperty ("current", current);
    return root;
}

bool Setlist::save (const juce::File& file) const
{
    const auto root = encode();
    juce::TemporaryFile tmp (file);
    return tmp.getFile().replaceWithText (juce::JSON::toString (root)) && tmp.overwriteTargetFileWithTemporary();
}

bool Setlist::load (const juce::File& file)
{
    if (file.getSize() > 16 * 1024 * 1024) return false;
    return decode (juce::JSON::parse (file));
}

bool Setlist::decode (const juce::var& root)
{
    const auto* items = root["songs"].getArray();
    if (! items || static_cast<int> (root["version"]) != 1) return false;
    Setlist next;
    for (const auto& obj : *items)
    {
        Song s;
        s.path = obj["path"].toString();
        s.lyricPath = obj["lyrics"].toString();
        if (! juce::File::isAbsolutePath (s.path)
            || (s.lyricPath.isNotEmpty() && ! juce::File::isAbsolutePath (s.lyricPath))) return false;
        s.crossfade = obj.getProperty ("crossfade", 0);
        if (!(s.crossfade >= 0 && s.crossfade <= 10)) return false;
        if (obj.hasProperty ("parts"))
        {
            const auto* parts = obj["parts"].getArray();
            if (! parts || parts->size() > BackingTrackPlayer::maxParts) return false;
            for (const auto& item : *parts)
            {
                BackingPart part { item["path"].toString(), item["db"], item["pan"], item["mute"], item["solo"] };
                if (! juce::File::isAbsolutePath (part.path) || !(part.db >= -60 && part.db <= 12)
                    || !(part.pan >= -1 && part.pan <= 1)) return false;
                s.parts.push_back (part);
            }
            if (! s.parts.empty() && s.parts.front().path != s.path) return false;
        }
        if (! s.automation.load (obj["automation"])) return false;
        s.scene = obj["scene"].toString();
        s.options.semitones = std::clamp (static_cast<int> (obj["semitones"]), -12, 12);
        s.options.speed = std::clamp (static_cast<double> (obj.getProperty ("speed", 1)), 0.5, 1.5);
        s.options.a = std::max (0.0, static_cast<double> (obj["a"]));
        s.options.b = std::max (0.0, static_cast<double> (obj["b"]));
        s.options.ab = static_cast<bool> (obj["ab"]) && s.options.validLoop();
        s.gainDb = std::clamp (static_cast<double> (obj["gainDb"]), -60.0, 12.0);
        s.reverbDb = std::clamp (static_cast<double> (obj["reverbDb"]), -60.0, 0.0);
        s.overrideReverb = obj["overrideReverb"];
        s.lyricOffset = std::clamp (static_cast<double> (obj["lyricOffset"]), -10.0, 10.0);
        s.after = static_cast<Song::End> (std::clamp (static_cast<int> (obj["after"]), 0, 2));
        if (const auto* marks = obj["markers"].getArray())
            for (const auto& m : *marks)
                if (m.size() == 2 && m.isArray() && static_cast<double> (m[0]) >= 0)
                    s.markers.push_back ({ static_cast<double> (m[0]), m[1].toString() });
        std::stable_sort (s.markers.begin(), s.markers.end());
        next.songs.push_back (std::move (s));
    }
    if (root.hasProperty ("macros") && ! next.macros.load (root["macros"])) return false;
    next.current = std::clamp (static_cast<int> (root["current"]), -1, next.size() - 1);
    *this = std::move (next);
    return true;
}
}
