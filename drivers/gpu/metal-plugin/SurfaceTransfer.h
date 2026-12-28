// SPDX-License-Identifier: GPL-2.0-or-later
// Separate xnulinux plug-in extension. The normal command encoders and
// resource ownership stay inside the original Metal implementation.
#pragma once
#include <IOKit/IOKitLib.h>
#include <dispatch/dispatch.h>
#include <os/log.h>
#include <atomic>
#include <cstring>

namespace surface29 {
static thread_local bool probe = false, gpuReceipt = false;

static bool transfer(const void *src, void *dst, size_t length) {
    auto port = channel.load();
    if (!port || !src || !dst || !active.load()) return false;
    size_t written = length;
    kern_return_t rc;
    // Retry only the asynchronous WindowServer self-check. Ordinary Metal
    // calls fall through to the CPU immediately on contention.
    for (unsigned i=0;;i++) {
        written=length;
        rc=IOConnectCallStructMethod(port,probe ? 2:1,src,length,dst,&written);
        if (!probe || rc!=kIOReturnBusy || i>=12) break;
        ++detail[8];
        usleep(5000);
    }
    if (rc == kIOReturnNotReady || rc == kIOReturnOffline) active.store(false);
    bool ok = rc==KERN_SUCCESS && written==length && (!probe || !memcmp(src,dst,length));
    if (probe) {
        gpuReceipt=ok;
        if (!ok) os_log_error(OS_LOG_DEFAULT, "SurfaceMetal rc32 transfer rc=%{public}x size=%{public}llu",
                              unsigned(rc),(unsigned long long)written);
    }
    return ok;
}
static id gpuBuffer(id device, const void *bytes, NSUInteger n, MTLResourceOptions opts) {
    if (!bytes || !active.load() || !eligible(n,opts)) return nil;
    auto *handle = xm2v_buffer_new(gXm2vDevice,n,opts,nullptr);
    if (!handle) return nil;
    XcmBuffer *b = [[XcmBuffer alloc] initWithHandle:handle device:device options:opts];
    if (!b || !transfer(bytes, xm2v_buffer_contents(handle), n)) return nil;
    b->_s30Owned=YES;
    return b;
}

// Exercise the real MTLCommandBuffer and encoder on an isolated queue.
// Both completion receipts and a shared-memory readback must agree.
static void checkBlit(id<MTLDevice> dev, io_connect_t port, uint64_t epoch) {
  for (unsigned attempt=1;attempt<=3;attempt++) @autoreleasepool {
    id<MTLCommandQueue> queue=[dev newCommandQueue];
    id<MTLBuffer> a=[dev newBufferWithLength:16384 options:MTLResourceStorageModeShared];
    id<MTLBuffer> b=[dev newBufferWithLength:16384 options:MTLResourceStorageModeShared];
    if (!queue || !a.contents || !b.contents) return;
    memset(a.contents,0x2a,16384);
    memset(b.contents,0x67,16384);
    id<MTLCommandBuffer> cb=[queue commandBuffer];
    id<MTLBlitCommandEncoder> enc=[cb blitCommandEncoder];
    if (!enc) return;
    [enc fillBuffer:a range:NSMakeRange(0,16384) value:0x83];
    [enc copyFromBuffer:a sourceOffset:0 toBuffer:b destinationOffset:0 size:16384];
    [enc endEncoding];
    dispatch_semaphore_t done=dispatch_semaphore_create(0);
    if (!done) return;
    [cb addCompletedHandler:^(id<MTLCommandBuffer>) { dispatch_semaphore_signal(done); }];
    probeMask=0;blitProbe=true;
    [cb commit];
    blitProbe=false;
    // Wait only on the background test queue. The callback follows the
    // compatibility layer's completion and shared-resource synchronization.
    auto begin=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    long timeout=dispatch_semaphore_wait(done,dispatch_time(DISPATCH_TIME_NOW,2*NSEC_PER_SEC));
    uint64_t ms=(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-begin)/1000000u;
    unsigned status=unsigned(cb.status), mismatch=0;
    if (status==MTLCommandBufferStatusCompleted) {
        const auto *x=(const uint8_t *)a.contents,*y=(const uint8_t *)b.contents;
        for (unsigned i=0;i<16384;i++) {
            if (!x || x[i]!=0x83) mismatch|=1;
            if (!y || y[i]!=0x83) mismatch|=2;
        }
    }
    const bool ok=probeMask==3 && status==MTLCommandBufferStatusCompleted && !mismatch;
    const uint64_t report[]={epoch,attempt,probeMask,status,mismatch,ms>60000 ? 60000:ms};
    kern_return_t rc=kIOReturnBusy;
    for (unsigned i=0;i<41 && rc==kIOReturnBusy;i++) {
        if (i) usleep(2500);
        rc=IOConnectCallScalarMethod(port,20,report,6,nullptr,nullptr);
    }
    os_log(OS_LOG_DEFAULT,"SurfaceMetal rc32 command mask=%{public}u verified=%{public}u rc=%{public}x status=%{public}u mismatch=%{public}u timeout=%{public}d try=%{public}u",
           probeMask,unsigned(ok && rc==KERN_SUCCESS),unsigned(rc),status,mismatch,int(timeout),attempt);
    if (ok || mismatch || rc!=KERN_SUCCESS || attempt==3) return;
    ++detail[8];
    usleep(10000);
    uint64_t current=0;
    uint32_t n=1;
    if (IOConnectCallScalarMethod(port,17,nullptr,0,&current,&n)!=KERN_SUCCESS ||
        n!=1 || current!=epoch) return;
  }
}

// Connect off the loader thread. No user-mode wait in the swap path, no
// exported GPU addresses, and no method to submit arbitrary packets.
static void start(id<MTLDevice> dev, io_service_t service) {
    if (!dev || !service || IOObjectRetain(service) != KERN_SUCCESS) return;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        @autoreleasepool {
            io_connect_t port = 0;
            const bool ws = !strcmp(getprogname(), "WindowServer");
            unsigned attempts = ws ? 90 : 1;
            for (unsigned i=0; i<attempts && !port; ++i) {
                if (i) sleep(1);
                kern_return_t rc=IOServiceOpen(service,mach_task_self(),0x4d37,&port);
                if (rc==KERN_SUCCESS && port) break;
                port=0;
                if (ws && (!i || i==attempts-1 || rc==kIOReturnNotPermitted))
                    os_log_error(OS_LOG_DEFAULT,"SurfaceMetal rc32 open rc=%{public}x try=%{public}u",unsigned(rc),i+1);
                // A policy denial is final. Retry only transient startup races.
                if (rc!=kIOReturnNotReady && rc!=kIOReturnNoDevice && rc!=kIOReturnOffline &&
                    rc!=kIOReturnBusy && rc!=kIOReturnNotFound) break;
            }
            IOObjectRelease(service);
            if (!port) return;
            io_connect_t expected = 0;
            if (!channel.compare_exchange_strong(expected,port)) {
                IOServiceClose(port);
                return;
            }
            // Selector 0 establishes the connection. A separate epoch
            // query starts the self-check only after the ring is idle.
            __block uint64_t tested=0,attempted=0;
            __block unsigned attemptsInEpoch=0;
            watch(port,^{
                @autoreleasepool {
                    uint64_t epoch=0;
                    uint32_t n=1;
                    kern_return_t rc=IOConnectCallScalarMethod(port,17,nullptr,0,&epoch,&n);
                    if (rc!=KERN_SUCCESS || n!=1 || !epoch) return;
                    active.store(true);
                    if (epoch==tested) return;
                    if (epoch!=attempted) {attempted=epoch;attemptsInEpoch=0;}
                    if (attemptsInEpoch>=4) return;
                    if (++attemptsInEpoch>1) ++detail[8];
                    os_log(OS_LOG_DEFAULT,"SurfaceMetal rc32 epoch=%{public}llu try=%{public}u",
                           (unsigned long long)epoch,attemptsInEpoch);
                    // Exercise the actual MTLDevice entry, including CPU
                    // fallback. Require a separate hardware-side receipt.
                    uint32_t *src = (uint32_t *)malloc(16384);
                    if (!src) return;
                    for (unsigned j=0;j<4096;j++) src[j]=0xff000000u | (j*0x010713u & 0xffffff);
                    gpuReceipt=false;
                    probe=true;
                    id<MTLBuffer> b = [dev newBufferWithBytes:src length:16384
                                                     options:MTLResourceStorageModeShared];
                    probe=false;
                    bool ok=b && b.length==16384 && b.contents && !memcmp(src,b.contents,16384);
                    uint64_t summary = (ok && gpuReceipt) ? 1 : 0;
                    rc=IOConnectCallScalarMethod(port,3,&summary,1,nullptr,nullptr);
                    os_log(OS_LOG_DEFAULT,"SurfaceMetal rc32 probe gpu=%{public}u readback=%{public}u ack=%{public}x",
                           unsigned(gpuReceipt),unsigned(ok),unsigned(rc));
                    free(src);
                    if (summary && rc==KERN_SUCCESS) tested=epoch;
                    if (summary && rc==KERN_SUCCESS) {
                        checkBlit(dev,port,epoch);
                        checkRender(dev,port);
                    }
                }
            });
            for (unsigned i=0;i<attempts;i++) {
                uint64_t reply = 0;
                uint32_t count = 1;
                kern_return_t rc=IOConnectCallScalarMethod(port,0,nullptr,0,&reply,&count);
                if (rc!=KERN_SUCCESS || count!=1 || reply>2) {
                    if (ws) os_log(OS_LOG_DEFAULT,"SurfaceMetal rc32 query rc=%{public}x state=%{public}llu",
                                   unsigned(rc),(unsigned long long)reply);
                    break;
                }
                if (reply==1) {
                    active.store(true);
                    break;
                }
                if (i+1<attempts) sleep(1);
            }
        }
    });
}
} // namespace surface29
