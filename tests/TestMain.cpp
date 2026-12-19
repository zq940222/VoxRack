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

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juceInit;

   #if JUCE_MAC
    if (argc == 3 && (juce::String (argv[1]) == "--coreaudio-soak" || juce::String (argv[1]) == "--coreaudio-hotplug"
                      || juce::String (argv[1]) == "--coreaudio-load" || juce::String (argv[1]) == "--coreaudio-128"
                      || juce::String (argv[1]) == "--coreaudio-wake" || juce::String (argv[1]) == "--coreaudio-wake-live"))
    {
        extern int runCoreAudioTest (const juce::String&, int);
        return runCoreAudioTest (argv[1], juce::String (argv[2]).getIntValue());
    }
   #endif

    if (argc == 2 && juce::String (argv[1]) == "--long-recording")
    {
        extern int runLongRecording();
        return runLongRecording();
    }

    if (argc == 3 && (juce::String (argv[1]) == "--isolation-stress" || juce::String (argv[1]) == "--isolation-realtime"))
    {
        extern int runIsolationStress (int seconds, bool realtime);
        return runIsolationStress (juce::String (argv[2]).getIntValue(), juce::String (argv[1]) == "--isolation-realtime");
    }

    // JUCE logs to the debugger on Windows. Flush each test name to CI before it runs.
    struct ConsoleRunner final : juce::UnitTestRunner
    {
        void logMessage (const juce::String& message) override
        {
            std::cerr << message << std::endl;
        }
    } runner;
    runner.setAssertOnFailure (false);
    if (argc == 2 && juce::String (argv[1]) == "--isolation")
    {
        auto tests = juce::UnitTest::getTestsInCategory ("Scheduling");
        tests.addArray (juce::UnitTest::getTestsInCategory ("Recovery"));
        tests.addArray (juce::UnitTest::getTestsInCategory ("Isolation"));
        runner.runTests (tests);
    }
    else if (argc == 2 && juce::String (argv[1]) == "--live")
    {
        auto tests = juce::UnitTest::getTestsInCategory ("Live");
        for (auto* test : juce::UnitTest::getTestsInCategory ("Audio"))
            if (test->getName() == "BackingTrackTests") tests.add (test);
        runner.runTests (tests);
    }
    else if (argc == 2 && juce::String (argv[1]) == "--studio") runner.runTestsInCategory ("Studio");
    else if (argc == 2 && juce::String (argv[1]) == "--scheduling") runner.runTestsInCategory ("Scheduling");
    else if (argc == 2 && juce::String (argv[1]) == "--recovery") runner.runTestsInCategory ("Recovery");
    else runner.runAllTests();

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
