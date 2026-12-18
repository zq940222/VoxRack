#pragma once

#include <juce_audio_devices/juce_audio_devices.h>
#include "ui/VoxRackLookAndFeel.h"

namespace voxrack {

struct MonitorRoute
{
    juce::String output, system;

    bool operator== (const MonitorRoute&) const = default;

    bool differs() const
    {
        return output.isNotEmpty() && system.isNotEmpty() && output != system;
    }

    juce::String description() const
    {
        return u8 ("耳返输出  ") + output + u8 ("    系统默认  ") + system
             + u8 ("\n听不到耳返？请在主输出中选择耳机连接的设备。若有意分开输出，可忽略此提示。");
    }

    // Message thread only. JUCE refreshes the device list on endpoint changes.
    // ASIO's preferred device, for example, isn't the OS playback default.
    static MonitorRoute read (juce::AudioDeviceManager& manager)
    {
        auto* device = manager.getCurrentAudioDevice();
        auto* type = manager.getCurrentDeviceTypeObject();
        if (! device || ! type || ! device->isPlaying() || device->getActiveOutputChannels().isZero())
            return {};

        const auto name = type->getTypeName();
        if (! name.startsWith ("Windows Audio") && name != "CoreAudio") return {};

        const auto outputs = type->getDeviceNames (false);
        const auto current = type->getIndexOfDevice (device, false);
        const auto preferred = type->getDefaultDeviceIndex (false);
        if (! juce::isPositiveAndBelow (current, outputs.size())
            || ! juce::isPositiveAndBelow (preferred, outputs.size())) return {};
        return { outputs[current], outputs[preferred] };
    }
};

// Retain the hint through pauses in speech. Reviewing it acknowledges just
// this pair of devices until monitoring is restarted or the route changes.
class MonitorRouteHint
{
public:
    void setRoute (const MonitorRoute& next)
    {
        if (route == next) return;
        route = next;
        signal = acknowledged = false;
        hits = 0;
    }

    void observe (float micDb, float monitorDb)
    {
        if (! route.differs() || acknowledged || signal) return;
        if (micDb > -60.f && monitorDb > -60.f)
        {
            if (++hits >= 3) signal = true;
        }
        else if (hits > 0) --hits;
    }

    void acknowledge() { acknowledged = true; }
    bool visible() const { return signal && ! acknowledged; }
    const MonitorRoute& devices() const { return route; }

private:
    MonitorRoute route;
    int hits = 0;
    bool signal = false, acknowledged = false;
};

} // namespace voxrack
