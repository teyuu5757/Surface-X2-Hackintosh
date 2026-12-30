// SPDX-License-Identifier: BSD-2-Clause-Patent
// Calls to the NPU (FastRPC), several at a time. The form of a call is Guoguang's (eb4b443, X1ECdspCore; BSD-2-Clause-Patent), unchanged, and
// the way to deal with several is that of his X1ECdspService.cpp; the rest was read in Linux's fastrpc.c as a specification.
//
// Different from his, beside the X2's own form of an address (NpuSession.h):
// - Whoever waits for an answer looks for it himself, first without sleep and then ever more seldom; there is no thread that turns for them.
// - A call that nobody waits for any more keeps its memory until the answer comes or the program on the NPU has ended, for the NPU may still
//   write there.
// - Outputs, too, are written out of the processor's caches before a call: what stood there before must not come down on the result later.
#pragma once
#include "NpuLink.h"

namespace surface12 {
// The memory of one call: a piece that the NPU can reach, and the call's arguments.
struct NpuSlot {
    uint8_t *data;
    uint64_t at;                // as the NPU sees it, with the session's number
    uint32_t bytes;
    bool busy;
    X1ECdspPackArg args[X1E_CDSP_MAX_ARGS];
    X1ECdspPackLayout form;
    X1ECdspMsg message;

    bool take()
    {
        bool none = false;
        return __atomic_compare_exchange_n(&busy, &none, true, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
    }
    void give() { __atomic_store_n(&busy, false, __ATOMIC_RELEASE); }
};

// BOARD, beside what the parts below want: Gate with lock(), unlock(), wait(event, microseconds, firm) while it is held (false: the thread is to end;
// never when FIRM), wake(event); thread() the number of the calling thread, above 0; spin(microseconds) without sleep; clock() in microseconds; sync(memory, bytes): what the caches hold of it goes out.
template<class Board> struct NpuCalls {
    using Link = NpuLink<Board>;
    static constexpr unsigned places = 64;
    static constexpr uint64_t leaving = 0xabcdabcd;             // comes by itself when a program of the NPU has ended
    enum Program : unsigned { Own = 0, User = 1 };              // whose function it is: the processor's own, or a program's
    enum State : uint8_t { Free, Waiting, Done, Left, Cut };
    struct Place { uint64_t mark; NpuSlot *slot; uint32_t owner; int32_t result; State state; };

    Link &link;
    Board &b;
    typename Board::Gate gate;
    Place place[places]{};
    uint64_t serial = 0, made = 0;
    unsigned late = 0, odd = 0, left = 0;       // answers after nobody waited any more; to no question; calls that nobody waits for now
    int broken = 0;                             // why there are no more calls
    explicit NpuCalls(Link &l) : link(l), b(l.b)
    {
        l.answered = [](void *self, const uint8_t *data, uint32_t n) { static_cast<NpuCalls *>(self)->take(data, n); };
        l.context = this;
    }

    // Anybody, now and then; and those who wait. With the gate held.
    int poll()
    {
        if (!broken && (broken = link.poll())) for (auto &p : place) gate.wake(&p);
        return broken;
    }
    int look() { gate.lock(); const int rc = poll(); gate.unlock(); return rc; }

    // No more calls, for everybody.
    void stop() { gate.lock(); if (!broken) broken = Closed; for (auto &p : place) gate.wake(&p); gate.unlock(); }

    // THREAD: 0, the one that calls; or another number, for a call that must not wait behind one of the same thread that never ends.
    struct Whom { uint32_t client, handle, kinds; Program program; uint32_t owner; int32_t thread = 0; };
    // The call in SLOT, whose arguments are filled in and which is the caller's (take()). LIMIT in milliseconds. PATIENT: for as long as it takes,
    // and it does not turn round for it. FIRM: also in a thread that is to end. Afterwards the slot is free again, or will be when the NPU is done with it.
    // RESULT: the function's own number.
    int make(NpuSlot &s, const Whom &w, unsigned limit, bool patient, bool firm, int32_t &result)
    {
        gate.lock();
        Place *p = nullptr;
        for (auto &q : place) if (q.state == Free) { p = &q; break; }
        if (!p || broken) { const int why = broken ? broken : int(Full); gate.unlock(); s.give(); return why; }
        // The low four bits say whose function it is; the fifth would mean that nobody waits.
        *p = {++serial << 16 | uint64_t(p - place + 1) << 8 | w.program, &s, w.owner, 0, Waiting};
        const uint64_t mark = p->mark;
        gate.unlock();
        // The number of the thread that calls (fastrpc.c: msg->tid). The NPU has a thread of its own for each, and calls with the same number wait for each
        // other there: up to 27.3-0.4.2 all of them had the number 1, and the question for the next wish, which is always open, held up all others.
        int rc = x1e_cdsp_pack_invoke(s.data, s.at, s.bytes, int32_t(w.client), w.thread ? w.thread : Board::thread(), mark, w.handle, w.kinds, s.args, &s.form, &s.message) ? int(Bad) : int(Fine);
        if (!rc) b.sync(s.data, s.form.aligned_size);

        const uint64_t from = b.clock(), most = uint64_t(limit) * 1000;
        gate.lock();
        for (int sent = QcomGlinkAgain; !rc && sent;) {
            if (p->state == Cut) { rc = Closed; break; }
            if (broken) { rc = broken; break; }
            if (!(sent = qcom_glink_send(&link.glink, link.calls, &s.message, sizeof(s.message)))) break;
            if (sent != QcomGlinkAgain) rc = Broken;
            else if (b.clock() - from > (patient ? 5000000 : most)) rc = TooLate;
            else if ((void)poll(), !gate.wait(p, 250, firm)) rc = Closed;
        }
        if (rc) { p->state = Free; gate.unlock(); s.give(); return rc; }
        ++made;
        // For a tenth of a millisecond without sleep; then 50 microseconds, up to a millisecond.
        for (unsigned rest = 50; p->state == Waiting && !broken;) {
            if (patient) { if (!gate.wait(p, 1000000, firm)) rc = Closed; }
            else {
                (void)poll();
                const uint64_t gone = b.clock() - from;
                if (p->state != Waiting || broken) break;
                if (gone > most) rc = TooLate;
                else if (gone < 100) { gate.unlock(); b.spin(2); gate.lock(); }
                else { if (!gate.wait(p, rest, firm)) rc = Closed; rest = rest < 700 ? rest * 3 / 2 : 1000; }
            }
            if (rc) break;
        }
        const State state = p->state;
        if (state == Done) {
            result = p->result;
            p->state = Free;
            gate.unlock();
            // What the caches have fetched meanwhile is older than what the NPU has written.
            b.sync(s.data, s.form.aligned_size);
            x1e_cdsp_unpack_outputs(s.data, &s.form, s.args);
            s.give();
            return Fine;
        }
        if (broken) { p->state = Free; rc = broken; gate.unlock(); s.give(); return rc; }      // nobody is called any more
        p->state = Left;
        ++left;
        gate.unlock();
        return state == Cut ? int(Closed) : rc;
    }
    // Everybody who waits for an answer to OWNER goes home.
    void cut(uint32_t owner)
    {
        gate.lock();
        for (auto &p : place) if (p.state == Waiting && p.owner == owner) { p.state = Cut; gate.wake(&p); }
        gate.unlock();
    }
    // OWNER's program has ended: no answer comes any more.
    void forget(uint32_t owner)
    {
        gate.lock();
        for (auto &p : place) if (p.state == Left && p.owner == owner) { p.state = Free; --left; p.slot->give(); }
        gate.unlock();
    }

private:
    void take(const uint8_t *data, uint32_t n)
    {
        X1ECdspRsp r{};
        if (x1e_cdsp_parse_rsp(data, n, &r)) { ++odd; return; }
        if (r.ctx == leaving) return;
        for (auto &p : place) if (p.state != Free && p.state != Done && p.mark == r.ctx) {
            p.result = r.retval;
            if (p.state == Left) { p.state = Free; --left; ++late; p.slot->give(); }
            else { p.state = Done; gate.wake(&p); }
            return;
        }
        ++odd;
    }
};

// What an NPU can do: words by the numbers of Qualcomm's remote.h (x1e_npu.h, X1E_DSP_*). The first one is not its own to say.
struct NpuAbilities {
    enum : unsigned { Unsigned = 1, Vectors128 = 3, VtcmPage = 4, VtcmCount = 5, Generation = 6, MatrixDepth = 7, MatrixSpatial = 8, Count = 256 };
    uint32_t words[Count];
    template<class Calls> int ask(Calls &calls, NpuSlot &s, int32_t &result)
    {
        uint32_t room = Count - 1;
        if (!s.take()) return InUse;
        s.args[0] = {&room, sizeof(room), 0, 0, 0, 0, 0};
        s.args[1] = {words + 1, room * 4, 0, 0, 0, 0, 0};
        const int rc = calls.make(s, {0, X1E_CDSP_HANDLE_UTILITIES, x1e_cdsp_scalars(0, 0, 1, 1, 0, 0), Calls::Own, 0}, 5000, false, true, result);
        return rc ? rc : result ? int(Refused) : int(Fine);
    }
};
} // namespace surface12
