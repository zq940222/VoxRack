#include "audio/ConsoleLinks.h"
#include "dsp/VocalChannelDsp.h"
#include "dsp/MasterLimiter.h"
#include "hosting/PluginManager.h"
#include "hosting/RackSchedule.h"
#include <thread>

namespace voxrack {
namespace {
using Buffer = MixConsole::Buffer;
using P = MixPlan;
constexpr int maxDelay = 16384;
float linear (float db) { return juce::Decibels::decibelsToGain (db, -60.0f); }
Buffer view (Buffer& b, int n) { return Buffer (b.getArrayOfWritePointers(), 2, n); }
struct Meter
{
    std::atomic<float> now { -100 }, hold { -100 };
    void push (float peak)
    {
        const float db = juce::Decibels::gainToDecibels (peak);
        now.store (db, std::memory_order_relaxed);
        if (db > hold.load (std::memory_order_relaxed)) hold.store (db, std::memory_order_relaxed);
    }
};
struct Track
{
    VocalChannelDsp dsp;
    PluginRack rack;
    BackingTrackPlayer player;
    Buffer history;
    int write = 0;
    juce::SmoothedValue<float> gain, balance, send;
    void prepare (double rate, int block, const P::Channel& c)
    {
        dsp.prepare (rate, block, 2);
        rack.prepare (rate, block);
        player.prepare (rate, block);
        history.setSize (2, maxDelay + 1);
        history.clear();
        write = 0;
        for (auto* s : { &gain, &balance, &send }) s->reset (rate, 0.015);
        gain.setCurrentAndTargetValue (c.mute ? 0 : linear (c.gain));
        balance.setCurrentAndTargetValue (c.pan);
        send.setCurrentAndTargetValue (linear (c.send));
    }
    void configure (const P::Channel& c)
    {
        VocalChainParams v;
        v.eq.enabled = c.eq;
        v.eq.hpfHz = 10;
        v.eq.mid1 = { c.eqHz, c.eqDb, 1.0f };
        v.comp.enabled = c.comp;
        v.comp.thresholdDb = c.threshold;
        v.comp.ratio = c.ratio;
        dsp.setParams (v);
    }
    void align (Buffer& b, int delay)
    {
        const int length = history.getNumSamples();
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const int read = write >= delay ? write - delay : write + length - delay;
            for (int ch = 0; ch < 2; ++ch)
            {
                history.setSample (ch, write, b.getSample (ch, i));
                if (delay) b.setSample (ch, i, history.getSample (ch, read));
            }
            if (++write == length) write = 0;
        }
    }
};
struct Graph
{
    P plan;
    uint64_t rackSet = 0;
    std::shared_ptr<Track> tracks[P::count];
};
struct Bus
{
    Buffer mix, send, groups[P::groupCount];
    juce::Reverb verb;
    unsigned senders = 0, previous = 0;
    juce::SmoothedValue<float> gain;
    void prepare (double rate, int n)
    {
        mix.setSize (2, n);
        send.setSize (2, n);
        for (auto& g : groups) g.setSize (2, n);
        verb.setSampleRate (rate);
        juce::Reverb::Parameters parameters;
        parameters.dryLevel = 0;
        parameters.wetLevel = 0.33f;
        verb.setParameters (parameters);
        verb.reset();
        gain.reset (rate, 0.015);
        gain.setCurrentAndTargetValue (1);
    }
    void clear (int n)
    {
        senders = 0;
        mix.clear (0, n);
        send.clear (0, n);
        for (auto& g : groups) g.clear (0, n);
    }
};
}

struct MixConsole::State
{
    Links links;
    mutable juce::CriticalSection control;
    double rate = 48000;
    RackSchedule schedule;
    int64_t periodTicks = 0;
    int block = 512;
    bool stablePlugins = false;
    std::atomic<uint64_t> bufferingEpoch {};
    uint64_t appliedEpoch = 0; // audio thread only
    std::unique_ptr<Graph> owner;
    std::atomic<Graph*> current {};
    std::atomic<int> readers {};
    Bus buses[4];
    Buffer scratch, desktop, guest;
    Meter meters[P::count + P::groupCount + 4];
    MasterLimiter recorderLimiter;
    void publish (std::unique_ptr<Graph> next)
    {
        // A gain or routing edit republishes the same tracks. Keep their
        // scheduling history, but invalidate it when the rack set changes.
        if (owner)
        {
            next->rackSet = owner->rackSet;
            if (! std::equal (std::begin (owner->tracks), std::end (owner->tracks), std::begin (next->tracks)))
                ++next->rackSet;
        }
        current.store (next.get());
        while (readers.load() != 0) std::this_thread::yield();
        owner = std::move (next);
    }
    std::shared_ptr<Track> create (const P::Channel& c)
    {
        auto t = std::make_shared<Track>();
        t->configure (c);
        t->rack.setStableBuffering (stablePlugins);
        t->prepare (rate, block, c);
        return t;
    }
};

MixConsole::MixConsole() : state_ (std::make_unique<State>()) { setPlan ({}); }
MixConsole::~MixConsole() = default;
MixConsole::Links& MixConsole::links() { return state_->links; }

MixPlan MixConsole::plan() const
{
    const juce::ScopedLock lock (state_->control);
    return state_->owner->plan;
}

void MixConsole::setPlan (MixPlan p)
{
    auto& s = *state_;
    const juce::ScopedLock lock (s.control);
    p.validate();
    auto next = std::make_unique<Graph>();
    next->plan = p;
    for (int i = 0; i < P::count; ++i)
    {
        const auto& c = p.channels[i];
        if (c.source == P::empty) continue;
        auto& t = next->tracks[i];
        if (s.owner && s.owner->plan.channels[i].source == c.source)
        {
            t = s.owner->tracks[i];
            t->configure (c);
        }
        else
        {
            t = s.create (c);
            s.meters[i].hold = -100;
        }
    }
    s.publish (std::move (next));
}

void MixConsole::setStablePluginBuffering (bool enabled)
{
    auto& s = *state_;
    const juce::ScopedLock lock (s.control);
    if (s.stablePlugins == enabled) return;
    // Odd during a multi-rack switch. A round trip between callbacks still
    // invalidates the old schedule even when the final mode is unchanged.
    ++s.bufferingEpoch;
    s.stablePlugins = enabled;
    for (auto& t : s.owner->tracks)
        if (t) t->rack.setStableBuffering (enabled);
    ++s.bufferingEpoch;
}

void MixConsole::setSystemSleeping (bool sleeping)
{
    const juce::ScopedLock lock (state_->control);
    for (auto& t : state_->owner->tracks)
        if (t) t->rack.setSystemSleeping (sleeping);
}

void MixConsole::prepare (double rate, int block)
{
    auto& s = *state_;
    const juce::ScopedLock lock (s.control);
    s.rate = rate;
    s.block = block;
   #if JUCE_MAC
    s.schedule = {};
    s.periodTicks = rate >= 32000 && block == 128
        ? static_cast<int64_t> (static_cast<double> (juce::Time::getHighResolutionTicksPerSecond()) * block / rate) : 0;
   #endif
    for (int i = 0; i < P::count; ++i)
        if (auto& t = s.owner->tracks[i]) t->prepare (rate, block, s.owner->plan.channels[i]);
    for (auto* b : { &s.scratch, &s.desktop, &s.guest }) b->setSize (2, block);
    for (auto& bus : s.buses) bus.prepare (rate, block);
    s.recorderLimiter.prepare (rate, block, 2);
    s.links.prepare (rate, block);
}

void MixConsole::setLimiter (bool enabled, float ceiling) { state_->recorderLimiter.setParams (enabled, ceiling, 50); }
Buffer& MixConsole::record() { return state_->buses[2].mix; }
Buffer& MixConsole::returnBus() { return state_->buses[3].mix; }
PluginRack& MixConsole::rack (int i) { return state_->owner->tracks[i]->rack; }
BackingTrackPlayer& MixConsole::player (int i) { return state_->owner->tracks[i]->player; }
float MixConsole::peak (int i, bool hold) const
{
    if (i < 0 || i >= static_cast<int> (std::size (state_->meters))) return -100;
    auto& m = state_->meters[i];
    return hold ? m.hold.load() : m.now.load();
}
void MixConsole::clearPeaks() { for (auto& m : state_->meters) m.hold = -100; }

int MixConsole::process (const float* const* inputs, int numInputs, Buffer& cueVoice, Buffer& wetVoice,
                         Buffer& cueBacking, Buffer& programBacking, Buffer& cuePads, Buffer& programPads,
                         Buffer& stream, int latency, bool voiceSolo, bool stereoVoice) noexcept
{
    auto& s = *state_;
    ++s.readers;
    const auto& graph = *s.current.load();
    const auto& p = graph.plan;
    const int n = stream.getNumSamples();
    for (auto& bus : s.buses) bus.clear (n);
    auto desktop = view (s.desktop, n);
    auto guest = view (s.guest, n);
    s.links.read (Links::desktop, desktop);
    s.links.read (Links::guest, guest);

    bool solo = false;
    int delays[P::count] { latency };
    for (int i = 0; i < P::count; ++i)
    {
        if (! graph.tracks[i]) continue;
        const auto& c = p.channels[i];
        solo |= c.solo && c.source != P::audition;
        if (i != 0 && i != 3)
        {
            delays[i] = std::clamp (graph.tracks[i]->rack.getTotalLatencySamples(), 0, maxDelay);
            if (c.routes & (P::program | P::recording | P::call)) latency = std::max (latency, delays[i]);
        }
    }
    const auto epoch = s.bufferingEpoch.load();
    if (epoch != s.appliedEpoch)
    {
        s.schedule = {};
        s.appliedEpoch = epoch;
    }
    auto* schedule = n == s.block && s.periodTicks > 0 && (epoch & 1u) == 0 ? &s.schedule : nullptr;
    if (schedule)
        schedule->begin (juce::Time::getHighResolutionTicks(), s.periodTicks, juce::Time::getHighResolutionTicksPerSecond(), graph.rackSet);
    else if (s.periodTicks > 0)
        s.schedule = {}; // Partial blocks break the run of full callbacks.
    for (int i = 0; i < P::count; ++i)
    {
        if (! graph.tracks[i]) continue;
        const auto& c = p.channels[i];
        auto& t = *graph.tracks[i];
        auto work = view (s.scratch, n);
        Buffer* mon = &work;
        Buffer* main = &work;
        if (i == 0) { mon = &cueVoice; main = &wetVoice; }
        else if (i == 1) { mon = &cueBacking; main = &programBacking; }
        else if (i == 2) { mon = &cuePads; main = &programPads; }
        else
        {
            work.clear();
            if (c.source == P::music || c.source == P::audition) t.player.renderNextBlock (work);
            else if (c.input < 0)
            {
                auto& port = c.source == P::guest ? guest : desktop;
                for (int ch = 0; ch < 2; ++ch) work.copyFrom (ch, 0, port, ch, 0, n);
            }
            else
            {
                for (int ch = 0; ch < 2; ++ch)
                {
                    const int k = c.input + (c.stereo ? ch : 0);
                    if (inputs && k < numInputs && inputs[k]) work.copyFrom (ch, 0, inputs[k], n);
                }
            }
        }
        // Legacy cue taps have their own gains and pad assignments. Their inserts
        // belong to the program path, avoiding duplicate stateful plug-in calls.
        if (i != 0)
        {
            t.dsp.process (*main);
            t.rack.process (*main, nullptr, maxDelay, schedule);
        }
        const bool audible = ! c.mute && (c.source == P::audition || ((! solo || c.solo) && (! voiceSolo || ! i)));
        t.gain.setTargetValue (audible ? linear (c.gain) : 0);
        t.balance.setTargetValue (c.pan);
        t.send.setTargetValue (linear (c.send));
        // The cue precedes program delay compensation. Process each insert only once.
        const auto initialGain = t.gain, initialPan = t.balance, initialSend = t.send;
        for (int d = 0; d < 4; ++d)
        {
            if (d == 1 && i != 3) t.align (*main, std::max (0, latency - delays[i]));
            if (! (c.routes & (1 << d)) || (d == 3 && (! p.returnEnabled || p.sharesGuestInput (i, stereoVoice)))) continue;
            auto& bus = s.buses[d];
            auto& dest = c.group ? bus.groups[c.group - 1] : bus.mix;
            const auto& src = d == 0 ? *mon : *main;
            auto gain = initialGain, pan = initialPan, send = initialSend;
            const float groupGain = c.group ? (p.groups[c.group - 1].mute ? 0 : linear (p.groups[c.group - 1].gain)) : 1;
            const bool feeding = audible && groupGain > 0 && c.send > -60;
            if (feeding) bus.senders |= 1u << i;
            for (int k = 0; k < n; ++k)
            {
                const float amp = gain.getNextValue(), side = pan.getNextValue(), wet = send.getNextValue() * groupGain;
                for (int ch = 0; ch < 2; ++ch)
                {
                    const float x = src.getSample (ch, k) * amp * (1 - std::max (0.0f, ch ? -side : side));
                    dest.addSample (ch, k, x);
                    if (feeding && wet > 0) bus.send.addSample (ch, k, x * wet);
                }
            }
        }
        t.gain.skip (n);
        t.balance.skip (n);
        t.send.skip (n);
        s.meters[i].push (std::max (main->getMagnitude (0, n), mon->getMagnitude (0, n)) * t.gain.getCurrentValue());
    }
    for (int d = 0; d < 4; ++d)
    {
        auto& bus = s.buses[d];
        for (int j = 0; j < P::groupCount; ++j)
        {
            const auto& group = p.groups[j];
            const float g = group.mute ? 0 : linear (group.gain);
            if (d == 1) s.meters[P::count + j].push (bus.groups[j].getMagnitude (0, n) * g);
            for (int ch = 0; ch < 2; ++ch) bus.mix.addFrom (ch, 0, bus.groups[j], ch, 0, n, g);
        }
        // Independent tails keep headphones, recording and mix-minus isolated.
        if ((bus.previous & ~bus.senders) != 0) bus.verb.reset();
        bus.previous = bus.senders;
        if (bus.senders) bus.verb.processStereo (bus.send.getWritePointer (0), bus.send.getWritePointer (1), n);
        for (int ch = 0; ch < 2; ++ch) bus.mix.addFrom (ch, 0, bus.send, ch, 0, n, linear (p.fx));
        bus.gain.setTargetValue (linear (p.masters[d]));
        bus.gain.applyGain (bus.mix, n);
        if (d == 3)
        {
            if (! p.returnEnabled) bus.mix.clear();
            for (int ch = 0; ch < 2; ++ch)
                juce::FloatVectorOperations::clip (bus.mix.getWritePointer (ch), bus.mix.getReadPointer (ch), -0.95f, 0.95f, n);
        }
        s.meters[P::count + P::groupCount + d].push (bus.mix.getMagnitude (0, n));
    }
    for (int ch = 0; ch < 2; ++ch)
    {
        cueVoice.copyFrom (ch, 0, s.buses[0].mix, ch, 0, n);
        stream.copyFrom (ch, 0, s.buses[1].mix, ch, 0, n);
    }
    auto ret = view (returnBus(), n);
    s.links.send (ret);
    --s.readers;
    return latency;
}

void MixConsole::masterRecording (Buffer& b) { state_->recorderLimiter.process (b); }

juce::var MixConsole::snapshot() const
{
    const juce::ScopedLock lock (state_->control);
    auto root = state_->owner->plan.write();
    auto* rows = root["channels"].getArray();
    for (int i = 1; i < P::count; ++i)
    {
        const auto& t = state_->owner->tracks[i];
        if (! t) continue;
        auto* row = rows->getReference (i).getDynamicObject();
        row->setProperty ("file", t->player.getTrackPath());
        juce::Array<juce::var> inserts;
        for (const auto& plugin : t->rack.captureSnapshots())
        {
            auto* item = new juce::DynamicObject();
            item->setProperty ("id", plugin.identifierString);
            item->setProperty ("name", plugin.name);
            item->setProperty ("bypass", plugin.bypassed);
            item->setProperty ("state", plugin.stateBase64);
            inserts.add (juce::var (item));
        }
        row->setProperty ("inserts", inserts);
    }
    return root;
}

bool MixConsole::restore (const juce::var& root, PluginManager* manager, juce::String& error)
{
    auto& s = *state_;
    const juce::ScopedLock lock (s.control);
    auto next = std::make_unique<Graph>();
    error = juce::String::fromUTF8 ("无效的混音快照");
    if (! next->plan.read (root)) return false;
    for (int i = 0; i < P::count; ++i)
    {
        const auto& c = next->plan.channels[i];
        if (c.source == P::empty) continue;
        auto& t = next->tracks[i];
        t = s.create (c);
        if (i == 0) continue;
        const auto& row = root["channels"].getArray()->getReference (i);
        const auto file = row["file"].toString();
        if ((c.source == P::music || c.source == P::audition) && file.isNotEmpty() && (! juce::File::isAbsolutePath (file) || ! t->player.loadFile (juce::File (file))))
        {
            error = juce::String::fromUTF8 ("无法载入音频 · ") + c.name;
            return false;
        }
        std::vector<PluginSlotSnapshot> plugins;
        if (const auto* list = row["inserts"].getArray())
            for (const auto& item : *list)
            {
                if (! item.isObject() || ! item["id"].isString()) return false;
                plugins.push_back ({ item["id"].toString(), item["name"].toString(), item["bypass"], item["state"].toString() });
            }
        if (! plugins.empty() && ! t->rack.applySnapshots (plugins, manager, true))
        {
            error = juce::String::fromUTF8 ("插件无法恢复 · ") + c.name;
            return false;
        }
    }
    s.publish (std::move (next));
    clearPeaks();
    error.clear();
    return true;
}
}
