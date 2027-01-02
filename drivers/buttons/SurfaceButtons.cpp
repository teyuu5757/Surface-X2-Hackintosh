// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Surface 2076 only. The buttons on the edge, a driver of its own: it asks the power management chips (platform/PmicRead.h) and gives the
// buttons to the system as a small HID device. What they mean is in Buttons.h. While the system sleeps the power button wakes it (WakeKey.h).
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/hid/IOHIDDevice.h>
#include <IOKit/hid/IOHIDDeviceKeys.h>
#include <IOKit/pwr_mgt/IOPM.h>
#include <IOKit/pwr_mgt/RootDomain.h>
#include <kern/clock.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include "../../platform/Evidence.h"
#include "../../platform/PaceSwitch.h"
#include "../../platform/PmicBus.h"
#include "../../platform/SleepHold.h"
#include "../../platform/Timeline.h"
#include "Buttons.h"
#include "WakeKey.h"

#if M5_PORT != 3
#error "The tablet's drivers require the physical URS0 desktop"
#endif

// Of the kernel's sleep (osfmk/arm64/x1e_s2idle.c).
extern "C" {
extern int (*volatile x1e_sleep_woken_fn)(void);
bool x1e_sleep_enabled(void);
}

class SurfaceButtonsDevice : public IOHIDDevice {
    OSDeclareDefaultStructors(SurfaceButtonsDevice)
public:
    bool init(OSDictionary *) override { return IOHIDDevice::init(nullptr) && setProperty(kIOHIDBuiltInKey, kOSBooleanTrue); }
    OSString *newProductString() const override { return OSString::withCString("Surface Buttons"); }
    OSString *newManufacturerString() const override { return OSString::withCString("Surface"); }
    OSString *newTransportString() const override { return OSString::withCString("SPMI"); }
    IOReturn newReportDescriptor(IOMemoryDescriptor **out) const override
    {
        *out = IOBufferMemoryDescriptor::withBytes(surface6::buttonsDescriptor, sizeof(surface6::buttonsDescriptor), kIODirectionOutIn);
        return *out ? kIOReturnSuccess : kIOReturnNoMemory;
    }
    IOReturn show(uint8_t report)
    {
        auto *md = IOBufferMemoryDescriptor::withBytes(&report, 1, kIODirectionOutIn);
        if (!md) return kIOReturnNoMemory;
        uint64_t ticks;
        clock_get_uptime(&ticks);
        const IOReturn r = handleReportWithTime(ticks, md, kIOHIDReportTypeInput, 0);
        md->release();
        return r;
    }
};
OSDefineMetaClassAndStructors(SurfaceButtonsDevice, IOHIDDevice)

namespace {
uint64_t counter() { uint64_t v; __asm__ volatile("isb\n mrs %0, cntpct_el0" : "=r"(v)); return v; }
uint64_t frequency() { uint64_t v; __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(v)); return v; }

// The registers of the power management chips, waited for on the clock: IODelay would put the thread to sleep, and a processor whose interrupts are off must not wait like that at all.
struct StillBus {
    surface6::PmicBus &bus;
    unsigned core(unsigned at) const { return bus.core(at); }
    unsigned map(unsigned at) const { return bus.map(at); }
    unsigned channel(unsigned at) const { return bus.channel(at); }
    void channel(unsigned at, unsigned v) { bus.channel(at, v); }
    static void pause(unsigned us) { const uint64_t from = counter(), ticks = frequency() / 1000000 * us; while (counter() - from < ticks) {} }
};
// The same for the driver's thread. A read takes the chips some microseconds; until 27.3-1.1.17 each of them was waited out with IODelay, several sleeps for each of three reads, 25 times a second.
struct LookPace { uint32_t level = 1, line = 0, looks = 0, naps = 0, spun = 0, pins[3][2] = {}; };
LookPace pace;
struct LookBus : StillBus {
    static void pause(unsigned us)
    {
        const bool naps = !__atomic_load_n(&pace.level, __ATOMIC_RELAXED);
        __atomic_fetch_add(naps ? &pace.naps : &pace.spun, naps ? 1 : us, __ATOMIC_RELAXED);
        if (naps) IODelay(us); else StillBus::pause(us);
    }
};
// sysctl debug.surface_buttons_pace (PaceSwitch.h), 0 or 1. And what the chips have set for an interrupt of the three buttons, from the same reads: eight registers each from 0x10 on,
// the state, the kind, high, low | cleared, switched on, switched off, latched (Linux's spmi-pmic-arb.c, QPNPINT_REG). The chips' lines would be 778 and 780 (the DSDT of a sister machine, a published sample, device PM01;
// pdc 1 and 3 in glymur.dtsi), but to have one a chip has to be written to, which nobody here does.
int buttonsPace(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    static surface6::PaceSwitch<surface6::PaceOs> keeper;
    return surface6::servePace(req, keeper, pace.level, pace.line, 1, [](char *to, size_t room) {
        const auto get = [](const uint32_t &v) { return unsigned(__atomic_load_n(&v, __ATOMIC_RELAXED)); };
        const auto &p = pace.pins;
        return snprintf(to, room, "looks=%u naps=%u spun=%u power=%08x,%08x left=%08x,%08x right=%08x,%08x", get(pace.looks), get(pace.naps), get(pace.spun), get(p[0][0]), get(p[0][1]),
                        get(p[1][0]), get(p[1][1]), get(p[2][0]), get(p[2][1]));
    });
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_buttons_pace, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, buttonsPace, "A", "Surface: how the buttons' chips are waited for (0, 1)");
}

class SurfaceButtons : public IOService {
    OSDeclareDefaultStructors(SurfaceButtons)
public:
    bool start(IOService *provider) override;
    void run();
private:
    using Chips = surface6::PmicRead<LookBus, 3>;
    bool publish();
    unsigned sample(Chips &chips, unsigned (&state)[3]);
    surface6::PlatformClient platform{};
    surface6::PmicBus bus{};
    surface6::ButtonPages pages{};
    surface6::Buttons buttons{};
    surface6::VolumeSides sides{};
    surface6::PowerPress power{};
    SurfaceButtonsDevice *device;
};
OSDefineMetaClassAndStructors(SurfaceButtons, IOService)

inline void *operator new(size_t, void *p) noexcept { return p; }
namespace {
struct Waker {
    StillBus bus;
    surface6::PmicRead<StillBus, 1> chip{bus};
    surface6::WakeKey key;
    surface6::Shared *shared = nullptr;
};
Waker *waker;

int wokenByKey()
{
    using P = surface6::ButtonPages;
    uint32_t w[2] = {};
    const bool answered = !waker->chip.read(P::power, P::state, w);
    switch (waker->key.look(answered, w[0] & 0x80, counter(), frequency())) {
    case surface6::WakeKey::Wake: return 2;             // X1E_WAKE_POWER_KEY
    case surface6::WakeKey::Deaf: return 5;             // X1E_WAKE_TIMER
    default: break;
    }
    // And whoever looks after the battery meanwhile (SurfaceSAM.cpp).
    auto *const nap = waker->shared ? __atomic_load_n(&waker->shared->nap, __ATOMIC_ACQUIRE) : nullptr;
    return nap ? nap() : 0;
}
}

bool SurfaceButtons::start(IOService *provider)
{
    if (!surface6::Evidence::wanted() || !IOService::start(provider)) return false;
    if (!surface6::launch<SurfaceButtons, &SurfaceButtons::run>(this)) return false;
    sysctl_register_oid(&sysctl__debug_surface_buttons_pace);
    registerService();
    return true;
}

bool SurfaceButtons::publish()
{
    device = OSTypeAlloc(SurfaceButtonsDevice);
    if (!device || !device->init(nullptr) || !device->attach(this)) {
        OSSafeReleaseNULL(device);
        return false;
    }
    if (!device->start(this)) {
        device->detach(this);
        OSSafeReleaseNULL(device);
        return false;
    }
    device->registerService();
    return true;
}

// The state of the power button's block, and of the left and the right pin.
unsigned SurfaceButtons::sample(Chips &chips, unsigned (&state)[3])
{
    using P = surface6::ButtonPages;
    const bool wanted[3] = {pages.usable, pages.pins[0].usable, pages.pins[1].usable};
    for (unsigned i = 0; i < 3; ++i) {
        uint32_t w[2] = {};
        if (const unsigned why = wanted[i] ? chips.read(chips.pages[i], P::state, w) : 0) return why;
        state[i] = w[0] & 0xff;
        for (unsigned k = 0; k < 2; ++k) __atomic_store_n(&pace.pins[i][k], w[k], __ATOMIC_RELAXED);
    }
    return 0;
}

void SurfaceButtons::run()
{
    using P = surface6::ButtonPages;
    platform.find(5);
    LookBus awake{{bus}};
    Chips chips(awake);
    chips.pages[0] = P::power;
    chips.pages[1] = P::left;
    chips.pages[2] = P::right;
    // Behind the reasons of PmicRead::Why: no mapping, no block as expected, no device for the system.
    unsigned why = bus.open() ? chips.survey() : 16u;
    if (!why) {
        uint32_t block[2] = {}, how[2] = {};
        unsigned one = chips.read(P::power, P::kind, block);
        pages.examine(block);
        for (unsigned side = 0; side < 2; ++side) {
            unsigned two = chips.read(chips.pages[1 + side], P::kind, block);
            if (!two) two = chips.read(chips.pages[1 + side], P::mode, how);
            if (two) block[0] = block[1] = how[0] = how[1] = 0;
            pages.examine(side, block, how);
            if (!one) one = two;
        }
        if (!pages.usable && !pages.pins[0].usable && !pages.pins[1].usable) why = one ? one : 17u;
    }
    if (!why && !publish()) why = 18;
    if (!why && pages.usable) {
        alignas(Waker) static uint8_t room[sizeof(Waker)];
        waker = new (room) Waker{{bus}};
        waker->chip.pages[0] = P::power;
        waker->chip.channel[0] = chips.channel[0];
        waker->shared = platform.shared();
        __atomic_store_n(&x1e_sleep_woken_fn, wokenByKey, __ATOMIC_RELEASE);
    }
    unsigned slept = 0;
    unsigned state[3] = {}, sent = 0, refused = 0, missed = 0, inRow = 0, told = 0, toldAt = 0;
    uint8_t shown = 0;
    bool first = true;
    auto tell = [&] {
        platform.line("Surface M61 buttons why=%u powerkind=%x leftkind=%x leftmode=%x rightkind=%x rightmode=%x powerbits=%x leftbits=%x rightbits=%x left=%u right=%u power=%u "
                      "given=%u sleeps=%u lights=%u sent=%u refused=%u missed=%u\n",
                      why, pages.powerKind, pages.pins[0].kind, pages.pins[0].mode, pages.pins[1].kind, pages.pins[1].mode, state[0], state[1], state[2],
                      buttons.presses[0], buttons.presses[1], buttons.presses[2], unsigned(x1e_sleep_enabled()), slept, power.lights, sent, refused, missed);
    };
    while (!why) {
        __atomic_fetch_add(&pace.looks, 1u, __ATOMIC_RELAXED);
        const unsigned bad = sample(chips, state);
        if (const unsigned n = waker ? __atomic_load_n(&waker->key.sleeps, __ATOMIC_ACQUIRE) : 0; n != slept) {
            slept = n;                      // the system has slept meanwhile, perhaps in the middle of this look
            buttons.afterSleep();
            power.afterSleep();
            IOSleep(surface6::Buttons::quickMs);
            continue;
        }
        const unsigned now = surface6::uptimeMs();
        inRow = bad ? inRow + 1 : 0;
        missed += bad != 0;
        const uint8_t held = buttons.look(pages.pressed(state[0], state[1], state[2]), !bad, now);
        const uint8_t report = surface6::buttonsReport(sides.look(held, [] { return unsigned(surface6::numberResource("SurfaceRotation")); }));
        if (report != shown) {
            ++sent;
            if (device->show(report) != kIOReturnSuccess) ++refused;
            shown = report;
        }
        const auto *all = platform.shared();
        const auto read = [](const unsigned &v) { return surface6::Shared::read(v); };
        switch (power.look(held & surface6::PowerButton, all && read(all->dark), all ? read(all->taps) : 0, x1e_sleep_enabled(), now)) {
        case surface6::PowerPress::Light:
            // A key's press and its end, which macOS takes for somebody who is there.
            (void)device->show(shown | surface6::PowerButton);
            IOSleep(30);
            (void)device->show(shown);
            break;
        case surface6::PowerPress::Sleep:
            // Not while something keeps the machine awake: the system would only go half the way.
            if (auto *root = getPMRootDomain(); root && !surface6::SleepHold::held()) (void)root->receivePowerNotification(kIOPMSleepNow);
            break;
        default: break;
        }
        if (first) {
            IOLog("Surface buttons ready at %u ms, left %u, right %u, power %u\n", now, unsigned(pages.pins[0].usable), unsigned(pages.pins[1].usable), unsigned(pages.usable));
            tell();
            toldAt = now;
        }
        first = false;
        const unsigned total = buttons.presses[0] + buttons.presses[1] + buttons.presses[2];
        // At most every five seconds, and only after a press.
        if (total != told && !buttons.held && now - toldAt >= 5000) {
            tell();
            told = total;
            toldAt = now;
        }
        // A bus that has not answered for ten seconds is left alone.
        if (inRow >= 250) { why = bad; break; }
        IOSleep(bad ? unsigned(surface6::Buttons::idleMs) : buttons.rest(now));
    }
    tell();
    if (waker) { __atomic_store_n(&x1e_sleep_woken_fn, nullptr, __ATOMIC_RELEASE); IOSleep(100); }
    bus.close();
}

extern "C" kern_return_t surface_buttons_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
extern "C" kern_return_t surface_buttons_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
