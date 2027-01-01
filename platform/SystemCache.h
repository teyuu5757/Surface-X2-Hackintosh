// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.0.15. The system cache (LLCC), which lies between everybody and the memory, in one place. What a processor, the GPU or the sound reads keeps its place there only under
// the number of a share that is set up and on. Until now the sound's driver and the GPU's each wrote the tables by themselves, and ten of the registers have one bit for
// each share: whoever reads such a word, changes his bit and writes it back at the same moment as another takes the other's bit away again. Here is one lock for all.
//
// Read as a specification, for this chip: Linux's llcc-qcom.c (glymur_data, llcc_v6_reg_offset, _qcom_llcc_cfg_program_v6, llcc_update_act_ctrl) and glymur.dtsi,
// system-cache-controller@21800000, which mahua.dtsi (this chip) leaves as it is. Version 6 and 12 banks: measured, in all starts since 27.3-0.1.12.
//
// The sizes are the most that a share may take, not what is kept for it: Linux's own add up to 40 MB. Only the sound processor's "island" (12) keeps 11 of 12 ways for itself
// while it is on. It turns that on by itself; neither Linux nor we do.
#pragma once
#include <stdint.h>

namespace surface6 {
// What is asked of the platform driver (PlatformClient, lookCache and changeCache), and its answer. SIZE: in lines for each bank, 0: nobody has set it up. STATE: bit 0 on, bit 1
// off. Look only reads, whatever it finds.
// NEXT, if there is one, is called before each single register is written, with its place in the window for all banks and what will be written: a machine that ends by it has the
// place as the last word on its disk. When it returns false nothing more is written (NotSaid). It is called with the lock held, so it must not ask for a share itself.
// On and Off return when the hardware says that it is through, or after some milliseconds with NotDone; nobody waits longer with the lock.
struct CacheAsk {
    enum What : unsigned { Look, SetUp, On, Off };
    enum Why : unsigned { Fine, NoWindow, OtherCache, NoShare, NotSetUp, NotDone, StaysOn, NotSaid };
    unsigned what, number;
    bool (*next)(void *who, uint32_t at, uint32_t value);
    void *who;
    uint32_t size, state;
    unsigned why;
};
// IO: open() the three windows, get(window, at), set(window, at, value), pause() some microseconds, lock() and unlock().
// It lives in memory made of zeros, and no constructor runs: zero has to be right for everything in here, and there are no references (27.3-1.0.8 to 1.0.10 ended by one).
template<class IO> struct SystemCache {
    enum Window : unsigned { First, All, Every, Windows };                  // the first bank; what is written goes to all banks; a bit is 1 if it is 1 in every bank
    static constexpr uint64_t places[Windows] = {0x21800000, 0x20400000, 0x20600000};
    static constexpr unsigned bytes = 0x100000;
    struct Share { unsigned number, kib, priority, reserved, bonus; bool fixed, own, stays; };
    static constexpr unsigned count = 6;
    static constexpr Share shares[count] = {
        {1, 7680, 1, 0, 0xfff, false, false, true},        // the processors'. Linux turns it on at its start and never off again, and nor do we
        {9, 7680, 1, 0, 0xfff, false, true, false},        // the GPU's: what it writes goes by its number too, and stale lines leave first
        {11, 512, 1, 0, 0xfff, true, false, false},        // its walker's of page tables
        {12, 5632, 7, 0x7ff, 0, true, false, false},       // the sound processor's, where it works out of the cache alone
        {6, 1024, 1, 0, 0xfff, true, false, false},        // the sound's
        {22, 1024, 1, 0, 0xfff, true, false, false}};      // and its hardware's
    enum : uint32_t { Info = 0x64000, Status = 0x6400c, Table = 0x41000, Rules = 0x42000, Turn = 0, State = 4, Clear = 8, IsOn = 1, IsOff = 2, Done = 16 };
    static constexpr unsigned tries = 200;
    uint32_t version, banks;

    static constexpr const Share *find(unsigned number) { for (const Share &s : shares) if (s.number == number) return &s; return nullptr; }
    static constexpr uint32_t lines(const Share &s, unsigned banks) { return s.kib * 1024 / banks >> 6; }

    void ask(IO &io, CacheAsk &a)
    {
        a.size = a.state = 0;
        io.lock();
        a.why = work(io, a);
        io.unlock();
    }

private:
    unsigned work(IO &io, CacheAsk &a)
    {
        const Share *s = find(a.number);
        if (!s) return CacheAsk::NoShare;
        if (!io.open()) return CacheAsk::NoWindow;
        if (!banks) {
            version = io.get(First, Info);
            const uint32_t n = io.get(First, Status) >> 28;
            if (version >> 24 != 6 || !n || n > 12) return CacheAsk::OtherCache;
            banks = n;
        }
        const uint32_t at = Table + 64 * s->number, turn = 4096 * s->number;
        unsigned why = CacheAsk::Fine;
        a.size = io.get(First, at + 0x14);
        if (a.what == CacheAsk::SetUp && !a.size) { why = setUp(io, a, *s, at); a.size = io.get(First, at + 0x14); }
        if (a.what == CacheAsk::On) why = a.size ? change(io, a, turn, 1) : unsigned(CacheAsk::NotSetUp);
        if (a.what == CacheAsk::Off) why = s->stays ? unsigned(CacheAsk::StaysOn) : change(io, a, turn, 2);
        a.state = io.get(All, turn + State);
        return why;
    }
    static bool put(IO &io, const CacheAsk &a, uint32_t at, uint32_t value)
    {
        if (a.next && !a.next(a.who, at, value)) return false;
        io.set(All, at, value);
        return true;
    }
    // A share that somebody has set up stays as it is. By its size one knows that it is, so the size comes last of all: what was broken off is done again from the beginning. Linux
    // writes it before the rules; nobody uses a share before it is on, so that makes no difference.
    unsigned setUp(IO &io, const CacheAsk &a, const Share &s, uint32_t at)
    {
        const uint32_t bit = 1u << s.number;
        const auto rule = [&](uint32_t offset, bool on) { const uint32_t old = io.get(All, Rules + offset); return put(io, a, Rules + offset, on ? old | bit : old & ~bit); };
        bool said = put(io, a, at, s.reserved) && put(io, a, at + 8, s.bonus) && put(io, a, at + 0x10, uint32_t(s.fixed) << 8 | s.priority << 12);
        // What is written goes by the number (0x80), also what may be cached elsewhere (0x88); stale lines leave first (0x08). None of the next six. And it may take the place
        // of a lower priority (0x40).
        said = said && rule(0x80, s.own) && rule(0x88, s.own) && rule(0x08, s.own);
        for (uint32_t offset = 0x10; offset <= 0x38; offset += 8) said = said && rule(offset, false);
        said = said && rule(0x40, true) && put(io, a, at + 0x14, lines(s, banks));
        if (!said) return CacheAsk::NotSaid;
        return io.get(First, at + 0x14) == lines(s, banks) && io.get(All, Rules + 0x40) & bit ? CacheAsk::Fine : CacheAsk::NotDone;
    }
    // HOW: 1 on, 2 off. First every bank has to say that it is through, then the state has to have changed.
    unsigned change(IO &io, const CacheAsk &a, uint32_t turn, unsigned how)
    {
        if (io.get(All, turn + State) & (how == 1 ? IsOn : IsOff) && !(io.get(All, turn + State) & (how == 1 ? IsOff : IsOn))) return CacheAsk::Fine;
        // The second write only takes the trigger back: it is done whatever NEXT says, for the change is on its way.
        if (!put(io, a, turn + Turn, how << 1 | 1)) return CacheAsk::NotSaid;
        io.set(All, turn + Turn, how << 1);
        const uint32_t wrong = how == 1 ? IsOff : IsOn;
        bool done = false, good = false;
        for (unsigned i = 0; i < tries && !(done = io.get(Every, turn + State) & Done); ++i) io.pause();
        for (unsigned i = 0; done && i < tries && !(good = !(io.get(All, turn + State) & wrong)); ++i) io.pause();
        io.set(All, turn + Clear, 1);
        return good ? CacheAsk::Fine : CacheAsk::NotDone;
    }
};
template<class IO> constexpr uint64_t SystemCache<IO>::places[];
template<class IO> constexpr typename SystemCache<IO>::Share SystemCache<IO>::shares[];
} // namespace surface6
