// SPDX-License-Identifier: MIT
// X2 PCIe4 read-only endpoint survey and H4 identity transactions.
// Neither the Wi-Fi data path nor the Bluetooth firmware loader is started.
#pragma once
#include <stdint.h>
#include "WifiRange.h"
namespace surface6 {
struct Wifi {
    unsigned stage = 0, gdsc = 0, clocks = 0, lnk = 0, mapped = 0, match = 0, command = 0, pm = 4;
    unsigned cfg = 0, confirm = 0, enabled = 0, config = 0, msi = 0, vectors = 0, bar = 0;
    unsigned route = 0, bases = 0, identity = 0, klass = 0, buses = 0, cap = 0;
    unsigned header = 0, ltssm = 0, reject = 0, slot = 0, barSlot = 0, aperture = 0;
    static constexpr uint64_t ecam = 0x780000000ULL, dbi = 0x78000000;
    template<class W> static uint64_t base(W &w, unsigned off)
    {
        return w.get(off) | (uint64_t(w.get(off+4)) << 32);
    }
    // PCIe4 is votable on Glymur. GDSCR[0] reflects one vote. Hardware
    // sequencer completion is in CFG_GDSCR, a separate status register.
    static bool awake(unsigned power, unsigned status)
    {
        return power != UINT32_MAX && (power >> 31) && status != UINT32_MAX &&
               (status & 0x18000) == 0x10000;
    }
    template<class W> static unsigned capability(W &w, unsigned type)
    {
        if (!(w.get(4) & (1u << 20))) return 0;
        unsigned pos = w.get(0x34) & 255;
        uint64_t seen = 0;
        while (pos >= 0x40 && pos <= 0xfc && !(pos & 3) && !(seen & (1ull << (pos >> 2)))) {
            seen |= 1ull << (pos >> 2);
            unsigned h = w.get(pos);
            if ((h & 255) == type) return pos;
            pos = (h >> 8) & 255;
        }
        return 0;
    }
    template<class W> void read(W &gcc, W &cfgClock, W &root, W &atu, W &ep,
                                W *parf = nullptr, unsigned pci = 0, unsigned fabric = 0)
    {
        stage = 1;
        if (!gcc.open(0x188000,4096) || !cfgClock.open(0x1ba000,4096)) return;
        stage = 2;
        gdsc = gcc.get(4);
        cfg = gcc.get(8);
        if (!awake(gdsc, cfg)) return;
        stage = 3;
        unsigned status[] = {gcc.get(0x20),gcc.get(0x30),gcc.get(0x40),gcc.get(0x50),cfgClock.get(0x4fc)};
        for (unsigned i = 0; i < 5; ++i)
            if (!(status[i] >> 31)) clocks |= 1u << i;
        confirm = gcc.get(8);
        if (clocks != 31 || !awake(gcc.get(4),confirm)) return;
        stage = 4;
        const bool proof = (pci & 0x8ff) == 0x804 && (fabric & 31) == 31;
        route = 1;
        if (parf) {
            if (!parf->open(0x1bf0000,4096)) { reject=1; return; }
            const uint64_t d = base(*parf,0x350), e = base(*parf,0x380), a = base(*parf,0x634);
            ltssm = (parf->get(0x1b0) >> 8) & 1;
            bases = (d == dbi) | ((d == ecam)<<1) | ((e == dbi)<<2) | ((e == ecam)<<3) |
                    ((a == dbi+4096)<<4) | ((a == ecam+4096)<<5);
            // Windows firmware can leave a 64-bit ECAM aperture instead of
            // the low DBI + CFG0 windows in the Linux board description.
            if (d == ecam && e == ecam && proof) route = 2;
            else if (d != dbi && !(d == 0 && parf->get(0x168) == dbi)) {
                route=0; reject=2; return;
            }
            if (!awake(gcc.get(4),gcc.get(8))) { reject=3; return; }
        }
        if (!root.open(route==2 ? ecam : dbi,4096)) { reject=4; return; }
        identity = root.get(0);
        klass = root.get(8) >> 16;
        header = (root.get(12)>>16) & 127;
        buses = root.get(0x18) & 0xffffff;
        cap = capability(root, 0x10);
        if (cap && cap <= 0xec) lnk = root.get(cap + 0x10) >> 16;
        if (parf && (!proof || (identity & 0xffff) != 0x17cb || header != 1)) { reject=5; return; }
        if (klass != 0x0604 && !(proof && header == 1 && klass == 0x0600)) { reject=6; return; }
        if (((buses >> 8)&255) != 1 || (parf && (!(buses >> 16) || (buses & 255)))) { reject=7; return; }
        if (!cap || cap > 0xec) { reject=8; return; }
        stage = 5;
        if ((lnk & 0x2800) != 0x2000 || !(lnk & 0x3f0) || !(lnk & 15)) { reject=9; return; }
        stage = 6;
        uint64_t address = 0;
        if (route == 2) {
            if (!ltssm || base(*parf,0x380) != ecam || base(*parf,0x350) != ecam) { reject=10; return; }
            address = ecam + 0x100000; // MCFG segment 4, bus 1, slot 0, function 0.
            mapped = 1;
        } else {
            if ((parf && !(bases & 16)) || !atu.open(dbi+4096,4096)) { reject=11; return; }
            for (unsigned i = 0; i < 4; ++i) {
                const unsigned o = i * 0x200;
                if (!(atu.get(o + 4) >> 31)) continue;
                enabled |= 1u << i;
                if ((atu.get(o) & 31) != 4) continue;
                config |= 1u << i;
                const uint64_t start = base(atu,o+8);
                // Require an aligned, complete page, not just a type match.
                if ((start == 0x78005000 || start == 0x78100000) &&
                    atu.get(o+16) >= start+4095 && base(atu,o+20)==0x01000000) {
                    address = start;
                    slot = i+1;
                    ++mapped;
                }
            }
        }
        if (mapped != 1) { reject=12; return; }
        if (!awake(gcc.get(4),gcc.get(8)) || (root.get(cap+0x10)>>16) != lnk ||
            root.get(0) != identity || (root.get(0x18)&0xffffff) != buses) { reject=13; return; }
        stage = 7;
        if (!ep.open(address,4096) || ep.get(0) != 0x110717cb || ep.get(8) >> 24 != 2) { reject=14; return; }
        stage = 8;
        match = 1;
        command = ep.get(4) & 7;
        unsigned power = capability(ep,1);
        if (power && power <= 0xf8) pm = ep.get(power + 4) & 3;
        unsigned m = capability(ep,5);
        if (m) {
            unsigned flags = ep.get(m) >> 16;
            msi = 1 | ((flags & 1) << 1) | ((flags >> 5) & 4);
            vectors = 1u << ((flags >> 1) & 7);
        }
        unsigned b = ep.get(0x10);
        if (b && b != UINT32_MAX && !(b & 1)) {
            bar = 1 | (b & 4 ? 2 : 0);
            aperture = M6WifiSlot(b,ep.get(0x14));
            if ((b & 7)==4 && !ep.get(0x14) && b >= 0x78200000 && b < 0x7a000000 && !(b & 0x1ffff0))
                barSlot = (b-0x78000000) >> 21;
            if ((b & ~15u) || ((b & 4) && ep.get(0x14))) bar |= 4;
        }
    }
};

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
