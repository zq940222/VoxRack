#include "state/ReleaseSupport.h"

namespace voxrack {
namespace {
bool readSession (const juce::File& f, SessionState& destination)
{
    SessionState s;
    if (! f.existsAsFile() || ! s.load (f)) return false;
    destination = std::move (s);
    return true;
}
}
bool ReleaseSession::begin (SessionState& s)
{
    const auto clean = file ("session.json");
    const auto marker = file ("running.flag");
    const auto autosave = file ("session.autosave.json");
    recovery = marker.existsAsFile();
    first = ! clean.existsAsFile() && ! recovery;
    writable = root.createDirectory().wasOk() && marker.replaceWithText ("running");
    if (first && newToGuide() && ! file ("workspace-mode.txt").existsAsFile()) setBeginner (true);
    if (recovery && readSession (autosave, s))
    {
        s.save (file ("session.recovered.json"));
        return true;
    }
    if (readSession (clean, s)) return true;
    if (clean.existsAsFile())
    {
        recovery = true;
        clean.copyFileTo (clean.getNonexistentSibling (true));
    }
    if (! readSession (file ("session.previous.json"), s)) return false;
    recovery = true;
    return true;
}

bool ReleaseSession::previous (SessionState& s) const
{
    return readSession (file ("session.json"), s) || readSession (file ("session.previous.json"), s);
}

bool ReleaseSession::checkpoint (const SessionState& s) const
{
    return writable && s.save (file ("session.autosave.json"));
}

bool ReleaseSession::finish (const SessionState& s)
{
    SessionState last;
    if (readSession (file ("session.json"), last) && ! last.save (file ("session.previous.json"))) return false;
    if (! s.save (file ("session.json"))) return false;
    file ("session.autosave.json").deleteFile();
    return file ("running.flag").deleteFile();
}
int ReleaseSession::guidePage() const
{
    auto text = file ("welcome-v1.txt").loadFileAsString().trim();
    if (text == "done") return -1;
    return std::clamp (text.getIntValue(), 0, 4);
}
bool ReleaseSession::rememberPage (int n) const
{
    return file ("welcome-v1.txt").replaceWithText (n < 0 ? juce::String ("done") : juce::String (std::clamp (n,0,4)));
}

bool ReleaseSession::beginner() const
{
    const auto mode = file ("workspace-mode.txt").loadFileAsString().trim();
    if (mode.isEmpty()) return newToGuide() && ! file ("session.json").existsAsFile();
    return mode == "beginner";
}

bool ReleaseSession::setBeginner (bool enabled)
{
    return file ("workspace-mode.txt").replaceWithText (enabled ? "beginner" : "professional");
}

double AudioHealth::rateFor (const juce::Array<double>& rates, double target)
{
    double best = 0;
    for (double rate : rates)
        if (std::isfinite (rate) && rate > 0 && (best <= 0 || std::abs (rate-target) < std::abs (best-target)))
            best = rate;
    return best;
}
std::optional<float> AudioHealth::suggestGain (float db)
{
    if (! std::isfinite (db) || db < -50 || db >= -0.5f) return {};
    return std::clamp (-12.f - db, -12.f, 12.f);
}
void AudioHealth::update (double load, int xruns)
{
    cpu = std::isfinite (load) ? std::max (0.,load) : 0;
    peak = std::max (peak,cpu);
    const int delta = previous >= 0 ? std::max (0,xruns-previous) : 0;
    previous = xruns;
    dropouts += delta;
    high = cpu >= .80 ? std::min (high+1, 3) : 0;
    low = cpu < .60 && ! delta ? std::min (low+1, 10) : 0;
    if (delta || high == 3) busy = true;
    else if (low == 10) busy = false;
}
}
