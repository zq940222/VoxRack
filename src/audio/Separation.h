#pragma once
#include "audio/RecordingStudio.h"

namespace voxrack {

// One instance per background job. The GUI polls progress and may cancel.
struct Separation
{
    enum class Mode { vocals = 1, instrumental, pair, four };
    struct Input
    {
        juce::File file;
        StudioTake take;
        Frame first = 0, last = 0;
    };
    struct Runtime
    {
        juce::File python, model;
        static Runtime local();
        bool present() const;
    };

    static juce::String title (Mode);
    juce::Result install();
    juce::Result run (const Input&, Mode, const juce::File& library, const Runtime& = Runtime::local());
    std::atomic<bool> cancel {};
    std::atomic<float> progress {};
    juce::File output;
private:
    juce::Result launch (const juce::StringArray&, const char* error, const juce::File& meter = {}, Frame total = 0);
    juce::Result worker (const Runtime&, const juce::File&, const juce::String&, Frame total);
};
}
