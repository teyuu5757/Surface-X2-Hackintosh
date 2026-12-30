// SPDX-License-Identifier: BSD-2-Clause-Patent
// What programs ask of the neural engine, on its way to the service that answers it (x1e-aned), and back.
//
// Upstream's tunnel (Guoguang, eb4b443, X1ECdspService.cpp: AneBridgeState and what uses it; BSD-2-Clause-Patent) without IOKit, which is in
// AneDoor.h. Its requests and answers are his (X1ECdspAbi.h). Added here: a request keeps the pictures that it names, looked up as the program that
// asks, until the service is through with it. The service and the NPU reach these pictures and no others.
#pragma once
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-cdsp/X1ECdspAbi.h"
#include "NpuCalls.h"

namespace surface12 {
// BOARD: Gate and clock() as for NpuCalls.h. PICTURES: the type Picture, keep(picture) and give(picture), each once for the other.
template<class Board, class Pictures> struct AneQueue {
    using Picture = typename Pictures::Picture;
    // Filling: belongs to the one who asks, or who cleans up. Left: nobody waits for the answer any more, but the service is still at it.
    enum State : unsigned { Free, Filling, Waiting, Working, Done, Left };
    static constexpr unsigned slots = 32, most = 255, limit = 15000, servers = 4;
    struct Slot {
        State state;
        const void *server;
        unsigned count;                 // of pictures
        X1ECdspAneReq ask;
        X1ECdspAneResp answer;
        uint32_t number[most];
        Picture *picture[most];
    };
    Board &b;
    typename Board::Gate gate;
    Slot slot[slots]{};
    const void *server[servers]{};
    unsigned served = 0;                // services that are here
    uint64_t next = 1, asked = 0, answered = 0, late = 0, lost = 0;
    explicit AneQueue(Board &board) : b(board) {}

    // For a program. A place for its request, or why there is none.
    int take(Slot *&s)
    {
        s = nullptr;
        gate.lock();
        if (served) for (auto &x : slot) if (x.state == Free) {
            x.state = Filling;
            x.server = nullptr;
            x.count = 0;
            __builtin_memset(&x.ask, 0, sizeof(x.ask));
            __builtin_memset(&x.answer, 0, sizeof(x.answer));
            x.ask.reqId = next++;
            s = &x;
            break;
        }
        const int rc = s ? int(Fine) : served ? int(Full) : int(NoWay);
        gate.unlock();
        return rc;
    }
    // The request takes PICTURE over.
    bool name(Slot &s, uint32_t number, Picture *picture)
    {
        if (s.count == most) return false;
        s.number[s.count] = number;
        s.picture[s.count++] = picture;
        return true;
    }
    // Until the answer is there. Then S still belongs to the caller, who gives it back; after anything else it is gone.
    int wait(Slot &s)
    {
        int rc = Fine;
        gate.lock();
        ++asked;
        if (!served) rc = NoWay;
        else {
            s.state = Waiting;
            gate.wake(&server);
            for (const uint64_t from = b.clock(); s.state == Waiting || s.state == Working;) {
                const uint64_t gone = b.clock() - from;
                if (gone > limit * 1000ull) { rc = TooLate; ++late; break; }
                if (!gate.wait(&s, unsigned(limit * 1000ull - gone) + 1, false)) { rc = Closed; break; }
            }
            if (s.state == Done) { rc = s.server == this ? int(Stopped) : int(Fine); s.server = nullptr; }
        }
        const bool still = s.state == Working;
        s.state = still ? Left : Filling;
        if (rc) ++lost; else ++answered;
        gate.unlock();
        if (rc && !still) give(s);
        return rc;
    }
    void give(Slot &s)
    {
        while (s.count) Pictures::give(s.picture[--s.count]);
        gate.lock();
        s.state = Free;
        gate.unlock();
    }

    // For the service, WHO: the next request, waiting for at most MS milliseconds. The first question makes it a server.
    int ask(const void *who, unsigned ms, X1ECdspAneReq &out)
    {
        int rc = Fine;
        gate.lock();
        if (!known(who)) {
            const void **f = nullptr;
            for (auto &x : server) if (!x) { f = &x; break; }
            if (!f) { gate.unlock(); return Full; }
            *f = who;
            ++served;
        }
        for (const uint64_t from = b.clock();;) {
            if (!known(who)) { rc = Closed; break; }
            Slot *first = nullptr;
            for (auto &x : slot) if (x.state == Waiting && (!first || x.ask.reqId < first->ask.reqId)) first = &x;
            if (first) {
                first->state = Working;
                first->server = who;
                out = first->ask;
                break;
            }
            const uint64_t gone = b.clock() - from;
            if (gone >= ms * 1000ull) { rc = TooLate; break; }
            if (!gate.wait(&server, unsigned(ms * 1000ull - gone), false)) { rc = Closed; break; }
        }
        gate.unlock();
        return rc;
    }
    int done(const void *who, const X1ECdspAneResp &answer)
    {
        Slot *left = nullptr;
        int rc = Bad;
        gate.lock();
        for (auto &x : slot) if ((x.state == Working || x.state == Left) && x.server == who && x.ask.reqId == answer.reqId) {
            rc = Fine;
            x.server = nullptr;
            if (x.state == Left) { x.state = Filling; left = &x; }
            else { x.answer = answer; x.state = Done; gate.wake(&x); }
            break;
        }
        gate.unlock();
        if (left) give(*left);
        return rc;
    }
    // The service has ended: nobody waits for it any longer.
    void gone(const void *who)
    {
        gate.lock();
        for (auto &x : server) if (x == who) { x = nullptr; --served; }
        for (auto &x : slot) {
            if (!((x.state == Working || x.state == Left) && x.server == who) && !(x.state == Waiting && !served)) continue;
            if (x.state == Left) { x.state = Filling; gate.unlock(); give(x); gate.lock(); continue; }
            x.server = this;            // for wait(): there is no answer
            x.state = Done;
            gate.wake(&x);
        }
        gate.wake(&server);
        gate.unlock();
    }
    // A picture of a request that a service is working on. The caller gives it back.
    Picture *find(uint32_t number)
    {
        Picture *p = nullptr;
        gate.lock();
        for (auto &x : slot) if (x.state == Working || x.state == Left) for (unsigned i = 0; i < x.count && !p; ++i) if (x.number[i] == number) p = x.picture[i];
        if (p) Pictures::keep(p);
        gate.unlock();
        return p;
    }

private:
    bool known(const void *who) const { for (const auto *x : server) if (x == who) return true; return false; }
};
} // namespace surface12
