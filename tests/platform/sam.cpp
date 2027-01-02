// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#include "../../platform/sam/Sam.h"
#include <array>
#include <cassert>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

using namespace sam;
using Bytes = std::vector<uint8_t>;

static void write32(uint8_t *p, uint32_t v)
{
    for (unsigned i = 0; i < 4; ++i) p[i] = v >> (8 * i);
}

struct Wire {
    uint64_t clock = 0;
    std::deque<uint8_t> input;
    std::deque<unsigned> ac;
    unsigned sensors = 0x8005, refused = 0, rpm = 0, profile = 0, silentOrders = 0, time = 0;
    std::string names[17];                  // what the sensors are called
    unsigned rest = 30000, state = 1;       // of the battery
    uint8_t serial = 0xcc;
    bool keeps = false;                     // reports the profile it was given
    std::vector<Bytes> writes;
    enum Mode { Good, Silent, Nak, Short, Wrong, Damaged, Missing, Garbage, NoTx } mode = Good;
    uint64_t us() { return clock; }
    void wait(uint64_t) { clock += 100; }
    int read(uint8_t &b) {
        if (input.empty()) return 0;
        b = input.front();
        input.pop_front();
        return 1;
    }
    void queue(const Bytes &data) { input.insert(input.end(), data.begin(), data.end()); }
    bool send(const uint8_t *p, unsigned n) {
        if (mode == NoTx) return false;
        writes.emplace_back(p, p + n);
        if (n == 10) {
            assert((p[2] == 4 || p[2] == 0x40) && !le16(p + 3));
            return true;
        }
        // 27.3-0.1.14 and before had questions alone. An order has a value behind the command, and gets an acknowledgement and no more.
        const bool order = (p[9] == 3 && p[15] == 3) || (p[9] == 5 && p[15] == 0x0e);
        const unsigned value = order ? p[9] == 3 ? 4 : 1 : 0;
        assert(n == 18 + value && le16(p + 3) == 8 + value && le16(p + 16 + value) == crc(p + 8, 8 + value));
        assert(p[2] == 0x80 && p[10] == 1 && p[11] == 0 && (!order || p[12] == (p[9] == 5)));
        if (mode == Silent) return true;
        Bytes ack(10);
        seal(ack.data(), mode == Nak ? 4 : 0x40, p[5], 0);
        queue(ack);
        if (order && silentOrders) { --silentOrders; input.clear(); return true; }
        if (mode == Nak) return true;
        if (order) {
            if (p[9] == 3 && keeps) profile = le32(p + 16);
            return true;
        }
        const uint8_t cid = p[15];
        const bool temp = p[9] == 3;
        assert((temp && ((cid == 4 && !p[12]) || (cid == 2 && !p[12]) || ((cid == 1 || cid == 0x0e) && p[12] && p[12] <= 16))) || (p[9] == 5 && cid == 1 && p[12] == 1) ||
               (p[9] == 1 && !p[12] && (cid == 0x10 || cid == 19 || cid == 0x34 || cid == 0x16 || cid == 0x15 || cid == 0x33)) ||
               (p[9] == 2 && p[12] == 1 && (cid == 1 || cid == 2 || cid == 3 || cid == 13)));
        const bool notice = p[9] == 1 && cid != 19 && cid != 0x10;
        unsigned size = mode == Short ? (notice ? 4 : 1) : notice ? 1 : temp ? (cid == 2 ? 8 : cid == 0x0e ? 21 : 2) : p[9] == 5 ? 2 : cid == 2 ? 119 : cid == 3 ? 16 : 4;
        Bytes reply(18 + size);
        memcpy(reply.data() + 8, p + 8, 8);
        reply[10] = 0;
        reply[11] = 1;
        auto *body = reply.data() + 16;
        if (mode != Short && p[9] == 5) put16(body, rpm);
        else if (mode != Short && temp && cid == 2) write32(body, profile);
        else if (mode != Short && temp && cid == 0x0e) {
            memset(body, 0xee, 3);
            memcpy(body + 3, names[p[12]].data(), std::min<size_t>(18, names[p[12]].size()));
        } else if (mode != Short && temp) {
            put16(body, cid == 4 ? sensors : p[12] == 16 ? 0xffff : p[12] == 3 ? 2721 : 3015);
        } else if (mode != Short) {
            if (cid == 19) write32(body, 0x02010507);
            if (cid == 0x10) write32(body, time);
            if (notice) body[0] = cid == refused;
            if (cid == 1) write32(body, mode == Missing ? 0x0f : 0x1f);
            if (cid == 2) {
                write32(body + 5, 55000); write32(body + 9, 50000);
                write32(body + 17, 12000); write32(body + 29, 180);
                memset(body + 61, 0xcc, 58); body[92] = serial;
            }
            if (cid == 3) {
                write32(body, state); write32(body + 4, 12000);
                write32(body + 8, rest); write32(body + 12, 12000);
            }
            if (cid == 13 && !ac.empty()) { write32(body, ac.front()); ac.pop_front(); }
        }
        if (mode == Garbage) queue({0x01, 0xaa, 0x55, 0x80, 0xaa, 0x55, 1, 2, 3, 4, 5, 6, 7});
        if (mode == Wrong) {
            for (unsigned off : {9, 10, 11, 12, 13, 15}) {
                reply[off] ^= 1;
                seal(reply.data(), 0x80, 0x61, size + 8);
                queue(reply);
                reply[off] ^= 1;
            }
            return true;
        }
        seal(reply.data(), 0x80, 0x61, size + 8);
        if (mode == Damaged) reply.back() ^= 1;
        queue(reply);
        return true;
    }
};

int main()
{
    {   // The short question of a machine that sleeps, through a link of its own that goes on with the numbers of the driver's.
        Wire wire;
        Link<Wire> link(wire);
        Pack pack{};
        Sample v{};
        wire.ac = {0, 0};
        assert(!sample(link, pack, v, true) && v.percent == 60);
        Link<Wire> other(wire);
        other.sequence = link.sequence;
        other.request = link.request;
        const uint8_t last = wire.writes[wire.writes.size() - 2][5];
        const auto ask = [&](bool whole, unsigned questions) {
            const size_t before = wire.writes.size();
            bool on = false;
            unsigned percent = 101;
            const Error e = glance(other, pack, whole, on, percent);
            size_t asked = 0;
            for (size_t i = before; i < wire.writes.size(); ++i) asked += wire.writes[i].size() == 18;
            assert(asked == questions);
            return std::array<unsigned, 3>{unsigned(e), unsigned(on), percent};
        };
        wire.ac = {0};
        assert((ask(false, 2) == std::array<unsigned, 3>{Ok, 0, 60}) && wire.writes[wire.writes.size() - 4][5] == uint8_t(last + 1));
        wire.ac = {1};
        assert((ask(false, 1) == std::array<unsigned, 3>{Ok, 1, 101}));
        wire.ac = {1};
        assert((ask(true, 2) == std::array<unsigned, 3>{Ok, 1, 60}));
        wire.ac = {0};
        pack.valid = false;                                 // a little more than full: no question about the pack is asked for it
        wire.rest = 50010;
        assert((ask(false, 2) == std::array<unsigned, 3>{Ok, 0, 100}));
        wire.ac = {UINT32_MAX};
        assert(ask(false, 1)[0] == BadAdapter);
        pack = {};
        wire.ac = {0};
        assert(ask(false, 2)[0] == BadCapacity);            // nothing is known of the pack
        wire.mode = Wire::Silent;
        const uint64_t from = wire.clock;
        assert(ask(false, 3)[0] == NoReply && wire.clock - from < 500000);
    }
    {
        Wire sensor;
        Thermal t{};
        Link<Wire> link(sensor);
        Reply reply{};
        assert(link.query(Temperature, reply) == Rejected);
        assert(link.query(Temperature, reply, 17) == Rejected);
        assert(link.query(ThermalMask, reply, 1) == Rejected && sensor.writes.empty());
        unsigned observations = 0;
        auto log = [&](unsigned i, unsigned v, int c, unsigned e) {
            ++observations;
            if (i == 1) assert(!e && v == 3015 && c == 284);
            if (i == 3) assert(!e && c == -10);
            if (i == 16) assert(e == 13 && !c);
        };
        t.poll(link, log);
        assert(t.valid == 5 && t.cursor == 3 && observations == 3);
        t.poll(link, log);
        assert(!t.cursor && t.valid == 5 && t.failed == 0x8000 && observations == 4);
        sensor.mode = Wire::Silent;
        t.poll(link, log);
        assert(t.errors == 1 && !t.valid && !t.mask && link.counts.timeout == 1 && !link.counts.retries);
        sensor.mode = Wire::Good;
        sensor.sensors = 0;
        t.poll(link, log);
        assert(!t.mask && !t.cursor && t.errors == 2);
        Pack pack{}; Sample sampleAfterFailure{};
        assert(sample(link, pack, sampleAfterFailure, true) == Ok);
    }
    Wire w;
    Link<Wire> l(w);
    l.sequence = 42;
    Reply r{};
    assert(l.query(Version, r) == Ok && le32(r.bytes) == 0x02010507);
    // Independent CRC-16/CCITT-FALSE check vectors.
    assert(w.writes[0] == Bytes({0xaa,0x55,0x80,8,0,42,0x71,0x75,0x80,1,1,0,0,1,1,0x13,0x2d,0x17}));
    assert(w.writes[1][2] == 0x40 && w.writes[1][5] == 0x61 && l.counts.ack == 1);
    l.request = 0xffff;
    l.sequence = 255;
    w.mode = Wire::Garbage;
    assert(l.query(Version, r) == Ok && l.counts.badHeader && l.request == 256 && !l.sequence);
    for (auto mode : {Wire::Silent, Wire::Nak, Wire::Short, Wire::Wrong, Wire::Damaged, Wire::NoTx}) {
        Wire f;
        f.mode = mode;
        Link<Wire> link(f);
        auto result = link.query(Version, r);
        if (mode == Wire::NoTx) { assert(result == TxFailed); continue; }
        if (mode == Wire::Short) { assert(result == BadSize); continue; }
        assert(result == (mode == Wire::Nak ? Rejected : NoReply));
        assert(link.counts.tx == 3 && link.counts.retries == 2 && f.clock <= 225300);
        if (mode == Wire::Wrong) assert(link.counts.mismatch == 15 && link.counts.other == 3);
        if (mode == Wire::Damaged) assert(link.counts.badPayload == 3 && f.writes.back()[2] == 4);
        for (auto &msg : f.writes)
            if (msg.size() == 18) assert(msg == f.writes.front());
    }
    // 27.3-0.1.7. Linux's four notices, byte for byte, each once when all goes well, and the second whatever became of the first.
    for (auto [one, two, a, b] : {std::array<unsigned, 4>{Awake, ScreenOn, 0x34, 0x16}, {ScreenOff, Asleep, 0x15, 0x33}}) {
        for (auto mode : {Wire::Good, Wire::Silent, Wire::Nak, Wire::Short, Wire::NoTx}) {
            Wire f;
            f.mode = mode;
            Link<Wire> link(f);
            const unsigned errors = notify(link, Query(one), Query(two));
            const unsigned each = mode == Wire::Silent ? NoReply : mode == Wire::Nak ? Rejected : mode == Wire::Short ? BadSize : mode == Wire::NoTx ? TxFailed : Ok;
            assert(errors == (each | each << 4) && f.clock <= 2 * 225300);
            std::vector<unsigned> seen;
            for (auto &msg : f.writes)
                if (msg.size() == 18) {
                    assert(msg[8] == 0x80 && msg[9] == 1 && msg[10] == 1 && !msg[11] && !msg[12]);
                    if (seen.empty() || seen.back() != msg[15]) seen.push_back(msg[15]);
                }
            assert(mode == Wire::NoTx ? seen.empty() : (seen == std::vector<unsigned>{a, b}));
        }
        Wire f;
        f.refused = a;
        Link<Wire> link(f);
        assert(notify(link, Query(one), Query(two)) == Rejected);
    }
    // The fan. The bytes are Linux's (surface_platform_profile.c, surface_fan.c): thermal profile 1 and fan profile 2 are "balanced".
    {
        Wire f;
        Link<Wire> link(f);
        Fan fan{};
        f.silentOrders = 2;                                     // twice without an acknowledgement, as on a noisy line
        fan.begin(link);
        assert(fan.begun && !fan.reported && fan.given == Fan::Balanced && !fan.failed && !fan.error && !fan.rpm && fan.readings == 1);
        std::vector<Bytes> asked;
        for (auto &m : f.writes) if (m.size() > 10 && (asked.empty() || Bytes(asked.back().begin() + 8, asked.back().end() - 2) != Bytes(m.begin() + 8, m.end() - 2))) asked.push_back(m);
        assert(asked.size() == 4 && link.counts.retries == 2);
        auto is = [](const Bytes &m, unsigned category, unsigned instance, unsigned id, Bytes value) {
            return m.size() == 18 + value.size() && m[8] == 0x80 && m[9] == category && m[10] == 1 && !m[11] && m[12] == instance && m[15] == id && Bytes(m.begin() + 16, m.end() - 2) == value;
        };
        assert(is(asked[0], 5, 1, 1, {}) && is(asked[1], 3, 0, 2, {}) && is(asked[2], 3, 0, 3, {1, 0, 0, 0}) && is(asked[3], 5, 1, 0x0e, {2}));
        // The other three, and nothing else.
        for (auto [profile, thermal] : {std::array<unsigned, 2>{Fan::Quiet, 2}, {Fan::Better, 3}, {Fan::Best, 4}}) {
            f.writes.clear();
            assert(fan.set(link, profile) && fan.given == profile && f.writes.size() == 2);
            assert(is(f.writes[0], 3, 0, 3, {uint8_t(thermal), 0, 0, 0}) && is(f.writes[1], 5, 1, 0x0e, {uint8_t(profile)}));
        }
        f.writes.clear();
        assert(!fan.set(link, 0) && !fan.set(link, 5) && link.order(SetFanProfile, 0) == Rejected && link.order(SetThermalProfile, 5) == Rejected &&
               link.order(Order(2), 1) == Rejected && f.writes.empty() && fan.given == Fan::Best);
        // The line is worth writing when the fan starts and when it stops, and standing still is no fault. Nothing but questions meanwhile.
        for (auto [speed, news] : {std::array<unsigned, 2>{0, 0}, {2900, 1}, {3100, 0}, {0, 1}, {0, 0}}) {
            f.rpm = speed;
            assert(fan.read(link) == bool(news) && fan.rpm == speed && !fan.error);
        }
        for (auto &m : f.writes) assert(m.size() == 10 || is(m, 5, 1, 1, {}));
    }
    for (unsigned before : {4u, 1u, 77u}) {   // Whatever is left from Windows or the last start: "balanced", in both parts, once.
        Wire f;
        f.profile = before; f.keeps = true; f.rpm = 2200;
        Link<Wire> link(f);
        Fan fan{};
        fan.begin(link);
        assert(fan.reported == before && fan.given == Fan::Balanced && !fan.failed && fan.rpm == 2200 && f.profile == 1);
        unsigned orders = 0;
        for (auto &m : f.writes) orders += m.size() > 18;
        assert(orders == 2);
        fan.ask(link);
        assert(fan.reported == 1);
    }
    {
        // The modes: one change is two orders, thermal first, and a mode that stays is none. The Wire keeps the SAM's own number: 1 balanced, 4 best.
        Wire f;
        f.profile = 1; f.keeps = true;
        Link<Wire> link(f);
        Fan fan{};
        assert(!fan.follow(link, true) && f.writes.empty());     // not before the SAM has answered
        fan.begin(link);
        const auto orders = [&] { unsigned n = 0; for (auto &m : f.writes) n += m.size() > 18; f.writes.clear(); return n; };
        (void)orders();
        for (bool most : {false, true, true, false, false, true, false}) {
            const bool change = most != (f.profile == 4);
            assert(fan.follow(link, most) == change && orders() == (change ? 2u : 0u) && f.profile == (most ? 4 : 1) && fan.given == unsigned(most ? Fan::Best : Fan::Balanced));
        }
        // By hand: it stays while the mode stays, in both, and the next change of the mode counts again.
        assert(fan.set(link, Fan::Quiet) && !fan.follow(link, false) && f.profile == 2 && fan.follow(link, true) && f.profile == 4);
        assert(fan.set(link, Fan::Quiet) && !fan.follow(link, true) && f.profile == 2 && fan.follow(link, false) && f.profile == 1);
        // It refuses: three times and no more, and balanced is ordered afterwards, for a part may have taken the other.
        (void)orders();
        f.mode = Wire::Nak;
        unsigned tried = 0;
        for (unsigned i = 0; i < 20; ++i) tried += fan.follow(link, true);
        assert(tried == Fan::tries && !fan.followed);
        f.mode = Wire::Good;
        assert(!fan.follow(link, true) && fan.follow(link, false) && f.profile == 1 && !fan.follow(link, false) && fan.follow(link, true) && f.profile == 4);
    }
    for (auto mode : {Wire::Silent, Wire::Nak, Wire::Short, Wire::Wrong, Wire::Damaged, Wire::NoTx}) {      // no fan to talk to: nothing is ordered, and soon nothing asked
        Wire f;
        f.mode = mode;
        Link<Wire> link(f);
        Fan fan{};
        fan.begin(link);
        assert(fan.reported == Fan::unknown && !fan.given && !fan.failed && fan.error && f.clock <= 2 * 75100);
        for (unsigned i = 0; i < 5; ++i) assert(!fan.read(link) && !fan.follow(link, i & 1));
        const auto asked = f.writes.size();
        assert(!fan.read(link) && f.writes.size() == asked && fan.misses == Fan::tries);
        // Ordered all the same, the errors of both are kept.
        if (mode == Wire::Silent) assert(!fan.set(link, Fan::Best) && fan.failed == NoReply && !fan.given);
        if (mode == Wire::Nak) { assert(!fan.set(link, Fan::Best) && fan.failed == Rejected); }
    }
    // The sensors' names: each channel that there is, once.
    {
        Wire f;
        f.names[1] = "I_CPU"; f.names[3] = "V_Batt1"; f.names[16] = "ABCDEFGHIJKLMNOPQRSTUV";
        Link<Wire> link(f);
        SensorNames names{};
        Error error = Ok;
        assert(link.query(SensorName, r = Reply{}, 0) == Rejected && link.query(SensorName, r, 17) == Rejected && f.writes.empty());
        assert(names.next(link, 0x8005, error) == 1 && !error && !strcmp(names.name, "I_CPU") && !names.battery);
        assert(names.next(link, 0x8005, error) == 3 && !error && !strcmp(names.name, "V_Batt1") && names.battery == 3);
        assert(names.next(link, 0x8005, error) == 16 && !error && !strcmp(names.name, "ABCDEFGHIJKLMNOPQR") && names.battery == 3);
        const auto asked = f.writes.size();
        assert(!names.next(link, 0x8005, error) && !names.next(link, 0, error) && f.writes.size() == asked);
        for (auto &m : f.writes) if (m.size() > 10) assert(m[9] == 3 && m[15] == 0x0e && m.size() == 18);
        f.names[2] = "x y";                 // no name after something that is no letter
        assert(names.next(link, 2, error) == 2 && !strcmp(names.name, "x"));
        f.mode = Wire::Nak;
        assert(names.next(link, 8, error) == 4 && error == Rejected && !names.name[0]);
        assert(!names.next(link, 8, error));
    }
    // The time. Begin: 2026-12-02 08:26:40 UTC, where the kernel starts; five seconds after the start.
    {
        constexpr uint64_t begin = Calendar::begin;
        auto result = [](Wire::Mode mode, uint32_t time, uint64_t now, uint64_t up) {
            Wire f;
            f.mode = mode;
            f.time = time;
            Link<Wire> link(f);
            Calendar c{};
            const bool set = c.start(link, now, up);
            assert(set == (c.state == Calendar::Set) && f.clock <= 75100);
            for (auto &m : f.writes) if (m.size() > 10) assert(m.size() == 18 && m[9] == 1 && m[10] == 1 && !m[12] && m[15] == 0x10);      // one question, never an order
            if (set) assert(c.sam == time && !c.error);
            return c.state;
        };
        assert(result(Wire::Good, 1798608000, begin + 5, 5) == Calendar::Set);          // 2026-12-30
        assert(result(Wire::Good, 1798608000, begin + 7, 5) == Calendar::Set && result(Wire::Good, 1798608000, begin + 8, 5) == Calendar::Kept);
        assert(result(Wire::Good, 1798608000, 1798607000, 5) == Calendar::Kept);        // the network was first
        assert(result(Wire::Good, 1798608000, 1, 5) == Calendar::Kept);                 // another kernel, another beginning
        for (uint32_t bad : {0u, 1u, 1577836800u, uint32_t(begin), uint32_t(begin + 5), Calendar::newest + 1, UINT32_MAX}) assert(result(Wire::Good, bad, begin + 5, 5) == Calendar::Implausible);
        assert(result(Wire::Good, Calendar::newest, begin + 5, 5) == Calendar::Set && Calendar::newest > Calendar::begin);
        for (auto mode : {Wire::Silent, Wire::Nak, Wire::Short, Wire::Wrong, Wire::Damaged, Wire::NoTx}) assert(result(mode, 1798608000, begin + 5, 5) == Calendar::Unanswered);
    }
    Pack pack{};
    Sample v{};
    w.mode = Wire::Missing;
    assert(sample(l, pack, v, false) == Absent && !pack.valid);
    w.mode = Wire::Good;
    w.ac = {1, 0, 0, 0};
    assert(sample(l, pack, v, false) == Ok && w.ac.empty() && !v.external);
    assert(pack.full == 50000 && pack.cycles == 180 && v.percent == 60 && v.current.milliamps == -1000);
    w.ac = {1, 0, 1, 0};
    assert(sample(l, pack, v, false) == Unstable);
    w.ac = {1, 1};
    assert(sample(l, pack, v, false) == Ok && v.external && v.state == 1);
    // Any number is a yes, but not the one that says "unknown".
    w.ac = {2, 2};
    assert(sample(l, pack, v, false) == Ok && v.external && v.adapter == 2);
    w.ac = {UINT32_MAX, UINT32_MAX};
    assert(sample(l, pack, v, false) == BadAdapter);
    for (auto [says, on, error] : {std::array<unsigned, 3>{0, 0, Ok}, {1, 1, Ok}, {2, 1, Ok}, {UINT32_MAX, 1, BadAdapter}}) {
        bool answer = !on;
        w.ac = {says};
        assert(adapter(l, answer) == Error(error) && answer == bool(on) && w.ac.empty());
    }
    // A little more than full counts as full, and the pack is asked for its figures again; much more is a fault.
    w.rest = 50400; w.state = 2;
    assert(sample(l, pack, v, false) == Ok && v.over && v.remaining == 50000 && v.percent == 100 && !pack.valid && pack.full == 50000);
    w.rest = 50000;
    assert(sample(l, pack, v, false) == Ok && !v.over && pack.valid && v.percent == 100);
    w.rest = 56251;
    assert(sample(l, pack, v, false) == BadCapacity);
    // The charge is limited on purpose: a state like others. So is one with bits that nobody knows.
    w.rest = 40000; w.state = 8;
    assert(sample(l, pack, v, false) == Ok && v.state == 8 && v.percent == 80);
    w.state = 0x100;
    assert(sample(l, pack, v, false) == Ok && !v.state);
    w.rest = 30000; w.state = 1;
    // What is kept of the pack's serial number is a number that changes with it, and nothing of it stays in the buffer.
    const uint32_t mark = l.mark;
    assert(mark && sample(l, pack, v, true) == Ok && l.mark == mark);
    w.serial = 0xcd;
    assert(sample(l, pack, v, true) == Ok && l.mark != mark);
    assert(l.query(Info, r) == Ok);
    for (uint8_t b : l.receiver.frame) assert(!b);
    r = {};
    assert(pack.parse(r) == BadInfo);
    write32(r.bytes + 9, 6000);
    write32(r.bytes + 1, 2);
    assert(pack.parse(r) == BadInfo);
    write32(r.bytes + 1, 1);
    assert(pack.parse(r) == Ok);
    w.serial = 0xcc;
    r = {};
    write32(r.bytes + 8, UINT32_MAX);
    assert(v.parse(pack, r, 1) == BadCapacity);
    write32(r.bytes + 8, 6751);
    assert(v.parse(pack, r, 1) == BadCapacity);
    write32(r.bytes + 8, 3000);
    write32(r.bytes, 3);
    assert(v.parse(pack, r, 1) == BadState);
    write32(r.bytes, 2);
    write32(r.bytes + 4, 1500);
    assert(v.parse(pack, r, 1) == Ok && v.current.milliamps == 1500 && v.percent == 50);
    write32(r.bytes + 4, UINT32_MAX);
    assert(v.parse(pack, r, 1) == Ok && !v.current.valid);
    // Noise must never escape the fixed receive buffer.
    Receiver receiver{};
    Counters counts{};
    unsigned seed = 17;
    for (unsigned i = 0; i < 500000; ++i) {
        seed = seed * 1664525u + 1013904223u;
        receiver.push(i % 13 == 0 ? 0xaa : i % 13 == 1 ? 0x55 : seed >> 24, counts);
    }
}
