#include "audio/ProductionWorkflow.h"
#include "audio/VocalScore.h"

namespace voxrack {
namespace {
using Str = juce::String;
using Result = juce::Result;
constexpr int dry = 1 << Stem::dry, wet = 1 << Stem::wet, mixed = 1 << Stem::mix, band = 1 << Stem::backing;
}

int ProductionDraft::sources (const StudioTake& t, bool parts)
{
    if (! parts) return t.edit.audible (t.mask);
    int mask = t.mask;
    if (mask & mixed)
    {
        if (!(mask & (dry | wet)) || !(mask & ~(dry | wet | mixed))) return mixed;
        mask &= ~mixed;
    }
    if ((mask & (dry | wet)) == (dry | wet))
    {
        const bool preferWet = t.edit.timeline.lanes.contains (Stem::wet)
                            && ! t.edit.timeline.lanes.contains (Stem::dry) && ! t.edit.useVersion;
        mask &= ~(preferWet ? dry : wet);
    }
    return mask;
}

ProductionDraft::~ProductionDraft() { discard(); }

Result ProductionDraft::commit (const StudioTake* current)
{
    if (stage != complete || ! current || current->invalidTimeline || current->folder != take.folder)
        return Result::fail (Str::fromUTF8 ("当前录音已改变，请返回时间线重新制作"));
    // The user can move recordings between preview and apply. Recheck the
    // sources without instantiating a second set of external processors.
    StudioReader check;
    if (! check.open (take, false) || std::any_of (clips_.begin(), clips_.end(),
        [] (const juce::File& f) { return f.isSymbolicLink() || ! f.existsAsFile(); }))
        return Result::fail (Str::fromUTF8 ("音轨或片段不可用，请恢复文件后再应用"));
    if (! take.save())
        return Result::fail (Str::fromUTF8 ("保存失败，方案已保留。请检查录音目录写入权限。"));
    clips_.clear();
    return Result::ok();
}

void ProductionDraft::discard()
{
    if (preview != juce::File()) preview.deleteFile();
    preview = juce::File();
    for (const auto& f : clips_) f.deleteFile();
    clips_.clear();
}

Result ProductionDraft::build (StudioJob& job, const StudioTake& source, ProductionPlan plan)
{
    const auto fail = [] (const char* text) { return Result::fail (Str::fromUTF8 (text)); };
    if (stage != prepare || source.invalidTimeline || source.frames <= 0 || !(source.rate >= 8000 && source.rate <= 384000)
        || source.edit.start < 0 || source.edit.end <= source.edit.start || source.edit.end > source.frames
        || plan.correction < 0 || plan.correction > 100 || job.rangeStart || job.rangeEnd)
        return fail ("请检查录音、编辑范围和修音设置");
    const auto rollback = juce::ScopeGuard ([&] { if (stage != complete) discard(); });
    take = source;
    auto& edit = take.edit;
    const auto mask = sources (take, plan.parts);
    if (! mask) return fail ("没有可用的制作轨道");
    edit.solo = 0;
    edit.mute = take.mask & ~mask;
    edit.master.target = plan.target;
    edit.master.enhance = plan.enhance;
    if (edit.master.title.isEmpty()) edit.master.title = take.name.substring (0, 100);
    if (! edit.master.valid()) return fail ("母带参数无效");
    const auto enter = [&] (Stage next) { job.progress = 0; stage = next; };
    enter (tempo);
    auto& map = edit.music;
    if (job.cancel) return fail ("已取消制作");
    if (mask & band)
    {
        if (! map.enabled && map.points.size() == 1 && map.points.front() == MusicMap::Point {})
            if (const auto estimate = MusicMap::analyse (take, 4, 4, job.cancel))
                map.put ({ 1, estimate->bpm, 4, 4, estimate->first });
        enter (chords);
        // Uncertain beat or chord estimates are optional. Never replace user events.
        if (! job.cancel && map.enabled && map.chords.events.empty())
            map.chords.analyse (take, Stem::backing, false, job);
    }
    if (job.cancel) return fail ("已取消制作");
    enter (notes);
    const int lead = mask & dry ? Stem::dry : Stem::wet;
    if (!(mask & (dry | wet))) voiceSummary = Str::fromUTF8 ("无独立主唱，跳过修音");
    else if (std::any_of (edit.vocalEdits.begin(), edit.vocalEdits.end(), [&] (const auto& saved)
        { return saved->track == lead && saved->first < edit.end && saved->last > edit.start; }))
        voiceSummary = Str::fromUTF8 ("已保留原音符编辑");
    else if (plan.correction || plan.timing || plan.harmony)
    {
        VocalScore score;
        if (score.analyse (take, lead, edit.start, edit.end, job).wasOk())
        {
            const bool addHarmony = plan.harmony && !(take.mask & StudioLane::harmonies);
            for (size_t i = 0; i < score.notes.size(); ++i)
            {
                auto& note = score.notes[i];
                // Chromatic correction avoids guessing a key for borrowed notes.
                const int nearest = juce::roundToInt (note.centre * .01) * 100;
                note.shift = juce::roundToInt ((nearest - note.centre) * plan.correction * .01);
                const double time = double (note.start) / take.rate;
                if (plan.timing && map.enabled)
                {
                    const auto& meter = map.at (time);
                    score.align (i, std::llround (meter.time * take.rate), meter.beat() * take.rate / 4, .35);
                }
                if (addHarmony && map.chords.at (time).root >= 0)
                {
                    note.above = 2;
                    note.follow = true;
                }
            }
            voiceSummary = Str (int (score.notes.size())) + Str::fromUTF8 (" 个音符");
            if (plan.harmony) voiceSummary += Str::fromUTF8 (score.harmonyMask() ? " · 高和声" : " · 未新增和声");
            if (score.changed())
            {
                enter (voices);
                if (auto r = job.printVoices (take, score, clips_); r.failed()) return r;
            }
        }
        else voiceSummary = Str::fromUTF8 ("主唱分析失败，保留原声");
    }
    else voiceSummary = Str::fromUTF8 ("保留原声");
    if (job.cancel) return fail ("已取消制作");
    enter (mix);
    MixAnalysis analysis;
    if (auto r = job.suggestMix (take, analysis, false, 0, true); r.failed()) return r;
    enter (master);
    const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
        .getChildFile ("VoxRack-" + juce::Uuid().toString() + ".wav");
    if (auto r = job.master (take, file, report); r.failed()) return r;
    preview = file;
    if (job.cancel) return fail ("已取消制作");
    stage = complete;
    return Result::ok();
}
}
