#include "state/LiveControl.h"
#include "state/SceneManager.h"
#include "audio/VoxRackEngine.h"
#include <algorithm>

namespace voxrack {
namespace {
using A = LiveAction;
using Str = juce::String;
using Midi = juce::MidiMessage;
constexpr struct { const char* key; const char* title; } controls[] {
    { "vocal","人声音量" }, { "backing","伴奏音量" }, { "reverb","混响发送" }, { "delay","延迟发送" },
    { "fx","效果返回" }, { "pads","音效音量" }, { "tune","修音强度" }, { "monitor","监听总音量" }, { "stream","直播总音量" },
    { "mute","人声静音" }, { "muteMusic","伴奏静音" }, { "toggleVerb","混响开关" }, { "toggleDelay","延迟开关" },
    { "toggleTune","修音开关" }, { "play","播放 / 暂停" }, { "stop","停止伴奏" }, { "prevSong","上一首" }, { "nextSong","下一首" },
    { "prevScene","上一场景" }, { "nextScene","下一场景" }, { "scene1","场景 1" }, { "scene2","场景 2" },
    { "scene3","场景 3" }, { "scene4","场景 4" }, { "record","开始 / 停止录音" }, { "pad1","音效 1" },
    { "pad2","音效 2" }, { "pad3","音效 3" }, { "pad4","音效 4" }, { "pad5","音效 5" },
    { "pad6","音效 6" }, { "pad7","音效 7" }, { "pad8","音效 8" }, { "stopPads","停止音效" },
    { "panic","紧急静音" }, { "scene","切换场景" }, { "song","选择歌曲" }
};
static_assert (std::size (controls) == static_cast<size_t> (A::count));
constexpr float MixerParams::* members[] {
    &MixerParams::micFaderDb, &MixerParams::bgmFaderDb, &MixerParams::reverbSendDb,
    &MixerParams::delaySendDb, &MixerParams::fxFaderDb, &MixerParams::padFaderDb,
    nullptr, &MixerParams::monitorVolumeDb, &MixerParams::streamVolumeDb
};
bool sameInput (const MidiMap::Row& a, const MidiMap::Row& b)
{
    return a.type == b.type && a.channel == b.channel && a.number == b.number;
}
}
const char* Control::key (A a) { return controls[static_cast<size_t> (a)].key; }
Str Control::title (A a) { return Str::fromUTF8 (controls[static_cast<size_t> (a)].title); }
std::optional<A> Control::parse (const Str& name)
{
    for (size_t i = 0; i < std::size (controls); ++i) if (name == controls[i].key) return static_cast<A> (i);
    return {};
}
float Control::max (A a)
{
    if (a == A::tune) return 100;
    if (a == A::stream || a == A::monitor) return 6.f;
    return a == A::reverb || a == A::delay ? 0.f : 12.f;
}
float Control::read (VoxRackEngine& e, A a)
{
    if (a == A::tune) return e.getVocalChainParams().tune.amount;
    return continuous (a) ? e.getMixerParams().*members[static_cast<size_t> (a)] : 0;
}
bool Control::set (VoxRackEngine& e, A a, float v)
{
    if (! continuous (a) || ! std::isfinite (v) || v < min (a) || v > max (a)) return false;
    if (e.showLocked() && (a == A::stream || a == A::monitor)) return false;
    if (a == A::tune)
    {
        auto p = e.getVocalChainParams();
        p.tune.amount = v;
        e.setVocalChainParams (p);
    }
    else
    {
        auto m = e.getMixerParams();
        m.*members[static_cast<size_t> (a)] = v;
        e.setMixerParams (m);
    }
    return true;
}

Str MidiMap::Row::description() const
{
    const char* types[] { "CC", "Note", "PC" };
    return "CH " + Str (channel) + "    " + types[type] + " " + Str (number);
}
std::optional<MidiMap::Row> MidiMap::identify (const Midi& m)
{
    if (m.isController()) return Row { 0, m.getChannel(), m.getControllerNumber(), A::mute };
    if (m.isNoteOn()) return Row { 1, m.getChannel(), m.getNoteNumber(), A::mute };
    if (m.isProgramChange()) return Row { 2, m.getChannel(), m.getProgramChangeNumber(), A::mute };
    return {};
}
MidiMap::Row* MidiMap::match (const Midi& m)
{
    if (auto signal = identify (m))
        for (auto& row : rows) if (sameInput (row, *signal)) return &row;
    return nullptr;
}
bool MidiMap::learn (const Midi& m, A action)
{
    auto signal = identify (m);
    if (! signal || action >= A::scene || (Control::continuous (action) && signal->type != 0)) return false;
    signal->action = action;
    if (auto* row = match (m)) *row = *signal;
    else rows.push_back (*signal);
    return true;
}
std::optional<LiveCommand> MidiMap::read (const Midi& m, float current)
{
    auto* r = match (m);
    if (! r) return {};
    if (r->type != 0) return LiveCommand { r->action, 0, {} };
    const auto x = r->invert ? 127 - m.getControllerValue() : m.getControllerValue();
    const int prev = std::exchange (r->previous, x);
    if (! Control::continuous (r->action))
    {
        if (x < 64 || prev >= 64) return {};
        return LiveCommand { r->action, 0, {} };
    }
    const float lo = Control::min (r->action), hi = Control::max (r->action);
    const auto target = juce::roundToInt (127 * (std::clamp (current, lo, hi)-lo)/(hi-lo));
    if (r->caught && std::abs (target-prev) > 2) r->caught = false;
    if (std::abs (x-target) <= 1 || (prev >= 0 && (x-target)*(prev-target) <= 0)) r->caught = true;
    if (r->pickup && ! r->caught) return {};
    return LiveCommand { r->action, std::lerp (lo, hi, static_cast<float> (x)/127.f), {} };
}
bool MidiMap::save (const juce::File& f) const
{
    juce::Array<juce::var> list;
    for (auto& r : rows)
        list.add (juce::var (juce::Array<juce::var> { r.type, r.channel, r.number, Control::key (r.action), r.pickup, r.invert }));
    juce::var obj (new juce::DynamicObject());
    obj.getDynamicObject()->setProperty ("input", device);
    obj.getDynamicObject()->setProperty ("rows", list);
    juce::TemporaryFile temp (f);
    return temp.getFile().replaceWithText (juce::JSON::toString (obj)) && temp.overwriteTargetFileWithTemporary();
}
bool MidiMap::load (const juce::File& f)
{
    const auto obj = juce::JSON::parse (f);
    const auto* list = obj["rows"].getArray();
    if (! list || list->size() > 6144) return false;
    MidiMap next;
    next.device = obj["input"].toString();
    for (const auto& item : *list)
    {
        if (! item.isArray() || item.size() != 6) return false;
        auto a = Control::parse (item[3].toString());
        if (! a || *a >= A::scene) return false;
        Row r { int (item[0]), int (item[1]), int (item[2]), *a, bool (item[4]), bool (item[5]) };
        if (r.channel < 1 || r.channel > 16 || r.type < 0 || r.type > 2 || r.number < 0 || r.number > 127 ||
            (r.type && Control::continuous (*a))) return false;
        next.rows.push_back (r);
    }
    *this = std::move (next);
    return true;
}

bool Automation::put (Point p)
{
    if (! Control::automated (p.action) || ! std::isfinite (p.time) || p.time < 0 || p.time > 86400 ||
        ! std::isfinite (p.value) || p.value < Control::min (p.action) || p.value > Control::max (p.action) ||
        (p.action == A::scene && p.scene.isEmpty())) return false;
    // The time editor has 10 ms resolution. Use the same grid after JSON round trips.
    p.time = std::round (p.time * 100.) / 100.;
    auto i = std::lower_bound (points.begin(), points.end(), p.time, [] (auto& a, double t) { return a.time < t; });
    for (auto j = i; j != points.end() && juce::approximatelyEqual (j->time, p.time); ++j)
        if (j->action == p.action) { *j = p; return true; }
    if (points.size() >= 4096) return false;
    points.insert (i, std::move (p));
    return true;
}
const Automation::Point* Automation::at (A action, double t) const
{
    auto i = std::upper_bound (points.begin(), points.end(), t, [] (double x, auto& p) { return x < p.time; });
    while (i != points.begin()) { --i; if (i->action == action) return &*i; }
    return nullptr;
}
float Automation::value (A a, double t) const
{
    const auto* p = at (a, t);
    if (! p) return 0;
    if (p->linear)
        for (auto* i = p+1; i < points.data()+points.size(); ++i)
            if (i->action == a) return std::lerp (p->value, i->value, static_cast<float> ((t-p->time)/(i->time-p->time)));
    return p->value;
}
juce::var Automation::write() const
{
    juce::var obj (new juce::DynamicObject());
    juce::Array<juce::var> rows;
    for (auto& p : points)
        rows.add (juce::var (juce::Array<juce::var> { p.time, Control::key (p.action), p.value, p.linear, p.scene }));
    obj.getDynamicObject()->setProperty ("enabled", enabled);
    obj.getDynamicObject()->setProperty ("points", rows);
    return obj;
}
bool Automation::load (const juce::var& v)
{
    if (v.isVoid()) { *this = {}; return true; }
    const auto* list = v["points"].getArray();
    if (! list || list->size() > 4096) return false;
    Automation next;
    next.enabled = v["enabled"];
    for (const auto& row : *list)
    {
        if (! row.isArray() || row.size() != 5) return false;
        const auto action = Control::parse (row[1].toString());
        if (! action || ! next.put ({ double (row[0]), *action, float (row[2]), bool (row[3]), row[4].toString() })) return false;
    }
    *this = std::move (next);
    return true;
}

bool AutomationPlayer::run (VoxRackEngine& engine, const Automation& data, double t)
{
    if (! data.enabled || t < 0) return stop (engine);
    bool changed = false;
    const auto* cue = data.at (A::scene, t);
    if (! cue) { lastScene_.clear(); sceneTime_ = -1; }
    else if (cue->scene != lastScene_ || ! juce::approximatelyEqual (cue->time, sceneTime_) || t < previous_ - 0.05)
    {
        lastScene_ = cue->scene;
        sceneTime_ = cue->time;
        if (scene) scene (lastScene_);
        changed = true;
    }
    previous_ = t;
    for (size_t i = 0; i < tracks_.size(); ++i)
    {
        auto& track = tracks_[i];
        const auto action = static_cast<A> (i);
        const auto current = Control::read (engine, action);
        if (data.at (action, t))
        {
            if (! track.active) { track.active = true; track.before = current; }
            track.last = data.value (action, t);
            if (! juce::approximatelyEqual (current, track.last)) changed |= Control::set (engine, action, track.last);
        }
        else if (track.active)
        {
            if (track.owns (current)) changed |= Control::set (engine, action, track.before);
            track = {};
        }
    }
    return changed;
}
bool AutomationPlayer::stop (VoxRackEngine& engine)
{
    lastScene_.clear();
    previous_ = sceneTime_ = -1;
    bool changed = false;
    for (size_t i = 0; i < tracks_.size(); ++i)
    {
        auto& track = tracks_[i];
        const auto a = static_cast<A> (i);
        if (track.active && track.owns (Control::read (engine, a)))
            changed |= Control::set (engine, a, track.before);
        track = {};
    }
    return changed;
}

void AutomationPlayer::excludeFrom (ScenePreset& preset) const
{
    for (size_t i = 0; i < tracks_.size(); ++i)
    {
        const auto& track = tracks_[i];
        auto& value = static_cast<A> (i) == A::tune ? preset.vocal.tune.amount : preset.mixer.*members[i];
        if (track.owns (value)) value = track.before;
    }
}
}
