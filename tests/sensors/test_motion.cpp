// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The sensors behind the audio processor, against a processor made here: which sensors it has, which rates it takes, and when it says nothing. Then
// which edge of the panel is up, and what programs read.
extern "C" {
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/QcomQrtr.h"
}
#include "../../drivers/sensors/LightSensor.h"
#include "../../drivers/sensors/MotionSensors.h"
#include <assert.h>
#include <math.h>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>
using namespace surface8;
using Bytes = std::vector<uint8_t>;
using R = MotionReport;
static uint32_t bits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static float number(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }

// The other side, with messages built by hand and not by the code that is tested.
struct Hub {
    struct Sensor { std::vector<float> values; std::set<float> rates; bool there = true, mute = false, picky = false; float at = 0; bool on = false; uint64_t next = 0; unsigned asked = 0; };
    std::map<std::string, Sensor> has;
    std::map<uint32_t, std::string> client;         // by port
    std::vector<Bytes> sent;
    std::vector<std::string> said;                  // what each request was
    x1e_qrtr::State router{};
    uint64_t now = 0, ready = 0;                    // before READY no sensor is found
    unsigned stops = 0;
    Hub()
    {
        x1e_qrtr::init(&router, [](void *self, const uint8_t *f, uint32_t n) { static_cast<Hub *>(self)->sent.emplace_back(f, f + n); return 0; }, this);
        router.linkUp = 1;
        router.remote[0] = {x1e_qrtr::kSvcQmiSnsClient, 1, 5, 9};
        router.remoteCount = 1;
        has["accel"] = {{0, 9.81f, 0}, {10, 26, 50, 52}};
        has["gyro"] = {{0.1f, -0.2f, 0.3f}, {26, 50}};
        has["mag"] = {{20, -5, 43}, {50}};
        has["gravity"] = {{0, 9.8f, 0.1f, 0, 0, 0}, {50, 5}};
        has["device_orient"] = {{0}, {}};
        has["color"] = {{1, 2850, 3, 4, 100, 171, 60}, {1, 4}};
    }
    static void varint(Bytes &b, uint64_t v) { do { b.push_back(uint8_t((v & 127) | (v > 127 ? 128 : 0))); v >>= 7; } while (v); }
    static void field(Bytes &b, unsigned id, const Bytes &in) { b.push_back(uint8_t(id << 3 | 2)); varint(b, in.size()); b.insert(b.end(), in.begin(), in.end()); }
    static void word(Bytes &b, unsigned id, uint64_t v, unsigned n) { b.push_back(uint8_t(id << 3 | (n == 8 ? 1 : 5))); for (unsigned i = 0; i < n; ++i) b.push_back(uint8_t(v >> 8 * i)); }
    void deliver(uint32_t port, uint8_t type, uint16_t id, const Bytes &tlv)
    {
        Bytes q{type, 1, 0, uint8_t(id), 0, uint8_t(tlv.size()), uint8_t(tlv.size() >> 8)};
        q.insert(q.end(), tlv.begin(), tlv.end());
        Bytes f;
        for (uint32_t v : {1u, 1u, 5u, 9u, 0u, uint32_t(q.size()), 1u, port}) for (unsigned i = 0; i < 4; ++i) f.push_back(uint8_t(v >> 8 * i));
        f.insert(f.end(), q.begin(), q.end());
        while (f.size() % 4) f.push_back(0);
        (void)x1e_qrtr::receive(&router, f.data(), uint32_t(f.size()));
    }
    void event(uint32_t port, uint32_t id, const Bytes &body, uint64_t lo = 7, uint64_t hi = 8)
    {
        Bytes e, pb, suid, tlv;
        word(suid, 1, lo, 8); word(suid, 2, hi, 8);
        word(e, 1, id, 4); word(e, 2, now * 19, 8); field(e, 3, body);
        field(pb, 1, suid); field(pb, 2, e);
        tlv = {2, uint8_t(pb.size() + 2), uint8_t((pb.size() + 2) >> 8), uint8_t(pb.size()), uint8_t(pb.size() >> 8)};
        tlv.insert(tlv.end(), pb.begin(), pb.end());
        deliver(port, 4, 0x21, tlv);
    }
    void value(uint32_t port, const Sensor &s, const std::string &kind)
    {
        Bytes b, packed;
        if (kind == "device_orient") { b = {0x08}; varint(b, uint64_t(int64_t(s.values[0]))); event(port, 776, b); return; }
        for (float v : s.values) for (unsigned i = 0; i < 4; ++i) packed.push_back(uint8_t(bits(v) >> 8 * i));
        field(b, 1, packed);
        b.push_back(0x10); b.push_back(3);
        event(port, 1025, b);
    }
    // What was sent since, answered.
    void answer()
    {
        auto all = std::move(sent);
        sent.clear();
        for (const Bytes &f : all) {
            assert(f.size() > 44 && f[4] == 1);
            uint32_t port = 0, msg = 0;
            memcpy(&port, &f[12], 4);
            const uint8_t *p = &f[32 + 12];
            const size_t n = size_t(f[32 + 10] | f[32 + 11] << 8);
            assert(f[32] == 0 && f[32 + 3] == 0x20 && p + n <= f.data() + f.size() && p[0] == 0x0a && p[1] == 18 && p[20] == 0x15);
            memcpy(&msg, p + 21, 4);
            const Bytes rest(p + 25, p + n);
            deliver(port, 2, 0x20, {2, 4, 0, 0, 0, 0, 0});
            if (msg == 512) {
                const std::string text(rest.begin(), rest.end());
                std::string kind;
                for (auto &[k, s] : has) if (text.find(k) != std::string::npos) kind = k;
                said.push_back("find " + kind);
                Bytes b, suid;
                word(suid, 1, 7, 8); word(suid, 2, 8, 8);
                field(b, 1, Bytes(kind.begin(), kind.end()));
                if (now < ready) continue;
                client[port] = kind;
                if (has[kind].there) field(b, 2, suid);
                event(port, 768, b);
                continue;
            }
            const std::string kind = client.at(port);
            auto &s = has[kind];
            if (msg == 10) { s.on = false; ++stops; said.push_back("stop " + kind); continue; }
            ++s.asked;
            float rate = 0;
            if (msg == 513) { assert(rest.size() >= 5 && rest[rest.size() - 5] == 0x0d); memcpy(&rate, &rest[rest.size() - 4], 4); } else assert(msg == 514);
            char line[64];
            snprintf(line, sizeof(line), "%s %g", kind.c_str(), double(rate));
            said.push_back(line);
            if ((msg == 514) != (kind == "device_orient") || (s.picky && !s.rates.count(rate))) { s.on = false; event(port, 130, {8, 1}); continue; }
            s.on = true; s.at = rate; s.next = now;
            if (msg == 514 && !s.mute) value(port, s, kind);
        }
    }
    void run()
    {
        answer();
        for (auto &[port, kind] : client) {
            auto &s = has[kind];
            while (s.on && s.at > 0 && s.next <= now) { if (!s.mute) value(port, s, kind); s.next += uint64_t(1e6 / double(s.at)); }
        }
    }
};

struct Bench {
    Hub hub;
    SensorDesk desk;
    MotionSensors m{hub.router};
    std::map<unsigned, unsigned> given;
    std::vector<int> edges;
    Bench()
    {
        m.context = this;
        m.give = [](void *c, R::Kind k, const SensorStream &) { ++static_cast<Bench *>(c)->given[k]; };
        m.turned = [](void *c, int e) { static_cast<Bench *>(c)->edges.push_back(e); };
        m.open(desk);
        desk.open(hub.router);
    }
    void run(double seconds) { for (const uint64_t end = hub.now + uint64_t(seconds * 1e6); hub.now < end; hub.now += 8000) { m.look(hub.now); hub.run(); } }
    bool tested() const { for (auto &w : m.way) if (!w.tested) return false; return true; }
    std::string last(const std::string &kind) { std::string r; for (auto &s : hub.said) if (s.rfind(kind + " ", 0) == 0) r = s; return r; }
};

static void sensors()
{
    {   // Everything as it should be: each is tried once, and then only the accelerometer runs, slowly.
        Bench b;
        b.run(4);
        assert(b.tested() && b.edges == std::vector<int>{Posture::Top} && b.given.empty() && b.hub.stops == 4);
        for (auto &w : b.m.way) assert(w.tried && w.s.readings && !w.misses);
        assert(b.last("accel") == "accel 10" && b.last("gyro") == "gyro 50" && b.last("device_orient") == "device_orient 0");
        assert(fabsf(number(b.m.way[R::Gyro].first[1]) + 0.2f) < 1e-6f && number(b.m.way[R::Mag].first[2]) == 43 && b.m.way[R::Mag].s.trust == 3);
        const auto said = b.hub.said.size();
        b.run(30);
        assert(b.hub.said.size() == said && !b.hub.has["gyro"].on && b.hub.has["accel"].on);
        // A program reads them: all of them, quickly. When it has gone: as before.
        b.m.wanted = true;
        b.run(3);
        for (unsigned i = 0; i < R::Count; ++i) assert(b.given[i] >= (i == R::Orient ? 1u : 80u));
        assert(b.last("accel") == "accel 50");
        b.m.wanted = false;
        b.given.clear();
        b.run(2);
        assert(b.given.empty() && b.last("accel") == "accel 10" && !b.hub.has["mag"].on && !b.hub.has["gravity"].on && !b.hub.has["device_orient"].on);
        // It falls silent, without a word: asked again, and it goes on.
        b.hub.has["accel"].on = false;
        const unsigned had = b.m.way[R::Accel].s.readings;
        b.run(15);
        assert(b.m.way[R::Accel].s.readings > had && b.m.way[R::Accel].on);
    }
    {   // Long after the last request every sensor sends an error, as on the Surface: nothing is sent, nothing changes, and it is known which error and from whom.
        Bench b;
        b.run(120);
        const auto said = b.hub.said.size();
        const unsigned had = b.m.way[R::Accel].s.readings;
        for (auto &w : b.m.way) assert(!w.s.errors && !w.s.code && w.s.from == SensorStream::Nobody);
        const uint64_t lookup = x1e_sns::kSuidLookupWord;
        b.hub.event(20, 130, {8, 4}, lookup, lookup); b.hub.event(21, 130, {8, 7}); b.hub.event(22, 130, {8, 0x81, 1}, 7, 9); b.hub.event(23, 130, {}); b.hub.event(24, 130, {0x12, 1});
        const uint32_t codes[] = {4, 7, 129, 0, 0}, from[] = {SensorStream::Lookup, SensorStream::Sensor, SensorStream::Other, SensorStream::Sensor, SensorStream::Sensor};
        for (unsigned i = 0; i < R::Count; ++i) assert(b.m.way[i].s.errors == 1 && b.m.way[i].s.code == codes[i] && b.m.way[i].s.from == from[i]);
        b.run(30);
        assert(b.hub.said.size() == said && b.m.way[R::Accel].s.readings > had + 250 && b.m.way[R::Accel].on);
        b.m.wanted = true;
        b.run(3);
        assert(b.given.size() == R::Count);
    }
    {   // Rates that are refused: the next one of the list, until one is taken.
        Bench b;
        for (auto &[k, s] : b.hub.has) s.picky = k != "device_orient";
        b.hub.has["accel"].rates = {52};
        b.hub.has["mag"].rates = {100};
        b.run(25);
        assert(b.tested() && b.last("accel") == "accel 52" && b.last("mag") == "mag 100" && b.m.way[R::Accel].tried && b.m.way[R::Mag].tried);
        b.m.wanted = true;
        b.run(5);
        assert(b.given.size() == R::Count);
    }
    {   // One is not there and one never says anything: the others are not held up for ever, and the two are asked once a minute.
        Bench b;
        b.hub.has["mag"].there = false;
        b.hub.has["gyro"].mute = true;
        b.run(300);
        assert(b.tested() && !b.m.way[R::Mag].tried && !b.m.way[R::Gyro].tried && b.m.way[R::Gravity].tried && b.m.way[R::Orient].tried && b.hub.has["accel"].on);
        const unsigned was = b.hub.has["gyro"].asked;
        b.m.wanted = true;
        b.run(300);
        assert(b.hub.has["gyro"].asked > was && b.hub.has["gyro"].asked <= was + 6 && b.given[R::Accel] > 10000);
        b.hub.has["gyro"].mute = false;
        b.run(70);
        assert(b.given[R::Gyro]);
    }
    {   // The sensors are only found after a while, and lying flat the last one has nothing to say.
        Bench b;
        b.hub.ready = 40000000;
        b.hub.has["device_orient"].mute = true;
        b.hub.has["accel"].values = {0.1f, 0.2f, 9.8f};
        b.run(60);
        assert(b.tested() && b.last("accel") == "accel 10" && b.edges.empty() && b.m.way[R::Orient].tried);
        b.hub.has["accel"].values = {9.7f, 0.2f, 1};
        b.run(2);
        assert(b.edges == std::vector<int>{Posture::Right});
    }
    {   // Without the processor's service nothing is sent and nothing breaks.
        Bench b;
        b.hub.router.remoteCount = 0;
        b.run(200);
        assert(b.hub.said.empty() && !b.m.way[0].s.known);
        b.hub.router.remoteCount = 1;
        b.run(150);
        assert(b.tested() && b.m.way[R::Accel].on);
    }
}

// The light sensor's messages are to the byte those that the code of 27.3-0.2.4 makes, and that is known to work on the Surface.
static void light()
{
    Hub hub;
    SensorDesk desk;
    LightSensor eye(hub.router);
    static LightSensor::Reading r;
    eye.take = [](void *, SensorStream &s) { r = LightSensor::work(s); };
    desk.add(eye);
    desk.open(hub.router);
    eye.ask();
    static const uint8_t find[] = {0, 1, 0, 32, 0, 49, 0, 1, 46, 0, 44, 0, 10, 18, 9, 171, 171, 171, 171, 171, 171, 171, 171, 17, 171, 171, 171,
        171, 171, 171, 171, 171, 21, 0, 2, 0, 0, 26, 4, 8, 1, 16, 0, 34, 11, 18, 9, 10, 5, 99, 111, 108, 111, 114, 16, 0};
    static const uint8_t ask[] = {0, 2, 0, 32, 0, 45, 0, 1, 42, 0, 40, 0, 10, 18, 9, 7, 0, 0, 0, 0, 0, 0, 0, 17, 8, 0, 0, 0, 0, 0, 0, 0, 21, 1,
        2, 0, 0, 26, 4, 8, 1, 16, 0, 34, 7, 18, 5, 13, 0, 0, 128, 64};
    assert(hub.sent.size() == 1 && hub.sent[0].size() == 32 + sizeof(find) && !memcmp(&hub.sent[0][32], find, sizeof(find)) && hub.sent[0][12] == 19);
    const auto first = hub.sent;
    hub.answer();
    assert(hub.sent.size() == 1 && hub.sent[0].size() == 32 + sizeof(ask) && !memcmp(&hub.sent[0][32], ask, sizeof(ask)));
    hub.run();
    assert(eye.readings == 1 && r.centilux == 17100 && r.kelvin == 2850 && r.x == 3021 && r.y == 5166);
}

static void posture()
{
    auto at = [](Posture &p, double angle, double lean, uint64_t &ms, unsigned time, double g = 9.81) {      // turned clockwise by ANGLE, LEAN 90: upright
        bool changed = false;
        for (unsigned i = 0; i < time; i += 100, ms += 100) {
            const double a = angle * M_PI / 180, l = sin(lean * M_PI / 180);
            changed |= p.feed(int64_t(-1000 * g * l * sin(a)), int64_t(1000 * g * l * cos(a)), int64_t(1000 * g * cos(lean * M_PI / 180)), ms);
        }
        return changed;
    };
    Posture p;
    uint64_t ms = 1000;
    const int edges[] = {Posture::Top, Posture::Left, Posture::Bottom, Posture::Right};
    for (unsigned lean : {30u, 60u, 90u, 120u}) for (unsigned i = 0; i < 8; ++i) {
        const int was = p.edge, to = edges[i % 4];
        assert(!at(p, 90 * i, lean, ms, 500) && at(p, 90 * i, lean, ms, 500) == (to != was) && p.edge == to);
    }
    // Around the diagonal it stays with what it was, from either side.
    for (int from : {0, 90}) {
        at(p, from, 80, ms, 2000);
        const int was = p.edge;
        for (int d = 0; d <= 50; ++d) { assert(!at(p, from ? 90 - d : d, 80, ms, 1000)); assert(p.edge == was); }
        assert(at(p, from ? 90 - 54 : 54, 80, ms, 1000));
    }
    // Flat, falling, shaken, or only for a moment.
    at(p, 0, 80, ms, 2000);
    for (double lean : {0., 10., 20., 165., 180.}) for (int a = 0; a < 360; a += 15) assert(!at(p, a, lean, ms, 1000));
    assert(!at(p, 90, 80, ms, 3000, 2) && !at(p, 90, 80, ms, 3000, 20) && p.edge == Posture::Top);
    for (unsigned i = 0; i < 20; ++i) assert(!at(p, i % 2 ? 0 : 90, 80, ms, 500));
    assert(p.edge == Posture::Top);
}

static void reports()
{
    for (double v = -300; v < 300; v += 0.0371) for (unsigned k = 0; k < R::Orient; ++k) {
        const double want = k == R::Gyro ? v * 180 / M_PI : k == R::Mag ? v * 10 : -v / 9.80665;
        assert(fabs(R::work(R::Kind(k), bits(float(v))) - want * 1e5) <= fabs(want) * 0.1 + 1.01);
    }
    for (float v : {INFINITY, -INFINITY, NAN, 1e30f, 1e-30f, 0.f, -0.f}) assert(!R::work(R::Mag, bits(v)));
    assert(R::work(R::Mag, bits(16000000)) > 0 && R::work(R::Gyro, bits(-16000000)) == -INT32_MAX);
    for (uint32_t i = 0; i < 2000000; ++i) (void)R::work(R::Kind(i % 4), i * 2147u);
    for (uint32_t s = 0; s < 6; ++s) assert(R::held(s).bytes[1] == (s < 4 ? s + 1 : 0));
    assert(!R::held(uint32_t(-1)).bytes[1]);

    // The descriptor, read by the rules of the standard: one collection with five sensors, whose reports are as long as ours.
    const auto &d = motionDescriptor;
    unsigned depth = 0, id = 0, size = 0, count = 0, sensor = 0;
    std::map<unsigned, unsigned> length, kind;
    std::map<unsigned, std::vector<unsigned>> fields;
    std::vector<unsigned> usages;
    int low = 0, high = 0, power = 0;
    for (unsigned i = 0; i < d.size;) {
        const unsigned tag = d.bytes[i] & 0xfc, n = (d.bytes[i] & 3) == 3 ? 4 : d.bytes[i] & 3;
        uint32_t v = 0;
        for (unsigned k = 0; k < n; ++k) v |= uint32_t(d.bytes[i + 1 + k]) << 8 * k;
        i += 1 + n;
        if (tag == 4) assert(v == 0x20);
        if (tag == 8 || tag == 0x18 || tag == 0x28) usages.push_back(v);
        if (tag == 0xa0) { assert(v == (++depth == 1 ? 1 : 2) && (depth > 1 || usages.at(0) == 1)); if (depth == 2) sensor = usages.at(0); }
        if (tag == 0x84) { id = v; kind[id] = sensor; }
        if (tag == 0x14) low = n == 4 ? int(v) : int(v);
        if (tag == 0x24) high = int(v);
        if (tag == 0x54) power = int(v);
        if (tag == 0x74) size = v;
        if (tag == 0x94) count = v;
        if (tag == 0x80) { assert(size % 8 == 0); length[id] += size * count / 8; fields[id] = usages; }
        if (tag == 0xc0) --depth;
        if ((d.bytes[i - 1 - n] & 12) != 8 && (d.bytes[i - 1 - n] & 12) != 4) usages.clear();
        if (tag == 0x24 && high == INT32_MAX) assert(low == -INT32_MAX);
        if (tag == 0x80 && id < 5) assert(power == 11);
    }
    assert(!depth && length.size() == 5);
    const unsigned kinds[] = {0x73, 0x76, 0x83, 0x7b, 0x8f};
    const uint32_t raw[3] = {bits(1), bits(-2), bits(3)};
    for (unsigned i = 0; i < 5; ++i) {
        const auto r = i == 4 ? R::held(1) : R::of(R::Kind(i), raw);
        assert(kind[i + 1] == kinds[i] && r.bytes[0] == i + 1 && r.size == 1 + length[i + 1]);
    }
    assert((fields[1] == std::vector<unsigned>{0x453, 0x454, 0x455}) && (fields[2] == std::vector<unsigned>{0x457, 0x458, 0x459}) && (fields[3] == std::vector<unsigned>{0x485, 0x486, 0x487}) &&
           (fields[5] == std::vector<unsigned>{0x8f0, 0x8f5}));
    const auto r = R::of(R::Accel, raw);
    int32_t x;
    memcpy(&x, r.bytes + 1, 4);
    assert(x == -10197);
}

// Whatever comes, nothing is read behind its end.
static void nonsense()
{
    Hub hub;
    SensorDesk desk;
    auto m = std::make_unique<MotionSensors>(hub.router);
    m->open(desk);
    desk.open(hub.router);
    uint32_t seed = 1;
    auto next = [&] { seed = seed * 1103515245 + 12345; return seed >> 16; };
    for (unsigned i = 0; i < 200000; ++i) {
        Bytes tlv{2, 0, 0};
        const unsigned n = next() % 60;
        for (unsigned k = 0; k < n; ++k) { static const uint8_t likely[] = {0x12, 0x0d, 0x1a, 0x0a, 0x10, 0x08, 1, 3, 4, 18}; tlv.push_back(next() % 3 ? likely[next() % 10] : uint8_t(next())); }
        tlv[1] = uint8_t(n);
        if (n > 2) { tlv[3] = uint8_t(next() % 5 ? n - 2 : next()); tlv[4] = uint8_t(next() % 50 == 0); }
        hub.deliver(18 + next() % 8, next() % 9 ? 4 : 2, 0x21, tlv);
    }
}

int main()
{
    light();
    sensors();
    posture();
    reports();
    nonsense();
    printf("PASS\n");
}
