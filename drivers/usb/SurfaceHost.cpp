// SPDX-License-Identifier: BSD-2-Clause-Patent
// Surface 2076. Polled interrupt design adapted from X1EUsbXhci (PianoXhciHost
// and PianoUsbHostNub, copyright (c) 2026 Leo Zhang, BSD-2-Clause-Patent).
// The storage build can attach URS1 separately. The two route probes only read registers.
#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceMemory.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSSerialize.h>
#include <libkern/c++/OSString.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include <sys/sysctl.h>
#include "SurfaceUSB.h"
#include "../../platform/Timeline.h"

extern "C" {
#include <kern/clock.h>
#include <kern/thread.h>
boolean_t ml_set_interrupts_enabled(boolean_t);
}

#if !defined(M5_PORT) || M5_PORT < 0 || M5_PORT > 3
#error "Require one measured Surface port or the isolated virt build"
#endif

static const uint32_t window = M5_PORT == 2 ? 0x4000 : 0x8000;

#if M5_PORT == 3
#include "Stream.h"
#include "Resume.h"
#include "UsbPace.h"

struct SurfaceMMIO {
    volatile unsigned *p = nullptr;
    volatile uint32_t *host = nullptr;
    unsigned read(unsigned n) const { return p[n]; }
    void write(unsigned n, unsigned v) const
    {
        p[n]=v;
        __asm__ volatile("dsb oshst" ::: "memory");
    }
    void pause() const { IODelay(1); }
    unsigned command() const { return host[0x30/4]; }
    unsigned status() const { return host[0x34/4]; }
    void resetHost() const
    {
        host[0x30/4] = 1u << 1; // HCRST, with Run/Stop held clear.
        __asm__ volatile("dsb oshst" ::: "memory");
    }
    void waitForReset() const { IOSleep(1); }
    bool halted() const
    {
        return host && !command() && (status() & m5StatusMask) == m5Halted;
    }
};
#endif

struct SurfaceController {
    M5Report state = {};
    unsigned deliveries = 0;
    IOService *active = nullptr;
    volatile uint32_t *regs = nullptr;
    bool published = false;
#if M5_PORT == 3
    M5Stream<SurfaceMMIO> stream;
    M5Resume wake;
    M5USB2Resume wakeInput;
    unsigned inputPorts = 0;
    unsigned maps = 0;
    unsigned rejects = 0;
    bool enumerated = false;
    bool stopPolling = false;
    bool resting = false;           // UsbRestDriver.h
    surface6::UsbPace pace;
    const void *apple = nullptr;    // macOS's driver on it, only to be compared with
#endif
};

static SurfaceController bootController;
#if M5_PORT == 3
static SurfaceController inputController;
static SurfaceController *const controllers[] = {&bootController, &inputController};
#endif

#if M5_PORT >= 2
#ifdef M5_INPUT_HUB
#include <IOKit/usb/IOUSBHostDevice.h>
#endif
#include "OriginalUsbXhciABI.h"
#include <IOKit/storage/IOMedia.h>
#include <IOKit/storage/IOStorageProtocolCharacteristics.h>
#include <pexpert/pexpert.h>
#if M5_PORT == 3
static bool startsFromDisk();
#include "../storage/StorageMapper.inc"
struct ControllerPort {
    SurfaceController &controller;
    unsigned read(unsigned offset) const { return controller.regs[offset/4]; }
    void write(unsigned offset, unsigned value) const
    {
        controller.regs[offset/4] = value;
        __asm__ volatile("dsb oshst" ::: "memory");
    }
    uint64_t now() const
    {
        uint64_t ticks, ns;
        clock_get_uptime(&ticks);
        absolutetime_to_nanoseconds(ticks, &ns);
        return ns;
    }
    bool enumerated() const
    {
        return __atomic_load_n(&controller.enumerated,__ATOMIC_ACQUIRE);
    }
    void clearInputs() const
    {
        __atomic_store_n(&controller.inputPorts, 0u, __ATOMIC_RELEASE);
        __atomic_store_n(&controller.enumerated, false, __ATOMIC_RELEASE);
    }
    bool owned() const
    {
        const auto &state = controller.state;
        const auto &stream = controller.stream;
        const bool expectedHost = &controller == &inputController ? m5_urs1_route(state) :
            startsFromDisk() ? m5_storage_identity(state) :
            state.host==0x0a600000 && state.sid==0x1420 && state.cap==0x01200030 &&
            state.connected==2 && !enumerated();
        return expectedHost && stream.bank && stream.cb && stream.step==0x30 &&
            stream.read(stream.route)==(0x03000000u|stream.bank) &&
            stream.read(stream.cb)==0x27 && !stream.fault() &&
            !__atomic_load_n(&controller.rejects,__ATOMIC_RELAXED);
    }
};
#endif
// AppleUSBXHCI is an abstract IOService. Its subclass adds no storage.
class SurfaceXHCI : public AppleUSBXHCI {
    OSDeclareDefaultStructors(SurfaceXHCI)
public:
#ifdef M5_INPUT_HUB
    IOUSBHostDevice *opaque299_226219(unsigned, unsigned short, unsigned) override;
#endif
    uint32_t XHCI_DESIRED_POWER() override { return 3; }
#if M5_PORT == 3
    IOReturn setPowerState(unsigned long, IOService *) override;        // UsbRestDriver.h
    bool start(IOService *host) override
    {
        for (auto *c : controllers) {
            if (__atomic_load_n(&c->active, __ATOMIC_ACQUIRE) == host) __atomic_store_n(&c->apple, this, __ATOMIC_RELEASE);
            else if (__atomic_load_n(&c->apple, __ATOMIC_ACQUIRE) == this) __atomic_store_n(&c->apple, nullptr, __ATOMIC_RELEASE);      // one that is gone had the same place
        }
        return AppleUSBXHCI::start(host);
    }
    // ringDoorbell(unsigned, unsigned), slot 398: macOS has given the controller something to do (UsbPace.h). It may come from an interrupt, or with a spin lock held. The result is as wide as
    // it can be, so that whatever the original gives back goes on unchanged.
    unsigned long long opaque398_101095(unsigned slot, unsigned target) override
    {
        const auto result = AppleUSBXHCI::opaque398_101095(slot, target);
        for (auto *c : controllers)
            if (__atomic_load_n(&c->apple, __ATOMIC_ACQUIRE) == this && c->pace.bell(slot, target)) thread_wakeup(reinterpret_cast<event_t>(&c->pace));
        return result;
    }
    // Both of the wishes that a driver has for itself (UsbWishes.h), and never setPowerFloor(), which is a lock. The second call is for the driver's own class only.
    void wish(unsigned long to) { (void)changePowerStateTo(to); (void)changePowerStateToPriv(to); }
#endif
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
#if M5_PORT == 3
// Calls through the object's table are signed with a figure made of the method's name. The number in the made-up name is chosen so that it is the one of ringDoorbell.
static_assert(__builtin_ptrauth_string_discriminator("_ZN12AppleUSBXHCI16opaque398_101095Ejj") == 0x0ed5, "the doorbell's name does not sign for its slot");
#endif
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

#if M5_PORT >= 2
// 27.3-0.1.6: the system comes from the internal disk (drivers/storage/SurfaceNVMe.cpp), so neither port has to have anything in it, and a
// port that cannot be used keeps nobody else from starting.
static bool startsFromDisk()
{
    unsigned v = 0;
    return PE_parse_boot_argn("surface-disk-root", &v, sizeof(v)) && v == 1;
}
#endif
#if M5_PORT == 3
// GCC's page of the port, only read. Two words of it; all ones if it cannot be.
static void readGcc(bool second, unsigned one, unsigned two, unsigned &a, unsigned &b)
{
    const uint64_t page = second ? 0x1e2000 : 0x13f000;
    a = b = ~0u;
    auto *m = IOMemoryDescriptor::withPhysicalAddress(page, 4096, kIODirectionIn);
    auto *map = m ? m->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapInhibitCache | kIOMapReadOnly) : nullptr;
    OSSafeReleaseNULL(m);
    if (!map) return;
    auto *gcc = reinterpret_cast<const volatile uint32_t *>(map->getVirtualAddress());
    a = gcc[one / 4];
    b = gcc[two / 4];
    map->release();
}
// Where the controller's main clock comes from and by what it is divided (gcc-glymur.c: gcc_usb30_prim/sec_master_clk_src, the word behind the command): bits 8 to 10, 0 for the
// crystal's 19.2 MHz; bits 0 to 4, twice the divider less one.
static unsigned mainClock(bool second)
{
    unsigned command, source;
    readGcc(second, second ? 0x3c : 0x4c, second ? 0x40 : 0x50, command, source);
    return source;
}
static bool powered(bool second)
{
    unsigned power, main;
    readGcc(second, second ? 0x10 : 0x1c, second ? 0x24 : 0x30, power, main);
    IOLog("Surface M5 URS%u gdsc=%x clock=%x on=%u\n", second, power, main, m5_powered(power, main));
    return m5_powered(power, main);
}
#endif

static unsigned property(IORegistryEntry *s, const char *key, unsigned fallback)
{
    auto *v = s->copyProperty(key);
    auto *n = OSDynamicCast(OSNumber, v);
    unsigned value = n ? n->unsigned32BitValue() : fallback;
    if (v) v->release();
    return value;
}

#if M5_PORT >= 2
#include "VirtInput.inc"
#ifdef M5_INPUT_HUB
#ifdef M5_INPUT_FLOOR
static unsigned plugRootSC(SurfaceController &controller, bool usb3)
{
    return ControllerPort{controller}.read(usb3 ? M5Resume::port : M5USB2Resume::port);
}

// Connected, enabled and powered, of any speed; beside the USB disk of high speed only.
static bool plugRootReady(SurfaceController &controller, bool usb3)
{
    ControllerPort io{controller};
    const unsigned sc = plugRootSC(controller, usb3);
    return io.owned() && M5Resume::running(io.read(M5Resume::command), io.read(M5Resume::status)) &&
           (startsFromDisk() ? (sc & 0x21fu) == 0x203u : (sc & 0x3e1fu) == M5USB2Resume::highSpeed);
}
#endif
#ifdef M5_INPUT_EP0
// Replay the first attempts after logd has started. Only numeric request
// metadata is retained. Never print addresses, descriptor data or HID reports.
struct EP0Record {
    M5EndpointZero::Result result;
    unsigned before, after, usbsts, fault, rejects, elapsedMS, size, held;
    unsigned ready;
    void log(unsigned replay) const
    {
        IOLog("Surface M5 URS1 EP0 n=%u replay=%u irq=%x readable=%x events=%u verified=%u phase=%u status=%x control=%x\n",
              result.number, replay, result.irqMask, result.readable, result.events, result.verified,
              result.phase, result.status, result.control);
        IOLog("Surface M5 URS1 EP0 n=%u replay=%u held=%u sc=%x->%x sts=%x fault=%x rejects=%u ms=%u size=%u\n",
              result.number, replay, held, before, after, usbsts, fault, rejects, elapsedMS, size);
    }
};
static EP0Record ep0History[M5EndpointZero::limit];

static void finishInputEP0(unsigned n, unsigned before, unsigned after, uint64_t started,
                           unsigned size, bool held)
{
    if (!n) return;
    const auto r = inputMapper->endEP0(n);
    if (!r.number) return;
    auto &e = ep0History[n - 1];
    ControllerPort port{inputController};
    e.result = r;
    e.before = before;
    e.after = after;
    e.usbsts = port.read(M5Resume::status);
    e.fault = inputController.stream.fault();
    e.rejects = __atomic_load_n(&inputController.rejects, __ATOMIC_RELAXED);
    e.elapsedMS = unsigned((port.now() - started) / 1000000u);
    e.size = size;
    e.held = held;
    e.log(0);
    __atomic_store_n(&e.ready, 1u, __ATOMIC_RELEASE);
}
#endif
static bool settleRoot(SurfaceController &controller)
{
    ControllerPort io{controller};
    return M5USB2Resume::settle(io, [] { IOSleep(1); });
}
#include "InputHub.inc"
static_assert(sizeof(IOUSBHostDevice) == 336, "unexpected 26C60 host device layout");
#endif
#endif

// Only report whole USB media below this specific host. Ignore all other
// branches including the RAM disk, virtual firmware boot disk and internal SSD.
static int snapshotController(SurfaceController &controller, struct sysctl_req *req)
{
    M5Report s = {};
    if (!__atomic_load_n(&controller.published, __ATOMIC_ACQUIRE)) return EAGAIN;
    s = controller.state;
    s.interrupts = __atomic_load_n(&controller.deliveries, __ATOMIC_RELAXED);
    auto *active = controller.active;
    auto *it = active ? IORegistryIterator::iterateOver(active, gIOServicePlane, kIORegistryIterateRecursively) : nullptr;
    if (it) {
        while (auto *item = it->getNextObject()) {
            if (item->metaCast("IOUSBHostDevice")) {
#if M5_PORT == 3
                if (&controller == &inputController && s.devices < M5_USB_SAMPLES) {
                    s.usb[s.devices] = {property(item,"idVendor",~0u), property(item,"idProduct",~0u),
                        property(item,"bDeviceClass",~0u), property(item,"bDeviceProtocol",~0u),
                        property(item,"USBSpeed",~0u)};
                }
#endif
                ++s.devices;
            }
#if M5_PORT == 2
            scanInput(item, s);
#endif
#if M5_PORT == 3
            if (&controller == &inputController) {
                scanInput(item, s);
                if (item->metaCast("AppleUSB20Hub") || item->metaCast("AppleUSB30Hub")) ++s.hubs;
                if (item->metaCast("AppleUSB20HubPort") || item->metaCast("AppleUSB30HubPort")) ++s.hubPorts;
            }
            if (item->metaCast("IOUSBHostInterface")) {
                ++s.interfaces;
                const unsigned kind = property(item,"bInterfaceClass",0);
                if (kind==8) ++s.storage;
                if (kind==3) ++s.hidInterfaces;
            }
            if (item->metaCast("IOSCSIPeripheralDeviceNub")) ++s.scsi;
            if (item->metaCast("IOBlockStorageDevice")) ++s.blocks;
#endif
            if (item->metaCast("IOMedia") && item->getProperty("Whole") == kOSBooleanTrue) {
                // APFS can publish additional whole media above the USB block disk.
                auto *parent = item->copyParentEntry(gIOServicePlane);
                const bool physical = parent && parent->metaCast("IOBlockStorageDriver");
                if (parent) parent->release();
                if (!physical) continue;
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
    const bool input = &controller == &inputController;
    auto &stream = controller.stream;
    if (!input && s.disks) __atomic_store_n(&controller.enumerated,true,__ATOMIC_RELEASE);
    s.links = __atomic_load_n(input ? &controller.wakeInput.states : &controller.wake.states,__ATOMIC_RELAXED);
    s.wakes = __atomic_load_n(input ? &controller.wakeInput.attempts : &controller.wake.attempts,__ATOMIC_RELAXED);
    s.resumed = __atomic_load_n(input ? &controller.wakeInput.resumed : &controller.wake.resumed,__ATOMIC_RELAXED);
    s.maps = __atomic_load_n(&controller.maps,__ATOMIC_RELAXED);
    s.rejects = __atomic_load_n(&controller.rejects,__ATOMIC_RELAXED);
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
    if (s.stage>=3) {
        auto *regs = controller.regs;
        s.liveCmd = regs[0x30/4];
        s.liveSts = regs[0x34/4];
        s.livePort1 = regs[0x430/4];
        s.livePort = regs[0x440/4];
    }
#endif
    return SYSCTL_OUT(req, &s, sizeof(s));
}

static int snapshot(__unused struct sysctl_oid *oidp, __unused void *arg1,
                    __unused int arg2, struct sysctl_req *req)
{
    return snapshotController(bootController, req);
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_m5, CTLTYPE_OPAQUE | CTLFLAG_RD | CTLFLAG_LOCKED,
    nullptr, 0, snapshot, "S,M5Report", "Surface USB read-only observations");

#if M5_PORT == 3
static int snapshotInput(__unused struct sysctl_oid *oidp, __unused void *arg1,
                         __unused int arg2, struct sysctl_req *req)
{
    return snapshotController(inputController, req);
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_m5_urs1, CTLTYPE_OPAQUE | CTLFLAG_RD | CTLFLAG_LOCKED,
    nullptr, 0, snapshotInput, "S,M5Report", "Surface URS1 read-only observations");
#endif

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
    SurfaceController *controller = &bootController;
    static void service(void *, wait_result_t);
    bool probeHost();
#if M5_PORT == 3
    bool attachMapper();
    IONotifier *inputNotifier = nullptr;
    static bool inputPublished(void *, void *, IOService *, IONotifier *);
#endif
#if M5_PORT >= 2
    bool startPolling();
    char bootStore[37] = {}, bootISC[37] = {};
    IONotifier *bootMediaNotifier = nullptr;
    bool configureBootMedia();
    static bool bootMediaPublished(void *, void *, IOService *, IONotifier *);
#endif
};
OSDefineMetaClassAndStructors(SurfaceHost, IOService)

#if M5_PORT >= 2
static bool belowHost(IOService *service, SurfaceHost *host)
{
    for (auto *parent = service->getProvider(); parent; parent = parent->getProvider())
        if (parent == host) return true;
    return false;
}

#if M5_PORT == 3
// An empty hub and a mouse with additional keyboard interfaces are both
// insufficient. Stop root-port recovery when independent input drivers appear.
// This is only a startup stop condition, never proof of interactive input.
bool SurfaceHost::inputPublished(void *target, void *, IOService *driver, IONotifier *)
{
    auto *self = static_cast<SurfaceHost *>(target);
    if (self->controller != &inputController || !belowHost(driver, self)) return true;
    auto *hid = driver->getProvider();
    auto *usb = hid ? hid->getProvider() : nullptr;
    if (!usb || !hid->metaCast("IOHIDInterface") || !usb->metaCast("IOUSBHostHIDDevice") ||
        property(hid, "PrimaryUsagePage", 0) != kHIDPage_GenericDesktop) return true;
    auto *device = usb->getProvider();
    while (device && !device->metaCast("IOUSBHostDevice")) device = device->getProvider();
    if (!device) return true;
    const unsigned role = m5_input_port(property(device, "locationID", 0),
        property(hid, "PrimaryUsage", 0), property(usb, "bInterfaceProtocol", 0));
    if (!role) return true;
    const unsigned seen = __atomic_or_fetch(&inputController.inputPorts, role, __ATOMIC_ACQ_REL);
    if (m5_input_pair(seen)) __atomic_store_n(&inputController.enumerated, true, __ATOMIC_RELEASE);
    IOLog("Surface M5 URS1 HID keyboardPorts=%x mousePorts=%x\n", seen & 0xffff, seen >> 16);
    return true;
}
#endif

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
    if (!belowHost(media, self)) {
        return true;
    }
#if M5_PORT == 3
    __atomic_store_n(&self->controller->enumerated, true, __ATOMIC_RELEASE);
#endif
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
#if M5_PORT == 3
static uint64_t uptimeNs()
{
    uint64_t ticks, ns;
    clock_get_uptime(&ticks);
    absolutetime_to_nanoseconds(ticks, &ns);
    return ns;
}
#endif
#if M5_PORT == 3
#include "UsbRestDriver.h"
IOReturn SurfaceXHCI::setPowerState(unsigned long to, IOService *device)
{
    UsbRestDriver::goes(this, to);
    if (to > UsbRestPort::Rest::suspended) UsbRestDriver::starts(this);
    return AppleUSBXHCI::setPowerState(to, device);
}
#endif
#if M5_PORT == 3
static unsigned quietLooks = 1;             // debug.surface_usb_pace
// What UsbPace.h needs of the kernel.
struct PaceThread {
    surface6::UsbPace &event;
    void pause() { IOSleep(1); }
    void arm(unsigned ms) { assert_wait_timeout(reinterpret_cast<event_t>(&event), THREAD_UNINT, ms, NSEC_PER_MSEC); }
    void cancel() { clear_wait(current_thread(), THREAD_AWAKENED); }
    bool block() { return thread_block(THREAD_CONTINUE_NULL) == THREAD_TIMED_OUT; }
    uint32_t us() { return uint32_t(uptimeNs() / 1000); }
};
#endif
void SurfaceHost::service(void *object, wait_result_t)
{
    auto *self = static_cast<SurfaceHost *>(object);
    auto &controller = *self->controller;
    const auto &state = controller.state;
    auto *regs = controller.regs;
#ifdef M5_INPUT_EP0
    const uint64_t replayAt = ControllerPort{controller}.now() + 60000000000ull;
    unsigned replayIndex = 0;
#endif
    for (;;) {
#if M5_PORT == 3
        unsigned came = 0;
        bool wakes = false;
        if (__atomic_load_n(&controller.stopPolling, __ATOMIC_ACQUIRE)) {
            self->release();
            thread_terminate(current_thread());
            return;
        }
        if (__atomic_load_n(&controller.resting, __ATOMIC_ACQUIRE)) { UsbRestDriver::wait(controller); continue; }
        if (__atomic_load_n(&controller.published,__ATOMIC_ACQUIRE) && state.stage==5) {
            ControllerPort port{controller};
            if (&controller == &inputController) {
#ifdef M5_INPUT_EP0
                if (replayIndex < M5EndpointZero::limit && port.now() >= replayAt) {
                    auto &record = ep0History[replayIndex++];
                    if (__atomic_load_n(&record.ready, __ATOMIC_ACQUIRE)) record.log(1);
                }
#endif
                auto &wake = controller.wakeInput;
                if (wake.phase == M5USB2Resume::Phase::Done) {
                    wake.watchAttach(port);
                } else {
                    wake.poll(port);
                    if (wake.phase == M5USB2Resume::Phase::Done) {
                        __atomic_store_n(&wake.observeUntil, uint64_t(0), __ATOMIC_RELEASE);
                        IOLog("Surface M5 URS1 PORT1=%x PLSmask=%x wakes=%u U0=%u inputPair=%u\n",
                              port.read(M5USB2Resume::port), wake.states, wake.attempts, wake.resumed,
                              port.enumerated());
                    }
                }
                wakes = wake.phase != M5USB2Resume::Phase::Done;
            } else if (!startsFromDisk() && !port.enumerated()) { controller.wake.poll(port); wakes = true; }
        }
#endif
        for (unsigned i = 0; i < 3; i++) {
            Slot &slot = self->slots[i];
            if (!__atomic_load_n(&slot.enabled, __ATOMIC_ACQUIRE)) continue;
            auto *ir = regs + (state.runtime + 0x20 + i * 0x20) / 4;
            unsigned iman = ir[0];
            if (!m5_poll_ready(1, iman, ir[6])) continue;
#ifdef M5_INPUT_EP0
            if (&controller == &inputController && __atomic_load_n(&watchingEP0, __ATOMIC_ACQUIRE))
                inputMapper->observeEP0(i, ir);
#endif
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
            __atomic_add_fetch(&controller.deliveries, 1u, __ATOMIC_RELAXED);
#if M5_PORT == 3
            came |= 1u << i;
#endif
            __atomic_store_n(&slot.inFlight, 0u, __ATOMIC_RELEASE);
            ml_set_interrupts_enabled(flags);
        }
#if M5_PORT == 3
        const unsigned ms = controller.pace.rest(surface6::usbPorts(regs, state.ports), came, wakes, __atomic_load_n(&quietLooks, __ATOMIC_RELAXED), unsigned(uptimeNs() / 1000000));
        controller.pace.wait(PaceThread{controller.pace}, ms);
#else
        IOSleep(1);
#endif
    }
}

#if M5_PORT == 3
// sysctl debug.surface_usb_pace: what has come of it since the start, for each controller. Root may write 0, each millisecond as before, or 1, which every start begins with.
static int paceSwitch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    if (req->newptr) {
        char word[4]{};
        if (!req->newlen || req->newlen >= sizeof(word)) return EINVAL;
        if (const int err = SYSCTL_IN(req, word, req->newlen)) return err;
        if ((word[0] != '0' && word[0] != '1') || word[1]) return EINVAL;
        __atomic_store_n(&quietLooks, unsigned(word[0] - '0'), __ATOMIC_RELAXED);
    }
    char text[512];
    const auto get = [](const uint32_t &v) { return unsigned(__atomic_load_n(&v, __ATOMIC_RELAXED)); };
    int n = snprintf(text, sizeof(text), "v=1 on=%u at=%u", get(quietLooks), unsigned(uptimeNs() / 1000000));
    for (auto *c : controllers) {
        const auto &p = c->pace;
        n += snprintf(text + n, sizeof(text) - size_t(n), " port%u=looks:%u,deliveries:%u,bells:%u,trusted:%u,slow:%u,woken:%u,late:%u,longest:%u", unsigned(c == &inputController), get(p.looks),
                      get(p.deliveries), get(p.bells), get(p.trusted), get(p.slow), get(p.woken), get(p.late), get(p.longest));
    }
    return SYSCTL_OUT(req, text, size_t(n) + 1);
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_usb_pace, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, paceSwitch, "A", "Surface: quiet USB devices are looked at less often (1, 0)");
#endif
#if M5_PORT >= 2
bool SurfaceHost::startPolling()
{
    thread_t thread;
    retain();
    if (kernel_thread_start(service, this, &thread) != KERN_SUCCESS) {
        release();
        return false;
    }
    thread_deallocate(thread);
    return true;
}
#endif

#if M5_PORT == 3
bool SurfaceHost::attachMapper()
{
    auto *mapper = new SurfaceMapper;
    if (!mapper || !mapper->init()) return false;
    mapper->setController(*controller, controller == &inputController
        ? M5Route::Input : M5Route::Storage);
    if (!mapper->attach(this) || !setProperty("iommu-parent",mapper) || !mapper->start(this)) return false;
#ifdef M5_INPUT_EP0
    if (controller == &inputController) inputMapper = mapper;
#endif
    return true;
}
#endif

bool SurfaceHost::probeHost()
{
    auto &state = controller->state;
    auto *&regs = controller->regs;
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
#if M5_PORT == 3
    const bool input = controller == &inputController;
    state.host = input ? 0xa800000 : 0xa600000;
    state.sid = input ? 0x1460 : 0x1420;
#else
    state.host = M5_PORT == 1 ? 0xa800000 : 0xa600000;
    state.sid = M5_PORT == 1 ? 0x1460 : 0x1420;
#endif
#endif
    state.stage = 2;
#if M5_PORT == 3
    if (!powered(input) && startsFromDisk()) return false;
    // URS1's measured aperture includes the DWC3 global registers. Keep
    // the range visible to AppleUSBXHCI at its original 32 KiB.
    regs = mapRegisters(state.host, input ? 0x10000u : window);
#else
    regs = mapRegisters(state.host, window);
#endif
    if (!regs) return false;
    state.cap = regs[0];
    state.hcs = regs[1];
    state.hcc = regs[4];
    if (!m5_xhci(&state, state.hcs, state.hcc, regs[5], regs[6], window)) return false;
    state.stage = 3;
    auto *op = regs + (state.cap & 255) / 4;
    auto samplePorts = [&] {
        state.cmd = op[0];
        state.sts = op[1];
        state.page = op[2];
        state.connected = 0;
        for (unsigned i = 0; i < state.ports; ++i) {
            unsigned sc = op[0x400 / 4 + i * 4];
            if (i < 2) state.portsc[i] = sc;
            if (sc & 1) state.connected |= 1u << i;
        }
    };
    samplePorts();
#if M5_PORT != 2
    auto *s = mapRegisters(0x15000000, M5_PORT == 3 ? 0x100000 : 4096);
    if (!m5_scan(&state, s, 4096)) return false;
    state.stage = 4;
#if M5_PORT < 2
    return m5_found(&state);
#else
    auto &io = controller->stream.io;
    io.p = s;
    io.host = regs;
    if (input ? !m5_urs1_route(state) : startsFromDisk() && !m5_storage_identity(state)) {
        const unsigned before = state.sts;
        const bool reset = input ? m5_reset_urs1(state, io) : m5_reset_urs0(state, io);
        samplePorts();
        IOLog("Surface M5 URS%u recovery ready=%u USBSTS=%x -> %x\n", input, reset, before, state.sts);
        if (!reset || regs[0] != state.cap || regs[1] != state.hcs || regs[4] != state.hcc ||
            regs[6] != state.runtime || !m5_scan(&state, s, 4096)) return false;
    }
    if (!(input ? m5_urs1_route(state) : startsFromDisk() ? m5_storage_identity(state) : m5_storage_route(state))) return false;
#endif
#endif
#if M5_PORT >= 2
    if (((regs[1] >> 8) & 0x7ff) < 3 || (controller == &bootController && !state.connected && !startsFromDisk())) return false;
    unsigned bus = controller == &bootController ? 1 : 2;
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
    // Reserve the URS1 poll thread before changing its DMA context. No
    // controller clients can register handlers until the host is published.
    if (input && !startPolling()) return false;
    if (!attachMapper()) {
        if (input) __atomic_store_n(&controller->stopPolling, true, __ATOMIC_RELEASE);
        return false;
    }
    if (input) {
        ControllerPort port{*controller};
        M5InputPhy phy;
        const auto outcome = phy.prepare(state, port);
        IOLog("Surface M5 URS1 PHY ip=%x before=%x after=%x result=%u\n",
              phy.ip, phy.before, phy.after, unsigned(outcome));
    }
#endif
    if (controller == &bootController && !startPolling()) return false;
    state.stage = 5;
    __atomic_store_n(&controller->active, this, __ATOMIC_RELEASE);
    return true;
#endif
}

bool SurfaceHost::start(IOService *p)
{
    if (!IOService::start(p)) return false;
#if M5_PORT == 3
    if (property(this, "SurfaceUSBPort", 0) == 1) {
        const bool alone = startsFromDisk();
        if (!__atomic_load_n(&bootController.published, __ATOMIC_ACQUIRE) ||
            (!alone && (!bootController.active || bootController.state.errors))) return false;
        auto *primary = static_cast<SurfaceHost *>(bootController.active);
        unsigned mode = 0, enabled = 0;
        if (!PE_parse_boot_argn("surface-m5", &mode, sizeof(mode))) return false;
        const bool desktop = getProperty("SurfaceDesktopInput") == kOSBooleanTrue;
        if (!desktop && !PE_parse_boot_argn("surface-m5-urs1", &enabled, sizeof(enabled))) return false;
        if (!m5_input_enabled(mode, desktop, alone || primary->bootMediaNotifier != nullptr, enabled)) return false;
        controller = &inputController;
        auto *match = IOService::serviceMatching("IOHIDEventDriver");
        if (!match) return false;
        inputNotifier = IOService::addMatchingNotification(gIOFirstPublishNotification,
            match, inputPublished, this, nullptr);
        match->release();
        if (!inputNotifier) return false;
    }
#endif
    auto &state = controller->state;
    bool ok = probeHost();
#if M5_PORT == 3
    if (!ok && inputNotifier) {
        inputNotifier->remove();
        inputNotifier = nullptr;
    }
#endif
#if M5_PORT >= 2
    if (ok && controller == &bootController && controller->active && !startsFromDisk()) {
        ok = configureBootMedia();
    }
#endif
    state.errors = !ok;
    IOLog("Surface M5 host=%x sid=%x cap=%x ports=%u active=%x stage=%u error=%u\n",
          state.host, state.sid, state.cap, state.ports, state.connected, state.stage, state.errors);
    __atomic_store_n(&controller->published, true, __ATOMIC_RELEASE);
    const bool usable = ok && controller->active;
    if (usable) registerService();
#if M5_PORT == 3
    // The word for the other drivers to start.
    if (controller == &bootController && (usable || startsFromDisk())) {
        surface6::milestone("SurfaceAtUSB");
        publishResource("SurfaceM5URS0");
    }
#endif
    return true;
}

extern "C" kern_return_t surface_host_start(kmod_info_t *, void *)
{
    sysctl_register_oid(&sysctl__debug_surface_m5);
#if M5_PORT == 3
    sysctl_register_oid(&sysctl__debug_surface_m5_urs1);
    sysctl_register_oid(&sysctl__debug_surface_usb_pace);
    UsbRestDriver::guard = IOLockAlloc();
    UsbRestDriver::rail = IOLockAlloc();
    UsbRestDriver::turns = IOLockAlloc();
    if (UsbRestDriver::guard && UsbRestDriver::rail && UsbRestDriver::turns) { sysctl_register_oid(&sysctl__debug_surface_usb_rest); UsbRestDriver::start(); }
#endif
    return KERN_SUCCESS;
}
extern "C" kern_return_t surface_host_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
