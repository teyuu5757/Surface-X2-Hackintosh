// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.8. UsbRest.h on the Surface: both controllers, a thread for each, for one that takes its time must not keep the other from a device, and the switch for root.
// Included by SurfaceHost.cpp.
//
//   sudo sysctl debug.surface_usb_rest=1     an empty USB-C socket's controller rests; 0: as after every start
//   sysctl debug.surface_usb_rest            what became of it. That reads no register
//
// Only with the system on the internal disk, for otherwise one of the two is the controller of the disk that the machine runs from.
//
// Until a controller has rested and come back once in this start, each step has its word on the disk before a register is written: /private/var/log/
// surface-usbrest0-VERSION.txt and 1, "0 lower", "0 phys", "0 wake", and "0 fine" whenever it is back. Anything but "fine" there at the switch: a start has ended or stuck on it, and it is
// refused until root has removed the file.
#pragma once
#include <IOKit/IOLocks.h>
#include "UsbRest.h"
#include "../../platform/DataNote.h"
#include "../../platform/Platform.h"
#include "../../platform/Shared.h"
#include "../../platform/Version.h"

SYSCTL_DECL(_debug);
// Not through the object's table, whose names here are made up (OriginalUsbXhciABI.h): the function itself, by its name in macOS's driver. It takes its own gate, and when it
// raises the state it comes back with the controller started, or after half a second.
extern "C" int surfaceUsbFloor(void *controller, unsigned long state) __asm("__ZN22AppleUSBHostController13setPowerFloorEm");

struct UsbRestPort {
    using Rest = surface6::UsbRest<UsbRestPort>;
    using Rule = surface6::UsbRule;
    SurfaceController &controller;
    const unsigned which;
    volatile uint32_t *globals = nullptr;
    AppleUSBXHCI *driver = nullptr;             // held while it is used
    Rest rest{*this};
    Rule rule{};
    unsigned step = 0, why = 0, times = 0, seconds = 0, fell = 0, slowest = 0;
    unsigned seen = 0;                          // the last state(), for who has no right to DRIVER
    bool running = false;                       // its thread
    UsbRestPort(SurfaceController &c, unsigned w) : controller(c), which(w) {}

    // For UsbRest.h. The controller's mapping ends before its own settings.
    unsigned get(unsigned at) const { return at < 0x8000 ? controller.regs[at / 4] : globals[(at - 0xc000) / 4]; }
    void set(unsigned at, unsigned v) { globals[(at - 0xc000) / 4] = v; __asm__ volatile("dsb oshst" ::: "memory"); }
    bool powered() const { return ::powered(which); }
    int floor(unsigned to) { return driver ? surfaceUsbFloor(driver, to) : kIOReturnNoDevice; }
    unsigned state() const { return driver ? unsigned(driver->getPowerState()) : 0; }
    static void pause(unsigned ms) { IOSleep(ms); }
    bool mark(unsigned to);
    bool open()
    {
        if (!globals) globals = mapRegisters(controller.state.host + 0xc000, 0x1000);
        if (driver && driver->isInactive()) OSSafeReleaseNULL(driver);
        if (!driver && controller.active) {
            auto *it = controller.active->getClientIterator();
            while (auto *o = it ? it->getNextObject() : nullptr)
                if (auto *x = OSDynamicCast(AppleUSBXHCI, o); x && !x->isInactive()) { x->retain(); driver = x; break; }
            OSSafeReleaseNULL(it);
        }
        return globals && driver && controller.regs;
    }
};
struct UsbRestDriver {
    using Rest = UsbRestPort::Rest;
    using Rule = UsbRestPort::Rule;
    static inline IOLock *guard = nullptr;                  // of WANTED and the ports' RUNNING, and the service threads sleep on it
    static inline bool wanted = false;
    static inline UsbRestPort ports[2] = {{bootController, 0}, {inputController, 1}};
    static inline surface6::PlatformClient platform{};      // found by the first switch, before there is a thread
    static inline surface6::Shared *shared = nullptr;
    static inline char text[512]{};

    static unsigned now() { return unsigned(uptimeNs() / 1000000); }
    static int note(unsigned which, char (&word)[surface6::DataNote::size + 1], bool write)
    {
        char name[64];
        snprintf(name, sizeof(name), "surface-usbrest%u-" SURFACE_VERSION ".txt", which);
        return write ? surface6::DataNote::write(name, word) : surface6::DataNote::read(name, word);
    }
    static bool put(unsigned which, const char *what)
    {
        char word[surface6::DataNote::size + 1];
        snprintf(word, sizeof(word), "%u %s", which, what);
        return !note(which, word, true);
    }
    // The controller's own thread looks at nothing while this stands: macOS's driver expects nothing from it then. Woken before the controller is started again, for its answers
    // come through that thread.
    static void hush(UsbRestPort &p, bool on)
    {
        IOLockLock(guard);
        __atomic_store_n(&p.controller.resting, on, __ATOMIC_RELEASE);
        IOLockWakeup(guard, &p.controller.resting, false);
        IOLockUnlock(guard);
    }
    static void wait(SurfaceController &c)
    {
        AbsoluteTime until;
        clock_interval_to_deadline(1000, kMillisecondScale, &until);
        IOLockLock(guard);
        if (__atomic_load_n(&c.resting, __ATOMIC_ACQUIRE)) IOLockSleepDeadline(guard, &c.resting, until, THREAD_UNINT);
        IOLockUnlock(guard);
    }
    // What the plugs' processor has said of the socket, and whether a router or a picture has it.
    static unsigned plug(unsigned i)
    {
        return (__atomic_load_n(&shared->plugs, __ATOMIC_ACQUIRE) >> 8 * i & 3) | (__atomic_load_n(&shared->usbTaken[i], __ATOMIC_SEQ_CST) ? unsigned(surface6::UsbPlug::Taken) : 0);
    }
    static void tell(const UsbRestPort &p)
    {
        platform.line("Surface M64 usbrest port=%u rests=%u fine=%u failed=%u why=%u step=%u times=%u seconds=%u slowest=%u state=%u phy2=%x phy3=%x core=%x at=%u\n", p.which,
                      unsigned(p.rule.rests), unsigned(p.rule.proven), unsigned(p.rule.failed), p.why, p.step, p.times, p.seconds, p.slowest, p.seen, p.rest.kept2, p.rest.kept3,
                      p.rest.keptCore, now());
    }
    static void wake(UsbRestPort &p)
    {
        const unsigned from = now();
        const bool slept = p.rule.rests && !p.rule.dead;
        p.why = p.rest.up();
        if (slept) p.seconds += (from - p.fell) / 1000;
        if (p.rest.tookMs > p.slowest) p.slowest = p.rest.tookMs;
        p.rule.came(p.why, from, now());
        if (!p.why) __atomic_fetch_and(&shared->usbRests, ~(1u << p.which), __ATOMIC_SEQ_CST);
        tell(p);
    }
    static void sleep(UsbRestPort &p)
    {
        // First the word that it is going to rest, then a last look whether somebody has the socket: who takes it does it the other way round (Usb4Trial.h, take()).
        __atomic_fetch_or(&shared->usbRests, 1u << p.which, __ATOMIC_SEQ_CST);
        unsigned no = !__atomic_load_n(&wanted, __ATOMIC_ACQUIRE) || !surface6::UsbPlug::empty(plug(p.which)) ? unsigned(surface6::UsbWhy::Busy) : p.rest.look();
        if (no) {
            p.why = no;
            p.rule.later(now());
            __atomic_fetch_and(&shared->usbRests, ~(1u << p.which), __ATOMIC_SEQ_CST);
            return tell(p);
        }
        p.why = no = p.rest.down();
        p.rule.went(no, !p.rest.rests, now());
        if (!no) { p.fell = now(); ++p.times; hush(p, true); }
        else if (!p.rest.rests) __atomic_fetch_and(&shared->usbRests, ~(1u << p.which), __ATOMIC_SEQ_CST);
        tell(p);
    }
    static void run(void *object, wait_result_t)
    {
        auto &p = *static_cast<UsbRestPort *>(object);
        for (;;) {
            IOLockLock(guard);
            p.rule.wanted = wanted;
            if (!wanted && !p.rule.rests && !p.rule.dead) { IOLockSleep(guard, &wanted, THREAD_UNINT); IOLockUnlock(guard); continue; }
            IOLockUnlock(guard);
            if (__atomic_load_n(&p.controller.published, __ATOMIC_ACQUIRE) && p.controller.state.stage == 5 && p.open()) {
                p.seen = p.rest.level();
                switch (p.rule.next(plug(p.which), __atomic_load_n(&shared->plugsAt, __ATOMIC_ACQUIRE), p.seen, now())) {
                case Rule::Down: sleep(p); break;
                case Rule::Up: wake(p); break;
                case Rule::Nothing: break;
                }
            }
            IOSleep(50);
        }
    }
    static int serve(struct sysctl_oid *, void *, int, struct sysctl_req *req)
    {
        if (!guard) return ENXIO;
        int err;
        if (req->newptr) {
            char word[4]{};
            if (!req->newlen || req->newlen >= sizeof(word)) return EINVAL;
            if ((err = SYSCTL_IN(req, word, req->newlen))) return err;
            if ((word[0] != '0' && word[0] != '1') || word[1]) return EINVAL;
            const bool on = word[0] == '1';
            if (on && !startsFromDisk()) return ENOTSUP;
            IOLockLock(guard);
            if (on && !shared && platform.find(5)) shared = platform.shared();
            err = on && !shared ? ENXIO : 0;
            for (auto &p : ports) {
                char old[surface6::DataNote::size + 1];
                if (!on || err || p.running) continue;
                if (!(err = note(p.which, old, false)) && strncmp(old + 2, "fine", 4)) err = EBUSY;
                if (err == ENOENT) err = 0;
                thread_t t;
                if (!err && kernel_thread_start(run, &p, &t) == KERN_SUCCESS) { p.running = true; thread_deallocate(t); }
                else if (!err) err = ENOMEM;
            }
            if (!err) __atomic_store_n(&wanted, on, __ATOMIC_RELEASE);
            IOLockWakeup(guard, &wanted, false);
            IOLockUnlock(guard);
            if (err) return err;
        }
        IOLockLock(guard);
        int n = snprintf(text, sizeof(text), "v=1 wanted=%u plugs=%x", unsigned(wanted), shared ? surface6::Shared::read(shared->plugs) : 0);
        for (auto &p : ports)
            n += snprintf(text + n, sizeof(text) - size_t(n), " port%u=rests:%u,fine:%u,failed:%u,why:%u,step:%u,times:%u,seconds:%u,slowest:%u,state:%u", p.which, unsigned(p.rule.rests),
                          unsigned(p.rule.proven), unsigned(p.rule.failed), p.why, p.step, p.times, p.seconds + (p.rule.rests ? (now() - p.fell) / 1000 : 0), p.slowest, p.seen);
        err = SYSCTL_OUT(req, text, size_t(n) + 1);
        IOLockUnlock(guard);
        return err;
    }
};
bool UsbRestPort::mark(unsigned to)
{
    step = to;
    if (to == Rest::Wake) UsbRestDriver::hush(*this, false);
    static constexpr const char *words[Rest::Steps] = {"look", "lower", "phys", "wake", "fine"};
    return rule.proven || UsbRestDriver::put(which, words[to]);
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_usb_rest, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, UsbRestDriver::serve, "A", "Surface: an empty USB-C socket's controller rests (1, 0)");
