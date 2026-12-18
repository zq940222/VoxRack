#import <AppKit/AppKit.h>
#include "audio/VoxRackEngine.h"

namespace voxrack {

// CoreAudio can stop delivering callbacks without notifying the device
// manager first. Close and finalise the take while the app can still run.
struct VoxRackEngine::PowerMonitor final : private juce::Timer
{
    explicit PowerMonitor (VoxRackEngine& owner) : engine (owner) {}

    void observe (std::weak_ptr<PowerMonitor> weak)
    {
        auto* center = NSWorkspace.sharedWorkspace.notificationCenter;
        sleepToken = [center addObserverForName:NSWorkspaceWillSleepNotification object:nil
                         queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification*)
        {
            if (auto self = weak.lock()) self->sleep();
        }];
        wakeToken = [center addObserverForName:NSWorkspaceDidWakeNotification object:nil
                        queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification*)
        {
            if (auto self = weak.lock()) self->wake();
        }];
    }

    ~PowerMonitor() override
    {
        stopTimer();
        auto* center = NSWorkspace.sharedWorkspace.notificationCenter;
        [center removeObserver:sleepToken];
        [center removeObserver:wakeToken];
    }

    void setSleeping (bool value)
    {
        asleep = value;
        engine.getPluginRack().setSystemSleeping (value);
        engine.console().setSystemSleeping (value);
    }

    void sleep()
    {
        if (asleep) return;
        stopTimer();
        auto& dm = engine.getPrimaryDeviceManager();
        if (dm.getCurrentAudioDevice())
        {
            setup = dm.getAudioDeviceSetup();
            deviceType = dm.getCurrentAudioDeviceType();
            reopen = true;
        }
        setSleeping (true);
        dm.closeAudioDevice();
        // A previously stopped driver may no longer issue its stop callback.
        if (engine.getRecorder().isRecording() || engine.getMixerParams().softwareMonitorEnabled
            || engine.streamPreview())
            engine.audioDeviceStopped();
    }

    void wake()
    {
        if (! asleep) return;
        setSleeping (false);
        if (! reopen) return;
        attempts = 10;
        startTimer (500);
    }

    void timerCallback() override
    {
        auto& dm = engine.getPrimaryDeviceManager();
        // Never replace a manual reconnection or substitute the current default
        // mic. Give the original driver a bounded window to reappear.
        if (! dm.getCurrentAudioDevice() && dm.getCurrentAudioDeviceType() == deviceType
            && ! engine.getRecorder().isRecording())
        {
            if (auto* type = dm.getCurrentDeviceTypeObject()) type->scanForDevices();
            const auto error = dm.setAudioDeviceSetup (setup, false);
            auto* device = dm.getCurrentAudioDevice();
            if (error.isNotEmpty() || ! device || ! device->isPlaying())
            {
                dm.closeAudioDevice();
                if (--attempts > 0) return;
            }
        }
        stopTimer();
        reopen = false;
    }

    VoxRackEngine& engine;
    id sleepToken = nil, wakeToken = nil;
    juce::AudioDeviceManager::AudioDeviceSetup setup;
    juce::String deviceType;
    int attempts = 0;
    bool asleep = false, reopen = false;
};

void VoxRackEngine::watchSystemPower()
{
    powerMonitor_ = std::make_shared<PowerMonitor> (*this);
    powerMonitor_->observe (powerMonitor_);
}

} // namespace voxrack
