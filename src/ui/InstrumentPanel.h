#pragma once
#include "audio/RecordingStudio.h"
#include "ui/VoxRackLookAndFeel.h"

namespace voxrack {
class InstrumentPanel final : public juce::Component
{
public:
    InstrumentPanel (StudioTransport&, const StudioTake&, int lane, int cursor);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;
    void tick();
    void stop();
    void audition (int pitch, int velocity = 100);
    void importSample (const juce::File&);
    bool closed() const { return closed_; }
    bool accepted() const { return accepted_; }
    const MidiPattern& result() const { return pattern_; }
private:
    using Rect = juce::Rectangle<int>;
    using Str = juce::String;
    using Button = juce::TextButton;
    void configure();
    void edited (bool ok = true);
    void play (bool resume = false);
    void finish (bool apply);
    void drawDrums (juce::Graphics&);
    void drawKeys (juce::Graphics&);
    Rect cell (int row, int column) const;
    Rect key (int semitone) const;
    int base() const;
    StudioTransport& transport_;
    const StudioTake& take_;
    const int lane_;
    MidiClockMap clock_;
    MidiPattern pattern_;
    Instrument& sound_;
    Instrument sampler_;
    std::shared_ptr<const SampleData> data_;
    std::unique_ptr<juce::FileChooser> chooser_;
    std::array<juce::Slider, 5> controls_;
    std::array<Str, 5> labels_;
    juce::ComboBox kind_, mode_, rhythm_;
    Button apply_, cancel_, play_, load_, reverse_, prev_, next_, copy_, fill_, clear_;
    int page_, head_ = -1, pressed_ = -1;
    bool closed_ = false, accepted_ = false, running_ = false;
    Str message_;
    Rect canvas_, keys_, status_, pageLabel_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (InstrumentPanel)
};
}
