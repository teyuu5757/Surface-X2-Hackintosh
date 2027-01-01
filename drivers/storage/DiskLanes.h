// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.2.5. The system's requests on the lanes of the disk (NvmeDisk.h): a request is cut into pieces of one lane, and as many are under way
// as there are lanes, of one request or of several. What stays as with one command at a time:
//   - first come, first served: a request is given out as a whole before the next one is looked at;
//   - two requests that touch the same sectors, and one of them writes, are done one after the other, in the order in which they came;
//   - Flush is sent when everything before it has ended, and nothing behind it is given out until it has ended, too. So is Free.
// A request is answered once, when all of its pieces are back.
//
// 27.3-0.2.7: one thread, the driver's, still decides all of this and is the only one that talks to the disk. But it copied every byte and gave
// every answer as well, and that had become slower than the disk. Helpers (DiskCrew) do both now, and no more than that: each gets
// one job, a lane to fill, a lane to empty or an answer to give, and says that it is done. When little is going on the driver's thread does it
// all by itself, for waking a helper takes longer than a small copy.
#pragma once
#include "DiskRequest.h"

namespace surface6 {
// 27.3-0.2.6. How the driver's thread waits when there is nothing to do, by the microseconds since something was last done. IODelay() does not
// stay on the processor here, however short it is (ml_delay_should_spin(): the time that a processor takes to wake up is not known to the
// kernel): the thread sleeps and is woken, which made a single small read of 27.3-0.2.5 a third slower than it had been.
struct DiskWait {
    enum How : unsigned { Spin, Delay, Rest, Sleep };
    // UNDER: commands are under way. A small read takes some 80 us, and who waits for it asks for the next one some 30 us after its end.
    static constexpr How how(bool under, uint64_t since)
    {
        if (under) return since < 300 ? Spin : since < 2000 ? Delay : Rest;
        return since < 50 ? Spin : Sleep;
    }
};
// What helpers are given, by one thread, for any of them to take, in order. (D. Vyukov's bounded queue: a place has a number that says whose turn
// it is.)
template<class Job, unsigned N> struct DiskCrew {
    static_assert(!(N & (N - 1)), "a power of two");
    struct Place { unsigned turn; Job job; } place[N];
    unsigned head, tail;
    void begin() { head = tail = 0; for (unsigned i = 0; i < N; ++i) place[i].turn = i; }
    bool empty() const { return __atomic_load_n(&head, __ATOMIC_SEQ_CST) == __atomic_load_n(&tail, __ATOMIC_SEQ_CST); }
    // Jobs that nobody has taken yet.
    unsigned waiting() const { return __atomic_load_n(&tail, __ATOMIC_SEQ_CST) - __atomic_load_n(&head, __ATOMIC_SEQ_CST); }
    // False: no room.
    bool push(const Job &j)
    {
        Place &p = place[tail % N];
        if (__atomic_load_n(&p.turn, __ATOMIC_ACQUIRE) != tail) return false;
        p.job = j;
        __atomic_store_n(&p.turn, tail + 1, __ATOMIC_RELEASE);
        __atomic_store_n(&tail, tail + 1, __ATOMIC_SEQ_CST);
        return true;
    }
    bool pull(Job &j)
    {
        for (unsigned at = __atomic_load_n(&head, __ATOMIC_RELAXED);;) {
            Place &p = place[at % N];
            const int behind = int(__atomic_load_n(&p.turn, __ATOMIC_ACQUIRE) - (at + 1));
            if (behind < 0) return false;
            if (behind > 0) { at = __atomic_load_n(&head, __ATOMIC_RELAXED); continue; }
            if (!__atomic_compare_exchange_n(&head, &at, at + 1, false, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)) continue;
            j = p.job;
            __atomic_store_n(&p.turn, at + N, __ATOMIC_RELEASE);
            return true;
        }
    }
};
// READER: NvmeDisk. R: a DiskRequest. HOST: pull(), the first request of the line or null; prepare(r), the disk is on;
// put(r, sector, lane, n) and take(r, sector, lane, n), to and from the lane, SECTOR counted from the request's first; over(r), with WHY
// and GOOD, how many sectors from the first one on are done; hand(job), true if a helper will call RUN with it.
template<class R, class Reader, class Host> struct DiskLanes {
    static constexpr unsigned Memory = Reader::Reasons + 100, Closed = Memory + 1;      // beside the reader's reasons
    static constexpr unsigned small = 16384;                                            // bytes that are copied at once, without a helper
    struct Job { enum What : unsigned { Put, Take, Over } what; R *of; uint64_t at; unsigned lane, n; };
    Reader &reader;
    Host &host;
    DiskLanes(Reader &r, Host &h) : reader(r), host(h) {}
    unsigned deepest = 0, handed = 0;       // the most commands at once; jobs that helpers were given

    // Takes back what has ended and gives out what there is room for. False: there was nothing to do.
    bool step()
    {
        bool any = false;
        for (unsigned i = 0, rc = 0; reader.next(i, rc);) { came(i, rc); any = true; }
        if (helped) any |= collect();
        while (give()) any = true;
        return any;
    }
    // Nothing is under way, and no request is half given out.
    bool idle() const { return !now && !taken; }
    // By a helper, or by the driver's thread itself: the only part of this that another thread may enter.
    void run(const Job &j)
    {
        if (j.what == Job::Over) return host.over(*j.of);
        const bool well = j.what == Job::Put ? host.put(*j.of, j.at, j.lane, j.n) : host.take(*j.of, j.at, j.lane, j.n);
        __atomic_store_n(&piece[j.lane].state, unsigned(well ? Well : Broken), __ATOMIC_RELEASE);
    }

private:
    // A lane: free; with a helper, who leaves it Well or Broken; or with the disk.
    enum State : unsigned { Free, Filling, Emptying, Well, Broken, Sent };
    struct Piece { R *of; uint64_t at; unsigned n, state; bool fills; } piece[Reader::lanes]{};
    R *now = nullptr;           // the request that is being given out
    bool flushing = false;
    unsigned taken = 0;         // lanes that are not free
    uint64_t helped = 0;        // a bit for each lane that a helper has

    static bool alone(const R &r) { return r.kind == R::Flush || r.kind == R::Free; }
    // Nothing else is going on, nor about to: a helper would only have to be woken.
    bool alone() const { return taken <= 1 && (!now || now->sent == now->count); }
    void end(R &r)
    {
        r.good = r.why ? r.bad : r.count;
        if (!taken && !now) return host.over(r);
        if (host.hand(Job{Job::Over, &r, 0, 0, 0})) ++handed; else host.over(r);
    }
    void fault(R &r, unsigned why, uint64_t at)
    {
        if (!r.why) r.why = why;
        if (at < r.bad) r.bad = at;
    }
    // The lane is free again.
    void back(unsigned i, unsigned rc)
    {
        const Piece p = piece[i];
        R &r = *p.of;
        piece[i] = {};
        --taken;
        --r.open;
        if (rc) fault(r, rc, p.at);
        if (alone(r)) { flushing = false; now = nullptr; }
        if (!r.open && now != &r) end(r);
    }
    // Fills or empties lane I, or has it done. True: it is done.
    bool copy(unsigned i, bool fills)
    {
        Piece &p = piece[i];
        const Job j{fills ? Job::Put : Job::Take, p.of, p.at, i, p.n};
        p.fills = fills;
        p.state = fills ? Filling : Emptying;
        if (uint64_t(p.n) * reader.sectorBytes > small && !alone() && host.hand(j)) {
            ++handed;
            helped |= 1ULL << i;
            return false;
        }
        run(j);
        return true;
    }
    // Lane I is copied: to the disk with it, or it is free.
    void copied(unsigned i)
    {
        Piece &p = piece[i];
        if (__atomic_load_n(&p.state, __ATOMIC_ACQUIRE) == Broken) return back(i, Memory);
        if (!p.fills) return back(i, Reader::Fine);
        send(i);
    }
    void send(unsigned i)
    {
        Piece &p = piece[i];
        const R &r = *p.of;
        p.state = Sent;
        if (const unsigned rc = reader.begin(i, r.kind == R::Write ? unsigned(Reader::Write) : unsigned(Reader::Read), r.first + p.at, p.n, r.through)) return back(i, rc);
        if (reader.under > deepest) deepest = reader.under;
    }
    // The disk is done with lane I.
    void came(unsigned i, unsigned rc)
    {
        if (rc || piece[i].of->kind != R::Read) return back(i, rc);
        if (copy(i, false)) copied(i);
    }
    // What helpers have done.
    bool collect()
    {
        bool any = false;
        for (uint64_t left = helped; left; left &= left - 1) {
            const unsigned i = unsigned(__builtin_ctzll(left)), state = __atomic_load_n(&piece[i].state, __ATOMIC_ACQUIRE);
            if (state != Well && state != Broken) continue;
            helped &= ~(1ULL << i);
            copied(i);
            any = true;
        }
        return any;
    }
    // One that is under way and touches the same sectors as R, and at least one of the two writes. What came before R is under way as a whole.
    bool meets(const R &r) const
    {
        for (const Piece &p : piece) {
            if (!p.of || (r.kind != R::Write && p.of->kind != R::Write)) continue;
            const uint64_t first = p.of->first + p.at;
            if (first < r.first + r.count && r.first < first + p.n) return true;
        }
        return false;
    }
    // A free lane for so many BYTES, a small one if they fit and there is one. Reader::lanes: none.
    unsigned lane(uint64_t bytes) const
    {
        const unsigned big = reader.io.big, all = big + reader.io.small;
        if (bytes <= Reader::smallBytes) for (unsigned i = big; i < all; ++i) if (!piece[i].of) return i;
        for (unsigned i = 0; i < big; ++i) if (!piece[i].of) return i;
        return Reader::lanes;
    }
    bool give()
    {
        if (!now) {
            if (!(now = host.pull())) return false;
            R &r = *now;
            r.sent = r.good = 0;
            r.open = r.why = 0;
            r.bad = alone(r) ? 0 : r.count;
            if (!host.prepare(r)) { fault(r, Closed, 0); now = nullptr; end(r); return true; }
        }
        R &r = *now;
        if (alone(r)) {
            if (taken) return false;
            const bool frees = r.kind == R::Free;
            const unsigned rc = !frees ? reader.begin(0, Reader::Flush) : host.put(r, 0, 0, unsigned(r.count)) ? reader.begin(0, Reader::Free, 0, unsigned(r.count)) : unsigned(Memory);
            if (rc) { fault(r, rc, 0); now = nullptr; end(r); return true; }
            piece[0] = {&r, 0, 0, Sent, false};
            ++taken;
            ++r.open;
            return flushing = true;
        }
        if (!r.why && r.sent < r.count) {
            if (!r.sent && meets(r)) return false;
            const uint64_t left = r.count - r.sent;
            const unsigned i = lane(left * reader.sectorBytes);
            if (i == Reader::lanes) return false;
            const unsigned most = reader.roomOf(i) / reader.sectorBytes, n = left < most ? unsigned(left) : most;
            piece[i] = {&r, r.sent, n, Free, false};
            ++taken;
            ++r.open;
            r.sent += n;
            // It may be back already when this returns, if it was refused.
            if (r.kind != R::Write) send(i);
            else if (copy(i, true)) copied(i);
        }
        if (r.why || r.sent == r.count) {
            now = nullptr;
            if (!r.open) end(r);
        }
        return true;
    }
};
} // namespace surface6
