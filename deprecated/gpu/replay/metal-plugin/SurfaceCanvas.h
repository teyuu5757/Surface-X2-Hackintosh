// SPDX-License-Identifier: GPL-2.0-or-later
// xnulinux overlay. The pixels of a pass while its draws run, and the bytes
// sent with them. Both used to be copied once more on their way to the kernel
// and back into Metal. SnapMetal 8fe64cb renders into the attachment itself.
// This package cannot, so it keeps one copy: the image is the shared buffer
// that the final blit reads, and only rows a draw reaches are ever filled.
#pragma once
#include <sys/mman.h>
namespace surface29 {
static bool emptyRect(const MTLScissorRect &r) {return !r.width || !r.height;}
static bool insideRect(const MTLScissorRect &a,const MTLScissorRect &b) {
    return a.x>=b.x && a.y>=b.y && a.x+a.width<=b.x+b.width && a.y+a.height<=b.y+b.height;
}
static bool apartRect(const MTLScissorRect &a,const MTLScissorRect &b) {
    return a.x>=b.x+b.width || b.x>=a.x+a.width || a.y>=b.y+b.height || b.y>=a.y+a.height;
}
static MTLScissorRect uniteRect(const MTLScissorRect &a,const MTLScissorRect &b) {
    if (emptyRect(a)) return b;
    if (emptyRect(b)) return a;
    const auto x=std::min(a.x,b.x),y=std::min(a.y,b.y);
    return {x,y,std::max(a.x+a.width,b.x+b.width)-x,std::max(a.y+a.height,b.y+b.height)-y};
}
// The request of selector 36, struct LayerBatch in MetalBridge.h.
struct Wire {
    static constexpr unsigned jobs=32,head=4096*(1+jobs),least=8192;
};
// Bytes really filled, for one command and for all commands of the process
// that have not completed. Neither is a hardware limit. They bound the memory
// that waits for XCM, where 48 MiB used to be counted in whole frames.
constexpr size_t commandImages=128u<<20, processImages=256u<<20, idleImages=64u<<20;
static std::atomic<size_t> imageBytes{0};
struct ImagePool {
    std::mutex lock;
    std::vector<Xm2vBuffer *> idle;
    size_t bytes=0;
};
static ImagePool &imagePool() {static auto *pool=new ImagePool;return *pool;}
} // namespace surface29

// The command buffer retains it until completion, like any staging buffer.
// Only then does the storage return for the next frame.
@interface S32Image : XcmBuffer {
@public
    size_t _s32Charged;
}
@end
@implementation S32Image
- (void)dealloc {
    surface29::imageBytes-=_s32Charged;
    if (!_handle) return;
    auto &pool=surface29::imagePool();
    std::lock_guard guard(pool.lock);
    if (pool.idle.size()<8 && _length<=surface29::idleImages-pool.bytes) {
        pool.idle.push_back(_handle);pool.bytes+=_length;
        _handle=nullptr;
    }
}
@end

namespace surface29 {
struct PendingImage;
// One subresource, filled on demand. Pixels start in the format the GPU
// renders, and are packed in place once the pass has finished.
struct Canvas {
    XcmTexture *target=nil;
    NSUInteger level=0,slice=0,width=0,height=0;
    size_t pitch=0;
    unsigned pixel=4,stored=4;          // bytes, while drawing and in the texture
    bool packed=false;
    S32Image *buffer=nil;
    uint8_t *data=nullptr;
    size_t origin=0;                    // of DATA in the buffer
    MTLScissorRect valid{};
    // Where the rest comes from: a color inside the render area of a cleared
    // pass, and the attachment as this pass found it.
    MTLScissorRect cleared{};
    uint32_t color[2]{};
    bool loads=false,ordered=false;
    const PendingImage *prior=nullptr;
    XcmCommandBuffer *owner=nil;
    uint32_t seed=0;

    unsigned bytes() const {return packed ? stored:pixel;}
    uint8_t *at(size_t x,size_t y) const {return data+y*pitch+x*bytes();}
    bool charge(const MTLScissorRect &r);
    bool open(XcmCommandBuffer *cb);
    bool fill(const MTLScissorRect &r);
    bool untouched() const;
    // Everything already valid stays as it is. Only the rows and columns
    // around it are filled, so finished pixels are never read again.
    bool ensure(const MTLScissorRect &r) {
        if (emptyRect(r) || insideRect(r,valid)) return true;
        if (r.x+r.width>width || r.y+r.height>height) return false;
        const auto u=uniteRect(valid,r),v=valid;
        if (emptyRect(v)) {
            if (!fill(u)) return false;
        } else {
            const MTLScissorRect around[]={
                {u.x,u.y,u.width,v.y-u.y},
                {u.x,v.y+v.height,u.width,u.y+u.height-v.y-v.height},
                {u.x,v.y,v.x-u.x,v.height},
                {v.x+v.width,v.y,u.x+u.width-v.x-v.width,v.height}};
            for (auto &part:around) if (!emptyRect(part) && !fill(part)) return false;
        }
        valid=u;
        return true;
    }
};

// Source images and layer data of one encoder. Every image keeps room for the
// table and pages in front of it, so a request starts at the first image it
// needs and is sent from here without another copy.
struct Arena {
    static constexpr size_t capacity=96u<<20;
    uint8_t *data=nullptr;
    size_t used=0,peak=0;
    struct Pool {std::mutex lock;std::vector<uint8_t *> idle;};
    static Pool &pool() {static auto *p=new Pool;return *p;}
    bool open() {
        if (data) return true;
        {
            auto &p=pool();
            std::lock_guard guard(p.lock);
            if (!p.idle.empty()) {data=p.idle.back();p.idle.pop_back();}
        }
        if (data) return true;
        void *m=mmap(nullptr,capacity,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
        if (m==MAP_FAILED) return false;
        data=(uint8_t *)m;
        return true;
    }
    // Offset of N bytes behind HEAD free ones, SIZE_MAX if they do not fit.
    size_t take(size_t head,size_t n) {
        n=(n+4095)&~size_t(4095);
        if (n>capacity || head>capacity-n || used>capacity-n-head) return SIZE_MAX;
        const size_t at=used+head;
        used=at+n;peak=std::max(peak,used);
        return at;
    }
    Arena()=default;
    Arena(const Arena &)=delete;
    Arena &operator=(const Arena &)=delete;
    ~Arena() {
        if (!data) return;
        constexpr size_t keep=32u<<20;
        if (peak>keep) madvise(data+keep,peak-keep,MADV_FREE);
        auto &p=pool();
        std::lock_guard guard(p.lock);
        if (p.idle.size()<2) p.idle.push_back(data);
        else munmap(data,capacity);
    }
};
} // namespace surface29
