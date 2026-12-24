// SPDX-License-Identifier: BSD-2-Clause-Patent
// Surface 2076. Polled interrupt design adapted from X1EUsbXhci (PianoXhciHost
// and PianoUsbHostNub, copyright (c) 2026 Leo Zhang, BSD-2-Clause-Patent).
// URS0 storage is a separate build. The two route builds only read registers.
#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceMemory.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSString.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include <sys/sysctl.h>
#include "SurfaceUSB.h"

extern "C" {
#include <kern/thread.h>
boolean_t ml_set_interrupts_enabled(boolean_t);
}

#if !defined(M5_PORT) || M5_PORT < 0 || M5_PORT > 3
#error "Require one measured Surface port or the isolated virt build"
#endif

static M5Report state;
static unsigned deliveries;
static IOService *active;
static const uint32_t window = M5_PORT == 2 ? 0x4000 : 0x8000;
static volatile uint32_t *regs;
static bool published;

#if M5_PORT >= 2
#include "OriginalUsbXhciABI.h"
#include <IOKit/storage/IOMedia.h>
#include <IOKit/storage/IOStorageProtocolCharacteristics.h>
#include <pexpert/pexpert.h>
#if M5_PORT == 3
#include "StorageMapper.inc"
#include "Resume.h"
static M5Resume wake;
static bool enumerated;
struct StoragePort {
    unsigned read(unsigned offset) const { return regs[offset/4]; }
    void write(unsigned offset, unsigned value) const
    {
        regs[offset/4] = value;
        __asm__ volatile("dsb oshst" ::: "memory");
    }
    bool owned() const
    {
        return state.host==0x0a600000 && state.sid==0x1420 && state.cap==0x01200030 &&
            state.connected==2 && stream.bank && stream.cb && stream.step==0x30 &&
            stream.read(stream.route)==(0x03000000u|stream.bank) &&
            stream.read(stream.cb)==0x27 && !stream.fault() &&
            !__atomic_load_n(&rejects,__ATOMIC_RELAXED) &&
            !__atomic_load_n(&enumerated,__ATOMIC_ACQUIRE);
    }
};
#endif
// AppleUSBXHCI is an abstract IOService. Its subclass adds no storage.
class SurfaceXHCI : public AppleUSBXHCI {
    OSDeclareDefaultStructors(SurfaceXHCI)
public:
    uint32_t XHCI_DESIRED_POWER() override { return 3; }
    uint64_t XHCI_READ64(void *base, uint32_t offset) override
    {
        auto *r = static_cast<volatile uint32_t *>(base) + offset / 4;
        uint32_t lo = r[0];
        return lo | (static_cast<uint64_t>(r[1]) << 32);
    }
    void XHCI_WRITE64(void *base, uint32_t offset, uint64_t value) override
    {
        auto *r = static_cast<volatile uint32_t *>(base) + offset / 4;
#if M5_PORT == 2
        // QEMU latches CRCR and ERSTBA on the upper dword store.
        r[0] = static_cast<uint32_t>(value);
        r[1] = value >> 32;
#else
        // DWC3 latches the lower half last.
        r[1] = value >> 32;
        r[0] = static_cast<uint32_t>(value);
#endif
        __asm__ volatile("dsb oshst" ::: "memory");
    }
};
OSDefineMetaClassAndStructors(SurfaceXHCI, AppleUSBXHCI)
static_assert(sizeof(SurfaceXHCI) == sizeof(AppleUSBXHCI), "unexpected controller size");
#endif

static volatile uint32_t *mapRegisters(uint64_t pa, unsigned n)
{
    auto *m = IOMemoryDescriptor::withPhysicalAddress(pa, n, kIODirectionInOut);
    if (!m) return nullptr;
    // This extension never unloads. Keep the device mapping for this boot.
    auto *map = m->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapInhibitCache);
    m->release();
    return map ? reinterpret_cast<volatile uint32_t *>(map->getVirtualAddress()) : nullptr;
}

static unsigned property(IORegistryEntry *s, const char *key, unsigned fallback)
{
    auto *v = s->copyProperty(key);
    auto *n = OSDynamicCast(OSNumber, v);
    unsigned value = n ? n->unsigned32BitValue() : fallback;
    if (v) v->release();
    return value;
}

#if M5_PORT == 2
#include "VirtInput.inc"
#endif

// Only report whole USB media below this specific host. Ignore all other
// branches including the RAM disk, virtual firmware boot disk and internal SSD.
static int snapshot(__unused struct sysctl_oid *oidp, __unused void *arg1,
                    __unused int arg2, struct sysctl_req *req)
{
    M5Report s = {};
    if (!__atomic_load_n(&published, __ATOMIC_ACQUIRE)) return EAGAIN;
    s = state;
    s.interrupts = __atomic_load_n(&deliveries, __ATOMIC_RELAXED);
    auto *it = active ? IORegistryIterator::iterateOver(active, gIOServicePlane, kIORegistryIterateRecursively) : nullptr;
    if (it) {
        while (auto *item = it->getNextObject()) {
            if (item->metaCast("IOUSBHostDevice")) s.devices++;
#if M5_PORT == 2
            scanInput(item, s);
#endif
#if M5_PORT == 3
            if (item->metaCast("IOUSBHostInterface")) {
                ++s.interfaces;
                if (property(item,"bInterfaceClass",0)==8) ++s.storage;
            }
            if (item->metaCast("IOSCSIPeripheralDeviceNub")) ++s.scsi;
            if (item->metaCast("IOBlockStorageDevice")) ++s.blocks;
#endif
            if (item->metaCast("IOMedia") && item->getProperty("Whole") == kOSBooleanTrue) {
                s.disk = property(item, "BSD Unit", ~0u);
                s.block = property(item, "Preferred Block Size", 0);
                s.disks++;
            }
        }
        bool valid = it->isValid();
        it->release();
        if (!valid) return EAGAIN;
    }
#if M5_PORT == 3
    if (s.disks) __atomic_store_n(&enumerated,true,__ATOMIC_RELEASE);
    s.links = __atomic_load_n(&wake.states,__ATOMIC_RELAXED);
    s.wakes = __atomic_load_n(&wake.attempts,__ATOMIC_RELAXED);
    s.resumed = __atomic_load_n(&wake.resumed,__ATOMIC_RELAXED);
    s.maps = __atomic_load_n(&maps,__ATOMIC_RELAXED);
    s.rejects = __atomic_load_n(&rejects,__ATOMIC_RELAXED);
    s.fault = stream.fault();
    s.step = stream.step;
    s.used = stream.used;
    s.enabled = stream.enabled;
    s.tables = stream.tables;
    s.faults = stream.faults;
    s.ctl = stream.ctl;
    s.expected = stream.expected;
    s.observed = stream.observed;
    s.restored = stream.restored;
    s.tcr2 = stream.tcr2;
    s.vmid = stream.vmid;
    s.asid = stream.asid;
    if (stream.cb) s.liveCtl = stream.read(stream.cb);
    if (stream.cb && s.fault) s.syndrome = stream.read(stream.cb+0x68/4);
    if (stream.bank) s.liveRoute = stream.read(stream.route);
    if (state.stage==5) {
        s.liveCmd = regs[0x30/4];
        s.liveSts = regs[0x34/4];
        s.livePort = regs[0x440/4];
    }
#endif
    return SYSCTL_OUT(req, &s, sizeof(s));
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_m5, CTLTYPE_OPAQUE | CTLFLAG_RD | CTLFLAG_LOCKED,
    nullptr, 0, snapshot, "S,M5Report", "Surface USB read-only observations");

class SurfaceHost : public IOService {
    OSDeclareDefaultStructors(SurfaceHost)
public:
    bool start(IOService *) override;
    IOReturn getInterruptType(int, int *) override;
    IOReturn registerInterrupt(int, OSObject *, IOInterruptAction, void *) override;
    IOReturn unregisterInterrupt(int) override;
    IOReturn enableInterrupt(int) override;
    IOReturn disableInterrupt(int) override;
private:
    struct Slot {
        OSObject *target;
        IOInterruptAction action;
        void *ref;
        bool enabled;
        unsigned inFlight;
    } slots[3] = {};
    IOSimpleLock *lock = nullptr;
    static void service(void *, wait_result_t);
    bool probeHost();
#if M5_PORT >= 2
    char bootStore[37] = {}, bootISC[37] = {};
    IONotifier *bootMediaNotifier = nullptr;
    bool configureBootMedia();
    static bool bootMediaPublished(void *, void *, IOService *, IONotifier *);
#endif
};
OSDefineMetaClassAndStructors(SurfaceHost, IOService)

#if M5_PORT >= 2
// The upstream X1ENVMeBlock presents the macOS disk as a virtual internal
// interface. Apply that same protocol to the two identified APFS stores
// below this controller before their filesystem drivers are probed.
bool SurfaceHost::bootMediaPublished(void *target, void *, IOService *media, IONotifier *)
{
    auto *self = static_cast<SurfaceHost *>(target);
    auto *uuid = OSDynamicCast(OSString, media->getProperty(kIOMediaUUIDKey));
    if (!uuid || (!uuid->isEqualTo(self->bootStore) && !uuid->isEqualTo(self->bootISC))) {
        return true;
    }
    IOService *parent = media->getProvider();
    while (parent && parent != self) {
        parent = parent->getProvider();
    }
    if (parent != self) {
        return true;
    }
    auto *existing = media->copyProperty(kIOPropertyProtocolCharacteristicsKey, gIOServicePlane);
    auto *dictionary = OSDynamicCast(OSDictionary, existing);
    auto *protocol = dictionary ? OSDictionary::withDictionary(dictionary) :
        OSDictionary::withCapacity(2);
    auto *bus = OSString::withCString(kIOPropertyPhysicalInterconnectTypeVirtual);
    auto *location = OSString::withCString(kIOPropertyInternalKey);
    const bool published = protocol && bus && location &&
        protocol->setObject(kIOPropertyPhysicalInterconnectTypeKey, bus) &&
        protocol->setObject(kIOPropertyPhysicalInterconnectLocationKey, location) &&
        media->setProperty(kIOPropertyProtocolCharacteristicsKey, protocol);
    OSSafeReleaseNULL(existing);
    OSSafeReleaseNULL(protocol);
    OSSafeReleaseNULL(bus);
    OSSafeReleaseNULL(location);
    IOLog("Surface M5 desktop boot store virtual interface=%u\n", published);
    return true;
}

bool SurfaceHost::configureBootMedia()
{
    const bool system = PE_parse_boot_arg_str("surface-m5-root-media", bootStore, sizeof(bootStore));
    const bool isc = PE_parse_boot_arg_str("surface-m5-isc-media", bootISC, sizeof(bootISC));
    if (!system && !isc) {
        return true;
    }
    if (!system || !isc || strnlen(bootStore, sizeof(bootStore)) != 36 ||
        strnlen(bootISC, sizeof(bootISC)) != 36 || !strcmp(bootStore, bootISC)) {
        return false;
    }
    auto *match = IOService::serviceMatching(kIOMediaClass);
    if (!match) {
        return false;
    }
    bootMediaNotifier = IOService::addMatchingNotification(gIOFirstPublishNotification,
        match, bootMediaPublished, this, nullptr);
    match->release();
    return bootMediaNotifier != nullptr;
}
#endif

IOReturn SurfaceHost::getInterruptType(int i, int *out)
{
    if (i < 0 || i >= 3 || !out) return kIOReturnNoInterrupt;
    *out = 0x10000; // edge, PCI messaged
    return kIOReturnSuccess;
}
IOReturn SurfaceHost::registerInterrupt(int i, OSObject *target, IOInterruptAction action, void *ref)
{
    if (i < 0 || i >= 3 || !action || !target || !lock) return kIOReturnNoInterrupt;
    auto flags = IOSimpleLockLockDisableInterrupt(lock);
    bool busy = slots[i].action || slots[i].inFlight;
    if (!busy) slots[i] = {target, action, ref, false, 0};
    IOSimpleLockUnlockEnableInterrupt(lock, flags);
    return busy ? kIOReturnNoResources : kIOReturnSuccess;
}
IOReturn SurfaceHost::enableInterrupt(int i)
{
    if (i < 0 || i >= 3 || !lock) return kIOReturnNoInterrupt;
    __atomic_store_n(&slots[i].enabled, true, __ATOMIC_RELEASE);
    return kIOReturnSuccess;
}
IOReturn SurfaceHost::disableInterrupt(int i)
{
    if (i < 0 || i >= 3 || !lock) return kIOReturnNoInterrupt;
    __atomic_store_n(&slots[i].enabled, false, __ATOMIC_RELEASE);
    return kIOReturnSuccess;
}
IOReturn SurfaceHost::unregisterInterrupt(int i)
{
    if (disableInterrupt(i) != kIOReturnSuccess) return kIOReturnNoInterrupt;
    auto flags = IOSimpleLockLockDisableInterrupt(lock);
    slots[i].action = nullptr;
    IOSimpleLockUnlockEnableInterrupt(lock, flags);
    while (__atomic_load_n(&slots[i].inFlight, __ATOMIC_ACQUIRE)) IOSleep(1);
    return kIOReturnSuccess;
}
void SurfaceHost::service(void *object, wait_result_t)
{
    auto *self = static_cast<SurfaceHost *>(object);
    for (;;) {
#if M5_PORT == 3
        if (__atomic_load_n(&published,__ATOMIC_ACQUIRE) && state.stage==5 &&
            !__atomic_load_n(&enumerated,__ATOMIC_ACQUIRE)) {
            StoragePort port;
            wake.poll(port);
        }
#endif
        for (unsigned i = 0; i < 3; i++) {
            Slot &slot = self->slots[i];
            if (!__atomic_load_n(&slot.enabled, __ATOMIC_ACQUIRE)) continue;
            auto *ir = regs + (state.runtime + 0x20 + i * 0x20) / 4;
            unsigned iman = ir[0];
            if (!m5_poll_ready(1, iman, ir[6])) continue;
            auto flags = IOSimpleLockLockDisableInterrupt(self->lock);
            auto action = slot.action;
            if (!action || !__atomic_load_n(&slot.enabled, __ATOMIC_ACQUIRE)) {
                IOSimpleLockUnlockEnableInterrupt(self->lock, flags);
                continue;
            }
            __atomic_store_n(&slot.inFlight, 1u, __ATOMIC_RELEASE);
            IOSimpleLockUnlock(self->lock);
            if (iman & 1) ir[0] = iman; // acknowledge IP before delivery
            action(slot.target, slot.ref, self, i);
            __atomic_add_fetch(&deliveries, 1u, __ATOMIC_RELAXED);
            __atomic_store_n(&slot.inFlight, 0u, __ATOMIC_RELEASE);
            ml_set_interrupts_enabled(flags);
        }
        IOSleep(1);
    }
}
bool SurfaceHost::probeHost()
{
    state.version = M5_REPORT_VERSION;
    state.stage = 1;
#if M5_PORT == 2
    // Built only for the separate QEMU fixture: virt,highmem-ecam=off,
    // qemu-xhci at 00:02.0. No PCI config code is emitted for the tablet.
    auto *pci = mapRegisters(0x3f010000, 4096);
    if (!pci || pci[0] != 0x000d1b36 || (pci[2] >> 8) != 0x0c0330 ||
        (pci[4] & 7) != 4 || pci[5] || (pci[4] & 0x3ff0)) return false;
    state.host = pci[4] & ~15u;
    if (state.host < 0x10000000 || state.host > 0x3effc000) return false;
    reinterpret_cast<volatile uint16_t *>(pci)[2] |= 6;
#else
    state.host = M5_PORT == 1 ? 0xa800000 : 0xa600000;
    state.sid = M5_PORT == 1 ? 0x1460 : 0x1420;
#endif
    state.stage = 2;
    regs = mapRegisters(state.host, window);
    if (!regs) return false;
    state.cap = regs[0];
    state.hcs = regs[1];
    state.hcc = regs[4];
    if (!m5_xhci(&state, state.hcs, state.hcc, regs[5], regs[6], window)) return false;
    state.stage = 3;
    auto *op = regs + (state.cap & 255) / 4;
    state.cmd = op[0];
    state.sts = op[1];
    state.page = op[2];
    for (unsigned i = 0; i < state.ports; ++i) {
        unsigned sc = op[0x400 / 4 + i * 4];
        if (i < 2) state.portsc[i] = sc;
        if (sc & 1) state.connected |= 1u << i;
    }
#if M5_PORT != 2
    auto *s = mapRegisters(0x15000000, M5_PORT == 3 ? 0x100000 : 4096);
    if (!m5_scan(&state, s, 4096)) return false;
    state.stage = 4;
#if M5_PORT < 2
    return m5_found(&state);
#else
    if (!m5_storage_route(state)) return false;
    stream.io.p = s;
#endif
#endif
#if M5_PORT >= 2
    if (((regs[1] >> 8) & 0x7ff) < 3 || !state.connected) return false;
    unsigned bus = 1;
    auto *mem = IODeviceMemory::withRange(state.host, window);
    if (!mem) return false;
    const OSObject *entry = mem;
    auto *array = OSArray::withObjects(&entry, 1);
    mem->release();
    if (!array) return false;
    setDeviceMemory(array);
    array->release();
    setProperty("bus-number", &bus, sizeof(bus));
    lock = IOSimpleLockAlloc();
    if (!lock) return false;
#if M5_PORT == 3
    auto *mapper = new SurfaceMapper;
    if (!mapper || !mapper->init() || !mapper->attach(this) ||
        !setProperty("iommu-parent",mapper) || !mapper->start(this)) return false;
#endif
    thread_t t;
    retain();
    if (kernel_thread_start(service, this, &t) != KERN_SUCCESS) {
        release();
        return false;
    }
    thread_deallocate(t);
    state.stage = 5;
    active = this;
    return true;
#endif
}

bool SurfaceHost::start(IOService *p)
{
    if (!IOService::start(p)) return false;
    bool ok = probeHost();
#if M5_PORT >= 2
    if (ok && active) {
        ok = configureBootMedia();
    }
#endif
    state.errors = !ok;
    IOLog("Surface M5 host=%x sid=%x cap=%x ports=%u active=%x stage=%u error=%u\n",
          state.host, state.sid, state.cap, state.ports, state.connected, state.stage, state.errors);
    __atomic_store_n(&published, true, __ATOMIC_RELEASE);
    if (ok && active) registerService();
    return true;
}

extern "C" kern_return_t surface_host_start(kmod_info_t *, void *)
{
    sysctl_register_oid(&sysctl__debug_surface_m5);
    return KERN_SUCCESS;
}
extern "C" kern_return_t surface_host_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
