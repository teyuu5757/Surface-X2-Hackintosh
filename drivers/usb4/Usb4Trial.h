// SPDX-License-Identifier: MIT
// The first steps of USB4 on the Surface, when somebody asks for them (SurfaceUSB4.cpp), and never else:
//   look()     what clocks, switches, pads and ports say. Only reads, and neither a router nor a PHY without power
//   plugs()    talks to the processor that knows what is plugged in (PlugLink.h)
//   attempt()  starts the router of one port with its program, asks it for its configuration through its own ring in the memory, and puts
//              everything back as USB 3 had it. Only with nothing plugged into the port
//   link()     the same with a USB4 or Thunderbolt 3 device in the port, up to the device and what it says of itself (Usb4Link.h); no tunnel
//   tunnel()   and from there to a disk behind it (Usb4Disk.h), which is only read
//
// No interrupt is used: no driver of this machine has ever had a shared one. The ring is looked at, as upstream does it (X1EUsb4NhiRuntime.h).
// The router's accesses to the memory go through the SMMU at 0x15000000 (stream 0x1440 or 0x1600 in the ACPI tables), into a table of our own
// that has nothing but the ring. That SMMU has no second stage of the firmware in the way (platform/smmu/AppsStream.h, as for the audio
// processor), unlike the PCIe one, where the internal disk needed its own (drivers/storage/NvmeStream.h) and a tunnelled one will too. If the
// firmware has an entry for the stream already, look() shows it and attempt() stops: route() does not take what somebody has.
//
// The clocks need the supply CX at "nominal". Nobody here asks for it: both USB 3 controllers need the same (glymur.dtsi) and run by the
// firmware's request. That is inferred.
//
// BOARD: as platform/HardBoard.h; and mark(text), which is on the disk before it returns, SUM(bytes, count, out): SHA-256.
#pragma once
#include "PlugLink.h"
#include "Usb4Disk.h"
#include "Usb4Link.h"
#include "Usb4Router.h"
#include "../../platform/smmu/AppsStream.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-usb4/X1EUsb4NhiRuntime.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-usb4/X1EUsb4Root.h"
extern "C" {
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/QcomSmem.h"
}

namespace surface_usb4 {

template<class Board> struct Bus {
    using Place = typename Board::Place;
    // The window for both PHYs begins at 0x00fd4000 and has the block beside them too.
    static constexpr uint64_t phys = 0x00fd4000;
    static constexpr uint32_t rings = 0x1000, buffer = x1e_usb4::kRing0BufSize, ringBytes = (rings + 2 * x1e_usb4::kRing0Depth * buffer + 4095) & ~4095u;
    static constexpr uint64_t window = 0x20000000;          // where the router sees them: it wants them below 4 GiB
    Board &b;
    const unsigned index;
    const Port &p;
    typename Board::Memory memory{};
    Bus(Board &board, unsigned i) : b(board), index(i), p(port[i]) {}

    Place router() const { return index ? Board::Router1 : Board::Router0; }
    uint32_t gccRd(uint32_t at) { return b.get(Board::Gcc, at); }
    void gccWr(uint32_t at, uint32_t v) { b.set(Board::Gcc, at, v); }
    uint32_t tcsrRd(uint32_t at) { return b.get(Board::Tcsr, at); }
    void tcsrWr(uint32_t at, uint32_t v) { b.set(Board::Tcsr, at, v); }
    uint32_t tlmmRd(uint32_t at) { return b.get(Board::Tlmm, at); }
    void tlmmWr(uint32_t at, uint32_t v) { b.set(Board::Tlmm, at, v); }
    uint32_t rtrRd(uint32_t at) { return b.get(router(), at); }
    void rtrWr(uint32_t at, uint32_t v) { b.set(router(), at, v); }
    uint32_t phyRd(uint32_t at) { return b.get(Board::UsbPhy, uint32_t(p.phy - phys) + at); }
    void phyWr(uint32_t at, uint32_t v) { b.set(Board::UsbPhy, uint32_t(p.phy - phys) + at, v); }
    void auxWr(unsigned which, uint32_t at, uint32_t v) { if (which) b.set(Board::UsbAux, at, v); else b.set(Board::UsbPhy, uint32_t(p.aux - phys) + at, v); }
    void udelay(unsigned us) { b.pause(us); }
    void mark(const char *what) { b.mark(what); }

    uint32_t nhiRd(uint32_t at) { return rtrRd(nhi + at); }
    void nhiWr(uint32_t at, uint32_t v) { rtrWr(nhi + at, v); }
    uint8_t *place(uint32_t at) { return const_cast<uint8_t *>(memory.data) + at; }
    x1e_usb4::ControlDescriptor *txDesc(uint32_t i) { return reinterpret_cast<x1e_usb4::ControlDescriptor *>(place(16 * i)); }
    x1e_usb4::ControlDescriptor *rxDesc(uint32_t i) { return reinterpret_cast<x1e_usb4::ControlDescriptor *>(place(rings / 2 + 16 * i)); }
    uint8_t *txBuf(uint32_t i) { return place(rings + buffer * i); }
    uint8_t *rxBuf(uint32_t i) { uint8_t *at = place(rings + buffer * (x1e_usb4::kRing0Depth + i)); last = at; return at; }
    // The adapter in the address of the answer that was read last (Usb4Link.h, Ear). Its buffer is the router's again, but not written before the ring is round.
    const uint8_t *last = nullptr;
    unsigned origin() const { return last ? x1e_usb4::readBE(last + 8) >> 19 & 63 : 0; }
    uint64_t txRingIova() { return window; }
    uint64_t rxRingIova() { return window + rings / 2; }
    uint64_t txBufIova(uint32_t i) { return window + rings + buffer * i; }
    uint64_t rxBufIova(uint32_t i) { return window + rings + buffer * (x1e_usb4::kRing0Depth + i); }
    // The board's memory is past the caches: only the order counts.
    void cleanCache(const void *, size_t) { __asm__ volatile("dsb sy" ::: "memory"); }
    void invCache(const void *, size_t) { __asm__ volatile("dsb sy" ::: "memory"); }
};

// Of about 16 KiB: not for the stack of a kernel thread.
template<class Board> struct Trial {
    using Question = typename Link<Board>::Question;
    struct Registers {
        Board &b;
        uint32_t get(unsigned at) const { return b.get(Board::Smmu, at); }
        void set(unsigned at, uint32_t v) const { b.set(Board::Smmu, at, v); }
        void pause(unsigned us) const { b.pause(us); }
        void barrier() const { __asm__ volatile("dsb sy" ::: "memory"); }
    };
    using Stream = surface6::AppsStream<Registers>;
    static constexpr unsigned tablePages = 4, questions = 2000, soccp = 19;
    static constexpr uint32_t arena = 2 * 16384;            // the ring and the tables, each in whole pages of 16 KiB

    Board &b;
    Registers registers{b};
    Bus<Board> bus[ports] = {{b, 0}, {b, 1}};
    Router<Bus<Board>> router[ports] = {{bus[0], 0}, {bus[1], 1}};
    typename Board::Memory ring{}, tables{};
    PlugLink<Board> plugged_{b};
    Link<Board> link_{b};
    bool talking = false;
    unsigned hands[ports]{};                                // who has a port's PHY: the plugs' follower or a router, never both
    x1e_usb4::RootInfo root{};
    uint32_t head[9]{};
    unsigned wrong = 0;
    explicit Trial(Board &board) : b(board) {}

    bool powered(uint32_t gdscr) { const uint32_t v = b.get(Board::Gcc, gdscr); return v != UINT32_MAX && v >> 31; }
    // As the USB 3 controller of the port has it: a bit for each side, or -1 when it cannot be asked.
    int plugged(unsigned i, bool tell = true)
    {
        if (!powered(port[i].usb30Gdscr)) return -1;
        const auto usb = i ? Board::Usb1 : Board::Usb0;
        const uint32_t first = b.get(usb, 0), count = b.get(usb, 4) >> 24;
        if (first == UINT32_MAX || (first & 255) < 0x20 || !count || count > 8) return -1;
        int found = 0;
        for (unsigned k = 0; k < count; ++k) {
            const uint32_t sc = b.get(usb, (first & 255) + 0x400 + 16 * k);
            if (tell) b.say("usb4 port=%u side=%u portsc=%08x\n", i, k, sc);
            if (sc == UINT32_MAX) return -1;
            found |= int(sc & 1) << k;
        }
        return found;
    }
    void look()
    {
        b.say("usb4 shared pll7=%08x pll8=%08x votes=%08x buses=%08x pipes=%08x tunnels=%08x route=%08x\n", b.get(Board::Gcc, pll7), b.get(Board::Gcc, pll8),
              b.get(Board::Gcc, pllVotes), b.get(Board::Gcc, busVotes), b.get(Board::Gcc, pipeVotes), b.get(Board::Gcc, tunnelVotes), b.get(Board::Tcsr, route));
        for (unsigned i = 0; i < ports; ++i) look(i);
        (void)number(true);
        speaker();
    }
    // The program is whole (Usb4Ports.h has its sum). True: the router answered every question, and the port is USB 3's again.
    template<class Sum> bool attempt(unsigned i, const uint8_t *program, uint32_t bytes, Sum sum)
    {
        if (i >= ports || router[i].taken) return false;
        if (const int there = plugged(i)) { b.say("usb4 port=%u refused: %s\n", i, there < 0 ? "USB 3 cannot be asked" : "something is plugged in"); return false; }
        int after = 0;
        const bool good = runs(i, program, bytes, sum, false, false, after, [&](auto &channel) {
            auto read = [&](const x1e_usb4::ConfigRead &r, uint32_t *to) { return channel.readConfig(r, to, 100000); };
            return adapters(i, read) && steady(read);
        });
        return good && !after;
    }
    // The plug in the port is used for a tunnel (PlugLink.h, tunnels()). True: the device at the other end said what it is, and the link held.
    template<class Sum> bool link(unsigned i, const uint8_t *program, uint32_t bytes, Sum sum, uint64_t hold = 20000000)
    {
        return join(i, program, bytes, sum, [&](auto &c, auto stays) { return link_.hold(i, c, stays, hold); });
    }
    // WORK(root port, alive) with a disk behind the tunnel. REACH as Usb4Pcie.h. ALIVE(): the way to the disk is still there; to be asked some ten times a
    // second. Once in ten it asks the router too, which also has the plugs' packets answered; three of these in a row without a good answer are an end.
    template<class Sum, class Reach, class Work> bool tunnel(unsigned i, const uint8_t *program, uint32_t bytes, Sum sum, Reach &reach, Work work)
    {
        return join(i, program, bytes, sum, [&](auto &c, auto stays) {
            return throughTunnel(b, i, link_, c, root, [&] {
                RootPort<Bus<Board>, Reach> pcie(bus[i], reach, i);
                unsigned turn = 0, bad = 0;
                const auto alive = [&] {
                    if (!stays() || !pcie.linked()) return false;
                    if (++turn % 10 == 0) bad = link_.look(c) && link_.state(0) >= 2 && link_.state(0) <= 6 ? 0 : bad + 1;
                    return bad < 3;
                };
                const auto asked = [&] {
                    return link_.wait(i, c, stays, [&](unsigned space, uint32_t at, bool writes, uint32_t &v) {
                        if (space == 4) return link_.routers(router[i], at, writes, v);
                        // Only what the port has opened itself, for its clocks are on then; and nothing behind it while the link is down.
                        const Slot s = Slot(space - 5);
                        if (s >= Slot::Count || at >= slotBytes[unsigned(s)].bytes || (s == Slot::Config && !pcie.linked())) return false;
                        if (writes) reach.set(s, at, v); else v = reach.get(s, at);
                        return true;
                    });
                };
                return withDisk(b, i, pcie, link_.none, [&](auto &port) { return work(port, alive); }, asked);
            });
        });
    }
    // The same, but what fails waits for questions (Usb4Link.h, wait()).
    template<class Sum, class Reach, class Work> bool ask(unsigned i, const uint8_t *program, uint32_t bytes, Sum sum, Reach &reach, Work work)
    {
        link_.question = {};
        link_.asks = true;
        const bool good = tunnel(i, program, bytes, sum, reach, work);
        link_.asks = false;
        return good;
    }
    template<class Sum, class Work> bool join(unsigned i, const uint8_t *program, uint32_t bytes, Sum sum, Work work)
    {
        if (i >= ports || router[i].taken || !plugged_.tunnels(i)) return false;
        const auto said = plugged_.plug[i];
        const Partner p(said.mode, said.turned, said.flags);
        b.say("usb4 port=%u partner %s turned=%u,%u fast=%u cable=%u known=%u\n", i, p.thunderbolt3 ? "Thunderbolt 3" : "USB4", p.turned, plugged_.turned(i), p.fast, p.cable, p.known);
        if (!p.known) return false;
        // Its fast side leaves USB 3 when it goes into the tunnel. The slow side has wires of its own and may stay.
        int there = plugged(i);
        for (unsigned t = 0; t < 40 && there >= 0 && there & 2; ++t) { b.pause(25000); there = plugged(i, false); }
        if (there < 0 || there & 2) { b.say("usb4 port=%u refused: %s\n", i, there < 0 ? "USB 3 cannot be asked" : "USB 3 still has the fast side"); return false; }
        int after = 0;
        const bool good = runs(i, program, bytes, sum, p.turned, p.thunderbolt3, after, [&](auto &channel) {
            auto read = [&](const x1e_usb4::ConfigRead &r, uint32_t *to) { return channel.readConfig(r, to, 100000); };
            const auto stays = [&] { return plugged_.tunnels(i); };
            return adapters(i, read) && link_.run(i, router[i], channel, root, p, stays, [&](auto &c) { return work(c, stays); });
        });
        __atomic_store_n(&seen[i], uint8_t(0), __ATOMIC_RELEASE);       // the plug may have come while the PHY was not USB 3's: follow() looks again
        return good;
    }

    // The PHY of a port for a plug that is turned over, or not. Only while nothing is on its fast side.
    int turn(unsigned i, bool turned)
    {
        if (i >= ports || router[i].taken || !powered(port[i].phyGdscr)) return -10;
        if (!take(i)) return -12;
        int rc = -11;
        if (router[i].phy.is(turned)) rc = 0;
        else if (const int there = plugged(i); there >= 0 && !(there & 2)) rc = router[i].phy.turn(turned);
        leave(i);
        return rc;
    }
    // After every poll(): the PHYs go with the plugs. A plug is known here before the system has begun to ask the device in it.
    void follow()
    {
        auto &l = plugged_;
        const uint64_t now = b.now();
        if (l.ucsi.step != x1e_batt::UcsiSession::Idle || l.ucsi.numConn < ports) return;
        if (!since) since = now;
        if (asked < 2 && now - since > 700000u * (1 + 3 * asked) && l.again()) { ++asked; return; }
        for (unsigned i = 0; i < ports; ++i) {
            if (later[i] && now >= later[i]) { later[i] = 0; (void)plugged(i); }
            const uint8_t is = l.there(i) ? uint8_t(1 | l.turned(i) << 1) : 0;
            if (is == __atomic_load_n(&seen[i], __ATOMIC_ACQUIRE)) continue;
            if (__atomic_load_n(&hands[i], __ATOMIC_ACQUIRE)) continue;     // a router has the port: when it is done
            seen[i] = is;
            if (!is) continue;
            const int rc = turn(i, is & 2);
            b.say("usb4 follow port=%u turned=%u rc=%d lost=%u phy=%02x us=%llu at=%llu\n", i, is >> 1, rc, router[i].phy.lost, router[i].phy.status & 255,
                  (unsigned long long)(b.now() - now), (unsigned long long)now / 1000);
            later[i] = b.now() + 600000;
        }
    }
    uint64_t since = 0, later[ports]{};
    unsigned asked = 0;
    uint8_t seen[ports]{};
    // The first time it opens the link, and then somebody has to go on calling plugged_.poll() for as long as the machine runs.
    bool plugs()
    {
        if (talking) { plugged_.tell(); return true; }
        const QcomSmem smem = {b.at(Board::Smem), uint32_t(Board::bytes(Board::Smem))};
        QcomSmemPartition part{};
        if (qcom_smem_partition(&smem, QCOM_SMEM_HOST_APPS, soccp, &part)) { b.say("usb4 plug: no partition\n"); return false; }
        uint32_t at[3]{}, size[3]{};
        static constexpr uint16_t items[3] = {PlugLink<Board>::itemQueues, PlugLink<Board>::itemSend, PlugLink<Board>::itemReceive};
        for (unsigned i = 0; i < 3; ++i)
            if (qcom_smem_find(&smem, &part, items[i], &at[i], &size[i])) { b.say("usb4 plug: queue %u is not there\n", i); return false; }
        if (size[0] < 32) return false;
        auto place = [&](unsigned i) { return b.at(Board::Smem) + at[i]; };
        b.mark("plug link");
        const int why = plugged_.open(reinterpret_cast<volatile uint32_t *>(place(0)), place(1), size[1], place(2), size[2]);
        talking = why != PlugLink<Board>::NoQueues;
        if (why) { b.say("usb4 plug: %d\n", why); return false; }
        for (unsigned i = 0; i < 8000 && !plugged_.settled(); ++i) {
            if (!plugged_.poll()) return false;
            b.pause(1000);
        }
        plugged_.tell();
        return true;
    }

private:
    void look(unsigned i)
    {
        const Port &p = port[i];
        auto g = [&](uint32_t at) { return b.get(Board::Gcc, at); };
        b.say("usb4 port=%u switches router=%08x/%08x tunnel=%08x/%08x usb3=%08x phy=%08x\n", i, g(p.gdscr), g(p.gdscr + 4), g(p.tunnelGdscr), g(p.tunnelGdscr + 4),
              g(p.usb30Gdscr), g(p.phyGdscr));
        b.say("usb4 port=%u resets router=%08x parts=%08x tunnel=%08x phy=%08x/%08x/%08x/%08x\n", i, g(p.bcr), g(p.misc), g(p.tunnelBcr), g(p.usb4PhyBcr), g(p.dpPhyBcr),
              g(p.usb3PhyBcr), g(p.usb3PhyPhyBcr));
        b.say("usb4 port=%u clocks %08x %08x %08x %08x %08x %08x %08x from the PHY %08x %08x %08x %08x %08x %08x\n", i, g(p.aggre), g(p.cfgAhb), g(p.master), g(p.sideband),
              g(p.tmu), g(p.sys), g(p.micro), g(p.dp0), g(p.dp1), g(p.usbPipe), g(p.rx0), g(p.rx1), g(p.p2rr2p));
        b.say("usb4 port=%u sources %08x %08x %08x %08x usb3 %08x %08x %08x pipe %08x clkref %08x\n", i, g(p.rx0Mux), g(p.rx1Mux), g(p.p2rr2pMux), g(p.sysMux), g(p.usb3Aux),
              g(p.usb3ComAux), g(p.usb3Pipe), g(i ? 0x2d0c4 : 0x2b0b8), p.clkref ? b.get(Board::Tcsr, p.clkref) : 0);
        const x1e_usb4::SidebandPins &s = x1e_usb4::kSidebandPins[i];
        auto pad = [&](unsigned n, unsigned at) { return b.get(Board::Tlmm, n * 4096u + at); };
        b.say("usb4 port=%u pads %08x/%x %08x/%x %08x/%x\n", i, pad(s.rx, 0), pad(s.rx, 4), pad(s.txa, 0), pad(s.txa, 4), pad(s.txb, 0), pad(s.txb, 4));
        if (plugged(i) < 0) b.say("usb4 port=%u USB 3 cannot be asked\n", i);
        // The PHY answers only with power, with both of its clocks and out of its reset.
        const uint32_t aux = g(p.usb3Aux);
        const bool reference = !p.clkref || b.get(Board::Tcsr, p.clkref) & 1;
        if (powered(p.phyGdscr) && powered(p.usb30Gdscr) && reference && aux & 1 && !(aux >> 31) && !(g(p.usb3PhyBcr) & 1) && !(g(p.usb3PhyPhyBcr) & 1)) {
            auto y = [&](uint32_t at) { return bus[i].phyRd(at) & 255; };
            b.say("usb4 port=%u phy mode=%02x reset=%02x power=%02x switch=%02x side=%02x override=%02x always=%02x/%02x/%02x/%02x/%02x\n", i, y(0), y(4), y(8), y(0xc), y(0x10),
                  y(0x1c), y(0x100), y(0x104), y(0x108), y(0x10c), y(0x110));
        } else b.say("usb4 port=%u phy not looked at\n", i);
        for (unsigned k = 0, count = b.get(Board::Smmu, 0x20) & 255; k < count; ++k) {
            const uint32_t entry = b.get(Board::Smmu, 0x800 + 4 * k);
            if (entry >> 31 && !((entry ^ p.stream) & 0x7fff & ~(entry >> 16)))
                b.say("usb4 port=%u stream %x has slot %u already: %08x %08x\n", i, p.stream, k, entry, b.get(Board::Smmu, 0xc00 + 4 * k));
        }
    }
    // The chip's own number makes the router's identity. It is used, and never shown.
    uint32_t number(bool show)
    {
        const QcomSmem smem = {b.at(Board::Smem), uint32_t(Board::bytes(Board::Smem))};
        QcomSmemPartition part{};
        uint32_t at = 0, bytes = 0;
        if (qcom_smem_partition(&smem, QCOM_SMEM_HOST_GLOBAL, QCOM_SMEM_HOST_GLOBAL, &part) || qcom_smem_find(&smem, &part, 137, &at, &bytes) || bytes < 100) return 0;
        if (show) b.say("usb4 chip form=%u kind=%u\n", b.get(Board::Smem, at), b.get(Board::Smem, at + 4));
        const uint32_t v = b.get(Board::Smem, at + 96);
        return v == UINT32_MAX ? 0 : v;
    }
    // The processor that says what is plugged in on this chip (SOCCP; on the X1E it is the audio one): whether its half of a link is there. For the
    // next step, and only read.
    void speaker()
    {
        const QcomSmem smem = {b.at(Board::Smem), uint32_t(Board::bytes(Board::Smem))};
        QcomSmemPartition part{};
        if (qcom_smem_partition(&smem, QCOM_SMEM_HOST_APPS, soccp, &part)) { b.say("usb4 soccp: no partition\n"); return; }
        uint32_t size[3]{};
        static constexpr uint16_t items[3] = {478, 479, 480};       // GLINK: the state of both queues, ours, and its
        for (unsigned i = 0; i < 3; ++i) { uint32_t at = 0; if (qcom_smem_find(&smem, &part, items[i], &at, &size[i])) size[i] = 0; }
        b.say("usb4 soccp: partition of %u bytes, link %u/%u/%u\n", part.size, size[0], size[1], size[2]);
    }
    // The router and its adapters. Apart from ask(), for upstream's list of them is long and a kernel thread's stack is not.
    template<class Read> __attribute__((noinline)) bool adapters(unsigned i, Read &read)
    {
        using namespace x1e_usb4;
        if (discoverRoot(read, root)) {
            b.say("usb4 port=%u root maker=%04x product=%04x revision=%u version=%x adapters=%u\n", i, root.vendor, root.device, root.revision, root.usb4Version, root.maxAdapter);
            for (unsigned k = 1; k <= root.maxAdapter; ++k)
                if (root.adapters[k].type) b.say("usb4 port=%u adapter=%u type=%06x in=%u out=%u\n", i, k, root.adapters[k].type, root.adapters[k].maxIn, root.adapters[k].maxOut);
            return true;
        }
        // Upstream's rules are the X1E's. What is there instead is written down, for one look at the machine has to be enough.
        b.say("usb4 port=%u its adapters do not fit\n", i);
        for (uint8_t k = 1; k <= (head[1] >> 14 & 63) && k < 24; ++k) {
            uint32_t a[6]{};
            if (!read(ConfigRead{0, 0, 6, k, 0, Space::Adapter}, a)) { b.say("usb4 port=%u adapter=%u no answer\n", i, k); break; }
            b.say("usb4 port=%u adapter=%u %08x %08x %08x %08x\n", i, k, a[1], a[2], a[4], a[5]);
        }
        return false;
    }
    // The same answer every time.
    template<class Read> __attribute__((noinline)) bool steady(Read &read)
    {
        using namespace x1e_usb4;
        uint32_t again[9];
        for (unsigned k = 0; k < questions && wrong < 8; ++k) wrong += !read(ConfigRead{0, 0, 9, 0, 0, Space::Router}, again) || memcmp(again, head, sizeof(head));
        return !wrong;
    }
    bool take(unsigned i) { return !__atomic_exchange_n(&hands[i], 1u, __ATOMIC_ACQUIRE); }
    void leave(unsigned i) { __atomic_store_n(&hands[i], 0u, __ATOMIC_RELEASE); }
    // Starts the router, has WORK(channel) done with its ring, and gives the port back. AFTER: what USB 3 has on it then.
    template<class Sum, class Work> bool runs(unsigned i, const uint8_t *program, uint32_t bytes, Sum sum, bool turned, bool thunderbolt3, int &after, Work work)
    {
        const uint32_t serial = number(false);
        if (!serial) { b.say("usb4 port=%u refused: the chip's number\n", i); return false; }
        if (!ring.data) { ring = b.memory(Bus<Board>::ringBytes); tables = b.memory(tablePages * 4096); }
        if (!ring.data || !tables.data) { b.say("usb4 port=%u refused: no memory\n", i); return false; }
        for (unsigned t = 0; !take(i); ++t) { if (t == 100) { b.say("usb4 port=%u refused: its PHY is being turned\n", i); return false; } b.pause(10000); }
        auto &r = router[i];
        const uint64_t from = b.now();
        const int rc = r.start(program, bytes, sum, serial, turned, thunderbolt3);
        b.say("usb4 port=%u start=%d at=\"%s\" value=%08x us=%llu paths=%x shared=%x phy=%08x rounds=%u lanes=%02x%02x\n", i, rc, r.step, r.value,
              (unsigned long long)(b.now() - from), r.caps, r.shared, r.phy.status, r.phy.rounds, r.phy.laneA & 255, r.phy.laneB & 255);
        b.say("usb4 port=%u before %x %x %x %x %x\n", i, r.found[0], r.found[1], r.found[2], r.found[3], r.found[4]);
        const bool good = !rc && converse(i, work);
        r.stop();
        leave(i);
        after = plugged(i);
        b.say("usb4 port=%u stopped, written back=%d, plugged=%d, %s\n", i, r.restored, after, good ? "good" : "not good");
        return good;
    }
    template<class Work> bool converse(unsigned i, Work work)
    {
        using namespace x1e_usb4;
        Bus<Board> &h = bus[i];
        h.memory = ring;
        for (uint32_t k = 0; k < Bus<Board>::ringBytes; k += 8) *reinterpret_cast<volatile uint64_t *>(ring.data + k) = 0;
        for (uint32_t k = 0; k < tablePages * 4096; k += 8) *reinterpret_cast<volatile uint64_t *>(tables.data + k) = 0;
        Stream stream(registers, reinterpret_cast<volatile uint64_t *>(tables.data), tables.at, tablePages);
        b.mark("stream");
        b.alone(true);
        unsigned why = stream.map(Bus<Board>::window, ring.at, Bus<Board>::ringBytes, Stream::Plain);
        if (!why) why = stream.open();
        if (!why) why = stream.route(h.p.stream, 0);
        if (why) stream.close();
        b.alone(false);
        if (why) { b.say("usb4 port=%u stream=%x refused: %u\n", i, h.p.stream, why); return false; }
        b.mark("ring");
        NhiControlChannel<Bus<Board>> channel(h);
        bool good = false;
        wrong = 0;
        if (const int rc = channel.start()) b.say("usb4 port=%u ring=%d paths=%x\n", i, rc, h.nhiRd(kNhiCaps));
        else {
            auto read = [&](const ConfigRead &r, uint32_t *to) { return channel.readConfig(r, to, 100000); };
            const ConfigRead first{0, 0, 9, 0, 0, Space::Router};
            if (read(first, head)) {
                b.say("usb4 port=%u answers %08x %08x %08x %08x %08x %08x %08x identity=%u\n", i, head[0], head[1], head[2], head[3], head[4], head[5], head[6], !!(head[7] | head[8]));
                good = work(channel);
            } else b.say("usb4 port=%u no answer\n", i);
            const auto &s = channel.stats();
            b.say("usb4 port=%u ring sent=%u received=%u errors=%u late=%u unasked=%u kind=%u wrong=%u\n", i, s.txCount, s.rxCount, s.errors, s.timeouts, s.rxUnhandled, s.lastEventPdf, wrong);
            channel.stop();
            b.pause(1000);
        }
        uint64_t far = 0;
        if (const uint32_t f = stream.fault(far)) { good = false; b.say("usb4 port=%u not allowed: %x at %llx\n", i, f, (unsigned long long)far); }
        b.mark("stream off");
        b.alone(true);
        stream.close();
        b.alone(false);
        return good;
    }
};
} // namespace surface_usb4
