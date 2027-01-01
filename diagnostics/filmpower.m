// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// A film for a look at the power it takes: decoded by the video unit at the speed of a film, without a window, a sound or the disk.
//   filmpower make WIDTH HEIGHT RATE PICTURES hevc|h264 FILE.mov     makes one of its own: a moving slope with grain, without pictures out of order
//   filmpower play FILE.mov SECONDS                                  reads it into memory, then decodes it over and over, each picture at its time
// Play says how many pictures came, how many were late by more than one picture, and what this program itself has cost the processor.
//   clang -O2 -fobjc-arc -arch arm64 -mmacosx-version-min=26.0 -framework Foundation -framework AVFoundation -framework VideoToolbox -framework CoreMedia -framework CoreVideo \
//       diagnostics/filmpower.m -o filmpower
#import <AVFoundation/AVFoundation.h>
#import <VideoToolbox/VideoToolbox.h>
#include <sys/resource.h>
static double now(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) * 1e-9; }

static void paint(CVPixelBufferRef b, int f)
{
    CVPixelBufferLockBaseAddress(b, 0);
    for (int p = 0; p < 2; ++p) {
        uint8_t *at = CVPixelBufferGetBaseAddressOfPlane(b, p);
        const size_t row = CVPixelBufferGetBytesPerRowOfPlane(b, p), w = CVPixelBufferGetWidthOfPlane(b, p) * (p ? 2 : 1), h = CVPixelBufferGetHeightOfPlane(b, p);
        uint32_t grain = 2463534242u + (uint32_t)f * 7919u;
        for (size_t y = 0; y < h; ++y) for (size_t x = 0; x < w; ++x) {
            grain ^= grain << 13; grain ^= grain >> 17; grain ^= grain << 5;
            at[y * row + x] = p ? (uint8_t)(118 + (x + y + (size_t)f * 2) / 48 % 20) : (uint8_t)(48 + ((x + (size_t)f * 6) / 9 + y / 7) % 140 + (grain & 7));
        }
    }
    CVPixelBufferUnlockBaseAddress(b, 0);
}
static int make(int w, int h, int rate, int pictures, BOOL hevc, NSURL *file)
{
    [NSFileManager.defaultManager removeItemAtURL:file error:nil];
    NSError *error = nil;
    AVAssetWriter *writer = [AVAssetWriter assetWriterWithURL:file fileType:AVFileTypeQuickTimeMovie error:&error];
    NSDictionary *how = @{AVVideoCodecKey: hevc ? AVVideoCodecTypeHEVC : AVVideoCodecTypeH264, AVVideoWidthKey: @(w), AVVideoHeightKey: @(h), AVVideoCompressionPropertiesKey: @{
        AVVideoAverageBitRateKey: @(w * (double)h * rate * .08), AVVideoAllowFrameReorderingKey: @NO, AVVideoMaxKeyFrameIntervalKey: @(rate), AVVideoExpectedSourceFrameRateKey: @(rate)}};
    AVAssetWriterInput *in = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo outputSettings:how];
    AVAssetWriterInputPixelBufferAdaptor *to = [AVAssetWriterInputPixelBufferAdaptor assetWriterInputPixelBufferAdaptorWithAssetWriterInput:in sourcePixelBufferAttributes:@{
        (id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange), (id)kCVPixelBufferWidthKey: @(w), (id)kCVPixelBufferHeightKey: @(h)}];
    [writer addInput:in];
    if (![writer startWriting]) { printf("no film: %s\n", writer.error.localizedDescription.UTF8String); return 1; }
    [writer startSessionAtSourceTime:kCMTimeZero];
    for (int f = 0; f < pictures; ++f) @autoreleasepool {
        while (!in.readyForMoreMediaData) usleep(1000);
        CVPixelBufferRef b = NULL;
        if (CVPixelBufferPoolCreatePixelBuffer(NULL, to.pixelBufferPool, &b)) return 1;
        paint(b, f);
        [to appendPixelBuffer:b withPresentationTime:CMTimeMake(f, rate)];
        CVPixelBufferRelease(b);
    }
    [in markAsFinished];
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    [writer finishWritingWithCompletionHandler:^{ dispatch_semaphore_signal(done); }];
    dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
    printf("%s: %s\n", file.lastPathComponent.UTF8String, writer.status == AVAssetWriterStatusCompleted ? "made" : writer.error.localizedDescription.UTF8String);
    return writer.status == AVAssetWriterStatusCompleted ? 0 : 1;
}

static int play(NSURL *file, double seconds)
{
    AVURLAsset *film = [AVURLAsset assetWithURL:file];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    AVAssetTrack *track = [film tracksWithMediaType:AVMediaTypeVideo].firstObject;
#pragma clang diagnostic pop
    AVAssetReader *reader = track ? [AVAssetReader assetReaderWithAsset:film error:nil] : nil;
    AVAssetReaderTrackOutput *out = track ? [AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack:track outputSettings:nil] : nil;
    if (!reader || !out) { puts("no such film"); return 1; }
    [reader addOutput:out];
    [reader startReading];
    NSMutableArray *all = [NSMutableArray new];
    for (CMSampleBufferRef s; (s = [out copyNextSampleBuffer]);) { if (CMSampleBufferGetNumSamples(s) == 1) [all addObject:(__bridge id)s]; CFRelease(s); }
    if (!all.count) { puts("an empty film"); return 1; }
    const double rate = track.nominalFrameRate;
    VTDecompressionSessionRef unit = NULL;
    const OSStatus made = VTDecompressionSessionCreate(NULL, CMSampleBufferGetFormatDescription((__bridge CMSampleBufferRef)all[0]),
        (__bridge CFDictionaryRef)@{(id)kVTVideoDecoderSpecification_RequireHardwareAcceleratedVideoDecoder: @YES},
        (__bridge CFDictionaryRef)@{(id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange), (id)kCVPixelBufferIOSurfacePropertiesKey: @{}}, NULL, &unit);
    if (made) { printf("the video unit does not take it: %d\n", (int)made); return 1; }
    __block _Atomic unsigned came = 0, late = 0, bad = 0;
    const unsigned count = (unsigned)(seconds * rate);
    const double begin = now() + .1;
    for (unsigned i = 0; i < count; ++i) @autoreleasepool {
        const double due = begin + i / rate, left = due - now();
        if (left > 0) usleep((useconds_t)(left * 1e6));
        const OSStatus e = VTDecompressionSessionDecodeFrameWithOutputHandler(unit, (__bridge CMSampleBufferRef)all[i % all.count], kVTDecodeFrame_EnableAsynchronousDecompression, NULL,
            ^(OSStatus status, VTDecodeInfoFlags flags, CVImageBufferRef b, CMTime at, CMTime length) {
                if (status || !b) ++bad; else ++came;
                if (now() > due + 1 / rate) ++late;
            });
        if (e) ++bad;
    }
    VTDecompressionSessionWaitForAsynchronousFrames(unit);
    VTDecompressionSessionInvalidate(unit);
    CFRelease(unit);
    struct rusage u;
    getrusage(RUSAGE_SELF, &u);
    printf("%s: %u of %u pictures at %.0f a second, %u late, %u bad, this program %.1f %% of one processor\n", file.lastPathComponent.UTF8String, (unsigned)came, count, rate, (unsigned)late, (unsigned)bad,
           100 * (u.ru_utime.tv_sec + u.ru_stime.tv_sec + (u.ru_utime.tv_usec + u.ru_stime.tv_usec) * 1e-6) / seconds);
    return bad ? 1 : 0;
}

int main(int argc, char **argv)
{
    @autoreleasepool {
        if (argc == 8 && !strcmp(argv[1], "make")) return make(atoi(argv[2]), atoi(argv[3]), atoi(argv[4]), atoi(argv[5]), !strcmp(argv[6], "hevc"), [NSURL fileURLWithPath:@(argv[7])]);
        const double seconds = argc == 4 && !strcmp(argv[1], "play") ? atof(argv[3]) : 0;
        if (seconds > 0 && seconds <= 300) return play([NSURL fileURLWithPath:@(argv[2])], seconds);
        puts("filmpower make WIDTH HEIGHT RATE PICTURES hevc|h264 FILE.mov | play FILE.mov SECONDS");
        return 2;
    }
}
