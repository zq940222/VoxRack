#pragma once
#include "audio/RecordingStudio.h"
#include "ui/VoxRackLookAndFeel.h"
#include <juce_audio_devices/juce_audio_devices.h>
#include <set>

namespace voxrack {
class InstrumentPanel;
class PianoRoll final : public juce::Component, private juce::MidiInputCallback
{
public:
    PianoRoll (StudioTransport&, StudioTake, juce::File root, int lane, Frame cursor);
    ~PianoRoll() override;
    void tick();
    void suspend();
    void resized() override;
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;
    bool closed() const { return closed_; }
    bool accepted() const { return accepted_; }
    int lane() const { return lane_; }
    const StudioTake& result() const { return draft_; }
    void inputNote (const juce::MidiMessage&, Frame);
    void importMidi (const juce::File&);
private:
    using Rect = juce::Rectangle<int>;
    using Str = juce::String;
    using Button = juce::TextButton;
    using Selection = std::set<int>;
    struct State { StudioEdit edit; int lane; Selection selected; };
    enum class Drag { none, create, move, resize, velocity, ruler, marquee };
    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage&) override;
    void connect();
    void sync();
    void choose (bool save);
    void save();
    void addTrack();
    void remember();
    bool commit (MidiPattern, Selection);
    void history (bool redo);
    void play (bool record);
    void stop();
    void preview (int pitch, int velocity);
    void erase();
    void duplicate();
    void quantize();
    void stepNote (int pitch, int velocity, int channel);
    void show (Str text);
    void follow();
    int grid() const;
    int snap (int tick) const;
    int tickAt (int x) const;
    int xAt (int tick) const;
    int pitchAt (int y) const;
    int fromFrame (Frame) const;
    Rect bounds (const MidiNote&) const;
    const MidiPattern& pattern() const { return *draft_.edit.strips.at (lane_).midi; }
    StudioTransport& transport_;
    StudioTake draft_;
    juce::File root_;
    MidiClockMap clock_;
    bool fresh_, closed_ = false, accepted_ = false, playing_ = false, recording_ = false;
    int lane_ = -1, cursor_ = 0, first_ = 0, span_ = 3840, top_ = 76, loopA_ = 0, loopB_ = 0;
    int velocity_ = 96, anchor_ = 0;
    Selection selected_;
    std::vector<State> undo_, redo_;
    Rect keys_, ruler_, grid_, dynamics_, info_, marquee_;
    Drag drag_ = Drag::none;
    MidiPattern gesture_, captured_;
    std::map<int, MidiNote> held_;
    std::unique_ptr<juce::FileChooser> chooser_;
    juce::ComboBox lanes_, division_, channel_, inputs_;
    juce::Array<juce::MidiDeviceInfo> devices_;
    struct Input { juce::MidiMessage note; Frame frame; };
    juce::AbstractFifo fifo_ { 512 };
    std::array<Input,512> queue_;
    std::atomic<bool> overflow_ {};
    std::unique_ptr<juce::MidiInput> device_;
    Str message_;
    std::unique_ptr<InstrumentPanel> instrument_;
    Button sound_, add_, open_, export_, apply_, cancel_, play_, record_, loop_, solo_, step_, snap_, undoButton_, redoButton_,
           quantize_, duplicate_, delete_, previous_, next_, zoomIn_, zoomOut_, up_, down_, rewind_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PianoRoll)
};
}
