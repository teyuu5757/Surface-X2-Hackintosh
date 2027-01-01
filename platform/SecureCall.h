// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.3.2. Calls to the secure world, one at a time for the whole kernel, as Linux makes them (qcom_scm-smc.c, read as a specification: one lock
// for all of its drivers) and Guoguang's drivers too.
//
// It deals with one at a time itself. A second one that comes meanwhile is told to wait (2): it was taken, has a number, and goes on when it is
// called again by that. Up to 27.3-0.3.1 nobody here knew that answer. The video unit asked for the first time while the audio processor was being
// loaded; it took "wait" for "no", and the call that was left waiting stopped the audio processor's start as well (measured, 27.3-0.3.1).
#pragma once
#include <stdint.h>

namespace surface6 {
struct SecureCall {
    enum : int64_t { Again = 1, Wait = 2, Busy = -12 };
    static constexpr uint32_t resume = 0x42002402;          // QCOM_SCM_SVC_WAITQ, QCOM_SCM_WAITQ_RESUME
    struct Answer { int64_t x0; uint64_t x1, x2, x3, session; bool fine() const { return !x0 && !x1; } };

    // TURN: 0 while nobody calls (Shared::secure). RAW(function, kinds, a, b, c, d, session) is the instruction. SLEEP(milliseconds).
    template<class Raw, class Sleep>
    static Answer make(unsigned &turn, Raw raw, Sleep sleep, uint32_t function, uint32_t kinds, uint64_t a, uint64_t b, uint64_t c, uint64_t d)
    {
        for (unsigned none = 0; !__atomic_compare_exchange_n(&turn, &none, 1u, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED); none = 0) sleep(1);
        Answer r = whole(raw, function, kinds, a, b, c, d);
        // Told to wait although the turn is ours: whoever is before us came in another way (the firmware's own calls). Five seconds at most.
        for (unsigned i = 0; r.x0 == Wait && i < 1000; ++i) {
            const uint64_t number = r.x2;
            sleep(5);
            r = whole(raw, resume, 1, number, 0, 0, 0);
        }
        for (unsigned i = 0; r.x0 == Busy && i < 20; ++i) {
            sleep(30);
            r = whole(raw, function, kinds, a, b, c, d);
        }
        __atomic_store_n(&turn, 0u, __ATOMIC_RELEASE);
        return r;
    }

private:
    // Interrupted (1): called again until it is done, with the session that it gave.
    template<class Raw> static Answer whole(Raw raw, uint64_t function, uint32_t kinds, uint64_t a, uint64_t b, uint64_t c, uint64_t d)
    {
        Answer r = raw(function, kinds, a, b, c, d, 0);
        for (unsigned i = 0; r.x0 == Again && i < 100000; ++i) r = raw(Again, kinds, a, b, c, d, r.session);
        return r;
    }
};
} // namespace surface6
