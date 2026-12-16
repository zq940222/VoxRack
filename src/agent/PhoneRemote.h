#pragma once
#include "state/LiveControl.h"

namespace voxrack {
// Independent from the privileged localhost CLI server. The network thread
// can enqueue only allowlisted gestures and never touches the engine or UI.
class PhoneRemote final : private juce::Thread
{
public:
    PhoneRemote();
    ~PhoneRemote() override;
    static bool local (juce::String);
    bool start (juce::String address);
    void stop();
    void rotate();
    bool running() const { return isThreadRunning(); }
    int port() const { return port_; }
    juce::String url() const { return "http://" + host_; }
    juce::String code() const;
    void publish (const juce::var&);
    std::vector<LiveCommand> take();
    bool connected() const;
private:
    void run() override;
    void handle (juce::StreamingSocket&);
    juce::StreamingSocket listener_;
    int port_ = 0;
    juce::String host_;
    mutable juce::CriticalSection lock_;
    juce::String token_, state_ { "{}" };
    std::vector<LiveCommand> queue_;
    double lastSeen_ = 0;
};
}
