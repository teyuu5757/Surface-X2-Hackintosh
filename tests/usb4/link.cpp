// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The way to the device at the other end (drivers/usb4/Usb4Link.h): a Thunderbolt 3 and a USB4 one, which come up at once, late, slowly or never, and
// a port that is USB 3's again afterwards, whatever happened.
#include "Machine.h"

static constexpr uint16_t usb4 = 0xff00, thunderbolt = 0x8087;
struct Case {
    std::unique_ptr<Machine> m = std::make_unique<Machine>();
    std::unique_ptr<Trial<Machine>> t;
    Peer peer;
    unsigned i;
    std::vector<uint8_t> f;
    Chip::Words phy, tlmm;
    Case(unsigned port_, bool old, bool turned, uint8_t flags, unsigned lane0 = 1) : peer(old, lane0), i(port_), f(program(port[port_]))
    {
        asked = &port[i];
        m->acting = i;
        m->peer[i] = &peer;
        peer.turned = turned;
        phy = m->chip[i].phy;
        tlmm = m->chip[i].tlmm;
        t = std::make_unique<Trial<Machine>>(*m);
        t->seen[i] = 1;
        t->plugged_.plug[i] = {1, turned, 4, flags, 0, uint16_t(old ? thunderbolt : usb4), 1};
    }
    bool go() { return t->link(i, f.data(), uint32_t(f.size()), sum, 3000000); }
    void back()                                             // the port is as it was, and the follower will look at it again
    {
        same(phy, m->chip[i].phy, {0x10c}, "phy");
        same(tlmm, m->chip[i].tlmm, {}, "pads");
        must(count(m->smmu) == 2 && !m->held && !t->router[i].taken && !t->hands[i] && !t->seen[i] && !m->chip[i].tcsr[route] && m->marks.back() == "off");
    }
    std::vector<uint32_t> commands() const { return m->chip[i].commands; }
    void says(std::initializer_list<const char *> all) { for (const char *w : all) if (!m->has(w)) { fprintf(stderr, "missing: %s\n%s", w, m->said.c_str()); abort(); } }
};
static bool ends(const std::vector<uint32_t> &v, std::vector<uint32_t> with) { return v.size() >= with.size() && std::equal(with.rbegin(), with.rend(), v.rbegin()); }

int main()
{
    // What the message says of the cable.
    must(Partner(thunderbolt, 0, 1).known && Partner(thunderbolt, 0, 1).fast && !Partner(thunderbolt, 0, 1).cable && Partner(thunderbolt, 0, 1).thunderbolt3);
    must(Partner(thunderbolt, 1, 1 | 1 << 3).cable == 3 && Partner(thunderbolt, 1, 1 | 1 << 3 | 1 << 6).cable == 1 && Partner(usb4, 1, 1 << 3).cable == 1);
    must(!Partner(usb4, 2, 1).known && !Partner(usb4, 0, 1 | 3 << 3).known && !Partner(0xff01, 0, 1).known);
    // A speed that nobody knows is the slow one, and a cable with a driver is tried like a plain one.
    must(Partner(usb4, 0, 2).known && !Partner(usb4, 0, 2).fast && Partner(thunderbolt, 0, 1 | 2 << 3).known && !Partner(thunderbolt, 0, 1 | 2 << 3).cable);
    must((Router<Chip>::connected(true, true, true, 3) == (1u | 1u << 9 | 1u << 10 | 3u << 11 | 1u << 13)));

    unsigned good = 0, bad = 0, refused = 0;
    for (unsigned i = 0; i < ports; ++i) for (const bool old : {true, false}) for (const bool turned : {false, true}) {
        const uint32_t word = 1u | uint32_t(!old) << 8 | uint32_t(turned) << 9 | 1u << 10, quick = word | 1u << 13;
        {   // It comes up at once, and both lanes become one link. Twice, for the second time must not see the first.
            Case c(i, old, turned, 1);
            for (unsigned again = 0; again < 2; ++again) {
                c.m->said.clear();
                c.peer.connects = 0;
                if (!c.go()) { fputs(c.m->said.c_str(), stderr); abort(); }
                must(ends(c.commands(), {quick, 6, 4}) && c.peer.connects == 1 && c.peer.acks);
                c.says({"lanes up:", "lanes as one:", "speed=4,4 width=2,2", "at the end", "wrong=0 us=", ", good\n", "event route=0 adapter=2 came", "disconnected rc=0"});
                c.says({old ? "maker=8086 product=15ef revision=6 version=16 adapters=13 lanes=1,2 pcie=8(39)" : "maker=174c product=2464 revision=6 version=32 adapters=6 lanes=1,2 pcie=3(39) usb3=4"});
                must(c.m->has("device ready=1 name=1") == !old && !c.m->has("1234567") && c.m->said.size() < 9000);
                c.back();
                ++good;
            }
        }
        {   // Only when it was told a second time; and only at the slower rate.
            Case c(i, old, turned, 1);
            c.peer.needs = 2;
            must(c.go() && ends(c.commands(), {quick, 6, quick, 6, 4}));
            Case d(i, old, turned, 1);
            d.peer.fast = false;
            must(d.go() && ends(d.commands(), {quick, 6, quick, 6, word, 6, 4}));
            d.says({"speed=8,8 width=2,2"});
            Case e(i, old, turned, 0);                       // the cable is for that rate
            must(e.go() && ends(e.commands(), {word, 6, 4}));
            Case f(i, old, turned, 1);                       // one lane is enough
            f.peer.single = true;
            must(f.go());
            f.says({"still two"});
            c.back(); d.back(); e.back(); f.back();
            good += 4;
        }
        if (old) {
            // The cable is in its other connector: its first lane is number 3 there, and only the address of its answers says so.
            Case c(i, old, turned, 1, 3);
            must(c.go());
            c.says({"adapters=13 lanes=3,4 pcie=8(39)", "speed=4,4 width=2,2"});
            c.back();
            ++good;
        }
        auto fails = [&](uint8_t flags, std::initializer_list<const char *> why, auto change) {
            Case c(i, old, turned, flags);
            change(c);
            must(!c.go());
            c.says(why);
            c.says({"not good"});
            c.back();
            must(ends(c.commands(), {6, 4}));
            ++bad;
        };
        fails(1, {"lanes not up", "state=7,7"}, [](Case &c) { c.peer.needs = 9; });
        fails(0, {"lanes not up"}, [](Case &c) { c.peer.needs = 9; });
        fails(1, {"device step=read-cs"}, [](Case &c) { c.peer.silent = true; });
        fails(1, {"lanes lost"}, [](Case &c) { c.m->tick = [&c] { if (!c.m->marks.empty() && c.m->marks.back() == "hold") c.peer.lost = true; }; });
        fails(1, {"when the plug's use changed"}, [](Case &c) { c.m->tick = [&c] { if (c.m->marks.back() == "hold") c.t->plugged_.plug[c.i].use = 1; }; });
        fails(1, {"lanes not up"}, [](Case &c) { c.peer.needs = 9; c.m->tick = [&c] { if (c.peer.connects == 1) c.t->plugged_.plug[c.i].use = 0; }; });
        // Nothing is written.
        auto no = [&](uint8_t flags, const char *why, auto change) {
            Case c(i, old, turned, flags);
            change(c);
            must(!c.go() && !c.m->writes && c.m->marks.empty() && !c.t->hands[i] && c.t->seen[i]);
            if (why) c.says({why});
            ++refused;
        };
        no(1, nullptr, [](Case &c) { c.t->plugged_.plug[c.i].use = 1; });
        no(3 << 3, "known=0", [](Case &) {});
        no(1 | 7 << 3, "known=0", [](Case &) {});
        no(1, "known=0", [](Case &c) { c.t->plugged_.plug[c.i].mode = 0xff01; });
        no(1, "USB 3 still has the fast side", [](Case &c) { c.m->usb[c.i][0x440] |= 1; });
        no(1, "cannot be asked", [](Case &c) { c.m->chip[c.i].gcc[port[c.i].usb30Gdscr] = 0; });
        for (const bool works : {true, false}) {
            // A tunnel for PCIe: four hops, a way out of each router, open only while somebody uses it.
            Case c(i, old, turned, 1, old && works ? 3 : 1);
            c.peer.single = !works;
            const unsigned in = c.peer.first;
            unsigned used = 0;
            auto &t = *c.t;
            auto &far = c.peer.path;
            auto &near = c.m->path[i];
            const unsigned pcie = old ? 8 : 3;
            const bool did = t.join(i, c.f.data(), uint32_t(c.f.size()), sum, [&](auto &ear, auto) {
                return throughTunnel(*c.m, i, t.link_, ear, t.root, [&] {
                    ++used;
                    const auto hop = [](std::map<uint32_t, uint32_t> &m, unsigned from, unsigned to) { const uint32_t a = m[from << 16 | 16], b = m[from << 16 | 17]; return a >> 31 && (a & 0x7f) == 8 && (a >> 11 & 63) == to && (a >> 17 & 127) >= 7 && b & 1; };
                    must(hop(near, 4, 2) && hop(far, in, pcie) && hop(far, pcie, in) && hop(near, 2, 4));
                    if (old) must((far[in << 16 | 16] >> 17 & 127) == (works ? 32 : 16));      // no more than a Thunderbolt 3 device gives to one path
                    must(c.m->pcie[i][0x39] >> 31 && c.peer.adapter[pcie << 16 | 0x39] >> 31);
                    return works;
                });
            });
            must(did == works && used == 1 && !c.m->pcie[i][0x39] && !(c.peer.adapter[pcie << 16 | 0x39] >> 31));
            for (const auto *m : {&near, &far}) for (const auto &[at, v] : *m) must(!v);
            c.says({"paths made=1 step=ok ours=4(39)", works ? ", good\n" : "not good"});
            c.back();
            ++(works ? good : bad);
        }
        {   // What failed waits, and is looked into by hand: a register is read, one written, then it is tried again. Only when that was asked for.
            Case c(i, old, turned, 1);
            c.peer.silent = true;
            auto &l = c.t->link_;
            using Q = typename std::remove_reference_t<decltype(l)>::Question;
            unsigned asked = 0;
            c.m->tick = [&] {
                if (c.m->marks.empty() || c.m->marks.back() != "waits for questions" || l.question.state == Q::Asked) return;
                if (l.question.state == Q::Answered && asked < 4) must(l.question.good == (asked != 2));
                Q q;
                if (asked == 0) { q.route = 0; q.space = 2; q.words = 2; q.at = 0; }
                else if (asked == 1) { must(l.question.data[0] == c.m->root(i, 2, 0, 0) && l.question.data[1] == c.m->root(i, 2, 0, 1)); q.route = 2; q.space = 2; q.words = 1; }     // it says nothing
                else if (asked == 2) { q.route = 0; q.space = 9; q.words = 1; q.go = false; c.peer.silent = false; q.space = 4; q.at = 0x18; }
                else q.go = true;
                q.state = Q::Asked;
                l.question = q;
                ++asked;
            };
            l.asks = true;
            if (!c.go()) { fputs(c.m->said.c_str(), stderr); abort(); }
            c.m->tick = [] {};
            must(asked == 4);
            c.says({"device step=read-cs", "get 2 2 0 0 no answer", "get 0 4 0 18 = ", "device step=ok"});
            c.back();
            l.asks = false;
            ++good;
        }
        {   // A device without PCIe.
            Case c(i, old, turned, 1);
            c.peer.adapter[(old ? 8 : 3) << 16 | 2] = 0;
            must(!c.t->join(i, c.f.data(), uint32_t(c.f.size()), sum, [&](auto &ear, auto) { return throughTunnel(*c.m, i, c.t->link_, ear, c.t->root, [] { must(false); return true; }); }));
            c.says({"no PCIe in the device"});
            must(c.m->path[i].empty() && c.peer.path.empty());
            c.back();
            ++bad;
        }
        {   // It leaves USB 3 a little later; and its slow side may stay. In the meantime nobody else turns the PHY.
            Case c(i, old, turned, 1);
            c.m->usb[i][0x430] |= 1;
            c.m->usb[i][0x440] |= 1;
            c.m->tick = [&c] { if (c.m->us > 300000) c.m->usb[c.i][0x440] &= ~1u; if (c.t->router[c.i].taken) must(c.t->turn(c.i, !c.peer.turned) == -10); };
            must(c.go());
            c.m->tick = [] {};
            c.back();
            ++good;
        }
    }
    printf("usb4 link: %u devices, %u failures, %u refusals\n", good, bad, refused);
}
