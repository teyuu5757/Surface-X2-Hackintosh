// SPDX-License-Identifier: BSD-2-Clause-Patent
// 27.3-0.1.9. The sensors of the Surface are read by a part of the audio processor, and that asks the host for its files first: which sensors
// there are, how they are wired, and a place to keep what it has worked out. This is the host's side: the calls of FastRPC, and the loop in
// which the other side asks (its "listener"). Messages and file methods are Guoguang's X1EFastRpcCore.c (eaa3489, BSD-2-Clause-Patent),
// unchanged; the order is that of his X1EFastRpcStd.h.
//
// Not as on his X1E, all from Linux's fastrpc.c for "qcom,kaanapali-fastrpc", which glymur.dtsi names for this chip: the number of the stream
// stands in bit 56 of an address, not in 32, and a request's own number begins at bit 8, not at 4.
#pragma once
extern "C" {
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/X1EFastRpcCore.h"
}

namespace surface8 {
template<class Link, class Stream, class Memory> struct SensorHost {
    enum Why : int { Fine = 0, NoChannel = -801, NoWay = -802, TooLate = -803, Broken = -804, Refused = -805 };
    static constexpr uint32_t at = 0x10000000;                          // where the other side finds the memory
    static constexpr uint64_t from = 3ull << 56 | at;                   // by stream 3 of its FastRPC: 0x1003 and 0x1063
    static constexpr uint32_t inside = 16384, outside = 65536;          // the most that one of its questions, one of our answers may have
    static constexpr int32_t client = 1;

    Link &link;
    const X1EAppsStdOps &files;
    Memory memory;
    explicit SensorHost(Link &l, const X1EAppsStdOps &f, Memory m) : link(l), files(f), memory(m) {}

    QcomGlinkChannel *channel = nullptr;
    uint8_t storage[8 * 512]{}, question[inside]{}, answer[outside]{};
    X1EFrpcLayout layout{};
    uint64_t number = 0, waiting = 0;
    int32_t result = 0;
    uint32_t next[4]{}, last[4] = {0, ~0u, 0, inside}, asked = 0, serial = 0;
    bool listening = false;
    int why = 0;

    // The memory: at least 256 KiB, mapped for streams 0x1003 and 0x1063 at AT.
    int open()
    {
        const QcomGlinkClient c{[](void *, QcomGlinkChannel *, int) {}, [](void *self, QcomGlinkChannel *, const uint8_t *data, uint32_t n) {
                                    auto &h = *static_cast<SensorHost *>(self);
                                    X1EFrpcRsp r{};
                                    if (x1e_frpc_parse_rsp(data, n, &r) || r.ctx != h.waiting) return;
                                    h.result = r.retval;
                                    h.waiting = 0;
                                }};
        // Again after a refusal: right after its start the processor knows nothing of its sensor part yet (27.3-0.1.10, result 0x80000410).
        if (!channel) channel = qcom_glink_channel(&link.glink, "fastrpcglink-apps-dsp", 512, 8, storage, &c, this, 0);
        if (!channel) return why = NoChannel;
        for (unsigned i = 0; i < 2000 && !channel->up; ++i) { if (link.poll()) return why = Broken; link.b.pause(1000); }
        if (!channel->up) return why = NoChannel;

        int32_t who = client;
        X1EFrpcArg attach[1] = {{&who, sizeof(who)}};
        if (call(0, X1E_FRPC_HANDLE_INIT, x1e_frpc_scalars(X1E_FRPC_RMID_INIT_ATTACH, 1, 0), attach)) return why;
        // Its listener has to be made there first, and is then handle 3.
        char name[] = "adsp_default_listener", said[128] = {};
        uint32_t in[2] = {sizeof(name), sizeof(said)}, out[2] = {}, none = 0;
        X1EFrpcArg make[4] = {{in, sizeof(in)}, {name, sizeof(name)}, {out, sizeof(out)}, {said, sizeof(said)}};
        if (call(client, X1E_FRPC_HANDLE_REMOTECTL, x1e_frpc_scalars(0, 2, 2), make)) return why;
        if (!out[1]) {
            if (call(client, out[0], x1e_frpc_scalars(0, 0, 0), nullptr)) return why;
            uint32_t end[2] = {out[0], sizeof(said)};
            X1EFrpcArg close[3] = {{end, sizeof(end)}, {&none, sizeof(none)}, {said, sizeof(said)}};
            (void)call(client, X1E_FRPC_HANDLE_REMOTECTL, x1e_frpc_scalars(1, 1, 2), close);
        }
        if (call(client, X1E_FRPC_HANDLE_LISTENER, x1e_frpc_scalars(X1E_FRPC_LISTENER_INIT2, 0, 0), nullptr)) return why;
        listening = true;
        return why = ask();
    }
    // Again and again, together with the link's poll: one question of the other side answered, if there is one.
    int step()
    {
        if (!listening || waiting) return why;
        if (result) { listening = false; return why = Refused; }
        X1EFrpcArg a[4];
        arguments(a);
        x1e_frpc_unpack_outputs(const_cast<const uint8_t *>(memory.data), &layout, a);
        ++asked;
        uint32_t n = 0;
        last[1] = next[3] > inside ? uint32_t(X1E_FRPC_AEE_ENOMEMORY)
                                   : x1e_frpc_dispatch_reverse(&files, next[1], next[2], question, next[3], answer, outside, &n);
        last[0] = next[0];
        last[2] = last[1] ? 0 : n;      // nothing comes with a refusal
        return why = ask();
    }

private:
    void arguments(X1EFrpcArg *a)
    {
        a[0] = {last, sizeof(last)};
        a[1] = {answer, last[2]};
        a[2] = {next, sizeof(next)};
        a[3] = {question, inside};
    }
    int ask()
    {
        X1EFrpcArg a[4];
        arguments(a);
        return send(client, X1E_FRPC_HANDLE_LISTENER, x1e_frpc_scalars(X1E_FRPC_LISTENER_NEXT2, 2, 2), a);
    }
    int send(int32_t who, uint32_t handle, uint32_t scalars, const X1EFrpcArg *a)
    {
        X1EFrpcMsg m{};
        if (++serial == 0) serial = 1;
        waiting = uint64_t(serial) << 16 | 1 << 8 | X1E_FRPC_PD_SENSORS;
        if (x1e_frpc_pack_invoke(const_cast<uint8_t *>(memory.data), from, memory.bytes, who, 1001, waiting, handle, scalars, a, &layout, &m)) return NoWay;
        __asm__ volatile("dsb sy" ::: "memory");
        for (unsigned i = 0; i < 400; ++i) {
            const int rc = qcom_glink_send(&link.glink, channel, &m, sizeof(m));
            if (!rc) return Fine;
            if (rc != QcomGlinkAgain) return Broken;
            link.b.pause(250);
            if (link.poll()) return Broken;
        }
        return TooLate;
    }
    int call(int32_t who, uint32_t handle, uint32_t scalars, const X1EFrpcArg *a)
    {
        if ((why = send(who, handle, scalars, a))) return why;
        for (unsigned i = 0; waiting; ++i) {
            if (i > 12000) { waiting = 0; return why = TooLate; }
            link.b.pause(250);
            if (link.poll()) return why = Broken;
        }
        if (result) return why = Refused;
        if (a) x1e_frpc_unpack_outputs(const_cast<const uint8_t *>(memory.data), &layout, a);
        return why = Fine;
    }
};
} // namespace surface8
