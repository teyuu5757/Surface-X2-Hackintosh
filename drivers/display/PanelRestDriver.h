// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.7. PanelRest.h on the Surface: its registers, its thread, and the switch for root.
//
//   sysctl debug.surface_panel_rest=1    the panel sleeps while the display is dark; 2: and its link is quiet; 0: never
//   sysctl debug.surface_panel_rest      what became of it. That reads no register
//
// Until a level has gone well once in this start, every step has its word on the disk before a register is written: /private/var/log/surface-panelrest-VERSION.txt,
// "1 stop", "1 sleep", "1 wake", "1 train", "1 woke", and at last "1 fine". Since 27.3-1.1.9 it is 2 by itself a minute after the start (choose()), which reads that word.
#pragma once
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <sys/sysctl.h>
#include "DisplayMap.h"
#include "PanelRest.h"
#include "SurfacePanel.h"
#include "../../platform/DataNote.h"
#include "../../platform/Platform.h"
#include "../../platform/Timeline.h"
#include "../../platform/Version.h"
#include "../../platform/Window.h"

SYSCTL_DECL(_debug);
namespace surface6 {
struct PanelRestDriver {
    using Rest = m7::PanelRest<PanelRestDriver>;
    using Rule = m7::RestRule;
    using Rate = m7::PanelRate<PanelRestDriver>;
    static constexpr const char *note = "surface-panelrest-" SURFACE_VERSION ".txt";
    static constexpr unsigned linkAt = DisplayMap::dp3 + 0x1000, clockAt = DisplayMap::dispcc + 0x8000;
    static_assert(DisplayMap::covers(linkAt + Rest::control) && DisplayMap::covers(linkAt + Rest::state) && DisplayMap::covers(linkAt + Rest::config) &&
                  DisplayMap::covers(linkAt + Rest::map) && DisplayMap::covers(linkAt + Rest::ready) && DisplayMap::covers(clockAt, Rest::clocks) &&
                  DisplayMap::covers(DisplayMap::dpu + Rate::intf) && DisplayMap::covers(DisplayMap::dpu + Rate::frame) && DisplayMap::covers(DisplayMap::dpu, Rate::vary));
    IOLock *guard;
    Window regs{}, port{}, cc{};
    Rest rest{*this};
    Rule rule{};
    bool ended = false, mapped = false;
    bool chosen = false;                        // somebody has said whether it is to rest: the switch, or choose()
    unsigned choice = Rule::early;              // when choose() looks, milliseconds
    unsigned step = Rest::Look, why = 0, times = 0, ms = 0, trains = 0, slowest = 0, fell = 0;
    char text[320]{};

    explicit PanelRestDriver(IOLock *g) : guard(g) {}

    // For PanelRest.h.
    unsigned get(unsigned off) const { return regs.get(0x1000 + off); }
    void set(unsigned off, unsigned v) { regs.set(0x1000 + off, v); }
    unsigned link(unsigned off) const { return port.get(off); }
    void setLink(unsigned off, unsigned v) { port.set(off, v); }
    unsigned clock(unsigned off) const { return cc.get(off); }
    static bool read(unsigned at, uint8_t *v, unsigned n) { return SurfacePanel::hear(at, v, n); }
    static bool write(unsigned at, const uint8_t *v, unsigned n) { return SurfacePanel::say(at, v, n); }
    static void pause(unsigned us) { if (us < 1000) IODelay(us); else IOSleep((us + 999) / 1000); }
    static unsigned now() { return unsigned(uptimeUs()); }
    void mark(unsigned to)
    {
        step = to;
        const unsigned level = rule.level ? rule.level : rule.wanted;
        if (rule.proven[level <= Rule::levels ? level : 0]) return;
        static constexpr const char *words[Rest::Steps] = {"look", "stop", "sleep", "wake", "train", "woke"};
        put(level, words[to]);
    }
    static void put(unsigned level, const char *what)
    {
        char word[DataNote::size + 1];
        snprintf(word, sizeof(word), "%u %s", level, what);
        (void)DataNote::write(note, word);
    }

    bool open()
    {
        if (!mapped) mapped = regs.open(DisplayMap::mdss, 0x48000, true) && port.open(linkAt, 0xc00, true) && cc.open(clockAt, 0x1000);
        if (!mapped) { regs.close(); port.close(); cc.close(); }
        return mapped;
    }
    // All of these with GUARD held.
    void sleep(unsigned at)
    {
        unsigned no = !open() ? unsigned(m7::RestWhy::Clock) : SurfacePanel::level() ? unsigned(m7::RestWhy::Bright) : rest.look();
        if (no) { why = no; rule.later(at); return tell(); }
        const unsigned level = rule.wanted;
        why = no = rest.down(level);
        if (rest.asleep || rest.quiet) {        // it did not go to sleep, and did not come back either
            if (no) { rule.came(no, at, uptimeMs()); return tell(); }
        }
        rule.went(level, no, uptimeMs());
        if (!no) { fell = uptimeMs(); ++times; }
        tell();
    }
    void wake()
    {
        const unsigned level = rule.level, at = uptimeMs();
        const unsigned no = rest.up();
        why = no;
        trains += rest.trained;
        if (rest.wakeUs > slowest) slowest = rest.wakeUs;
        if (level && !rule.broken) ms += at - fell;
        const bool knew = rule.proven[level];
        rule.came(no, at, uptimeMs());
        if (level && !knew && rule.proven[level]) put(level, "fine");
        tell();
    }

    // By the display's driver, on its own thread. Lit: before anybody asks for a picture, and it comes back when the panel has one again.
    void turn(bool dark)
    {
        IOLockLock(guard);
        if (rule.turn(dark, uptimeMs())) wake();
        IOLockWakeup(guard, &rule, false);
        IOLockUnlock(guard);
    }
    // The system goes down: the firmware of the next start finds the panel as it knows it.
    void end()
    {
        IOLockLock(guard);
        ended = true;
        rule.wanted = 0;
        // Nobody comes after this: a few tries at once, and the firmware has it then.
        for (unsigned i = 0; i < 5 && rule.again(); ++i) { if (i) IOSleep(200); wake(); }
        IOLockUnlock(guard);
    }
    // The picture's timing may stand now: nobody waits for a refresh then, or changes how long one is.
    bool resting() const { return __atomic_load_n(&rule.level, __ATOMIC_RELAXED) || __atomic_load_n(&rule.broken, __ATOMIC_RELAXED); }
    // For who changes the timing while the display may be dark: as long as one of these lives the panel stays as it is, awake (true) or not.
    struct Awake {
        PanelRestDriver *d;
        explicit Awake(PanelRestDriver *of) : d(of) { if (d) IOLockLock(d->guard); }
        ~Awake() { if (d) IOLockUnlock(d->guard); }
        explicit operator bool() const { return !d || !(d->rule.level || d->rule.broken); }
    };
    void want(unsigned level)
    {
        IOLockLock(guard);
        if (!ended) rule.wanted = level;
        chosen = true;
        (void)rule.again();
        IOLockWakeup(guard, &rule, false);
        IOLockUnlock(guard);
    }

    // 27.3-1.1.9: it rests by itself, with the link quiet, from a minute after the start on, unless the last word of an earlier start with this version says that the panel was not
    // back. A volume that cannot be read yet is asked again. With GUARD held.
    void choose(unsigned at)
    {
        char word[DataNote::size + 1]{};
        const int err = DataNote::read(note, word);
        if (err && err != ENOENT) { choice = at + 10000; return; }
        chosen = true;
        if (!ended && (err || Rule::kept(word))) rule.wanted = Rule::levels;
        else why = m7::RestWhy::Word;
        tell();
    }
    void run()
    {
        IOLockLock(guard);
        for (;;) {
            const unsigned at = uptimeMs();
            if (!chosen && at >= choice) choose(at);
            unsigned left = rule.left(at);
            if (!chosen && left > choice - at) left = choice - at;
            switch (rule.next(at)) {
            case Rule::Down: sleep(at); continue;
            case Rule::Up: case Rule::Again: wake(); continue;
            case Rule::Nothing: break;
            }
            if (left == Rule::never) { IOLockSleep(guard, &rule, THREAD_UNINT); continue; }
            AbsoluteTime until;
            clock_interval_to_deadline(left + 1, kMillisecondScale, &until);
            IOLockSleepDeadline(guard, &rule, until, THREAD_UNINT);
        }
    }
    static PanelRestDriver *begin()
    {
        IOLock *g = IOLockAlloc();
        auto *d = g ? IONew(PanelRestDriver, 1) : nullptr;
        if (!d) { if (g) IOLockFree(g); return nullptr; }
        bzero(static_cast<void *>(d), sizeof(*d));
        new (d) PanelRestDriver(g);
        thread_t t;
        if (kernel_thread_start([](void *p, wait_result_t) { static_cast<PanelRestDriver *>(p)->run(); }, d, &t) != KERN_SUCCESS) {
            IOLockFree(g);
            IODelete(d, PanelRestDriver, 1);
            return nullptr;
        }
        thread_deallocate(t);
        __atomic_store_n(&one, d, __ATOMIC_RELEASE);
        return d;                               // for as long as the kernel runs
    }
    // For the journal's line "panelrest". FINE: 1 for the first level, 2 for the second.
    void tell() const
    {
        auto *r = IOService::getResourceService();
        if (!r) return;
        auto two = [&](const char *name, unsigned a, unsigned b) { r->setProperty(name, uint64_t(a) | uint64_t(b) << 32, 64); };
        two("SurfacePanelRestState", rule.wanted | rule.level << 4 | unsigned(rule.broken) << 8 | unsigned(rule.failed) << 9 | unsigned(rule.proven[1]) << 10 |
            unsigned(rule.proven[2]) << 11 | why << 16 | step << 24 | 1u << 31, times);
        two("SurfacePanelRestTime", ms, slowest);
        two("SurfacePanelRestLink", trains, rest.lane[0] | unsigned(rest.lane[1]) << 8 | unsigned(rest.lane[2]) << 16 | unsigned(rest.lane[3]) << 24);
        two("SurfacePanelRestRate", rest.mbps | rest.lanes << 16 | rest.pattern << 24 | rest.forgot << 27, rest.lane[4] | unsigned(rest.lane[5]) << 8 | rest.rounds << 16);
    }

    static inline PanelRestDriver *one = nullptr;
    static int serve(struct sysctl_oid *, void *, int, struct sysctl_req *req)
    {
        auto *d = __atomic_load_n(&one, __ATOMIC_ACQUIRE);
        if (!d) return ENXIO;
        int err;
        if (req->newptr) {
            char word[4]{};
            if (!req->newlen || req->newlen >= sizeof(word)) return EINVAL;
            if ((err = SYSCTL_IN(req, word, req->newlen))) return err;
            if (word[0] < '0' || word[0] > char('0' + Rule::levels) || word[1]) return EINVAL;
            d->want(unsigned(word[0] - '0'));
        }
        IOLockLock(d->guard);
        const auto &r = d->rule;
        const auto &p = d->rest;
        const int n = snprintf(d->text, sizeof(d->text), "v=1 wanted=%u now=%u dark=%u fine=%u broken=%u failed=%u why=%u step=%u times=%u ms=%u wakeus=%u slowest=%u trained=%u rate=%u lanes=%u pattern=%u forgot=%x "
                               "panel=%x,%x,%x,%x,%x,%x", r.wanted, r.level, unsigned(r.dark), unsigned(r.proven[1]) | unsigned(r.proven[2]) << 1, unsigned(r.broken), unsigned(r.failed), d->why, d->step,
                               d->times, d->ms + (r.level ? uptimeMs() - d->fell : 0), p.wakeUs, d->slowest, d->trains, p.mbps, p.lanes, p.pattern, p.forgot,
                               p.lane[0], p.lane[1], p.lane[2], p.lane[3], p.lane[4], p.lane[5]);
        err = SYSCTL_OUT(req, d->text, size_t(n) + 1);
        IOLockUnlock(d->guard);
        return err;
    }
};
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_panel_rest, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, PanelRestDriver::serve, "A", "Surface display: the panel sleeps while it is dark (0, 1, 2)");
} // namespace surface6
