#include <juce_audio_processors/juce_audio_processors.h>
#include <thread>
#include "IsolationGate.h"

// This fixture is never installed. Fault injection requires the private test
// environment inherited by the specific child launched by PluginIsolationTests.
namespace {
class Effect final : public juce::AudioProcessor
{
public:
    Effect() : AudioProcessor (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo())
                                               .withOutput ("Out", juce::AudioChannelSet::stereo()))
    {
        if (config.containsChar ('|'))
        {
            const juce::File file (config.fromFirstOccurrenceOf ("|", false, false));
            gate = std::make_unique<juce::MemoryMappedFile> (file, juce::MemoryMappedFile::readWrite);
            if (! gate->getData() || gate->getSize() != sizeof (voxrack::test::IsolationGate)) std::_Exit (76);
        }
        if (mode == "scan") std::_Exit (71);
        if (mode == "slowStart") std::this_thread::sleep_for (std::chrono::seconds (2));
        setLatencySamples (7);
    }
    const juce::String getName() const override { return "VoxRackTestEffect"; }
    void prepareToPlay (double, int) override { setLatencySamples (7); }
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&) override
    {
        if (mode.startsWith ("load"))
        {
            const auto us = mode == "loadHardware" ? loadUs * b.getNumSamples() / 128 : loadUs;
            const auto end = std::chrono::steady_clock::now() + std::chrono::microseconds (us);
            while (std::chrono::steady_clock::now() < end) {}
        }
        // The first insert stalls. Only a second insert processing that same
        // stale block can see the delayed, attenuated marker.
        if (mode == "expireChain" && b.getNumSamples() > 7 && b.getSample (0, 7) == -0.4375f) std::_Exit (74);
        if ((mode == "stateExit" || mode == "snapshotExit") && b.getNumSamples() && b.getSample (0, 0) == -0.625f) gain = 0.25f;
        if (b.getNumSamples() && b.getSample (0, 0) == -0.875f)
        {
            if (mode == "exit" || mode == "stateExit" || mode == "loadExit") std::_Exit (72);
            if (mode == "hang" || mode == "loadHang") std::this_thread::sleep_for (std::chrono::seconds (30));
            if (mode == "busy")
            {
                // Exercise a stuck CPU-bound live worker, even when granted
                // realtime scheduling. Bound the fixture if the watchdog fails.
                const auto end = std::chrono::steady_clock::now() + std::chrono::seconds (2);
                while (std::chrono::steady_clock::now() < end) {}
            }
            if (gate)
            {
                auto& state = *static_cast<voxrack::test::IsolationGate*> (gate->getData());
                ++state.markers;
                // Bound a broken handshake independently of the host watchdog.
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds (600);
                while (! state.released)
                {
                    if (std::chrono::steady_clock::now() >= deadline) std::_Exit (77);
                    if (mode != "spin") std::this_thread::sleep_for (std::chrono::milliseconds (1));
                }
            }
            if (mode == "late" || mode == "expireChain") std::this_thread::sleep_for (std::chrono::milliseconds (75));
            if (mode == "spin")
            {
                const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds (75);
                while (std::chrono::steady_clock::now() < end) {}
            }
        }
        const float level = gain;
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            for (int c = 0; c < std::min (2, b.getNumChannels()); ++c)
            {
                const auto v = b.getSample (c, i);
                b.setSample (c, i, ring[c][index] * level);
                ring[c][index] = v;
            }
            index = (index + 1) % 7;
        }
    }
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override
    {
        if (mode == "frozenUi") std::this_thread::sleep_for (std::chrono::seconds (30));
        if (mode == "editor") std::_Exit (73);
        return new juce::GenericAudioProcessorEditor (*this);
    }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock& b) override
    {
        if (mode == "snapshotExit" && gain.load() == 0.25f) std::_Exit (75);
        if (mode == "slowState") std::this_thread::sleep_for (std::chrono::milliseconds (300));
        const float level = gain;
        b.append (&level, sizeof (level));
    }
    void setStateInformation (const void* data, int size) override
    {
        float level = 0;
        if (size == sizeof (level))
        {
            std::memcpy (&level, data, sizeof (level));
            if (level == 0.25f || level == 0.5f) gain = level;
        }
    }
private:
    std::atomic<float> gain { 0.5f };
    const int loadUs = juce::jlimit (125, 450,
        juce::SystemStats::getEnvironmentVariable ("VOXRACK_TEST_LOAD_US", "125").getIntValue());
    const juce::String config = juce::SystemStats::getEnvironmentVariable ("VOXRACK_TEST_EFFECT", {});
    const juce::String mode = config.upToFirstOccurrenceOf ("|", false, false);
    std::unique_ptr<juce::MemoryMappedFile> gate;
    float ring[2][7] {};
    int index = 0;
};
}
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Effect(); }
