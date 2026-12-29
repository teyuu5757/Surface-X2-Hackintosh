// SPDX-License-Identifier: GPL-2.0-or-later
// Part of the separate xnulinux overlay. Defer shared buffer operations
// until we know whether the whole command buffer is eligible. Never change
// a resource at encode time. No IOSurface, NoCopy alias, private texture,
// fence, event, render pass or compute pass is silently reordered.
#pragma once
#include "SurfaceCanvas.h"
namespace surface29 {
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
    return [b isKindOfClass:XcmBuffer.class] && b->_handle && !b->_fallbackPtr && eligible(n,b->_options) &&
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
// Only valid within one drain. The buffer is retained by the original
// command buffer. Never forward to another view or across an unknown writer.
static XcmTexture *allocation(XcmTexture *t) {return t ? (t->_s29Root ?: t):nil;}
// Treat any ambiguous range as the entire allocation. Only a known mip
// and array slice of ordinary XCM-owned linear colour storage can be
// independent. Neither a second handle nor a smaller extent proves that.
static bool coordinates(XcmTexture *t,NSUInteger &mip,NSUInteger &slice) {
    auto *root=allocation(t);
    if (!root || !root->_handle || !t->_handle || t->_s30Opaque ||
        root->_iosurface || root->_buffer || t->_iosurface || t->_buffer ||
        root->_depth!=1 || root->_sampleCount!=1 ||
        (root->_textureType!=MTLTextureType2D && root->_textureType!=MTLTextureType2DArray) ||
        mip>=t->_mipLevels || slice>=t->_arrayLength ||
        t->_s30Mip>=root->_mipLevels || t->_s30Slice>=root->_arrayLength ||
        mip>=root->_mipLevels-t->_s30Mip || slice>=root->_arrayLength-t->_s30Slice)
        return false;
    mip+=t->_s30Mip;
    slice+=t->_s30Slice;
    return true;
}
struct PendingImage {
    XcmTexture *target=nil;
    XcmBuffer *owner=nil;
    size_t offset=0,pitch=0;
    bool buffersSafe=false;
    NSUInteger level=0,slice=0;
    const PendingImage *previous=nullptr;
    // Empty for a complete image. A patch can feed another LOAD only
    // if all draws in it stay inside this region. Never sample a patch.
    MTLScissorRect region{};
    // A finished pass. Rows it did not need are read when a later one does.
    std::shared_ptr<Canvas> canvas;
    // Newest write wins. Views of one allocation have relative levels,
    // so an overlapping view cuts the search short even if its size fits.
    bool resolve(XcmTexture *t,NSUInteger mip,NSUInteger layer,const PendingImage *&image) const {
        image=nullptr;
        for (auto *v=this;v;v=v->previous) {
            if (!v->target) return false;
            auto *a=allocation(v->target),*b=allocation(t);
            if (a!=b) {
                if (a->_handle==b->_handle) {track(OutStat::Alias);return false;}
                continue;
            }
            if (v->target!=t) {
                NSUInteger x=v->level,y=v->slice,u=mip,w=layer;
                if (coordinates(v->target,x,y) && coordinates(t,u,w) && (x!=u || y!=w)) continue;
                track(OutStat::Alias);return false;
            }
            if (v->level==mip && v->slice==layer) {
                image=v;return true;
            }
        }
        // Until the original CB executes, only unrelated private storage
        // may be read directly, and only after a fully tracked prefix.
        auto *base=allocation(t);
        return buffersSafe && base && !base->_buffer && !base->_iosurface &&
            (base->_options&MTLResourceStorageModeMask)==MTLResourceStorageModePrivate;
    }
    // The pixels of PART, in the texture's own format.
    bool copy(XcmTexture *t,uint8_t *dst,size_t row,const MTLScissorRect &part,size_t pixel) const {
        if (region.width && !insideRect(part,region)) return false;
        if (target!=t || !owner || !owner->_handle || emptyRect(part) || !pixel || part.width>65536) return false;
        if (canvas && (!canvas->packed || canvas->stored!=pixel || !canvas->ensure(part))) return false;
        const size_t left=part.x*pixel,bytes=part.width*pixel;
        if (left>pitch || bytes>pitch-left || bytes>row || offset>owner->_length ||
            left+bytes>owner->_length-offset ||
            part.y+part.height-1>(owner->_length-offset-left-bytes)/pitch) return false;
        auto *src=(const uint8_t *)xm2v_buffer_contents(owner->_handle);
        if (!src) return false;
        src+=offset+part.y*pitch+left;
        for (size_t y=0;y<part.height;y++) memcpy(dst+y*row,src+y*pitch,bytes);
        return true;
    }
};
static bool privateStorage(XcmTexture *t) {
    return (t->_options&MTLResourceStorageModeMask)==MTLResourceStorageModePrivate;
}
// Like X1ESurfaceFence.h (eaa3489), check writers of the actual backing.
// A handle, the IOSurface seed alone, or the absence of a same-queue GPU
// job is insufficient. Use the XCM producer registry *without waiting*.
static bool writersDone(uint32_t sid,XcmCommandBuffer *self=nil) {
    std::unique_lock<std::mutex> lock(gIOSurfaceWriterLock,std::try_to_lock);
    if (!lock.owns_lock() || !sid) return false;
    // SELF has queued a store of its own, which cannot run before commit.
    auto done=[&](XcmCommandBuffer *cmd) {
        return !cmd || cmd==self || __atomic_load_n(&cmd->_s30Published,__ATOMIC_ACQUIRE);
    };
    auto last=gIOSurfaceLastWriter.find(sid);
    if (last!=gIOSurfaceLastWriter.end() && !done(last->second)) return false;
    auto earlier=gIOSurfaceEarlierWriters.find(sid);
    if (earlier!=gIOSurfaceEarlierWriters.end())
        for (auto &writer:earlier->second) if (!done(writer)) return false;
    return true;
}
// Every address through which B's bytes can be read or written. XCM may
// keep a copy of a no-copy buffer, so include its owner's pages as well.
static Memory pagesOf(XcmBuffer *b) {
    Memory m;
    m.add(b->_handle ? xm2v_buffer_contents(b->_handle):nullptr,b->_length);
    if (b->_fallbackPtr) m.add(b->_fallbackPtr,b->_fallbackLen);
    return m;
}
static Memory pagesOf(XcmTexture *t) {
    Memory m;
    if (t->_buffer) m=pagesOf(t->_buffer);
    // A protected surface has no address here. In place, its kernel mapping
    // is the buffer above. Otherwise its own pages are unknown.
    if (t->_iosurface) {
        if (void *base=IOSurfaceGetBaseAddress(t->_iosurface)) m.add(base,IOSurfaceGetAllocSize(t->_iosurface));
        else if (!t->_iosurfaceInPlace) m.known=false;
    }
    if (m.pieces.empty()) m.known=false;
    return m;
}
// Can a buffer bound by the replayed prefix write these pages? OWNED is
// ordinary storage from the allocator, distinct from all other such
// storage. A buffer over somebody else's pages needs the full comparison.
static bool exposedPages(XcmCommandBuffer *cb,Xm2vBuffer *handle,bool owned,const Memory &pages,unsigned *how=nullptr) {
    const auto found=[&](unsigned i,Cost::Alias kind) {
        if (how) *how=kind|(cb->_s33Guessed[i] ? Cost::UnknownAccess:0);
        return true;
    };
    if (cb->_s30OpaqueBuffers) return true;
    for (unsigned i=0;i<cb->_s30Bound;i++) {
        auto *b=cb->_s30Buffers[i];
        if (b->_handle==handle) return found(i,Cost::SameBuffer);
        if (owned && b->_s30Owned) continue;
        while (cb->_s30Pages.size()<=i) cb->_s30Pages.push_back(pagesOf(cb->_s30Buffers[cb->_s30Pages.size()]));
        if (!cb->_s30Pages[i].separate(pages)) return found(i,Cost::SharedPages);
    }
    return false;
}
// A pass owns its snapshots until publish. Revalidate even after the
// synchronous Adreno call. No IOSurface lock spans submission or replay.
struct SharedReads {
    struct Entry { XcmTexture *texture=nil; uint32_t seed=0; };
    Entry images[16];
    unsigned count=0;
    static bool deny(XcmCommandBuffer *cb,Cost::Block reason,const char *file=__builtin_FILE(),
                     unsigned line=__builtin_LINE()) {
        stop(file,line);
        cb->_s30Cost.fields[Cost::Denied]|=reason;
        return false;
    }
    bool allow(XcmCommandBuffer *cb,XcmTexture *t,NSUInteger mip,NSUInteger slice,MTLTextureUsage use) {
        if (!t->_iosurface || !t->_iosurfaceInPlace) return deny(cb,Cost::Shadow);
        if (t->_s29Root || t->_s30Opaque || mip || slice || !t->_buffer || !t->_buffer->_handle ||
            t->_mipLevels!=1 || t->_arrayLength!=1 || t->_iosurfacePlane ||
            t->_iosurfaceIsYCbCrBacking || !(t->_usage&use) ||
            (t->_usage&MTLTextureUsageShaderWrite)) return deny(cb,Cost::Layout);
        if (!cb->_s29Draining || cb->_s29UnknownWrites || cb->_s29Blocked || !cb->_s29Count)
            return deny(cb,Cost::Prefix);
        if (!cb->_s29First || pending.load()!=1) return deny(cb,Cost::Busy);
        auto sid=IOSurfaceGetID(t->_iosurface);
        for (unsigned i=0;i<cb->_s29Count;i++) {
            auto *other=cb->_s29Writes[i];
            if (!other || !other->_handle || other==t || t->_handle==other->_handle ||
                (other->_iosurface && IOSurfaceGetID(other->_iosurface)==sid) ||
                (other->_buffer && (!other->_iosurface || other->_buffer==t->_buffer ||
                 other->_buffer->_handle==t->_buffer->_handle))) return deny(cb,Cost::Overlap);
        }
        // A legacy shader can also reach the surface through a buffer.
        // The allocator never hands out a surface's pages.
        if (cb->_s30OpaqueBuffers || (cb->_s30Bound &&
            exposedPages(cb,t->_buffer->_handle,true,pagesOf(t)))) return deny(cb,Cost::Overlap);
        if (!writersDone(sid)) return deny(cb,Cost::Writer);
        for (unsigned i=0;i<count;i++) {
            auto &ref=images[i];
            if (ref.texture==t) return ref.seed==IOSurfaceGetSeed(t->_iosurface) || deny(cb,Cost::Changed);
        }
        if (count==16) return deny(cb,Cost::Limit);
        images[count++]={t,IOSurfaceGetSeed(t->_iosurface)};
        return true;
    }
    bool valid(XcmCommandBuffer *cb) const {
        if (!count) return true;
        if (pending.load()!=1) return deny(cb,Cost::Busy);
        for (unsigned i=0;i<count;i++) {
            auto &ref=images[i];
            IOSurfaceRef s=ref.texture->_iosurface;
            if (IOSurfaceGetSeed(s)!=ref.seed) return deny(cb,Cost::Changed);
            if (!writersDone(IOSurfaceGetID(s))) return deny(cb,Cost::Writer);
        }
        return true;
    }
};
// A legacy prefix invalidates the staged bytes. Remember the exact writes
// (including resolve outputs) so unrelated images may still be sampled.
// Root references remain strong until the CB is released. No eviction.
static void rememberWrite(XcmCommandBuffer *cb,id texture,NSUInteger mip,NSUInteger slice,bool single=true) {
    if (!texture || cb->_s29UnknownWrites) return;
    if (![texture isKindOfClass:XcmTexture.class]) {untracked(cb,Cost::WriteTarget);return;}
    auto *t=(XcmTexture *)texture;
    auto *root=allocation(t);
    if (!root->_handle) {untracked(cb,Cost::WriteTarget);return;}
    // coordinates() intentionally excludes shared images. Record only
    // the unique subresource of a directly mapped, single-plane root.
    // This does not permit independent() to read it through a view.
    bool direct=single && t==root && t->_iosurfaceInPlace && t->_iosurface && t->_buffer &&
        !t->_s30Opaque && !mip && !slice && !t->_iosurfacePlane && !t->_iosurfaceIsYCbCrBacking &&
        t->_textureType==MTLTextureType2D && t->_mipLevels==1 && t->_arrayLength==1 &&
        t->_sampleCount==1 && t->_depth==1;
    if (!direct && (!single || !coordinates(t,mip,slice))) mip=slice=NSNotFound;
    for (unsigned i=0;i<cb->_s29Count;i++) if (cb->_s29Writes[i]==root) {
        if (cb->_s30WrittenMip[i]==NSNotFound ||
            (cb->_s30WrittenMip[i]==mip && cb->_s30WrittenSlice[i]==slice)) return;
    }
    if (cb->_s29Count>=Cost::MaxAccesses) {untracked(cb,Cost::WriteTable);return;}
    cb->_s29Writes.push_back(root);
    cb->_s30WrittenMip.push_back(mip);
    cb->_s30WrittenSlice.push_back(slice);
    ++cb->_s29Count;
}
static void rememberPass(XcmCommandBuffer *cb,MTLRenderPassDescriptor *pass) {
    if (!pass) {untracked(cb,Cost::WriteTarget);return;}
    auto markAttachment=[&](MTLRenderPassAttachmentDescriptor *a) {
        bool single=pass.renderTargetArrayLength<=1;
        if (a.texture) rememberWrite(cb,a.texture,a.level,a.slice,single && !a.depthPlane);
        if (a.resolveTexture)
            rememberWrite(cb,a.resolveTexture,a.resolveLevel,a.resolveSlice,single && !a.resolveDepthPlane);
    };
    for (unsigned i=0;i<8;i++) markAttachment(pass.colorAttachments[i]);
    markAttachment(pass.depthAttachment);markAttachment(pass.stencilAttachment);
}
static bool independent(XcmCommandBuffer *cb,XcmTexture *t,NSUInteger mip,NSUInteger slice,MTLTextureUsage use) {
    if (!cb || !cb->_s29Draining || !cb->_s29First || pending.load()!=1 ||
        !cb->_s29Count || cb->_s29UnknownWrites || cb->_s29Blocked || !coordinates(t,mip,slice))
        return false;
    auto *root=allocation(t);
    // Shared storage here means a standalone XCM texture. A shared
    // IOSurface, buffer view or shader-writable allocation is not eligible.
    auto mode=root->_options&MTLResourceStorageModeMask;
    if ((mode!=MTLResourceStorageModePrivate && mode!=MTLResourceStorageModeShared) ||
        !(root->_usage&use) || (root->_usage&~(MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget)))
        return false;
    for (unsigned i=0;i<cb->_s29Count;i++) {
        auto *written=cb->_s29Writes[i];
        if (written!=root) {
            if (written->_handle==root->_handle) return false;
            continue;
        }
        if (cb->_s30WrittenMip[i]==NSNotFound ||
            (cb->_s30WrittenMip[i]==mip && cb->_s30WrittenSlice[i]==slice)) return false;
    }
    return true;
}
typedef bool (^Operation)(id<MTLBlitCommandEncoder>);
static void enqueue(XcmCommandBuffer *cb,id encoder,NSUInteger operations) {
    if (!cb->_s29Prior) cb->_s29Prior=[NSMutableArray array];
    [cb->_s29Prior addObject:encoder];
    cb->_s30QueuedOps+=operations;
}
static bool encodeStore(XcmCommandBuffer *cb,const Store &s) {
    auto &c=*s.canvas;
    const auto &r=s.region;
    auto *enc=xm2v_blit_encoder_new(cb->_handle);
    if (!enc) {track(OutStat::Encode);return false;}
    [cb retainResource:c.buffer];
    bool ok=xm2v_blit_encoder_copy_buffer_to_texture(enc,c.buffer->_handle,c.origin+(c.at(r.x,r.y)-c.data),
              c.pitch,c.pitch*r.height,r.width,r.height,1,s.target->_handle,s.slice,s.level,r.x,r.y,0,0);
    bool ended=xm2v_blit_encoder_end(enc);
    if (!ok) track(OutStat::Encode);
    if (!ended) track(OutStat::End);
    return ok && ended;
}
// Two stores whose order may matter. As in independent(), two objects over
// the same memory cannot be told apart, so they never pass each other.
static bool related(const Store &a,const Store &b) {
    auto *x=allocation(a.target),*y=allocation(b.target);
    return x==y || x->_handle==y->_handle || (x->_buffer && !x->_iosurface) || (y->_buffer && !y->_iosurface) ||
        (x->_iosurface && y->_iosurface && IOSurfaceGetID(x->_iosurface)==IOSurfaceGetID(y->_iosurface));
}
// S replaces the stores it covers, as long as only unrelated ones are between
// them. Nothing of this command reads the attachment in the meantime: later
// passes take their background and images from the canvases, and everything
// else that is encoded settles this list first.
static void putOff(XcmCommandBuffer *cb,Store &&s) {
    auto &all=cb->_s33Stores;
    for (size_t i=all.size();i--;) {
        auto &old=all[i];
        if (!related(old,s)) continue;
        if (old.target!=s.target || old.level!=s.level || old.slice!=s.slice ||
            !insideRect(old.region,s.region)) break;
        auto first=std::move(old.covered);
        old.covered.clear();
        first.push_back(std::move(old));
        s.covered.insert(s.covered.begin(),std::make_move_iterator(first.begin()),std::make_move_iterator(first.end()));
        all.erase(all.begin()+i);
    }
    s.turn=++cb->_s33Turn;
    all.push_back(std::move(s));
}
static void drain(XcmCommandBuffer *,bool);
static void settleStores(XcmCommandBuffer *);
static void barrier(XcmCommandBuffer *cb,unsigned reason) {
    mark(14,reason);
    if (!reason) untracked(cb,Cost::OpaqueBlit);
    // The first time for this command, and whether it was still being encoded.
    // REASON: 0 a blit, 1 compute, 2 a render pass, 3 an event.
    if (!cb->_s29Mixed) sites.add(6,Sites::code(cb->_s29Draining ? "bd":"be",reason));
    if (!cb->_s29Mixed) ++diagCounts[Barrier];
    cb->_s29Mixed=YES;
    // Events and compute are hard barriers, including fences hidden in
    // the original encoder. Never speculatively drain work across them.
    if (reason==1 || reason==3) {
        cb->_s29Blocked=YES;track(OutStat::Fence);
        cb->_s30Cost.lost(reason==1 ? Cost::Compute:Cost::Event);
    }
    drain(cb,false);
    // During a drain the queue is already detached. What it has finished so
    // far goes before the encoder that is about to open.
    settleStores(cb);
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
static bool reportMasks(io_connect_t port) {
    uint64_t words[16]{};
    bool any=false;
    for (unsigned i=0;i<16;i++) {
        words[i]=masks[i].exchange(0);
        any|=words[i]!=0;
    }
    if (any && IOConnectCallScalarMethod(port,26,words,16,nullptr,nullptr)!=KERN_SUCCESS) {
        for (unsigned i=0;i<16;i++) masks[i].fetch_or(unsigned(words[i]));
        ++airCounts[31];
    }
    return any;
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
        auto take=[](const std::atomic<unsigned> &v) -> uint64_t {
            return std::min(65535u,v.load());
        };
        uint64_t counts[]={take(rendering),take(computing),take(compatBlits)};
        bool changed=reportAIR(port);
        changed|=reportPipelines(port);
        changed|=reportAIR(port,24,routeCounts);
        changed|=reportAIR(port,25,diagCounts);
        changed|=reportMasks(port);
        changed|=reportAIR(port,27,pathCounts);
        changed|=reportAIR(port,28,outCounts);
        changed|=reportAIR(port,29,execCounts);
        changed|=reportAIR(port,30,whyCounts);
        changed|=reportAIR(port,31,passCounts);
        bool activity=changed || counts[0] || counts[1] || counts[2];
        if (!strcmp(getprogname(),"WindowServer")) {
            reportAIR(port,32,auditCounts);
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
        if (activity && IOConnectCallScalarMethod(port,6,counts,3,nullptr,nullptr)==KERN_SUCCESS) {
            rendering.fetch_sub(unsigned(counts[0]));
            computing.fetch_sub(unsigned(counts[1]));
            compatBlits.fetch_sub(unsigned(counts[2]));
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
} // namespace surface29
