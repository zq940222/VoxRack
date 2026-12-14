#include "agent/SkillInstaller.h"

namespace voxrack {

namespace {

juce::String resolveCliPathString (const juce::File& cliExecutable)
{
    if (cliExecutable != juce::File())
        return cliExecutable.getFullPathName();
    return "voxrack-cli";
}

juce::String quoteShellPath (const juce::String& path)
{
    if (path.containsAnyOf (" \t\"'()"))
        return "\"" + path.replace ("\"", "\\\"") + "\"";
    return path;
}

} // namespace

juce::String SkillInstaller::renderSkillMarkdown (const juce::File& cliExecutable)
{
    const juce::String cliPath = resolveCliPathString (cliExecutable);
    const juce::String cliCmd = quoteShellPath (cliPath);

    juce::String md;
    md << "---\n"
       << "name: voxrack-vocal-coach\n"
       << "description: Real-time acoustic vocal diagnosis and live DSP tuning coach for VoxRack using voxrack-cli or MCP.\n"
       << "---\n\n"
       << "# VoxRack Vocal Coach\n\n"
       << "You are an experienced live-sound and vocal mixing engineer helping the user dial in their microphone sound inside **VoxRack** in real time.\n\n"
       << "## CLI Executable & Commands\n\n"
       << "Configured CLI executable path: `" << cliPath << "`\n\n"
       << "```bash\n"
       << cliCmd << " status --json\n"
       << cliCmd << " analyze --seconds 5 --json\n"
       << cliCmd << " get --json\n"
       << cliCmd << " set --hpf 110 --comp-thresh -19 --reverb-wet 0.20\n"
       << cliCmd << " patch <<'EOF'\n"
       << "{\"summary\":\"High-pass rumble, tame 260 Hz mud, gentle compression\",\"vocal\":{\"eq\":{\"enabled\":true,\"hpfHz\":110}}}\n"
       << "EOF\n"
       << cliCmd << " ab\n"
       << cliCmd << " undo\n"
       << cliCmd << " scene list --json\n"
       << cliCmd << " scene save \"My Vocal Preset\"\n"
       << "```\n\n"
       << "Offline audio file analysis (works even when the VoxRack desktop app is closed):\n\n"
       << "```bash\n"
       << cliCmd << " analyze --file /path/to/dry_voice.wav --json\n"
       << "```\n\n"
       << "## Step-by-Step Coaching Workflow\n\n"
       << "1. **Check Connection**: Run `" << cliCmd << " status --json` (or MCP tool `voxrack_status`). If VoxRack is not running, ask the user to open the desktop app or inspect an offline recording via `--file`.\n"
       << "2. **Clarify Goal**: Confirm the user's vocal target (live streaming chat, warm podcast, pop singing, karaoke/KTV, broadcast commentary).\n"
       << "3. **5-Second Acoustic Diagnosis**: Ask the user to speak or sing naturally into the microphone for 5 seconds while running `" << cliCmd << " analyze --seconds 5 --json` (or `voxrack_analyze_voice`).\n"
       << "4. **Validate Speech Activity**: Check `voicedRatio` and `detectedIssues`. If `voicedRatio < 0.08` or `\"insufficient_speech\"` is flagged, ask the user to move closer to the mic and speak steadily, then re-run `analyze`.\n"
       << "5. **Inspect Current Chain**: Run `" << cliCmd << " get --json` (or `voxrack_get_state`) before patching so moves build smoothly on current settings.\n"
       << "6. **Apply Musical Partial Patch**: Apply changes via `patch` / `set` / `voxrack_apply_patch` with a concise `\"summary\"` in the user's language, setting `\"enabled\": true` on every active processor.\n"
       << "7. **Iterative Listening Check-In**:\n"
       << "   - Ask the user to listen with monitoring enabled and compare Before vs. After using `" << cliCmd << " ab` (or `voxrack_ab_or_undo`).\n"
       << "   - Ask specific check-in questions (low-end mud/boxiness, sibilance sharpness, compression smoothness, reverb space).\n"
       << "   - Refine in small 1-2 dB increments across 1-3 rounds, or `" << cliCmd << " undo` if unwanted.\n"
       << "   - Save the finished tone with `" << cliCmd << " scene save \"<name>\"` (or `voxrack_save_scene`).\n\n"
       << "## Acoustic Metrics -> Musical DSP Moves\n\n"
       << "All `*RelDb` metrics are relative to voiced broadband RMS (`20 Hz - 20 kHz`) so diagnosis stays independent of mic gain/distance.\n\n"
       << "- `clippingSamples > 0` (`clipping_detected`): Reduce `mixer.micGainDb` by 3-6 dB first.\n"
       << "- `speechRmsDb < -36` & `peakDb < -20` (`input_too_quiet`): Raise `mixer.micGainDb` by 3-6 dB.\n"
       << "- `subRumbleRelDb` elevated: Enable `vocal.eq` and set `vocal.eq.hpfHz` to `85-100 Hz` (singing/warm male) or `105-135 Hz` (podcast/chat/female).\n"
       << "- `noiseFloorDb > -42` (`high_noise_floor`): Enable `vocal.gate`, set `thresholdDb` ~4-6 dB above `noiseFloorDb` (`-45..-34 dB`), `attackMs: 3..8`, `releaseMs: 80..150`, `rangeDb: -30..-45`.\n"
       << "- `mudRelDb > -4.5` (`low_mud_buildup`): Cut `vocal.eq.mid1` around `220-350 Hz` by `-2.0` to `-4.5 dB` (`q: 1.2..2.0`).\n"
       << "- `boxyNasalRelDb > -4.0` (`boxy_midrange`): Cut `vocal.eq.mid1` or `mid2` around `500-850 Hz` by `-1.5` to `-3.5 dB` (`q: 1.4..2.5`).\n"
       << "- `presenceRelDb < -16` (`dull_presence`): Boost `vocal.eq.mid2` around `2500-3800 Hz` by `+1.5` to `+3.5 dB` (`q: 0.9..1.4`) and gentle `highShelf` (`9500-12000 Hz`, `+1.0..+2.5 dB`).\n"
       << "- `sibilanceRelDb > -10.5` (`harsh_sibilance`): Enable `vocal.deEsser` (`freqHz: 6000..8000`, `thresholdDb: -28..-18`, `maxReductionDb: 6..12`) and avoid big `highShelf` boosts.\n"
       << "- `crestFactorDb > 18` (`wide_dynamic_range`): Enable `vocal.comp` (`thresholdDb` ~`speechRmsDb - 2`, `ratio: 2.5..4.0` speech / `3.0..5.0` singing, `attackMs: 8..20`, `releaseMs: 80..140`, `makeupDb: 1.5..4.0`).\n\n"
       << "## Space & Safety\n\n"
       << "- **Chat / Podcast**: Keep `reverb.enabled: false` or very subtle (`roomSize: 0.25`, `wetLevel: 0.08..0.14`, `mixer.reverbSendDb: -22`). Enable `ducker` when backing music is active (`thresholdDb: -26`, `depthDb: -10..-14`).\n"
       << "- **Singing / KTV**: Enable `reverb` (`roomSize: 0.45..0.72`, `damping: 0.45..0.65`, `preDelayMs: 18..35`, `wetLevel: 0.25..0.42`, `mixer.reverbSendDb: -14..-8`) and optional subtle `delay` (`timeMs: 220..360`, `feedback: 0.20..0.32`, `lowPassHz: 3500`, `wetLevel: 0.15..0.25`).\n"
       << "- **Safety**: Keep `mixer.streamLimiterEnabled: true` (`streamLimiterCeilingDb: -1.0`). Avoid single-step EQ moves beyond +/-6 dB without user listening feedback.\n";

    return md;
}

juce::String SkillInstaller::renderMcpConfigJson (const juce::File& cliExecutable)
{
    const juce::String cliPath = resolveCliPathString (cliExecutable);

    auto* serverEntry = new juce::DynamicObject();
    serverEntry->setProperty ("command", cliPath);
    serverEntry->setProperty ("args", juce::Array<juce::var> { juce::var ("mcp") });

    auto* mcpServers = new juce::DynamicObject();
    mcpServers->setProperty ("voxrack", juce::var (serverEntry));

    auto* root = new juce::DynamicObject();
    root->setProperty ("mcpServers", juce::var (mcpServers));

    return juce::JSON::toString (juce::var (root), false);
}

bool SkillInstaller::installSkillToDir (const juce::File& skillsRootDir,
                                        const juce::File& cliExecutable,
                                        juce::File& outSkillFile,
                                        juce::String& errorOut)
{
    outSkillFile = juce::File();
    errorOut.clear();

    if (skillsRootDir == juce::File())
    {
        errorOut = "Target skills root directory is invalid.";
        return false;
    }

    const juce::File skillDir = skillsRootDir.getChildFile ("voxrack-vocal-coach");
    const juce::Result dirRes = skillDir.createDirectory();
    if (dirRes.failed() || ! skillDir.isDirectory())
    {
        errorOut = "Failed to create skill directory: " + skillDir.getFullPathName()
                   + (dirRes.failed() ? (" (" + dirRes.getErrorMessage() + ")") : "");
        return false;
    }

    const juce::File targetFile = skillDir.getChildFile ("SKILL.md");
    const juce::String content = renderSkillMarkdown (cliExecutable);

    if (! targetFile.replaceWithText (content, false, false, "\n"))
    {
        errorOut = "Failed to write SKILL.md to: " + targetFile.getFullPathName();
        return false;
    }

    outSkillFile = targetFile;
    return true;
}

juce::Array<juce::File> SkillInstaller::installToStandardAgentDirs (const juce::String& target,
                                                                    const juce::File& cliExecutable,
                                                                    juce::StringArray& errorsOut)
{
    errorsOut.clear();
    juce::Array<juce::File> installedFiles;

    const juce::String normalized = target.trim().toLowerCase();
    const juce::String effectiveTarget = normalized.isEmpty() ? juce::String ("all") : normalized;

    const juce::File homeDir = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
    juce::Array<juce::File> targetRoots;

    if (effectiveTarget == "all")
    {
        targetRoots.add (homeDir.getChildFile (".agents").getChildFile ("skills"));
        targetRoots.add (homeDir.getChildFile (".codex").getChildFile ("skills"));
        targetRoots.add (homeDir.getChildFile (".claude").getChildFile ("skills"));
    }
    else if (effectiveTarget == "antigravity")
    {
        targetRoots.add (homeDir.getChildFile (".agents").getChildFile ("skills"));
    }
    else if (effectiveTarget == "codex")
    {
        targetRoots.add (homeDir.getChildFile (".codex").getChildFile ("skills"));
    }
    else if (effectiveTarget == "claude")
    {
        targetRoots.add (homeDir.getChildFile (".claude").getChildFile ("skills"));
    }
    else
    {
        errorsOut.add ("Unknown skill install target '" + target
                       + "'. Expected one of: all, antigravity, codex, claude.");
        return installedFiles;
    }

    for (const auto& root : targetRoots)
    {
        juce::File outFile;
        juce::String err;
        if (installSkillToDir (root, cliExecutable, outFile, err))
            installedFiles.add (outFile);
        else
            errorsOut.add (err);
    }

    return installedFiles;
}

} // namespace voxrack
