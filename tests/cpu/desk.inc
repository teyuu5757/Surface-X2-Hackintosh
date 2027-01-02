// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// For machine_main.inc: threads on both groups of cores, to see what the balanced mode by need (debug.surface_quiet) costs and saves. A thread that wakes takes a free core that may have work, one of the
// group that is preferred first; without a free one it waits. It stays where it is until it has nothing to do, or until its core may have no work any more.
//   Wallpaper   as in wallpaper.inc, 30 pictures a second and a little at each step of the panel
//   Drag        a picture at every step of the panel: 3.4 ms of one thread at 3436 MHz and 1 ms of two others
//   Still       2 ms of work ten times a second, no pictures
//   Film        a film in Safari, as filmwhy.sh has seen it on the Surface two minutes after a start (27.3-1.1.18): the screen anew at every step, 24 pictures a second of the film with more work, and none like
//               the other; bursts of one thread and of six; and something for the disk about once a second
// and every few seconds one of: a small program (13 ms at 3436 MHz that two threads take in turns; the kernel tells of it), a calculation of 223 ms at 4032 MHz on one thread, 60 ms on each of twelve, or
// a thread that works for 2 ms and waits for 1, sixty times, as one that reads a file does.
//   Mixed   what came between on the Surface beside a film (27.3-1.1.11, every two seconds or so): 40 requests to the disk at once, a thread with 20 ms of work, six with 4 ms, a small program
// The power is for comparing only. At rest 0.055 W for the slower group at 355 MHz and 0.25 at 3072, as measured; the rest is set so that the wallpaper takes 1.9 W as it was and 0.5 W in the saver.
// What the film does, in milliseconds at 3436 MHz for each step of the panel; how much that goes up and down, every quarter of a second and from picture to picture; and BURSTS and what follows: how often a second.
static struct Like { double size, slowly, each, bursts, crowds, disk, programs; } like{.95, .25, .3, .5, .1, 1, .02};
// With these the model has what filmwhy.sh saw (a tenth, half, nine tenths of the looks, and the most), in MHz:
//   the busiest core   348  498  735 1485   measured  412  540  791 1355
//   all together       828 1218 1835 3104             798 1117 2280 5044
//   the clock         1996 2227 3072 4032            1944 2358 3327 4038
//   all cores, the faster, the slower group alone: 1, 14, 83 %; measured 2, 10, 88.
static uint64_t filmSeed = 88172645463325252ull;        // another one is another film of the same kind
struct Desk {
    enum Scene : unsigned { Wallpaper, Drag, Still, Film };
    enum Event : unsigned { None, Program, Single, Twelve, Waits, Mixed };
    static constexpr unsigned stride = 50, back = 20, threads = 32;     // BACK: from here on they are in the background
    unsigned behind = 0;                // so many of those never rest. They give way to others
    bool utility = false;               // and are of the class "utility"
    Scene scene = Wallpaper;
    Event event = None, kind = None;    // KIND: what is going on just now
    unsigned every = 5000;              // milliseconds from one event to the next
    struct Thread { double left = 0; int core = -1; uint64_t ready = 0; } thread[threads];     // LEFT: MHz times microseconds
    int on[12];
    double ran[12] = {};
    bool said[12] = {}, without[12] = {}, rear[12] = {};
    volatile uint32_t &wanted = surface_clock_wanted;
    uint64_t next = 0, picture = 0, began = 0, last = 0, pauseTo = 0;
    unsigned steps = 0, chain = 0, events = 0, late = 0, pictures = 0, changes = 0, was[2] = {}, moved = 0;
    double most = 0, joules = 0, seconds = 0, ms[2] = {}, watts[2] = {};       // WATTS: joules of each group
    std::vector<unsigned> took;
    unsigned hands = 0;                 // milliseconds from one touch to the next, 0: none; what a hand finds: the longest time until the group that works has its usual clock
    uint64_t touched = 0;
    double waited = 0;
    Desk() { wanted = 0; for (int &c : on) c = -1; }
    // What a cycle costs at each clock, in nanojoules, from curve.sh on the Surface (27.3-1.1.18: one thread alone, the group's own counter without its idle part): about the same up to 2841 MHz on the faster
    // group and 2764 on the slower one, and then ever more. A sixth of it is there as long as any core of the group works (ACTIVE), for three threads took less than three times one. IDLE: for its clock alone.
    // HUM: what a film takes beyond its work, for it wakes the cores some 8700 times a second.
    static double cycle(unsigned n, double f)
    {
        static constexpr double at[2][10][2] = {{{355, .10}, {902, .11}, {1410, .118}, {1910, .118}, {2179, .137}, {2561, .159}, {2824, .163}, {3116, .233}, {3436, .25}, {4032, .3}},
                                                {{355, .2}, {1598, .23}, {2277, .30}, {2648, .304}, {2862, .34}, {3044, .406}, {3228, .44}, {3434, .482}, {3794, .572}, {4032, .747}}};
        for (unsigned i = 1; i < 10; ++i) if (f <= at[n][i][0]) { const auto &a = at[n][i - 1], &b = at[n][i]; return a[1] + (b[1] - a[1]) * (std::max(f, a[0]) - a[0]) / (b[0] - a[0]); }
        return at[n][9][1];
    }
    static double idle(unsigned n, double f) { return n ? .06 + .2 * std::pow(f / 3072, 2.5) : .05 + .1 * std::pow(f / 3072, 2.5); }
    static double active(unsigned n, double f) { return .15 * cycle(n, f) * f * 1e-3; }       // watts
    static double each(unsigned n, double f) { return .85e-9 * cycle(n, f); }      // joules for a MHz times a microsecond
    double hum(unsigned n, double f) const { return scene == Still || n != (hw.cores & 0xfc0 ? 1u : 0u) ? 0 : (n ? .45 : .22) * cycle(n, f) / cycle(n, 2300); }
    // The same numbers each time.
    uint64_t seed = filmSeed;
    double chance() { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return double(seed >> 11) / 9007199254740992.; }
    double about(double spread) { const double u = chance() + 1e-12, v = chance(); return std::exp(spread * std::sqrt(-2 * std::log(u)) * std::cos(6.283185307 * v)); }      // 1 in the middle
    double slow = 1;
    void real()
    {
        constexpr double ms = 1000. * 3436, step = .008352;
        if (steps % 30 == 1) slow = like.size * about(like.slowly);
        const double now = slow * about(like.each);
        wake(0, .8 * ms * now); wake(1, .6 * ms * slow * about(like.each)); wake(2, .35 * ms * slow);
        if (steps % 5 == 0) { wake(0, 2.2 * ms * now); for (unsigned i = 1; i < 4; ++i) wake(i, 1.5 * ms * slow * about(like.each)); wake(4, ms * slow); }
        if (chance() < like.bursts * step) wake(5, 5 * ms * about(.5));
        if (chance() < like.crowds * step) for (unsigned i = 0; i < 6; ++i) wake(8 + i, 4 * ms * about(.4));
        if (chance() < like.disk * step) surface6::board.disk += 4 + unsigned(chance() * 20);
        if (chance() < like.programs * step) { wake(7, 13 * ms); if (surface_clock_slow) wanted = wanted | 1u << 31; }
    }
    void wake(unsigned t, double work) { thread[t].left += work; if (!thread[t].ready) thread[t].ready = hw.us + 1; }
    bool beside = false;                // a core has a few microseconds of work each time the driver looks, and just then
    void pass(unsigned us) { for (unsigned t = 0; t < us; t += stride) step(t + stride > us ? us - t : stride); }
    void looked() { if (beside) { wake(18, 20. * 902); step(1); } }
    bool busy(unsigned from, unsigned to) const { for (unsigned t = from; t < to; ++t) if (thread[t].left > 0) return true; return false; }
    void step(unsigned us)
    {
        const uint64_t now = hw.us;
        if (now >= next) {
            next = (next ? next : now) + (scene == Still ? 100000 : 8352);
            const bool film = scene == Wallpaper && steps % 4 == 0;
            ++steps;
            if (scene == Film) real();
            else if (film) { wake(0, 3400. * 3436); for (unsigned i = 1; i < 4; ++i) wake(i, 2000. * 3436); wake(4, 1000. * 3436); }
            else if (scene == Wallpaper) { wake(0, 600. * 3436); wake(1, 500. * 3436); }
            else if (scene == Drag) { wake(0, 3400. * 3436); wake(1, 1000. * 3436); wake(2, 1000. * 3436); }
            else wake(0, 2000. * 3436);
            if (film || scene == Drag || scene == Film) { if (picture) ++late; picture = now; ++pictures; }
        }
        if (event != None && !began && now >= last + every * 1000ull + 7900 * (events % 7)) {
            began = last = now;
            ++events;
            kind = event != Mixed ? event : events % 4 == 0 ? Program : None;
            if (event == Mixed && events % 4 == 1) { surface6::board.disk += 40; wake(8, 3000. * 3436); }
            else if (event == Mixed && events % 4 == 2) wake(8, 20000. * 3436);
            else if (event == Mixed && events % 4 == 3) for (unsigned i = 0; i < 6; ++i) wake(8 + i, 4000. * 3436);
            if (kind == Program) { chain = 9; wake(6, 13000. * 3436 / 9); if (surface_clock_slow) wanted = wanted | 1u << 31; }
            else if (event == Single) wake(8, 223000. * 4032);
            else if (event == Waits) { chain = 60; pauseTo = now; }
            else if (event == Twelve) for (unsigned i = 0; i < 12; ++i) wake(8 + i, 60000. * 4032);
        }
        if (hands && now >= touched + hands * 1000ull) { touched = now; surface6::board.inputAt = unsigned(now / 1000); if (surface6::board.calm) wanted = wanted | 1u << 30; }
        if (touched && surface6::board.calm && now < touched + 200000 && hw.mhz(hw.cores & 0xfc0 ? 6 : 0) < 3000) waited = std::max(waited, double(now - touched));
        for (unsigned t = back; t < back + behind; ++t) if (thread[t].left < 1e9) wake(t, 1e12);
        // Who may not stay goes, and who waits comes, the longest waiting first, those in the background after all others.
        for (unsigned c = 0; c < 12; ++c) if (on[c] >= 0 && !(hw.cores >> c & 1)) { thread[on[c]].core = -1; on[c] = -1; ++moved; }
        for (;;) {
            int who = -1, where = -1;
            for (unsigned t = 0; t < threads; ++t) if (thread[t].left > 0 && thread[t].core < 0 && (who < 0 || ((t >= back) == (who >= int(back)) ? thread[t].ready < thread[who].ready : t < back))) who = int(t);
            if (who < 0) break;
            for (unsigned i = 0; i < 12 && where < 0; ++i) { const unsigned c = surface6::Told::on ? (i + 6) % 12 : i; if (on[c] < 0 && hw.cores >> c & 1) where = int(c); }
            if (where < 0 && who < int(back)) for (unsigned c = 0; c < 12 && where < 0; ++c) if (hw.cores >> c & 1 && on[c] >= int(back)) { thread[on[c]].core = -1; on[c] = -1; where = int(c); ran[c] = 0; said[c] = false; }        // the kernel counts the 3 ms from each change on (kernel patch 0031)
            if (where < 0) break;
            on[where] = who;
            thread[who].core = where;
        }
        // The scheduler says it when a core has no thread any more, or one again.
        for (unsigned c = 0; c < 12; ++c) if (const bool none = on[c] < 0, hers = on[c] >= int(back); heard.csw) {
            static perfcontrol_thread_data off, came;
            came.perfctl_class = none ? PERFCONTROL_CLASS_IDLE : hers ? utility ? PERFCONTROL_CLASS_UTILITY : PERFCONTROL_CLASS_BACKGROUND : PERFCONTROL_CLASS_UI;
            if (none != without[c] || hers != rear[c]) { without[c] = none; rear[c] = hers; heard.csw(none ? IDLE : CONTEXT_SWITCH, c, mach_absolute_time() + 1, 0, &off, &came, nullptr, nullptr); }
            if (!none && heard.state_update && now / 10000 != (now + us) / 10000) heard.state_update(QUANTUM_EXPIRY, c, mach_absolute_time() + 1, 0, &came, nullptr);
        } else rear[c] = hers;
        if (!heard.csw) for (unsigned c = 0; c < 12; ++c) without[c] = on[c] < 0 && c != 3;       // and who is idle then says nothing by himself; the driver's own thread is on core 3, and that one tells when it goes
        double works[2] = {};
        for (unsigned c = 0; c < 12; ++c) {
            const unsigned n = c / 6;
            const double mhz = hw.mhz(c);
            double part = 0;
            if (on[c] >= 0) {
                auto &t = thread[on[c]];
                const double can = us * mhz, does = t.left < can ? t.left : can;
                t.left -= does;
                part = does / can;
                joules += does * each(n, mhz);
                watts[n] += does * each(n, mhz);
                if (t.left <= 0) { t = {}; on[c] = -1; }
            }
            if (part > works[n]) works[n] = part;
            hw.idle[c] += uint64_t(us * (1 - part) * 19.2);
            if (part > .5) ran[c] += us; else { ran[c] = 0; said[c] = false; }
            if (ran[c] >= 3000 && !said[c] && !(on[c] >= int(back))) { said[c] = true; if (surface_clock_slow >> c & 1) wanted = wanted | 1u << c; }
        }
        for (unsigned n = 0; n < 2; ++n) {
            joules += (idle(n, hw.mhz(6 * n)) + works[n] * active(n, hw.mhz(6 * n)) + hum(n, hw.mhz(6 * n))) * us / 1e6;
            watts[n] += (idle(n, hw.mhz(6 * n)) + works[n] * active(n, hw.mhz(6 * n)) + hum(n, hw.mhz(6 * n))) * us / 1e6;
            ms[n] += double(hw.mhz(6 * n)) * us / 1e6;
            changes += was[n] != hw.mhz(6 * n);
            was[n] = hw.mhz(6 * n);
        }
        seconds += us / 1e6;
        if (picture && thread[0].left <= 0) { if (now + us - picture > most) most = now + us - picture; picture = 0; }
        if (began) {
            if (event == Waits && chain && !busy(6, 8)) { if (now >= pauseTo + 1000) { wake(6, 2000. * 3436); --chain; } } else if (event == Waits) pauseTo = now;
            if (kind == Program && chain && !busy(6, 8)) { if (--chain) wake(6 + chain % 2, 13000. * 3436 / 9); }
            if (!chain && !busy(6, back)) { took.push_back(unsigned(now + us - began)); began = 0; }
        }
        hw.us += us;
        if (scene != Still) surface6::board.frames += now / 10000 != hw.us / 10000;
        if (hw.limit && hw.us > hw.limit) throw Done();
    }
    unsigned middle() { std::sort(took.begin(), took.end()); return took.empty() ? 0 : took[took.size() / 2]; }
};
static Desk *desk;
