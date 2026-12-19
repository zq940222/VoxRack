#include "audio/MixConsole.h"
#include <cmath>

namespace voxrack {
juce::String MixPlan::title (Source s)
{
    const char* names[] { "空", "主唱", "主伴奏", "音效板", "素材预听", "麦克风", "伴奏", "乐器", "系统音频", "连麦" };
    return juce::String::fromUTF8 (names[s]);
}

MixPlan::MixPlan()
{
    for (int i = 0; i < firstExtra; ++i)
    {
        auto& c = channels[i];
        c.source = static_cast<Source> (i + 1);
        c.name = title (c.source);
        c.icon = i + 1;
        c.colour = i;
    }
    channels[3].routes = cue;
}

int MixPlan::add (Source type)
{
    if (type < mic || type > guest) return -1;
    for (int i = firstExtra; i < count; ++i)
    {
        auto& c = channels[i];
        if (c.source != empty) continue;
        c = {};
        c.source = type;
        c.icon = type;
        c.colour = type % 6;
        c.name = title (type) + " " + juce::String (i - firstExtra + 1);
        c.input = type == system || type == guest ? -1 : i - firstExtra + 1;
        c.stereo = type == system || type == music;
        if (type == system)
        {
           #if JUCE_WINDOWS
            c.routes = program; // Avoid monitoring a loopback of the default render endpoint.
           #else
            c.routes = cue | program;
           #endif
        }
        if (type == guest) c.routes = cue | program | recording;
        return i;
    }
    return -1;
}

bool MixPlan::remove (int i)
{
    if (i < firstExtra || i >= count || channels[i].source == empty) return false;
    channels[i] = {};
    for (auto& g : groups) if (g.key == i) g.key = -1;
    return true;
}

bool MixPlan::sharesGuestInput (int index, bool stereoVoice) const
{
    const auto& c = channels[index];
    if (c.source == guest) return true;
    if (c.source != voice && c.source != instrument && c.source != mic && c.source != system) return false;
    const int start = c.source == voice ? 0 : c.input;
    if (start < 0) return false;
    const int end = start + ((c.source == voice ? stereoVoice : c.stereo) ? 1 : 0);
    for (const auto& other : channels)
        if (other.source == guest && other.input >= 0 && other.input <= end &&
            start <= other.input + (other.stereo ? 1 : 0)) return true;
    return false;
}

void MixPlan::validate()
{
    auto limit = [] (float& f, float low, float high, float fallback = 0)
    {
        f = std::isfinite (f) ? std::clamp (f, low, high) : fallback;
    };
    for (int i = 0; i < count; ++i)
    {
        auto& c = channels[i];
        if (i < firstExtra) c.source = static_cast<Source> (i + 1);
        else if (c.source < mic || c.source > guest) { c = {}; continue; }
        c.name = c.name.trim().substring (0, 36);
        if (c.name.isEmpty()) c.name = title (c.source);
        c.input = std::clamp (c.input, c.source == system || c.source == guest ? -1 : 0, 31);
        c.group = std::clamp (c.group, 0, groupCount);
        c.colour = std::clamp (c.colour, 0, 5);
        c.icon = std::clamp (c.icon, 1, 9);
        c.routes &= 15;
        if (c.source == guest) c.routes &= ~call;
        if (c.source == audition)
        {
            c.solo = false;
            c.routes = cue;
            c.group = 0;
            c.send = -60;
            c.echo = -60;
            for (auto& level : c.phones) level = -60;
        }
        limit (c.echo, -60, 0, -60);
        for (auto& level : c.phones) limit (level, -60, 6, -60);
        limit (c.gain, -60, 12);
        limit (c.pan, -1, 1);
        limit (c.send, -60, 0, -60);
        limit (c.eqHz, 30, 18000, 2000);
        limit (c.eqDb, -18, 18);
        limit (c.threshold, -60, 0, -18);
        limit (c.ratio, 1, 20, 3);
    }
    for (auto& g : groups)
    {
        limit (g.gain, -60, 12);
        limit (g.pan, -1, 1);
        g.routes &= 15;
        limit (g.threshold, -80, 0, -25);
        limit (g.depth, -48, 0, -12);
        limit (g.release, 5, 2000, 200);
        if (g.key < 0 || g.key >= count || channels[g.key].source == empty ||
            channels[g.key].source == audition || channels[g.key].group == (&g - groups) + 1) g.key = -1;
    }
    for (auto& pair : phones) limit (pair.gain, -60, 6, -12);
    limit (echoReturn, -60, 12);
    limit (echoMs, 20, 1000, 280);
    limit (feedback, 0, .85f, .25f);
    for (auto& g : masters) limit (g, -60, 12);
    limit (fx, -60, 12);
}

juce::var MixPlan::write() const
{
    juce::var root (new juce::DynamicObject());
    auto& obj = *root.getDynamicObject();
    obj.setProperty ("version", 1);
    obj.setProperty ("returnEnabled", returnEnabled);
    obj.setProperty ("fx", fx);
    obj.setProperty ("echoReturn", echoReturn);
    obj.setProperty ("echoMs", echoMs);
    obj.setProperty ("feedback", feedback);
    // Physical cue outputs are armed locally and never by opening a file.
    obj.setProperty ("phonesB", phones[0].gain);
    obj.setProperty ("phonesC", phones[1].gain);
    juce::Array<juce::var> rows, buses, levels;
    for (const auto& c : channels)
    {
        auto* row = new juce::DynamicObject();
        row->setProperty ("source", static_cast<int> (c.source));
        row->setProperty ("name", c.name);
        row->setProperty ("input", c.input);
        row->setProperty ("routes", c.routes);
        row->setProperty ("group", c.group);
        row->setProperty ("colour", c.colour);
        row->setProperty ("icon", c.icon);
        row->setProperty ("stereo", c.stereo);
        row->setProperty ("armed", c.armed);
        row->setProperty ("mute", c.mute);
        row->setProperty ("solo", c.solo);
        row->setProperty ("hidden", c.hidden);
        row->setProperty ("folded", c.folded);
        row->setProperty ("gain", c.gain);
        row->setProperty ("pan", c.pan);
        row->setProperty ("send", c.send);
        row->setProperty ("preVerb", c.preVerb);
        row->setProperty ("echo", c.echo);
        row->setProperty ("preEcho", c.preEcho);
        row->setProperty ("phonesB", c.phones[0]);
        row->setProperty ("phonesC", c.phones[1]);
        row->setProperty ("eq", c.eq);
        row->setProperty ("comp", c.comp);
        row->setProperty ("eqHz", c.eqHz);
        row->setProperty ("eqDb", c.eqDb);
        row->setProperty ("threshold", c.threshold);
        row->setProperty ("ratio", c.ratio);
        rows.add (juce::var (row));
    }
    for (const auto& group : groups)
    {
        auto* bus = new juce::DynamicObject();
        bus->setProperty ("gain", group.gain);
        bus->setProperty ("mute", group.mute);
        bus->setProperty ("pan", group.pan);
        bus->setProperty ("key", group.key);
        bus->setProperty ("routes", group.routes);
        bus->setProperty ("threshold", group.threshold);
        bus->setProperty ("depth", group.depth);
        bus->setProperty ("release", group.release);
        buses.add (juce::var (bus));
    }
    for (float gain : masters) levels.add (gain);
    obj.setProperty ("channels", rows);
    obj.setProperty ("groups", buses);
    obj.setProperty ("masters", levels);
    return root;
}

bool MixPlan::read (const juce::var& root)
{
    const auto* rows = root["channels"].getArray();
    const auto* buses = root["groups"].getArray();
    const auto* levels = root["masters"].getArray();
    if (static_cast<int> (root["version"]) != 1 || ! rows || rows->size() != count ||
        ! buses || buses->size() != groupCount || ! levels || levels->size() != 4) return false;
    MixPlan next;
    next.returnEnabled = root["returnEnabled"];
    next.fx = root["fx"];
    next.echoReturn = root.getProperty ("echoReturn", 0);
    next.echoMs = root.getProperty ("echoMs", 280);
    next.feedback = root.getProperty ("feedback", .25);
    next.phones[0].gain = root.getProperty ("phonesB", -12);
    next.phones[1].gain = root.getProperty ("phonesC", -12);
    for (int i = 0; i < count; ++i)
    {
        const auto& row = rows->getReference (i);
        if (! row.isObject() || ! row["source"].isInt() || ! row["routes"].isInt()) return false;
        const int type = row["source"];
        if (i < firstExtra ? type != i + 1 : type != empty && (type < mic || type > guest)) return false;
        auto& c = next.channels[i];
        c.source = static_cast<Source> (type);
        c.name = row["name"].toString();
        c.input = row["input"];
        c.routes = row["routes"];
        c.group = row["group"];
        c.colour = row["colour"];
        c.icon = row["icon"];
        c.stereo = row["stereo"];
        c.armed = i >= firstExtra && static_cast<bool> (row["armed"]);
        c.mute = row["mute"];
        c.solo = row["solo"];
        c.hidden = row["hidden"];
        c.folded = row["folded"];
        c.gain = row["gain"];
        c.pan = row["pan"];
        c.send = row["send"];
        c.preVerb = row["preVerb"];
        c.preEcho = row["preEcho"];
        c.echo = row.getProperty ("echo", -60);
        c.phones[0] = row.getProperty ("phonesB", -60);
        c.phones[1] = row.getProperty ("phonesC", -60);
        c.eq = row["eq"];
        c.comp = row["comp"];
        c.eqHz = row["eqHz"];
        c.eqDb = row["eqDb"];
        c.threshold = row["threshold"];
        c.ratio = row["ratio"];
    }
    for (int i = 0; i < groupCount; ++i)
    {
        const auto& bus = buses->getReference (i);
        if (! bus.isObject()) return false;
        next.groups[i].gain = bus["gain"];
        next.groups[i].mute = bus["mute"];
        next.groups[i].pan = bus["pan"];
        next.groups[i].key = bus.getProperty ("key", -1);
        next.groups[i].routes = bus.getProperty ("routes", 15);
        next.groups[i].threshold = bus.getProperty ("threshold", -25);
        next.groups[i].depth = bus.getProperty ("depth", -12);
        next.groups[i].release = bus.getProperty ("release", 200);
        next.masters[i] = levels->getReference (i);
    }
    next.validate();
    *this = std::move (next);
    return true;
}
}
