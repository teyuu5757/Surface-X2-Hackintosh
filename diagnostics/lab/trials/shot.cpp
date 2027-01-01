// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// shot front|rear pattern|real [PICTURES]: the way from a camera to the memory. "pattern" is the camera's own test picture (colour bars), with
// which nothing of the room is taken. A real picture stays on the Surface (camera/*.png); what is printed is numbers.
// Needs camera/front.txt and camera/rear.txt from drivers/camera/module.py.
#include "../Trial.h"
#include "../../../drivers/camera/CameraPath.h"
#include "../../../drivers/camera/SurfaceISP.h"
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <vector>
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
using namespace surfacecam;
struct Setting { char part; uint16_t at; uint32_t value; unsigned bytes, wait; };
struct Frames { volatile uint8_t *data; uint64_t at; };
static constexpr uint32_t room = 16u << 20, seen = 0x20000000;

// The second piece of 16 MiB, for as long as the system runs.
static Frames *frames(Bench &b)
{
    if (b.kept[4]) return static_cast<Frames *>(b.kept[4]);
    mach_vm_address_t where = 0;
    mach_vm_size_t size = 0;
    const uint64_t in = room;
    uint64_t out[2]{};
    uint32_t n = 2;
    if (IOConnectMapMemory64(b.lab.link, LabBuffers + 1, mach_task_self(), &where, &size, kIOMapAnywhere)) {
        const kern_return_t why = IOConnectCallScalarMethod(b.lab.link, LabBuffer, &in, 1, out, &n);
        if (why || out[0] != LabBuffers + 1 || IOConnectMapMemory64(b.lab.link, LabBuffers + 1, mach_task_self(), &where, &size, kIOMapAnywhere)) {
            printf("no memory for a picture: %#x\n", why);
            return nullptr;
        }
        auto *m = reinterpret_cast<volatile uint64_t *>(where);
        m[room / 8 - 1] = out[1];               // where it is, for a later run: behind every picture
    }
    auto *f = new Frames{reinterpret_cast<volatile uint8_t *>(where), reinterpret_cast<volatile uint64_t *>(where)[room / 8 - 1]};
    b.kept[4] = f;
    return f;
}
static bool png(const char *path, const uint8_t *bgra, size_t w, size_t h)
{
    CFDataRef d = CFDataCreate(nullptr, bgra, CFIndex(w * h * 4));
    CGDataProviderRef p = CGDataProviderCreateWithCFData(d);
    CGColorSpaceRef s = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGImageRef i = CGImageCreate(w, h, 8, 32, w * 4, s, uint32_t(kCGImageAlphaNoneSkipFirst) | uint32_t(kCGBitmapByteOrder32Little), p, nullptr, false, kCGRenderingIntentDefault);
    CFURLRef u = CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const uint8_t *>(path), CFIndex(strlen(path)), false);
    CGImageDestinationRef t = CGImageDestinationCreateWithURL(u, CFSTR("public.png"), 1, nullptr);
    bool ok = false;
    if (t && i) { CGImageDestinationAddImage(t, i, nullptr); ok = CGImageDestinationFinalize(t); }
    if (t) CFRelease(t);
    CFRelease(u); CGImageRelease(i); CGColorSpaceRelease(s); CGDataProviderRelease(p); CFRelease(d);
    return ok;
}
extern "C" int trial(Bench &b, int argc, char **argv)
{
    const Lens lens = argc > 1 && !strcmp(argv[1], "rear") ? Rear : Front;
    const bool real = argc > 2 && !strcmp(argv[2], "real");
    const unsigned pictures = argc > 3 ? unsigned(atoi(argv[3])) : real ? 25 : 2;
    const char *name = lens == Front ? "front" : "rear";
    char path[64];
    snprintf(path, sizeof(path), "camera/%s.txt", name);
    FILE *file = fopen(path, "r");
    if (!file) { perror(path); return 1; }
    unsigned width = 0, height = 0, line = 0, length = 0;
    std::vector<Setting> list;
    char part[16], text[128], colours[8]{};
    while (fgets(text, sizeof(text), file)) {
        unsigned at, value, bytes, wait;
        if (sscanf(text, "size %u %u %u %u %7s", &width, &height, &line, &length, colours) == 5) continue;
        if (sscanf(text, "%15s %x %x %u %u", part, &at, &value, &bytes, &wait) != 5) { printf("cannot read: %s", text); return 1; }
        list.push_back({part[0] == 's' ? part[2] == 'a' ? 's' : 'e' : part[0], uint16_t(at), value, bytes, wait});
    }
    fclose(file);
    const uint32_t stride = (width * 10 / 8 + 15) & ~15u, bytes = stride * height;
    if (!width || bytes > room - 16384 || width % 4) { printf("a picture of %u x %u does not fit\n", width, height); return 1; }

    uint32_t way = 0;
    {
        static uint8_t copy[0x20000];
        for (unsigned i = 0; i < sizeof(copy); i += 4) { const uint32_t w = b.lab.get(LabCmdDb, i); memcpy(copy + i, &w, 4); }
        QcomRpmhResource r{};
        if (qcom_cmd_db_find(copy, sizeof(copy), "MM1", &r)) { printf("no vote MM1\n"); return 1; }
        way = r.address;
    }
    Frames *f = frames(b);
    if (!f) return 1;
    if (!b.kept[5]) b.kept[5] = new Lab::Memory(b.lab.memory(16 * 4096));
    auto &tables = *static_cast<Lab::Memory *>(b.kept[5]);
    for (uint32_t i = 0; i < tables.bytes; i += 8) *reinterpret_cast<volatile uint64_t *>(tables.data + i) = 0;
    for (uint32_t i = 0; i < bytes; i += 8) *reinterpret_cast<volatile uint64_t *>(f->data + i) = 0xa5a5a5a5a5a5a5a5;
    __asm__ volatile("dsb sy" ::: "memory");
    Start::Stream stream{b.dsp.registers, reinterpret_cast<volatile uint64_t *>(tables.data), tables.at, 16};
    int rc = int(stream.map(seen, f->at, (bytes + 16383) / 16384 * 16384, Start::Stream::Plain));
    if (!rc) rc = int(stream.open());
    if (!rc) rc = int(stream.route(0x800, 0x20));
    printf("%s, %u x %u, %u bytes; vote %#x; memory at %#llx, mapping %d\n", name, width, height, bytes, way, f->at, rc);

    Eyes eyes{b};
    CameraBoard<Eyes> c{eyes};
    CameraPath<Eyes> p{c};
    if (!rc && (rc = c.power(lens, true))) printf("power: %d (%#x)\n", rc, c.detail);
    uint32_t id = 0;
    if (!rc && (rc = c.identify(lens, id))) printf("camera: %#x, %d\n", id, rc);
    if (!rc) { rc = p.open(lens, way); printf("receiver: %d (%#x), versions %#x %#x %#x\n", rc, p.detail, p.versions[0], p.versions[1], p.versions[2]); }
    auto play = [&](char which) {
        for (const Setting &s : list) if (!rc && s.part == which) {
            if ((rc = c.write(lens, s.at, s.value, s.bytes))) printf("setting %#x: %d (%#x)\n", s.at, rc, c.detail);
            if (s.wait) usleep(s.wait);
        }
    };
    double t = now();
    if (!rc) { play('i'); play('m'); printf("%zu settings in %.0f ms: %d\n", list.size(), now() - t, rc); }
    // Exposure in lines, gain in the camera's own steps.
    unsigned lines = lens == Front ? 1600 : 1600, gain = 0;
    const unsigned most = length - 48;
    auto expose = [&] {
        if (lens == Front) {
            if (!rc) rc = c.write(lens, 0x0104, 1, 1);
            if (!rc) rc = c.write(lens, 0x0202, lines, 2);
            if (!rc) rc = c.write(lens, 0x0204, gain, 2);       // 1024 / (1024 - gain) times
            if (!rc) rc = c.write(lens, 0x0104, 0, 1);
        } else {
            if (!rc) rc = c.write(lens, 0x3500, lines << 4, 3);
            if (!rc) rc = c.write(lens, 0x3508, 128 + gain, 2); // 128 is once
        }
    };
    expose();
    if (!rc) rc = lens == Front ? c.write(lens, 0x0600, real ? 0 : 2, 2) : c.write(lens, 0x4503, real ? 0 : 0x80, 1);
    bool streaming = false;
    if (!rc) {
        p.shape(stride, height);
        p.arm(seen);
        play('s');
        streaming = true;
        t = now();
    }
    double first = 0, last = 0, longest = 0;
    unsigned got = 0;
    for (; !rc && got < pictures; ++got) {
        const double from = now();
        bool full = false;
        while (!(full = p.done()) && now() - from < 1000) usleep(500);
        if (!full) { rc = p.NoPicture; break; }
        if (got && now() - t - last > longest) longest = now() - t - last;
        last = now() - t;
        if (!got) first = last;
        if (real) {
            // The mean of the green ones, a few lines of it, and what follows for the light.
            uint64_t sum = 0;
            unsigned n = 0, bright = 0;
            const unsigned green = colours[0] == 'G' ? 0 : 1;
            for (unsigned y = height / 8 & ~1u; y < height * 7 / 8; y += 64)
                for (unsigned x = width / 8 & ~3u; x < width * 7 / 8; x += 32) { const uint8_t v = f->data[y * stride + x / 4 * 5 + green]; sum += v; bright += v > 250; ++n; }
            const double mean = double(sum) / n - 16;
            const double old = double(lines) * (lens == Front ? 1024.0 / (1024 - gain) : 1 + gain / 128.0);
            double want = old * (mean > 1 ? 50 / mean : 8);
            want = want > old * 4 ? old * 4 : want < old / 4 ? old / 4 : want;
            // What is set now shows two pictures later.
            const bool settled = mean > 40 && mean < 62;
            if (got % 3 == 2) printf("picture %u: green %.1f, too bright %.1f%%, exposure %u lines, gain %u\n", got, mean, 100.0 * bright / n, lines, gain);
            if (got % 3 != 2 || settled) { if (got + 1 < pictures) p.arm(seen); continue; }
            lines = want < most ? unsigned(want < 8 ? 8 : want) : most;
            const double times = want / lines;
            gain = lens == Front ? unsigned(1024 - 1024 / (times < 1 ? 1 : times > 16 ? 16 : times)) : unsigned(128 * ((times < 1 ? 1 : times > 15 ? 15 : times) - 1));
            if (got + 1 < pictures) expose();
        }
        else if (pictures > 50) usleep(got % 34 * 1000);            // too late on purpose, by every amount
        if (got + 1 < pictures) p.arm(seen);
    }
    p.look();
    printf("pictures %u, first after %.0f ms, last after %.0f, longest pause %.0f; begun %u, ended %u, written %u, asked again %u; errors %#x, receiver %#x, packets %u, bad %u, mended %u; writer: refused %#x, "
           "overflow %#x, image %#x, at %#x\n", got, first, last, longest, p.counts.begun, p.counts.ended, p.counts.written, p.counts.again, p.counts.errors, p.counts.receiver, p.counts.packets,
           p.counts.crc, p.counts.ecc, p.counts.refused, p.counts.overflow, p.counts.image, p.counts.at);
    b.faults("cameras", &stream);
    const int why = rc;
    if (streaming) { rc = 0; play('e'); usleep(40000); }
    p.close();
    const int off = c.power(lens, false);
    if (c.busy) geni_i2c_stop(&c.bus);
    stream.close();
    printf("off: %d, light %s\n", off, c.lit[lens] ? "ON" : "off");
    rc = why ? why : off;

    std::vector<uint8_t> raw(bytes);
    for (uint32_t i = 0; i + 8 <= bytes; i += 8) *reinterpret_cast<uint64_t *>(raw.data() + i) = *reinterpret_cast<volatile uint64_t *>(f->data + i);
    uint32_t untouched = 0;
    for (uint8_t v : raw) untouched += v == 0xa5;
    printf("%.1f%% of the memory still as it was\n", 100.0 * untouched / bytes);
    if (got && real) {
        double sum[4]{};
        unsigned n = 0;
        for (unsigned y = 0; y + 1 < height; y += 16)
            for (unsigned x = 0; x < width; x += 16, ++n)
                for (unsigned k = 0; k < 4; ++k) sum[k] += raw[(y + k / 2) * stride + x / 4 * 5 + k % 2] - 16.0;
        printf("the four dots of a cell: %.1f %.1f / %.1f %.1f\n", sum[0] / n, sum[1] / n, sum[2] / n, sum[3] / n);
    }
    if (got) {
        if (!real) {
            // Eight bands of two lines in the middle: the four kinds of dots.
            for (unsigned band = 0; band < 8; ++band) {
                uint64_t sum[4]{};
                unsigned n = 0;
                for (unsigned y = 0; y < 2; ++y)
                    for (unsigned x = (width * band / 8 + 32) & ~3u; x < width * (band + 1) / 8 - 32; x += 4, ++n)
                        for (unsigned k = 0; k < 2; ++k) sum[2 * y + k] += raw[(height / 2 + y) * stride + x / 4 * 5 + k];
                n /= 2;
                printf("band %u: %llu %llu / %llu %llu\n", band, sum[0] / n, sum[1] / n, sum[2] / n, sum[3] / n);
            }
        }
        ScFrame s{};
        s.magic = SC_MAGIC; s.version = SC_VERSION; s.lens = lens == Front ? SC_FRONT : SC_REAR; s.sequence = got; s.timestampNs = 1;
        s.width = width; s.height = height; s.stride = stride; s.bytes = bytes; s.packing = SC_RAW10; s.bayer = !strcmp(colours, "RGGB") ? SC_RGGB : !strcmp(colours, "BGGR") ? SC_BGGR : !strcmp(colours, "GRBG") ? SC_GRBG : SC_GBRG; s.black = 64;
        std::vector<uint8_t> shown(1280 * 720 * 4);
        t = now();
        const bool ok = sc_render(&s, raw.data(), raw.size(), shown.data(), 1280 * 4, shown.size(), false);
        const double took = now() - t;
        snprintf(path, sizeof(path), "camera/%s-%s.png", name, real ? "picture" : "pattern");
        printf("shown %d in %.0f ms, %s: %d\n", ok, took, path, ok && png(path, shown.data(), 1280, 720));
        chmod(path, 0600);
    }
    printf("%s\n", rc ? "FAILED" : "PASS");
    return rc;
}
