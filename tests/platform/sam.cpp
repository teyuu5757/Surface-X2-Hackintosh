// SPDX-License-Identifier: MIT
#include "../../platform/sam/Sam.h"
#include <array>
#include <cassert>
#include <cstring>
#include <deque>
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
    unsigned sensors = 0x8005, refused = 0;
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
        assert(n == 18 && p[2] == 0x80 && p[10] == 1 && p[11] == 0);
        if (mode == Silent) return true;
        Bytes ack(10);
        seal(ack.data(), mode == Nak ? 4 : 0x40, p[5], 0);
        queue(ack);
        if (mode == Nak) return true;
        const uint8_t cid = p[15];
        const bool temp = p[9] == 3;
        assert((temp && ((cid == 4 && !p[12]) || (cid == 1 && p[12] && p[12] <= 16))) ||
               (p[9] == 1 && !p[12] && (cid == 19 || cid == 0x34 || cid == 0x16 || cid == 0x15 || cid == 0x33)) ||
               (p[9] == 2 && p[12] == 1 && (cid == 1 || cid == 2 || cid == 3 || cid == 13)));
        const bool notice = p[9] == 1 && cid != 19;
        unsigned size = mode == Short ? (notice ? 4 : 1) : notice ? 1 : temp ? 2 : cid == 2 ? 119 : cid == 3 ? 16 : 4;
        Bytes reply(18 + size);
        memcpy(reply.data() + 8, p + 8, 8);
        reply[10] = 0;
        reply[11] = 1;
        auto *body = reply.data() + 16;
        if (mode != Short && temp) {
            put16(body, cid == 4 ? sensors : p[12] == 16 ? 0xffff : p[12] == 3 ? 2721 : 3015);
        } else if (mode != Short) {
            if (cid == 19) write32(body, 0x02010507);
            if (notice) body[0] = cid == refused;
            if (cid == 1) write32(body, mode == Missing ? 0x0f : 0x1f);
            if (cid == 2) {
                write32(body + 5, 55000); write32(body + 9, 50000);
                write32(body + 17, 12000); write32(body + 29, 180);
                memset(body + 61, 0xcc, 58);
            }
            if (cid == 3) {
                write32(body, 1); write32(body + 4, 12000);
                write32(body + 8, 30000); write32(body + 12, 12000);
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
    w.ac = {2, 2};
    assert(sample(l, pack, v, false) == BadAdapter);
    r = {};
    assert(pack.parse(r) == BadInfo);
    write32(r.bytes + 9, 6000);
    write32(r.bytes + 1, 2);
    assert(pack.parse(r) == BadInfo);
    write32(r.bytes + 1, 1);
    assert(pack.parse(r) == Ok);
    r = {};
    write32(r.bytes + 8, UINT32_MAX);
    assert(v.parse(pack, r, 1) == BadCapacity);
    write32(r.bytes + 8, 6001);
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
