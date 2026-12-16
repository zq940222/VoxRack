#include "audio/ConsoleLinks.h"
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#import <CoreMedia/CoreMedia.h>

@interface VRDesktopSink : NSObject<SCStreamOutput, SCStreamDelegate>
{
@public
    std::shared_ptr<voxrack::DriftCompensatedFifo> fifo;
    std::atomic<int> state;
}
@property (atomic, strong) SCStream* stream;
@end

@implementation VRDesktopSink
- (void)stream:(SCStream*)stream didStopWithError:(NSError*)error
{
    (void)stream;
    (void)error;
    state.store (-1);
}

- (void)stream:(SCStream*)stream didOutputSampleBuffer:(CMSampleBufferRef)sample ofType:(SCStreamOutputType)type
{
    (void)stream;
    if (type != SCStreamOutputTypeAudio || ! CMSampleBufferDataIsReady (sample)) return;
    CMFormatDescriptionRef description = CMSampleBufferGetFormatDescription (sample);
    if (! description) return;
    const auto* format = CMAudioFormatDescriptionGetStreamBasicDescription (description);
    if (! format || ! (format->mFormatFlags & kAudioFormatFlagIsFloat) || format->mBitsPerChannel != 32) return;
    struct { AudioBufferList list; AudioBuffer extra; } buffers {};
    CMBlockBufferRef data = nullptr;
    if (CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer (sample, nullptr, &buffers.list,
            sizeof (buffers), nullptr, nullptr, 0, &data) != noErr) return;
    const auto* first = buffers.list.mBuffers;
    const auto* left = static_cast<const float*> (first->mData);
    const int n = static_cast<int> (CMSampleBufferGetNumSamples (sample));
    if (buffers.list.mNumberBuffers >= 2)
        fifo->pushStereo (left, static_cast<const float*> (first[1].mData), n);
    else if (first->mNumberChannels == 1) fifo->pushStereo (left, left, n);
    else if (first->mNumberChannels == 2 && left)
    {
        float l[512], r[512];
        for (int pos = 0; pos < n; pos += 512)
        {
            const int len = std::min (512, n - pos);
            for (int i = 0; i < len; ++i) { l[i] = left[2*(pos+i)]; r[i] = left[2*(pos+i)+1]; }
            fifo->pushStereo (l, r, len);
        }
    }
    if (data) CFRelease (data);
}
@end

namespace voxrack {
namespace {
class MacDesktop final : public DesktopCapture
{
public:
    explicit MacDesktop (std::shared_ptr<DriftCompensatedFifo> bridge)
    {
        sink = [VRDesktopSink new];
        sink->fifo = std::move (bridge);
        sink->state = 0;
        __weak VRDesktopSink* weak = sink;
        [SCShareableContent getShareableContentExcludingDesktopWindows:YES onScreenWindowsOnly:YES
            completionHandler:^(SCShareableContent* content, NSError* error) {
                VRDesktopSink* strong = weak;
                if (! strong || strong->state.load() == -2) return;
                SCDisplay* display = content.displays.firstObject;
                if (error || ! display) { strong->state = -1; return; }
                auto* config = [SCStreamConfiguration new];
                config.capturesAudio = YES;
                config.excludesCurrentProcessAudio = YES;
                config.sampleRate = 48000;
                config.channelCount = 2;
                config.width = 2;
                config.height = 2;
                auto* filter = [[SCContentFilter alloc] initWithDisplay:display excludingWindows:@[]];
                SCStream* stream = [[SCStream alloc] initWithFilter:filter configuration:config delegate:strong];
                strong.stream = stream;
                if (! [stream addStreamOutput:strong type:SCStreamOutputTypeAudio
                       sampleHandlerQueue:dispatch_queue_create ("voxrack.desktop", DISPATCH_QUEUE_SERIAL) error:nil])
                {
                    strong->state = -1;
                    return;
                }
                [stream startCaptureWithCompletionHandler:^(NSError* failure) {
                    VRDesktopSink* target = weak;
                    if (! target || target->state.load() == -2) [stream stopCaptureWithCompletionHandler:nil];
                    else target->state = failure ? -1 : 1;
                }];
            }];
    }
    ~MacDesktop() override
    {
        sink->state = -2;
        [sink.stream stopCaptureWithCompletionHandler:nil];
        sink.stream = nil;
    }
    bool running() const override { return sink->state == 1; }
    juce::String status() const override
    {
        return juce::String::fromUTF8 (running() ? "系统采集中 · 已排除 VoxRack" :
            sink->state == 0 ? "等待系统授权…" : "采集停止 · 检查屏幕与系统录音权限");
    }
private:
    VRDesktopSink* sink;
};
}
std::unique_ptr<DesktopCapture> DesktopCapture::start (std::shared_ptr<DriftCompensatedFifo> fifo)
{
    return std::make_unique<MacDesktop> (std::move (fifo));
}
}
