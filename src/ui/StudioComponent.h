#pragma once
#include "state/SceneManager.h"
#include "hosting/PluginManager.h"
#include "ui/VoxRackLookAndFeel.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include <thread>

namespace voxrack {
class VocalEditor;
class TrackMixerPanel;
class ProductionPanel;
class WorkspacePanel;
class PianoRoll;
class SpatialPanel;
class ExchangePanel;
class VideoPanel;
class SeparationPanel;
class LayerPanel;
class TempoPanel;
class ChordPanel;
class StudioComponent final : public juce::Component, private juce::ListBoxModel, private juce::ChangeListener
{
public:
    StudioComponent (VoxRackEngine&, PluginManager&, juce::File root);
    ~StudioComponent() override;
    std::function<void (const juce::String&, bool)> onStatus;
    std::function<void()> onNotesApplied;
    const VocalEditor* noteEditor() const { return vocalEditor_.get(); }
    const ProductionPanel* productionPanel() const { return production_.get(); }
    bool editingNotes() const { return vocalEditor_ != nullptr; }
    bool sequencing() const { return piano_ != nullptr; }
    bool inWorkspace() const { return workspace_ != nullptr; }
    bool producing() const { return production_ != nullptr; }
    bool dubbing() const { return video_ != nullptr; }
    bool layering() const { return layers_ != nullptr || dubbing(); }
    void stopLayers();
    std::function<bool()> deviceReady;
    const MusicMap& music() const { return music_; }
    Frame position() const { return pos_; }
    std::function<juce::File()> backingSource;
    bool busy() const { return spatial_ || exchange_ || piano_ || workspace_ || mixer_ || separation_ || tempo_ || chords_ || layering() || job_ || editingNotes() || producing(); }
    void setRoot (juce::File dir, std::optional<MusicMap> project = {});
    void refresh (const juce::File& preferred = {});
    void setScenes (const std::vector<ScenePreset>& factories, const std::vector<ScenePreset>& users);
    void leave();
    void locate (const juce::File&, double);
    std::function<void(juce::File)> onDiagnose;
    void tick();
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;
private:
    using Rect = juce::Rectangle<int>;
    int getNumRows() override;
    void paintListBoxItem (int, juce::Graphics&, int, int, bool) override;
    void selectedRowsChanged (int) override;
    void listBoxItemDoubleClicked (int, const juce::MouseEvent&) override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override { repaint (waves_); repaint (overview_); }
    void filter();
    void load (int index, bool compare = false);
    void assign (int);
    void rename();
    void scanWaves();
    void sync();
    void save();
    void change (StudioEdit, bool saved = false);
    void history (bool redo);
    void play();
    void pause();
    void restart();
    void zoom (double, int focusX = -1);
    void navigate (int x);
    Rect overview_;
    int trackPage_ = 0;
    juce::TextButton prevTracks_ { "<" }, nextTracks_ { ">" };
    juce::String pageLabel_;
    bool navigating_ = false;
    juce::TextButton zoomSelection_ { u8 ("放大选区") };
    Frame frameAt (int) const;
    int xFor (Frame) const;
    void drawWaves (juce::Graphics&);
    void initTimeline();
    void syncTimeline();
    void drawClips (juce::Graphics&, int track, Rect bounds, bool audible);
    void split();
    void erase (bool ripple);
    void clipMenu();
    void compMenu();
    void paste (StudioTake, int sourceTrack, Frame first, Frame last, Frame at, bool blend);
    void finishPaste();
    int clipAt (Frame) const;
    void beginClipDrag (const juce::MouseEvent&);
    void dragClip (int x, bool bypass);
    void initMusic();
    void syncMusic();
    void showTempo();
    void jump (Frame);
    void stepSection (int);
    Frame snapFrame (Frame, bool) const;
    void drawGrid (juce::Graphics&, double start, double end);
    MusicMap music_;
    bool project_ = false;
    std::unique_ptr<TempoPanel> tempo_;
    std::unique_ptr<ChordPanel> chords_;
    Rect chordRow_;
    juce::TextButton chordButton_ { u8 ("和弦轨") };
    juce::TextButton musicButton_ { u8 ("节拍与段落") }, snap_ { u8 ("吸附") }, prevSection_ { "<" }, nextSection_ { ">" };
    juce::ComboBox sections_;
    void dropClip();
    void updateView();
    juce::TextButton link_ { u8 ("联动剪切") }, split_ { u8 ("分割") }, erase_ { u8 ("清除") },
        ripple_ { u8 ("合拢删除") }, copy_ { u8 ("复制") }, paste_ { u8 ("粘贴") },
        comp_ { u8 ("拼接 ▾") }, clipMenu_ { u8 ("片段 ▾") };
    int lane_ = 0, dragIndex_ = -1;
    enum class Drag { move, left, right };
    Drag drag_ = Drag::move;
    StudioClip preview_;
    struct Selection { StudioTake take; int track; Frame first, last; };
    std::optional<Selection> clipboard_;
    bool splicing_ = false, blend_ = true;
    StudioTake pasted_;
    Frame pasteAt_ = 0, pasteEnd_ = 0;
    int pasteLane_ = 0;
    juce::TextButton mixTracks_ { u8 ("轨道混音台") };
    std::unique_ptr<TrackMixerPanel> mixer_;
    juce::TextButton editNotes_ { u8 ("音符编辑") };
    std::unique_ptr<VocalEditor> vocalEditor_;
    juce::TextButton separate_ { u8 ("AI 音轨分离") };
    std::unique_ptr<SeparationPanel> separation_;
    juce::TextButton produce_ { u8 ("AI 混音与母带") };
    juce::TextButton recordLayers_ { u8 ("分层录音") };
    std::unique_ptr<LayerPanel> layers_;
    std::unique_ptr<ProductionPanel> production_;
    juce::TextButton workspaceButton_ { u8 ("制作工作台") };
    std::unique_ptr<WorkspacePanel> workspace_;
    juce::TextButton pianoButton_ { u8 ("MIDI 卷帘") };
    std::unique_ptr<PianoRoll> piano_;
    std::unique_ptr<SpatialPanel> spatial_;
    juce::TextButton spatialButton_ { u8 ("空间音频与后期") };
    std::unique_ptr<ExchangePanel> exchange_;
    juce::TextButton exchangeButton_ { u8 ("工程交换") };
    std::unique_ptr<VideoPanel> video_;
    juce::TextButton videoButton_ { u8 ("视频配音") };
    Rect videoRow_;
    bool returnToWorkspace_ = false;
    int vocalLane() const;
    void editNotes();
    void chooseChain();
    void versions();
    void chooseExport();
    void render (juce::File, const ScenePreset* chain, bool stems = false);
    void finishJob();
    void status (const juce::String&, bool error = false);
    StudioTake* take();
    VoxRackEngine& engine_;
    PluginManager& plugins_;
    StudioTransport& transport_;
    juce::File root_, pins_[2];
    std::vector<StudioTake> takes_;
    std::vector<int> shown_;
    std::vector<ScenePreset> scenes_;
    std::vector<StudioEdit> undo_, redo_;
    int current_ = -1;
    Frame pos_ = 0, anchor_ = -1, left_ = 0, right_ = 0, viewFirst_ = 0, viewSize_ = 0;
    bool wasPlaying_ = false, filtering_ = false, dragging_ = false;
    juce::AudioFormatManager formats_;
    juce::AudioThumbnailCache cache_ { 48 };
    // Both thumbnail collections must unregister from the cache thread before cache_ is destroyed.
    std::unique_ptr<juce::AudioThumbnail> thumbs_[StudioLane::count];
    std::map<juce::String, std::unique_ptr<juce::AudioThumbnail>> imported_;
    juce::ListBox list_ { "Recordings", this };
    juce::TextEditor search_;
    juce::TextButton refresh_ { u8 ("刷新") }, starred_ { u8 ("★ 收藏") }, rename_ { u8 ("改名") },
        fav_ { u8 ("☆") }, folder_ { u8 ("打开目录") }, assignA_ { u8 ("设为 A") }, assignB_ { u8 ("设为 B") },
        a_ { "A" }, b_ { "B" }, play_ { u8 ("播放") }, stop_ { u8 ("停止") }, loop_ { u8 ("循环") },
        all_ { u8 ("全段") }, zoomIn_ { "+" }, zoomOut_ { "-" }, trim_ { u8 ("裁至选区") },
        undoButton_ { u8 ("撤销") }, redoButton_ { u8 ("重做") }, reset_ { u8 ("还原") },
        diagnose_ { u8 ("诊断") }, tune_ { u8 ("干声重调 ▾") }, version_ { u8 ("原干声 ▾") }, export_ { u8 ("导出音频") },
        cancel_ { u8 ("取消") }, mute_[StudioLane::count], solo_[StudioLane::count];
    juce::Slider gain_[StudioLane::count], fadeIn_, fadeOut_;
    juce::ComboBox format_, target_, range_;
    Rect sidebar_, title_, time_, tracks_[StudioLane::count], ruler_, waves_, edits_, output_, notice_;
    juce::String message_;
    bool bad_ = false;
    std::unique_ptr<juce::FileChooser> chooser_;
    std::unique_ptr<StudioJob> job_;
    juce::File jobSource_, destination_;
    bool printing_ = false, exportingStems_ = false;
    std::atomic<bool> done_ {};
    juce::Result result_ = juce::Result::ok();
    std::thread worker_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StudioComponent)
};
}
