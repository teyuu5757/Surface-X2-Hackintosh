// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The root port behind a router and the search for a disk (drivers/usb4/Usb4Pcie.h), on trees of bridges as different cases have them. The model finds
// a device the way the hardware does, by the numbers and windows that the bridges were given. What restarts the real machine ends the test: a register
// without its clocks, power or reset, and a device without a link.
#include <functional>
#include <map>
#include <memory>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>
#include "../../drivers/usb4/Usb4Pcie.h"
using namespace surface_usb4;
#define must(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); abort(); } } while (0)

struct Node { int above; unsigned device, type; uint32_t id, klass, size, late; std::map<unsigned, uint32_t> r; };     // TYPE: of its port; LATE: us after its reset
struct World {
    const unsigned i;
    const Port &p = port[i];
    const Tunnel &t = tunnel[i];
    std::map<uint32_t, uint32_t> gcc, rtr;
    std::map<unsigned, uint32_t> parf, dbi, atu;
    std::vector<Node> node;
    std::vector<std::string> marks;
    unsigned opened = 0, resets = 0;
    uint64_t us = 0, freed = 0;
    bool held = false, training = false, hidden = false, link = false, root = false;
    std::string fault;
    std::function<void()> tick = [] {};
    explicit World(unsigned which) : i(which)
    {
        gcc[p.tunnelGdscr + 4] = 1u << 16;
        gcc[pipeVotes] = 1u << 11 | 1u << 5;
        for (const uint32_t c : {t.aux, t.config, t.slave, t.slaveToo}) gcc[c] = 1u << 31;
        rtr[0x8200c] = 4;
        fresh();
    }
    void fresh()
    {
        parf.clear(); atu.clear();
        dbi = {{0, 0x012017cb}, {4, 0x00100000}, {8, 0xff000001}, {12, 0}, {0x34, 0x40}, {0x40, 0x7001}, {0x70, 0x00420010}, {0x84, 0x0020001f}, {0x718, 0x7c000}, {0x71c, 0x30140}, {0x8d0, 0x9401}};
        root = link = training = false;
    }
    int add(int above, unsigned device, unsigned type, uint32_t id, uint32_t klass, uint32_t late = 0, uint32_t size = 0x4000)
    {
        node.push_back({above, device, type, id, klass, size, late, {}});
        clear(node.back());
        return int(node.size()) - 1;
    }
    static void clear(Node &n)
    {
        const bool bridge = n.klass == 0x060400;
        n.r = {{0, n.id}, {4, 0x00100000}, {8, n.klass << 8}, {12, bridge ? 0x10000u : 0u}, {0x34, 0x40}, {0x40, 0x8001}, {0x80, 0x10 | n.type << 20}, {0x90, 0x10430000}};
        if (!bridge) n.r[0x10] = 4;
    }

    bool clocked() { return (gcc[pipeVotes] & t.votes) == t.votes && !gcc[t.auxRoot + 4] && !(gcc[p.tunnelBcr] & 1) && gcc[p.tunnelGdscr + 4] >> 16 & 1; }
    // BUS
    uint32_t gccRd(uint32_t at) { must(gcc.count(at) || at == t.auxRoot || at == p.tunnelBcr); return gcc[at]; }
    void gccWr(uint32_t at, uint32_t v)
    {
        must(at == t.auxRoot || at == t.auxRoot + 4 || at == pipeVotes || at == p.tunnelBcr);
        if (at == pipeVotes) must((v & ~t.votes) == (gcc[at] & ~t.votes));                  // nobody else's
        if (at == t.auxRoot) v &= ~1u;
        if (at == p.tunnelBcr && v & 1) { must(rtr[0x82000] == 1 && !training); fresh(); ++resets; }
        gcc[at] = v;
        if (at == pipeVotes) for (const uint32_t c : {t.aux, t.config, t.slave, t.slaveToo}) gcc[c] = (v & t.votes) == t.votes && fault != "clock" ? 1 : 1u << 31;
    }
    uint32_t rtrRd(uint32_t at)
    {
        must(at == 0x8200c || at == 0x82000 || at == 0xe008 || (at == 0xe000 && t.second));
        if (at == 0xe008 && rtr[at] && fault != "perst") {
            if (rtr[at] & 1) { held = true; link = false; for (auto &n : node) clear(n); }
            if (rtr[at] & 2) { must(held); held = false; freed = us; }
            rtr[at] = 0;
        }
        return rtr[at];
    }
    void rtrWr(uint32_t at, uint32_t v) { must(at == 0x82000 || at == 0xe008 || (at == 0xe000 && t.second)); rtr[at] = v; }
    void udelay(unsigned n) { us += n; must(us < 60000000); tick(); }
    void mark(const char *w) { marks.push_back(w); }

    // REACH
    uint64_t now() const { return us; }
    bool open(Slot s) { must(clocked()); opened |= 1u << unsigned(s); return fault != "map" || s != Slot::Atu; }
    void close(Slot s) { opened &= ~(1u << unsigned(s)); }
    Node *find(unsigned bus, unsigned device)
    {
        unsigned from = dbi[0x18] >> 8 & 255, to = dbi[0x18] >> 16 & 255;
        int above = -1;
        if (bus < from || bus > to) return nullptr;
        while (bus != from) {
            int through = -1;
            for (unsigned k = 0; k < node.size(); ++k) {
                Node &n = node[k];
                const unsigned a = n.r[0x18] >> 8 & 255, z = n.r[0x18] >> 16 & 255;
                if (n.above != above || n.klass != 0x060400 || !a || bus < a || bus > z) continue;
                must(through < 0 && a > from);              // two bridges that both take it
                through = int(k);
            }
            if (through < 0) return nullptr;
            above = through;
            from = node[through].r[0x18] >> 8 & 255;
        }
        for (auto &n : node) if (n.above == above && n.device == device) return &n;
        return nullptr;
    }
    uint32_t get(Slot s, unsigned at)
    {
        must(opened >> unsigned(s) & 1 && clocked() && !(at & 3) && at < slotBytes[unsigned(s)].bytes);
        switch (s) {
        case Slot::Parf: if (at == 0x1b0) return parf[at] | (link ? 0x11 : 2); return fault == "parf" ? UINT32_MAX : parf[at];
        case Slot::Dbi:
            if (at == 0xf48) { tick(); return link ? 1u << 10 : 0; }
            if (at == 0) return fault == "other" ? 0x1234 : dbi[0];
            if (at == 12) return root ? 0x10000 : 0;
            if (at == 0x88) return rtr[0x82000] == 0 && fault != "card" ? 1u << 22 : 0;
            return dbi[at];
        case Slot::Atu: return atu[at];
        default: break;
        }
        must(link && !held && atu[4] >> 31 && atu[8] == t.window && atu[0x10] == t.window + 0xfffff);
        const unsigned bus = atu[0x14] >> 24, device = atu[0x14] >> 19 & 31;
        must(atu[0] == (bus == 1 ? 4u : 5u) && !(atu[0x14] & 0x7ffff));
        Node *n = find(bus, device);
        if (!n || us < freed + n->late / 2) return UINT32_MAX;
        if (us < freed + n->late) return at ? UINT32_MAX : 0xffff0001;
        return n->r[at];
    }
    void set(Slot s, unsigned at, uint32_t v)
    {
        must(opened >> unsigned(s) & 1 && clocked() && !(at & 3) && at < slotBytes[unsigned(s)].bytes);
        switch (s) {
        case Slot::Parf:
            parf[at] = at == 0x1b0 ? v & 0x100 : v;
            if (at == 0x1000) { must(resets && rtr[0x82000] == 1); root = (v & 15) == 4; }
            if (at == 0x1b0) {
                training = v >> 8 & 1;
                if (training) must(parf[0x494] == 5 && !held && freed && parf[0x350] == uint32_t(t.dbi) && parf[0x354] == t.dbi >> 32 && parf[0x634] == uint32_t(t.atu) && parf[0x638] == t.atu >> 32 && parf[0x35c] == 0x200 && !(parf[0] >> 26 & 1));
                link = training && fault != "train";
            }
            return;
        case Slot::Dbi:
            must(root);
            if (at == 8 || at == 0x70 || at == 0x84) must(dbi[0x8bc] & 1);
            if (at == 0x10 || at == 0x14) must(!v);
            if (at == 4) must(!(v & 7));
            dbi[at] = v;
            return;
        case Slot::Atu: atu[at] = v; if (at % 0x200 == 4 && fault == "atu") atu[at] = 0; return;
        default: break;
        }
        must(link && !held);
        Node *n = find(atu[0x14] >> 24, atu[0x14] >> 19 & 31);
        must(n && us >= freed + n->late);
        if (n->klass != 0x060400 && at == 0x10) v = (v & ~(n->size - 1)) | 4;
        if (at == 4) v = (n->r[4] & 0xffff0000) | (v & 0xffff);
        if (n->klass == 0x060400 && at == 0x20) v &= 0xfff0fff0;
        n->r[at] = v;
    }
    // Which device hears the processors at AT, by the windows alone.
    int hears(uint32_t at)
    {
        const auto in = [at](uint32_t w) { return at >= (w & 0xfff0) << 16 && at <= (w | 0xfffff); };
        must(in(dbi[0x20]) && atu[0x204] >> 31 && at >= atu[0x208] && at <= atu[0x210] && atu[0x214] == atu[0x208] && !atu[0x200]);
        int above = -1, last = -1;
        for (;;) {
            int hit = -1;
            for (unsigned k = 0; k < node.size(); ++k) {
                Node &n = node[k];
                if (n.above != above) continue;
                const bool mine = n.klass == 0x060400 ? (n.r[4] & 6) == 6 && in(n.r[0x20]) : (n.r[0x10] & ~15u) && at >= (n.r[0x10] & ~15u) && at < (n.r[0x10] & ~15u) + n.size;
                if (mine) { must(hit < 0); hit = int(k); }
            }
            if (hit < 0) return last;
            last = hit;
            above = hit;
        }
    }
};
using Root = RootPort<World, World>;
static uint32_t t0(unsigned i) { return tunnel[i].window + memoryAt; }
// As it was, but for the auxiliary clock's setting and the reset, which are at 0 afterwards.
static std::map<uint32_t, uint32_t> gcc_(std::map<uint32_t, uint32_t> was, World &w) { was[w.t.auxRoot]; was[w.t.auxRoot + 4]; was[w.p.tunnelBcr]; return was; }
static constexpr uint32_t switches = 0x060400, nvme = 0x010802;

int main()
{
    unsigned found = 0, failed = 0;
    // The case of the first disk that we have (Intel's JHL7440, as a Mac shows it), ASMedia's, a disk that hangs from the port itself, and one behind two docks.
    const std::pair<const char *, std::function<int(World &)>> trees[] = {
        {"JHL7440", [](World &w) {
            const int up = w.add(-1, 0, 5, 0x15ef8086, switches);
            const int one = w.add(up, 1, 6, 0x15ef8086, switches), two = w.add(up, 2, 6, 0x15ef8086, switches);
            w.add(up, 4, 6, 0x15ef8086, switches);
            w.add(two, 0, 0, 0x15f08086, 0x0c0330, 0, 0x10000);
            return w.add(one, 0, 0, 0x577210ec, nvme, 300000);
        }},
        {"ASM2464", [](World &w) { const int up = w.add(-1, 0, 5, 0x24631b21, switches), one = w.add(up, 0, 6, 0x24631b21, switches); return w.add(one, 0, 0, 0xa80d144d, nvme, 900000); }},
        {"alone", [](World &w) { return w.add(-1, 0, 0, 0xa80d144d, nvme, 0, 0x100000); }},
        {"two docks", [](World &w) {
            const int up = w.add(-1, 0, 5, 0x0b268086, switches), net = w.add(up, 0, 6, 0x0b268086, switches), on = w.add(up, 3, 6, 0x0b268086, switches);
            w.add(net, 0, 0, 0x15f38086, 0x020000);
            const int next = w.add(on, 0, 5, 0x24631b21, switches), last = w.add(next, 0, 6, 0x24631b21, switches);
            (void)last;
            return w.add(next, 7, 0, 0xa80d144d, nvme);
        }},
    };
    for (unsigned i = 0; i < ports; ++i) for (const auto &[name, make] : trees) {
        World w(i);
        const int disk = make(w);
        const auto gcc = w.gcc;
        Root r(w, w, i);
        for (unsigned again = 0; again < 2; ++again) {
            if (!r.start() || !r.scan()) { fprintf(stderr, "%s: %s %x\n", name, r.step, r.value); abort(); }
            must(r.disk.found && r.disk.id == w.node[disk].id && r.linked() && r.disk.link == 0x1043);
            must(w.find(r.disk.bus, r.disk.device) == &w.node[disk] && r.stream() == ((i << 16) | unsigned(r.disk.bus) << 8 | unsigned(r.disk.device) << 3));
            must(r.disk.bar == t0(i) && w.hears(uint32_t(r.disk.bar)) == disk && w.hears(uint32_t(r.disk.bar) + w.node[disk].size - 1) == disk);
            must(!(w.dbi[4] & 7) && w.get(Slot::Config, 0) == r.disk.id && !(w.node[disk].r[4] & 7));       // the disk is not let loose yet, and its page is in the window
            must(w.dbi[0x8d0] == 0x9400 && r.errors == 0x9401);
            must((w.rtr[0xe000] >> 22 & 1) == tunnel[i].second && w.dbi[8] >> 8 == 0x060400 && !(w.dbi[0x8bc] & 1) && (w.dbi[0x718] >> 14 & 31) == tunnel[i].patience);
            r.stop();
            must(!w.opened && w.held && !w.training && w.parf[0] >> 26 & 1 && w.gcc == gcc_(gcc, w) && w.marks.back() == "PCIe off");
            ++found;
        }
    }
    for (unsigned i = 0; i < ports; ++i) {
        const auto bad = [&](const char *why, const std::function<void(World &)> &change, unsigned tree = 0, unsigned patience = 500000) {
            World w(i);
            trees[tree].second(w);
            const auto gcc = w.gcc;
            change(w);
            Root r(w, w, i);
            must(!(r.start() && r.scan(patience)));
            if (std::string(r.step) != why) { fprintf(stderr, "expected %s, got %s\n", why, r.step); abort(); }
            w.fault.clear();
            r.stop();
            must(!w.opened && (w.gcc[pipeVotes] & w.t.votes) == (gcc.at(pipeVotes) & w.t.votes));
            ++failed;
        };
        const auto broken = [&](const char *why, const char *fault) { bad(why, [&](World &w) { w.fault = fault; }); };
        bad("the router says no tunnel", [](World &w) { w.rtr[0x8200c] = 0; });
        bad("the tunnel has no power", [](World &w) { w.gcc[w.p.tunnelGdscr + 4] = 0; });
        broken("its clocks", "clock");
        broken("its registers", "parf");
        broken("no mapping", "map");
        broken("not a root port", "other");
        broken("the root port has no such capability", "atu");
        broken("no card in the slot", "card");
        broken("the reset is not taken", "perst");
        broken("no link", "train");
        bad("no disk", [](World &w) { w.node.clear(); });
        bad("no disk", [](World &w) { w.node.back().late = 5000000; });
        bad("its address", [](World &w) { w.node.back().size = 0x200000; });
        // The cable goes in the middle of it, at any moment: nothing is touched afterwards.
        for (unsigned when = 0; when < 400; when += 7) bad("the link went", [when](World &w) { w.tick = [&w, n = when]() mutable { if (w.link && w.marks.back() == "devices" && !n--) w.link = false; }; }, 1, 3000000);
    }
    printf("usb4 pcie: %u disks, %u failures\n", found, failed);
}
