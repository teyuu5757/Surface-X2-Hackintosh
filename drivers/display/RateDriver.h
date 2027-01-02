// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.0.2. PanelRate.h on the Surface, and when it is used.
//
// The change to 120 Hz comes once the Data volume is there and long before
// WindowServer opens the display, so that a start which it ends leaves a note:
// "trying" is on the disk before the first register is touched, and becomes "ok"
// when the desktop has been on for a minute, or the machine for three (27.3-0.10.26:
// with the display off there was no "ok" at all, and every later start of the version
// stayed at 60 Hz). A start that finds "trying" stays at 60 Hz and leaves "again" for
// the one after it. So neither a reset nor a panel that stays black comes twice in a
// row; the driver cannot see the latter, the user can, and switches the machine off.
// The note belongs to the version. The boot argument surface-hz=60 leaves all of
// this out.
#pragma once
#include <IOKit/IOLib.h>
#include <IOKit/IOWorkLoop.h>
#include <kern/thread.h>
#include <machine/machine_routines.h>
#include "DisplayMap.h"
#include "PanelRate.h"
#include "PanelStill.h"
#include "FollowNote.h"
#include "FollowProof.h"
#include "SurfacePanel.h"
#include "../../platform/DataNote.h"
#include "../../platform/Platform.h"
#include "DisplayStats.h"
#include "../../platform/Timeline.h"
#include "../../platform/Version.h"
#include "../../platform/Window.h"

namespace surface6 {
struct RateState { enum : unsigned { None, Waits, Stays, Changing, Changed, Back, Confirmed }; };

// What has to be done on the display's own thread, and what it knows.
struct RateHost {
    OSObject *who;
    IOWorkLoop *loop;
    unsigned (*change)(OSObject *, unsigned hz, bool force);    // 0, or why not
    bool (*offer)(OSObject *);      // tells the system of both rates
    void (*told)(OSObject *);       // tells it the one that is now
    bool (*shown)(OSObject *);      // a desktop is on the panel
    unsigned (*prove)(OSObject *);  // PanelStill.h: 0, or why not
    unsigned (*proveFollow)(OSObject *, bool really);       // FollowProof.h, or only whether there is a moment for it
    const unsigned *followWanted;   // the switch
    int *followNow;
    void (*cap)(OSObject *, unsigned hz);       // tells the program in the session the most that there may be, 0: no limit
};

struct RateDriver {
    RateHost host;
    explicit RateDriver(const RateHost &h) : host(h) {}
    static constexpr const char *note = "surface-rate-" SURFACE_VERSION ".txt";
    static constexpr unsigned linkAt = DisplayMap::dp3 + 0x1000;
    using Rate = m7::PanelRate<RateDriver>;
    using Why = m7::RateWhy;
    static_assert(DisplayMap::covers(linkAt + Rate::linkTotal) && DisplayMap::covers(linkAt + Rate::linkActive) &&
                  DisplayMap::covers(DisplayMap::dpu + Rate::clear) && DisplayMap::covers(DisplayMap::dpu + Rate::intfFlush) &&
                  DisplayMap::covers(DisplayMap::dpu + Rate::fetch) && DisplayMap::covers(DisplayMap::dpu, Rate::vary));
    Window regs{}, port{};
    Rate rate{*this};
    unsigned state = RateState::None, why = 0, hz = 60, booted = 0, milli = 0, back = 0, tries = 0, at = 0;
    bool both = false;              // the panel does 120 Hz too, and the system has been told
    // 27.3-1.1.8. 90 Hz, the most in the saver mode. The system is told of it with the others. Nobody here changes to it: the system counts its pictures by the
    // mode that it has set itself, so a program in the session asks it to (userspace/rotation, Capper.h), and that one hears CAP from here.
    bool ninety = false;            // the system has been told of it
    bool ninetyOpen = false;        // the word on the disk says that it is being tried
    bool ninetyFine = false;        // it has come back from it in this start or an earlier one
    unsigned ninetyWhy = 0, ninetyMilli = 0, ninetyTimes = 0, ninetyTenths = 0, cap = 0;    // WHY: RateWhy, not 0: it is not asked for any more in this start
    static constexpr const char *ninetyNote = "surface-ninety-" SURFACE_VERSION ".txt";
    unsigned wanted = 0;            // what the system has asked for, 0: nothing
    unsigned holds = 0;             // a rate is being changed or measured: no refresh may be made longer
    // 27.3-0.2.1. Long refreshes while nothing changes. The boot argument surface-still=0 leaves them out.
    m7::PanelStill<RateDriver> still{};
    m7::StillClock rest{};
    unsigned stillWhy = m7::StillWhy::Asked;
    // PanelFollow.h. On after every start, as on a Mac whose display can do it (the user's word, 2027-01-03); proven once by each version, before the desktop (FollowNote.h).
    m7::FollowProof<RateDriver> proof{};
    unsigned followWhy = m7::FollowWhy::Off, followSink = 0;
    bool followReady = false;
    bool followMay = false;         // the word for it is on the disk
    bool followTold = false;        // that it waits for its proof
    struct FollowDisk {
        static constexpr const char *name = "surface-follow-" SURFACE_VERSION ".txt";
        static int read(char (&word)[DataNote::size + 1]) { return DataNote::read(name, word); }
        static int write(const char *word) { return DataNote::write(name, word); }
    };
    m7::FollowNote<FollowDisk> followNote{};
    const m7::PanelFollow *following = nullptr;     // its counters, for the journal
    // Not any more in this start. By the display's thread or this one: the first reason stays, for it may go to the disk.
    bool refuseFollow(unsigned why_)
    {
        unsigned fine = m7::FollowWhy::Fine;
        if (!__atomic_compare_exchange_n(&followWhy, &fine, why_, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return false;
        __atomic_store_n(&followReady, false, __ATOMIC_RELEASE);
        return true;
    }
    static bool follow(bool on) { return SurfacePanel::follow(on); }
    static unsigned sink() { return SurfacePanel::sink(); }

    // For PanelRate.
    unsigned get(unsigned off) const { return regs.get(0x1000 + off); }
    void set(unsigned off, unsigned v) { regs.set(0x1000 + off, v); }
    unsigned link(unsigned off) const { return port.get(off); }
    void setLink(unsigned off, unsigned v) { port.set(off, v); }
    static unsigned now() { return unsigned(uptimeUs()); }
    static void spin() { IODelay(5); }
    static void pause() { IODelay(50); }
    static void sleep(unsigned ms) { IOSleep(ms); }
    static bool hold() { return ml_set_interrupts_enabled(false); }
    static void release(bool on) { ml_set_interrupts_enabled(on); }

    bool open()
    {
        return regs.open(DisplayMap::mdss, 0x48000, true) && port.open(linkAt, 0xc00, true);
    }
    void close() { port.close(); regs.close(); }
    void say(unsigned s, unsigned w) { state = s; why = w; at = uptimeMs(); tell(); }
    // Numbers for the journal's lines "rate" and "ratelink".
    void tell() const
    {
        auto *r = IOService::getResourceService();
        if (!r) return;
        auto two = [&](const char *name, unsigned a, unsigned b) { r->setProperty(name, uint64_t(a) | (uint64_t(b) << 32), 64); };
        two("SurfaceRateState", state | (why << 8) | (hz << 16), booted | (unsigned(rate.bad) << 16));
        two("SurfaceRateTime", milli, back);
        two("SurfaceRateTries", tries, at);
        two("SurfaceRateLink", rate.seenTotal, rate.seenStart);
        two("SurfaceRateRoute", rate.seenActive, rate.seenRoute);
        two("SurfaceRateLatch", rate.latchUs, rate.atLine);
        two("SurfaceStillState", stillWhy | unsigned(rest.ready) << 8 | (rest.off ? 1u << 9 : 0) | 1u << 31, still.milli);
        two("SurfaceStillCut", still.cutUs, still.back);
        two("SurfaceStillSink", still.before, still.during);
        two("SurfaceStillUse", rest.times, rest.ms);
        two("SurfaceNinetyState", ninetyWhy | unsigned(ninety) << 8 | unsigned(ninetyFine) << 9 | cap << 16 | 1u << 31, ninetyMilli);
        two("SurfaceNinetyUse", ninetyTimes, ninetyTenths / 10);
        if (followWhy == m7::FollowWhy::Off) return;
        two("SurfaceFollowState", followWhy | unsigned(followReady) << 8 | unsigned(following && following->on) << 9 | 1u << 31, proof.line);
        two("SurfaceFollowProof0", proof.milli[0], proof.milli[1]);
        two("SurfaceFollowProof1", proof.milli[2], proof.atOnce);
        two("SurfaceFollowProof2", proof.plainUs, proof.cutUs);
        two("SurfaceFollowProof3", proof.back, followSink);
        if (!following) return;
        const auto &f = *following;
        two("SurfaceFollowUse0", f.lengths[0], f.lengths[1]);
        two("SurfaceFollowUse1", f.lengths[2], f.lengths[3]);
        two("SurfaceFollowUse2", f.lengths[4], f.slowMs);
        two("SurfaceFollowUse3", f.cuts, f.cutMost);
        two("SurfaceFollowUse4", f.odd, f.late);
        two("SurfaceFollowUse5", f.halves, f.rebased);
        two("SurfaceFollowUse6", f.changes, f.lead);
        two("SurfaceFollowUse7", f.quarters[0], f.quarters[1]);
        two("SurfaceFollowUse8", f.quarters[2], f.quarters[3]);
    }
    // Whether this start may try: 0, or why not. Waits for the volume.
    unsigned allowed()
    {
        unsigned hzWanted = 0;
        if (PE_parse_boot_argn("surface-hz", &hzWanted, sizeof(hzWanted)) && hzWanted == 60) return Why::Asked;
        say(RateState::Waits, 0);
        for (unsigned i = 0; !DataVolume::mounted(true); ++i) {
            if (i == 300) return Why::NoNote;
            IOSleep(100);
        }
        char word[DataNote::size + 1];
        const int err = DataNote::read(note, word);
        if (!err && !strncmp(word, "ok", 2)) return 0;
        if (!err && !strncmp(word, "trying", 6)) (void)DataNote::write(note, "again");
        if (err ? err != ENOENT : strncmp(word, "again", 5)) return Why::Unconfirmed;
        return DataNote::write(note, "trying") ? unsigned(Why::NoNote) : 0;
    }
    bool confirmed() { return !DataNote::write(note, "ok"); }
    // Whether the system may hear of 90 Hz. Not if a start of this version did not come back from it.
    bool mayNinety()
    {
        unsigned on = 1;
        char word[DataNote::size + 1];
        if (PE_parse_boot_argn("surface-ninety", &on, sizeof(on)) && !on) { ninetyWhy = Why::Asked; return false; }
        const int err = DataNote::read(ninetyNote, word);
        ninetyFine = !err && !strncmp(word, "ok", 2);
        const bool never = err ? err == ENOENT : !strncmp(word, "untried", 7);
        if (!never && !ninetyFine) { ninetyWhy = err ? unsigned(Why::NoNote) : unsigned(Why::Unconfirmed); return false; }
        return true;
    }
    // Before the first change: a word on the disk, until it has been in use for a minute or was left again in order.
    bool beginNinety()
    {
        if (ninetyFine || ninetyOpen) return true;
        ninetyOpen = !DataNote::write(ninetyNote, "trying");
        return ninetyOpen;
    }
    // TRIED: and it came back. Otherwise there was no change at all.
    void endNinety(bool tried = true)
    {
        if (!ninetyOpen || DataNote::write(ninetyNote, tried ? "ok" : "untried")) return;
        ninetyOpen = false;
        ninetyFine = tried;
    }
    // Later, if nobody wants another one meanwhile.
    void again(unsigned to)
    {
        unsigned none = 0;
        (void)__atomic_compare_exchange_n(&wanted, &none, to, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
    }

    static RateDriver *begin(const RateHost &host)
    {
        auto *r = IONew(RateDriver, 1);
        if (!r) return nullptr;
        bzero(static_cast<void *>(r), sizeof(*r));
        new (r) RateDriver(host);
        thread_t t;
        host.who->retain();
        if (kernel_thread_start([](void *p, wait_result_t) {
                auto *self = static_cast<RateDriver *>(p);
                self->run();
                self->host.who->release();
                thread_terminate(current_thread());
            }, r, &t) == KERN_SUCCESS) thread_deallocate(t);
        else host.who->release();
        return r;       // for as long as the display is there
    }

private:
    struct Ask { RateDriver *self; unsigned to, result; bool force; };
    // A flip under way is waited for.
    unsigned change(unsigned to, bool force)
    {
        Ask ask = {this, to, 0, force};
        for (unsigned i = 0;; ++i) {
            host.loop->runAction([](OSObject *who, void *p, void *, void *, void *) -> IOReturn {
                auto &a = *static_cast<Ask *>(p);
                a.result = a.self->host.change(who, a.to, a.force);
                return kIOReturnSuccess;
            }, host.who, &ask);
            tries = i;
            if ((ask.result != Why::Busy && ask.result != Why::Edge) || i == 2000) break;
            IOSleep(5);
        }
        if (!ask.result) hz = to;
        return ask.result;
    }
    bool offered()
    {
        Ask ask = {this, 0, 0, false};
        host.loop->runAction([](OSObject *who, void *p, void *, void *, void *) -> IOReturn {
            auto &a = *static_cast<Ask *>(p);
            a.result = a.self->host.offer(who);
            return kIOReturnSuccess;
        }, host.who, &ask);
        return ask.result;
    }
    void prove()
    {
        unsigned on = 1;
        if (PE_parse_boot_argn("surface-still", &on, sizeof(on)) && !on) return;
        stillWhy = m7::StillWhy::Fixed;
        if (!SurfacePanel::follows()) return;
        Ask ask = {this, 0, 0, false};
        for (unsigned i = 0; i < 400; ++i) {
            host.loop->runAction([](OSObject *who, void *p, void *, void *, void *) -> IOReturn {
                auto &a = *static_cast<Ask *>(p);
                a.result = a.self->host.prove(who);
                return kIOReturnSuccess;
            }, host.who, &ask);
            if (ask.result != m7::StillWhy::Busy) break;
            IOSleep(5);
        }
        stillWhy = ask.result;
        rest.ready = !ask.result;
        IOLog("Surface display: a still picture %s (%u, %u.%03u Hz, ends in %u us)\n", rest.ready ? "at 30 Hz" : "keeps the rate", stillWhy,
              still.milli / 1000, still.milli % 1000, still.cutUs);
    }
    // Before the desktop is there. What PanelStill.h has proven in this start is the same signal to the panel: with a word from an earlier start that is enough.
    void startFollow()
    {
        if (!rest.ready) return;
        const unsigned why = followNote.read();
        if (why == m7::FollowWhy::Off) return proveFollow(400);
        proof.before = still.after;
        settleFollow(why);
    }
    // In the first start of a version, or later, if there was no moment for it then. The desktop is moving perhaps, and beside a film there may be none for as long as it plays [measured,
    // 27.3-1.1.19]. So first it is only asked whether nothing is under way; the word on the disk comes after that, and then the proof.
    void proveFollow(unsigned tries_)
    {
        Ask ask = {this, 0, 0, false};
        const auto call = [&](bool really) {
            ask.force = really;
            host.loop->runAction([](OSObject *who, void *p, void *, void *, void *) -> IOReturn {
                auto &a = *static_cast<Ask *>(p);
                a.result = a.self->host.proveFollow(who, a.force);
                return kIOReturnSuccess;
            }, host.who, &ask);
            return ask.result;
        };
        bool begun = false;
        for (unsigned i = 0; i < tries_; ++i, IOSleep(5)) {
            if (call(false)) continue;
            if (!begun && !followNote.begin()) return settleFollow(m7::FollowWhy::NoDisk);
            begun = true;
            if (call(true) != m7::FollowWhy::Busy) break;
        }
        if (begun) followNote.end(ask.result);
        if (ask.result != m7::FollowWhy::Busy) return settleFollow(ask.result);
        if (!followTold) IOLog("Surface display: no moment yet to prove that the refresh can follow what is shown\n");      // it is asked again and again
        followTold = true;
    }
    void settleFollow(unsigned why)
    {
        __atomic_store_n(&followWhy, why, __ATOMIC_RELEASE);
        __atomic_store_n(&followReady, !why, __ATOMIC_RELEASE);
        __atomic_store_n(host.followNow, followReady ? 0 : -int(followWhy), __ATOMIC_RELAXED);
        IOLog("Surface display: the refresh %s what is shown (%u; %u, %u, %u mHz, line %u, at once %u, plain %u, cut %u, back %u)\n", followReady ? "follows" : "does not follow",
              followWhy, proof.milli[0], proof.milli[1], proof.milli[2], proof.line, proof.atOnce, proof.plainUs, proof.cutUs, proof.back);
        tell();
    }
    void tellSystem()
    {
        host.loop->runAction([](OSObject *who, void *p, void *, void *, void *) -> IOReturn {
            static_cast<RateDriver *>(p)->host.told(who);
            return kIOReturnSuccess;
        }, host.who, this);
    }

    void run()
    {
        // Before anything that may take a while, or end this: the clocks wait for it.
        PlatformClient platform;
        if (platform.find(5)) __atomic_store_n(&shared, platform.shared(), __ATOMIC_RELEASE);
        platform.close();
        if (const unsigned no = allowed()) return say(RateState::Stays, no);
        if (!open()) { close(); return say(RateState::Stays, Why::NoMap); }
        say(RateState::Changing, 0);
        if (const unsigned no = rate.inspect()) { close(); return say(RateState::Stays, no); }
        tell();
        if (auto *r = IOService::getResourceService()) {
            r->setProperty("SurfaceRateVary0", uint64_t(get(Rate::vary[0])) | uint64_t(get(Rate::vary[1])) << 32, 64);
            r->setProperty("SurfaceRateVary1", uint64_t(get(Rate::vary[2])) | uint64_t(get(Rate::vary[3])) << 32, 64);
            r->setProperty("SurfaceRateVary2", uint64_t(get(Rate::vary[4])) | 1ull << 32, 64);
        }
        unsigned no = change(120, false);
        // Not a register was written.
        if (no == Why::Busy || no == Why::Edge || no == Why::Late) { close(); return say(RateState::Stays, no); }
        if (!no) {
            milli = rate.measure(400);
            if (rate.dry()) no = Why::Underrun;
            else if (!Rate::right(milli, 120)) no = Why::Pace;
            else if (ninety = mayNinety(); !offered()) no = host.shown(host.who) ? Why::Late : Why::Publish;
        }
        if (no) {
            change(60, true);
            hz = 60;
            back = rate.measure(300);
            close();
            return say(RateState::Back, no);
        }
        booted = 120;
        say(RateState::Changed, 0);
        IOLog("Surface display: 120 Hz, %u.%03u measured\n", milli / 1000, milli % 1000);
        prove();
        startFollow();
        tell();
        obey();
    }
    // The user's choice in System Settings, and the word for the next start.
    void obey()
    {
        unsigned repair = 0;     // after a failed write, even a request for the recorded Hz must write the timing again; a few times, for it may never be taken
        unsigned repairs = 0;
        bool closing = false;    // the last word about 90 Hz was not taken by the disk: again every ten seconds
        for (unsigned seen = 0, round = 0;; ++round) {
            IOSleep(100);
            if (rest.ready && round % 300 == 299) tell();
            if (rest.ready && round % 10 == 0 && hz == 120 && followWhy == m7::FollowWhy::Off && __atomic_load_n(host.followWanted, __ATOMIC_ACQUIRE) && host.shown(host.who)) proveFollow(20);
            const bool follows = __atomic_load_n(&followReady, __ATOMIC_ACQUIRE) && following && following->on;
            followNote.tick(follows, __atomic_load_n(host.followWanted, __ATOMIC_ACQUIRE), __atomic_load_n(&followWhy, __ATOMIC_ACQUIRE));
            __atomic_store_n(&followMay, followNote.may(), __ATOMIC_RELEASE);
            // The panel's own word about the signal, every ten seconds while it is in use.
            if (follows && round % 100 == 99) {
                // What the panel had and has no more. Asked twice: the display may just have gone dark, and a panel that rests has no signal to hold. 0: it did not answer, then or now.
                const auto lost = [&] { followSink = sink(); return followSink && (proof.before & ~followSink & m7::PanelStill<RateDriver>::held); };
                if (lost() && (IOSleep(100), __atomic_load_n(&followReady, __ATOMIC_ACQUIRE) && following->on) && lost() && refuseFollow(m7::FollowWhy::Lost)) {     // the display's thread sees it at its next beat
                    IOLog("Surface display: the panel lost the signal (%x), the refresh follows no more in this start\n", followSink);
                    tell();
                }
            }
            unsigned request = __atomic_exchange_n(&wanted, 0u, __ATOMIC_ACQ_REL);
            // In the dark the panel may rest for hours: no word is written for a change that cannot be made yet.
            if (request == 90 && !ninetyWhy && !host.shown(host.who)) { again(request); request = 0; }
            const bool refused = request == 90 && ninetyWhy;
            const unsigned asked = request && !refused ? request : repair;
            bool delay = false;
            if (refused && !repair) tellSystem();
            if (asked && (repair || asked != hz)) {
                const unsigned was = repair ? repair : hz;
                __atomic_store_n(&holds, 1u, __ATOMIC_RELEASE);
                why = asked == repair ? change(asked, true) :
                      asked == 90 && !beginNinety() ? unsigned(Why::NoNote) : change(asked, false);
                bool ranDry = false;
                if (!why) { milli = rate.measure(300); ranDry = rate.dry(); }
                // The panel rests in the dark, or a flip did not end: nothing was written, and it is asked for again.
                const bool later = why == Why::Off || why == Why::Busy || why == Why::Edge;
                if (later) {
                    __atomic_store_n(&holds, 0u, __ATOMIC_RELEASE);
                    again(asked);
                } else if (asked == 90) {
                    ninetyMilli = milli;
                    if (!why) why = ranDry ? unsigned(Why::Underrun) : Rate::right(milli, 90) ? 0u : unsigned(Why::Pace);
                    if (why) {
                        // Back to the rate from before, and it is not asked for again. The program in the session hears that there is no limit, and has the
                        // system take its old mode.
                        ninetyWhy = why;
                        if (why != Why::NoNote) {
                            repair = 0;
                            if (!change(was, true)) back = rate.measure(300);
                            else repair = was;
                        }
                        IOLog("Surface display: not at 90 Hz in this start (%u, %u mHz measured)\n", ninetyWhy, ninetyMilli);
                    } else { repair = 0; ++ninetyTimes; }
                } else repair = why ? asked : 0;
                if (!later) {
                    __atomic_store_n(&holds, 0u, __ATOMIC_RELEASE);
                    if (!repair) tellSystem();
                    tell();
                }
                repairs = repair ? repairs + 1 : 0;
                if (repairs == 5) repair = repairs = 0;         // it stays as it is, and the journal says why
                delay = later || repair;
            }
            // A deferred exit is still a trial. Retry a failed closing write even if no other mode is requested.
            if (hz == 90) ++ninetyTenths;
            if (!repair && ninetyOpen && (hz != 90 || ninetyTenths >= 600) && (!closing || round % 100 == 0)) {
                endNinety(ninetyTimes || ninetyWhy);
                closing = ninetyOpen;
            }
            // The most that there may be follows the saver mode (ModeSwitch.h).
            const auto *s = __atomic_load_n(&shared, __ATOMIC_ACQUIRE);
            const unsigned most = ninety && !ninetyWhy && s && Shared::mode(s) == Shared::Saver ? 90 : 0;
            if (most != cap) {
                cap = most;
                host.cap(host.who, cap);
                tell();
            }
            if (state == RateState::Changed && (seen += host.shown(host.who) ? 3 : 1) >= 1800) {
                if (confirmed()) say(RateState::Confirmed, 0);
                else seen = 0;
            }
            if (delay) IOSleep(900);
        }
    }
};
} // namespace surface6
