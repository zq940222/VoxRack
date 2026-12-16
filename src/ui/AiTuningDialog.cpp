#include "ui/AiTuningDialog.h"

#include "agent/SkillInstaller.h"
#include "ui/VoxRackLookAndFeel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>

#if ! JUCE_WINDOWS
 #include <cerrno>
 #include <fcntl.h>
 #include <unistd.h>
#endif

namespace voxrack {

namespace {

juce::File resolveCompanionCliExecutable()
{
    const auto selfExe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
   #if JUCE_WINDOWS
    const juce::String cliName = "voxrack-cli.exe";
   #else
    const juce::String cliName = "voxrack-cli";
   #endif

    const auto sibling = selfExe.getSiblingFile (cliName);
    if (sibling.existsAsFile())
        return sibling;

    const auto devSibling = selfExe.getParentDirectory().getParentDirectory().getParentDirectory()
                                .getParentDirectory().getChildFile ("VoxRackCLI_artefacts")
                                .getChildFile ("Release").getChildFile (cliName);
    if (devSibling.existsAsFile())
        return devSibling;

    return {};
}

juce::String translateIssueToChinese (const juce::String& tag)
{
    if (tag == "insufficient_speech")
        return u8 ("未检测到足够人声，请靠近麦克风正常说话或唱两句");
    if (tag == "clipping_detected")
        return u8 ("检测到削波失真（麦增益过高），建议降低 Mic Gain");
    if (tag == "high_noise_floor")
        return u8 ("环境底噪偏高，建议开启噪声门压低空闲底噪");
    if (tag == "input_too_quiet")
        return u8 ("干声输入电平偏低，建议靠近麦克风或提高前置增益");
    if (tag == "wide_dynamic_range")
        return u8 ("人声动态起伏较大，建议开启压缩器平稳音量");
    if (tag == "low_mud_buildup")
        return u8 ("180–400Hz 低中频略闷，建议适当衰减浑浊频段");
    if (tag == "boxy_midrange")
        return u8 ("400–1kHz 中频略呈盒音/鼻音感，建议轻削共鸣");
    if (tag == "dull_presence")
        return u8 ("1–4kHz 清晰度与明亮度偏暗，建议适度提亮");
    if (tag == "harsh_sibilance")
        return u8 ("5–9kHz 齿音偏强，建议开启 De-Esser 去齿音");
    return tag;
}

std::vector<AiTuningContentComponent::DetectedAgentCli> detectLocalAgentClis()
{
    std::vector<AiTuningContentComponent::DetectedAgentCli> found;

    juce::StringArray searchDirs;
    auto addSearchDir = [&searchDirs] (const juce::String& path)
    {
        const juce::String trimmed = path.trim();
        if (trimmed.isEmpty())
            return;
        const juce::File dir (trimmed);
        if (dir.isDirectory())
            searchDirs.addIfNotAlreadyThere (dir.getFullPathName());
    };

    const juce::String currentPath = juce::SystemStats::getEnvironmentVariable ("PATH", "");
   #if JUCE_WINDOWS
    const juce::String pathSep = ";";
   #else
    const juce::String pathSep = ":";
   #endif

    {
        juce::StringArray pathTokens;
        pathTokens.addTokens (currentPath, pathSep, "\"");
        for (const auto& token : pathTokens)
            addSearchDir (token);
    }

    const juce::File home = juce::File::getSpecialLocation (juce::File::userHomeDirectory);

   #if JUCE_WINDOWS
    addSearchDir (juce::SystemStats::getEnvironmentVariable ("APPDATA", "") + "\\npm");
    addSearchDir (juce::SystemStats::getEnvironmentVariable ("LOCALAPPDATA", "") + "\\Programs");
    addSearchDir (juce::SystemStats::getEnvironmentVariable ("LOCALAPPDATA", "") + "\\Volta\\bin");
    addSearchDir (home.getChildFile (".local").getChildFile ("bin").getFullPathName());
    addSearchDir (home.getChildFile (".volta").getChildFile ("bin").getFullPathName());
   #else
    addSearchDir ("/opt/homebrew/bin");
    addSearchDir ("/usr/local/bin");
    addSearchDir ("/usr/bin");
    addSearchDir (home.getChildFile (".local/bin").getFullPathName());
    addSearchDir (home.getChildFile (".npm-global/bin").getFullPathName());
    addSearchDir (home.getChildFile (".volta/bin").getFullPathName());
    addSearchDir (home.getChildFile (".bun/bin").getFullPathName());

    const juce::File nvmVersionsDir = home.getChildFile (".nvm/versions/node");
    if (nvmVersionsDir.isDirectory())
    {
        auto nodeDirs = nvmVersionsDir.findChildFiles (juce::File::findDirectories, false);
        nodeDirs.sort();
        for (int i = nodeDirs.size() - 1; i >= 0; --i)
            addSearchDir (nodeDirs[i].getChildFile ("bin").getFullPathName());
    }
   #endif

    const juce::String augmentedPath = searchDirs.joinIntoString (pathSep);

    auto probeBinary = [&] (AiTuningContentComponent::LocalAgentKind kind,
                            const juce::String& displayName,
                            const juce::StringArray& candidateNames)
    {
        for (const auto& dirPath : searchDirs)
        {
            const juce::File dir (dirPath);
            for (const auto& binName : candidateNames)
            {
                const juce::File candidate = dir.getChildFile (binName);
                if (candidate.existsAsFile())
                {
                    AiTuningContentComponent::DetectedAgentCli cli;
                    cli.kind = kind;
                    cli.displayName = displayName + " (" + candidate.getFileName() + ")";
                    cli.executable = candidate;
                    cli.augmentedPath = augmentedPath;
                    found.push_back (std::move (cli));
                    return;
                }
            }
        }
    };

   #if JUCE_WINDOWS
    probeBinary (AiTuningContentComponent::LocalAgentKind::Codex, "Codex CLI", { "codex.cmd", "codex.exe" });
    probeBinary (AiTuningContentComponent::LocalAgentKind::Claude, "Claude Code", { "claude.cmd", "claude.exe" });
   #else
    probeBinary (AiTuningContentComponent::LocalAgentKind::Codex, "Codex CLI", { "codex" });
    probeBinary (AiTuningContentComponent::LocalAgentKind::Claude, "Claude Code", { "claude" });
   #endif

    return found;
}

bool hasKnownVoxRackPatchKey (const juce::DynamicObject* obj) noexcept
{
    if (obj == nullptr)
        return false;

    static constexpr const char* kKnownKeys[] = {
        "summary", "mixer", "vocal", "reverb", "delay", "ducker",
        "gate", "eq", "comp", "deEsser",
        "micGainDb", "micMonoToStereo", "micFaderDb", "micMute", "micSolo",
        "reverbSendDb", "delaySendDb", "bgmFaderDb", "bgmMute",
        "fxFaderDb", "fxMute", "monitorVolumeDb", "softwareMonitorEnabled",
        "streamVolumeDb", "streamLimiterEnabled", "streamLimiterCeilingDb"
    };

    for (const char* key : kKnownKeys)
    {
        if (obj->hasProperty (key))
            return true;
    }

    return false;
}

bool createPrivateEmptyFile (const juce::File& file)
{
    if (file == juce::File())
        return false;

   #if ! JUCE_WINDOWS
    const int fd = ::open (file.getFullPathName().toRawUTF8(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0)
        return false;
    ::close (fd);
    return true;
   #else
    return file.replaceWithData (nullptr, 0);
   #endif
}

bool writePrivateUtf8TempFile (const juce::File& file, const juce::String& content)
{
    if (file == juce::File())
        return false;

   #if ! JUCE_WINDOWS
    const int fd = ::open (file.getFullPathName().toRawUTF8(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0)
        return false;

    const std::string utf8 = content.toStdString();
    size_t offset = 0;
    while (offset < utf8.size())
    {
        const ssize_t written = ::write (fd, utf8.data() + offset, utf8.size() - offset);
        if (written < 0)
        {
            if (errno == EINTR)
                continue;
            ::close (fd);
            return false;
        }
        offset += static_cast<size_t> (written);
    }

    return ::close (fd) == 0;
   #else
    return file.replaceWithText (content, false, false, "\n");
   #endif
}

juce::String readFileHeadUtf8 (const juce::File& file, size_t maxBytes)
{
    if (file == juce::File() || ! file.existsAsFile() || maxBytes == 0)
        return {};

    juce::FileInputStream stream (file);
    if (! stream.openedOk())
        return {};

    std::string bytes;
    bytes.reserve (std::min<size_t> (maxBytes, 16384u));
    char buf[4096];

    while (bytes.size() < maxBytes)
    {
        const int toRead = static_cast<int> (std::min<size_t> (sizeof (buf), maxBytes - bytes.size()));
        const int n = stream.read (buf, toRead);
        if (n <= 0)
            break;
        bytes.append (buf, static_cast<size_t> (n));
    }

    size_t startOffset = 0;
    if (bytes.size() >= 3
        && static_cast<unsigned char> (bytes[0]) == 0xEFu
        && static_cast<unsigned char> (bytes[1]) == 0xBBu
        && static_cast<unsigned char> (bytes[2]) == 0xBFu)
    {
        startOffset = 3;
    }

    // Trim any incomplete trailing UTF-8 multibyte sequence if truncated at maxBytes
    if (bytes.size() == maxBytes && bytes.size() > startOffset)
    {
        size_t len = bytes.size();
        size_t cont = 0;
        while (len > startOffset && cont < 4 && (static_cast<unsigned char> (bytes[len - 1]) & 0xC0u) == 0x80u)
        {
            --len;
            ++cont;
        }
        if (len > startOffset)
        {
            const unsigned char lead = static_cast<unsigned char> (bytes[len - 1]);
            size_t expectedLen = 1;
            if ((lead & 0xE0u) == 0xC0u)      expectedLen = 2;
            else if ((lead & 0xF0u) == 0xE0u) expectedLen = 3;
            else if ((lead & 0xF8u) == 0xF0u) expectedLen = 4;

            if (expectedLen > 1 && (bytes.size() - (len - 1)) < expectedLen)
                bytes.resize (len - 1);
        }
    }

    if (bytes.size() <= startOffset)
        return {};

    return juce::String::fromUTF8 (bytes.data() + startOffset,
                                   static_cast<int> (bytes.size() - startOffset));
}

#if JUCE_WINDOWS
juce::String escapePowerShellSingleQuoted (const juce::String& text)
{
    return "'" + text.replace ("'", "''") + "'";
}

juce::String encodePowerShellUtf16Base64 (const juce::String& script)
{
    juce::MemoryOutputStream utf16Stream;
    const auto utf16 = script.toUTF16();
    const auto* ptr = utf16.getAddress();
    while (ptr != nullptr && *ptr != 0)
    {
        const uint16_t unit = static_cast<uint16_t> (*ptr);
        utf16Stream.writeByte (static_cast<char> (unit & 0xffu));
        utf16Stream.writeByte (static_cast<char> ((unit >> 8) & 0xffu));
        ++ptr;
    }
    return juce::Base64::toBase64 (utf16Stream.getData(), utf16Stream.getDataSize());
}
#endif

struct LocalAgentExecutionPlan
{
    juce::StringArray args;
    juce::File promptFile;
    juce::File stdoutFile;
    juce::File replyFile;
};

bool buildLocalAgentExecutionPlan (const AiTuningContentComponent::DetectedAgentCli& agent,
                                   const juce::String& prompt,
                                   const juce::File& codexOutputFile,
                                   LocalAgentExecutionPlan& outPlan,
                                   std::vector<juce::File>& outTempFiles,
                                   juce::String& outError)
{
    outPlan = LocalAgentExecutionPlan {};
    outError.clear();

    const juce::File tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory);
    const juce::String uniqueTag = juce::Uuid().toString();

    outPlan.promptFile = tempDir.getChildFile ("voxrack_prompt_" + uniqueTag + ".txt");
    outPlan.stdoutFile = tempDir.getChildFile ("voxrack_agent_out_" + uniqueTag + ".txt");
    outPlan.replyFile = codexOutputFile;

    outTempFiles.push_back (outPlan.promptFile);
    outTempFiles.push_back (outPlan.stdoutFile);
    if (outPlan.replyFile != juce::File())
        outTempFiles.push_back (outPlan.replyFile);

    if (! writePrivateUtf8TempFile (outPlan.promptFile, prompt)
        || ! createPrivateEmptyFile (outPlan.stdoutFile)
        || (outPlan.replyFile != juce::File() && ! createPrivateEmptyFile (outPlan.replyFile)))
    {
        outError = u8 ("无法创建临时文件以安全调用本机 Agent CLI。");
        return false;
    }

   #if JUCE_WINDOWS
    // Use UTF-16LE -EncodedCommand + stdin file pipe so neither CreateProcess, PowerShell,
    // nor cmd.exe (.cmd wrappers) ever parses prompt text or non-ASCII paths as shell syntax.
    juce::String psScript;
    psScript << "[Console]::InputEncoding = [System.Text.UTF8Encoding]::new($false)\n"
             << "[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)\n"
             << "$OutputEncoding = [System.Text.UTF8Encoding]::new($false)\n"
             << "$PSDefaultParameterValues['Out-File:Encoding'] = 'utf8'\n";
    if (agent.augmentedPath.isNotEmpty())
        psScript << "$env:PATH = " << escapePowerShellSingleQuoted (agent.augmentedPath) << " + ';' + $env:PATH\n";

    psScript << "$prompt = Get-Content -LiteralPath "
             << escapePowerShellSingleQuoted (outPlan.promptFile.getFullPathName())
             << " -Raw -Encoding UTF8\n"
             << "$cli = " << escapePowerShellSingleQuoted (agent.executable.getFullPathName()) << "\n"
             << "$out = " << escapePowerShellSingleQuoted (outPlan.stdoutFile.getFullPathName()) << "\n";

    if (agent.kind == AiTuningContentComponent::LocalAgentKind::Codex)
    {
        if (outPlan.replyFile != juce::File())
        {
            psScript << "$reply = " << escapePowerShellSingleQuoted (outPlan.replyFile.getFullPathName()) << "\n"
                     << "$prompt | & $cli exec --skip-git-repo-check --color never -o $reply - *> $out\n";
        }
        else
        {
            psScript << "$prompt | & $cli exec --skip-git-repo-check --color never - *> $out\n";
        }
    }
    else
    {
        psScript << "$prompt | & $cli -p --output-format text *> $out\n";
    }
    psScript << "exit $LASTEXITCODE\n";

    outPlan.args.add ("powershell.exe");
    outPlan.args.add ("-NoProfile");
    outPlan.args.add ("-NonInteractive");
    outPlan.args.add ("-ExecutionPolicy");
    outPlan.args.add ("Bypass");
    outPlan.args.add ("-EncodedCommand");
    outPlan.args.add (encodePowerShellUtf16Base64 (psScript));
    return true;
   #else
    outPlan.args.add ("/bin/sh");
    outPlan.args.add ("-c");

    if (agent.kind == AiTuningContentComponent::LocalAgentKind::Codex)
    {
        if (outPlan.replyFile != juce::File())
        {
            outPlan.args.add ("PATH=\"$5\"; export PATH; exec \"$1\" exec --skip-git-repo-check --color never -o \"$4\" - < \"$2\" > \"$3\" 2>&1");
            outPlan.args.add ("_");
            outPlan.args.add (agent.executable.getFullPathName());
            outPlan.args.add (outPlan.promptFile.getFullPathName());
            outPlan.args.add (outPlan.stdoutFile.getFullPathName());
            outPlan.args.add (outPlan.replyFile.getFullPathName());
            outPlan.args.add (agent.augmentedPath);
        }
        else
        {
            outPlan.args.add ("PATH=\"$4\"; export PATH; exec \"$1\" exec --skip-git-repo-check --color never - < \"$2\" > \"$3\" 2>&1");
            outPlan.args.add ("_");
            outPlan.args.add (agent.executable.getFullPathName());
            outPlan.args.add (outPlan.promptFile.getFullPathName());
            outPlan.args.add (outPlan.stdoutFile.getFullPathName());
            outPlan.args.add (agent.augmentedPath);
        }
    }
    else
    {
        outPlan.args.add ("PATH=\"$4\"; export PATH; exec \"$1\" -p --output-format text < \"$2\" > \"$3\" 2>&1");
        outPlan.args.add ("_");
        outPlan.args.add (agent.executable.getFullPathName());
        outPlan.args.add (outPlan.promptFile.getFullPathName());
        outPlan.args.add (outPlan.stdoutFile.getFullPathName());
        outPlan.args.add (agent.augmentedPath);
    }
    return true;
   #endif
}

void styleDarkTextEditor (juce::TextEditor& ed, const juce::String& placeholder)
{
    ed.setColour (juce::TextEditor::backgroundColourId, theme::kControlBg);
    ed.setColour (juce::TextEditor::textColourId, theme::kTextPrimary);
    ed.setColour (juce::TextEditor::outlineColourId, theme::kBorderLight);
    ed.setColour (juce::TextEditor::focusedOutlineColourId, theme::kAccentCyan);
    ed.setFont (VoxRackLookAndFeel::makeFont (12.0f, false));
    ed.setTextToShowWhenEmpty (placeholder, theme::kTextMuted);
}

void drawSectionCard (juce::Graphics& g, juce::Rectangle<int> bounds)
{
    const auto r = bounds.toFloat().reduced (0.5f);
    g.setColour (theme::kPanelSurface);
    g.fillRoundedRectangle (r, 8.0f);
    g.setColour (theme::kBorderLight.withAlpha (0.65f));
    g.drawRoundedRectangle (r, 8.0f, 1.0f);
}

} // namespace

// =============================================================================
// SpectrumMiniChart (7-band OLED bar visualizer)
// =============================================================================
class AiTuningContentComponent::SpectrumMiniChart final : public juce::Component
{
public:
    SpectrumMiniChart() = default;

    void setReport (const VoiceAnalysisReport& report, bool valid)
    {
        report_ = report;
        hasReport_ = valid && report.valid;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat().reduced (0.5f);

        juce::ColourGradient oledGrad (theme::kPanelElevated, bounds.getCentreX(), bounds.getY(),
                                       theme::kControlBg, bounds.getCentreX(), bounds.getBottom(), false);
        g.setGradientFill (oledGrad);
        g.fillRoundedRectangle (bounds, 7.0f);
        g.setColour (theme::kBorderLight.withAlpha (0.7f));
        g.drawRoundedRectangle (bounds, 7.0f, 1.0f);

        auto area = bounds.reduced (8.0f, 6.0f);
        auto labelArea = area.removeFromBottom (14.0f);
        area.removeFromBottom (2.0f);

        if (area.getHeight() < 16.0f || area.getWidth() < 40.0f)
            return;

        // Horizontal dB reference lines (-10, -20, -30 dB)
        for (float db : { -10.0f, -20.0f, -30.0f })
        {
            const float norm = std::clamp ((db + 42.0f) / 42.0f, 0.0f, 1.0f);
            const float y = area.getBottom() - norm * area.getHeight();
            g.setColour (theme::kBorder.withAlpha (0.45f));
            g.drawHorizontalLine (static_cast<int> (std::round (y)), area.getX(), area.getRight());
        }

        static constexpr std::array<const char*, 7> kBandNames {
            "Sub", "Low", "Mud", "Boxy", "Pres", "Sib", "Air"
        };

        const std::array<float, 7> bandValues {
            report_.subRumbleRelDb,
            report_.lowBodyRelDb,
            report_.mudRelDb,
            report_.boxyNasalRelDb,
            report_.presenceRelDb,
            report_.sibilanceRelDb,
            report_.airRelDb
        };

        const float slotW = area.getWidth() / 7.0f;
        const float barW = std::clamp (slotW * 0.56f, 10.0f, 24.0f);

        g.setFont (VoxRackLookAndFeel::makeFont (9.5f, false));

        for (int i = 0; i < 7; ++i)
        {
            const float cx = area.getX() + (static_cast<float> (i) + 0.5f) * slotW;
            const auto slotLabelRect = juce::Rectangle<int> (
                static_cast<int> (std::round (cx - slotW * 0.5f)),
                static_cast<int> (std::round (labelArea.getY())),
                static_cast<int> (std::round (slotW)),
                static_cast<int> (std::round (labelArea.getHeight())));

            g.setColour (hasReport_ ? theme::kTextSecondary : theme::kTextMuted);
            g.drawText (kBandNames[static_cast<size_t> (i)], slotLabelRect, juce::Justification::centred, false);

            if (! hasReport_)
            {
                const float idleH = area.getHeight() * 0.14f;
                const auto idleRect = juce::Rectangle<float> (cx - barW * 0.5f, area.getBottom() - idleH, barW, idleH);
                g.setColour (theme::kBorderLight.withAlpha (0.28f));
                g.fillRoundedRectangle (idleRect, 2.5f);
                continue;
            }

            const float valDb = bandValues[static_cast<size_t> (i)];
            const float norm = std::clamp ((valDb + 42.0f) / 42.0f, 0.08f, 1.0f);
            const float barH = std::max (4.0f, norm * (area.getHeight() - 12.0f));
            const auto barRect = juce::Rectangle<float> (cx - barW * 0.5f, area.getBottom() - barH, barW, barH);

            juce::Colour topCol = theme::kAccentCyan;
            juce::Colour botCol = theme::kAccentViolet.withAlpha (0.75f);

            if (i == 2 && report_.detectedIssues.contains ("low_mud_buildup"))
            {
                topCol = theme::kWarningAmber;
                botCol = theme::kWarningAmber.darker (0.45f);
            }
            else if (i == 3 && report_.detectedIssues.contains ("boxy_midrange"))
            {
                topCol = theme::kWarningAmber;
                botCol = theme::kWarningAmber.darker (0.45f);
            }
            else if (i == 4 && report_.detectedIssues.contains ("dull_presence"))
            {
                topCol = theme::kTextSecondary;
                botCol = theme::kBorderLight;
            }
            else if (i == 5 && report_.detectedIssues.contains ("harsh_sibilance"))
            {
                topCol = theme::kRecordCrimson;
                botCol = theme::kWarningAmber.darker (0.35f);
            }

            g.setColour (topCol.withAlpha (0.16f));
            g.fillRoundedRectangle (barRect.expanded (1.5f, 1.0f), 3.0f);

            juce::ColourGradient barGrad (topCol, barRect.getX(), barRect.getY(),
                                          botCol, barRect.getX(), barRect.getBottom(), false);
            g.setGradientFill (barGrad);
            g.fillRoundedRectangle (barRect, 2.5f);

            g.setColour (topCol.brighter (0.35f));
            g.fillRect (barRect.getX(), barRect.getY(), barRect.getWidth(), 2.0f);

            // Numeric dB tag above bar
            g.setColour (theme::kTextMuted);
            g.setFont (VoxRackLookAndFeel::makeFont (8.5f, false));
            const juce::String dbStr = (valDb <= -59.5f)
                                           ? juce::String ("-")
                                           : juce::String (static_cast<int> (std::round (valDb)));
            g.drawText (dbStr,
                        static_cast<int> (std::round (cx - slotW * 0.5f)),
                        static_cast<int> (std::round (barRect.getY() - 11.0f)),
                        static_cast<int> (std::round (slotW)),
                        11,
                        juce::Justification::centred,
                        false);
            g.setFont (VoxRackLookAndFeel::makeFont (9.5f, false));
        }

        if (! hasReport_)
        {
            g.setColour (theme::kTextMuted);
            g.setFont (VoxRackLookAndFeel::makeFont (10.5f, false));
            g.drawFittedText (u8 ("等待 5 秒试音频谱数据"), area.toNearestInt(), juce::Justification::centred, 2);
        }
    }

private:
    VoiceAnalysisReport report_ {};
    bool hasReport_ = false;
};

// =============================================================================
// CaptureProgressBar
// =============================================================================
class AiTuningContentComponent::CaptureProgressBar final : public juce::Component
{
public:
    void setState (bool capturing, float progress, double remainingSeconds, bool hasValidReport)
    {
        capturing_ = capturing;
        progress_ = std::clamp (progress, 0.0f, 1.0f);
        remainingSeconds_ = std::max (0.0, remainingSeconds);
        hasValidReport_ = hasValidReport;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (theme::kControlBg);
        g.fillRoundedRectangle (r, 5.0f);
        g.setColour (theme::kBorderLight.withAlpha (0.65f));
        g.drawRoundedRectangle (r, 5.0f, 1.0f);

        if (capturing_)
        {
            const auto inner = r.reduced (2.0f);
            const float fillW = std::max (6.0f, inner.getWidth() * progress_);
            const auto fillRect = inner.withWidth (std::min (inner.getWidth(), fillW));
            juce::ColourGradient grad (theme::kAccentCyan, fillRect.getX(), fillRect.getY(),
                                       theme::kAccentViolet, fillRect.getRight(), fillRect.getY(), false);
            g.setGradientFill (grad);
            g.fillRoundedRectangle (fillRect, 3.5f);

            g.setColour (theme::kTextPrimary);
            g.setFont (VoxRackLookAndFeel::makeFont (11.0f, true));
            const juce::String txt = u8 ("正在采集干声... ") + juce::String (remainingSeconds_, 1) + "s";
            g.drawText (txt, getLocalBounds(), juce::Justification::centred, false);
        }
        else if (hasValidReport_)
        {
            g.setColour (theme::kSuccessGreen.withAlpha (0.14f));
            g.fillRoundedRectangle (r.reduced (2.0f), 3.5f);
            g.setColour (theme::kSuccessGreen);
            g.setFont (VoxRackLookAndFeel::makeFont (11.0f, true));
            g.drawText (u8 ("✓ 干声听诊已完成"), getLocalBounds(), juce::Justification::centred, false);
        }
        else
        {
            g.setColour (theme::kTextMuted);
            g.setFont (VoxRackLookAndFeel::makeFont (11.0f, false));
            g.drawText (u8 ("等待采集干声（默认 5 秒）"), getLocalBounds(), juce::Justification::centred, false);
        }
    }

private:
    bool capturing_ = false;
    float progress_ = 0.0f;
    double remainingSeconds_ = 0.0;
    bool hasValidReport_ = false;
};

// =============================================================================
// DoubaoTab (Tab 1: 豆包 / 对话 AI · 免配置)
// =============================================================================
class AiTuningContentComponent::DoubaoTab final : public juce::Component
{
public:
    DoubaoTab (std::function<void()> onCopyPrompt,
               std::function<void()> onApplyPatch,
               std::function<void()> onPasteClipboard)
    {
        copyPromptButton_.setColour (juce::TextButton::buttonColourId, theme::kPanelElevated);
        copyPromptButton_.setColour (juce::TextButton::textColourOffId, theme::kAccentCyan);
        copyPromptButton_.onClick = std::move (onCopyPrompt);
        addAndMakeVisible (copyPromptButton_);

        applyPatchButton_.setColour (juce::TextButton::buttonColourId, theme::kAccentCyan);
        applyPatchButton_.setColour (juce::TextButton::textColourOffId, theme::kControlBg);
        applyPatchButton_.onClick = std::move (onApplyPatch);
        addAndMakeVisible (applyPatchButton_);

        pasteClipboardButton_.setColour (juce::TextButton::buttonColourId, theme::kPanelElevated);
        pasteClipboardButton_.setColour (juce::TextButton::textColourOffId, theme::kTextSecondary);
        pasteClipboardButton_.onClick = std::move (onPasteClipboard);
        addAndMakeVisible (pasteClipboardButton_);

        patchEditor_.setMultiLine (true, true);
        patchEditor_.setReturnKeyStartsNewLine (true);
        patchEditor_.setScrollbarsShown (true);
        styleDarkTextEditor (
            patchEditor_,
            u8 ("第 1 步复制提示词发送给豆包 / DeepSeek / ChatGPT 等任意对话 AI；\n"
                "第 2 步复制 AI 的整段回复（支持夹带中文说明和 ```json``` 代码块），直接点击上方「✨ 2. 一键应用豆包回复」即可生效。"));
        addAndMakeVisible (patchEditor_);

        summaryLabel_.setFont (VoxRackLookAndFeel::makeFont (11.5f, false));
        summaryLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
        summaryLabel_.setJustificationType (juce::Justification::topLeft);
        summaryLabel_.setText (u8 ("等待接收 AI 调音回复（所有参数会自动做防爆音安全限幅，并保留调整前原声快照）。"),
                               juce::dontSendNotification);
        addAndMakeVisible (summaryLabel_);
    }

    juce::TextEditor& getEditor() noexcept { return patchEditor_; }

    void setSummaryMessage (const juce::String& text, juce::Colour colour)
    {
        summaryLabel_.setText (text, juce::dontSendNotification);
        summaryLabel_.setColour (juce::Label::textColourId, colour);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::kBackground);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (10, 8);

        auto topRow = area.removeFromTop (28);
        pasteClipboardButton_.setBounds (topRow.removeFromRight (116));
        topRow.removeFromRight (8);

        const int remainingW = topRow.getWidth() - 8;
        const int leftW = remainingW / 2;
        copyPromptButton_.setBounds (topRow.removeFromLeft (leftW));
        topRow.removeFromLeft (8);
        applyPatchButton_.setBounds (topRow);

        area.removeFromTop (6);
        auto bottomSummary = area.removeFromBottom (44);
        area.removeFromBottom (6);

        patchEditor_.setBounds (area);
        summaryLabel_.setBounds (bottomSummary);
    }

private:
    juce::TextButton copyPromptButton_ { u8 ("📋 1. 复制诊断提示词（粘贴给豆包）") };
    juce::TextButton applyPatchButton_ { u8 ("✨ 2. 一键应用豆包回复（剪贴板/输入框）") };
    juce::TextButton pasteClipboardButton_ { u8 ("📋 贴入剪贴板") };
    juce::TextEditor patchEditor_;
    juce::Label summaryLabel_;
};

// =============================================================================
// LocalAgentTab (Tab 2: Antigravity / Codex / MCP 本地直连)
// =============================================================================
class AiTuningContentComponent::LocalAgentTab final : public juce::Component
{
public:
    LocalAgentTab (std::function<void()> onInstallSkill,
                   std::function<void()> onCopyWake,
                   std::function<void()> onCopyMcp,
                   std::function<void()> onRunOrCancelAgent)
    {
        serverStatusLabel_.setFont (VoxRackLookAndFeel::makeFont (11.5f, true));
        serverStatusLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
        serverStatusLabel_.setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (serverStatusLabel_);

        detectedCliLabel_.setFont (VoxRackLookAndFeel::makeFont (11.5f, false));
        detectedCliLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
        detectedCliLabel_.setJustificationType (juce::Justification::centredRight);
        addAndMakeVisible (detectedCliLabel_);

        installSkillButton_.setColour (juce::TextButton::buttonColourId, theme::kPanelElevated);
        installSkillButton_.setColour (juce::TextButton::textColourOffId, theme::kAccentCyan);
        installSkillButton_.onClick = std::move (onInstallSkill);
        addAndMakeVisible (installSkillButton_);

        copyWakeButton_.setColour (juce::TextButton::buttonColourId, theme::kPanelElevated);
        copyWakeButton_.onClick = std::move (onCopyWake);
        addAndMakeVisible (copyWakeButton_);

        copyMcpButton_.setColour (juce::TextButton::buttonColourId, theme::kPanelElevated);
        copyMcpButton_.onClick = std::move (onCopyMcp);
        addAndMakeVisible (copyMcpButton_);

        agentSelector_.setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (agentSelector_);

        autoTuneButton_.setColour (juce::TextButton::buttonColourId, theme::kAccentViolet);
        autoTuneButton_.setColour (juce::TextButton::textColourOffId, theme::kControlBg);
        autoTuneButton_.onClick = std::move (onRunOrCancelAgent);
        addAndMakeVisible (autoTuneButton_);

        agentRunStatusLabel_.setFont (VoxRackLookAndFeel::makeFont (11.5f, false));
        agentRunStatusLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
        agentRunStatusLabel_.setJustificationType (juce::Justification::centredLeft);
        agentRunStatusLabel_.setMinimumHorizontalScale (0.75f);
        addAndMakeVisible (agentRunStatusLabel_);

        logEditor_.setMultiLine (true, true);
        logEditor_.setReadOnly (true);
        logEditor_.setScrollbarsShown (true);
        styleDarkTextEditor (
            logEditor_,
            u8 ("点击「⚡ 一键安装调音师 Skill」后，即可在 Antigravity / Codex / Claude 中直接用自然语言指挥 VoxRack 边听边调。"));
        addAndMakeVisible (logEditor_);
    }

    void setServerStatus (bool running, int port)
    {
        if (running && port > 0)
        {
            serverStatusLabel_.setText (u8 ("● 本地服务 127.0.0.1:") + juce::String (port) + u8 (" · 已就绪"),
                                        juce::dontSendNotification);
            serverStatusLabel_.setColour (juce::Label::textColourId, theme::kSuccessGreen);
        }
        else
        {
            serverStatusLabel_.setText (u8 ("● 本地控制服务未启动"), juce::dontSendNotification);
            serverStatusLabel_.setColour (juce::Label::textColourId, theme::kRecordCrimson);
        }
    }

    void setDetectedAgents (const std::vector<DetectedAgentCli>& agents)
    {
        agentSelector_.clear (juce::dontSendNotification);
        if (agents.empty())
        {
            agentSelector_.addItem (u8 ("未检测到 CLI"), 1);
            agentSelector_.setSelectedId (1, juce::dontSendNotification);
            agentSelector_.setEnabled (false);
            autoTuneButton_.setEnabled (false);
            detectedCliLabel_.setText (u8 ("本机 PATH 未检测到 codex / claude"), juce::dontSendNotification);
            detectedCliLabel_.setColour (juce::Label::textColourId, theme::kTextMuted);
            agentRunStatusLabel_.setText (u8 ("仍可使用上方 Skill + 唤醒口令或 MCP"), juce::dontSendNotification);
            return;
        }

        juce::StringArray names;
        for (size_t i = 0; i < agents.size(); ++i)
        {
            agentSelector_.addItem (agents[i].displayName, static_cast<int> (i) + 1);
            names.add (agents[i].executable.getFileName());
        }
        agentSelector_.setSelectedId (1, juce::dontSendNotification);
        agentSelector_.setEnabled (true);
        autoTuneButton_.setEnabled (true);
        detectedCliLabel_.setText (u8 ("已检测到 CLI: ") + names.joinIntoString (", "), juce::dontSendNotification);
        detectedCliLabel_.setColour (juce::Label::textColourId, theme::kAccentCyan);
        agentRunStatusLabel_.setText (u8 ("可直接后台调用本机 Agent 生成并应用补丁"), juce::dontSendNotification);
    }

    int getSelectedAgentIndex() const noexcept
    {
        const int id = agentSelector_.getSelectedId();
        return id > 0 ? (id - 1) : 0;
    }

    void setAgentRunningState (bool running, bool hasAgents, const juce::String& statusMsg, juce::Colour statusCol)
    {
        agentSelector_.setEnabled (! running && hasAgents);
        autoTuneButton_.setEnabled (running || hasAgents);
        if (running)
        {
            autoTuneButton_.setButtonText (u8 ("⏹ 取消运行"));
            autoTuneButton_.setColour (juce::TextButton::buttonColourId, theme::kRecordCrimson);
            autoTuneButton_.setColour (juce::TextButton::textColourOffId, juce::Colours::white);
        }
        else
        {
            autoTuneButton_.setButtonText (u8 ("🤖 调用本机 Agent 自动调音"));
            autoTuneButton_.setColour (juce::TextButton::buttonColourId, theme::kAccentViolet);
            autoTuneButton_.setColour (juce::TextButton::textColourOffId, theme::kControlBg);
        }

        agentRunStatusLabel_.setText (statusMsg, juce::dontSendNotification);
        agentRunStatusLabel_.setColour (juce::Label::textColourId, statusCol);
    }

    void setLogText (const juce::String& text)
    {
        logEditor_.setText (text, false);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::kBackground);

        if (! agentRowBounds_.isEmpty())
        {
            const auto r = agentRowBounds_.toFloat();
            g.setColour (theme::kPanelSurface);
            g.fillRoundedRectangle (r, 6.0f);
            g.setColour (theme::kBorderLight.withAlpha (0.55f));
            g.drawRoundedRectangle (r, 6.0f, 1.0f);
        }
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (10, 8);

        auto statusRow = area.removeFromTop (22);
        const int halfW = statusRow.getWidth() / 2;
        serverStatusLabel_.setBounds (statusRow.removeFromLeft (halfW));
        detectedCliLabel_.setBounds (statusRow);

        area.removeFromTop (6);
        auto btnRow = area.removeFromTop (28);
        copyMcpButton_.setBounds (btnRow.removeFromRight (146));
        btnRow.removeFromRight (6);
        copyWakeButton_.setBounds (btnRow.removeFromRight (126));
        btnRow.removeFromRight (6);
        installSkillButton_.setBounds (btnRow);

        area.removeFromTop (8);
        agentRowBounds_ = area.removeFromTop (36);
        auto agentInner = agentRowBounds_.reduced (6, 4);
        agentSelector_.setBounds (agentInner.removeFromLeft (148));
        agentInner.removeFromLeft (8);
        autoTuneButton_.setBounds (agentInner.removeFromLeft (204));
        agentInner.removeFromLeft (8);
        agentRunStatusLabel_.setBounds (agentInner);

        area.removeFromTop (8);
        logEditor_.setBounds (area);
    }

private:
    juce::Label serverStatusLabel_;
    juce::Label detectedCliLabel_;

    juce::TextButton installSkillButton_ { u8 ("⚡ 一键安装调音师 Skill (Antigravity / Codex / Claude)") };
    juce::TextButton copyWakeButton_ { u8 ("📋 复制唤醒口令") };
    juce::TextButton copyMcpButton_ { u8 ("📋 复制 MCP 配置 JSON") };

    juce::Rectangle<int> agentRowBounds_;
    juce::ComboBox agentSelector_;
    juce::TextButton autoTuneButton_ { u8 ("🤖 调用本机 Agent 自动调音") };
    juce::Label agentRunStatusLabel_;

    juce::TextEditor logEditor_;
};

// =============================================================================
// AgentWorkerThread (background ChildProcess runner with race-free kill/join)
// =============================================================================
class AiTuningContentComponent::AgentWorkerThread final : public juce::Thread
{
public:
    static constexpr double kAgentTimeoutMs = 90000.0;
    static constexpr size_t kMaxOutputBytes = 256 * 1024;

    AgentWorkerThread (std::shared_ptr<juce::Component::SafePointer<AiTuningContentComponent>> uiTarget,
                       uint64_t requestId,
                       DetectedAgentCli agent,
                       juce::String prompt,
                       juce::File codexOutputFile)
        : juce::Thread ("VoxRackLocalAgentWorker"),
          uiTarget_ (std::move (uiTarget)),
          requestId_ (requestId),
          agent_ (std::move (agent)),
          prompt_ (std::move (prompt)),
          codexOutputFile_ (std::move (codexOutputFile))
    {
    }

    ~AgentWorkerThread() override
    {
        cancelAndStop();
    }

    void cancelAndStop()
    {
        cancelled_.store (true, std::memory_order_release);
        signalThreadShouldExit();

        if (isThreadRunning())
            stopThread (2000);
    }

    void run() override
    {
        struct TempFilesCleanup
        {
            std::vector<juce::File> files;
            ~TempFilesCleanup()
            {
                for (const auto& f : files)
                {
                    if (f != juce::File() && f.existsAsFile())
                        f.deleteFile();
                }
            }
        } tempCleanup;

        if (cancelled_.load (std::memory_order_acquire) || threadShouldExit())
            return;

        LocalAgentExecutionPlan plan;
        juce::String planError;
        if (! buildLocalAgentExecutionPlan (agent_, prompt_, codexOutputFile_,
                                            plan, tempCleanup.files, planError))
        {
            dispatchResult (false, -1, {}, planError);
            return;
        }

        if (cancelled_.load (std::memory_order_acquire) || threadShouldExit())
            return;

        // Zero pipes opened (streamFlags = 0) so output never deadlocks on pipe buffer
        // or hangs wait/cancel on grandchild inherited FDs.
        juce::ChildProcess localProcess;
        if (! localProcess.start (plan.args, 0))
        {
            dispatchResult (false, -1, {}, u8 ("无法启动本机 Agent CLI 进程，请检查可执行权限与 PATH。"));
            return;
        }

        const double startMs = juce::Time::getMillisecondCounterHiRes();

        while (localProcess.isRunning())
        {
            if (cancelled_.load (std::memory_order_acquire) || threadShouldExit())
            {
                localProcess.kill();
                return;
            }

            if ((juce::Time::getMillisecondCounterHiRes() - startMs) >= kAgentTimeoutMs)
            {
                localProcess.kill();
                dispatchResult (false, -1, {}, u8 ("本机 Agent 响应超时（>90s），已安全终止。"));
                return;
            }

            juce::Thread::sleep (25);
        }

        if (cancelled_.load (std::memory_order_acquire) || threadShouldExit())
            return;

        const int exitCode = static_cast<int> (localProcess.getExitCode());
        const juce::String rawStreamOutput = readFileHeadUtf8 (plan.stdoutFile, kMaxOutputBytes);

        juce::String finalOutput = rawStreamOutput;
        if (plan.replyFile != juce::File() && plan.replyFile.existsAsFile())
        {
            const juce::String fileText = readFileHeadUtf8 (plan.replyFile, kMaxOutputBytes).trim();
            if (fileText.isNotEmpty())
                finalOutput = fileText;
        }

        const bool ok = (exitCode == 0) && finalOutput.trim().isNotEmpty();
        juce::String errMsg;
        if (! ok)
        {
            errMsg = (exitCode != 0)
                         ? (u8 ("Agent CLI 退出码 ") + juce::String (exitCode)
                            + (rawStreamOutput.trim().isNotEmpty()
                                   ? (u8 ("：") + rawStreamOutput.trim().substring (0, 300))
                                   : juce::String()))
                         : u8 ("Agent CLI 未返回有效输出。");
        }

        dispatchResult (ok, exitCode, finalOutput, errMsg);
    }

private:
    void dispatchResult (bool ok, int exitCode, const juce::String& output, const juce::String& startErr)
    {
        if (cancelled_.load (std::memory_order_acquire) || threadShouldExit())
            return;

        auto target = uiTarget_;
        const uint64_t reqId = requestId_;
        juce::MessageManager::callAsync ([target, reqId, ok, exitCode, output, startErr]
        {
            if (target != nullptr && *target != nullptr)
                (*target)->onAgentWorkerFinished (reqId, ok, exitCode, output, startErr);
        });
    }

    std::shared_ptr<juce::Component::SafePointer<AiTuningContentComponent>> uiTarget_;
    uint64_t requestId_ = 0;
    DetectedAgentCli agent_;
    juce::String prompt_;
    juce::File codexOutputFile_;

    std::atomic<bool> cancelled_ { false };
};

// =============================================================================
// AiTuningContentComponent
// =============================================================================
AiTuningContentComponent::AiTuningContentComponent (
    VoxRackEngine& engine,
    AgentTuningSession& tuningSession,
    LocalControlServer& controlServer,
    std::function<void()> onEngineStateChanged,
    std::function<void (const juce::String& suggestedSceneName)> onSaveAsSceneRequested,
    std::function<void (const juce::String& message, bool isError)> onStatusMessage)
    : engine_ (engine),
      tuningSession_ (tuningSession),
      controlServer_ (controlServer),
      onEngineStateChanged_ (std::move (onEngineStateChanged)),
      onSaveAsSceneRequested_ (std::move (onSaveAsSceneRequested)),
      onStatusMessage_ (std::move (onStatusMessage)),
      goalChipTitles_ {
          u8 ("清晰直播聊天"),
          u8 ("温暖磁性播客"),
          u8 ("通透流行唱歌"),
          u8 ("高音防爆清唱")
      }
{
    // Step 1: 5s dry-voice analysis
    step1TitleLabel_.setText (u8 ("步骤 1 · 5 秒干声声学听诊"), juce::dontSendNotification);
    step1TitleLabel_.setFont (VoxRackLookAndFeel::makeFont (13.0f, true));
    step1TitleLabel_.setColour (juce::Label::textColourId, theme::kAccentCyan);
    addAndMakeVisible (step1TitleLabel_);

    startCaptureButton_.setButtonText (u8 ("🎙 开始 5 秒试音"));
    startCaptureButton_.setColour (juce::TextButton::buttonColourId, theme::kAccentCyan);
    startCaptureButton_.setColour (juce::TextButton::textColourOffId, theme::kControlBg);
    startCaptureButton_.onClick = [this] { handleStartOrCancelCapture(); };
    addAndMakeVisible (startCaptureButton_);

    captureProgressBar_ = std::make_unique<CaptureProgressBar>();
    addAndMakeVisible (*captureProgressBar_);

    spectrumChart_ = std::make_unique<SpectrumMiniChart>();
    addAndMakeVisible (*spectrumChart_);

    metricsReadoutLabel_.setFont (VoxRackLookAndFeel::makeFont (11.5f, true));
    metricsReadoutLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
    metricsReadoutLabel_.setMinimumHorizontalScale (0.72f);
    metricsReadoutLabel_.setText (u8 ("底噪: -- dB  ·  人声: -- dB  ·  峰值: -- dB  ·  动态: -- dB"),
                                  juce::dontSendNotification);
    addAndMakeVisible (metricsReadoutLabel_);

    diagnosisSummaryLabel_.setFont (VoxRackLookAndFeel::makeFont (11.5f, false));
    diagnosisSummaryLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
    diagnosisSummaryLabel_.setJustificationType (juce::Justification::topLeft);
    diagnosisSummaryLabel_.setText (
        u8 ("点击右上「🎙 开始 5 秒试音」，靠近麦克风正常说话或清唱两句；声学分析 100% 在本地 C++ 引擎完成，不会上传任何音频。"),
        juce::dontSendNotification);
    addAndMakeVisible (diagnosisSummaryLabel_);

    // Step 2: Target style
    step2TitleLabel_.setText (u8 ("步骤 2 · 目标风格"), juce::dontSendNotification);
    step2TitleLabel_.setFont (VoxRackLookAndFeel::makeFont (13.0f, true));
    step2TitleLabel_.setColour (juce::Label::textColourId, theme::kAccentCyan);
    addAndMakeVisible (step2TitleLabel_);

    for (int i = 0; i < 4; ++i)
    {
        auto btn = std::make_unique<juce::TextButton> (goalChipTitles_[static_cast<size_t> (i)]);
        btn->setClickingTogglesState (false);
        btn->onClick = [this, i] { selectGoalChip (i); };
        addAndMakeVisible (*btn);
        goalChipButtons_[static_cast<size_t> (i)] = std::move (btn);
    }
    updateGoalChipStyles();

    customGoalLabel_.setText (u8 ("补充描述:"), juce::dontSendNotification);
    customGoalLabel_.setFont (VoxRackLookAndFeel::makeFont (11.5f, false));
    customGoalLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
    addAndMakeVisible (customGoalLabel_);

    styleDarkTextEditor (customGoalEditor_, u8 ("可选：补充描述想要的声音质感，如“再亮一点、减少鼻音、混响小一些”"));
    addAndMakeVisible (customGoalEditor_);

    // Step 3: Dual-mode Tabs
    auto doubao = std::make_unique<DoubaoTab> (
        [this] { handleCopyPrompt(); },
        [this] { handleApplyDoubaoPatch(); },
        [this] { handlePasteClipboardToEditor(); });
    doubaoTab_ = doubao.get();

    auto localAgent = std::make_unique<LocalAgentTab> (
        [this] { handleInstallSkill(); },
        [this] { handleCopyWakeCommand(); },
        [this] { handleCopyMcpConfig(); },
        [this] { handleRunOrCancelLocalAgent(); });
    localAgentTab_ = localAgent.get();

    tabs_.setTabBarDepth (30);
    tabs_.addTab (u8 ("豆包 / 对话 AI · 免配置"), theme::kBackground, doubao.release(), true);
    tabs_.addTab (u8 ("Antigravity / Codex / MCP 本地直连"), theme::kBackground, localAgent.release(), true);
    addAndMakeVisible (tabs_);

    detectedAgents_ = detectLocalAgentClis();
    localAgentTab_->setDetectedAgents (detectedAgents_);

    // Bottom Safety Bar
    abToggleButton_.onClick = [this] { handleToggleAb(); };
    addAndMakeVisible (abToggleButton_);

    undoButton_.setButtonText (u8 ("↩ 撤回修改"));
    undoButton_.onClick = [this] { handleUndo(); };
    addAndMakeVisible (undoButton_);

    bottomStatusLabel_.setFont (VoxRackLookAndFeel::makeFont (11.5f, false));
    bottomStatusLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
    bottomStatusLabel_.setJustificationType (juce::Justification::centredLeft);
    bottomStatusLabel_.setMinimumHorizontalScale (0.75f);
    addAndMakeVisible (bottomStatusLabel_);

    saveSceneButton_.setButtonText (u8 ("💾 保存为新场景"));
    saveSceneButton_.setColour (juce::TextButton::buttonColourId, theme::kAccentEmerald);
    saveSceneButton_.setColour (juce::TextButton::textColourOffId, theme::kControlBg);
    saveSceneButton_.onClick = [this]
    {
        if (onSaveAsSceneRequested_)
            onSaveAsSceneRequested_ (buildSuggestedSceneName());
    };
    addAndMakeVisible (saveSceneButton_);

    syncFromSession();
    setSize (720, 600);
}

AiTuningContentComponent::~AiTuningContentComponent()
{
    cancelActiveOperations();
}

void AiTuningContentComponent::cancelActiveOperations()
{
    stopTimer();

    if (capturing_)
    {
        if (dialogInitiatedCapture_)
            engine_.getVoiceAnalyzer().cancelCapture (VoiceAnalyzer::Owner::desktop);

        capturing_ = false;
        dialogInitiatedCapture_ = false;
        startCaptureButton_.setEnabled (true);
        startCaptureButton_.setButtonText (u8 ("🎙 开始 5 秒试音"));
        if (captureProgressBar_ != nullptr)
            captureProgressBar_->setState (false, 0.0f, 0.0, hasReport_);
    }

    cancelAgentRun();
}

void AiTuningContentComponent::syncFromSession (bool fromExternalMutation)
{
    if (localAgentTab_ != nullptr)
        localAgentTab_->setServerStatus (controlServer_.isRunning(), controlServer_.getBoundPort());

    auto& analyzer = engine_.getVoiceAnalyzer();
    if (! capturing_)
    {
        if (analyzer.isCapturing())
        {
            // External CLI/MCP capture is running: observe progress only, never hijack or finalize it.
            capturing_ = true;
            dialogInitiatedCapture_ = false;
            captureStartMs_ = juce::Time::getMillisecondCounterHiRes();
            lastProgressAdvanceMs_ = captureStartMs_;
            lastSeenProgress_ = analyzer.getCaptureProgress();
            startCaptureButton_.setEnabled (false);
            startCaptureButton_.setButtonText (u8 ("外部试音中..."));
            captureProgressBar_->setState (true, lastSeenProgress_, 5.0 * (1.0 - static_cast<double> (lastSeenProgress_)), hasReport_);
            updateTimerState();
        }
        else
        {
            const auto latest = analyzer.getLatestReport();
            if (latest.valid)
                applyAnalysisReport (latest);
        }
    }

    syncBottomSafetyBar();

    if (fromExternalMutation && doubaoTab_ != nullptr)
    {
        if (tuningSession_.hasHistory())
        {
            const juce::String summary = tuningSession_.getLastSummary();
            doubaoTab_->setSummaryMessage (
                summary.isNotEmpty() ? (u8 ("✓ 外部 CLI / MCP 已应用调音：") + summary)
                                     : u8 ("✓ 外部 CLI / MCP 已应用调音补丁"),
                theme::kSuccessGreen);
        }
        else
        {
            doubaoTab_->setSummaryMessage (
                u8 ("外部 CLI / MCP 已更新机架参数或撤回修改。"),
                theme::kTextSecondary);
        }
    }
}

void AiTuningContentComponent::updateTimerState()
{
    if (capturing_ || isAgentRunning_)
        startTimerHz (20);
    else
        stopTimer();
}

void AiTuningContentComponent::timerCallback()
{
    const double nowMs = juce::Time::getMillisecondCounterHiRes();

    if (capturing_)
    {
        auto& analyzer = engine_.getVoiceAnalyzer();

        if (dialogInitiatedCapture_)
        {
            VoiceAnalysisReport report;
            if (analyzer.pollAndFinalizeIfComplete (report))
            {
                capturing_ = false;
                dialogInitiatedCapture_ = false;
                startCaptureButton_.setEnabled (true);
                startCaptureButton_.setButtonText (u8 ("🎙 开始 5 秒试音"));
                applyAnalysisReport (report);
            }
            else if (! analyzer.ownsCapture (VoiceAnalyzer::Owner::desktop))
            {
                capturing_ = false;
                dialogInitiatedCapture_ = false;
                startCaptureButton_.setEnabled (true);
                startCaptureButton_.setButtonText (u8 ("🎙 开始 5 秒试音"));
                const auto latest = analyzer.getLatestReport();
                if (latest.valid)
                    applyAnalysisReport (latest);
                else
                    captureProgressBar_->setState (false, 0.0f, 0.0, hasReport_);
            }
            else
            {
                const float prog = analyzer.getCaptureProgress();
                if (prog > lastSeenProgress_ + 0.001f)
                {
                    lastSeenProgress_ = prog;
                    lastProgressAdvanceMs_ = nowMs;
                }

                if ((prog <= 0.001f && (nowMs - captureStartMs_) > 2500.0)
                    || ((nowMs - captureStartMs_) > 8500.0)
                    || (prog > 0.001f && (nowMs - lastProgressAdvanceMs_) > 3000.0))
                {
                    analyzer.cancelCapture (VoiceAnalyzer::Owner::desktop);
                    capturing_ = false;
                    dialogInitiatedCapture_ = false;
                    startCaptureButton_.setEnabled (true);
                    startCaptureButton_.setButtonText (u8 ("🎙 开始 5 秒试音"));
                    captureProgressBar_->setState (false, 0.0f, 0.0, hasReport_);
                    diagnosisSummaryLabel_.setText (
                        u8 ("未收到麦克风音频流：请点击主界面右上角「⚙ 设置」检查音频输入设备与系统麦克风权限。"),
                        juce::dontSendNotification);
                    diagnosisSummaryLabel_.setColour (juce::Label::textColourId, theme::kWarningAmber);
                }
                else
                {
                    const double remaining = std::max (0.0, 5.0 * (1.0 - static_cast<double> (prog)));
                    captureProgressBar_->setState (true, prog, remaining, hasReport_);
                }
            }
        }
        else
        {
            // Observing external CLI/MCP capture: never call pollAndFinalizeIfComplete() or cancelCapture().
            if (analyzer.isCapturing())
            {
                const float prog = analyzer.getCaptureProgress();
                const double remaining = std::max (0.0, 5.0 * (1.0 - static_cast<double> (prog)));
                captureProgressBar_->setState (true, prog, remaining, hasReport_);
            }
            else if (analyzer.hasPendingFinalize())
            {
                captureProgressBar_->setState (true, 1.0f, 0.0, hasReport_);
            }
            else
            {
                capturing_ = false;
                startCaptureButton_.setEnabled (true);
                startCaptureButton_.setButtonText (u8 ("🎙 开始 5 秒试音"));
                const auto latest = analyzer.getLatestReport();
                if (latest.valid)
                    applyAnalysisReport (latest);
                else
                    captureProgressBar_->setState (false, 0.0f, 0.0, hasReport_);
            }
        }
    }

    if (isAgentRunning_ && localAgentTab_ != nullptr)
    {
        const double elapsedSec = std::max (0.0, (nowMs - agentStartMs_) * 0.001);
        if (elapsedSec > 92.0)
        {
            cancelAgentRun();
            localAgentTab_->setAgentRunningState (
                false, ! detectedAgents_.empty(),
                u8 ("本机 Agent 响应超时（>90s），已安全终止"),
                theme::kWarningAmber);
        }
        else
        {
            localAgentTab_->setAgentRunningState (
                true, ! detectedAgents_.empty(),
                u8 ("正在后台调用本机 Agent（") + juce::String (elapsedSec, 1) + "s" + u8 ("）..."),
                theme::kAccentCyan);
        }
    }

    updateTimerState();
}

void AiTuningContentComponent::handleStartOrCancelCapture()
{
    auto& analyzer = engine_.getVoiceAnalyzer();

    if (capturing_)
    {
        if (! dialogInitiatedCapture_)
            return;

        analyzer.cancelCapture (VoiceAnalyzer::Owner::desktop);
        capturing_ = false;
        dialogInitiatedCapture_ = false;
        startCaptureButton_.setEnabled (true);
        startCaptureButton_.setButtonText (u8 ("🎙 开始 5 秒试音"));
        captureProgressBar_->setState (false, 0.0f, 0.0, hasReport_);
        diagnosisSummaryLabel_.setText (u8 ("已取消本次 5 秒试音。"), juce::dontSendNotification);
        diagnosisSummaryLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
        updateTimerState();
        return;
    }

    if (analyzer.isCapturing() || analyzer.hasPendingFinalize())
    {
        diagnosisSummaryLabel_.setText (
            u8 ("当前已有外部 CLI / MCP 试音正在进行中，请等待其完成。"),
            juce::dontSendNotification);
        diagnosisSummaryLabel_.setColour (juce::Label::textColourId, theme::kWarningAmber);
        syncFromSession (false);
        return;
    }

    if (! analyzer.startCapture (5.0))
    {
        diagnosisSummaryLabel_.setText (u8 ("无法启动干声采样，请先确认音频引擎已准备就绪。"), juce::dontSendNotification);
        diagnosisSummaryLabel_.setColour (juce::Label::textColourId, theme::kRecordCrimson);
        return;
    }

    capturing_ = true;
    dialogInitiatedCapture_ = true;
    captureStartMs_ = juce::Time::getMillisecondCounterHiRes();
    lastProgressAdvanceMs_ = captureStartMs_;
    lastSeenProgress_ = 0.0f;
    startCaptureButton_.setEnabled (true);
    startCaptureButton_.setButtonText (u8 ("⏹ 取消试音"));
    captureProgressBar_->setState (true, 0.0f, 5.0, hasReport_);
    diagnosisSummaryLabel_.setText (u8 ("请保持正常说话或清唱 5 秒（正在采集未经效果器处理的麦克风干声）..."),
                                    juce::dontSendNotification);
    diagnosisSummaryLabel_.setColour (juce::Label::textColourId, theme::kAccentCyan);
    updateTimerState();
}

void AiTuningContentComponent::setSingingReport (const VoiceAnalysisReport& report, const juce::String& goal)
{
    applyAnalysisReport (report);
    const auto previous = customGoalEditor_.getText().trim();
    const auto custom = singingGoal_.isNotEmpty() && previous.endsWith (singingGoal_)
                      ? previous.dropLastCharacters (singingGoal_.length()).trim() : previous;
    singingGoal_ = goal;
    customGoalEditor_.setText (custom.isEmpty() ? goal : custom + "  " + goal, false);
}

void AiTuningContentComponent::applyAnalysisReport (const VoiceAnalysisReport& report)
{
    latestReport_ = report;
    hasReport_ = report.valid;

    spectrumChart_->setReport (report, report.valid);
    captureProgressBar_->setState (false, 1.0f, 0.0, report.valid);

    if (! report.valid)
        return;

    metricsReadoutLabel_.setText (
        u8 ("底噪: ") + juce::String (static_cast<double> (report.noiseFloorDb), 1)
            + u8 (" dB  ·  人声: ") + juce::String (static_cast<double> (report.speechRmsDb), 1)
            + u8 (" dB  ·  峰值: ") + juce::String (static_cast<double> (report.peakDb), 1)
            + u8 (" dB  ·  动态: ") + juce::String (static_cast<double> (report.crestFactorDb), 1)
            + u8 (" dB"),
        juce::dontSendNotification);

    if (report.detectedIssues.isEmpty())
    {
        diagnosisSummaryLabel_.setText (
            u8 ("✓ 干声动态与频谱均衡良好，未检出明显声学缺陷，可根据下方目标风格做润色提升。"),
            juce::dontSendNotification);
        diagnosisSummaryLabel_.setColour (juce::Label::textColourId, theme::kSuccessGreen);
        return;
    }

    juce::StringArray translated;
    for (const auto& tag : report.detectedIssues)
        translated.add (u8 ("• ") + translateIssueToChinese (tag));

    diagnosisSummaryLabel_.setText (translated.joinIntoString ("\n"), juce::dontSendNotification);
    const bool hasCritical = report.detectedIssues.contains ("insufficient_speech")
                             || report.detectedIssues.contains ("clipping_detected");
    diagnosisSummaryLabel_.setColour (juce::Label::textColourId,
                                      hasCritical ? theme::kRecordCrimson : theme::kWarningAmber);
}

void AiTuningContentComponent::selectGoalChip (int index)
{
    if (index < 0 || index >= 4)
        return;

    selectedChipIndex_ = (selectedChipIndex_ == index) ? -1 : index;
    updateGoalChipStyles();
}

void AiTuningContentComponent::updateGoalChipStyles()
{
    for (int i = 0; i < 4; ++i)
    {
        auto* btn = goalChipButtons_[static_cast<size_t> (i)].get();
        if (btn == nullptr)
            continue;

        const bool active = (i == selectedChipIndex_);
        btn->setToggleState (active, juce::dontSendNotification);
        if (active)
        {
            btn->setColour (juce::TextButton::buttonColourId, theme::kAccentCyan);
            btn->setColour (juce::TextButton::textColourOffId, theme::kControlBg);
        }
        else
        {
            btn->setColour (juce::TextButton::buttonColourId, theme::kPanelElevated);
            btn->setColour (juce::TextButton::textColourOffId, theme::kTextPrimary);
        }
        btn->repaint();
    }
}

juce::String AiTuningContentComponent::buildEffectiveGoal() const
{
    const juce::String chipText = (selectedChipIndex_ >= 0 && selectedChipIndex_ < 4)
                                      ? goalChipTitles_[static_cast<size_t> (selectedChipIndex_)]
                                      : juce::String();
    const juce::String customText = customGoalEditor_.getText().trim();

    if (chipText.isNotEmpty() && customText.isNotEmpty())
        return chipText + u8 ("；补充要求：") + customText;
    if (chipText.isNotEmpty())
        return chipText;
    if (customText.isNotEmpty())
        return customText;
    return u8 ("清晰自然、贴耳耐听的人声效果");
}

juce::String AiTuningContentComponent::buildSuggestedSceneName() const
{
    if (selectedChipIndex_ >= 0 && selectedChipIndex_ < 4)
        return u8 ("AI · ") + goalChipTitles_[static_cast<size_t> (selectedChipIndex_)];

    const juce::String customText = customGoalEditor_.getText().trim();
    if (customText.isNotEmpty())
        return u8 ("AI · ") + customText.substring (0, 16);

    return u8 ("AI 定制人声");
}

void AiTuningContentComponent::handleCopyPrompt()
{
    EngineStateSnapshot snapshot {};
    {
        const juce::ScopedLock lock (controlServer_.getControlMutex());
        snapshot = VocalPatchProtocol::captureFromEngine (engine_);
    }
    const juce::String prompt = VocalPatchProtocol::buildTuningPrompt (
        hasReport_ ? &latestReport_ : nullptr,
        snapshot,
        buildEffectiveGoal());

    lastCopiedPrompt_ = prompt;
    juce::SystemClipboard::copyTextToClipboard (prompt);

    if (doubaoTab_ != nullptr)
    {
        const juce::String msg = hasReport_
                                     ? u8 ("✓ 已复制带 7 频段听诊数据的调音提示词！请粘贴发送给豆包，再复制豆包回复并点击「✨ 2. 一键应用」。")
                                     : u8 ("✓ 已复制调音提示词（提示：先完成顶部 5 秒试音，AI 调音会更贴合你的麦克风与声线）。");
        doubaoTab_->setSummaryMessage (msg, theme::kAccentCyan);
    }

    if (onStatusMessage_)
        onStatusMessage_ (u8 ("已复制 AI 调音诊断提示词到剪贴板"), false);
}

void AiTuningContentComponent::handlePasteClipboardToEditor()
{
    if (doubaoTab_ == nullptr)
        return;

    const juce::String clip = juce::SystemClipboard::getTextFromClipboard().trim();
    if (clip.isEmpty())
    {
        doubaoTab_->setSummaryMessage (u8 ("剪贴板当前为空，请先复制豆包或对话 AI 的回复。"), theme::kWarningAmber);
        return;
    }

    doubaoTab_->getEditor().setText (clip, false);
    doubaoTab_->setSummaryMessage (u8 ("已从剪贴板填入文本，请点击「✨ 2. 一键应用豆包回复」应用参数。"), theme::kTextSecondary);
}

void AiTuningContentComponent::handleApplyDoubaoPatch()
{
    if (doubaoTab_ == nullptr)
        return;

    const juce::String editorText = doubaoTab_->getEditor().getText().trim();
    const juce::String clipText = juce::SystemClipboard::getTextFromClipboard().trim();

    juce::String sourceText = editorText;
    if (sourceText.isEmpty() && clipText.isNotEmpty())
    {
        sourceText = clipText;
        doubaoTab_->getEditor().setText (clipText, false);
    }
    else if (sourceText.isNotEmpty()
             && sourceText == lastAppliedPatchText_
             && clipText.isNotEmpty()
             && clipText != lastCopiedPrompt_
             && clipText != lastAppliedPatchText_)
    {
        sourceText = clipText;
        doubaoTab_->getEditor().setText (clipText, false);
    }

    if (sourceText.isEmpty())
    {
        doubaoTab_->setSummaryMessage (
            u8 ("输入框与剪贴板均为空，请先粘贴豆包回复或复制包含 JSON 补丁的回复内容。"),
            theme::kWarningAmber);
        return;
    }

    if (sourceText == lastCopiedPrompt_)
    {
        doubaoTab_->setSummaryMessage (
            u8 ("检测到剪贴板仍是刚才复制的提示词，请先将其发给豆包并复制豆包的回复后再应用。"),
            theme::kWarningAmber);
        return;
    }

    applyPatchTextAndSync (sourceText, false);
}

void AiTuningContentComponent::handleInstallSkill()
{
    if (localAgentTab_ == nullptr)
        return;

    juce::StringArray errors;
    const auto installed = SkillInstaller::installToStandardAgentDirs ("all", resolveCompanionCliExecutable(), errors);

    juce::String report;
    if (! installed.isEmpty())
    {
        report << u8 ("✓ 已将 voxrack-vocal-coach Skill 安装到 ") << juce::String (installed.size()) << u8 (" 个目录：\n");
        for (const auto& f : installed)
            report << u8 ("  • ") << f.getFullPathName() << "\n";
    }
    if (! errors.isEmpty())
    {
        report << (installed.isEmpty() ? u8 ("✗ 安装 Skill 失败：\n") : u8 ("\n⚠ 部分目录安装遇到错误：\n"))
               << errors.joinIntoString ("\n");
    }

    localAgentTab_->setLogText (report.trim());
    if (onStatusMessage_)
    {
        if (installed.isEmpty())
            onStatusMessage_ (u8 ("安装 VoxRack 调音师 Skill 失败"), true);
        else if (! errors.isEmpty())
            onStatusMessage_ (u8 ("部分目录安装 VoxRack Skill 失败"), true);
        else
            onStatusMessage_ (u8 ("已安装 VoxRack 调音师 Skill"), false);
    }
}

void AiTuningContentComponent::handleCopyWakeCommand()
{
    if (localAgentTab_ == nullptr)
        return;

    const juce::String wakePrompt =
        u8 ("请使用 voxrack-vocal-coach 技能连接当前正在运行的 VoxRack：先用 voxrack-cli analyze --seconds 5 听诊我的麦克风干声，再按目标「")
        + buildEffectiveGoal()
        + u8 ("」通过 voxrack-cli patch / set 实时微调人声链参数，并告诉我 A/B 试听对比建议。");

    juce::SystemClipboard::copyTextToClipboard (wakePrompt);
    localAgentTab_->setLogText (u8 ("✓ 已复制唤醒口令，请粘贴到 Antigravity / Codex / Claude 对话框：\n\n") + wakePrompt);

    if (onStatusMessage_)
        onStatusMessage_ (u8 ("已复制 Agent 唤醒口令到剪贴板"), false);
}

void AiTuningContentComponent::handleCopyMcpConfig()
{
    if (localAgentTab_ == nullptr)
        return;

    const juce::String mcpJson = SkillInstaller::renderMcpConfigJson (resolveCompanionCliExecutable());
    juce::SystemClipboard::copyTextToClipboard (mcpJson);
    localAgentTab_->setLogText (u8 ("✓ 已复制 MCP 配置 JSON（适用于支持 stdio MCP 的客户端）：\n\n") + mcpJson);

    if (onStatusMessage_)
        onStatusMessage_ (u8 ("已复制 VoxRack MCP 配置 JSON"), false);
}

void AiTuningContentComponent::handleRunOrCancelLocalAgent()
{
    if (localAgentTab_ == nullptr)
        return;

    if (isAgentRunning_)
    {
        cancelAgentRun();
        localAgentTab_->setAgentRunningState (
            false, ! detectedAgents_.empty(),
            u8 ("已取消本机 Agent 调用"),
            theme::kTextSecondary);
        localAgentTab_->setLogText (u8 ("已手动取消本次后台本机 Agent 自动调音。"));
        updateTimerState();
        return;
    }

    if (detectedAgents_.empty())
        return;

    const int idx = std::clamp (localAgentTab_->getSelectedAgentIndex(),
                                0,
                                static_cast<int> (detectedAgents_.size()) - 1);
    const auto& agent = detectedAgents_[static_cast<size_t> (idx)];

    EngineStateSnapshot snapshot {};
    {
        const juce::ScopedLock lock (controlServer_.getControlMutex());
        snapshot = VocalPatchProtocol::captureFromEngine (engine_);
    }
    const juce::String prompt = VocalPatchProtocol::buildTuningPrompt (
        hasReport_ ? &latestReport_ : nullptr,
        snapshot,
        buildEffectiveGoal());

    juce::File codexOutputFile;
    if (agent.kind == LocalAgentKind::Codex)
    {
        codexOutputFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("voxrack_codex_reply_" + juce::Uuid().toString() + ".txt");
    }

    cancelAgentRun();

    isAgentRunning_ = true;
    const uint64_t reqId = ++agentRequestId_;
    agentStartMs_ = juce::Time::getMillisecondCounterHiRes();

    localAgentTab_->setAgentRunningState (
        true, ! detectedAgents_.empty(),
        u8 ("正在后台调用 ") + agent.executable.getFileName() + u8 (" (0.0s)..."),
        theme::kAccentCyan);
    localAgentTab_->setLogText (u8 ("正在后台执行 ") + agent.displayName + u8 (" 生成调音方案，请稍候（界面保持响应，可随时取消）..."));

    auto uiTarget = std::make_shared<juce::Component::SafePointer<AiTuningContentComponent>> (this);
    agentWorker_ = std::make_unique<AgentWorkerThread> (std::move (uiTarget), reqId, agent, prompt, codexOutputFile);
    agentWorker_->startThread();
    updateTimerState();
}

void AiTuningContentComponent::cancelAgentRun()
{
    if (agentWorker_ != nullptr)
    {
        agentWorker_->cancelAndStop();
        agentWorker_.reset();
    }
    isAgentRunning_ = false;
}

void AiTuningContentComponent::onAgentWorkerFinished (uint64_t requestId,
                                                      bool ok,
                                                      int /*exitCode*/,
                                                      const juce::String& rawOutput,
                                                      const juce::String& startError)
{
    if (requestId != agentRequestId_ || ! isAgentRunning_)
        return;

    agentWorker_.reset();
    isAgentRunning_ = false;
    updateTimerState();

    if (localAgentTab_ == nullptr)
        return;

    if (! ok)
    {
        localAgentTab_->setAgentRunningState (
            false, ! detectedAgents_.empty(),
            u8 ("本机 Agent 执行失败"),
            theme::kRecordCrimson);

        juce::String diag = startError.isNotEmpty()
                                ? startError
                                : u8 ("本机 Agent 未能成功完成调音。");
        const juce::String snippet = rawOutput.trim().substring (0, 800);
        if (snippet.isNotEmpty() && ! diag.contains (snippet.substring (0, std::min (64, snippet.length()))))
            diag << u8 ("\n\nAgent 输出片段：\n") << snippet;

        localAgentTab_->setLogText (diag);
        if (onStatusMessage_)
            onStatusMessage_ (u8 ("本机 Agent 调用失败"), true);
        return;
    }

    if (applyPatchTextAndSync (rawOutput, true))
    {
        localAgentTab_->setAgentRunningState (
            false, ! detectedAgents_.empty(),
            u8 ("✓ 本机 Agent 调音方案已生效"),
            theme::kSuccessGreen);
    }
    else
    {
        localAgentTab_->setAgentRunningState (
            false, ! detectedAgents_.empty(),
            u8 ("未能从 Agent 输出中提取有效 JSON 补丁"),
            theme::kRecordCrimson);

        juce::String diag;
        if (startError.isNotEmpty())
            diag << startError << "\n\n";
        diag << u8 ("Agent 原始返回片段：\n") << rawOutput.trim().substring (0, 800);
        localAgentTab_->setLogText (diag);
    }
}

bool AiTuningContentComponent::applyPatchTextAndSync (const juce::String& rawText, bool fromLocalAgent)
{
    juce::var extractedObj;
    juce::String extractError;
    if (! VocalPatchProtocol::extractJsonObjectFromText (rawText, extractedObj, extractError))
    {
        if (! fromLocalAgent && doubaoTab_ != nullptr)
        {
            doubaoTab_->setSummaryMessage (
                u8 ("未能应用调音补丁：") + extractError,
                theme::kRecordCrimson);
        }
        if (onStatusMessage_)
            onStatusMessage_ (u8 ("AI 调音补丁解析失败: ") + extractError, true);
        return false;
    }

    if (! hasKnownVoxRackPatchKey (extractedObj.getDynamicObject()))
    {
        const juce::String missingKeysErr = u8 ("JSON 中未包含有效的 VoxRack 调音参数字段（如 vocal / mixer / reverb / delay / ducker）。");
        if (! fromLocalAgent && doubaoTab_ != nullptr)
        {
            doubaoTab_->setSummaryMessage (
                u8 ("未能应用调音补丁：") + missingKeysErr,
                theme::kRecordCrimson);
        }
        if (onStatusMessage_)
            onStatusMessage_ (u8 ("AI 调音补丁解析失败: ") + missingKeysErr, true);
        return false;
    }

    PatchApplyOutcome outcome;
    bool ok = false;
    {
        const juce::ScopedLock lock (controlServer_.getControlMutex());
        ok = tuningSession_.applyTextPatch (engine_, rawText, outcome);
    }

    if (! ok || ! outcome.ok)
    {
        if (! fromLocalAgent && doubaoTab_ != nullptr)
        {
            doubaoTab_->setSummaryMessage (
                u8 ("未能应用调音补丁：") + outcome.error,
                theme::kRecordCrimson);
        }
        if (onStatusMessage_)
            onStatusMessage_ (u8 ("AI 调音补丁解析失败: ") + outcome.error, true);
        return false;
    }

    lastAppliedPatchText_ = rawText.trim();

    juce::String msg = outcome.summary.isNotEmpty()
                           ? (u8 ("✓ 已应用 AI 调音：") + outcome.summary)
                           : u8 ("✓ 已应用 AI 调音补丁");
    if (! outcome.clampedFields.isEmpty())
        msg << u8 ("\n⚠ 安全限幅字段：") << outcome.clampedFields.joinIntoString (", ");

    if (doubaoTab_ != nullptr)
        doubaoTab_->setSummaryMessage (msg, theme::kSuccessGreen);

    if (fromLocalAgent && localAgentTab_ != nullptr)
        localAgentTab_->setLogText (msg);

    syncBottomSafetyBar();

    if (onEngineStateChanged_)
        onEngineStateChanged_();

    if (onStatusMessage_)
    {
        onStatusMessage_ (outcome.summary.isNotEmpty()
                              ? (u8 ("AI 调音已生效: ") + outcome.summary)
                              : u8 ("AI 调音已生效"),
                          false);
    }
    return true;
}

void AiTuningContentComponent::handleToggleAb()
{
    bool toggled = false;
    bool showingBefore = false;
    {
        const juce::ScopedLock lock (controlServer_.getControlMutex());
        toggled = tuningSession_.toggleAb (engine_);
        if (toggled)
            showingBefore = tuningSession_.isShowingBefore();
    }
    if (! toggled)
        return;

    syncBottomSafetyBar();

    if (onEngineStateChanged_)
        onEngineStateChanged_();

    if (onStatusMessage_)
    {
        onStatusMessage_ (showingBefore
                              ? u8 ("A/B 对比：当前试听调整前原声")
                              : u8 ("A/B 对比：当前试听 AI 调音后音色"),
                          false);
    }
}

void AiTuningContentComponent::handleUndo()
{
    bool undone = false;
    {
        const juce::ScopedLock lock (controlServer_.getControlMutex());
        undone = tuningSession_.undoToBefore (engine_);
    }
    if (! undone)
        return;

    lastAppliedPatchText_.clear();
    syncBottomSafetyBar();

    if (doubaoTab_ != nullptr)
        doubaoTab_->setSummaryMessage (u8 ("已撤回 AI 修改，恢复至调音前原参数。"), theme::kTextSecondary);

    if (onEngineStateChanged_)
        onEngineStateChanged_();

    if (onStatusMessage_)
        onStatusMessage_ (u8 ("已撤回 AI 调音并恢复原参数"), false);
}

void AiTuningContentComponent::syncBottomSafetyBar()
{
    const bool hasHistory = tuningSession_.hasHistory();
    const bool showingBefore = tuningSession_.isShowingBefore();
    const juce::String summary = tuningSession_.getLastSummary();

    abToggleButton_.setEnabled (hasHistory);
    undoButton_.setEnabled (hasHistory);

    if (! hasHistory)
    {
        abToggleButton_.setButtonText (u8 ("🔀 A/B 对比（暂无调整）"));
        abToggleButton_.setColour (juce::TextButton::buttonColourId, theme::kPanelElevated);
        abToggleButton_.setColour (juce::TextButton::textColourOffId, theme::kTextMuted);
        bottomStatusLabel_.setText (u8 ("应用 AI 调音后可随时 A/B 盲听对比或一键撤回"), juce::dontSendNotification);
        bottomStatusLabel_.setColour (juce::Label::textColourId, theme::kTextMuted);
    }
    else if (showingBefore)
    {
        abToggleButton_.setButtonText (u8 ("🔀 A/B: 调整前原声"));
        abToggleButton_.setColour (juce::TextButton::buttonColourId, theme::kWarningAmber);
        abToggleButton_.setColour (juce::TextButton::textColourOffId, theme::kControlBg);
        bottomStatusLabel_.setText (u8 ("正在试听调整前原声（点击按钮切回 AI 音色）"), juce::dontSendNotification);
        bottomStatusLabel_.setColour (juce::Label::textColourId, theme::kWarningAmber);
    }
    else
    {
        abToggleButton_.setButtonText (u8 ("🔀 A/B: AI 调音后"));
        abToggleButton_.setColour (juce::TextButton::buttonColourId, theme::kAccentCyan);
        abToggleButton_.setColour (juce::TextButton::textColourOffId, theme::kControlBg);
        bottomStatusLabel_.setText (
            summary.isNotEmpty() ? (u8 ("当前音色: ") + summary) : u8 ("正在试听 AI 调音后效果"),
            juce::dontSendNotification);
        bottomStatusLabel_.setColour (juce::Label::textColourId, theme::kTextSecondary);
    }
}

void AiTuningContentComponent::paint (juce::Graphics& g)
{
    g.fillAll (theme::kBackground);

    auto area = getLocalBounds().reduced (12);
    const auto step1Rect = area.removeFromTop (148);
    drawSectionCard (g, step1Rect);

    area.removeFromTop (8);
    const auto step2Rect = area.removeFromTop (82);
    drawSectionCard (g, step2Rect);

    area.removeFromTop (8);
    const auto bottomRect = area.removeFromBottom (38);
    drawSectionCard (g, bottomRect);
}

void AiTuningContentComponent::resized()
{
    auto area = getLocalBounds().reduced (12);

    // Step 1 Card (148 px)
    auto step1 = area.removeFromTop (148).reduced (10, 8);
    auto step1Header = step1.removeFromTop (26);
    step1TitleLabel_.setBounds (step1Header.removeFromLeft (186));
    startCaptureButton_.setBounds (step1Header.removeFromRight (140));
    step1Header.removeFromRight (8);
    step1Header.removeFromLeft (6);
    captureProgressBar_->setBounds (step1Header.reduced (0, 2));

    step1.removeFromTop (6);
    spectrumChart_->setBounds (step1.removeFromLeft (270));
    step1.removeFromLeft (10);
    metricsReadoutLabel_.setBounds (step1.removeFromTop (20));
    step1.removeFromTop (4);
    diagnosisSummaryLabel_.setBounds (step1);

    // Step 2 Card (82 px)
    area.removeFromTop (8);
    auto step2 = area.removeFromTop (82).reduced (10, 8);
    auto step2Top = step2.removeFromTop (26);
    step2TitleLabel_.setBounds (step2Top.removeFromLeft (138));
    step2Top.removeFromLeft (6);

    constexpr int chipGap = 6;
    const int chipW = std::max (60, (step2Top.getWidth() - chipGap * 3) / 4);
    for (int i = 0; i < 4; ++i)
    {
        if (auto* btn = goalChipButtons_[static_cast<size_t> (i)].get())
            btn->setBounds (step2Top.removeFromLeft (chipW));
        if (i < 3)
            step2Top.removeFromLeft (chipGap);
    }

    step2.removeFromTop (8);
    auto step2Bot = step2.removeFromTop (28);
    customGoalLabel_.setBounds (step2Bot.removeFromLeft (72));
    customGoalEditor_.setBounds (step2Bot);

    // Bottom Safety Bar (38 px)
    area.removeFromTop (8);
    auto bottomBar = area.removeFromBottom (38).reduced (8, 5);
    area.removeFromBottom (8);

    abToggleButton_.setBounds (bottomBar.removeFromLeft (178));
    bottomBar.removeFromLeft (8);
    undoButton_.setBounds (bottomBar.removeFromLeft (108));
    bottomBar.removeFromLeft (10);
    saveSceneButton_.setBounds (bottomBar.removeFromRight (132));
    bottomBar.removeFromRight (10);
    bottomStatusLabel_.setBounds (bottomBar);

    // Step 3 Tabs (remaining middle area)
    tabs_.setBounds (area);
}

// =============================================================================
// AiTuningDialogWindow
// =============================================================================
AiTuningDialogWindow::AiTuningDialogWindow (
    VoxRackEngine& engine,
    AgentTuningSession& tuningSession,
    LocalControlServer& controlServer,
    std::function<void()> onEngineStateChanged,
    std::function<void (const juce::String& suggestedSceneName)> onSaveAsSceneRequested,
    std::function<void (const juce::String& message, bool isError)> onStatusMessage,
    std::function<void()> onCloseCallback)
    : juce::DialogWindow (u8 ("VoxRack · ✨ AI 智能调音向导"), theme::kBackground, true, true),
      onCloseCallback_ (std::move (onCloseCallback))
{
    auto content = std::make_unique<AiTuningContentComponent> (
        engine,
        tuningSession,
        controlServer,
        std::move (onEngineStateChanged),
        std::move (onSaveAsSceneRequested),
        std::move (onStatusMessage));
    content_ = content.get();

    setContentOwned (content.release(), true);
    setUsingNativeTitleBar (true);
    setResizable (true, true);
    setResizeLimits (660, 560, 1120, 900);
    centreWithSize (getWidth(), getHeight());
    setVisible (true);
}

void AiTuningDialogWindow::syncFromSession (bool fromExternalMutation)
{
    if (content_ != nullptr)
        content_->syncFromSession (fromExternalMutation);
}

void AiTuningDialogWindow::cancelActiveOperations()
{
    if (content_ != nullptr)
        content_->cancelActiveOperations();
}

void AiTuningDialogWindow::closeButtonPressed()
{
    cancelActiveOperations();
    setVisible (false);
    if (onCloseCallback_)
        onCloseCallback_();
}

} // namespace voxrack
