// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// For machine_main.inc: the lit lock screen with its moving wallpaper on the second group of cores, as its journals have it (27.3-1.1.5 and 1.1.7). 30 times a second a new picture of the film, which takes
// WindowServer's first thread 3.4 ms and its helpers 2 ms each, and at the other steps of the panel a little. At 3436 MHz the busiest core works for 15 % of the time on the average, all of them together for 42 %;
// with the floor at 3000, 2400 or 1800 MHz the group stayed at 3436. And a small program that is started now and then: 13 ms of work that two cores take in turns.
struct Film {
    static constexpr unsigned stride = 50;      // microseconds
    double work[6] = {}, ran[6] = {};           // what is left to do on each core, in MHz times microseconds; how long it has gone on without a rest, in microseconds
    bool said[6] = {};
    double chain = 0;                           // of the small program
    unsigned link = 0, begins = 0;
    uint64_t next = 0, began = 0, looked = 0, busyUs[6] = {};
    unsigned steps = 0;
    std::vector<unsigned> starts;               // how long each took, in microseconds
    uint64_t at3436 = 0, all = 0;
    double most = 0;                            // the longest picture of the film, in microseconds
    uint64_t picture = 0;
    double volts = 0;                           // the sum of clock times clock times work, for comparing
    uint32_t wanted = 0;
    bool deaf = false;                          // a kernel that says nothing of a program's start
    unsigned gap = 0;                           // milliseconds from one small program to the next; 0: none
    void pass(unsigned us)
    {
        for (unsigned t = 0; t < us; t += stride) step(t + stride > us ? us - t : stride);
    }
    void step(unsigned us)
    {
        const uint64_t now = hw.us;
        const double mhz = hw.mhz(6);
        if (now >= next) {
            next = (next ? next : now) + 8352;
            if (steps++ % 4 == 0) {
                work[0] += 3400. * 3436; for (unsigned i = 1; i < 4; ++i) work[i] += 2000. * 3436; work[4] += 1000. * 3436;
                picture = now;
            } else { work[0] += 600. * 3436; work[1] += 500. * 3436; }
        }
        if (gap && !chain && now >= looked + gap * 1000 + 7900 * (begins % 7)) { looked = now; began = now; ++begins; chain = 13000. * 3436; if (surface_clock_slow && !deaf) wanted |= 1u << 31; }
        for (unsigned i = 0; i < 6; ++i) {
            double does = 0;
            const bool hers = chain > 0 && i == 4 + link % 2;
            double can = us * mhz;
            if (work[i] > 0) { const double d = work[i] < can ? work[i] : can; work[i] -= d; can -= d; does += d; }
            if (hers && can > 0) {
                const double d = chain < can ? chain : can;
                chain -= d; does += d;
                if (unsigned(chain / (1500. * 3436)) != unsigned((chain + d) / (1500. * 3436))) ++link;         // the other one has to go on
                if (chain <= 0) starts.push_back(unsigned(now + us - began));
            }
            const double part = does / (us * mhz);
            busyUs[i] += uint64_t(part * us);
            hw.idle[6 + i] += uint64_t(us * (1 - part) * 19.2);
            hw.idle[i] += uint64_t(us * 19.2);
            volts += does * mhz * mhz;
            if (part > 0.5) ran[i] += us; else { ran[i] = 0; said[i] = false; }
            if (ran[i] >= 3000 && !said[i]) { said[i] = true; if (surface_clock_slow >> (6 + i) & 1) { wanted |= 1u << (6 + i); } }
        }
        if (picture && work[0] <= 0) { if (now + us - picture > most) most = now + us - picture; picture = 0; }
        at3436 += mhz >= 3430 ? us : 0;
        all += us;
        hw.us += us;
        surface6::board.frames += now / 10000 != hw.us / 10000;
        if (hw.limit && hw.us > hw.limit) throw Done();
    }
    unsigned middle() { std::sort(starts.begin(), starts.end()); return starts.empty() ? 0 : starts[starts.size() / 2]; }
};
static Film *film;
