// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// What the driver does when it is asked (drivers/usb4/Usb4Trial.h), on the model of the whole machine (Machine.h).
#include "Machine.h"

int main()
{
    // Looking changes nothing, with and without power, and says neither the chip's number nor anything too long.
    for (unsigned dark = 0; dark < 4; ++dark) {
        auto m = std::make_unique<Machine>();
        if (dark == 1) m->chip[0].gcc[port[0].usb30Gdscr] = 0;
        if (dark == 2) m->chip[1].gcc[port[1].usb3Aux] = 0;
        if (dark == 3) m->chip[1].tcsr[port[1].clkref] = 0;
        auto t = std::make_unique<Trial<Machine>>(*m);
        t->look();
        must(!m->writes && !m->used && m->marks.empty() && m->said.size() < 6000);
        must(m->has("chip form=19 kind=700") && !m->has("12345678") && m->has("soccp: partition of 40960 bytes, link 32/16384/16384"));
        must(m->has("port=0 phy not looked at") == (dark == 1) && m->has("port=1 phy not looked at") == (dark > 1) && m->has("port=0 USB 3 cannot be asked") == (dark == 1));
    }
    for (unsigned i = 0; i < ports; ++i) {
        asked = &port[i];
        const auto f = program(port[i]);
        auto go = [&](Machine &m, Trial<Machine> &t) { m.acting = i; return t.attempt(i, f.data(), uint32_t(f.size()), sum); };
        {   // Twice: it answers, and all is as before, but for the bank's registers, which nobody reads while it is off.
            auto m = std::make_unique<Machine>();
            const Chip was = m->chip[i];
            const auto other = m->chip[!i].phy;
            auto t = std::make_unique<Trial<Machine>>(*m);
            for (unsigned again = 0; again < 2; ++again) {
                m->said.clear();
                m->marks.clear();
                if (!go(*m, *t)) { fputs(m->said.c_str(), stderr); abort(); }
                must(m->has("maker=05c6 product=0938") && m->has("adapters=6") && m->has("adapter=5 type=200101") && m->has("wrong=0") && m->has(", good"));
                must(m->said.size() < 4500 && m->marks.size() == 20 && m->marks[13] == "stream" && m->marks.back() == "off");
                must(count(m->smmu) == 2 && !m->held && m->used == 32768 && m->smmu[0x1000 + 4 * 111] == 0x20000);
                same(was.phy, m->chip[i].phy, {0x10c}, "phy");
                same(was.tlmm, m->chip[i].tlmm, {}, "pads");
                must(m->chip[!i].phy == other && !m->chip[i].tcsr[route]);
            }
            must(m->questions > 4000);
        }
        // Refused, with nothing written.
        auto refused = [&](const char *why, auto change) {
            auto m = std::make_unique<Machine>();
            change(*m);
            auto t = std::make_unique<Trial<Machine>>(*m);
            must(!go(*m, *t) && !m->writes && m->marks.size() < 2);
            if (!m->has(why)) { fputs(m->said.c_str(), stderr); abort(); }
        };
        refused("something is plugged in", [&](Machine &m) { m.usb[i][0x430] |= 1; });
        refused("something is plugged in", [&](Machine &m) { m.usb[i][0x440] |= 1; });
        refused("cannot be asked", [&](Machine &m) { m.chip[i].gcc[port[i].usb30Gdscr] = 0; });
        refused("cannot be asked", [&](Machine &m) { m.usb[i][0] = UINT32_MAX; });
        refused("the chip's number", [&](Machine &m) { m.word(0x1000 + 48 + 96, 0); });
        refused("no memory", [&](Machine &m) { m.limit = 16384; });
        // It goes wrong on the way: said, and everything given back.
        auto bad = [&](const char *why, auto change) {
            auto m = std::make_unique<Machine>();
            change(*m);
            const Chip was = m->chip[i];
            const unsigned slots = count(m->smmu);
            auto t = std::make_unique<Trial<Machine>>(*m);
            must(!go(*m, *t) && m->has("not good") && m->marks.back() == "off" && count(m->smmu) == slots && !m->held);
            if (!m->has(why)) { fputs(m->said.c_str(), stderr); abort(); }
            same(was.phy, m->chip[i].phy, {0x10c}, "phy");
        };
        bad("stream=1", [&](Machine &m) { m.slot(9, port[i].stream, 80); });                                // the firmware has the stream
        bad("refused: 1", [&](Machine &m) { m.smmu[0x24] = 1; });                                          // another SMMU than the one we know
        bad("no answer", [&](Machine &m) { m.mute = true; });
        bad("wrong=8", [&](Machine &m) { m.spoil = 100; });
        bad("adapters do not fit", [&](Machine &m) { m.odd = true; });
        bad("adapter=6 00000000 000e0101", [&](Machine &m) { m.odd = true; });
        bad("at=\"microcontroller\"", [&](Machine &m) { m.chip[i].fault = "microcontroller"; });
    }
    for (unsigned i = 0; i < ports; ++i) {
        // The PHY goes with the plug, but never under a device on the fast side, nor without power.
        auto m = std::make_unique<Machine>();
        m->acting = i;
        auto &phy = m->chip[i].phy;
        auto t = std::make_unique<Trial<Machine>>(*m);
        t->follow();                                                    // nothing is known yet
        auto &l = t->plugged_;
        l.ucsi.step = x1e_batt::UcsiSession::Idle;
        l.ucsi.numConn = 2;
        t->asked = 2;
        auto plug = [&](bool there, bool over) { l.state[i][0] = there ? 1u << 19 : 0; l.state[i][2] = over ? 1u << 22 : 0; m->us += 50000; t->follow(); };
        plug(true, false);
        must(phy[0x10] == 2);
        plug(false, false); plug(true, true);
        must(phy[0x10] == 3 && m->has("turned=1 rc=1"));
        plug(false, true);
        must(phy[0x10] == 3);                                           // it stays until the next plug
        const auto before = m->writes;
        plug(true, true); plug(true, true);
        must(m->writes == before);
        plug(false, true); m->usb[i][0x440] |= 1; plug(true, true);         // the firmware or we had it right already
        must(m->writes == before && !m->has("rc=-11"));
        plug(false, true); plug(true, false);
        must(phy[0x10] == 3 && m->writes == before && m->has("rc=-11"));
        plug(false, false); m->usb[i][0x440] &= ~1u; m->chip[i].gcc[port[i].phyGdscr] = 0; plug(true, false);
        must(phy[0x10] == 3 && m->writes == before && m->has("rc=-10"));
        m->chip[i].gcc[port[i].phyGdscr] = 1u << 31; plug(false, false); plug(true, false);
        must(phy[0x10] == 2 && t->turn(2, true) == -10);
    }
    printf("usb4 trial: looks, 4 tries, 12 refusals, 14 failures\n");
}
