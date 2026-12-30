/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * Surface Pro 2076. Adapted from Guoguang / sqlsec/Snapdragon-Hackintosh
 * eaa3489, tools/stage5-camera/cmio/X1ECameraExtension.m. Retains the CMIO
 * provider, host-clock stream, BGRA pool and sample delivery conventions.
 * Surface uses explicit, exclusive front/rear sessions with CameraClient.
 * No lens is powered during enumeration. IR is never published.
 *
 * build.py makes the app around it, with four stable device/stream identifiers in
 * the extension's Info.plist. A missing or duplicate identifier fails closed.
 */
#import <CoreAudio/CoreAudio.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreMediaIO/CoreMediaIO.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>
#include <errno.h>
#include <os/log.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../CameraClient.h"

enum { kWidth = SC_OUTPUT_WIDTH, kHeight = SC_OUTPUT_HEIGHT, kFPS = 30, kBufferLimit = 4 };
static const uint64_t frameNs = NSEC_PER_SEC / kFPS;
static const uint64_t stallNs = 1500ull * NSEC_PER_MSEC;
static uint64_t uptimeNs(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

static BOOL reject(NSError **outError, int error)
{
    if (outError) *outError = [NSError errorWithDomain:NSPOSIXErrorDomain code:error userInfo:nil];
    return NO;
}

static NSDictionary *durationDict(void)
{
    return CFBridgingRelease(CMTimeCopyAsDictionary(CMTimeMake(1, kFPS), kCFAllocatorDefault));
}

static BOOL validDuration(NSDictionary *d)
{
    if (!d) return YES;
    CMTime t = CMTimeMakeFromDictionary((__bridge CFDictionaryRef)d);
    return CMTIME_IS_NUMERIC(t) && CMTimeCompare(t, CMTimeMake(1, kFPS)) == 0;
}

static NSUUID *objectID(NSString *key)
{
    id value = [NSBundle.mainBundle objectForInfoDictionaryKey:key];
    return [value isKindOfClass:NSString.class] ? [[NSUUID alloc] initWithUUIDString:value] : nil;
}

/* All mutable CMIO state runs on callbacks. Only io touches the ScClient.
 * A queued frame never synchronously calls back into CMIO. This lets a stop
 * wait for a bounded read and close the backend before releasing the pool.
 */
@class SCCamera;
@interface SCProvider : NSObject <CMIOExtensionProviderSource>
@property(nonatomic, strong, readonly) CMIOExtensionProvider *provider;
@property(nonatomic, strong, readonly) dispatch_queue_t callbacks;
@property(nonatomic, strong, readonly) dispatch_queue_t io;
@property(nonatomic, weak) SCCamera *active;
- (BOOL)connected:(NSUUID *)clientID;
@end

@interface SCDeviceInfo : NSObject <CMIOExtensionDeviceSource>
@property(nonatomic) uint32_t lens;
@end

@implementation SCDeviceInfo
- (NSSet<CMIOExtensionProperty> *)availableProperties
{
    return [NSSet setWithObjects:CMIOExtensionPropertyDeviceTransportType, CMIOExtensionPropertyDeviceModel, nil];
}

- (CMIOExtensionDeviceProperties *)devicePropertiesForProperties:(NSSet<CMIOExtensionProperty> *)properties
                                                           error:(NSError **)outError
{
    (void)outError;
    CMIOExtensionDeviceProperties *p = [CMIOExtensionDeviceProperties devicePropertiesWithDictionary:@{}];
    if ([properties containsObject:CMIOExtensionPropertyDeviceTransportType])
        p.transportType = @(kAudioDeviceTransportTypeVirtual);
    if ([properties containsObject:CMIOExtensionPropertyDeviceModel])
        p.model = _lens == SC_FRONT ? @"Surface 2076 Front RGB" : @"Surface 2076 Rear RGB";
    return p;
}

- (BOOL)setDeviceProperties:(CMIOExtensionDeviceProperties *)p error:(NSError **)outError
{
    if (p.transportType || p.model) return reject(outError, ENOTSUP);
    return YES;
}
@end

@interface SCCamera : NSObject <CMIOExtensionStreamSource>
@property(nonatomic, strong, readonly) CMIOExtensionDevice *device;
- (instancetype)initWithProvider:(SCProvider *)host lens:(uint32_t)lens
                          device:(NSUUID *)deviceID stream:(NSUUID *)streamID;
- (void)disconnect:(NSUUID *)clientID;
@end

@implementation SCCamera {
    __weak SCProvider *_host;
    SCDeviceInfo *_info;
    uint32_t _lens;
    CMIOExtensionStream *_stream;
    NSArray<CMIOExtensionStreamFormat *> *_formats;
    NSMutableSet<NSUUID *> *_admitted;
    CVPixelBufferPoolRef _pool;
    dispatch_source_t _timer;
    ScClient *_client;
    uint64_t _generation, _progress, _lastTimestamp, _sent, _skipped;
    BOOL _pending, _gap;
}

- (instancetype)initWithProvider:(SCProvider *)host lens:(uint32_t)lens
                          device:(NSUUID *)deviceID stream:(NSUUID *)streamID
{
    if (!(self = [super init])) return nil;
    if (lens != SC_FRONT && lens != SC_REAR) return nil;
    _host = host;
    _lens = lens;
    _admitted = [NSMutableSet set];
    CMVideoFormatDescriptionRef desc = NULL;
    OSStatus rc = CMVideoFormatDescriptionCreate(kCFAllocatorDefault, kCVPixelFormatType_32BGRA,
                                                kWidth, kHeight, NULL, &desc);
    if (rc || !desc) return nil;
    CMTime duration = CMTimeMake(1, kFPS);
    CMIOExtensionStreamFormat *format =
        [CMIOExtensionStreamFormat streamFormatWithFormatDescription:desc
                                                   maxFrameDuration:duration
                                                   minFrameDuration:duration
                                                validFrameDurations:nil];
    CFRelease(desc);
    if (!format) return nil;
    _formats = @[format];
    BOOL front = lens == SC_FRONT;
    NSString *name = front ? @"Surface Front Camera" : @"Surface Rear Camera";
    NSString *legacy = front ? @"surface-2076-front" : @"surface-2076-rear";
    _info = [SCDeviceInfo new];
    _info.lens = lens;
    _device = [CMIOExtensionDevice deviceWithLocalizedName:name deviceID:deviceID
                                             legacyDeviceID:legacy source:_info];
    _stream = [CMIOExtensionStream streamWithLocalizedName:name streamID:streamID
                                                direction:CMIOExtensionStreamDirectionSource
                                                clockType:CMIOExtensionStreamClockTypeHostTime
                                                   source:self];
    NSError *error = nil;
    if (!_device || !_stream || ![_device addStream:_stream error:&error]) return nil;
    return self;
}

- (NSArray<CMIOExtensionStreamFormat *> *)formats { return _formats; }

- (NSSet<CMIOExtensionProperty> *)availableProperties
{
    return [NSSet setWithObjects:CMIOExtensionPropertyStreamActiveFormatIndex,
                   CMIOExtensionPropertyStreamFrameDuration, CMIOExtensionPropertyStreamMaxFrameDuration, nil];
}

- (CMIOExtensionStreamProperties *)streamPropertiesForProperties:(NSSet<CMIOExtensionProperty> *)properties
                                                           error:(NSError **)outError
{
    (void)outError;
    CMIOExtensionStreamProperties *p = [CMIOExtensionStreamProperties streamPropertiesWithDictionary:@{}];
    if ([properties containsObject:CMIOExtensionPropertyStreamActiveFormatIndex]) p.activeFormatIndex = @0;
    if ([properties containsObject:CMIOExtensionPropertyStreamFrameDuration]) p.frameDuration = durationDict();
    if ([properties containsObject:CMIOExtensionPropertyStreamMaxFrameDuration]) p.maxFrameDuration = durationDict();
    return p;
}

- (BOOL)setStreamProperties:(CMIOExtensionStreamProperties *)p error:(NSError **)outError
{
    if ((p.activeFormatIndex && ![p.activeFormatIndex isEqualToNumber:@0]) ||
        !validDuration(p.frameDuration) || !validDuration(p.maxFrameDuration))
        return reject(outError, EINVAL);
    return YES;
}

/* CMIO mediates camera permission on delivery. Track only CMIO connections
 * and admissions here. The driver separately authenticates the extension
 * task and checks hardware privacy controls on each capture. */
- (BOOL)authorizedToStartStreamForClient:(CMIOExtensionClient *)client
{
    SCProvider *host = _host;
    if (![host connected:client.clientID] || (host.active && host.active != self)) return NO;
    [_admitted addObject:client.clientID];
    return YES;
}

- (BOOL)hasAudience
{
    SCProvider *host = _host;
    NSArray<CMIOExtensionClient *> *readers = _stream.streamingClients;
    if (!readers.count) return NO;
    for (CMIOExtensionClient *reader in readers)
        if (![_admitted containsObject:reader.clientID] || ![host connected:reader.clientID]) return NO;
    return YES;
}

- (void)endCapture:(int)reason
{
    SCProvider *host = _host;
    if (host.active != self) return;
    ++_generation;
    if (_timer) {
        dispatch_source_cancel(_timer);
        _timer = nil;
    }
    _pending = NO;
    [_admitted removeAllObjects];
    dispatch_sync(host.io, ^{
        if (self->_client) sc_close(&self->_client);
    });
    if (_pool) {
        CVPixelBufferPoolFlush(_pool, kCVPixelBufferPoolFlushExcessBuffers);
        CVPixelBufferPoolRelease(_pool);
        _pool = NULL;
    }
    host.active = nil;
    os_log(OS_LOG_DEFAULT, "SurfaceCamera stop lens=%u rc=%d sent=%llu skipped=%llu",
           _lens, reason, (unsigned long long)_sent, (unsigned long long)_skipped);
}

- (void)disconnect:(NSUUID *)clientID
{
    if (![_admitted containsObject:clientID]) return;
    [_admitted removeObject:clientID];
    if (![self hasAudience]) [self endCapture:0];
}

- (BOOL)stopStreamAndReturnError:(NSError **)outError
{
    (void)outError;
    [self endCapture:0];
    return YES;
}

/* Clear unsent buffers, including frames that raced stop or disconnect.
 * Delivered buffers belong to CMIO until all consuming clients release them.
 */
static void discardPixelBuffer(CVPixelBufferRef pixel)
{
    if (CVPixelBufferLockBaseAddress(pixel, 0) == kCVReturnSuccess) {
        void *base = CVPixelBufferGetBaseAddress(pixel);
        if (base) memset(base, 0, CVPixelBufferGetDataSize(pixel));
        CVPixelBufferUnlockBaseAddress(pixel, 0);
    }
}

- (BOOL)deliver:(CVPixelBufferRef)pixel timestamp:(uint64_t)stamp
{
    CVBufferSetAttachment(pixel, kCVImageBufferColorPrimariesKey, kCVImageBufferColorPrimaries_ITU_R_709_2,
                          kCVAttachmentMode_ShouldPropagate);
    CVBufferSetAttachment(pixel, kCVImageBufferTransferFunctionKey, kCVImageBufferTransferFunction_sRGB,
                          kCVAttachmentMode_ShouldPropagate);
    CMSampleTimingInfo timing = { CMTimeMake(1, kFPS), CMTimeMake((int64_t)stamp, 1000000000), kCMTimeInvalid };
    CMVideoFormatDescriptionRef format = NULL;
    CMSampleBufferRef sb = NULL;
    OSStatus rc = CMVideoFormatDescriptionCreateForImageBuffer(kCFAllocatorDefault, pixel, &format);
    if (!rc && format) rc = CMSampleBufferCreateReadyWithImageBuffer(kCFAllocatorDefault, pixel, format,
                                                                     &timing, &sb);
    if (format) CFRelease(format);
    if (rc || !sb) {
        if (sb) CFRelease(sb);
        return NO;
    }
    BOOL gap = _gap || (_lastTimestamp && stamp - _lastTimestamp > frameNs + frameNs / 2);
    [_stream sendSampleBuffer:sb
                discontinuity:gap ? CMIOExtensionStreamDiscontinuityFlagSampleDropped
                                  : CMIOExtensionStreamDiscontinuityFlagNone
        hostTimeInNanoseconds:stamp];
    CFRelease(sb);
    return YES;
}

/* The client queue owns delivery and the generation check. Never retry an
 * open after an error. A new system request must start a fresh session. */
- (void)complete:(CVPixelBufferRef)pixel generation:(uint64_t)generation
       timestamp:(uint64_t)stamp error:(int)rc
{
    if (_generation != generation || _host.active != self) {
        discardPixelBuffer(pixel);
        return;
    }
    _pending = NO;
    uint64_t now = uptimeNs();
    if (![self hasAudience]) rc = ECANCELED;
    else if (now - _progress >= stallNs) rc = ETIMEDOUT;
    else if (!rc && (!stamp || stamp <= _lastTimestamp || stamp > now || now - stamp > stallNs))
        rc = EPROTO;
    if (!rc && ![self deliver:pixel timestamp:stamp]) rc = EIO;
    if (rc) {
        discardPixelBuffer(pixel);
        if (rc == EAGAIN) {
            ++_skipped;
            _gap = YES;
        } else {
            [self endCapture:rc];
        }
        return;
    }
    _progress = now;
    _lastTimestamp = stamp;
    ++_sent;
    _gap = NO;
}

- (void)tick:(uint64_t)generation
{
    SCProvider *host = _host;
    if (host.active != self || _generation != generation) return;
    if (![self hasAudience]) {
        [self endCapture:ECANCELED];
        return;
    }
    if (uptimeNs() - _progress >= stallNs) {
        [self endCapture:ETIMEDOUT];
        return;
    }
    if (_pending) return;
    CVPixelBufferRef pixel = NULL;
    NSDictionary *limits = @{(id)kCVPixelBufferPoolAllocationThresholdKey: @(kBufferLimit)};
    CVReturn rc = CVPixelBufferPoolCreatePixelBufferWithAuxAttributes(kCFAllocatorDefault, _pool,
                                                    (__bridge CFDictionaryRef)limits, &pixel);
    if (rc == kCVReturnWouldExceedAllocationThreshold) {
        ++_skipped;
        _gap = YES;
        return;
    }
    if (rc || !pixel) {
        [self endCapture:ENOMEM];
        return;
    }
    _pending = YES;
    dispatch_async(host.io, ^{
        @autoreleasepool {
            int result = EIO;
            uint64_t stamp = 0;
            if (CVPixelBufferLockBaseAddress(pixel, 0) == kCVReturnSuccess) {
                uint8_t *out = CVPixelBufferGetBaseAddress(pixel);
                size_t pitch = CVPixelBufferGetBytesPerRow(pixel);
                size_t bytes = CVPixelBufferGetDataSize(pixel);
                if (out && pitch >= kWidth * 4 && pitch <= bytes / kHeight) {
                    /* Clear row padding on reuse, as clients receive the whole IOSurface. */
                    if (pitch != kWidth * 4 || pitch * kHeight != bytes) memset(out, 0, bytes);
                    result = sc_next(self->_client, out, pitch, bytes, &stamp);
                }
                if (CVPixelBufferUnlockBaseAddress(pixel, 0)) result = EIO;
            }
            dispatch_async(host.callbacks, ^{
                [self complete:pixel generation:generation timestamp:stamp error:result];
                CVPixelBufferRelease(pixel);
            });
        }
    });
}

- (BOOL)startStreamAndReturnError:(NSError **)outError
{
    SCProvider *host = _host;
    if (!host || !_admitted.count) return reject(outError, EACCES);
    if (host.active) return host.active == self ? YES : reject(outError, EBUSY);
    NSDictionary *attrs = @{
        (id)kCVPixelBufferWidthKey: @(kWidth),
        (id)kCVPixelBufferHeightKey: @(kHeight),
        (id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA),
        (id)kCVPixelBufferIOSurfacePropertiesKey: @{}
    };
    if (CVPixelBufferPoolCreate(kCFAllocatorDefault, NULL, (__bridge CFDictionaryRef)attrs, &_pool))
        return reject(outError, ENOMEM);
    host.active = self;
    _sent = _skipped = _lastTimestamp = 0;
    _pending = _gap = NO;
    _timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, host.callbacks);
    if (!_timer) {
        [self endCapture:ENOMEM];
        return reject(outError, ENOMEM);
    }
    const uint64_t generation = ++_generation;
    __weak SCCamera *weakSelf = self;
    dispatch_source_set_event_handler(_timer, ^{
        @autoreleasepool { [weakSelf tick:generation]; }
    });
    dispatch_source_set_timer(_timer, dispatch_time(DISPATCH_TIME_NOW, frameNs), frameNs, NSEC_PER_MSEC);
    dispatch_activate(_timer);
    __block int rc = EIO;
    dispatch_sync(host.io, ^{
        rc = sc_open(self->_lens, &self->_client);
        if (!rc && !self->_client) rc = EIO;
    });
    if (rc) {
        [self endCapture:rc];
        return reject(outError, rc);
    }
    _progress = uptimeNs();
    os_log(OS_LOG_DEFAULT, "SurfaceCamera start lens=%u", _lens);
    return YES;
}
@end

@implementation SCProvider {
    NSMutableSet<NSUUID *> *_clients;
    NSMutableArray<SCCamera *> *_cameras;
}

- (instancetype)init
{
    if (!(self = [super init])) return nil;
    _callbacks = dispatch_queue_create("surface.camera.cmio", DISPATCH_QUEUE_SERIAL);
    _io = dispatch_queue_create("surface.camera.capture", DISPATCH_QUEUE_SERIAL);
    _provider = [CMIOExtensionProvider providerWithSource:self clientQueue:_callbacks];
    if (!_provider) return nil;
    _clients = [NSMutableSet set];
    _cameras = [NSMutableArray array];
    __block uint32_t mask = 0;
    /* The driver shows itself when the volume with the cameras' settings is there. */
    dispatch_sync(_io, ^{ for (unsigned i = 0; i < 50 && !(mask = sc_available()); ++i) usleep(100000); });
    NSMutableSet<NSUUID *> *used = [NSMutableSet set];
    const uint32_t lenses[] = { SC_FRONT, SC_REAR };
    for (unsigned i = 0; i < 2; ++i) {
        const uint32_t lens = lenses[i];
        if (!(mask & (1u << lens))) continue;
        NSString *prefix = lens == SC_FRONT ? @"SurfaceCameraFront" : @"SurfaceCameraRear";
        NSUUID *dev = objectID([prefix stringByAppendingString:@"DeviceID"]);
        NSUUID *stream = objectID([prefix stringByAppendingString:@"StreamID"]);
        if (!dev || !stream || [dev isEqual:stream] || [used containsObject:dev] || [used containsObject:stream]) {
            os_log_error(OS_LOG_DEFAULT, "SurfaceCamera invalid bundle identifiers lens=%u", lens);
            continue;
        }
        SCCamera *camera = [[SCCamera alloc] initWithProvider:self lens:lens device:dev stream:stream];
        NSError *error = nil;
        if (!camera || ![_provider addDevice:camera.device error:&error]) {
            os_log_error(OS_LOG_DEFAULT, "SurfaceCamera registration failed lens=%u", lens);
            continue;
        }
        [used addObject:dev];
        [used addObject:stream];
        [_cameras addObject:camera];
    }
    return self;
}

- (BOOL)connected:(NSUUID *)clientID
{
    return clientID && [_clients containsObject:clientID];
}

- (BOOL)connectClient:(CMIOExtensionClient *)client error:(NSError **)outError
{
    if (!client.clientID) return reject(outError, EACCES);
    [_clients addObject:client.clientID];
    return YES;
}

- (void)disconnectClient:(CMIOExtensionClient *)client
{
    if (!client.clientID) return;
    [_clients removeObject:client.clientID];
    for (SCCamera *camera in _cameras) [camera disconnect:client.clientID];
}

- (NSSet<CMIOExtensionProperty> *)availableProperties
{
    return [NSSet setWithObjects:CMIOExtensionPropertyProviderManufacturer, CMIOExtensionPropertyProviderName, nil];
}

- (CMIOExtensionProviderProperties *)providerPropertiesForProperties:(NSSet<CMIOExtensionProperty> *)properties
                                                               error:(NSError **)outError
{
    (void)outError;
    CMIOExtensionProviderProperties *p = [CMIOExtensionProviderProperties providerPropertiesWithDictionary:@{}];
    if ([properties containsObject:CMIOExtensionPropertyProviderManufacturer]) p.manufacturer = @"SurfaceDarwin";
    if ([properties containsObject:CMIOExtensionPropertyProviderName]) p.name = @"Surface Camera";
    return p;
}

- (BOOL)setProviderProperties:(CMIOExtensionProviderProperties *)p error:(NSError **)outError
{
    if (p.name || p.manufacturer) return reject(outError, ENOTSUP);
    return YES;
}
@end

int main(void)
{
    @autoreleasepool {
        /* CMIO holds its source weakly. Keep the provider alive through the run loop. */
        __attribute__((objc_precise_lifetime)) SCProvider *source = [SCProvider new];
        if (!source) return 1;
        [CMIOExtensionProvider startServiceWithProvider:source.provider];
        CFRunLoopRun();
    }
    return 0;
}
