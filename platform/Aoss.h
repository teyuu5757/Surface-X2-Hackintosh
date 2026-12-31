// SPDX-License-Identifier: MIT
// 27.3-0.0.3. One text message to the always-on processor. The protocol is
// Guoguang's QcomQmp.c (eaa3489, BSD-2-Clause-Patent), unchanged. The message RAM
// is at the same place as on his X1E; the doorbell is not: glymur.dtsi, which
// mahua.dtsi (this chip) leaves as it is, has the IPCC at 0x03e04000. Its register
// and the numbers of the clients are those of Linux's qcom-ipcc.c and qcom-ipcc.h.
// No interrupt is enabled: the answer is looked for.
//
// There is one box for the whole kernel, so one driver at a time (27.3-0.9.54). The GPU, the sound and the NPU all write to it 1.6 seconds after the
// start; with the NPU so early, one of them found the box full and did without (measured: the NPU did not start).
#pragma once
#include <IOKit/IOLib.h>
#include "Window.h"
extern "C" {
#include "../third_party/snapdragon-hackintosh/stage1-kc/native-display/QcomQmp.c"
}
#undef MAGIC
#undef UP

namespace surface6 {
struct Aoss {
    static constexpr uint64_t memory = 0x0c300000, doorbell = 0x03e04000;
    static constexpr unsigned bytes = 0x400, sendID = 0x0c;
    static constexpr unsigned always = 0, qmpSignal = 0;    // IPCC_CLIENT_AOP, IPCC_MPROC_SIGNAL_GLINK_QMP
    enum Why : unsigned { Sent, NoMap, NoDescriptor, NoLink, Refused, NotTaken, NoTurn };
    unsigned steps = 0;                                     // of 2 ms, until the end
    int reached = 0;                                        // the state of the link then

    // TURN: 0 while nobody writes (Shared::always). Whoever has it is done after three seconds at the latest.
    __attribute__((noinline)) unsigned send(const char *text, unsigned &turn)
    {
        for (unsigned none = 0, waited = 0; !__atomic_compare_exchange_n(&turn, &none, 1u, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED); none = 0) {
            if (++waited == 10000) return NoTurn;
            IOSleep(1);
        }
        Window ram{}, bell{};
        unsigned why = NoMap;
        if (ram.open(memory, bytes, true) && bell.open(doorbell, 0x1000, true)) why = talk(ram, bell, text);
        bell.close();
        ram.close();
        __atomic_store_n(&turn, 0u, __ATOMIC_RELEASE);
        return why;
    }
private:
    static void ring(void *bell) { static_cast<Window *>(bell)->set(sendID, always << 16 | qmpSignal); }
    unsigned talk(Window &ram, Window &bell, const char *text)
    {
        QcomQmp q;
        qcom_qmp_init(&q, reinterpret_cast<volatile uint32_t *>(ram.data), bytes, ring, &bell);
        // Linux gives the processor a second for each step.
        for (steps = 0; (reached = qcom_qmp_step(&q)) != QcomQmpOpen; ++steps) {
            if (reached < 0) return NoDescriptor;
            if (steps == 1000) return NoLink;
            IOSleep(2);
        }
        if (qcom_qmp_send(&q, text) != QcomQmpSending) return Refused;
        for (const unsigned from = steps; (reached = qcom_qmp_step(&q)) != QcomQmpOpen; ++steps) {
            if (steps - from == 500) { qcom_qmp_abandon(&q); return NotTaken; }
            IOSleep(2);
        }
        return Sent;
    }
};
} // namespace surface6
