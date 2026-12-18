#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "audio/VoxRackEngine.h"
#include "hosting/PluginManager.h"
#include "ui/VoxRackLookAndFeel.h"

#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace voxrack {

enum class InspectorTarget
{
    NoiseGate = 0,
    VocalEq,
    Compressor,
    DeEsser,
    FxBus
};

// =============================================================================
// 1. MicChannelStrip (人声通道 MIC)
// =============================================================================
class MicChannelStrip final : public juce::Component
{
public:
    MicChannelStrip (VoxRackEngine& engine, PluginManager& pluginManager);
    ~MicChannelStrip() override = default;

    std::function<void (InspectorTarget)> onInspectModule;
    std::function<void()> onOpenPluginSettings;
    std::function<void (VocalChainParams::Module)> onAdvanced;
    std::function<void()> onParamsChanged;
    std::function<void (const juce::String& message, bool isError)> onStatusMessage;

    void showAddPluginMenu (int slotIndex);
    void showOccupiedSlotMenu (int slotIndex);
    void syncFromEngine();
    void setSelectedInspector (InspectorTarget target);
    void updateMeter (float micPeakDb);
    void lockInput (bool lock) { inputGainKnob_.setEnabled (! lock); monoToStereoToggle_.setEnabled (! lock); }

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    class BuiltInModuleRow final : public juce::Component
    {
    public:
        explicit BuiltInModuleRow (const juce::String& title);

        std::function<void (bool)> onToggleEnabled;
        std::function<void()> onSelectInspect;

        void setModuleEnabled (bool enabled);
        void setSelected (bool selected);
        void setLevel (float db);

        void paint (juce::Graphics& g) override;
        void resized() override;
        void mouseUp (const juce::MouseEvent& e) override;

    private:
        juce::String title_;
        int level_ = 0;
        bool enabled_ = false;
        bool selected_ = false;
        juce::Rectangle<int> dotBounds_;
    };

    class PluginSlotRow final : public juce::Component
    {
    public:
        explicit PluginSlotRow (int slotIndex);

        std::function<void()> onLeftClick;
        std::function<void()> onRightClick;
        std::function<void (bool)> onToggleBypass;

        void setSlotState (bool occupied, const juce::String& displayName, bool bypassed);

        void paint (juce::Graphics& g) override;
        void resized() override;
        void mouseUp (const juce::MouseEvent& e) override;

    private:
        int slotIndex_ = 0;
        bool occupied_ = false;
        bool bypassed_ = false;
        juce::String displayName_;
        juce::Rectangle<int> bypassBounds_;
    };

    void instantiatePluginAsync (int slotIndex, const juce::PluginDescription& desc);
    void refreshPluginSlots();

    VoxRackEngine& engine_;
    PluginManager& pluginManager_;

    juce::Label headerLabel_;
    LabeledKnob inputGainKnob_ { u8 ("输入增益"), " dB" };
    juce::ToggleButton monoToStereoToggle_ { u8 ("单转双") };

    juce::Label builtInSectionLabel_;
    std::array<std::unique_ptr<BuiltInModuleRow>, VocalChainParams::count> moduleRows_;
    VocalChainParams::Order order_ = VocalChainParams::defaultOrder;

    juce::Label pluginSectionLabel_;
    std::array<std::unique_ptr<PluginSlotRow>, 4> pluginSlotRows_;

    LabeledKnob reverbSendKnob_ { u8 ("混响发送"), " dB" };
    LabeledKnob delaySendKnob_ { u8 ("延迟发送"), " dB" };

    juce::Slider fader_;
    PeakMeterComponent meter_;
    juce::TextButton muteButton_ { "M" };
    juce::TextButton soloButton_ { "S" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MicChannelStrip)
};

// =============================================================================
// 2. BgmChannelStrip (伴奏通道 BGM)
// =============================================================================
class BgmChannelStrip final : public juce::Component,
                              public juce::FileDragAndDropTarget
{
public:
    explicit BgmChannelStrip (VoxRackEngine& engine);
    ~BgmChannelStrip() override = default;
    std::function<void (const juce::File&)> onImport;
    std::function<void (double)> onSeek;

    std::function<void (const juce::String& message, bool isError)> onStatusMessage;

    void syncFromEngine();
    void updateRealtime (float bgmPeakDb, float duckGrDb);
    void setWaveform (const std::vector<float>& peaks);
    void chooseTrack() { importButton_.onClick(); }
    const auto& waveform() const { return seekSlider_.peaks; }

    // juce::FileDragAndDropTarget
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray& files, int x, int y) override;
    void fileDragExit (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void loadAudioFile (const juce::File& file);
    static juce::String formatTimeMmSs (double seconds);

    VoxRackEngine& engine_;
    std::unique_ptr<juce::FileChooser> fileChooser_;
    bool isDragHovering_ = false;
    bool isDraggingSeek_ = false;

    juce::Label headerLabel_;
    juce::TextButton importButton_ { u8 ("+ 导入伴奏") };
    juce::Label trackTitleLabel_;
    juce::Label timeLabel_;

    juce::TextButton playButton_ { u8 ("▶") };
    juce::TextButton pauseButton_ { u8 ("⏸") };
    juce::TextButton stopButton_ { u8 ("■") };
    juce::TextButton loopButton_ { u8 ("循环") };
    struct WaveformSlider final : juce::Slider
    {
        std::vector<float> peaks;
        void paint (juce::Graphics&) override;
    };
    WaveformSlider seekSlider_;

    juce::ToggleButton duckerToggle_ { u8 ("说话闪避") };
    LabeledKnob duckerDepthKnob_ { u8 ("闪避深度"), " dB" };
    LabeledKnob duckerThresholdKnob_ { u8 ("触发阈值"), " dB" };
    GainReductionMeterComponent duckGrMeter_ { u8 ("闪避") };

    juce::Slider fader_;
    PeakMeterComponent meter_;
    juce::TextButton muteButton_ { "M" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BgmChannelStrip)
};

// =============================================================================
// 3. FxChannelStrip (效果总线 FX)
// =============================================================================
class FxChannelStrip final : public juce::Component
{
public:
    explicit FxChannelStrip (VoxRackEngine& engine);
    ~FxChannelStrip() override = default;

    std::function<void (InspectorTarget)> onInspectModule;
    std::function<void()> onParamsChanged;

    void syncFromEngine();
    void setSelectedInspector (InspectorTarget target);
    void updateMeter (float fxPeakDb);

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    VoxRackEngine& engine_;
    bool fxInspected_ = false;

    juce::Label headerLabel_;
    juce::ToggleButton reverbEnableToggle_ { u8 ("混响 (Reverb)") };
    LabeledKnob reverbRoomKnob_ { u8 ("空间"), "" };
    LabeledKnob reverbWetKnob_ { u8 ("混响干湿"), "" };

    juce::ToggleButton delayEnableToggle_ { u8 ("延迟 (Delay)") };
    LabeledKnob delayTimeKnob_ { u8 ("时间"), " ms" };
    LabeledKnob delayWetKnob_ { u8 ("延迟干湿"), "" };

    juce::TextButton inspectFxButton_ { u8 ("展开混响/延迟详情") };

    juce::Slider fader_;
    PeakMeterComponent meter_;
    juce::TextButton muteButton_ { "M" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FxChannelStrip)
};

// =============================================================================
// 4. MasterChannelStrip (主输出 MASTER)
// =============================================================================
class MasterChannelStrip final : public juce::Component
{
public:
    explicit MasterChannelStrip (VoxRackEngine& engine);
    ~MasterChannelStrip() override = default;

    void syncFromEngine();
    void updateMeters (float monitorPeakDb, float streamPeakDb);

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    static juce::String formatDbReadout (float db);

    VoxRackEngine& engine_;

    juce::Label headerLabel_;
    juce::ToggleButton limiterToggle_ { u8 ("主限幅器") };
    LabeledKnob limiterCeilingKnob_ { u8 ("上限 Ceiling"), " dB" };

    LabeledKnob monitorVolKnob_ { u8 ("监听 (Monitor)"), " dB" };
    LabeledKnob streamVolKnob_ { u8 ("直播 (Stream)"), " dB" };

    juce::Label monitorMeterTitle_;
    juce::Label streamMeterTitle_;
    PeakMeterComponent monitorMeter_;
    PeakMeterComponent streamMeter_;
    juce::Label monitorPeakLabel_;
    juce::Label streamPeakLabel_;
    juce::TextButton resetLoudness_ { u8 ("重置") };
    juce::Label shortTerm_, integrated_, truePeak_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MasterChannelStrip)
};

} // namespace voxrack
