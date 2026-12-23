// SPDX-License-Identifier: BSD-2-Clause-Patent
// A private IOMapper for the observed, stopped URS0 host. No system mapper.
#include <IOKit/IOMapper.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include "Dma.h"
#include "Stream.h"
static_assert(M5Domain::end <= (1ull << 31), "URS0 requires untagged low IOVAs");

extern "C" {
extern uint64_t gPhysBase;
extern uint64_t gPhysSize;
}
static unsigned maps, rejects;
struct SurfaceMMIO {
    volatile unsigned *p;
    unsigned read(unsigned n) const { return p[n]; }
    void write(unsigned n, unsigned v) const
    {
        p[n]=v;
        __asm__ volatile("dsb oshst" ::: "memory");
    }
    void pause() const { IODelay(1); }
    bool halted() const
    {
        return regs[0x30/4]==0 && (regs[0x34/4]&0x1805)==1;
    }
};
static M5Stream<SurfaceMMIO> stream;

class SurfaceMapper : public IOMapper {
    OSDeclareDefaultStructors(SurfaceMapper)
    IOSimpleLock *guard = nullptr;
    IOBufferMemoryDescriptor *table = nullptr;
    M5Domain *domain = nullptr;
    bool broken = false;

    static void clean(uint64_t *p, uint64_t bytes)
    {
        uintptr_t a = reinterpret_cast<uintptr_t>(p);
        for (uintptr_t k = a & ~63ull; k < a+bytes; k+=64)
            __asm__ volatile("dc cvac, %0" :: "r"(k) : "memory");
        __asm__ volatile("dsb sy" ::: "memory");
    }
    bool update(uint64_t addr, uint64_t len)
    {
        unsigned idx=(addr-M5Domain::start)>>12;
        unsigned n=((addr&4095)+len+4095)>>12;
        clean(&domain->pt[1024+idx],n*8);
        if (!stream.sync() || stream.fault()) broken=true;
        return !broken;
    }
public:
    bool initHardware(IOService *) override
    {
        fIsSystem=false;
        if (!m5_storage_route(state) || gPhysBase!=0x8c0004000ull ||
            gPhysSize!=(12ull<<30)) return false;
        state.stage=6;
        guard=IOSimpleLockAlloc();
        domain=static_cast<M5Domain *>(IOMallocZero(sizeof(M5Domain)));
        const unsigned bytes=M5Domain::tables*4096;
        table=IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
            static_cast<IOOptionBits>(kIODirectionInOut) | kIOMemoryPhysicallyContiguous,
            bytes, 0x0000000ffffff000ull);
        if (!guard || !domain || !table) return false;
        IOByteCount n=0;
        uint64_t pa=table->getPhysicalSegment(0,&n,kIOMemoryMapperNone);
        if (n<bytes || !domain->init(static_cast<uint64_t *>(table->getBytesNoCopy()),pa,
                                     gPhysBase,gPhysSize)) return false;
        clean(domain->pt,bytes);
        state.stage=7;
        bool ok=stream.activate(state,pa);
        state.bank=stream.bank;
        return ok;
    }
    uint64_t getPageSize() const override { return 4096; }
    IOReturn iovmMapMemory(IOMemoryDescriptor *md, uint64_t off, uint64_t len, uint32_t options,
            const IODMAMapSpecification *spec, IODMACommand *, const IODMAMapPageList *,
            uint64_t *address, uint64_t *size) override
    {
        if (!md || !spec || !address || !size || !len || off>md->getLength() ||
            len>md->getLength()-off || !(options & (kIODMAMapReadAccess|kIODMAMapWriteAccess)) ||
            (options & (kIODMAMapIdentityMap|kIODMAMapFixedAddress|kIODMAMapDeviceMemory))) {
            __atomic_add_fetch(&rejects,1u,__ATOMIC_RELAXED);
            return kIOReturnBadArgument;
        }
        IOByteCount available=0;
        auto first=md->getPhysicalSegment(off,&available,kIOMemoryMapperNone);
        unsigned skip=first&4095;
        auto page=[&](unsigned index) -> uint64_t {
            uint64_t pos=index ? 4096ull*index-skip : 0;
            IOByteCount span=0;
            uint64_t pa=md->getPhysicalSegment(off+pos,&span,kIOMemoryMapperNone);
            unsigned expected=index ? 0 : skip;
            if (!pa || (pa&4095)!=expected || (span<len-pos && span<4096-expected)) return 0;
            return pa-expected;
        };
        auto flags=IOSimpleLockLockDisableInterrupt(guard);
        uint64_t a=broken ? 0 : domain->map(skip,len,spec->alignment,spec->numAddressBits,
                                           options&kIODMAMapWriteAccess,page);
        if (a && !update(a,len)) a=0;
        IOSimpleLockUnlockEnableInterrupt(guard,flags);
        if (!a) {
            __atomic_add_fetch(&rejects,1u,__ATOMIC_RELAXED);
            return kIOReturnNoSpace;
        }
        *address=a;
        *size=len;
        __atomic_add_fetch(&maps,1u,__ATOMIC_RELAXED);
        return kIOReturnSuccess;
    }
    IOReturn iovmUnmapMemory(IOMemoryDescriptor *, IODMACommand *,uint64_t a,uint64_t len) override
    {
        auto flags=IOSimpleLockLockDisableInterrupt(guard);
        bool ok=domain->unmap(a,len) && update(a,len);
        IOSimpleLockUnlockEnableInterrupt(guard,flags);
        if (!ok) __atomic_add_fetch(&rejects,1u,__ATOMIC_RELAXED);
        return ok ? kIOReturnSuccess : kIOReturnError;
    }
    IOReturn iovmInsert(uint32_t,uint64_t,uint64_t,uint64_t,uint64_t) override
    {
        __atomic_add_fetch(&rejects,1u,__ATOMIC_RELAXED);
        return kIOReturnUnsupported;
    }
    uint64_t mapToPhysicalAddress(uint64_t a) override
    {
        auto flags=IOSimpleLockLockDisableInterrupt(guard);
        uint64_t pa=domain->translate(a);
        IOSimpleLockUnlockEnableInterrupt(guard,flags);
        return pa;
    }
};
OSDefineMetaClassAndStructors(SurfaceMapper, IOMapper)
