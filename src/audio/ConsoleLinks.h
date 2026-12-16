#pragma once
#include "audio/MixConsole.h"

namespace voxrack {
class DesktopCapture
{
public:
    virtual ~DesktopCapture() = default;
    virtual juce::String status() const = 0;
    virtual bool running() const = 0;
    static std::unique_ptr<DesktopCapture> start (std::shared_ptr<DriftCompensatedFifo>);
};

class MixConsole::Links
{
public:
    enum Port { desktop, guest, output };
    Links();
    ~Links();
    void prepare (double rate, int block);
    bool connect (Port, const juce::String& type, const juce::String& name);
    void disconnect (Port);
    juce::String status (Port) const;
    bool online (Port) const;
    bool separateReturn() const noexcept;
    void read (Port, Buffer&) noexcept;
    void silence (bool) noexcept;
    void send (const Buffer&) noexcept;
private:
    struct Endpoint;
    std::unique_ptr<Endpoint> endpoints_[3];
};
}
