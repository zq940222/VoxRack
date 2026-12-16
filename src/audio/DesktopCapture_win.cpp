#include "audio/ConsoleLinks.h"
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <wrl/client.h>
#include <thread>

namespace voxrack {
namespace {
using Microsoft::WRL::ComPtr;

// The worker owns all COM resources. Capture the default shared render endpoint
// in a fixed format, then bridge its clock to the primary audio interface.
class WindowsDesktop final : public DesktopCapture
{
public:
    explicit WindowsDesktop (std::shared_ptr<DriftCompensatedFifo> f)
        : fifo (std::move (f)), worker ([this]
        {
            if (SUCCEEDED (CoInitializeEx (nullptr, COINIT_MULTITHREADED)))
            {
                run();
                CoUninitialize();
            }
            state = -1;
        }) {}
    ~WindowsDesktop() override { stop = true; worker.join(); }
    bool running() const override { return state == 1; }
    juce::String status() const override
    {
        return juce::String::fromUTF8 (running() ? "默认播放设备 · WASAPI 回环" :
            state == 0 ? "正在连接…" : "回环已断开 · 检查默认设备");
    }
private:
    void run()
    {
        ComPtr<IMMDeviceEnumerator> enumerator;
        ComPtr<IMMDevice> device;
        ComPtr<IAudioClient> client;
        ComPtr<IAudioCaptureClient> capture;
        if (FAILED (CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS (&enumerator)))
            || FAILED (enumerator->GetDefaultAudioEndpoint (eRender, eConsole, &device))
            || FAILED (device->Activate (__uuidof (IAudioClient), CLSCTX_ALL, nullptr,
                                         reinterpret_cast<void**> (client.GetAddressOf())))) return;
        WAVEFORMATEX format { WAVE_FORMAT_IEEE_FLOAT, 2, 48000, 384000, 8, 32, 0 };
        const DWORD flags = AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        if (FAILED (client->Initialize (AUDCLNT_SHAREMODE_SHARED, flags, 1000000, 0, &format, nullptr))
            || FAILED (client->GetService (IID_PPV_ARGS (&capture))) || FAILED (client->Start())) return;
        state = 1;
        while (! stop)
        {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD options = 0;
            auto result = capture->GetBuffer (&data, &frames, &options, nullptr, nullptr);
            if (FAILED (result)) break;
            if (result == AUDCLNT_S_BUFFER_EMPTY) { Sleep (3); continue; }
            if (! data || (options & AUDCLNT_BUFFERFLAGS_SILENT))
                fifo->pushStereo (nullptr, nullptr, static_cast<int> (frames));
            else
            {
                const auto* audio = reinterpret_cast<const float*> (data);
                float l[512], r[512];
                for (UINT32 pos = 0; pos < frames; pos += 512)
                {
                    const auto n = std::min<UINT32> (512, frames - pos);
                    for (UINT32 i = 0; i < n; ++i) { l[i] = audio[2*(pos+i)]; r[i] = audio[2*(pos+i)+1]; }
                    fifo->pushStereo (l, r, static_cast<int> (n));
                }
            }
            if (FAILED (capture->ReleaseBuffer (frames))) break;
        }
        client->Stop();
    }
    std::shared_ptr<DriftCompensatedFifo> fifo;
    std::atomic<int> state {};
    std::atomic<bool> stop {};
    std::thread worker;
};
}
std::unique_ptr<DesktopCapture> DesktopCapture::start (std::shared_ptr<DriftCompensatedFifo> fifo)
{
    return std::make_unique<WindowsDesktop> (std::move (fifo));
}
}
