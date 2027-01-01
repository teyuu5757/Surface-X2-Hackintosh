// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Bluetooth Core, Vol 4, Part E. Only before handing this UART to the OS.
// A passive, controller-timed LE receive check. Keep counts, never peers.
#pragma once
#include "BluetoothIdentity.h"

namespace surface6 {
struct Bluetooth {
    unsigned address = 0, step = 0, result = 0, advertisements = 0, stopped = 0, reset = 0;
    uint8_t local[6]{};

    static bool eligible(const QcaVersion &q, const LocalVersion &v)
    {
        return q.ver == 5 && q.credit && q.rom == 0x200 && q.patch && q.patch != 0xffff &&
               (q.id == 5 || (q.id == 4 && q.why == 8)) &&
               v.result == 5 && v.version >= 9 && v.features == 5 && v.le &&
               v.buffers == 5 && v.mtu && v.mtu <= 2043 && v.packets;
    }

    static unsigned count(const uint8_t *p, unsigned n)
    {
        // Extended Advertising Report. Validate all lengths before counting.
        if (n < 2 || p[0] != 13 || !p[1] || p[1] > 10) return 0;
        unsigned pos = 2;
        for (unsigned i = 0; i < p[1]; ++i) {
            if (n - pos < 24 || p[pos+23] > n - pos - 24) return 0;
            pos += 24 + p[pos+23];
        }
        return pos == n ? p[1] : 0;
    }

    // Zero denotes a completed command. 1..255 are controller statuses.
    // Preserve partial events across the scan deadline and the disable CC.
    uint8_t frame[258]{};
    unsigned used = 0;
    template<class Port> unsigned receive(Port &p, unsigned op, unsigned timeout)
    {
        const auto start = p.us();
        for (unsigned i = 0; i < 80000 && p.us() - start < timeout; ++i) {
            uint8_t val = 0;
            int n = p.read(val);
            if (n < 0) return 258;
            if (!n) { p.wait(p.us()-start); continue; }
            if (!used && (val == 0xfc || val == 0xfe)) continue;
            if (!used && val == 0xfd) {
                const uint8_t ack = 0xfc;
                if (!p.send(&ack,1)) return 256;
                continue;
            }
            if (!used && val != 4) return 259;
            frame[used++] = val;
            if (used < 3 || used < 3u + frame[2]) continue;
            used = 0;
            if (frame[1] == 0x3e) {
                advertisements += count(frame+3,frame[2]);
                if (!op && frame[2] == 1 && frame[3] == 0x11) return 0;
            }
            if (!op || frame[1] != 14 || frame[2] < 4 ||
                unsigned(frame[4] | frame[5]<<8) != op) continue;
            if (!frame[3]) return 260;
            if (frame[6]) return frame[6];
            if (op == 0x1009) {
                if (frame[2] != 10) return 259;
                unsigned bits = 0, all = 255;
                for (unsigned j = 0; j < 6; ++j) {
                    bits |= frame[j+7]; all &= frame[j+7];
                    local[5-j] = frame[j+7];
                }
                address = bits && all != 255 ? 1 : 2;
            } else if (frame[2] != 4) return 259;
            return 0;
        }
        return op ? 257 : 0;
    }
    template<class Port, unsigned N> unsigned command(Port &p, const uint8_t (&cmd)[N])
    {
        if (N < 4 || cmd[3]+4u != N || !p.send(cmd,N)) return 256;
        return receive(p,cmd[1] | cmd[2]<<8,250000);
    }
    template<class Port> bool prepare(Port &p)
    {
        const uint8_t addr[] = {1,9,16,0};
        // LE Meta Event plus command and hardware events, extended reports + timeout.
        const uint8_t events[] = {1,1,12,8,255,255,255,255,255,31,0,32};
        const uint8_t le[] = {1,1,32,8,0,16,1,0,0,0,0,0};
        // Public address, accept all, LE 1M, passive, 30 ms interval / 20 ms window.
        const uint8_t params[] = {1,0x41,32,8,0,0,1,0,48,0,32,0};
        const uint8_t on[] = {1,0x42,32,6,1,1,150,0,0,0};
        const uint8_t off[] = {1,0x42,32,6,0,0,0,0,0,0};
        const uint8_t defaults[] = {1,3,12,0};
        step = 1;
        result = command(p,addr);
        if (result || address != 1) return false;
        step = 2;
        result = command(p,events);
        if (!result) { step = 3; result = command(p,le); }
        if (!result) { step = 4; result = command(p,params); }
        if (!result) {
            step = 5;
            result = command(p,on);
            if (!result) { step = 6; result = receive(p,0,1700000); }
            stopped = 1 + command(p,off);
        }
        // Release the extended-command mode before a legacy host opens H4.
        // Standard HCI Reset only, no power cycle, EDL write or RAM patch.
        reset = 1 + command(p,defaults);
        return reset == 1;
    }
};
} // namespace surface6
