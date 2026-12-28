// SPDX-License-Identifier: MIT
// The identity transactions over H4 before the controller goes to the OS. Until
// rc30 a part of ../wifi/Radio.h. The firmware loader is not started.
#pragma once
#include <stdint.h>

namespace surface6 {
// HCI vendor command-complete layout follows MIT native-bt/X1EQcaBt.c.
// Only EDL_GET_VERSION / GET_BOARD_ID. Never download RAM patch or NVM,
// change baud, reset the device, read the device address or infer a board.
struct QcaVersion {
    unsigned ver = 0, id = 0, rom = 0, patch = 0, bid = 0;
    unsigned event = 0, len = 0, code = 0, subcode = 0, why = 0, frames = 0, ibs = 0;
    bool credit = false;

    // Only solicited identity replies are interpreted. Drain complete H4
    // events (including asynchronous notifications) up to a strict deadline.
    // Malformed payloads and command credits are independent: a controller
    // may have no valid board ID but still accept standard HCI commands.
    template<class Port> unsigned query(Port &port, uint8_t sub)
    {
        const uint8_t cmd[] = {1,0,0xfc,1,sub};
        credit = false;
        event = len = code = subcode = why = 0;
        if (!port.send(cmd, sizeof(cmd))) return 1;
        uint8_t buf[258]{};
        unsigned rx = 0;
        const uint64_t start = port.us();
        for (unsigned i = 0; i < 25000 && port.us() - start < 250000; ++i) {
            uint8_t v = 0;
            int n = port.read(v);
            if (n < 0) return 3;
            if (!n) { port.wait(port.us() - start); continue; }
            if (!rx && (v == 0xfc || v == 0xfd || v == 0xfe)) {
                if (++ibs > 6) { why = 1; return 4; }
                if (v == 0xfd) {
                    const uint8_t ack = 0xfc;
                    if (!port.send(&ack,1)) return 1;
                }
                continue;
            }
            if (!rx && v != 4) { why = 1; return 4; }
            buf[rx++] = v;
            if (rx < 3 || rx < 3u + buf[2]) continue;
            rx = 0;
            event = buf[1]; len = buf[2];
            const uint8_t *cc = buf + 3;
            if (++frames > 10) { why = 2; return 4; }
            if (event == 0x0f && len == 4 && !cc[2] && cc[3] == 0xfc && cc[0]) {
                credit = cc[1] != 0;
                code = cc[0];
                why = 3;
                return 6;
            }
            if (event != 0x0e) continue;
            if (len < 3) { why = 5; return 4; }
            if (cc[1] || cc[2] != 0xfc) continue;
            credit = cc[0] != 0;
            if (!credit) { why = 4; return 4; }
            if (len < 4) { why = 5; return 4; }
            code = cc[3];
            if (code) { why = 3; return 6; }
            if (len < 5) { why = 5; return 4; }
            subcode = cc[4];
            if (subcode != sub) { why = 6; return 4; }
            if (sub == 0x19) {
                if (len < 17) { why = 5; return 4; }
                const uint8_t *p = cc + (len >= 18 ? 6 : 5);
                unsigned revision = p[6] | (unsigned(p[7]) << 8);
                if (!revision || revision == 0xffff) { why = 7; return 4; }
                rom = revision;
                patch = p[4] | (unsigned(p[5]) << 8);
            } else {
                if (len < 8) { why = 5; return 4; }
                unsigned board = (unsigned(cc[6]) << 8) | cc[7];
                if (!board || board == 0xffff) { why = 8; return 4; }
                bid = board;
            }
            return 5;
        }
        return 2;
    }
    template<class Port> bool probe(Port &port)
    {
        ver = query(port, 0x19);
        if (ver == 5) id = query(port, 0x23);
        return credit && (ver == 6 || (ver == 5 && id >= 4));
    }
};

struct LocalVersion {
    unsigned tx = 0, rx = 0, result = 0, version = 0, status = 0;
    unsigned features = 0, le = 0, buffers = 0, mtu = 0, packets = 0;
    template<class Port> unsigned request(Port &port, uint8_t op, uint8_t (&buf)[258], unsigned &bytes)
    {
        const uint8_t cmd[] = {1,op,0x10,0};
        if (!port.send(cmd,sizeof(cmd))) return 1;
        if (op == 1) tx = sizeof(cmd);
        const uint64_t start = port.us();
        unsigned skip = 0;
        for (unsigned i = 0; i < 20000 && port.us() - start < 150000; ++i) {
            uint8_t v = 0;
            int n = port.read(v);
            if (n < 0) return 3;
            if (!n) { port.wait(port.us() - start); continue; }
            if (!bytes && v != 4) return 4;
            buf[bytes++] = v;
            if (bytes < 3 || bytes < 3u + buf[2]) continue;
            if (buf[1] != 0x0e) {
                if (++skip > 4) return 4;
                bytes = 0;
                continue;
            }
            if (bytes < 7 || !buf[3] || buf[4] != op || buf[5] != 0x10) return 4;
            if (op == 1) status = buf[6];
            if (buf[6] || bytes != (op == 5 ? 14u : 15u)) return 4;
            return 5;
        }
        return 2;
    }
    template<class Port> void probe(Port &port)
    {
        uint8_t buf[258]{};
        result = request(port,1,buf,rx);
        if (result != 5) return;
        if (!buf[7] || buf[7] == 255) { result = 4; return; }
        version = buf[7];
    }
    template<class Port> void capabilities(Port &port)
    {
        if (result != 5) return;
        uint8_t buf[258]{};
        unsigned bytes = 0;
        features = request(port,3,buf,bytes);
        if (features != 5) return;
        le = (buf[11] >> 6) & 1;
        bytes = 0;
        buffers = request(port,5,buf,bytes);
        if (buffers != 5) return;
        mtu = unsigned(buf[7]) | unsigned(buf[8]) << 8;
        packets = unsigned(buf[10]) | unsigned(buf[11]) << 8;
    }
};
} // namespace surface6
