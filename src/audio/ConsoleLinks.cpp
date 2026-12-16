#include "audio/ConsoleLinks.h"
#include <thread>

namespace voxrack {
#if ! JUCE_MAC && ! JUCE_WINDOWS
std::unique_ptr<DesktopCapture> DesktopCapture::start (std::shared_ptr<DriftCompensatedFifo>) { return {}; }
#endif

struct MixConsole::Links::Endpoint final : juce::AudioIODeviceCallback
{
    mutable juce::CriticalSection control;
    juce::AudioDeviceManager devices;
    std::unique_ptr<juce::AudioIODevice> device;
    std::unique_ptr<DesktopCapture> native;
    std::shared_ptr<DriftCompensatedFifo> fifo;
    std::atomic<int> active {};
    std::atomic<bool> live {}, external {}, silenced {};
    double rate = 48000;
    int block = 512;
    bool outputOnly = false;
    juce::String name, error;
    ~Endpoint() override { stop(); }
    void suspend()
    {
        live = false;
        while (active.load()) std::this_thread::yield();
    }
    void stop()
    {
        suspend();
        if (device) { device->stop(); device->close(); device.reset(); }
        native.reset();
        fifo.reset();
        external = false;
        name.clear();
        error.clear();
    }
    void audioDeviceAboutToStart (juce::AudioIODevice* dev) override
    {
        suspend();
        const auto sr = dev->getCurrentSampleRate();
        const int size = dev->getCurrentBufferSizeSamples();
        fifo->prepare (outputOnly ? rate : sr, 65536, std::max (1024, 2 * (outputOnly ? block : size)));
        fifo->setOutputFormat (outputOnly ? sr : rate, outputOnly ? size : block);
        live = true;
    }
    void audioDeviceStopped() override { live = false; }
    void audioDeviceError (const juce::String&) override { live = false; }
    void audioDeviceIOCallbackWithContext (const float* const* in, int ni, float* const* out, int no,
                                          int n, const juce::AudioIODeviceCallbackContext&) override
    {
        if (outputOnly)
        {
            if (no > 0) fifo->popStereoResampled (out[0], no > 1 ? out[1] : nullptr, n);
            for (int ch = silenced ? 0 : 2; ch < no; ++ch) if (out[ch]) juce::FloatVectorOperations::clear (out[ch], n);
        }
        else if (ni > 0) fifo->pushStereo (in[0], ni > 1 ? in[1] : in[0], n);
    }
};

MixConsole::Links::Links()
{
    for (auto& e : endpoints_) e = std::make_unique<Endpoint>();
    endpoints_[output]->outputOnly = true;
}
MixConsole::Links::~Links() = default;

void MixConsole::Links::prepare (double rate, int block)
{
    for (auto& ptr : endpoints_)
    {
        auto& e = *ptr;
        const juce::ScopedLock lock (e.control);
        e.rate = rate;
        e.block = block;
        if (e.native) e.fifo->setOutputFormat (rate, block);
        if (e.device && e.device->isOpen())
        {
            e.device->stop();
            e.device->start (&e);
        }
    }
}

bool MixConsole::Links::connect (Port port, const juce::String& type, const juce::String& name)
{
    auto& e = *endpoints_[port];
    const juce::ScopedLock lock (e.control);
    e.stop();
    e.name = name;
    e.external = true;
    e.fifo = std::make_shared<DriftCompensatedFifo>();
    if (port == desktop && type == "native")
    {
        e.fifo->prepare (48000, 65536, 2048);
        e.fifo->setOutputFormat (e.rate, e.block);
        e.native = DesktopCapture::start (e.fifo);
        e.live = e.native != nullptr;
        return e.live;
    }
    const bool input = port != output;
    for (auto* driver : e.devices.getAvailableDeviceTypes())
    {
        if (driver->getTypeName() != type) continue;
        driver->scanForDevices();
        if (! driver->getDeviceNames (input).contains (name)) break;
        e.device.reset (driver->createDevice (input ? juce::String() : name, input ? name : juce::String()));
        break;
    }
    if (! e.device) return false;
    const auto rates = e.device->getAvailableSampleRates();
    const auto rate = rates.contains (e.rate) || rates.isEmpty() ? e.rate : rates.getFirst();
    const int count = input ? e.device->getInputChannelNames().size() : e.device->getOutputChannelNames().size();
    juce::BigInteger mask;
    mask.setRange (0, std::min (2, count), true);
    if (count == 0) return false;
    e.error = e.device->open (input ? mask : juce::BigInteger(), input ? juce::BigInteger() : mask,
                              rate, e.device->getDefaultBufferSize());
    if (e.error.isNotEmpty()) return false;
    e.device->start (&e);
    return e.live;
}

void MixConsole::Links::disconnect (Port port)
{
    auto& e = *endpoints_[port];
    const juce::ScopedLock lock (e.control);
    e.stop();
}

bool MixConsole::Links::online (Port port) const
{
    auto& e = *endpoints_[port];
    const juce::ScopedLock lock (e.control);
    return e.live && (e.native ? e.native->running() : e.device && e.device->isOpen() && e.device->isPlaying());
}

juce::String MixConsole::Links::status (Port port) const
{
    auto& e = *endpoints_[port];
    const juce::ScopedLock lock (e.control);
    if (e.native) return e.native->status();
    if (! e.external) return juce::String::fromUTF8 (port == output ? "主输出 5–6" : "未连接");
    return online (port) ? e.name : juce::String::fromUTF8 ("已断开 · ") + (e.error.isEmpty() ? e.name : e.error);
}

bool MixConsole::Links::separateReturn() const noexcept { return endpoints_[output]->external; }
void MixConsole::Links::read (Port port, Buffer& b) noexcept
{
    auto& e = *endpoints_[port];
    ++e.active;
    if (e.live) e.fifo->popStereoResampled (b.getWritePointer (0), b.getWritePointer (1), b.getNumSamples());
    else b.clear();
    --e.active;
}
void MixConsole::Links::silence (bool on) noexcept { endpoints_[output]->silenced = on; }
void MixConsole::Links::send (const Buffer& b) noexcept
{
    auto& e = *endpoints_[output];
    ++e.active;
    if (e.live && ! e.silenced) e.fifo->pushStereo (b.getReadPointer (0), b.getReadPointer (1), b.getNumSamples());
    --e.active;
}
}
