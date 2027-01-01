// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// A disk at the other end of a Thunderbolt or USB4 cable, from the link that is up (Usb4Link.h) to its first sectors and back: the tunnel's paths, the
// root port (Usb4Pcie.h), the disk (drivers/storage/NvmeDisk.h, VISIT), and a measurement. It is only read. Nothing is published to the system yet.
//
// The paths are Guoguang's (X1EUsb4Downstream.h, eaa3489), used as they are: one path each way, number 8 in every router, as Thunderbolt has it.
#pragma once
#include "Usb4Link.h"
#include "Usb4Pcie.h"

namespace surface_usb4 {

// WORK() while the tunnel's paths are there.
template<class Board, class Channel, class Work>
__attribute__((noinline)) bool throughTunnel(Board &b, unsigned i, Link<Board> &l, Channel &c, const x1e_usb4::RootInfo &root, Work work)
{
    using namespace x1e_usb4;
    b.mark("paths");
    uint8_t down = 0, cap = 0;
    for (uint8_t k = 1; k <= root.maxAdapter && k < 64 && !down; ++k) if (root.adapters[k].type == kAdpTypePcieDown) down = k;
    if (down) cap = findAdapterCapability(c, 0, down, root.adapters[down].firstCapability, kAdpCapPcie, l.patience);
    uint32_t ours = 0, line = 0;
    const char *why = "no PCIe in the device";
    bool good = l.far.pcieUpPort && l.far.pcieUpCap && down && cap;
    l.none = !good;
    if (good) {
        good = c.readConfig(ConfigRead{0, 4, 1, down, 0, Space::Adapter}, &ours, l.patience) && c.readConfig(ConfigRead{0, 4, 1, l.lane[0], 0, Space::Adapter}, &line, l.patience);
        const auto all = [](uint32_t w) { return uint16_t(w >> 20 & 0x3ff); };
        const auto taken = [](uint32_t w) { return uint16_t(w & 0x3ff); };
        good = good && enablePcieTunnelPaths(c, down, cap, l.lane[0], all(ours), taken(ours), all(line), taken(line), l.far, &why);
    }
    b.say("usb4 port=%u paths made=%u step=%s ours=%u(%x) buffers=%08x,%08x\n", i, good, why, down, cap, ours, line);
    const bool did = good && work();
    b.mark("paths off");
    if (down && cap && l.far.pcieUpPort) disablePcieTunnelPaths(c, down, cap, l.lane[0], l.far, true, l.patience);
    return did;
}

// WORK(port) with a disk behind the root port, whose registers have an address and whose configuration space is in the window. ASKED(): it did not work,
// and is still as it was; true: once more from the beginning.
template<class Board, class Wire, class Reach, class Work, class Asked>
__attribute__((noinline)) bool withDisk(Board &b, unsigned i, RootPort<Wire, Reach> &port, bool &none, Work work, Asked asked)
{
    for (;;) {
        uint64_t from = b.now();
        bool good = port.start();
        b.say("usb4 port=%u pcie %s value=%08x id=%08x link=%02x errors=%x us=%llu\n", i, port.step, port.value, port.id, port.state & 255, port.errors, (unsigned long long)(b.now() - from));
        if (good) {
            from = b.now();
            good = port.scan();
            none = !good && port.linked() && !port.disk.found;
            const auto &d = port.disk;
            b.say("usb4 port=%u behind it: bridges=%u others=%u %s us=%llu\n", i, port.bridges, port.others, good ? "and a disk" : port.step, (unsigned long long)(b.now() - from));
            if (d.found) b.say("usb4 port=%u disk %u:%u.0 id=%04x:%04x at=%llx link=gen%u x%u\n", i, d.bus, d.device, d.id & 0xffff, d.id >> 16, (unsigned long long)d.bar, d.link & 15, d.link >> 4 & 63);
            good = good && work(port);
        }
        const bool again = !good && asked();
        port.stop();
        if (!again) return good;
    }
}

// How fast it reads in order, and whether the same sectors come out the same twice. What is in them is neither kept nor told.
template<class Reader> struct Reading {
    static constexpr unsigned chunks = 512;             // of 128 KiB, whose sums are kept
    uint32_t sum[chunks];
    unsigned why = 0, differ = 0;
    uint64_t us = 0, bytes = 0;
    static uint32_t add(const uint8_t *p, unsigned n)
    {
        uint64_t a = 1, b = 0;
        for (unsigned i = 0; i + 8 <= n; i += 8) { uint64_t w; __builtin_memcpy(&w, p + i, 8); a += w; b += a; }
        return uint32_t(a ^ a >> 32) * 2654435761u ^ uint32_t(b ^ b >> 32);
    }
    // N chunks from sector 0 on. AGAIN: compares with the sums of the last time.
    template<class IO> bool run(IO &io, Reader &r, unsigned n, bool sums, bool again)
    {
        const unsigned size = r.roomOf(0), each = size / r.sectorBytes;
        if (uint64_t(n) * each > r.sectors) n = unsigned(r.sectors / each);
        if (sums && n > chunks) n = chunks;
        static_assert(sizeof(sum[0]) * chunks <= 4096, "a small one");
        unsigned sent = 0, done = 0, holds[Reader::lanes]{};
        const uint64_t from = io.now();
        while (done < n) {
            for (unsigned i = 0; i < io.big && sent < n; ++i) if (!(busy >> i & 1)) {
                if ((why = r.begin(i, Reader::Read, uint64_t(sent) * each, each))) return end(io, r);
                busy |= 1ull << i;
                holds[i] = sent++;
            }
            unsigned i = 0, rc = 0;
            if (!r.next(i, rc)) { io.pause(10); continue; }
            busy &= ~(1ull << i);
            if ((why = rc)) return end(io, r);
            ++done;
            if (!sums) continue;
            const uint32_t v = add(static_cast<const uint8_t *>(io.buffer) + r.dataOf(i), size);
            if (again) differ += sum[holds[i]] != v; else sum[holds[i]] = v;
        }
        us = io.now() - from;
        bytes = uint64_t(n) * size;
        return !differ;
    }
private:
    uint64_t busy = 0;
    // What is still under way comes back first.
    template<class IO> bool end(IO &io, Reader &r) { for (unsigned i = 0, rc = 0; r.under; ) if (!r.next(i, rc)) io.pause(100); busy = 0; return false; }
};
} // namespace surface_usb4
