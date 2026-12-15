#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>

#include "VoxRackVersion.h"

#include <iostream>

namespace {

class VoxRackScaffoldTest final : public juce::UnitTest
{
public:
    VoxRackScaffoldTest()
        : juce::UnitTest ("VoxRackScaffoldTest", "Scaffold")
    {
    }

    void runTest() override
    {
        beginTest ("Core library version is available");
        {
            const juce::String version (voxrack::getAppVersion());
            expect (version.isNotEmpty(), "VoxRack app version should not be empty");
        }

        beginTest ("AudioFormatManager registers WAV, MP3, and FLAC formats");
        {
            juce::AudioFormatManager formatManager;
            formatManager.registerBasicFormats();

            expect (formatManager.findFormatForFileExtension ("wav") != nullptr,
                    "WAV format should be registered");
            expect (formatManager.findFormatForFileExtension ("mp3") != nullptr,
                    "MP3 format should be registered");
            expect (formatManager.findFormatForFileExtension ("flac") != nullptr,
                    "FLAC format should be registered");
        }

        beginTest ("AudioBuffer<float> allocates and clears cleanly");
        {
            constexpr int numChannels = 2;
            constexpr int numSamples = 512;

            juce::AudioBuffer<float> buffer (numChannels, numSamples);
            expectEquals (buffer.getNumChannels(), numChannels);
            expectEquals (buffer.getNumSamples(), numSamples);

            buffer.clear();
            for (int ch = 0; ch < numChannels; ++ch)
            {
                const auto* data = buffer.getReadPointer (ch);
                for (int i = 0; i < numSamples; ++i)
                    expectEquals (data[i], 0.0f);
            }

            buffer.setSample (0, 0, 0.5f);
            buffer.setSample (1, numSamples - 1, -0.75f);
            expectWithinAbsoluteError (buffer.getMagnitude (0, numSamples), 0.75f, 1.0e-6f);

            buffer.clear();
            expectEquals (buffer.getMagnitude (0, numSamples), 0.0f);
        }
    }
};

static VoxRackScaffoldTest voxRackScaffoldTest;

} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    juce::UnitTestRunner runner;
    runner.setAssertOnFailure (false);
    runner.runAllTests();

    int totalTests = 0;
    int totalPasses = 0;
    int totalFailures = 0;

    for (int i = 0; i < runner.getNumResults(); ++i)
    {
        if (const auto* result = runner.getResult (i))
        {
            ++totalTests;
            totalPasses += result->passes;
            totalFailures += result->failures;

            // On Windows JUCE's default logger goes to the debugger, outside CI logs.
            for (const auto& message : result->messages)
                std::cerr << result->unitTestName << " / " << result->subcategoryName
                          << " - " << message << '\n';
        }
    }

    std::cout << "VoxRackTests: " << totalTests << " test(s), "
              << totalPasses << " assertion(s) passed, "
              << totalFailures << " failure(s).\n";

    return totalFailures == 0 ? 0 : 1;
}
