// SPDX-License-Identifier: GPL-2.0-or-later
// Part of the separate xnulinux overlay. Keep the original encoder alive
// until we know whether the whole command buffer is eligible. Never change
// a resource at encode time. No IOSurface, NoCopy alias, private texture,
// fence, event, render pass or compute pass is silently reordered.
#pragma once
namespace surface23 {
static std::atomic<io_connect_t> channel{IO_OBJECT_NULL};
static std::atomic<bool> active{false};
static thread_local bool blitProbe=false;
static thread_local unsigned probeMask=0;
static std::atomic<unsigned> rendering{0}, computing{0}, compatBlits{0}, pending{0};

static bool eligible(size_t n, MTLResourceOptions options) {
    return n >= 16384 && n <= 4*1024*1024 &&
        (options & MTLResourceStorageModeMask) == MTLResourceStorageModeShared &&
        !(options & MTLResourceCPUCacheModeMask);
}
static bool range(XcmBuffer *b, NSUInteger off, NSUInteger n) {
    return b && b->_handle && !b->_fallbackPtr && eligible(n,b->_options) &&
           off<=b->_length && n<=b->_length-off;
}
static bool perform(XcmBuffer *src, NSUInteger so, XcmBuffer *dst, NSUInteger off,
                    NSUInteger n, uint8_t value) {
    io_connect_t port = channel.load();
    if (!active.load() || !port) return false;
    auto *out=(uint8_t *)xm2v_buffer_contents(dst->_handle);
    auto *in=src ? (const uint8_t *)xm2v_buffer_contents(src->_handle) : nullptr;
    if (!out || (src && !in)) return false;
    size_t done=n;
    uint64_t byte=value;
    kern_return_t rc;
    for (unsigned attempt=0;;attempt++) {
        done=n;
        rc=src ? IOConnectCallStructMethod(port,blitProbe ? 9:4,in+so,n,out+off,&done):
                 IOConnectCallMethod(port,blitProbe ? 8:5,&byte,1,nullptr,0,nullptr,nullptr,out+off,&done);
        if (!blitProbe || rc!=kIOReturnBusy || attempt>=40) break;
        usleep(2500);
    }
    if (blitProbe && rc==KERN_SUCCESS && done==n) probeMask|=src ? 2:1;
    if (rc==kIOReturnNotReady || rc==kIOReturnOffline) active.store(false);
    return rc==KERN_SUCCESS && done==n;
}
typedef bool (^Operation)(Xm2vBlitEncoder *);
static bool append(XcmCommandBuffer *cb, XcmBuffer *src, NSUInteger so,
                   XcmBuffer *dst, NSUInteger off, NSUInteger n, uint8_t value) {
    if (!active.load() || cb->_s23Mixed || cb->_s23Ops.count>=64 || !range(dst,off,n) ||
        (src && (!range(src,so,n) || src==dst))) return false;
    if (!cb->_s23Ops) cb->_s23Ops=[NSMutableArray array];
    Operation op=^bool(Xm2vBlitEncoder *legacy) {
        if (!legacy) return perform(src,so,dst,off,n,value);
        if (src) return xm2v_blit_encoder_copy_buffer_to_buffer(legacy,src->_handle,so,dst->_handle,off,n);
        return xm2v_blit_encoder_fill_buffer(legacy,dst->_handle,off,n,value);
    };
    [cb->_s23Ops addObject:[op copy]];
    return true;
}
// A failed or busy transfer falls back from that operation onwards. A
// completed prefix has already been made visible in the same shared bytes.
static void drain(XcmCommandBuffer *,bool);
static void finish(XcmCommandBuffer *cb, Xm2vBlitEncoder *current, bool gpu) {
    drain(cb,false);
    cb->_s23Mixed=YES;
    auto *enc=current ? current:cb->_s23Held;
    if (!enc) return;
    for (Operation op in cb->_s23Ops) {
        if (gpu && op(nullptr)) continue;
        gpu=false;
        if (!op(enc)) os_log_error(OS_LOG_DEFAULT,"SurfaceMetal r23 legacy blit rejected");
        ++compatBlits;
    }
    cb->_s23Ops=nil;
    if (!current) {xm2v_blit_encoder_end(enc);cb->_s23Held=nullptr;}
}
static void other(XcmCommandBuffer *cb, Xm2vBlitEncoder *enc) {
    finish(cb,enc,false);
    ++compatBlits;
}
// The single timer is the sole consumer. Pack two bounded counters per
// MIG scalar. A failed send or a clipped count remains pending next tick.
static bool reportPipelines(io_connect_t port) {
    uint64_t words[16]{};
    bool changed=false;
    for (unsigned i=0;i<16;i++) {
        words[i]=std::min(65535u,pipeCounts[i].load());
        changed|=words[i]!=0;
    }
    if (!changed) return false;
    if (IOConnectCallScalarMethod(port,23,words,16,nullptr,nullptr)==KERN_SUCCESS) {
        for (unsigned i=0;i<16;i++) if (words[i]) pipeCounts[i].fetch_sub(unsigned(words[i]));
    } else ++airCounts[31];
    return true;
}
static bool reportAIR(io_connect_t port,unsigned selector=22,std::atomic<unsigned> *counts=airCounts) {
    uint64_t words[16]{};
    bool changed=false;
    for (unsigned i=0;i<32;i++) {
        unsigned n=std::min(65535u,counts[i].load());
        words[i/2]|=uint64_t(n)<<(32*(i%2));
        changed|=n!=0;
    }
    if (!changed) return false;
    if (IOConnectCallScalarMethod(port,selector,words,16,nullptr,nullptr)==KERN_SUCCESS) {
        for (unsigned i=0;i<32;i++) {
            unsigned n=unsigned(words[i/2]>>(32*(i%2)));
            if (n) counts[i].fetch_sub(n);
        }
    } else ++airCounts[31];
    return true;
}
static void watch(io_connect_t port,void (^ready)(void)) {
    // A channel opened during boot stays usable across power epochs.
    // Report compatibility work separately from kernel-verified completions.
    static dispatch_source_t timer;
    timer=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,
                                  dispatch_get_global_queue(QOS_CLASS_UTILITY,0));
    if (!timer) return;
    dispatch_source_set_timer(timer, dispatch_time(DISPATCH_TIME_NOW,NSEC_PER_SEC),
                              NSEC_PER_SEC, NSEC_PER_SEC/4);
    dispatch_source_set_event_handler(timer,^{
        uint64_t counts[]={rendering.exchange(0),computing.exchange(0),compatBlits.exchange(0)};
        bool changed=reportAIR(port);
        changed|=reportPipelines(port);
        changed|=reportAIR(port,24,routeCounts);
        bool activity=changed || counts[0] || counts[1] || counts[2];
        if (!strcmp(getprogname(),"WindowServer")) {
            uint64_t part[10]{};
            bool observed=false;
            for (unsigned i=0;i<10;i++) {
                auto n=statistics[i].exchange(0);
                part[i]=n>65535 ? 65535:n;
                observed|=!!n;
            }
            if (observed) IOConnectCallScalarMethod(port,15,part,10,nullptr,nullptr);
            observed=false;
            for (unsigned i=0;i<10;i++) {
                auto n=detail[i].exchange(0);
                part[i]=n>65535 ? 65535:n;
                observed|=!!n;
            }
            if (observed) IOConnectCallScalarMethod(port,16,part,10,nullptr,nullptr);
            // A timer source serializes callbacks and coalesces missed ticks.
            // No waits or probe retries run on a WindowServer drawing thread.
            if (ready) ready();
        }
        if (activity) {
            for (auto &c:counts) if (c>65535) c=65535;
            IOConnectCallScalarMethod(port,6,counts,3,nullptr,nullptr);
        }
        if (!active.load() && (activity || !strcmp(getprogname(),"WindowServer"))) {
            uint64_t reply=0;
            uint32_t count=1;
            if (IOConnectCallScalarMethod(port,0,nullptr,0,&reply,&count)==KERN_SUCCESS &&
                count==1 && reply==1) active.store(true);
        }
    });
    dispatch_resume(timer);
}
} // namespace surface23
