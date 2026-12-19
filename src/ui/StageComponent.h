#pragma once

#include <optional>
#include "state/Setlist.h"
#include "state/SceneManager.h"
#include "ui/LivePanels.h"

namespace voxrack {

class StageComponent final : public juce::Component, public juce::FileDragAndDropTarget,
                             private juce::ListBoxModel
{
public:
    explicit StageComponent (VoxRackEngine&);
    ~StageComponent() override;
    std::function<void (juce::String, bool)> onStatus;
    std::function<bool (const juce::String&)> onScene;
    std::function<void()> onSync;
    std::function<const MusicMap&()> music;
    std::function<void (const std::vector<float>&)> onWaveform;
    void restore (const juce::File&);
    void save();
    void releaseProject() { releaseAutomation(); releaseReverb(); }
    void setProject (Setlist songs);
    void setProjectMode (bool active) { projectMode_ = active; }
    void excludeSongOverrides (ScenePreset&) const;
    void seek (double seconds);
    void prepareLesson() { partPanel_.setVisible (false); mode (0); }
    void togglePlay() { play_.onClick(); }
    void tick();
    Setlist& songs() { return set_; }
    bool chooseSong (int index) { return select (index, player_.isPlaying()); }
    void automationEdited() { dirty_ = 15; }
    void releaseAutomation() { automation_.stop (engine_); }
    bool transpose (int semitones);
    void importTrack (const juce::File&);
    void setScenes (const std::vector<ScenePreset>&, const std::vector<ScenePreset>&);
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;
    void resized() override;
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void visibilityChanged() override;
private:
    struct Prompter;
    struct PartPanel final : juce::Component
    {
        explicit PartPanel (StageComponent&);
        void sync();
        void resized() override;
        void paint (juce::Graphics&) override;
        void choosePart (int);
        void change (size_t);
        StageComponent& stage;
        struct Row
        {
            juce::Slider db, pan;
            juce::TextButton file, mute { "M" }, solo { "S" }, remove { u8 ("移除") };
        };
        std::array<Row, BackingTrackPlayer::maxParts> rows;
        juce::TextButton add { u8 ("＋ 添加分轨") }, close { u8 ("完成") };
        juce::String message;
    };
    bool editParts (const BackingParts&);
    void clearNext();
    void ensureNext();
    bool activate (int index, bool start);
    void finishTransition();
    int getNumRows() override { return set_.size(); }
    void paintListBoxItem (int, juce::Graphics&, int, int, bool) override;
    void listBoxItemClicked (int, const juce::MouseEvent&) override;
    void returnKeyPressed (int row) override { select (row, player_.isPlaying()); }
    void mode (int);
    void refresh();
    void readLyrics();
    void scan();
    void changeTrim();
    void applyReverb();
    void excludeSongReverb (ScenePreset&) const;
    void releaseReverb();
    void applyOptions (PlaybackOptions);
    bool select (int index, bool start);
    void choose (int action);
    void markMenu();
    void addMark();
    void remove();
    void status (juce::String, bool error = false);
    void drawLyrics (juce::Graphics&, juce::Rectangle<int>);
    void drawWave (juce::Graphics&);
    void toggleAB();
    VoxRackEngine& engine_;
    BackingTrackPlayer& player_;
    Setlist set_;
    AutomationPlayer automation_;
    Lyrics lyrics_;
    std::vector<float> peaks_;
    juce::File local_;
    juce::StringArray sceneIds_;
    juce::ListBox list_ { "Setlist", this };
    juce::TextButton prep_ { u8 ("备歌") }, check_ { u8 ("试音") }, live_ { u8 ("演出") },
        add_ { u8 ("＋ 添加歌曲") }, open_ { u8 ("打开歌单") }, export_ { u8 ("另存歌单") },
        up_ { u8 ("上移") }, down_ { u8 ("下移") }, remove_ { u8 ("移除") }, locate_ { u8 ("重连") },
        prev_ { u8 ("上一首") }, play_ { u8 ("播放") }, stop_ { u8 ("停止") }, next_ { u8 ("下一首") },
        a_ { u8 ("设 A") }, b_ { u8 ("设 B") }, loop_ { u8 ("A-B 循环") },
        addMark_ { u8 ("＋ 标记") }, marks_ { u8 ("段落 ▾") }, lrc_ { u8 ("导入 LRC") },
        talk_ { u8 ("说话模式") }, mute_ { u8 ("人声静音") }, pop_ { u8 ("独立提词窗") };
    juce::ToggleButton override_ { u8 ("独立混响") };
    juce::ComboBox scene_, end_;
    juce::Slider pitch_, speed_, gain_, reverb_, offset_;
    juce::TextButton layers_ { u8 ("多轨伴奏") };
    juce::Slider crossfade_;
    PartPanel partPanel_ { *this };
    int queuedIndex_ = -1, failedNext_ = -1;
    CuePanel cue_;
    std::unique_ptr<Prompter> prompter_;
    std::unique_ptr<juce::FileChooser> chooser_;
    juce::ThreadPool loader_ { 1 };
    std::shared_ptr<std::atomic<bool>> cancelled_;
    juce::Rectangle<int> sidebar_, main_, wave_, lines_, settings_, heading_, footer_, meters_;
    int mode_ = 0, dirty_ = 0;
    bool talking_ = false, scanning_ = false, projectMode_ = false;
    juce::String message_;
    struct ReverbOverride
    {
        float previousDb, appliedDb;
        bool wasEnabled;
    };
    std::optional<ReverbOverride> reverbOverride_;
    bool error_ = false;
    int messageTicks_ = 0;
};
}
