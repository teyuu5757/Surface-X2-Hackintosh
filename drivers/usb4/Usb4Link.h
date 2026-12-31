// SPDX-License-Identifier: BSD-2-Clause-Patent
// From a router that runs (Usb4Router.h) to the device at the other end of the cable: tells the microcontroller what was plugged in, waits until the
// lanes are up, gives the device its place in the tree, makes one link of both lanes, and reads what the device says of itself. No tunnel is made:
// nothing behind the device, such as a disk, is reached or changed.
//
// The packets and all that is asked of the device are Guoguang's (X1EUsb4Downstream.h, X1EUsb4XDomain.h, eaa3489; BSD-2-Clause-Patent), used as they
// are. The order is his too (connectLink() and attachDownstreamDevice() in X1EUsb4R1Kernel.h) and that of Linux's driver for this chip
// (omarchy-pkgs 2424 and 2428, read as a specification). What is different here:
//   - the plug's message says which of USB4 and Thunderbolt 3 it is, and only that one is tried, for the PHY has settings of its own for each
//   - the lanes have the numbers that the router gives them
//   - no retimer is set up: on this board the firmware does it (Linux has none for the sister machine either). The Yoga's is on a bus of ours
//   - a Thunderbolt 3 device is one whose version is below 32 (Linux, usb4_switch_version()). Upstream asks for 0, but Intel's JHL7440 says 16; it
//     would have been taken for USB4, and words written that mean something else there
//   - a Thunderbolt 3 device does not say by which of its adapters it is reached: that is in the address of its answers, and is written down for it with
//     its place in the tree (Linux, tb_cfg_get_upstream_port() and tb_switch_configure()). Measured with a JHL7440, whose word 1 has a 0 there
//   - its second lane is the other one of the pair, also when it is reached by its second connector; and its buffers for a path are the 32 (or 16, if
//     its lanes are not one link) that Linux gives it (tb_pci_init_credits()), for how many it has in all is not what it can give to one path
//
// BOARD: say(..), pause(us), now(), mark(text). The struct is of about 7 KiB: not for the stack of a kernel thread.
#pragma once
#include "Usb4Router.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-usb4/X1EUsb4Downstream.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-usb4/X1EUsb4NhiRuntime.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-usb4/X1EUsb4XDomain.h"

namespace surface_usb4 {

// What the plug's message says of a tunnel, for the word to the microcontroller (Linux, struct usbc_sc8280x_tbt_data and qcom_usb4_typec_*_command()).
struct Partner {
    static constexpr uint16_t intel = 0x8087;               // the mode's owner: Thunderbolt 3
    bool thunderbolt3 = false, turned = false, fast = false, known = false;
    uint32_t cable = 0;
    Partner(uint16_t mode, uint8_t side, uint8_t flags)
    {
        const unsigned speed = flags & 7, kind = flags >> 3 & 7;
        thunderbolt3 = mode == intel;
        turned = side == 1;
        fast = speed == 1;
        known = (thunderbolt3 || mode == 0xff00) && side < 2 && kind < 3;      // KIND 0: a plain cable, 1: with a retimer, 2: with a driver, 3: light
        // Thunderbolt 3's cables may be for its own two rates only, and not for USB4's round ones.
        cable = kind == 1 ? thunderbolt3 && !(flags & 1u << 6) ? 3 : 1 : 0;
    }
};

template<class Board> struct Link {
    using Space = x1e_usb4::Space;
    static constexpr unsigned lanes = 2, questions = 1000;
    static constexpr uint32_t patience = 100000;                        // microseconds for an answer
    Board &b;
    explicit Link(Board &board) : b(board) {}
    x1e_usb4::DownstreamRouterInfo far{};
    x1e_usb4::RxPacket packet[4]{};
    uint8_t lane[lanes]{}, cap[lanes]{}, version = 0;
    uint32_t cs[lanes][2]{};
    uint32_t plugs = 0, others = 0, wrong = 0;                          // plugs answered, and packets of another computer
    bool none = false;                                                  // the device is well, and has no disk for us

    // For finding out why, by root's hand: with ASKS, what failed stays as it is until somebody says "go" (it is tried once more) or a quarter of an hour
    // is over, and questions about its registers are answered. SPACE: Thunderbolt's four; 4: the router's own registers; from 5 on: the root port's (Slot).
    struct Question {
        enum : uint32_t { None, Asked, Answered };
        uint32_t state = None, at = 0, data[4]{};
        uint64_t route = 0;
        uint8_t space = 0, adapter = 0, words = 0;
        bool writes = false, go = false, good = false;
    } question;
    bool asks = false;

    // The channel as upstream's functions want it.
    template<class Channel, class Origin> struct Ear {
        Link &l;
        Channel &c;
        Origin origin;
        static bool has4(uint64_t route, Space space, unsigned from, unsigned words) { return route && space == Space::Router && from <= 4 && from + words > 4; }
        bool readConfig(const x1e_usb4::ConfigRead &q, uint32_t *to, uint32_t us = patience)
        {
            const bool good = c.readConfig(q, to, us);
            const unsigned by = origin();
            l.answer(c);
            if (good && q.route && q.space == Space::Router && q.offset <= 1 && q.offset + q.words > 1) {
                uint32_t &w = to[1 - q.offset];
                if (!(w >> 8 & 63)) w |= by << 8;
            }
            if (good && has4(q.route, q.space, q.offset, q.words)) {
                uint32_t &w = to[4 - q.offset];
                l.version = uint8_t(w >> 24);
                if (l.version < 32) w &= 0xffffff;                      // so that it is Thunderbolt 3 for upstream too
            }
            return good;
        }
        bool writeConfig(uint64_t route, Space space, uint8_t adapter, uint16_t offset, const uint32_t *words, uint8_t count, uint32_t us = patience)
        {
            uint32_t w[8];
            if (count > 8) return false;
            for (unsigned i = 0; i < count; ++i) w[i] = words[i];
            if (has4(route, space, offset, count) && l.version < 32) w[4 - offset] |= uint32_t(l.version) << 24;
            const bool good = c.writeConfig(route, space, adapter, offset, w, count, us);
            l.answer(c);
            return good;
        }
    };
    // A router says that something came or went until somebody has heard it. The ones that came in the middle of a question are only in the
    // channel's notes, and of those the last one is answered; the others are said again.
    template<class Channel> void answer(Channel &c)
    {
        using namespace x1e_usb4;
        const uint32_t seen = c.stats().rxHotplug;
        if (seen != heard) {
            const uint32_t *w = c.stats().lastEventWords;
            if (c.stats().lastEventPdf == 5) reply(c, uint64_t(w[0] & 0x7fffffff) << 32 | w[1], w[2] & 63, w[2] >> 31);
        }
        for (unsigned i = 0, n = c.drainEvents(packet, 4); i < n; ++i) {
            uint64_t route;
            uint8_t port;
            bool gone;
            if (packet[i].pdf == 5 && decodeHotplugEvent(packet[i].data, packet[i].len, route, port, gone)) reply(c, route, port, gone);
            others += packet[i].pdf == 6;
        }
        heard = c.stats().rxHotplug;
    }
    // Both lanes as our router has them.
    template<class Channel> bool look(Channel &c)
    {
        for (unsigned k = 0; k < lanes; ++k)
            if (!c.readConfig(x1e_usb4::ConfigRead{0, cap[k], 2, lane[k], 0, Space::Adapter}, cs[k])) return false;
        return true;
    }
    unsigned state(unsigned k) const { return x1e_usb4::LaneStatus(cs[k][1]).state; }
    bool up() const { return state(0) == 2; }
    void tell(unsigned i, const char *when, uint64_t since)
    {
        const x1e_usb4::LaneStatus one(cs[0][1]), two(cs[1][1]);
        b.say("usb4 port=%u lanes %s: %08x/%08x %08x/%08x state=%u,%u speed=%u,%u width=%u,%u us=%llu\n", i, when, cs[0][0], cs[0][1], cs[1][0], cs[1][1], one.state,
              two.state, one.speed, two.speed, one.width, two.width, (unsigned long long)(b.now() - since));
    }

    // STAYS(): the plug is still what it was. WORK(c) once the device has said what it is. The link is taken down again before it returns; the ring and
    // the router are the caller's.
    template<class Wire, class Channel, class Stays, class Work> __attribute__((noinline))
    bool run(unsigned i, Router<Wire> &r, Channel &channel, const x1e_usb4::RootInfo &root, const Partner &p, Stays stays, Work work)
    {
        using namespace x1e_usb4;
        plugs = others = wrong = heard = 0;
        none = false;
        version = 0;
        const auto origin = [&r] { return r.b.origin(); };
        Ear<Channel, decltype(origin)> c{*this, channel, origin};
        unsigned n = 0;
        for (uint8_t k = 1; k <= root.maxAdapter && k < 64 && n < lanes; ++k)
            if (root.adapters[k].type == kAdpTypeLane) { lane[n] = k; cap[n++] = findAdapterCapability(c, 0, k, root.adapters[k].firstCapability, kAdpCapLane, patience); }
        if (n < lanes || !cap[0] || !cap[1]) { b.say("usb4 port=%u its lanes: %u, %x %x\n", i, n, cap[0], cap[1]); return false; }
        const uint32_t valid = 1u << 31;
        if (!c.writeConfig(0, Space::Router, 0, 3, &valid, 1, patience) || !look(c)) { b.say("usb4 port=%u its place or its lanes: no answer\n", i); return false; }
        uint64_t from = b.now();
        tell(i, "before", from);

        // As the message says it, once more, and at the slower rate.
        bool linked = false;
        for (unsigned t = 0; t < 3 && !linked && stays(); ++t) {
            if (t == 2 && !p.fast) break;
            const uint32_t word = r.connected(p.thunderbolt3, p.turned, p.fast && t < 2, p.cable);
            b.mark("connect");
            from = b.now();
            const int rc = r.command(word, 2000);
            b.say("usb4 port=%u connect=%08x rc=%d us=%llu\n", i, word, rc, (unsigned long long)(b.now() - from));
            if (rc) return false;
            while (!(linked = look(c) && up()) && b.now() - from < 2500000 && stays()) b.pause(20000);
            tell(i, linked ? "up" : "not up", from);
            if (linked) break;
            if (r.command(r.gone, 500)) return false;
            b.pause(200000);
        }
        if (!linked) return false;
        for (unsigned t = 0; t < 50 && state(1) != 2 && stays(); ++t) { b.pause(20000); (void)look(c); }
        bool said = device(i, c, stays);
        while (!said && wait(i, c, stays, [&r](unsigned space, uint32_t at, bool writes, uint32_t &v) { return space == 4 && routers(r, at, writes, v); })) said = device(i, c, stays);
        const bool good = said && work(c);
        b.mark("disconnect");
        const int rc = r.command(r.gone, 500);
        b.say("usb4 port=%u disconnected rc=%d, plugs answered=%u, another computer's packets=%u\n", i, rc, plugs, others);
        return good && !rc;
    }

    // How long the link stays, watched for US microseconds: some devices give the tunnel up and go back to USB 3 when nobody uses it.
    template<class Ear, class Stays> bool hold(unsigned i, Ear &c, Stays stays, uint64_t us)
    {
        b.mark("hold");
        const uint64_t from = b.now();
        bool holds = true, plugged = true;
        while (b.now() - from < us && (plugged = stays()) && (holds = look(c) && state(0) >= 2 && state(0) <= 6)) b.pause(100000);
        tell(i, !plugged ? "when the plug's use changed" : holds ? "at the end" : "lost", from);
        return holds && plugged;
    }

    // NEAR(space, at, writes, value): the registers that are not Thunderbolt's. True: once more.
    template<class Router> static bool routers(Router &r, uint32_t at, bool writes, uint32_t &v) { if (writes) r.b.rtrWr(at, v); else v = r.b.rtrRd(at); return true; }
    template<class Ear, class Stays, class Near> __attribute__((noinline)) bool wait(unsigned i, Ear &c, Stays stays, Near near)
    {
        using namespace x1e_usb4;
        if (!asks) return false;
        b.mark("waits for questions");
        Question &q = question;
        const uint64_t from = b.now();
        for (uint64_t next = 0; b.now() - from < 900000000 && stays(); ) {
            if (__atomic_load_n(&q.state, __ATOMIC_ACQUIRE) != Question::Asked) {
                if (b.now() >= next) { (void)look(c); next = b.now() + 200000; }        // the plugs' packets want their answers
                b.pause(5000);
                continue;
            }
            const bool go = q.go;
            q.good = go;
            if (!go && q.space < 4) {
                q.good = q.writes ? c.writeConfig(q.route, Space(q.space), q.adapter, uint16_t(q.at), q.data, q.words) : c.readConfig(ConfigRead{q.route, uint16_t(q.at), q.words, q.adapter, 0, Space(q.space)}, q.data);
            } else if (!go) {
                q.good = true;
                for (unsigned k = 0; k < q.words && q.good; ++k) q.good = near(q.space, q.at + 4 * k, q.writes, q.data[k]);
            }
            if (!go) b.say("usb4 port=%u %s %llx %u %u %x %s %08x %08x %08x %08x\n", i, q.writes ? "put" : "get", (unsigned long long)q.route, q.space, q.adapter, q.at, q.good ? "=" : "no answer",
                           q.data[0], q.words > 1 ? q.data[1] : 0, q.words > 2 ? q.data[2] : 0, q.words > 3 ? q.data[3] : 0);
            __atomic_store_n(&q.state, uint32_t(Question::Answered), __ATOMIC_RELEASE);
            if (go) return true;
        }
        return false;
    }

private:
    uint32_t heard = 0;
    template<class Channel> void reply(Channel &c, uint64_t route, uint8_t port, bool gone)
    {
        uint8_t frame[16];
        if (!x1e_usb4::encodeHotplugAck(route, port, gone, frame) || !c.sendRawPacket(3, frame, sizeof(frame))) return;
        if (++plugs <= 8) b.say("usb4 event route=%llx adapter=%u %s\n", (unsigned long long)route, port, gone ? "gone" : "came");
    }
    template<class Ear, class Stays> __attribute__((noinline)) bool device(unsigned i, Ear &c, Stays stays)
    {
        using namespace x1e_usb4;
        b.mark("ask the device");
        uint64_t from = b.now();
        const uint64_t route = lane[0];
        bool found = false;
        for (unsigned t = 0; t < 10 && !found && stays(); ++t) if (!(found = enumerateDownstreamRouter(c, route, far, patience))) b.pause(100000);
        b.say("usb4 port=%u device step=%s us=%llu\n", i, far.step, (unsigned long long)(b.now() - from));
        if (!found) return false;
        // The lanes go in pairs of an odd and an even one. Upstream takes a neighbour, which can be the other connector's.
        if (const uint8_t pair = uint8_t(((far.upLane0 - 1) ^ 1) + 1); pair != far.upLane1) {
            const bool there = pair <= far.maxAdapter && far.adapters[pair].type == kAdpTypeLane;
            far.upLane1 = there ? pair : 0;
            far.upLane1Cap = there ? far.adapters[pair].laneCapOff : 0;
        }
        b.say("usb4 port=%u device maker=%04x product=%04x revision=%u version=%u adapters=%u lanes=%u,%u pcie=%u(%x) usb3=%u name=\"%s\"\n", i, far.vendor, far.device,
              far.revision, version, far.maxAdapter, far.upLane0, far.upLane1, far.pcieUpPort, far.pcieUpCap, far.usb3UpPort, far.deviceName);
        for (unsigned k = 1; k <= far.maxAdapter; ++k)
            if (far.adapters[k].type) b.say("usb4 port=%u device adapter=%u type=%06x in=%u out=%u\n", i, k, far.adapters[k].type, far.adapters[k].maxInHop, far.adapters[k].maxOutHop);
        if (far.usb4Version) {
            // Only USB4 has these two: a bit that says that it is set up, and the reading of its name by a command.
            bool ready = false;
            if (writeDownstreamUsb4PtoCv(c, far, patience)) for (unsigned t = 0; t < 25 && !(ready = pollDownstreamUsb4ConfigReady(c, far, patience)); ++t) b.pause(20000);
            const bool named = readDownstreamDrom(c, far, [&](uint32_t ms) { b.pause(1000 * ms); }, patience);
            b.say("usb4 port=%u device ready=%u name=%u step=%s \"%s\" \"%s\"\n", i, ready, named, far.dromFailStep, far.vendorName, far.deviceName);
        }
        b.mark("both lanes as one");
        from = b.now();
        uint32_t one = 0, two = 0;
        const bool bonded = bondDownstreamDualLane(c, lane[0], cap[0], lane[1], cap[1], far, [&](uint32_t ms) { b.pause(1000 * ms); }, one, two, patience);
        (void)look(c);
        tell(i, bonded ? "as one" : "still two", from);
        if (!far.usb4Version) {
            auto &line = far.adapters[far.upLane0];
            const uint16_t most = uint16_t(line.nfcBuffers + 2 + (bonded ? 32 : 16));
            if (!line.totalBuffers || line.totalBuffers > most) line.totalBuffers = most;
        }

        b.mark("questions");
        from = b.now();
        uint32_t again[4];
        for (unsigned k = 0; k < questions && wrong < 8; ++k)
            wrong += !c.readConfig(ConfigRead{route, 0, 4, 0, 0, Space::Router}, again) || again[0] != far.rawCs[0] || (again[1] >> 8 & 0xffff) != (far.rawCs[1] >> 8 & 0xffff);
        b.say("usb4 port=%u device questions=%u wrong=%u us=%llu\n", i, questions, wrong, (unsigned long long)(b.now() - from));
        return !wrong;
    }
};
} // namespace surface_usb4
