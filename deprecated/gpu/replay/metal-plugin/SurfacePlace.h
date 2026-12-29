// SPDX-License-Identifier: GPL-2.0-or-later
// xnulinux overlay. Full-size images stay where they are while the GPU works
// on them. SnapAdreno a2d43d0 (AdrenoMemoryMap) maps the pages of a client
// buffer, and SnapMetal 8fe64cb renders into the linear pages of an IOSurface.
// This package keeps its private target, so the kernel copies a background in
// and the result out by GPU, and only maps an image that is sampled. Whatever
// it refuses goes through selector 36 and the CPU, as before.
#pragma once
// struct LayerPlan in MetalBridge.h.
struct Placement {
    static constexpr unsigned word=128,maxLoads=4,maxImages=8;
    static constexpr uint32_t imported=0xfffffff0u;
    struct Place {uint64_t address;uint32_t pitch,height;};
    struct Load {Place from;uint32_t x,y,w,h,color,memory;};
    uint32_t loads,images,top,store;
    Load load[maxLoads];
    Place image[maxImages],stage,target;
};
static_assert(sizeof(Placement)==336 && Wire::jobs*16<=Placement::word*4);
// Two more GPU jobs and the mapping of an image cost about as much as the CPU
// needs for this many bytes. Inferred from rc1, to be measured on the device.
constexpr size_t leastPlaced=1u<<20, leastImage=256u<<10;
// Cleared for good once the kernel says that this process or session cannot.
static std::atomic<bool> placing{true};

// Pixels of a surface at their own address, or false.
static bool placeOf(XcmTexture *t,Placement::Place &p) {
    IOSurfaceRef s=t->_iosurface;
    if (!s || !t->_iosurfaceInPlace || t->_iosurfacePlane || t->_iosurfaceIsYCbCrBacking || t->_s29Root ||
        t->_s30Opaque || t->_mipLevels!=1 || t->_arrayLength!=1) return false;
    void *base=nullptr;
    size_t pitch=0;
    const auto root=(uintptr_t)IOSurfaceGetBaseAddress(s);
    if (!root || !xcmIOSurfacePlaneLayout(s,0,t->_width,t->_height,t->_pixelFormat,&base,&pitch)) return false;
    const size_t off=(uintptr_t)base-root,alloc=IOSurfaceGetAllocSize(s),bytes=pitch*t->_height;
    if ((uintptr_t)base<root || ((uintptr_t)base&4095) || pitch>32768 || pitch%4 ||
        pitch<t->_width*texelBytes(t->_pixelFormat) || off>alloc || bytes>alloc-off || bytes>2880*1920*4) return false;
    p={(uintptr_t)base,uint32_t(pitch),uint32_t(t->_height)};
    return true;
}
static bool placeOf(const Canvas &c,Placement::Place &p) {
    if (!c.data || ((uintptr_t)c.data&4095) || c.pitch%64 || c.pitch>11520 || c.height>1920 || c.bytes()!=4) return false;
    p={(uintptr_t)c.data,uint32_t(c.pitch),uint32_t(c.height)};
    return true;
}
// The images of one request. Surfaces stay locked for reading while the kernel
// works, like for a copy by the CPU. SharedReads::valid() finds any change
// before an ordered pass becomes visible.
struct Placed {
    Placement plan{};
    static constexpr unsigned most=Placement::maxLoads+Placement::maxImages+1;
    IOSurfaceRef held[most];
    unsigned count=0;
    const IOSurfaceLockOptions flags; // of readPlane()
    explicit Placed(bool ordered) : flags(kIOSurfaceLockReadOnly|(ordered ? kIOSurfaceLockAvoidSync:0)) {}
    Placed(const Placed &)=delete;
    Placed &operator=(const Placed &)=delete;
    ~Placed() {while (count) IOSurfaceUnlock(held[--count],flags,nullptr);}
    bool lock(XcmTexture *t) {
        for (unsigned i=0;i<count;i++) if (held[i]==t->_iosurface) return true;
        if (count==most) return false;
        if (IOSurfaceLock(t->_iosurface,flags,nullptr)!=kIOReturnSuccess) {note(PathStat::Lock);return false;}
        held[count++]=t->_iosurface;
        return true;
    }
    bool load(const Placement::Place &from,const MTLScissorRect &r,uint32_t color,bool memory) {
        if (plan.loads==Placement::maxLoads) return false;
        plan.load[plan.loads++]={from,uint32_t(r.x),uint32_t(r.y),uint32_t(r.width),uint32_t(r.height),color,memory};
        return true;
    }
    // What Canvas::ensure() would put into PART, from the bottom up. The first
    // load covers all of it. DEPTH counts passes of this command.
    bool under(const Canvas &c,const MTLScissorRect &part) {
        Placement::Place own{};
        if (c.bytes()!=4 || part.x+part.width>c.width || part.y+part.height>c.height) return false;
        const bool some=!emptyRect(c.valid) && !apartRect(part,c.valid);
        if (some && !placeOf(c,own)) return false;
        if (some && insideRect(part,c.valid)) return load(own,part,0,true);
        if (!emptyRect(c.cleared) && !apartRect(part,c.cleared)) {
            if (c.packed || !insideRect(part,c.cleared) || !load({},part,c.color[0],false)) return false;
        } else {
            if (!c.loads || (c.packed && !c.untouched())) return false;
            if (auto *p=c.prior) {
                // The conditions of PendingImage::copy().
                if (p->target!=c.target || !p->canvas || !p->canvas->packed || p->canvas->stored!=4 ||
                    (p->region.width && !insideRect(part,p->region)) || !under(*p->canvas,part)) return false;
            } else {
                Placement::Place from{};
                if (!placeOf(c.target,from) || from.pitch%64 || from.pitch>11520 || from.height>1920 ||
                    !lock(c.target) || !load(from,part,0,true)) return false;
            }
        }
        if (!some) return true;
        const auto x=std::max(part.x,c.valid.x),y=std::max(part.y,c.valid.y);
        return load(own,{x,y,std::min(part.x+part.width,c.valid.x+c.valid.width)-x,
                         std::min(part.y+part.height,c.valid.y+c.valid.height)-y},0,true);
    }
    // The table entry of an image, or zero.
    uint32_t image(const Placement::Place &p) {
        for (unsigned i=0;i<plan.images;i++) if (!memcmp(plan.image+i,&p,sizeof(p))) return Placement::imported+i;
        if (plan.images==Placement::maxImages) return 0;
        plan.image[plan.images]=p;
        return Placement::imported+plan.images++;
    }
};
