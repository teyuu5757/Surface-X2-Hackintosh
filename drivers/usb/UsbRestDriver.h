// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.8. UsbRest.h on the Surface: both controllers, a thread for each, for one that takes its time must not keep the other from a device, and the switch for root.
// Included by SurfaceHost.cpp.
//
//   sudo sysctl debug.surface_usb_rest=1     an empty USB-C socket's controller rests, as from a minute after every start on (since 27.3-1.1.20); 0: it does not
//   sudo sysctl debug.surface_usb_rest=2     and while both do, the supply that only they need at nominal goes one step down (UsbSupply.h)
//   sysctl debug.surface_usb_rest            what became of it. That reads no register
//
// Only with the system on the internal disk, for otherwise one of the two is the controller of the disk that the machine runs from.
//
// Until a controller has rested and come back once in this start, each step has its word on the disk before a register is written: /private/var/log/
// surface-usbrest0-VERSION.txt and 1, "0 lower", "0 halt", "0 phys", "0 wake", and "0 fine" whenever it is back. A start that finds anything
// else has followed one that ended or stuck on that step; it tries again, with a 2 behind its own words. Who finds such a 2 leaves it alone until root has removed the file.
#pragma once
#include <IOKit/IOLocks.h>
#include "UsbRest.h"
#include "UsbSupply.h"
#include "UsbWishes.h"
#include <IOKit/IOMessage.h>
#include <IOKit/pwr_mgt/RootDomain.h>
#include "../../platform/DataNote.h"
#include "../../platform/Platform.h"
#include "../../platform/Shared.h"
#include "../../platform/Version.h"

SYSCTL_DECL(_debug);

struct UsbRestPort {
    using Rest = surface6::UsbRest<UsbRestPort>;
    using Rule = surface6::UsbRule;
    SurfaceController &controller;
    const unsigned which;
    volatile uint32_t *globals = nullptr;
    SurfaceXHCI *driver = nullptr;              // held while it is used
    Rest rest{*this};
    Rule rule{};
    unsigned step = 0, why = 0, times = 0, seconds = 0, fell = 0, slowest = 0;
    unsigned seen = 0;                          // the last state(), for who has no right to DRIVER
    // Of the last time that it was told to rest, when it was there or given up: who wanted what (UsbWishes.h), and the states of its ports, a digit each.
    unsigned wishes = 0, below = 0;
    // Three seconds after it came back for a plug: how many of its ports have something in them, and how many devices macOS has made of that, 16 and 1 each. 0: not asked yet.
    unsigned met = 0, askAt = 0;
    bool running = false;                       // its thread
    bool second = false;                        // the last start has ended on a step of its trial
    bool calm = false;                          // it rests and has been through its trial; for the supply, under RAIL
    UsbRestPort(SurfaceController &c, unsigned w) : controller(c), which(w) {}

    // For UsbRest.h. The controller's mapping ends before its own settings.
    unsigned get(unsigned at) const { return at < 0x8000 ? controller.regs[at / 4] : globals[(at - 0xc000) / 4]; }
    void set(unsigned at, unsigned v) { (at < 0x8000 ? controller.regs[at / 4] : globals[(at - 0xc000) / 4]) = v; __asm__ volatile("dsb oshst" ::: "memory"); }
    bool powered() const { return ::powered(which); }
    int wish(unsigned to)
    {
        if (!driver) return kIOReturnNoDevice;
        driver->wish(to);
        return 0;
    }
    void saw();
    void meet();
    unsigned state() const { return driver ? unsigned(driver->getPowerState()) : 0; }
    // What macOS's driver has been told last (UsbRestDriver::goes), 0: nothing yet, and then it is where it is.
    unsigned told = 0;
    unsigned going() const { const unsigned t = __atomic_load_n(&told, __ATOMIC_ACQUIRE); return t ? t - 1 : state(); }
    void hold(bool on);
    static void pause(unsigned ms) { IOSleep(ms); }
    bool mark(unsigned to);
    bool open()
    {
        if (!globals) globals = mapRegisters(controller.state.host + 0xc000, 0x1000);
        if (driver && driver->isInactive()) OSSafeReleaseNULL(driver);
        if (!driver && controller.active) {
            auto *it = controller.active->getClientIterator();
            while (auto *o = it ? it->getNextObject() : nullptr)
                if (auto *x = OSDynamicCast(SurfaceXHCI, o); x && !x->isInactive()) { x->retain(); driver = x; break; }
            OSSafeReleaseNULL(it);
        }
        return globals && driver && controller.regs;
    }
};
// The supply of both, for UsbSupply.h.
struct UsbRestSupply {
    surface6::UsbSupply<UsbRestSupply> step{*this};
    unsigned level = 0, rc = 0, seconds = 0, fell = 0, clock[2] = {~0u, ~0u};
    bool slow();
    unsigned low(bool down);
    bool mark(unsigned to);
    static void pause(unsigned ms) { IOSleep(ms); }
};
struct UsbRestDriver {
    using Rest = UsbRestPort::Rest;
    using Rule = UsbRestPort::Rule;
    static inline IOLock *guard = nullptr;                  // of WANTED and the ports' RUNNING, and the service threads sleep on it
    static constexpr unsigned atStart = 1;                  // the level a minute after the start: an empty socket's controller rests, as on a Mac (the user's word, 2027-01-03)
    static inline unsigned wanted = 0;                      // the level
    static inline bool told = false;                        // root has written it
    static inline IOLock *turns = nullptr;                  // of a controller's run bit and of what macOS's driver is told (GOES). Nothing is taken behind it
    static inline IOLock *rail = nullptr;                   // of SUPPLY, HELD and the ports' CALM. Taken before GUARD, never behind it
    static inline UsbRestSupply supply{};
    static inline bool held = false, listens = false;       // HELD: the system sleeps or ends
    static inline UsbRestPort ports[2] = {{bootController, 0}, {inputController, 1}};
    static inline surface6::PlatformClient platform{};      // found by the first switch, before there is a thread
    static inline surface6::Shared *shared = nullptr;
    static inline char text[1024]{};

    static constexpr const char *supplyNote = "surface-usbcx-" SURFACE_VERSION ".txt";
    static unsigned now() { return unsigned(uptimeNs() / 1000000); }
    static int note(unsigned which, char (&word)[surface6::DataNote::size + 1], bool write)
    {
        char name[64];
        snprintf(name, sizeof(name), "surface-usbrest%u-" SURFACE_VERSION ".txt", which);
        return write ? surface6::DataNote::write(name, word) : surface6::DataNote::read(name, word);
    }
    // With a 2 behind the step if the last start has ended on one, too.
    static bool put(unsigned which, const char *what)
    {
        char word[surface6::DataNote::size + 1];
        snprintf(word, sizeof(word), "%u %s%s", which, what, ports[which].second && strcmp(what, "fine") ? "2" : "");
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
        platform.line("Surface M64 usbrest port=%u rests=%u fine=%u failed=%u why=%u step=%u times=%u seconds=%u slowest=%u state=%u phy2=%x phy3=%x core=%x met=%02x wishes=%04x ports=%x early=%u at=%u\n", p.which,
                      unsigned(p.rule.rests), unsigned(p.rule.proven), unsigned(p.rule.failed), p.why, p.step, p.times, p.seconds, p.slowest, p.seen, p.rest.kept2, p.rest.kept3,
                      p.rest.keptCore, p.met, p.wishes, p.below, p.rest.early, now());
    }
    // Before anything is done to a controller that may rest on a lower supply: true once that is at nominal. P is not calm any more, so it stays there.
    static bool nominal(UsbRestPort *p)
    {
        IOLockLock(rail);
        if (p) p->calm = false;
        const bool was = supply.step.low, is = supply.step.up(now());
        IOLockUnlock(rail);
        if (was) tellSupply();
        return is;
    }
    static void tellSupply()
    {
        const auto &s = supply.step;
        platform.line("Surface M64 usbsupply low=%u fine=%u failed=%u why=%u rc=%u level=%u times=%u seconds=%u waited=%u held=%u at=%u\n", unsigned(s.low), unsigned(s.proven),
                      unsigned(s.failed), s.why, supply.rc, supply.level, s.times, supply.seconds, s.waited, unsigned(held), now());
    }
    // By one of the ports' threads, twenty times a second.
    static void look()
    {
        IOLockLock(rail);
        bool calm = true;
        for (auto &p : ports) calm &= p.calm && surface6::UsbPlug::empty(plug(p.which));
        const bool was = supply.step.low;
        supply.step.look(__atomic_load_n(&wanted, __ATOMIC_ACQUIRE) == 2, calm, held, now());
        const bool is = supply.step.low;
        IOLockUnlock(rail);
        if (was != is) tellSupply();
    }
    // Before macOS's driver does anything for it, and not while the run bit is being changed (UsbRest.h, turn).
    static void goes(AppleUSBXHCI *who, unsigned long to)
    {
        for (auto &p : ports) {
            if (!turns || p.driver != who) continue;
            IOLockLock(turns);
            __atomic_store_n(&p.told, unsigned(to) + 1, __ATOMIC_RELEASE);
            IOLockUnlock(turns);
        }
    }
    // macOS's driver is about to start a controller, by our word or for a reason of its own, which may be at any moment: the supply first, and then the thread that brings it the
    // events that it waits for. By whoever changes its power state. Without an answer for five seconds it goes on, for that thread of the system must not stand for ever.
    static void starts(AppleUSBXHCI *who)
    {
        for (auto &p : ports) {
            if (!rail || !p.running || p.driver != who) continue;
            for (unsigned i = 0; i < 3 && !nominal(&p); ++i) IOSleep(100);
            hush(p, false);
        }
    }
    static IOReturn heard(void *, void *, UInt32 message, IOService *, void *, vm_size_t)
    {
        const bool ends = message == kIOMessageSystemWillSleep || message == kIOMessageSystemWillPowerOff || message == kIOMessageSystemWillRestart;
        if (!ends && message != kIOMessageSystemHasPoweredOn) return kIOReturnSuccess;
        IOLockLock(rail);
        held = ends;
        // Two seconds at most. Should it not be confirmed the controllers still wait for it when the system is back (STARTS).
        (void)supply.step.up(now(), false);
        IOLockUnlock(rail);
        return kIOReturnSuccess;
    }
    static void wake(UsbRestPort &p)
    {
        if (!nominal(&p)) return;               // it is asked again at the next look
        const unsigned from = now();
        const bool slept = p.rule.rests && !p.rule.dead;
        p.why = p.rest.up();
        if (slept) p.seconds += (from - p.fell) / 1000;
        if (p.rest.tookMs > p.slowest) p.slowest = p.rest.tookMs;
        p.rule.came(p.why, from, now());
        if (!p.why) __atomic_fetch_and(&shared->usbRests, ~(1u << p.which), __ATOMIC_SEQ_CST);
        p.met = 0;
        p.askAt = !p.why && !surface6::UsbPlug::empty(plug(p.which)) ? now() + 3000 : 0;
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
            p.rule.wanted = wanted != 0;
            if (!wanted && !p.rule.rests && !p.rule.dead) { IOLockSleep(guard, &wanted, THREAD_UNINT); IOLockUnlock(guard); continue; }
            IOLockUnlock(guard);
            if (__atomic_load_n(&p.controller.published, __ATOMIC_ACQUIRE) && p.controller.state.stage == 5 && p.open()) {
                // While the supply is low not even a register is read.
                IOLockLock(rail);
                p.seen = supply.step.low ? p.state() : p.rest.level();
                IOLockUnlock(rail);
                switch (p.rule.next(plug(p.which), __atomic_load_n(&shared->plugsAt, __ATOMIC_ACQUIRE), p.seen, now())) {
                case Rule::Down: sleep(p); break;
                case Rule::Up: wake(p); break;
                case Rule::Nothing: break;
                }
                // That the controller runs again is not yet that a device in it can be used (27.3-1.1.22).
                if (p.askAt && p.seen == Rest::on && !p.rule.rests && int(now() - p.askAt) >= 0) { p.askAt = 0; p.meet(); tell(p); }
                const bool calm = p.rule.rests && p.rule.proven && !p.rule.dead && p.seen == Rest::suspended;
                if (calm != p.calm) { IOLockLock(rail); p.calm = calm; IOLockUnlock(rail); }
            }
            if (!p.which) look();
            IOSleep(p.rule.pace());
        }
    }
    // The level: by root, or by BEGIN. Not before there is a volume for the words, and not if a start has ended on one of them.
    static int choose(unsigned on)
    {
        if (on && !startsFromDisk()) return ENOTSUP;
        IOLockLock(guard);
        if (on && !shared && platform.find(5)) shared = platform.shared();
        int err = on && !shared ? ENXIO : 0;
        for (auto &p : ports) {
            char old[surface6::DataNote::size + 1];
            if (!on || err || p.running) continue;
            // Somebody may have switched the machine off in those ten seconds: only the second start in a row that has ended on a step counts.
            if (!(err = note(p.which, old, false)) && strncmp(old + 2, "fine", 4)) { if (strchr(old + 2, '2')) err = EBUSY; else p.second = true; }
            if (err == ENOENT) err = 0;
            thread_t t;
            if (!err && kernel_thread_start(run, &p, &t) == KERN_SUCCESS) { p.running = true; thread_deallocate(t); }
            else if (!err) err = ENOMEM;
        }
        if (!err && on == 2 && !listens) {
            char old[surface6::DataNote::size + 1];
            if (!(err = surface6::DataNote::read(supplyNote, old)) && strncmp(old, "cx fine", 7)) err = EBUSY;
            if (err == ENOENT) err = 0;
            // Before the system sleeps or ends the supply has to be back.
            if (!err && !(listens = registerPrioritySleepWakeInterest(heard, nullptr, nullptr) != nullptr)) err = ENOMEM;
        }
        if (!err) __atomic_store_n(&wanted, on, __ATOMIC_RELEASE);
        IOLockWakeup(guard, &wanted, false);
        IOLockUnlock(guard);
        return err;
    }
    // A minute after the start, if that is how it is to be (ATSTART) and root has not said anything.
    static void begin(void *, wait_result_t)
    {
        int err = EAGAIN;
        while (now() < 10 * Rule::early) {
            IOSleep(5000);
            if (now() < Rule::early) continue;
            if (__atomic_load_n(&told, __ATOMIC_ACQUIRE)) { err = 0; break; }
            if (!(err = choose(atStart)) || err == ENOTSUP || err == EBUSY) break;
        }
        if (err && shared) platform.line("Surface M64 usbreststart why=%d at=%u\n", err, now());
        (void)thread_terminate(current_thread());
    }
    static void start()
    {
        thread_t t;
        if (atStart && kernel_thread_start(begin, nullptr, &t) == KERN_SUCCESS) thread_deallocate(t);
    }
    static int serve(struct sysctl_oid *, void *, int, struct sysctl_req *req)
    {
        if (!guard) return ENXIO;
        int err;
        if (req->newptr) {
            char word[4]{};
            if (!req->newlen || req->newlen >= sizeof(word)) return EINVAL;
            if ((err = SYSCTL_IN(req, word, req->newlen))) return err;
            if (word[0] < '0' || word[0] > '2' || word[1]) return EINVAL;
            __atomic_store_n(&told, true, __ATOMIC_RELEASE);
            if ((err = choose(unsigned(word[0] - '0')))) return err;
        }
        IOLockLock(guard);
        int n = snprintf(text, sizeof(text), "v=1 wanted=%u plugs=%x", wanted, shared ? surface6::Shared::read(shared->plugs) : 0);
        for (auto &p : ports)
            n += snprintf(text + n, sizeof(text) - size_t(n), " port%u=rests:%u,fine:%u,failed:%u,why:%u,step:%u,times:%u,seconds:%u,slowest:%u,state:%u,met:%02x,wishes:%04x,ports:%x", p.which, unsigned(p.rule.rests),
                          unsigned(p.rule.proven), unsigned(p.rule.failed), p.why, p.step, p.times, p.seconds + (p.rule.rests ? (now() - p.fell) / 1000 : 0), p.slowest, p.seen,
                          p.met, p.wishes, p.below);
        const auto &s = supply.step;
        if (shared) (void)supply.slow();
        n += snprintf(text + n, sizeof(text) - size_t(n), " supply=low:%u,fine:%u,failed:%u,why:%u,rc:%u,level:%u,times:%u,seconds:%u,waited:%u,clocks:%x/%x", unsigned(s.low), unsigned(s.proven),
                      unsigned(s.failed), s.why, supply.rc, supply.level, s.times, supply.seconds + (s.low ? (now() - supply.fell) / 1000 : 0), s.waited, supply.clock[0], supply.clock[1]);
        err = SYSCTL_OUT(req, text, size_t(n) + 1);
        IOLockUnlock(guard);
        return err;
    }
};
bool UsbRestSupply::slow()
{
    bool all = true;
    for (unsigned i = 0; i < 2; ++i) { clock[i] = ::mainClock(i); all &= clock[i] != ~0u && !(clock[i] >> 8 & 7); }
    return all;
}
// By the port's own thread, which holds the driver.
void UsbRestPort::hold(bool on) { if (on) IOLockLock(UsbRestDriver::turns); else IOLockUnlock(UsbRestDriver::turns); }
void UsbRestPort::saw()
{
    wishes = 0xffff;
    below = 15;                                 // in front of the ports, so that a 0 among them is seen
    if (auto *all = driver ? driver->copyProperty("IOPowerManagement") : nullptr) {
        if (auto *s = OSSerialize::withCapacity(1024)) {
            if (all->serialize(s) && s->text()) wishes = surface6::UsbWishes::all(s->text());
            s->release();
        }
        all->release();
    }
    auto *it = driver ? driver->getClientIterator() : nullptr;
    while (auto *o = it ? it->getNextObject() : nullptr)
        if (auto *port = OSDynamicCast(IOService, o); port && port->metaCast("AppleUSBHostPort")) below = below << 4 | (port->getPowerState() & 15);
    OSSafeReleaseNULL(it);
}
void UsbRestPort::meet()
{
    const unsigned ports = get(4) >> 24;
    unsigned in = 0, made = 0;
    for (unsigned i = 0; i < ports && i < 8; ++i) in += get(rest.op(0x400 + 16 * i)) & Rest::connected;
    auto *it = driver ? driver->getClientIterator() : nullptr;
    while (auto *o = it ? it->getNextObject() : nullptr) {
        auto *port = OSDynamicCast(IOService, o);
        auto *below = port && port->metaCast("AppleUSBHostPort") ? port->getClientIterator() : nullptr;
        while (auto *d = below ? below->getNextObject() : nullptr) made += d->metaCast("IOUSBHostDevice") != nullptr;
        OSSafeReleaseNULL(below);
    }
    OSSafeReleaseNULL(it);
    met = in << 4 | (made & 15);
}
unsigned UsbRestSupply::low(bool down)
{
    rc = UsbRestDriver::platform.supply(down, level);
    if (!rc && down) fell = UsbRestDriver::now();
    if (!rc && !down) seconds += (UsbRestDriver::now() - fell) / 1000;
    // Where nothing could be asked for the supply has never left nominal, and there is nothing to wait for.
    return down || rc == surface6::PlatformClient::unanswered ? rc : 0;
}
bool UsbRestSupply::mark(unsigned to)
{
    static constexpr const char *words[decltype(step)::Steps] = {"cx lower", "cx raise", "cx fine"};
    return step.proven || !surface6::DataNote::write(UsbRestDriver::supplyNote, words[to]);
}
bool UsbRestPort::mark(unsigned to)
{
    step = to;
    if (to == Rest::Wake) UsbRestDriver::hush(*this, false);
    static constexpr const char *words[Rest::Steps] = {"look", "lower", "halt", "phys", "wake", "fine"};
    return rule.proven || UsbRestDriver::put(which, words[to]);
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_usb_rest, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, UsbRestDriver::serve, "A", "Surface: an empty USB-C socket's controller rests (1, 0)");
