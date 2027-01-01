// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The later drivers' own parts on the real machine, as they will run in the kernel: core sound | light | bars. No sound: what would be heard is
// zeros. No picture of the room: the camera's own bars.
#include "../Trial.h"
#include "../../../drivers/audio/SoundEngine.h"
#include "../../../drivers/camera/CameraTake.h"
#include "../../../drivers/sensors/LightSensor.h"
#include "../../../drivers/sensors/SensorFiles.h"
#include "../../../drivers/sensors/SensorHost.h"
#include <vector>
#include <string>
static std::string whole(const char *path) { std::string s; if (FILE *f = fopen(path, "r")) { char b[65536]; size_t n; while ((n = fread(b, 1, sizeof(b), f))) s.append(b, n); fclose(f); } return s; }

static int sound(Bench &b)
{
    using Engine = surface8::SoundEngine<Board>;
    static struct Heard { uint64_t pulled, frames; int64_t sum; uint64_t beats[2], first[2], last[2]; } h;
    h = {};
    if (!b.kept[7]) b.kept[7] = new Lab::Memory(b.lab.memory(Engine::need));
    const Engine::Ports ports{&h, [](void *c, int16_t *to) { ++static_cast<Heard *>(c)->pulled; memset(to, 0, Engine::periodBytes); return true; },
        [](void *c, const int16_t *from, unsigned n) { auto &h = *static_cast<Heard *>(c); h.frames += n; for (unsigned i = 0; i < 2 * n; ++i) h.sum += int64_t(from[i]) * from[i]; },
        [](void *c, unsigned s, uint64_t n, uint64_t now) { auto &h = *static_cast<Heard *>(c); h.beats[s] = n; if (!h.first[s]) h.first[s] = now; h.last[s] = now; }};
    auto *e = new Engine(b.dsp, b.talk, *static_cast<Lab::Memory *>(b.kept[7]), ports, -84);
    int rc = b.talk.audio ? 0 : b.talk.openAudio();
    auto run = [&](double ms) { const double until = now() + ms; while (!rc && now() < until) { rc = e->step(); usleep(1000); } };
    // One side after the other, both, and one while the other goes on.
    for (unsigned round = 0; !rc && round < 3; ++round) {
        if (!(rc = e->on(Engine::Take))) run(300);
        if (!rc && !(rc = e->on(Engine::Play))) run(500);
        printf("round %u: %d; taken %llu frames, level %lld; asked for %llu periods; %llu %llu done, %llu %llu bad; output %d\n", round, rc, h.frames,
               h.frames ? h.sum / int64_t(2 * h.frames) : 0, h.pulled, e->paths[0].done, e->paths[1].done, e->paths[0].bad, e->paths[1].bad, e->output);
        if (!rc && !(rc = e->off(Engine::Take))) run(200);
        if (!rc) rc = e->off(Engine::Play);
        printf("  off: %d, votes %u, still open %d; the clock: %.2f ms for %.2f ms\n", rc, e->votes, e->busy(), double(h.last[0] - h.first[0]) / 1000,
               double(h.beats[0]) * 10);
        h.first[0] = h.first[1] = 0;
    }
    const auto &d = e->codec.diagnostics();
    if (rc) printf("error %d at %#llx, status %#x\n", d.firstError, d.failingAddress, b.talk.status);
    b.faults("sound", &e->way);
    e->end();
    delete e;
    return rc;
}

static int light(Bench &b)
{
    using Host = surface8::SensorHost<Link, Start::Stream, Lab::Memory>;
    static surface8::SensorFiles files;
    static std::string pack;
    static surface8::LightSensor *sensor;
    if (!b.kept[2]) {
        pack = whole("camera/sensors.pack");
        files.grow = [](void *old, uint32_t, uint32_t n) -> void * { if (old) free(old); return n ? calloc(1, n) : nullptr; };
        if (!files.load(reinterpret_cast<const uint8_t *>(pack.data()), uint32_t(pack.size()))) { printf("no files\n"); return 1; }
        files.ops.log_call = [](void *, uint32_t handle, uint32_t method, uint32_t, const char *info, uint32_t rc) {
            static unsigned shown;
            if ((rc || (info && strstr(info, "keep"))) && shown++ < 40) printf("  %u.%u %s -> %#x\n", handle, method, info ? info : "", rc);
        };
        const auto tables = b.lab.memory(8 * 4096), memory = b.lab.memory(256 * 1024);
        auto *way = new Start::Stream{b.dsp.registers, reinterpret_cast<volatile uint64_t *>(tables.data), tables.at, 8};
        int rc = int(way->map(Host::at, memory.at, memory.bytes, Start::Stream::Plain));
        if (!rc && !(rc = int(way->open())) && !(rc = int(way->route(0x1003, 0x80)))) rc = int(way->route(0x1063, 0x20));
        auto *h = new Host{b.talk, files.ops, memory};
        if (!rc) rc = h->open();
        printf("sensor part: %d, result %#x\n", rc, h->result);
        if (rc) return rc;
        b.kept[2] = h;
        b.kept[3] = way;
        b.tick = [](Bench &b) { auto *h = static_cast<Host *>(b.kept[2]); return h->listening ? h->step() : 0; };
        sensor = new surface8::LightSensor{b.talk.router};
        auto *desk = new surface8::SensorDesk;
        desk->add(*sensor);
        desk->open(b.talk.router);
        sensor->take = [](void *, surface8::SensorStream &s) {
            const auto r = surface8::LightSensor::work(s);
            if (sensor->readings < 6 || !(sensor->readings % 10)) printf("%8.0f reading %u: %u.%02u lux, %u K, colour %u %u (%u values)\n", now(), sensor->readings, r.centilux / 100, r.centilux % 100, r.kelvin, r.x, r.y, sensor->count);
        };
    }
    const double from = now();
    double next = 0;
    int rc = 0;
    while (!rc && now() - from < 12000) {
        if (now() > next && !sensor->readings) { next = now() + 5000; sensor->ask(); }
        rc = b.step();
        usleep(300);
    }
    printf("known %d, asked %d; services %u, last event %u, small ones %u of %u values: %#x %#x\n", sensor->known, sensor->asked, b.talk.router.remoteCount, sensor->last, sensor->small, sensor->count, sensor->raw[0], sensor->raw[1]);
    printf("%d: %u readings, %u refused, asked %u times; files: %u, %u writes, %u refused; %u questions\n", rc, sensor->readings, sensor->refused, sensor->tries, files.count,
           files.written, files.refused, static_cast<Host *>(b.kept[2])->asked);
    return rc ? rc : sensor->readings ? 0 : 2;
}

struct Eyes {
    using Place = LabWhich;
    static constexpr Place Gcc = LabGcc, Camera = LabCamera, Tlmm = LabTlmm, I2c5 = LabI2c5;
    Bench &b;
    uint32_t get(Place p, uint32_t at) { return b.lab.get(p, at); }
    void set(Place p, uint32_t at, uint32_t v) { b.lab.set(p, at, v); }
    void pause(unsigned us) { usleep(us); }
    uint64_t clock() { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000; }
    bool request(const uint32_t *a, const uint32_t *d, unsigned n) { return b.dsp.request(a, d, n); }
};
static int bars(Bench &b)
{
    using namespace surfacecam;
    // The one picture's place that shot.cpp has made serves for all three here.
    mach_vm_address_t where = 0;
    mach_vm_size_t size = 0;
    if (IOConnectMapMemory64(b.lab.link, LabBuffers + 1, mach_task_self(), &where, &size, kIOMapAnywhere)) { printf("run shot first\n"); return 1; }
    const uint64_t at = reinterpret_cast<volatile uint64_t *>(where)[(16u << 20) / 8 - 1];
    if (!b.kept[8]) b.kept[8] = new Lab::Memory(b.lab.memory(40 * 4096));
    auto &tables = *static_cast<Lab::Memory *>(b.kept[8]);
    Eyes eyes{b};
    static CameraMode modes[2];
    int rc = 0;
    for (unsigned round = 0; !rc && round < 4; ++round) {
        const Lens l = round & 1 ? Rear : Front;
        const std::string text = whole(l == Front ? "camera/front.txt" : "camera/rear.txt");
        if (!modes[l].read(text.data(), uint32_t(text.size()))) { printf("settings not understood\n"); return 1; }
        for (uint32_t i = 0; i < tables.bytes; i += 8) *reinterpret_cast<volatile uint64_t *>(tables.data + i) = 0;
        Start::Stream way{b.dsp.registers, reinterpret_cast<volatile uint64_t *>(tables.data), tables.at, 40};
        const uint32_t room = (modes[l].bytes() + 16383) & ~16383u;
        for (unsigned i = 0; !rc && i < 3; ++i) rc = int(way.map(0x20000000 + i * 0x1000000, at, room, Start::Stream::Plain));
        if (!rc && !(rc = int(way.open()))) rc = int(way.route(0x800, 0x20));
        auto *t = new CameraTake<Eyes>(eyes);
        for (unsigned i = 0; i < 3; ++i) { t->picture[i] = reinterpret_cast<const uint8_t *>(where); t->seen[i] = 0x20000000 + i * 0x1000000; }
        const double from = now();
        if (!rc) rc = t->start(l, modes[l], 0x5002c, true);
        const double begun = now() - from;
        unsigned used[3]{};
        while (!rc && t->total < 60) { const unsigned n = t->total; rc = t->step([](void *, unsigned) {}, nullptr); if (t->total != n) ++used[t->newest]; if (t->total == 20) t->reading = t->newest; usleep(1000); }
        printf("%s: %d, started in %.0f ms, %u pictures in %.0f ms, places %u %u %u, missed %u, errors %#x, %u x %u, red at %u\n", l == Front ? "front" : "rear", rc, begun,
               t->total, now() - from - begun, used[0], used[1], used[2], t->path.counts.again, t->path.counts.errors, modes[l].width, modes[l].height, modes[l].dots);
        const int off = t->stop();
        b.faults("cameras", &way);
        way.close();
        printf("  off %d, light %s\n", off, t->camera.lit[l] ? "ON" : "off");
        if (!rc) rc = off;
        delete t;
    }
    return rc;
}
extern "C" int trial(Bench &b, int argc, char **argv)
{
    const char *what = argc > 1 ? argv[1] : "";
    const int rc = !strcmp(what, "sound") ? sound(b) : !strcmp(what, "light") ? light(b) : !strcmp(what, "bars") ? bars(b) : 99;
    printf("%s\n", rc ? "FAILED" : "PASS");
    return rc;
}
