// SPDX-License-Identifier: BSD-2-Clause-Patent
// Private IOMapper for an admitted, stopped Surface controller.
#include <IOKit/IOMapper.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include "../usb/Dma.h"
#ifdef M5_INPUT_EP0
#include "../usb/EndpointZero.h"
class SurfaceMapper;
static SurfaceMapper *inputMapper;
static M5EndpointZero ep0;
static unsigned watchingEP0;
#endif
static_assert(M5Domain::end <= (1ull << 31), "Surface USB requires untagged low IOVAs");

extern "C" {
extern uint64_t gPhysBase;
extern uint64_t gPhysSize;
bool ml_outside_page_adopted(uint32_t page);     // kernel/patches/surface-desktop/0036
}
class SurfaceMapper : public IOMapper {
    OSDeclareDefaultStructors(SurfaceMapper)
    SurfaceController *controller = nullptr;
    M5Route role = M5Route::Storage;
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
        auto &stream = controller->stream;
        unsigned idx=(addr-M5Domain::start)>>12;
        unsigned n=((addr&4095)+len+4095)>>12;
        clean(&domain->pt[1024+idx],n*8);
        if (!stream.sync() || stream.fault()) broken=true;
        return !broken;
    }
public:
#ifdef M5_INPUT_EP0
    unsigned beginEP0()
    {
        auto flags = IOSimpleLockLockDisableInterrupt(guard);
        auto *ir = controller->regs + (controller->state.runtime + 0x20) / 4;
        const unsigned n = broken ? 0 : ep0.begin(ir);
        if (n) __atomic_store_n(&watchingEP0, n, __ATOMIC_RELEASE);
        IOSimpleLockUnlockEnableInterrupt(guard, flags);
        return n;
    }
    void observeEP0(unsigned i, const volatile uint32_t *ir)
    {
        auto flags = IOSimpleLockLockDisableInterrupt(guard);
        if (!broken) ep0.observe(i, ir);
        IOSimpleLockUnlockEnableInterrupt(guard, flags);
    }
    M5EndpointZero::Result endEP0(unsigned n)
    {
        auto flags = IOSimpleLockLockDisableInterrupt(guard);
        auto result = ep0.finish(n);
        if (result.number) __atomic_store_n(&watchingEP0, 0u, __ATOMIC_RELEASE);
        IOSimpleLockUnlockEnableInterrupt(guard, flags);
        return result;
    }
#endif
    void setController(SurfaceController &value, M5Route route)
    {
        controller = &value;
        role = route;
    }
    bool initHardware(IOService *) override
    {
        fIsSystem=false;
        if (!controller) return false;
        auto &state = controller->state;
        auto &stream = controller->stream;
        // 27.3-0.9.26: with the system on the internal disk this port may be empty, or have anything in it. SurfaceHost::probeHost and M5Stream::activate
        // have allowed that since 27.3-0.1.6, and this did not: a port that was empty at the start stayed dead.
        const bool allowed = role == M5Route::Storage ? (startsFromDisk() ? m5_storage_identity(state) : m5_storage_route(state)) : m5_urs1_route(state);
        if (!allowed || gPhysBase!=0x8c0004000ull || !M5Domain::window(gPhysBase,gPhysSize)) {
            IOLog("Surface USB: %s, memory %llx + %llx: this controller stays off\n",allowed ? "the memory is not as expected" : "another route",
                  static_cast<unsigned long long>(gPhysBase),static_cast<unsigned long long>(gPhysSize));
            return false;
        }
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
        domain->beside=[](uint64_t pa) { return ml_outside_page_adopted(uint32_t(pa >> PAGE_SHIFT)); };       // the kernel's page, which may be larger than 4 KB
        clean(domain->pt,bytes);
        state.stage=7;
        bool ok=stream.activate(state,pa,role);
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
            __atomic_add_fetch(&controller->rejects,1u,__ATOMIC_RELAXED);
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
#ifdef M5_INPUT_EP0
        // Only wired kernel buffers belonging to the secondary controller.
        // Do not create mappings, retain descriptors or change DMA permissions.
        const void *view = nullptr;
        if (role == M5Route::Input && len >= 16 && !(skip & 15)) {
            auto *buf = OSDynamicCast(IOBufferMemoryDescriptor, md);
            if (buf) view = buf->getBytesNoCopy(off, len);
        }
#endif
        auto flags=IOSimpleLockLockDisableInterrupt(guard);
        uint64_t a=broken ? 0 : domain->map(skip,len,spec->alignment,spec->numAddressBits,
                                           options&kIODMAMapWriteAccess,page);
        if (a && !update(a,len)) a=0;
#ifdef M5_INPUT_EP0
        if (a && (uintptr_t(view) >> 63)) ep0.add(a, len, view);
#endif
        IOSimpleLockUnlockEnableInterrupt(guard,flags);
        if (!a) {
            __atomic_add_fetch(&controller->rejects,1u,__ATOMIC_RELAXED);
            return kIOReturnNoSpace;
        }
        *address=a;
        *size=len;
        __atomic_add_fetch(&controller->maps,1u,__ATOMIC_RELAXED);
        return kIOReturnSuccess;
    }
    IOReturn iovmUnmapMemory(IOMemoryDescriptor *, IODMACommand *,uint64_t a,uint64_t len) override
    {
        auto flags=IOSimpleLockLockDisableInterrupt(guard);
#ifdef M5_INPUT_EP0
        if (role == M5Route::Input) ep0.remove(a);
#endif
        bool ok=domain->unmap(a,len) && update(a,len);
        IOSimpleLockUnlockEnableInterrupt(guard,flags);
        if (!ok) __atomic_add_fetch(&controller->rejects,1u,__ATOMIC_RELAXED);
        return ok ? kIOReturnSuccess : kIOReturnError;
    }
    IOReturn iovmInsert(uint32_t,uint64_t,uint64_t,uint64_t,uint64_t) override
    {
        __atomic_add_fetch(&controller->rejects,1u,__ATOMIC_RELAXED);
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
