#include "audio/ConsoleLinks.h"
#include "dsp/VocalChannelDsp.h"
#include "dsp/MasterLimiter.h"
#include "dsp/AutoDucker.h"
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
    juce::SmoothedValue<float> gain, balance, send, echo, phones[P::headphoneCount];
    void prepare (double rate, int block, const P::Channel& c)
    {
        dsp.prepare (rate, block, 2);
        rack.prepare (rate, block);
        player.prepare (rate, block);
        history.setSize (2, maxDelay + 1);
        history.clear();
        write = 0;
        for (auto& level : phones) { level.reset (rate, .015); level.setCurrentAndTargetValue (0); }
        echo.reset (rate, .015);
        echo.setCurrentAndTargetValue (linear (c.echo));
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
    void align (Buffer& b, int delay, Buffer* stem, int insertDelay)
    {
        const int length = history.getNumSamples();
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const int read = write >= delay ? write - delay : write + length - delay;
            const int tap = read >= insertDelay ? read - insertDelay : read + length - insertDelay;
            for (int ch = 0; ch < 2; ++ch)
            {
                history.setSample (ch, write, b.getSample (ch, i));
                if (stem) stem->setSample (ch, i, history.getSample (ch, tap));
                if (delay) b.setSample (ch, i, history.getSample (ch, read));
            }
            if (++write == length) write = 0;
        }
    }
};
juce::var captureRack (const PluginRack& rack)
{
    juce::Array<juce::var> inserts;
    for (const auto& plugin : rack.captureSnapshots())
    {
        auto* item = new juce::DynamicObject();
        item->setProperty ("id", plugin.identifierString);
        item->setProperty ("name", plugin.name);
        item->setProperty ("bypass", plugin.bypassed);
        item->setProperty ("state", plugin.stateBase64);
        inserts.add (juce::var (item));
    }
    return inserts;
}

bool restoreRack (PluginRack& rack, const juce::var& data, PluginManager* manager)
{
    if (data.isVoid()) return true;
    const auto* list = data.getArray();
    if (! list || list->size() > rack.getNumSlots()) return false;
    std::vector<PluginSlotSnapshot> plugins;
    for (const auto& item : *list)
    {
        if (! item.isObject() || ! item["id"].isString()) return false;
        plugins.push_back ({ item["id"].toString(), item["name"].toString(), item["bypass"], item["state"].toString() });
    }
    return plugins.empty() || rack.applySnapshots (plugins, manager, true);
}

struct Graph
{
    P plan;
    uint64_t rackSet = 0, session = 0;
    std::shared_ptr<Track> tracks[P::count];
    std::shared_ptr<PluginRack> masters[P::masterRacks];
};
struct Bus
{
    Buffer mix, send, groups[P::groupCount], keys[P::groupCount], echo, history;
    AutoDucker duck[P::groupCount];
    int lastKey[P::groupCount] {}, cursor = 0, valid = 0;
    unsigned echoSenders = 0, lastEcho = 0;
    juce::Reverb verb;
    unsigned senders = 0, previous = 0;
    juce::SmoothedValue<float> gain;
    void prepare (double rate, int n)
    {
        mix.setSize (2, n);
        send.setSize (2, n);
        for (auto& g : groups) g.setSize (2, n);
        for (auto& key : keys) key.setSize (2, n);
        for (auto& d : duck) d.prepare (rate, n);
        echo.setSize (2, n);
        history.setSize (2, juce::roundToInt (rate) + 1);
        cursor = valid = 0;
        previous = lastEcho = 0;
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
        echoSenders = senders = 0;
        echo.clear (0, n);
        for (auto& key : keys) key.clear (0, n);
        mix.clear (0, n);
        send.clear (0, n);
        for (auto& g : groups) g.clear (0, n);
    }
    void mixEcho (const P& p, double rate, int n)
    {
        // A revoked route must not replay its old tail into a different mix.
        if (lastEcho & ~echoSenders) valid = 0;
        lastEcho = echoSenders;
        if (! echoSenders) return;
        const int delay = juce::roundToInt (p.echoMs * rate * .001);
        const int size = history.getNumSamples();
        const auto level = linear (p.echoReturn);
        for (int k = 0; k < n; ++k)
        {
            const int read = cursor >= delay ? cursor - delay : size + cursor - delay;
            for (int ch = 0; ch < 2; ++ch)
            {
                const float x = valid >= delay ? history.getSample (ch, read) : 0;
                history.setSample (ch, cursor, echo.getSample (ch, k) + x * p.feedback);
                mix.addSample (ch, k, x * level);
            }
            if (++cursor == size) cursor = 0;
            if (valid < size) ++valid;
        }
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
    std::atomic<uint64_t> bufferingEpoch {}, outputEpoch {};
    uint64_t appliedEpoch = 0, appliedSession = 0; // audio thread only
    std::unique_ptr<Graph> owner;
    std::atomic<Graph*> current {};
    std::atomic<int> readers {};
    Bus buses[4];
    Buffer scratch, desktop, guest, stems[P::count];
    Meter meters[P::count + P::groupCount + 4 + P::headphoneCount];
    std::atomic<int> busDelay[P::masterRacks] {};
    struct Phones { Buffer mix; juce::SmoothedValue<float> level; MasterLimiter limiter; };
    Phones phones[P::headphoneCount];
    MasterLimiter recorderLimiter;
    void publish (std::unique_ptr<Graph> next)
    {
        // A gain or routing edit republishes the same tracks. Keep their
        // scheduling history, but invalidate it when the rack set changes.
        if (owner)
        {
            next->rackSet = owner->rackSet;
            next->session = owner->session + (owner->masters[0] != next->masters[0] ? 1u : 0u);
            if (! std::equal (std::begin (owner->tracks), std::end (owner->tracks), std::begin (next->tracks)))
                ++next->rackSet;
        }
        current.store (next.get());
        while (readers.load() != 0) std::this_thread::yield();
        owner = std::move (next);
    }
    std::shared_ptr<PluginRack> makeMaster()
    {
        auto rack = std::make_shared<PluginRack>();
        rack->setStableBuffering (stablePlugins);
        rack->prepare (rate, block);
        return rack;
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
    // A stale UI edit after a device restart cannot re-arm outputs.
    if (p.outputEpoch && p.outputEpoch != s.outputEpoch.load())
        for (auto& pair : p.phones) pair.enabled = false;
    p.outputEpoch = s.outputEpoch.load();
    p.validate();
    auto next = std::make_unique<Graph>();
    next->plan = p;
    for (int i = 0; i < P::masterRacks; ++i)
        next->masters[i] = s.owner ? s.owner->masters[i] : s.makeMaster();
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
    for (auto& master : s.owner->masters) master->setStableBuffering (enabled);
    for (auto& t : s.owner->tracks)
        if (t) t->rack.setStableBuffering (enabled);
    ++s.bufferingEpoch;
}

void MixConsole::setSystemSleeping (bool sleeping)
{
    const juce::ScopedLock lock (state_->control);
    for (auto& master : state_->owner->masters) master->setSystemSleeping (sleeping);
    for (auto& t : state_->owner->tracks)
        if (t) t->rack.setSystemSleeping (sleeping);
}

void MixConsole::prepare (double rate, int block)
{
    auto& s = *state_;
    const juce::ScopedLock lock (s.control);
    for (auto& pair : s.owner->plan.phones) pair.enabled = false;
    s.owner->plan.outputEpoch = ++s.outputEpoch;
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
    for (auto& b : s.stems) b.setSize (2, block);
    for (auto& bus : s.buses) bus.prepare (rate, block);
    for (auto& master : s.owner->masters) master->prepare (rate, block);
    for (auto& pair : s.phones)
    {
        pair.mix.setSize (2, block);
        pair.level.reset (rate, .015);
        pair.level.setCurrentAndTargetValue (0);
        pair.limiter.prepare (rate, block, 2);
        pair.limiter.setParams (true, -3, 50);
    }
    s.recorderLimiter.prepare (rate, block, 2);
    s.links.prepare (rate, block);
}

void MixConsole::setLimiter (bool enabled, float ceiling) { state_->recorderLimiter.setParams (enabled, ceiling, 50); }
Buffer& MixConsole::record() { return state_->buses[2].mix; }
Buffer& MixConsole::returnBus() { return state_->buses[3].mix; }
PluginRack& MixConsole::masterRack (int i) { return *state_->owner->masters[i]; }
const Buffer& MixConsole::phones (int i) const noexcept { return state_->phones[i].mix; }
uint64_t MixConsole::outputEpoch() const noexcept { return state_->outputEpoch.load(); }
int MixConsole::busLatency (int i) const noexcept { return state_->busDelay[i].load(); }
float MixConsole::reduction (int i) const noexcept { return state_->buses[1].duck[i].getCurrentDuckDb(); }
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
                         Buffer& stream, int latency, bool voiceSolo, bool stereoVoice, int stemMask,
                         const Buffer* phonesVoice, const Buffer* phonesBacking) noexcept
{
    auto& s = *state_;
    ++s.readers;
    const auto& graph = *s.current.load();
    const auto& p = graph.plan;
    const int n = stream.getNumSamples();
    // Snapshot restores replace the racks, even if the new sends use identical slots.
    if (s.appliedSession != graph.session)
    {
        for (int d = 0; d < 4; ++d)
        {
            auto& bus = s.buses[d];
            bus.valid = 0;
            bus.lastEcho = bus.previous = 0;
            bus.verb.reset();
            for (auto& detector : bus.duck) detector.reset();
            bus.gain.setCurrentAndTargetValue (linear (p.masters[d]));
        }
        for (auto& pair : s.phones) pair.limiter.reset();
        s.appliedSession = graph.session;
    }
    for (auto& bus : s.buses) bus.clear (n);
    auto desktop = view (s.desktop, n);
    auto guest = view (s.guest, n);
    s.links.read (Links::desktop, desktop);
    s.links.read (Links::guest, guest);

    bool solo = false;
    int delays[P::count] { latency };
    for (int i = 0; i < P::count; ++i)
    {
        if (! graph.tracks[i])
        {
            if (stemMask & (1 << i)) s.stems[i].clear (0, n);
            continue;
        }
        const auto& c = p.channels[i];
        solo |= c.solo && c.source != P::audition;
        if (i != 0 && i != 3)
        {
            delays[i] = std::clamp (graph.tracks[i]->rack.getTotalLatencySamples(), 0, maxDelay);
            if ((i >= P::firstExtra && (stemMask & (1 << i))) || (c.routes & (P::program | P::recording | P::call))) latency = std::max (latency, delays[i]);
        }
    }
    for (auto& pair : s.phones) pair.mix.clear (0, n);
    for (int d = 0; d < P::masterRacks; ++d)
        s.busDelay[d] = std::clamp (graph.masters[d]->getTotalLatencySamples(), 0, d == 0 ? maxDelay : maxDelay - latency);
    const int recordDelay = (stemMask & (1 << Stem::mix)) ? s.busDelay[2].load() : 0;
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
        t.echo.setTargetValue (linear (c.echo));
        // Separate pre-fader musician sends. Never feed the private preview player.
        // Cue-only pad previews stay on A.
        const auto& musician = i == 0 && phonesVoice ? *phonesVoice : i == 1 && phonesBacking ? *phonesBacking
                               : i == 2 ? programPads : *mon;
        const bool groupMuted = c.group && p.groups[c.group - 1].mute;
        for (int h = 0; h < P::headphoneCount; ++h)
        {
            auto& level = t.phones[h];
            if (! p.phones[h].enabled || ! audible || groupMuted || c.source == P::audition)
            {
                level.setCurrentAndTargetValue (0);
                continue;
            }
            level.setTargetValue (linear (c.phones[h]));
            if (! level.isSmoothing() && level.getCurrentValue() <= 0) continue;
            for (int k = 0; k < n; ++k)
            {
                const auto scale = level.getNextValue();
                for (int ch = 0; ch < 2; ++ch)
                    s.phones[h].mix.addSample (ch, k, musician.getSample (ch, k) * scale);
            }
        }
        // The cue precedes program delay compensation. Process each insert only once.
        const auto initialGain = t.gain, initialPan = t.balance, initialSend = t.send;
        for (int d = 0; d < 4; ++d)
        {
            if (d == 1 && i != 3)
            {
                // The recording master runs after the sum. Tap the same track
                // history one insert latency earlier for the independent WAVs.
                const int id = i == 0 ? Stem::wet : i == 2 ? Stem::pads : i;
                const bool capture = i != 1 && (i != 0 || recordDelay) && (stemMask & (1 << id));
                t.align (*main, std::max (0, latency - delays[i]), capture ? &s.stems[i] : nullptr, recordDelay);
            }
            if (!(c.routes & (1 << d)) || (c.group && !(p.groups[c.group - 1].routes & (1 << d))) ||
                (d == 3 && (! p.returnEnabled || p.sharesGuestInput (i, stereoVoice)))) continue;
            auto& bus = s.buses[d];
            auto& dest = c.group ? bus.groups[c.group - 1] : bus.mix;
            const auto& src = d == 0 ? *mon : *main;
            if (audible && ! groupMuted)
                for (int j = 0; j < P::groupCount; ++j)
                    if (p.groups[j].key == i)
                        for (int ch = 0; ch < 2; ++ch) bus.keys[j].copyFrom (ch, 0, src, ch, 0, n);
            auto gain = initialGain, pan = initialPan, send = initialSend, echo = t.echo;
            const float groupGain = c.group ? (p.groups[c.group - 1].mute ? 0 : linear (p.groups[c.group - 1].gain)) : 1;
            const bool feeding = audible && ! groupMuted && (c.preVerb || groupGain > 0) && c.send > -60;
            const bool echoing = audible && ! groupMuted && (c.preEcho || groupGain > 0) && c.echo > -60;
            if (echoing) bus.echoSenders |= 1u << i;
            if (feeding) bus.senders |= 1u << i;
            for (int k = 0; k < n; ++k)
            {
                const float amp = gain.getNextValue(), side = pan.getNextValue();
                const float wet = send.getNextValue() * (c.preVerb ? 1.f : groupGain * amp);
                const float delayed = echo.getNextValue() * (c.preEcho ? 1.f : groupGain * amp);
                for (int ch = 0; ch < 2; ++ch)
                {
                    const float x = src.getSample (ch, k) * (1 - std::max (0.0f, ch ? -side : side));
                    dest.addSample (ch, k, x * amp);
                    if (feeding) bus.send.addSample (ch, k, x * wet);
                    if (echoing) bus.echo.addSample (ch, k, x * delayed);
                }
            }
        }
        t.gain.skip (n);
        t.balance.skip (n);
        t.send.skip (n);
        t.echo.skip (n);
        s.meters[i].push (std::max (main->getMagnitude (0, n), mon->getMagnitude (0, n)) * t.gain.getCurrentValue());
    }
    for (int d = 0; d < 4; ++d)
    {
        auto& bus = s.buses[d];
        for (int j = 0; j < P::groupCount; ++j)
        {
            const auto& group = p.groups[j];
            auto& duck = bus.duck[j];
            if (bus.lastKey[j] != group.key)
            {
                duck.reset();
                bus.lastKey[j] = group.key;
            }
            if (group.key >= 0)
            {
                auto part = view (bus.groups[j], n);
                duck.setParams ({ true, group.threshold, group.depth, group.release });
                duck.process (part, bus.keys[j]);
            }
            const float g = group.mute ? 0 : linear (group.gain);
            if (d == 1) s.meters[P::count + j].push (bus.groups[j].getMagnitude (0, n) * g);
            for (int ch = 0; ch < 2; ++ch)
                bus.mix.addFrom (ch, 0, bus.groups[j], ch, 0, n, g * (1 - std::max (0.f, ch ? -group.pan : group.pan)));
        }
        // Independent tails keep headphones, recording and mix-minus isolated.
        if ((bus.previous & ~bus.senders) != 0) bus.verb.reset();
        bus.previous = bus.senders;
        if (bus.senders) bus.verb.processStereo (bus.send.getWritePointer (0), bus.send.getWritePointer (1), n);
        for (int ch = 0; ch < 2; ++ch) bus.mix.addFrom (ch, 0, bus.send, ch, 0, n, linear (p.fx));
        bus.mixEcho (p, s.rate, n);
        if (d < P::masterRacks)
        {
            auto output = view (bus.mix, n);
            graph.masters[d]->process (output, nullptr, d == 0 ? maxDelay : maxDelay - latency);
        }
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
        if (recordDelay && (stemMask & (1 << Stem::wet)))
            wetVoice.copyFrom (ch, 0, s.stems[0], ch, 0, n);
    }
    for (int h = 0; h < P::headphoneCount; ++h)
    {
        auto& pair = s.phones[h];
        if (p.phones[h].enabled)
        {
            auto output = view (pair.mix, n);
            pair.level.setTargetValue (linear (p.phones[h].gain));
            pair.level.applyGain (output, n);
            pair.limiter.process (output);
        }
        else pair.level.setCurrentAndTargetValue (0);
        s.meters[P::count + P::groupCount + 4 + h].push (pair.mix.getMagnitude (0, n));
    }
    auto ret = view (returnBus(), n);
    s.links.send (ret);
    --s.readers;
    return latency;
}

const Buffer& MixConsole::stem (int index) const noexcept { return state_->stems[index]; }

void MixConsole::masterRecording (Buffer& b) { state_->recorderLimiter.process (b); }

juce::var MixConsole::snapshot() const
{
    const juce::ScopedLock lock (state_->control);
    auto root = state_->owner->plan.write();
    juce::Array<juce::var> masters;
    for (auto& rack : state_->owner->masters) masters.add (captureRack (*rack));
    root.getDynamicObject()->setProperty ("masterInserts", masters);
    auto* rows = root["channels"].getArray();
    for (int i = 1; i < P::count; ++i)
    {
        const auto& t = state_->owner->tracks[i];
        if (! t) continue;
        auto* row = rows->getReference (i).getDynamicObject();
        row->setProperty ("file", t->player.getTrackPath());
        row->setProperty ("inserts", captureRack (t->rack));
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
    next->plan.outputEpoch = s.outputEpoch.load();
    const auto* masters = root["masterInserts"].getArray();
    if (root.hasProperty ("masterInserts") && (! masters || masters->size() != P::masterRacks)) return false;
    for (int d = 0; d < P::masterRacks; ++d)
    {
        next->masters[d] = s.makeMaster();
        if (masters && ! restoreRack (*next->masters[d], masters->getReference (d), manager))
        {
            error = juce::String::fromUTF8 ("母线插件无法恢复 · ") + juce::String (d + 1);
            return false;
        }
    }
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
        if (! restoreRack (t->rack, row["inserts"], manager))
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
