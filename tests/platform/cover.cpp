// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The keyboard cover (platform/sam/Cover.h) over the link (Sam.h) on a model of the SAM: it answers what it is asked, sends events whenever it likes,
// also in the middle of an answer, and sends one again whose acknowledgement it did not get.
#include "../../platform/sam/Cover.h"
#include "../../drivers/cover/CoverMail.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <random>
#include <vector>
using namespace sam;
using Bytes = std::vector<uint8_t>;

struct Wire {
    uint64_t clock = 0;
    std::deque<uint8_t> input;
    bool attached = false, knows = true, silent = false, noPad = false;
    Bytes report[2];
    uint8_t sequence = 0x10;
    std::vector<uint8_t> acknowledged;
    struct Request { uint8_t category, target, instance, id; Bytes value; };
    std::vector<Request> requests;
    std::map<unsigned, bool> subscribed;                // category << 8 | instance
    std::function<void(Request &, Bytes &)> spoil;      // changes an answer before it goes out
    std::function<void()> before, between;              // something comes before the acknowledgement, or between it and the answer
    unsigned naks = 0;

    Wire()
    {
        for (unsigned p = 0; p < 2; ++p) for (unsigned i = 0; i < (p ? 700u : 119u); ++i) report[p].push_back(uint8_t(i * 7 + p));
    }
    uint64_t us() { return clock; }
    void wait(uint64_t) { clock += 100; }
    int read(uint8_t &b)
    {
        if (input.empty()) return 0;
        b = input.front();
        input.pop_front();
        return 1;
    }
    void frame(uint8_t type, uint8_t seq, const Bytes &payload)
    {
        Bytes f(10 + payload.size());
        std::copy(payload.begin(), payload.end(), f.begin() + 8);
        seal(f.data(), type, seq, unsigned(payload.size()));
        input.insert(input.end(), f.begin(), f.end());
    }
    static Bytes command(uint8_t category, uint8_t source, uint8_t instance, uint16_t number, uint8_t id, const Bytes &data)
    {
        Bytes c = {0x80, category, 0, source, instance, uint8_t(number), uint8_t(number >> 8), id};
        c.insert(c.end(), data.begin(), data.end());
        return c;
    }
    // Returns the frame's number, by which it can be sent once more.
    uint8_t event(uint8_t category, uint8_t source, uint8_t instance, uint8_t id, const Bytes &data, int again = -1)
    {
        const uint8_t seq = again < 0 ? sequence++ : uint8_t(again);
        frame(0x80, seq, command(category, source, instance, category, id, data));
        return seq;
    }
    // As they are sent, since nobody asked for better: without a wish to be acknowledged.
    void key(const Bytes &data) { if (subscribed[0x1501]) frame(0, sequence++, command(0x15, 2, 1, 0x15, 0, data)); }
    void plug(bool in, bool say = true)
    {
        attached = in;
        if (!in) subscribed[0x1501] = subscribed[0x1503] = false;
        if (say && subscribed[0x0e00]) event(0x0e, 1, 0, 0x2c, {uint8_t(in)});
    }
    bool send(const uint8_t *p, unsigned n)
    {
        assert(p[0] == 0xaa && p[1] == 0x55 && le16(p + 3) + 10u == n && le16(p + 6) == crc(p + 2, 4) && le16(p + n - 2) == crc(p + 8, n - 10));
        if (n == 10) { if (p[2] == 0x40) acknowledged.push_back(p[5]); else { assert(p[2] == 4); ++naks; } return true; }
        assert(p[8] == 0x80 && p[11] == 0 && n <= 64);
        Request r{p[9], p[10], p[12], p[15], Bytes(p + 16, p + n - 2)};
        requests.push_back(r);
        if (silent) return true;
        const bool cover = r.category == 0x15 || r.category == 0x21;
        if (!knows && r.category == 0x0e) { frame(4, p[5], {}); return true; }
        if (cover && !attached) return true;            // there is nobody to answer
        if (before) before();
        frame(0x40, p[5], {});
        if (between) between();
        Bytes data;
        if (r.category == 0x0e) {
            assert(r.target == 1 && r.id == 0x2c && !r.instance && r.value.empty());
            data = {uint8_t(attached)};
        } else if (r.category == 1 && r.id == 0x0b) {
            assert(r.target == 1 && r.value == Bytes({0x0e, 0, 0x0e, 0, 0}));
            subscribed[0x0e00] = true;
            data = {0};
        } else if (r.category == 0x21) {
            assert(r.target == 2 && r.id == 1 && !r.instance && r.value.size() == 5 && r.value[0] == 0x15 && !r.value[1] && r.value[2] == 0x15 && !r.value[3]);
            subscribed[0x1500 | r.value[4]] = true;
            data = {0};
        } else if (r.category == 0x15 && r.id == 4) {
            assert(r.target == 2 && r.value.size() == 10 && (r.instance == 1 || r.instance == 3));
            const unsigned part = r.instance == 3, at = le32(&r.value[1]), want = le32(&r.value[5]);
            if (part && noPad) return true;
            Bytes all;
            const unsigned length = unsigned(report[part].size());
            if (r.value[0] == 0) all = {9, 0x21, 0x11, 1, uint8_t(part ? 0 : 33), 1, 0x22, uint8_t(length), uint8_t(length >> 8)};
            if (r.value[0] == 1) all = report[part];
            if (r.value[0] == 2) { all.assign(32, 0xee); all[0] = 32; all[1] = all[2] = all[3] = 0; all[4] = 0x5e; all[5] = 4; all[6] = uint8_t(0x10 + part); all[7] = 0x0c; all[8] = 7; all[9] = 1; }
            assert(want == 0x76 && at < all.size());
            const unsigned give = std::min<size_t>(want, all.size() - at);
            data = r.value;
            data[5] = uint8_t(give);
            data[9] = at + give == all.size();
            data.insert(data.end(), all.begin() + at, all.begin() + at + give);
        } else if (r.category == 0x15) {
            return true;                                // an order: the acknowledgement is all
        } else if (r.category == 2 && r.id == 13) data = {1, 0, 0, 0};
        else assert(false);
        if (spoil) spoil(r, data);
        frame(0x80, sequence++, command(r.category, r.target, r.instance, le16(p + 13), r.id, data));
        return true;
    }
};
struct Host {
    struct Device { Cover::Facts facts; Bytes descriptor; std::vector<Bytes> reports; };
    Device *devices[2]{};
    std::vector<Device> gone;
    unsigned made = 0;
    bool refuse = false;
    bool add(unsigned part, const Cover::Facts &f)
    {
        assert(!devices[part]);
        if (refuse) return false;
        ++made;
        devices[part] = new Device{f, Bytes(f.descriptor, f.descriptor + f.bytes), {}};
        return true;
    }
    void remove(unsigned part) { assert(devices[part]); gone.push_back(*devices[part]); delete devices[part]; devices[part] = nullptr; }
    void report(unsigned part, const uint8_t *bytes, unsigned size) { assert(devices[part]); devices[part]->reports.emplace_back(bytes, bytes + size); }
    ~Host() { for (auto *d : devices) delete d; }
};
struct Machine {
    Wire wire;
    Link<Wire> link{wire};
    Cover cover;
    Host host;
    unsigned lines = 0, begun = 0;
    Machine()
    {
        link.whom = this;
        link.heard = [](void *m, const Event &e) { auto *self = static_cast<Machine *>(m); self->cover.hear(e, self->now(), self->host); };
    }
    unsigned now() const { return unsigned(wire.clock / 1000); }
    // As SurfaceSAM::rest does it.
    void run(unsigned ms)
    {
        for (const unsigned end = now() + ms; now() < end;) {
            link.listen();
            lines += cover.step(link, host, now());
            wire.clock += (cover.given || cover.state == Cover::Settling ? 4 : 250) * 1000;
        }
        link.listen();
    }
    bool battery() { Reply r{}; return !link.query(Adapter, r) && le32(r.bytes) == 1; }
};

int main()
{
    {   // No cover: two requests, then one question every ten seconds. The battery is asked as before.
        Machine m;
        m.run(30000);
        assert(m.wire.requests.size() == 4 && m.cover.state == Cover::Away && !m.host.made && m.lines == 1 && m.battery());
    }
    {   // A SAM that knows of no covers is asked three times, and for nothing else. One that says nothing, too.
        for (const bool silent : {false, true}) {
            Machine m;
            m.wire.knows = false;
            m.wire.silent = silent;
            m.run(60000);
            for (const auto &r : m.wire.requests) assert(r.category == 0x0e);
            assert(m.wire.requests.size() == 9 && m.cover.state == Cover::Unasked && !m.host.made && m.lines == 3);
            m.wire.silent = false;
            assert(m.battery());
        }
    }
    for (const unsigned length : {8u, 63u, 118u, 119u, 236u, 700u, 2048u}) {
        // One that is there at the start: both devices with the descriptors byte for byte, and only then their reports.
        Machine m;
        m.wire.report[1].assign(length, 0);
        for (unsigned i = 0; i < length; ++i) m.wire.report[1][i] = uint8_t(i * 13 + (i >> 8));
        m.wire.attached = true;
        // Reports of an earlier life of the subscription, before there is anybody for them.
        m.wire.event(0x15, 2, 1, 0, {1, 2, 3});
        m.run(260);
        assert(!m.host.made && m.link.counts.events == 1);      // it needs a moment
        m.link.counts.events = 0;
        m.run(600);
        assert(m.host.made == 2 && m.cover.given == 3 && m.cover.state == Cover::Here && m.cover.arrivals == 1);
        for (unsigned p = 0; p < 2; ++p) {
            const auto &d = *m.host.devices[p];
            assert(d.descriptor == m.wire.report[p] && d.facts.vendor == 0x45e && d.facts.product == 0x0c10 + p && d.facts.version == 0x107 && d.facts.country == (p ? 0 : 33));
        }
        m.wire.event(0x15, 2, 1, 0, {1, 0, 0, 4, 0, 0, 0, 0, 0});
        m.wire.event(0x15, 2, 3, 0, Bytes(60, 0x5a));
        // Not for the system: of another instance, of the SAM's own devices, not a report, empty.
        m.wire.event(0x15, 2, 2, 0, {9});
        m.wire.event(0x15, 1, 1, 0, {9});
        m.wire.event(0x15, 2, 1, 3, {9});
        m.wire.event(0x15, 2, 1, 0, {});
        m.run(8);
        assert(m.host.devices[0]->reports == std::vector<Bytes>({{1, 0, 0, 4, 0, 0, 0, 0, 0}}) && m.host.devices[1]->reports == std::vector<Bytes>({Bytes(60, 0x5a)}));
        assert(m.cover.reports[0] == 1 && m.cover.sizes[0] == 9 && m.cover.sizes[1] == 60 && m.link.counts.events == 6);
    }
    {   // Keys while something else is asked: before the acknowledgement, between it and the answer, half of one before and the rest behind it.
        Machine m;
        m.wire.attached = true;
        m.run(1000);
        m.wire.key({1, 1});
        m.wire.between = [&] { m.wire.key({1, 2}); };
        assert(m.battery());
        m.wire.between = nullptr;
        m.wire.key({1, 3});
        std::deque<uint8_t> rest(m.wire.input.begin() + 7, m.wire.input.end());
        m.wire.input.resize(7);
        m.link.listen();
        for (auto b : rest) m.wire.input.push_back(b);
        assert(m.battery());
        // The same with a question that goes out in the middle of it.
        m.wire.key({1, 9});
        rest.assign(m.wire.input.begin() + 11, m.wire.input.end());
        m.wire.input.resize(11);
        m.wire.before = [&] { for (auto b : rest) m.wire.input.push_back(b); };
        assert(m.battery());
        m.wire.before = nullptr;
        assert(m.host.devices[0]->reports == std::vector<Bytes>({{1, 1}, {1, 2}, {1, 3}, {1, 9}}));
        m.host.devices[0]->reports.pop_back();
        // One whose acknowledgement got lost comes again, and is acknowledged again, but it is one key.
        const auto seq = m.wire.event(0x15, 2, 1, 0, {1, 4});
        m.run(4);
        const auto before = m.wire.acknowledged.size();
        m.wire.event(0x15, 2, 1, 0, {1, 4}, seq);
        m.run(4);
        assert(m.host.devices[0]->reports.size() == 4 && m.link.counts.again == 1 && m.wire.acknowledged.size() == before + 1 && m.wire.acknowledged.back() == seq);
        // A damaged one is asked for again.
        m.wire.event(0x15, 2, 1, 0, {1, 5});
        m.wire.input[m.wire.input.size() - 3] ^= 1;
        m.run(4);
        assert(m.wire.naks == 1 && m.host.devices[0]->reports.size() == 4);
        // More than the numbers that are remembered, and around their end.
        for (unsigned i = 0; i < 600; ++i) { m.wire.key({2, uint8_t(i)}); if (i % 3 == 0) m.run(4); }
        m.run(8);
        assert(m.host.devices[0]->reports.size() == 604);
        for (unsigned i = 0; i < 600; ++i) assert(m.host.devices[0]->reports[4 + i] == Bytes({2, uint8_t(i)}));
        // The light in the caps lock key.
        const uint8_t light[2] = {1, 2};
        assert(m.cover.tell(m.link, Cover::Keyboard, false, light, 2) && !m.cover.tell(m.link, 2, false, light, 2));
        const auto &r = m.wire.requests.back();
        assert(r.category == 0x15 && r.target == 2 && r.instance == 1 && r.id == 1 && r.value == Bytes({1, 2}));
        assert(m.cover.tell(m.link, Cover::Touchpad, true, light, 2) && m.wire.requests.back().id == 3 && m.wire.requests.back().instance == 3);
    }
    {   // On and off, by hand and by a cover that sits loosely; also when the word of it gets lost.
        Machine m;
        m.run(1000);
        for (unsigned i = 0; i < 5; ++i) {
            m.wire.plug(true);
            m.run(1000);
            assert(m.cover.given == 3 && m.host.made == 2 * i + 2);
            m.wire.key({7});
            m.wire.plug(false);
            m.run(300);
            assert(!m.cover.given && m.cover.state == Cover::Away && m.host.gone.size() == 2 * i + 2 && m.host.gone[2 * i].reports.size() == 1);
        }
        m.wire.plug(true); m.wire.plug(false); m.wire.plug(true); m.wire.plug(false);
        m.run(1000);
        assert(m.host.made == 10);
        m.wire.plug(true, false);
        m.run(5000); assert(m.host.made == 10 || m.cover.given == 3);
        m.run(7000); assert(m.host.made == 12 && m.cover.given == 3);
        m.wire.plug(false, false);
        m.run(11000);
        assert(!m.cover.given && m.host.gone.size() == 12 && m.battery());
        const uint8_t light[1] = {1};
        const auto asked = m.wire.requests.size();
        assert(!m.cover.tell(m.link, 0, false, light, 1) && m.wire.requests.size() == asked);
    }
    {   // Taken off while its descriptors are read, at every place.
        for (unsigned at = 1; at <= 14; ++at) {         // so many requests there are to its controller
            Machine m;
            m.run(300);
            unsigned n = 0;
            m.wire.spoil = [&](Wire::Request &r, Bytes &) { if (r.target == 2 && ++n == at) m.wire.plug(false); };
            m.wire.plug(true);
            m.run(3000);
            assert(!m.cover.given && !m.host.devices[0] && !m.host.devices[1] && m.cover.state == Cover::Away && m.host.made == m.host.gone.size());
            m.wire.spoil = nullptr;
            m.wire.plug(true);
            m.run(3000);
            assert(m.cover.given == 3 && (at > 4 || m.host.made == 2));      // the first four are the keyboard's descriptors
        }
    }
    {   // A cover without a touchpad has a keyboard all the same.
        Machine m;
        m.wire.attached = m.wire.noPad = true;
        m.run(2000);
        assert(m.cover.given == 1 && m.cover.state == Cover::Here && m.host.made == 1);
        const auto asked = m.wire.requests.size();
        m.run(5000);
        assert(m.wire.requests.size() == asked);
    }
    // Answers that are not what they should be. Three tries, then it is left alone until it is put on again; the battery does not suffer.
    const std::vector<std::function<void(Wire::Request &, Bytes &)>> wrong = {
        [](Wire::Request &r, Bytes &d) { if (r.id == 4 && r.target == 2) d[5] = d[6] = 0; },             // nothing in it
        [](Wire::Request &r, Bytes &d) { if (r.id == 4 && r.target == 2) d[5] = 0xff; },                 // more than came
        [](Wire::Request &r, Bytes &d) { if (r.id == 4 && r.target == 2) d[1] ^= 4; },                   // from another place
        [](Wire::Request &r, Bytes &d) { if (r.id == 4 && r.target == 2) d.resize(5); },
        [](Wire::Request &r, Bytes &d) { if (r.id == 4 && r.target == 2 && r.value[0] == 0) d[16] = 1; },        // no report descriptor
        [](Wire::Request &r, Bytes &d) { if (r.id == 4 && r.target == 2 && r.value[0] == 0) d[17] = d[18] = 0xff; },     // 64 KiB of it
        [](Wire::Request &r, Bytes &d) { if (r.id == 4 && r.target == 2 && r.value[0] == 0) d[17] = d[18] = 0; },
        [](Wire::Request &r, Bytes &d) { if (r.id == 4 && r.target == 2 && r.value[0] == 2) d[10] = 31; },
        [](Wire::Request &r, Bytes &d) { if (r.id == 4 && r.target == 2 && r.value[0] == 1) d[9] = 1; },         // ends too early
        [](Wire::Request &r, Bytes &d) { if (r.category == 0x21) d[0] = 1; },                             // no events
        [](Wire::Request &r, Bytes &d) { if (r.id == 4 && r.target == 2) d.resize(200, 7); },             // longer than asked for
    };
    for (unsigned i = 0; i < wrong.size(); ++i) {
        Machine m;
        m.wire.attached = true;
        if (i == 8) m.wire.report[0].resize(300, 3);
        m.wire.spoil = wrong[i];
        m.run(20000);
        assert(!m.cover.given && m.cover.state == Cover::Here && !m.host.devices[0] && !m.host.devices[1] && m.cover.why && m.battery());
        const auto asked = m.wire.requests.size();
        m.run(5000);
        assert(m.wire.requests.size() <= asked + 1);
        m.wire.spoil = nullptr;
        m.wire.plug(false); m.run(500); m.wire.plug(true); m.run(1000);
        assert(m.cover.given == 3);
    }
    {   // The system refuses the devices, and nobody else can be asked by this way.
        Machine m;
        m.wire.attached = m.host.refuse = true;
        m.run(10000);
        assert(!m.cover.given && m.battery());
        uint8_t out[4];
        unsigned got = 0;
        const auto asked = m.wire.requests.size();
        for (const Link<Wire>::Ask &a : {Link<Wire>::Ask{3, 1, 0, 3}, {0x15, 1, 1, 4}, {0x15, 2, 1, 5}, {0x21, 1, 0, 1}, {0x21, 2, 0, 2}, {1, 1, 0, 0x16}, {0x0e, 2, 0, 0x27}})
            assert(m.link.ask(a, nullptr, 0, out, 4, got) == Rejected);
        assert(m.link.ask({0x15, 2, 1, 1}, out, 25, nullptr, 0, got) == Rejected && m.wire.requests.size() == asked);
    }
    {   // Noise of every kind on the line: the battery and the cover come back, and no key is made up.
        std::mt19937 random(7);
        for (unsigned round = 0; round < 300; ++round) {
            Machine m;
            m.wire.attached = true;
            m.run(1000);
            assert(m.cover.given == 3);
            for (unsigned i = 0; i < 40; ++i) {
                m.wire.key({3, uint8_t(i)});
                for (unsigned k = random() % 6; k && !m.wire.input.empty(); --k) {
                    const size_t at = random() % m.wire.input.size();
                    if (random() % 2) m.wire.input[at] ^= uint8_t(1 << random() % 8);
                    else m.wire.input.erase(m.wire.input.begin() + long(at));
                }
                m.run(4);
            }
            for (const auto &r : m.host.devices[0]->reports) assert(r.size() == 2 && r[0] == 3 && r[1] < 40);
            unsigned good = 0;
            for (unsigned i = 0; i < 4; ++i) good += m.battery();
            assert(good >= 3);
            m.host.devices[0]->reports.clear();
            m.wire.key({3, 9});
            m.run(8);
            assert(m.host.devices[0]->reports.size() == 1);
        }
    }
    {   // The letters to the cover: in their order, and the newest ones if there are too many.
        surface6::CoverMail mail;
        surface6::CoverMail::Letter l;
        assert(!mail.take(l));
        for (uint8_t i = 0; i < 7; ++i) assert(mail.post(i & 1, i > 5, &i, 1));
        for (uint8_t i = 3; i < 7; ++i) assert(mail.take(l) && l.part == (i & 1) && l.size == 1 && l.bytes[0] == i && l.feature == (i > 5));
        assert(!mail.take(l) && mail.lost == 3);
        const uint8_t much[9] = {};
        assert(!mail.post(0, false, much, 9) && !mail.post(0, false, much, 0) && !mail.take(l));
    }
    puts("PASS the keyboard cover: found, read, put on and taken off at any moment, keys beside the battery's questions, 11 wrong answers, noise");
}
