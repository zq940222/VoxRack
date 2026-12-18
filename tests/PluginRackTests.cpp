#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "hosting/PluginManager.h"
#include "hosting/PluginRack.h"

#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

namespace {

constexpr double kSampleRate = 48000.0;
constexpr int kBlockSize = 256;

class MockGainPlugin : public juce::AudioPluginInstance
{
public:
    MockGainPlugin (float initialGain,
                    int latencySamples,
                    juce::String pluginName = "MockGain",
                    bool enableEditor = false,
                    std::atomic<int>* editorDestroyedCounter = nullptr)
        : juce::AudioPluginInstance (BusesProperties()
                                         .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                         .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
          gain_ (initialGain),
          name_ (std::move (pluginName)),
          enableEditor_ (enableEditor),
          editorDestroyedCounter_ (editorDestroyedCounter)
    {
        setLatencySamples (latencySamples);
    }

    float getGain() const noexcept { return gain_.load (std::memory_order_acquire); }
    void setGain (float g) noexcept { gain_.store (g, std::memory_order_release); }

    int getPrepareCount() const noexcept { return prepareCount_.load (std::memory_order_acquire); }
    double getLastSampleRate() const noexcept { return lastSampleRate_.load (std::memory_order_acquire); }
    int getLastBlockSize() const noexcept { return lastBlockSize_.load (std::memory_order_acquire); }

    void fillInPluginDescription (juce::PluginDescription& desc) const override
    {
        desc.name = name_;
        desc.descriptiveName = name_;
        desc.pluginFormatName = "MockFormat";
        desc.category = "Effect";
        desc.manufacturerName = "VoxRackTests";
        desc.version = "1.0.0";
        desc.fileOrIdentifier = "mock://" + name_;
        desc.uniqueId = name_.hashCode();
        desc.isInstrument = false;
        desc.numInputChannels = 2;
        desc.numOutputChannels = 2;
    }

    const juce::String getName() const override { return name_; }

    void prepareToPlay (double sampleRate, int maximumExpectedSamplesPerBlock) override
    {
        if (name_ == "Only48k" && ! juce::approximatelyEqual (sampleRate, kSampleRate)) throw 42;
        lastSampleRate_.store (sampleRate, std::memory_order_release);
        lastBlockSize_.store (maximumExpectedSamplesPerBlock, std::memory_order_release);
        prepareCount_.fetch_add (1, std::memory_order_acq_rel);
    }

    void releaseResources() override { if (name_ == "ReleaseError") throw 42; }

    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        if (name_ == "Exception") throw 42;
        const float g = gain_.load (std::memory_order_acquire);
        buffer.applyGain (g);
    }

    juce::AudioProcessorEditor* createEditor() override
    {
        if (! enableEditor_)
            return nullptr;

        class MockEditor final : public juce::AudioProcessorEditor
        {
        public:
            MockEditor (juce::AudioProcessor& proc, std::atomic<int>* counter)
                : juce::AudioProcessorEditor (proc), counter_ (counter)
            {
                setSize (120, 80);
            }

            ~MockEditor() override
            {
                if (counter_ != nullptr)
                    counter_->fetch_add (1, std::memory_order_acq_rel);
            }

        private:
            std::atomic<int>* counter_ = nullptr;
        };

        return new MockEditor (*this, editorDestroyedCounter_);
    }

    bool hasEditor() const override { return enableEditor_; }

    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override
    {
        if (name_ == "SaveError") throw 42;
        const float g = gain_.load (std::memory_order_acquire);
        destData.setSize (sizeof (float), true);
        std::memcpy (destData.getData(), &g, sizeof (float));
    }

    void setStateInformation (const void* data, int sizeInBytes) override
    {
        if (name_ == "LoadError") throw 42;
        if (data != nullptr && sizeInBytes >= static_cast<int> (sizeof (float)))
        {
            float g = 1.0f;
            std::memcpy (&g, data, sizeof (float));
            gain_.store (g, std::memory_order_release);
        }
    }

private:
    std::atomic<float> gain_ { 1.0f };
    juce::String name_;
    bool enableEditor_ = false;
    std::atomic<int>* editorDestroyedCounter_ = nullptr;
    std::atomic<int> prepareCount_ { 0 };
    std::atomic<double> lastSampleRate_ { 0.0 };
    std::atomic<int> lastBlockSize_ { 0 };
};

class RackProducerTests final : public juce::UnitTest
{
public:
    RackProducerTests() : UnitTest ("Rack producer", "Scheduling") {}

    void runTest() override
    {
        beginTest ("Overlapping callbacks cannot enter the same rack twice or block other racks");
        struct Reentrant final : MockGainPlugin
        {
            Reentrant() : MockGainPlugin (0.5f, 7) {}
            std::function<void()> onFirst;
            int calls = 0;
            void processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer& midi) override
            {
                if (++calls == 1) onFirst();
                MockGainPlugin::processBlock (b, midi);
            }
        };
        voxrack::PluginRack rack, neighbour;
        rack.prepare (48000, 128);
        neighbour.prepare (48000, 128);
        auto instance = std::make_unique<Reentrant>();
        auto* plugin = instance.get();
        juce::AudioBuffer<float> outer (2, 128), nested (2, 128), other (2, 128), prefix (2, 128);
        for (auto* buffer : { &outer, &nested, &other })
            for (int c = 0; c < 2; ++c) std::fill_n (buffer->getWritePointer (c), 128, 1.0f);
        plugin->onFirst = [&]
        {
            expectEquals (rack.getTotalLatencySamples(), 7);
            expect (! rack.process (nested, &prefix));
            neighbour.process (other);
        };
        expect (rack.setSlotInstance (0, std::move (instance), "A", "a"));
        expect (neighbour.setSlotInstance (0, std::make_unique<MockGainPlugin> (0.25f, 0), "B", "b"));
        rack.process (outer);
        expectEquals (plugin->calls, 1);
        expectEquals (nested.getSample (0, 0), 1.0f);
        expectEquals (outer.getSample (0, 0), 0.5f);
        expectEquals (other.getSample (0, 0), 0.25f);
        rack.process (outer);
        expectEquals (plugin->calls, 2);
    }
};
static RackProducerTests rackProducerTests;

class MockPluginFormat final : public juce::AudioPluginFormat
{
public:
    juce::String getName() const override { return "MockFormat"; }

    void findAllTypesForFile (juce::OwnedArray<juce::PluginDescription>&, const juce::String&) override {}
    bool fileMightContainThisPluginType (const juce::String& fileOrIdentifier) override
    {
        return fileOrIdentifier.startsWith ("mock://");
    }
    juce::String getNameOfPluginFromIdentifier (const juce::String& fileOrIdentifier) override { return fileOrIdentifier; }
    bool pluginNeedsRescanning (const juce::PluginDescription&) override { return false; }
    juce::StringArray searchPathsForPlugins (const juce::FileSearchPath&, bool, bool) override { return {}; }
    bool doesPluginStillExist (const juce::PluginDescription&) override { return true; }
    juce::FileSearchPath getDefaultLocationsToSearch() override { return {}; }
    bool canScanForPlugins() const override { return false; }
    bool isTrivialToScan() const override { return true; }

protected:
    void createPluginInstance (const juce::PluginDescription& description,
                               double initialSampleRate,
                               int initialBufferSize,
                               PluginCreationCallback callback) override
    {
        if (description.pluginFormatName != "MockFormat")
        {
            callback (nullptr, "Not a MockFormat plugin");
            return;
        }

        auto instance = std::make_unique<MockGainPlugin> (1.0f, 32, description.name);
        instance->prepareToPlay (initialSampleRate, initialBufferSize);
        callback (std::move (instance), {});
    }

    bool requiresUnblockedMessageThreadDuringCreation (const juce::PluginDescription&) const override { return false; }
};

void fillConstant (juce::AudioBuffer<float>& buffer, float value)
{
    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        juce::FloatVectorOperations::fill (buffer.getWritePointer (ch), value, buffer.getNumSamples());
}

void flushMessageQueue()
{
    juce::MessageManager::callAsync ([]
    {
        juce::MessageManager::getInstance()->stopDispatchLoop();
    });
    juce::MessageManager::getInstance()->runDispatchLoop();
}

void settleFade (voxrack::PluginRack& rack, double sampleRate, int blockSize)
{
    // Process > 25 ms so the 20 ms fade-out/fade-in envelope finishes completely
    const int blocks = static_cast<int> (std::ceil ((sampleRate * 0.030) / static_cast<double> (blockSize))) + 1;
    juce::AudioBuffer<float> scratch (2, blockSize);
    for (int i = 0; i < blocks; ++i)
    {
        fillConstant (scratch, 1.0f);
        rack.process (scratch);
    }
}

class PluginRackTests final : public juce::UnitTest
{
public:
    PluginRackTests()
        : juce::UnitTest ("PluginRackTests", "Hosting")
    {
    }

    void runTest() override
    {
        beginTest ("Device format failures isolate just one insert and retry only after successful preparation");
        {
            voxrack::PluginRack rack;
            rack.prepare (kSampleRate, kBlockSize);
            rack.setSlotInstance (0, std::make_unique<MockGainPlugin> (.25f, 64, "Only48k"), "A", "a");
            rack.setSlotInstance (1, std::make_unique<MockGainPlugin> (.5f, 16), "B", "b");
            try { rack.prepare (44100, 128); }
            catch (...) { expect (false, "prepare exception escaped"); }
            expect (rack.slotFailed (0) && rack.takeFault());
            rack.setSlotBypassed (0, false);
            expect (rack.isSlotBypassed (0));
            expectEquals (rack.getTotalLatencySamples(), 16);
            juce::AudioBuffer<float> block (2,128);
            fillConstant (block, 1);
            rack.process (block);
            expectWithinAbsoluteError (block.getSample (0,0), .5f, .0001f);
            try { expect (! rack.setSlotInstance (1, std::make_unique<MockGainPlugin> (1,0,"Only48k"), "C", "c")); }
            catch (...) { expect (false, "replacement exception escaped"); }
            expectEquals (rack.getSlotIdentifier (1), juce::String ("b"));
            rack.prepare (kSampleRate, kBlockSize);
            expect (rack.isSlotBypassed (0));
            rack.setSlotBypassed (0, false);
            expectEquals (rack.getTotalLatencySamples(), 80);
        }
        beginTest ("Faulty state and cleanup callbacks cannot interrupt other slots");
        {
            voxrack::PluginRack rack;
            rack.prepare (kSampleRate, kBlockSize);
            rack.setSlotInstance (0, std::make_unique<MockGainPlugin> (1,0,"SaveError"), "A", "a");
            rack.setSlotInstance (1, std::make_unique<MockGainPlugin> (1,64,"LoadError"), "B", "b");
            rack.setSlotInstance (2, std::make_unique<MockGainPlugin> (1,0,"ReleaseError"), "C", "c");
            try
            {
                const auto saved = rack.captureSnapshots();
                expect (saved[0].bypassed && saved[0].stateBase64.isEmpty());
                expect (saved[2].stateBase64.isNotEmpty());
                expect (rack.takeSnapshotError() && ! rack.isSlotBypassed (0));
            }
            catch (...) { expect (false, "save exception escaped"); }
            expect (! rack.restoreSlotState (1, "AAAAAA=="));
            expect (rack.slotFailed (1) && rack.getTotalLatencySamples() == 0);
            try { rack.clearSlot (2); }
            catch (...) { expect (false, "release exception escaped"); }
            expect (! rack.isSlotOccupied (2));
        }
        beginTest ("Non-finite plug-in output restores input and bypasses the failed instance");
        {
            voxrack::PluginRack rack;
            rack.prepare (kSampleRate, kBlockSize);
            auto plugin = std::make_unique<MockGainPlugin> (std::numeric_limits<float>::quiet_NaN(), 128);
            auto* raw = plugin.get();
            rack.setSlotInstance (0, std::move (plugin), "Broken", "broken");
            juce::AudioBuffer<float> block (2,kBlockSize);
            for (int i = 0; i < kBlockSize; ++i)
                for (int c=0; c<2; ++c) block.setSample (c,i,.25f);
            rack.process (block);
            expectWithinAbsoluteError (block.getSample (0,0),.25f,.0001f);
            expect (rack.isSlotBypassed (0));
            expectEquals (rack.getTotalLatencySamples(), 0);
            expect (rack.captureSnapshots().front().bypassed);
            raw->setGain (.5f);
            rack.process (block);
            expectWithinAbsoluteError (block.getSample (1,0),.25f,.0001f);
            rack.setSlotBypassed (0,false);
            expect (! rack.isSlotBypassed (0));
            expectEquals (rack.getTotalLatencySamples(), 128);
        }
        beginTest ("A throwing processor is isolated and reports its fault once");
        {
            voxrack::PluginRack rack;
            rack.prepare (kSampleRate, kBlockSize);
            rack.setSlotInstance (0, std::make_unique<MockGainPlugin> (1,128,"Exception"), "Throw", "throw");
            juce::AudioBuffer<float> block (2,kBlockSize);
            block.clear();
            block.setSample (0,4,.125f);
            juce::AudioBuffer<float> prefix (2,kBlockSize);
            expect (! rack.process (block, &prefix), "Failed insert cannot be the low-latency tap");
            expect (rack.slotFailed (0) && rack.takeFault());
            expectWithinAbsoluteError (block.getSample (0,4),.125f,.0001f);
            rack.process (block);
            expect (! rack.takeFault());
            rack.moveSlot (0,1);
            expect (rack.slotFailed (1) && ! rack.slotFailed (0));
        }
        beginTest ("Slot load and latency follow the active instance through moves and bypass");
        {
            voxrack::PluginRack rack;
            rack.prepare (kSampleRate, kBlockSize);
            rack.setSlotInstance (0, std::make_unique<MockGainPlugin> (0.9f, 96), "gain", "gain");
            juce::AudioBuffer<float> block (2, kBlockSize);
            block.clear();
            for (int i = 0; i < 100; ++i)
                rack.process (block);
            expect (rack.performance (0).loadPercent > 0.0f);
            rack.moveSlot (0, 1);
            expectEquals (rack.performance (1).latency, 96);
            expectEquals (rack.performance (0).latency, 0);
            rack.setSlotBypassed (1, true);
            expectEquals (rack.performance (1).loadPercent, 0.0f);
            expectEquals (rack.performance (1).latency, 0);
        }
        testCascadedGainAndLatency();
        testBypassMoveSlotAndFadeEnvelope();
        testSnapshotsRestoreAndCorruptGracefulDegradation();
        testPluginManagerPersistenceAndDeadMansPedal();
        testEditorWindowDeferredCloseSafety();
        testConcurrentProcessAndSlotMutationSafety();
    }

private:
    static juce::File makeTempDir (const juce::String& suffix)
    {
        auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                       .getChildFile ("VoxRackPluginTests_" + suffix + "_" + juce::Uuid().toString());
        dir.createDirectory();
        return dir;
    }

    void testCascadedGainAndLatency()
    {
        beginTest ("Two mock plugins apply cascaded gain and sum latency samples");

        voxrack::PluginRack rack;
        expectEquals (rack.getNumSlots(), voxrack::PluginRack::kDefaultSlots);

        rack.prepare (kSampleRate, kBlockSize);

        auto pluginA = std::make_unique<MockGainPlugin> (0.5f, 64, "GainA");
        auto* rawA = pluginA.get();
        auto pluginB = std::make_unique<MockGainPlugin> (0.5f, 128, "GainB");
        auto* rawB = pluginB.get();

        rack.setSlotInstance (0, std::move (pluginA), "GainA", "mock://GainA");
        rack.setSlotInstance (1, std::move (pluginB), "GainB", "mock://GainB");

        expect (rack.isSlotOccupied (0), "Slot 0 should be occupied");
        expect (rack.isSlotOccupied (1), "Slot 1 should be occupied");
        expect (! rack.isSlotOccupied (2), "Slot 2 should be empty");
        expectEquals (rack.getSlotDisplayName (0), juce::String ("GainA"));
        expectEquals (rack.getSlotIdentifier (1), juce::String ("mock://GainB"));

        expect (rawA->getPrepareCount() >= 1, "Plugin A should be prepared on insert");
        expectWithinAbsoluteError (rawA->getLastSampleRate(), kSampleRate, 1.0e-6);
        expectEquals (rawB->getLastBlockSize(), kBlockSize);

        expectEquals (rack.getTotalLatencySamples(), 192, "Total latency must equal sum of slot latencies");

        juce::AudioBuffer<float> buffer (2, kBlockSize);
        fillConstant (buffer, 1.0f);
        rack.process (buffer);

        expectWithinAbsoluteError (buffer.getSample (0, kBlockSize - 1), 0.25f, 1.0e-5f);
        expectWithinAbsoluteError (buffer.getSample (1, kBlockSize - 1), 0.25f, 1.0e-5f);
    }

    void testBypassMoveSlotAndFadeEnvelope()
    {
        beginTest ("Bypass skips gain, moveSlot swaps cleanly, and chain swap applies 20ms fade");

        voxrack::PluginRack rack;
        rack.prepare (kSampleRate, kBlockSize);

        rack.setSlotInstance (0, std::make_unique<MockGainPlugin> (0.5f, 64, "PluginA"), "PluginA", "mock://PluginA");
        rack.setSlotInstance (1, std::make_unique<MockGainPlugin> (0.25f, 128, "PluginB"), "PluginB", "mock://PluginB");

        // Initial steady-state block (cascaded 0.5 * 0.25 = 0.125)
        juce::AudioBuffer<float> buffer (2, kBlockSize);
        fillConstant (buffer, 1.0f);
        rack.process (buffer);
        expectWithinAbsoluteError (buffer.getSample (0, kBlockSize - 1), 0.125f, 1.0e-5f);

        // Bypass slot 0 -> triggers 20ms fade-out/fade-in and skips slot 0 gain & latency
        rack.setSlotBypassed (0, true);
        expect (rack.isSlotBypassed (0), "Slot 0 should report bypassed");
        expectEquals (rack.getTotalLatencySamples(), 128, "Bypassed slot latency should not be counted");

        // Capture 1280 samples (~26.7 ms) across the 20 ms fade (960 samples at 48 kHz)
        float prevSample = 0.125f;
        float firstSampleAfterSwap = 0.0f;
        float maxSampleStep = 0.0f;
        float minMidFade = 1.0f;
        for (int b = 0; b < 5; ++b)
        {
            fillConstant (buffer, 1.0f);
            rack.process (buffer);
            for (int s = 0; s < kBlockSize; ++s)
            {
                const float sample = buffer.getSample (0, s);
                if (b == 0 && s == 0)
                    firstSampleAfterSwap = sample;

                maxSampleStep = std::max (maxSampleStep, std::abs (sample - prevSample));
                prevSample = sample;
                minMidFade = std::min (minMidFade, std::abs (sample));
            }
        }
        expectWithinAbsoluteError (firstSampleAfterSwap, 0.125f, 0.01f);
        expect (maxSampleStep < 0.01f, "Swap fade-out/fade-in must not introduce a step discontinuity at sample 0 or block boundaries");
        expect (minMidFade < 0.005f, "20ms fade-out/fade-in around chain swap should dip to zero at midpoint");

        // After fade settles, only slot 1 (0.25) should be active
        fillConstant (buffer, 1.0f);
        rack.process (buffer);
        expectWithinAbsoluteError (buffer.getSample (0, kBlockSize - 1), 0.25f, 1.0e-5f);

        // Swap slots 0 and 1
        expect (rack.moveSlot (0, 1), "moveSlot(0, 1) should return true");
        expect (! rack.moveSlot (-1, 0), "Out-of-range moveSlot should return false");
        expect (! rack.moveSlot (0, 99), "Out-of-range moveSlot should return false");

        expectEquals (rack.getSlotDisplayName (0), juce::String ("PluginB"));
        expectEquals (rack.getSlotDisplayName (1), juce::String ("PluginA"));
        expect (! rack.isSlotBypassed (0), "Moved PluginB in slot 0 should remain unbypassed");
        expect (rack.isSlotBypassed (1), "Moved PluginA in slot 1 should remain bypassed");

        // Unbypass slot 1 (PluginA) and verify cascaded gain returns after fade
        rack.setSlotBypassed (1, false);
        expectEquals (rack.getTotalLatencySamples(), 192);
        settleFade (rack, kSampleRate, kBlockSize);

        fillConstant (buffer, 1.0f);
        rack.process (buffer);
        expectWithinAbsoluteError (buffer.getSample (0, kBlockSize - 1), 0.125f, 1.0e-5f);

        // Clear both slots -> unity pass-through and 0 latency
        rack.clearSlot (0);
        rack.clearSlot (1);
        expect (! rack.isSlotOccupied (0));
        expect (! rack.isSlotOccupied (1));
        expectEquals (rack.getTotalLatencySamples(), 0);

        settleFade (rack, kSampleRate, kBlockSize);
        fillConstant (buffer, 0.8f);
        rack.process (buffer);
        expectWithinAbsoluteError (buffer.getSample (0, kBlockSize - 1), 0.8f, 1.0e-5f);
    }

    void testSnapshotsRestoreAndCorruptGracefulDegradation()
    {
        beginTest ("captureSnapshots captures Base64 state and degrades gracefully on unknown/corrupt data");

        voxrack::PluginManager manager;
        manager.getFormatManager().addFormat (std::make_unique<MockPluginFormat>());

        // Register a known MockGainPlugin description in manager
        MockGainPlugin templatePlugin (0.375f, 32, "SavedGain");
        juce::PluginDescription desc;
        templatePlugin.fillInPluginDescription (desc);
        manager.getKnownPlugins().addType (desc);
        const juce::String knownId = desc.createIdentifierString();

        voxrack::PluginRack rack;
        rack.prepare (kSampleRate, kBlockSize);
        rack.setSlotInstance (0, std::make_unique<MockGainPlugin> (0.375f, 32, "SavedGain"), "SavedGain", knownId);
        rack.setSlotBypassed (0, true);

        const auto snapshots = rack.captureSnapshots();
        expectEquals (static_cast<int> (snapshots.size()), voxrack::PluginRack::kDefaultSlots);
        expectEquals (snapshots[0].identifierString, knownId);
        expectEquals (snapshots[0].name, juce::String ("SavedGain"));
        expect (snapshots[0].bypassed, "Snapshot should preserve bypass flag");
        expect (snapshots[0].stateBase64.isNotEmpty(), "Snapshot should capture non-empty Base64 state");

        // Direct restoreSlotState on a fresh plugin instance
        rack.setSlotInstance (1, std::make_unique<MockGainPlugin> (1.0f, 32, "FreshGain"), "FreshGain", knownId);
        expect (rack.restoreSlotState (1, snapshots[0].stateBase64), "Valid Base64 state should restore cleanly");
        expect (! rack.restoreSlotState (1, "!!!corrupt_base64@@@"), "Corrupt Base64 must return false without throwing");
        expect (! rack.restoreSlotState (2, snapshots[0].stateBase64), "Empty slot must return false");

        // Verify restored gain on slot 1 (slot 0 is bypassed)
        settleFade (rack, kSampleRate, kBlockSize);
        juce::AudioBuffer<float> buffer (2, kBlockSize);
        fillConstant (buffer, 1.0f);
        rack.process (buffer);
        expectWithinAbsoluteError (buffer.getSample (0, kBlockSize - 1), 0.375f, 1.0e-5f);

        // Test applySnapshots with:
        //   slot 0: unknown/corrupt identifierString -> empty slot
        //   slot 1: known plugin + corrupt Base64 -> empty slot
        //   slot 2: known plugin + valid Base64 + bypassed=true -> restored cleanly
        std::vector<voxrack::PluginSlotSnapshot> mixedSnapshots (4);
        mixedSnapshots[0].identifierString = "NonExistentFormat-corrupt-id-12345";
        mixedSnapshots[0].name = "MissingPlugin";
        mixedSnapshots[0].stateBase64 = snapshots[0].stateBase64;

        mixedSnapshots[1].identifierString = knownId;
        mixedSnapshots[1].name = "CorruptStatePlugin";
        mixedSnapshots[1].stateBase64 = "###INVALID_BASE64###";

        mixedSnapshots[2] = snapshots[0]; // valid knownId, valid Base64 (0.375f), bypassed=true

        // Chain import is strict, unlike best-effort session recovery. Even a failure
        // after one successful instantiation must leave the current rack intact.
        auto damaged = snapshots;
        damaged[1] = mixedSnapshots[1];
        expect (! rack.applySnapshots (damaged, &manager, true));
        expect (rack.isSlotBypassed (0) && rack.getSlotDisplayName (1) == "FreshGain");
        expect (rack.applySnapshots (snapshots, &manager, true));
        expect (rack.isSlotBypassed (0) && ! rack.isSlotOccupied (1));
        expectEquals (rack.captureSnapshots()[0].stateBase64, snapshots[0].stateBase64);

        rack.applySnapshots (mixedSnapshots, &manager);

        expect (! rack.isSlotOccupied (0), "Unknown identifierString must degrade to empty slot");
        expect (! rack.isSlotOccupied (1), "Corrupt Base64 must degrade to empty slot");
        expect (rack.isSlotOccupied (2), "Valid known plugin snapshot must instantiate and restore");
        expect (rack.isSlotBypassed (2), "Restored slot must preserve bypassed state");

        rack.setSlotBypassed (2, false);
        settleFade (rack, kSampleRate, kBlockSize);
        fillConstant (buffer, 1.0f);
        rack.process (buffer);
        expectWithinAbsoluteError (buffer.getSample (0, kBlockSize - 1), 0.375f, 1.0e-5f);
    }

    void testPluginManagerPersistenceAndDeadMansPedal()
    {
        beginTest ("PluginManager registers formats, persists KnownPluginList XML + blacklist, and handles dead man's pedal");

        const juce::File tempDir = makeTempDir ("manager");

        {
            voxrack::PluginManager manager;

            bool hasVst3 = false;
            bool hasAu = false;
            for (const auto* format : manager.getFormatManager().getFormats())
            {
                if (format->getName().containsIgnoreCase ("VST3"))
                    hasVst3 = true;
                if (format->getName().containsIgnoreCase ("AudioUnit"))
                    hasAu = true;
            }

            expect (hasVst3, "VST3 format must be registered");
#if JUCE_MAC
            expect (hasAu, "AudioUnit format must be registered on macOS");
#else
            juce::ignoreUnused (hasAu);
#endif

            juce::PluginDescription desc;
            desc.name = "TestVocalComp";
            desc.descriptiveName = "TestVocalComp";
            desc.pluginFormatName = "VST3";
            desc.category = "Dynamics";
            desc.manufacturerName = "TestAudio";
            desc.version = "1.2.3";
            desc.fileOrIdentifier = "/Library/Audio/Plug-Ins/VST3/TestVocalComp.vst3";
            desc.uniqueId = 424242;
            desc.isInstrument = false;
            desc.numInputChannels = 2;
            desc.numOutputChannels = 2;

            manager.getKnownPlugins().addType (desc);
            manager.getKnownPlugins().addToBlacklist ("/Library/Audio/Plug-Ins/VST3/CrashingPlugin.vst3");
            manager.saveState (tempDir);
        }

        {
            voxrack::PluginManager reloaded;
            reloaded.loadState (tempDir);

            expectEquals (reloaded.getKnownPlugins().getNumTypes(), 1, "Reloaded KnownPluginList should have 1 plugin");
            const auto types = reloaded.getKnownPlugins().getTypes();
            if (! types.isEmpty())
            {
                expectEquals (types[0].name, juce::String ("TestVocalComp"));
                expectEquals (types[0].fileOrIdentifier, juce::String ("/Library/Audio/Plug-Ins/VST3/TestVocalComp.vst3"));
            }

            const auto blacklist = reloaded.getKnownPlugins().getBlacklistedFiles();
            expect (blacklist.contains ("/Library/Audio/Plug-Ins/VST3/CrashingPlugin.vst3"),
                    "Reloaded blacklist must preserve blacklisted plugin path");

            // Simulate a crash during a previous scan by writing to the dead man's pedal file
            const juce::File dmp = reloaded.getDeadMansPedalFile (tempDir);
            expect (dmp.getParentDirectory() == tempDir, "Dead man's pedal file must live inside storageDir");
            dmp.replaceWithText ("/Library/Audio/Plug-Ins/VST3/HardCrasher.vst3\n");
        }

        {
            voxrack::PluginManager afterCrash;
            afterCrash.loadState (tempDir);
            expect (afterCrash.getKnownPlugins().getBlacklistedFiles().contains (
                        "/Library/Audio/Plug-Ins/VST3/HardCrasher.vst3"),
                    "Dead man's pedal entry from crashed scan must be blacklisted on next loadState");
            expect (! afterCrash.getDeadMansPedalFile (tempDir).existsAsFile(),
                    "Dead man's pedal file must be deleted after persisting crash blacklistings");
        }

            // Reload again without calling saveState() to confirm immediate XML persistence
        {
            voxrack::PluginManager afterSecondReload;
            afterSecondReload.loadState (tempDir);
            expect (afterSecondReload.getKnownPlugins().getBlacklistedFiles().contains (
                        "/Library/Audio/Plug-Ins/VST3/HardCrasher.vst3"),
                    "Crash-blacklisted plugin must remain persisted in known_plugins.xml across subsequent reloads");
            afterSecondReload.stopActiveScan();
            expect (! afterSecondReload.isScanning());
        }

        tempDir.deleteRecursively();
    }

    void testEditorWindowDeferredCloseSafety()
    {
        beginTest ("EditorWindow closeButtonPressed defers teardown off the call stack without use-after-free");

        std::atomic<int> destroyedCount { 0 };

        {
            voxrack::PluginRack rack;
            rack.prepare (kSampleRate, kBlockSize);
            rack.setSlotInstance (0,
                                  std::make_unique<MockGainPlugin> (1.0f, 0, "EditorPlugin", true, &destroyedCount),
                                  "EditorPlugin",
                                  "mock://EditorPlugin");

            rack.openEditorWindow (0);

            juce::DocumentWindow* editorWin = nullptr;
            for (int i = 0; i < juce::TopLevelWindow::getNumTopLevelWindows(); ++i)
            {
                if (auto* w = dynamic_cast<juce::DocumentWindow*> (juce::TopLevelWindow::getTopLevelWindow (i)))
                {
                    if (w->getName() == "EditorPlugin")
                    {
                        editorWin = w;
                        break;
                    }
                }
            }

            expect (editorWin != nullptr, "openEditorWindow should create a DocumentWindow for the plugin editor");
            if (editorWin != nullptr)
            {
                editorWin->closeButtonPressed();
                expectEquals (destroyedCount.load (std::memory_order_acquire),
                              0,
                              "EditorWindow must not self-destroy synchronously on closeButtonPressed call stack");
            }

            flushMessageQueue();
            expectEquals (destroyedCount.load (std::memory_order_acquire),
                          1,
                          "Deferred async teardown must destroy the EditorWindow cleanly");

            // Re-open while a close is pending must cancel pending close and keep window alive
            rack.openEditorWindow (0);
            editorWin = nullptr;
            for (int i = 0; i < juce::TopLevelWindow::getNumTopLevelWindows(); ++i)
            {
                if (auto* w = dynamic_cast<juce::DocumentWindow*> (juce::TopLevelWindow::getTopLevelWindow (i)))
                {
                    if (w->getName() == "EditorPlugin")
                    {
                        editorWin = w;
                        break;
                    }
                }
            }
            expect (editorWin != nullptr);
            if (editorWin != nullptr)
            {
                editorWin->closeButtonPressed();
                expect (! editorWin->isVisible(), "closeButtonPressed should hide window immediately");
                rack.openEditorWindow (0);
                expect (editorWin->isVisible(), "openEditorWindow while pending-close should re-show window");
            }
            flushMessageQueue();
            expectEquals (destroyedCount.load (std::memory_order_acquire),
                          1,
                          "Queued callAsync from cancelled close must be a no-op");
            if (editorWin != nullptr)
                expect (editorWin->isVisible(), "Re-opened window must stay alive after message queue flush");

            // Also verify destroying PluginRack while an async close is pending stays safe
            if (editorWin != nullptr)
                editorWin->closeButtonPressed();
        }

        // Pump pending async callback after PluginRack destruction (must be a safe no-op)
        flushMessageQueue();
        expectEquals (destroyedCount.load (std::memory_order_acquire), 2);
    }

    void testConcurrentProcessAndSlotMutationSafety()
    {
        beginTest ("Concurrent process() and slot add/bypass/move/clear/prepare stay race-free");

        voxrack::PluginRack rack;
        rack.prepare (kSampleRate, kBlockSize);

        std::atomic<bool> running { true };
        std::thread audioThread ([&]
        {
            juce::AudioBuffer<float> buf (2, kBlockSize);
            while (running.load (std::memory_order_acquire))
            {
                fillConstant (buf, 0.5f);
                rack.process (buf);
            }
        });

        for (int iter = 0; iter < 15; ++iter)
        {
            rack.setSlotInstance (0, std::make_unique<MockGainPlugin> (0.5f, 16, "A"), "A", "mock://A");
            rack.setSlotInstance (1, std::make_unique<MockGainPlugin> (0.25f, 32, "B"), "B", "mock://B");
            rack.setSlotBypassed (0, (iter % 2) == 0);
            rack.moveSlot (0, 1);
            if (iter % 5 == 0)
                rack.prepare (kSampleRate, kBlockSize);
            rack.clearSlot (0);
            rack.clearSlot (1);
        }

        running.store (false, std::memory_order_release);
        audioThread.join();

        expect (! rack.isSlotOccupied (0));
        expect (! rack.isSlotOccupied (1));
    }
};

static PluginRackTests pluginRackTests;

} // namespace
