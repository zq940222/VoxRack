#include "audio/MidiPattern.h"
#include <juce_audio_formats/juce_audio_formats.h>

namespace voxrack {
namespace {
bool validSource (int rate, juce::int64 frames)
{
    return rate >= 8000 && rate <= 192000 && frames >= 64 && frames <= rate * 15 && frames <= 2000000;
}
}

std::shared_ptr<const SampleData> SampleData::read (const juce::File& source)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> in (formats.createReaderFor (source));
    if (! in || ! (in->sampleRate >= 8000 && in->sampleRate <= 192000)
        || ! validSource (int (in->sampleRate), in->lengthInSamples) || in->numChannels < 1 || in->numChannels > 2) return {};
    auto data = std::make_shared<SampleData>();
    data->rate = int (in->sampleRate);
    data->audio.setSize (int (in->numChannels), int (in->lengthInSamples));
    if (! in->read (&data->audio, 0, data->audio.getNumSamples(), 0, true, true)) return {};
    for (int c = 0; c < data->audio.getNumChannels(); ++c)
        for (int i = 0; i < data->audio.getNumSamples(); ++i)
            if (! std::isfinite (data->audio.getSample (c, i)) || std::abs (data->audio.getSample (c, i)) > 16.f) return {};
    return data;
}

bool SampleData::write (const juce::File& target) const
{
    if (target.exists() || target.isSymbolicLink()) return false;
    juce::TemporaryFile temp (target);
    std::unique_ptr<juce::OutputStream> stream = temp.getFile().createOutputStream();
    if (! stream) return false;
    auto out = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions()
        .withSampleRate (rate).withNumChannels (audio.getNumChannels()).withBitsPerSample (32));
    if (! out || ! out->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()) || ! out->flush()) return false;
    out.reset();
    return temp.overwriteTargetFileWithTemporary();
}

Instrument Instrument::preset (Kind k)
{
    Instrument s;
    s.kind = k;
    const auto envelope = [&] (int a, int d, int level, int r, int colour)
    {
        s.attack = a; s.decay = d; s.sustain = level; s.release = r; s.brightness = colour;
    };
    switch (k)
    {
        case piano: envelope (4, 720, 28, 340, 66); break;
        case pad:   envelope (240, 700, 82, 950, 40); break;
        case bass:  envelope (3, 135, 65, 90, 32); break;
        case pluck: envelope (2, 310, 7, 170, 80); break;
        case lead:  envelope (12, 110, 76, 190, 74); break;
        case sampler: s.release = 12; break;
        case reference: case drums: break;
    }
    return s;
}

bool Instrument::valid() const
{
    if (kind < reference || kind > drums || attack < 1 || attack > 1500 || decay < 1 || decay > 2000
        || sustain < 0 || sustain > 100 || release < 1 || release > 3000 || brightness < 0 || brightness > 100
        || swing < 0 || swing > 45 || mode < gate || mode > oneShot || root < 0 || root > 127
        || trimStart < 0 || trimEnd > 1000 || trimStart >= trimEnd) return false;
    if (kind != sampler) return file.isEmpty() && ! staged && ! frames && ! rate;
    return validSource (rate, frames) && length() >= 8 && file.length() == 43 && file.startsWith ("sample_")
        && file.endsWith (".wav") && file.substring (7, 39).containsOnly ("0123456789abcdef");
}

juce::var Instrument::encode() const
{
    juce::var data (new juce::DynamicObject());
    auto& o = *data.getDynamicObject();
    o.setProperty ("kind", int (kind));
    o.setProperty ("attack", attack);
    o.setProperty ("decay", decay);
    o.setProperty ("sustain", sustain);
    o.setProperty ("release", release);
    o.setProperty ("brightness", brightness);
    o.setProperty ("swing", swing);
    if (kind == sampler)
    {
        o.setProperty ("file", file);
        o.setProperty ("frames", frames);
        o.setProperty ("rate", rate);
        o.setProperty ("root", root);
        o.setProperty ("mode", int (mode));
        o.setProperty ("reverse", reverse);
        o.setProperty ("trimStart", trimStart);
        o.setProperty ("trimEnd", trimEnd);
    }
    return data;
}

bool Instrument::decode (const juce::var& data)
{
    for (auto key : { "kind", "attack", "decay", "sustain", "release", "brightness", "swing" })
        if (! data[key].isInt()) return false;
    if (int (data["kind"]) < reference || int (data["kind"]) > drums) return false;
    Instrument s;
    s.kind = Kind (int (data["kind"]));
    s.attack = data["attack"];
    s.decay = data["decay"];
    s.sustain = data["sustain"];
    s.release = data["release"];
    s.brightness = data["brightness"];
    s.swing = data["swing"];
    if (s.kind == sampler)
    {
        for (auto key : { "frames", "rate", "root", "mode", "trimStart", "trimEnd" })
            if (! data[key].isInt()) return false;
        if (! data["reverse"].isBool() || ! data["file"].isString()
            || int (data["mode"]) < gate || int (data["mode"]) > oneShot) return false;
        s.file = data["file"].toString();
        s.frames = data["frames"];
        s.rate = data["rate"];
        s.root = data["root"];
        s.mode = Mode (int (data["mode"]));
        s.reverse = data["reverse"];
        s.trimStart = data["trimStart"];
        s.trimEnd = data["trimEnd"];
    }
    if (! s.valid()) return false;
    *this = std::move (s);
    return true;
}

bool Instrument::importSample (const juce::File& source)
{
    auto data = SampleData::read (source);
    if (! data) return false;
    const int previousSwing = swing;
    *this = preset (sampler);
    swing = previousSwing;
    frames = data->audio.getNumSamples();
    rate = data->rate;
    file = "sample_" + juce::Uuid().toString() + ".wav";
    staged = std::move (data);
    return true;
}

std::shared_ptr<const SampleData> Instrument::load (const juce::File& folder) const
{
    if (kind != sampler || ! valid()) return {};
    auto data = staged;
    if (! data)
    {
        if (! folder.isDirectory()) return {};
        const auto source = folder.getChildFile (file);
        if (source.isSymbolicLink() || ! source.existsAsFile()) return {};
        data = SampleData::read (source);
    }
    if (! data || data->rate != rate || data->audio.getNumSamples() != frames) return {};
    return data;
}

double Instrument::ratio (int pitch) const
{
    return rate * std::exp2 (double (pitch - root) / 12.);
}

juce::int64 Instrument::duration (int pitch, juce::int64 held, double outputRate) const
{
    if (kind == reference) return held;
    if (kind == drums) return std::llround (outputRate * (pitch == 42 ? .10 : pitch == 46 ? .68 : .48));
    const auto total = held + std::llround (outputRate * release / 1000.);
    if (kind != sampler || mode == loop) return total;
    const auto natural = std::llround (std::min (30., length() / ratio (pitch)) * outputRate);
    return mode == oneShot ? natural : std::min (natural, total);
}

float Instrument::synth (double time, double held, double phase, double step) const
{
    const double ms = std::min (time, held) * 1000.;
    const double env = ms < attack ? ms / attack
        : 1. - (1. - sustain * .01) * std::min (1., (ms - attack) / decay);
    const double tail = 1. - std::clamp ((time - held) * 1000. / release, 0., 1.);
    auto partial = [=] (double n) { return step * n < juce::MathConstants<double>::pi ? std::sin (phase * n) : 0.; };
    const double colour = brightness * .01;
    double wave = partial (1.);
    switch (kind)
    {
        case piano: wave += colour * (.44 * partial (2.) + .7 * std::exp (-6.*time) * partial (4.01)); break;
        case pad: wave = .45 * wave + .3 * (partial (.996) + partial (1.004)) + colour * .5 * partial (2.); break;
        case bass: wave += .42 * partial (.5) + colour * (.55 * partial (2.) + .33 * partial (3.)); break;
        case pluck: wave += colour * std::exp (-10.*time) * (.78 * partial (3.) + .46 * partial (5.)); break;
        case lead: wave += colour * (.5 * partial (2.) + .35 * partial (3.) + .24 * partial (4.) + .18 * partial (5.)); break;
        case reference: case drums: case sampler: break;
    }
    return float (env * tail * wave);
}

float Instrument::drum (int pitch, double t, juce::int64 frame)
{
    // Stateless noise keeps seeks and repeated renders identical.
    auto x = juce::uint32 (frame) + juce::uint32 (pitch) * 0x9e3779b9u;
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    const double noise = double (x) / 2147483648. - 1.;
    const auto tone = [t] (double hz, double sweep)
    { return std::sin (juce::MathConstants<double>::twoPi * (hz * t + sweep * (1. - std::exp (-42. * t)))); };
    switch (pitch)
    {
        case 35: case 36: return float (2.5 * tone (50., 3.2) * std::exp (-12.*t) + .32 * noise * std::exp (-350.*t));
        case 38: case 40: return float ((1.35 * noise + tone (187., .8)) * std::exp (-19.*t));
        case 39: return float (noise * (t < .036 ? std::exp (-170.*std::fmod (t, .012)) : .7 * std::exp (-21.*(t-.036))));
        case 42: case 44: case 46: return float ((noise * .76 + .18 * tone (6173., 0.)) * std::exp (-(pitch == 46 ? 9. : 65.)*t));
        case 37: return float ((tone (610., .1) + .45 * noise) * std::exp (-85.*t));
        case 70: return float (noise * 40. * t * std::exp (-35.*t));
        default: return float (1.5 * tone (std::clamp (110. + (pitch-45)*9., 65., 880.), .8) * std::exp (-14.*t));
    }
}
}

namespace voxrack {
namespace {
int offset (int column, int swing)
{
    return column * DrumGrid::step + (column % 2) * swing * DrumGrid::step / 100;
}

bool isStep (const MidiNote& n, int swing)
{
    return n.channel == 10 && std::find (std::begin (DrumGrid::pitches), std::end (DrumGrid::pitches), n.pitch)
        != std::end (DrumGrid::pitches) && n.start == offset (n.start / DrumGrid::step, swing);
}

bool applyGrid (MidiPattern& pattern, MidiPattern next)
{
    if (! next.valid()) return false;
    pattern = std::move (next);
    return true;
}
}

int DrumGrid::velocity (const MidiPattern& p, int page, int row, int column)
{
    const int start = page * pageTicks + offset (column, p.instrument.swing);
    for (const auto& n : p.notes)
        if (n.start == start && n.channel == 10 && n.pitch == pitches[row]) return n.velocity;
    return 0;
}

bool DrumGrid::set (MidiPattern& p, int page, int row, int column, int velocity)
{
    auto next = p;
    const int start = page * pageTicks + offset (column, p.instrument.swing);
    std::erase_if (next.notes, [=] (const auto& n) { return n.channel == 10 && n.pitch == pitches[row] && n.start == start; });
    if (velocity) next.notes.push_back ({ start, 60, pitches[row], velocity, 10 });
    return applyGrid (p, std::move (next));
}

bool DrumGrid::swing (MidiPattern& p, int amount)
{
    auto next = p;
    for (auto& n : next.notes)
        if (isStep (n, p.instrument.swing)) n.start = offset (n.start / step, amount);
    next.instrument.swing = amount;
    return applyGrid (p, std::move (next));
}

void DrumGrid::clear (MidiPattern& p, int page)
{
    std::erase_if (p.notes, [&] (const auto& n) { return n.start / pageTicks == page && isStep (n, p.instrument.swing); });
}

bool DrumGrid::copyNext (MidiPattern& p, int page)
{
    auto next = p;
    clear (next, page + 1);
    for (auto n : p.notes)
        if (n.start / pageTicks == page && isStep (n, p.instrument.swing))
        {
            n.start += pageTicks;
            next.notes.push_back (n);
        }
    return applyGrid (p, std::move (next));
}

bool DrumGrid::fill (MidiPattern& p, int page, int rhythm)
{
    if (rhythm < 1 || rhythm > 3) return false;
    // Each bit is one sixteenth note, least significant bit first.
    constexpr int beats[][8] {
        { 0x0501, 0x1010, 0, 0x5555, 0x8000, 0, 0, 0 },
        { 0x1111, 0x1010, 0x1010, 0x1111, 0x4444, 0, 0, 0xaaaa },
        { 0x0489, 0x1010, 0, 0x5755, 0x4000, 0x8000, 0x0800, 0 }
    };
    auto next = p;
    clear (next, page);
    for (int r = 0; r < 8; ++r)
        for (int c = 0; c < 16; ++c)
            if (beats[rhythm-1][r] & (1 << c))
                next.notes.push_back ({ page * pageTicks + offset (c, p.instrument.swing), 60, pitches[r],
                                        c % 4 == 0 ? 118 : c % 2 == 0 ? 92 : 68, 10 });
    return applyGrid (p, std::move (next));
}
}
