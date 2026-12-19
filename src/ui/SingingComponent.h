#pragma once
#include "dsp/Singing.h"
#include "ui/VoxRackLookAndFeel.h"
#include <thread>

namespace voxrack {
class SingingComponent final : public juce::Component
{
public:
    void setRecordingRoot (juce::File f)
    {
        takeJob_.stop();
        recordings_ = f;
        useTake_ = false;
        take_ = juce::File();
        recorded_ = {};
        displayReport();
    }
    SingingComponent (VoxRackEngine&, juce::File storage, juce::File recordings);
    ~SingingComponent() override;
    void tick();
    void inspect (const juce::File& dry, bool open);
    void visibilityChanged() override;
    void resized() override;
    void paint (juce::Graphics&) override;
    std::function<void()> onStage;
    std::function<bool(int)> onShift;
    std::function<juce::String(ScenePreset)> onRestore;
    std::function<void(const VoiceAnalysisReport&, juce::String)> onAi;
    std::function<void(juce::File, double)> onLocate;
private:
    using Rect = juce::Rectangle<int>;
    using Button = juce::TextButton;
    using File = juce::File;
    using Str = juce::String;
    template<class T> struct Task
    {
        std::atomic<bool> cancel {}, done {};
        T result;
        std::thread worker;
        void stop()
        {
            cancel = true;
            if (worker.joinable()) worker.join();
            done = cancel = false;
        }
        ~Task() { stop(); }
        template<class Work> void start (Work work)
        {
            stop();
            worker = std::thread ([this, perform = std::move (work)]
            {
                try { result = perform (cancel); } catch (...) { result = {}; }
                done = true;
            });
        }
        bool ready()
        {
            if (! done) return false;
            stop();
            return true;
        }
        bool busy() const { return worker.joinable(); }
    };
    void tab (int);
    void sync();
    void edit (std::function<void(TuneSettings&)>);
    void resetMonitor();
    void updateProfiles();
    void storeProfile();
    void analyzeSong();
    void recommend();
    void displayReport();
    void drawPitch (juce::Graphics&);
    void status (Str text) { message_ = text; repaint(); }
    VoxRackEngine& engine_;
    BackingTrackPlayer& player_;
    File profilesFile_, recordings_, take_;
    VoiceProfiles profiles_;
    TuneSettings params_;
    SongEstimate estimate_;
    SingingReport live_, recorded_;
    std::vector<PitchPoint> points_;
    std::vector<float> audio_;
    double rate_ = 0;
    int page_ = 0, since_ = 0, centre_ = 60;
    bool useTake_ = false, invalidProfiles_ = false;
    Str message_, songPath_;
    Button pages_[4], reset_ { u8 ("重新检测") }, enable_ { u8 ("开启修音") },
        fast_ { u8 ("低延迟") }, lock_ { u8 ("保持共振峰") }, modes_[3], notes_[12],
        useRange_ { u8 ("采用实测音域") }, save_ { u8 ("保存当前档案") }, restore_ { u8 ("恢复效果链") }, remove_ { u8 ("删除这条记录") },
        stage_ { u8 ("演唱工作台") }, play_ { u8 ("播放伴奏") }, analyze_ { u8 ("分析伴奏") },
        apply_ { u8 ("应用伴奏与调性") }, ai_ { u8 ("进入 AI 调音") }, copy_ { u8 ("复制诊断") },
        latest_ { u8 ("最近录音") }, locate_ { u8 ("定位回听") }, source_ { u8 ("实时人声") };
    juce::ComboBox key_, scale_, profile_, bottom_, top_, songKey_, songScale_, first_, last_, issues_;
    juce::Slider sliders_[4], shift_;
    juce::TextEditor name_;
    Rect header_, tuner_, chart_, metrics_, panel_, footer_, tabs_;
    Task<SongEstimate> songJob_;
    Task<SingingReport> liveJob_, takeJob_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SingingComponent)
};
}
