// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Encodes a film with 10 bits in HDR (HEVC Main 10, BT.2020, PQ), decodes it with the processor, and compares each picture with what went in.
//
//     xcrun clang -fobjc-arc -O2 diagnostics/deepfilm.m -framework Foundation -framework VideoToolbox -framework CoreMedia -framework CoreVideo \
//         -framework AVFoundation -o deepfilm && ./deepfilm WIDTH HEIGHT PICTURES [FILM.mov] [8]
//
// The pictures are slopes finer than 8 bits can show. STEPS counts how many of their 1024 values the decoded one still has: about 256 if somebody made 8 bits
// of it on the way. With 8 at the end an ordinary encoder (Main) gets the same pictures.
#import <AVFoundation/AVFoundation.h>
#import <VideoToolbox/VideoToolbox.h>
#include <math.h>
static double now(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) * 1e-9; }
static CVPixelBufferRef picture(CVPixelBufferPoolRef pool, int w, int h, int f)
{
    CVPixelBufferRef b = NULL;
    if (CVPixelBufferPoolCreatePixelBuffer(NULL, pool, &b)) return NULL;
    CVPixelBufferLockBaseAddress(b, 0);
    for (int p = 0; p < 2; ++p) {
        uint8_t *at = CVPixelBufferGetBaseAddressOfPlane(b, p);
        const size_t row = CVPixelBufferGetBytesPerRowOfPlane(b, p);
        for (int y = 0; y < h >> p; ++y) {
            uint16_t *v = (uint16_t *)(at + y * row);
            // Brightness: a slope across the whole width that wanders; colour: two slow ones.
            if (!p) for (int x = 0; x < w; ++x) v[x] = (uint16_t)((64 + (x * 876LL / w + f * 3 + (y >> 6)) % 876) << 6);
            else for (int x = 0; x < w / 2; ++x) { v[2 * x] = (uint16_t)((400 + (x * 200 / (w / 2))) << 6); v[2 * x + 1] = (uint16_t)((400 + (y * 200 / (h / 2))) << 6); }
        }
    }
    CVPixelBufferUnlockBaseAddress(b, 0);
    return b;
}
int main(int argc, char **argv)
{
    @autoreleasepool {
        const int w = argc > 1 ? atoi(argv[1]) : 1920, h = argc > 2 ? atoi(argv[2]) : 1080, n = argc > 3 ? atoi(argv[3]) : 60;
        const bool eight = argc > 1 && !strcmp(argv[argc - 1], "8");
        NSString *file = argc > 4 && strcmp(argv[4], "8") ? @(argv[4]) : nil;
        CVPixelBufferPoolRef pool = NULL;
        CVPixelBufferPoolCreate(NULL, NULL, (__bridge CFDictionaryRef)@{(id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange), (id)kCVPixelBufferWidthKey: @(w),
            (id)kCVPixelBufferHeightKey: @(h), (id)kCVPixelBufferIOSurfacePropertiesKey: @{}}, &pool);
        __block NSMutableArray *out = [NSMutableArray array];
        __block int failed = 0;
        VTCompressionSessionRef s = NULL;
        OSStatus rc = VTCompressionSessionCreate(NULL, w, h, kCMVideoCodecType_HEVC, NULL, NULL, NULL, NULL, NULL, &s);
        if (rc) { printf("no encoder: %d\n", (int)rc); return 1; }
        const CFStringRef keys[] = {kVTCompressionPropertyKey_ProfileLevel, kVTCompressionPropertyKey_AverageBitRate, kVTCompressionPropertyKey_ExpectedFrameRate, kVTCompressionPropertyKey_ColorPrimaries,
            kVTCompressionPropertyKey_TransferFunction, kVTCompressionPropertyKey_YCbCrMatrix, kVTCompressionPropertyKey_AllowFrameReordering};
        const CFTypeRef values[] = {eight ? kVTProfileLevel_HEVC_Main_AutoLevel : kVTProfileLevel_HEVC_Main10_AutoLevel, (__bridge CFTypeRef)@(w >= 3000 ? 60000000 : 20000000), (__bridge CFTypeRef)@60,
            kCVImageBufferColorPrimaries_ITU_R_2020, kCVImageBufferTransferFunction_SMPTE_ST_2084_PQ, kCVImageBufferYCbCrMatrix_ITU_R_2020, kCFBooleanFalse};
        for (int i = 0; i < 7; ++i) if ((rc = VTSessionSetProperty(s, keys[i], values[i]))) printf("property %d: %d\n", i, (int)rc);
        // The screen that the film was made on (P3, 1000 cd/m2 at most) and how bright the film is (1000 at most, 400 on average).
        const uint8_t screen[24] = {0x21, 0x34, 0x9b, 0xaa, 0x19, 0x96, 0x08, 0xfc, 0x8a, 0x48, 0x39, 0x08, 0x3d, 0x13, 0x40, 0x42, 0, 0x98, 0x96, 0x80, 0, 0, 0, 10}, light[4] = {3, 0xe8, 1, 0x90};
        NSData *screenData = [NSData dataWithBytes:screen length:24], *lightData = [NSData dataWithBytes:light length:4];
        if (!eight && ((rc = VTSessionSetProperty(s, kVTCompressionPropertyKey_MasteringDisplayColorVolume, (__bridge CFTypeRef)screenData)) ||
                       (rc = VTSessionSetProperty(s, kVTCompressionPropertyKey_ContentLightLevelInfo, (__bridge CFTypeRef)lightData)))) printf("brightness data: %d\n", (int)rc);
        VTCompressionSessionPrepareToEncodeFrames(s);
        double spent = 0;
        for (int f = 0; f < n; ++f) @autoreleasepool {
            CVPixelBufferRef b = picture(pool, w, h, f);
            const double t = now();
            rc = VTCompressionSessionEncodeFrameWithOutputHandler(s, b, CMTimeMake(f, 60), CMTimeMake(1, 60), NULL, NULL, ^(OSStatus status, VTEncodeInfoFlags flags, CMSampleBufferRef sample) {
                (void)flags;
                @synchronized (out) { if (status || !sample) ++failed; else [out addObject:(__bridge id)sample]; }
            });
            if (rc) ++failed;
            spent += now() - t;
            CVPixelBufferRelease(b);
        }
        const double t = now();
        VTCompressionSessionCompleteFrames(s, kCMTimeInvalid);
        spent += now() - t;
        CFTypeRef hw = NULL;
        VTSessionCopyProperty(s, kVTCompressionPropertyKey_UsingHardwareAcceleratedVideoEncoder, NULL, &hw);
        size_t bytes = 0;
        for (id x in out) bytes += CMSampleBufferGetTotalSampleSize((__bridge CMSampleBufferRef)x);
        printf("%d x %d, %s: %lu of %d pictures, %d failed, by the %s, %.0f a second, %.1f Mbit/s\n", w, h, eight ? "8 bits" : "10 bits", (unsigned long)out.count, n, failed,
               hw == kCFBooleanTrue ? "video unit" : "processor", out.count / spent, bytes * 8.0 * 60 / n / 1e6);
        if (!out.count) return 1;
        CMFormatDescriptionRef form = CMSampleBufferGetFormatDescription((__bridge CMSampleBufferRef)out[0]);
        NSDictionary *ext = (__bridge NSDictionary *)CMFormatDescriptionGetExtensions(form);
        NSData *hvcc = ext[@"SampleDescriptionExtensionAtoms"][@"hvcC"];
        const uint8_t *q = hvcc.bytes;
        if (hvcc.length > 20) printf("stream: profile %u, level %u, %u bits; %s, %s, %s\n", q[1] & 31, q[12], 8 + (q[17] & 7), [ext[@"CVImageBufferColorPrimaries"] UTF8String] ?: "-",
                                     [ext[@"CVImageBufferTransferFunction"] UTF8String] ?: "-", [ext[@"CVImageBufferYCbCrMatrix"] UTF8String] ?: "-");
        if (!eight) printf("its brightness: screen %s, film %s\n", [ext[@"MasteringDisplayColorVolume"] isEqual:screenData] ? "said" : "not said", [ext[@"ContentLightLevelInfo"] isEqual:lightData] ? "said" : "not said");
        // By the processor, so that it is somebody else who reads what the unit has written.
        VTDecompressionSessionRef d = NULL;
        rc = VTDecompressionSessionCreate(NULL, form, (__bridge CFDictionaryRef)@{(id)kVTVideoDecoderSpecification_EnableHardwareAcceleratedVideoDecoder: @NO},
            (__bridge CFDictionaryRef)@{(id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange)}, NULL, &d);
        if (rc) { printf("no decoder: %d\n", (int)rc); return 1; }
        __block double worst = 999, sum = 0;
        __block int seen = 0, wrong = 0, steps = 0;
        for (id x in out) @autoreleasepool {
            CMSampleBufferRef sample = (__bridge CMSampleBufferRef)x;
            const int f = (int)(CMTimeGetSeconds(CMSampleBufferGetPresentationTimeStamp(sample)) * 60 + 0.5);
            rc = VTDecompressionSessionDecodeFrameWithOutputHandler(d, sample, 0, NULL, ^(OSStatus status, VTDecodeInfoFlags flags, CVImageBufferRef image, CMTime at, CMTime lasts) {
                (void)flags; (void)at; (void)lasts;
                if (status || !image) { ++wrong; return; }
                CVPixelBufferRef was = picture(pool, w, h, f);
                CVPixelBufferLockBaseAddress(image, kCVPixelBufferLock_ReadOnly); CVPixelBufferLockBaseAddress(was, kCVPixelBufferLock_ReadOnly);
                double error = 0;
                static uint8_t there[1024];
                memset(there, 0, sizeof there);
                for (int y = 0; y < h; ++y) {
                    const uint16_t *a = (const uint16_t *)((uint8_t *)CVPixelBufferGetBaseAddressOfPlane(image, 0) + y * CVPixelBufferGetBytesPerRowOfPlane(image, 0));
                    const uint16_t *b = (const uint16_t *)((uint8_t *)CVPixelBufferGetBaseAddressOfPlane(was, 0) + y * CVPixelBufferGetBytesPerRowOfPlane(was, 0));
                    for (int x = 0; x < w; ++x) { const int e = (a[x] >> 6) - (b[x] >> 6); error += e * e; if (!(y & 63)) there[a[x] >> 6] = 1; }
                }
                CVPixelBufferUnlockBaseAddress(image, kCVPixelBufferLock_ReadOnly); CVPixelBufferUnlockBaseAddress(was, kCVPixelBufferLock_ReadOnly);
                CVPixelBufferRelease(was);
                const double psnr = error ? 10 * log10(1023.0 * 1023.0 * w * h / error) : 99;
                int k = 0;
                for (int i = 0; i < 1024; ++i) k += there[i];
                if (k > steps) steps = k;
                sum += psnr; ++seen;
                if (psnr < worst) worst = psnr;
            });
            if (rc) ++wrong;
        }
        VTDecompressionSessionWaitForAsynchronousFrames(d);
        printf("read back: %d pictures, %d not, PSNR %.1f dB, worst %.1f, steps %d\n", seen, wrong, seen ? sum / seen : 0, worst, steps);
        if (file) {
            NSURL *u = [NSURL fileURLWithPath:file];
            [NSFileManager.defaultManager removeItemAtURL:u error:nil];
            AVAssetWriter *writer = [AVAssetWriter assetWriterWithURL:u fileType:AVFileTypeQuickTimeMovie error:nil];
            AVAssetWriterInput *in = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo outputSettings:nil sourceFormatHint:form];
            [writer addInput:in]; [writer startWriting]; [writer startSessionAtSourceTime:kCMTimeZero];
            for (id x in out) { while (!in.readyForMoreMediaData) usleep(1000); [in appendSampleBuffer:(__bridge CMSampleBufferRef)x]; }
            [in markAsFinished];
            dispatch_semaphore_t done = dispatch_semaphore_create(0);
            [writer finishWritingWithCompletionHandler:^{ dispatch_semaphore_signal(done); }];
            dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
            printf("film: %s\n", writer.status == AVAssetWriterStatusCompleted ? "written" : writer.error.description.UTF8String);
        }
        return failed || wrong || seen != n || worst < 35;
    }
}
