// SPDX-License-Identifier: MIT
// Development only: the first steps of USB4 on the running Surface, through diagnostics/SurfaceLab.cpp, without a new kernel for each step.
//   usb4 look              what the clocks, the switches and the ports say. Changes nothing, and touches neither router nor PHY without power
//   usb4 try PORT PROGRAM  starts the router of port 0 or 1 with its program (drivers/usb4/firmware.py), asks it for its configuration by its
//                          own ring in the memory, and puts everything back
// Nothing may be plugged into the port, and the T5 not into either of them. Each step is on the disk (usb4-trail.txt) before it is taken: a
// step that is wrong restarts the machine, and then the last line says which.
//
// The clocks need the supply CX at the level "nominal". Nobody here asks for it: both USB 3 controllers need the same one (glymur.dtsi) and
// run, by the firmware's request. That is inferred, not measured.
#include <CommonCrypto/CommonDigest.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <time.h>
#include <vector>
#include "Lab.h"
#include "../../drivers/usb4/Usb4Router.h"
#include "../../platform/smmu/AppsStream.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-usb4/X1EUsb4NhiRuntime.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-usb4/X1EUsb4Root.h"
extern "C" {
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/QcomSmem.h"
}
using namespace surface_usb4;

static Lab lab;
static int trail = -1;

struct Hard {
    unsigned index;
    const Port &p = port[index];
    LabWhich router = index ? LabRouter1 : LabRouter0;
    uint32_t phyFrom = uint32_t(p.phy - labPlaces[LabUsbPhy].at), auxFrom = uint32_t(p.aux - labPlaces[LabUsbPhy].at);
    uint32_t gccRd(uint32_t at) { return lab.get(LabGcc, at); }
    void gccWr(uint32_t at, uint32_t v) { lab.set(LabGcc, at, v); }
    uint32_t tcsrRd(uint32_t at) { return lab.get(LabTcsr, at); }
    void tcsrWr(uint32_t at, uint32_t v) { lab.set(LabTcsr, at, v); }
    uint32_t tlmmRd(uint32_t at) { return lab.get(LabTlmm, at); }
    void tlmmWr(uint32_t at, uint32_t v) { lab.set(LabTlmm, at, v); }
    uint32_t rtrRd(uint32_t at) { return lab.get(router, at); }
    void rtrWr(uint32_t at, uint32_t v) { lab.set(router, at, v); }
    uint32_t phyRd(uint32_t at) { return lab.get(LabUsbPhy, phyFrom + at); }
    void phyWr(uint32_t at, uint32_t v) { lab.set(LabUsbPhy, phyFrom + at, v); }
    void auxWr(unsigned which, uint32_t at, uint32_t v) { which ? lab.set(LabUsbAux, at, v) : lab.set(LabUsbPhy, auxFrom + at, v); }
    // usleep() may come back a little late, never early.
    void udelay(unsigned us) { usleep(us); }
    void mark(const char *what)
    {
        printf("  %s\n", what);
        fflush(stdout);
        if (trail < 0) return;
        dprintf(trail, "port %u: %s\n", index, what);
        fcntl(trail, F_FULLFSYNC);
    }

    // The router's own ring. Its addresses are below 4 GiB, and the SMMU makes the memory's out of them.
    static constexpr uint64_t window = 0x20000000;
    static constexpr uint32_t rings = 0x1000, buffer = x1e_usb4::kRing0BufSize, ringBytes = rings + 2 * x1e_usb4::kRing0Depth * buffer;
    Lab::Memory memory{};
    uint32_t nhiRd(uint32_t at) { return rtrRd(nhi + at); }
    void nhiWr(uint32_t at, uint32_t v) { rtrWr(nhi + at, v); }
    uint8_t *place(uint32_t at) { return const_cast<uint8_t *>(memory.data) + at; }
    x1e_usb4::ControlDescriptor *txDesc(uint32_t i) { return reinterpret_cast<x1e_usb4::ControlDescriptor *>(place(16 * i)); }
    x1e_usb4::ControlDescriptor *rxDesc(uint32_t i) { return reinterpret_cast<x1e_usb4::ControlDescriptor *>(place(rings / 2 + 16 * i)); }
    uint8_t *txBuf(uint32_t i) { return place(rings + buffer * i); }
    uint8_t *rxBuf(uint32_t i) { return place(rings + buffer * (x1e_usb4::kRing0Depth + i)); }
    uint64_t txRingIova() { return window; }
    uint64_t rxRingIova() { return window + rings / 2; }
    uint64_t txBufIova(uint32_t i) { return window + rings + buffer * i; }
    uint64_t rxBufIova(uint32_t i) { return window + rings + buffer * (x1e_usb4::kRing0Depth + i); }
    // The program's memory is not in the caches: only the order counts.
    void cleanCache(const void *, size_t) { __asm__ volatile("dsb sy" ::: "memory"); }
    void invCache(const void *, size_t) { __asm__ volatile("dsb sy" ::: "memory"); }
};

struct Smmu {
    uint32_t get(unsigned at) const { return lab.get(LabSmmu, at); }
    void set(unsigned at, uint32_t v) const { lab.set(LabSmmu, at, v); }
    void pause(unsigned us) const { usleep(us); }
    void barrier() const { __asm__ volatile("dsb sy" ::: "memory"); }
};

static bool power(uint32_t gdscr) { const uint32_t v = lab.get(LabGcc, gdscr); return v != UINT32_MAX && v >> 31; }

// What is plugged in, as the USB 3 controller of the port has it: a bit for each of its two sides, or -1 without power.
static int plugged(unsigned i)
{
    if (!power(port[i].usb30Gdscr)) return -1;
    const LabWhich usb = i ? LabUsb1 : LabUsb0;
    const uint32_t head = lab.get(usb, 0), sizes = lab.get(usb, 4);
    if (head == UINT32_MAX) return -1;
    int found = 0;
    for (unsigned k = 0; k < (sizes >> 24) && k < 4; ++k) {
        const uint32_t sc = lab.get(usb, (head & 255) + 0x400 + 16 * k);
        printf("    side %u: %08x%s\n", k, sc, sc & 1 ? ", something is there" : "");
        found |= int(sc & 1) << k;
    }
    return found;
}

static void look()
{
    printf("shared: PLL 7 %08x, PLL 8 %08x, votes %08x, buses %08x, pipes %08x, tunnels %08x, route %08x\n", lab.get(LabGcc, pll7), lab.get(LabGcc, pll8),
           lab.get(LabGcc, pllVotes), lab.get(LabGcc, busVotes), lab.get(LabGcc, pipeVotes), lab.get(LabGcc, tunnelVotes), lab.get(LabTcsr, route));
    for (unsigned i = 0; i < ports; ++i) {
        const Port &p = port[i];
        Hard h{i};
        printf("%s\n  switches: router %08x %08x, tunnel %08x %08x, USB 3 %08x, PHY %08x\n", p.name, h.gccRd(p.gdscr), h.gccRd(p.gdscr + 4), h.gccRd(p.tunnelGdscr),
               h.gccRd(p.tunnelGdscr + 4), h.gccRd(p.usb30Gdscr), h.gccRd(p.phyGdscr));
        printf("  resets: router %08x, parts %08x, tunnel %08x, PHY %08x %08x %08x %08x\n", h.gccRd(p.bcr), h.gccRd(p.misc), h.gccRd(p.tunnelBcr), h.gccRd(p.usb4PhyBcr),
               h.gccRd(p.dpPhyBcr), h.gccRd(p.usb3PhyBcr), h.gccRd(p.usb3PhyPhyBcr));
        printf("  clocks: %08x %08x %08x %08x %08x %08x %08x, from the PHY %08x %08x %08x %08x %08x %08x\n", h.gccRd(p.aggre), h.gccRd(p.cfgAhb), h.gccRd(p.master),
               h.gccRd(p.sideband), h.gccRd(p.tmu), h.gccRd(p.sys), h.gccRd(p.micro), h.gccRd(p.dp0), h.gccRd(p.dp1), h.gccRd(p.usbPipe), h.gccRd(p.rx0), h.gccRd(p.rx1), h.gccRd(p.p2rr2p));
        printf("  sources: %08x %08x %08x %08x, USB 3's clocks %08x %08x %08x\n", h.gccRd(p.rx0Mux), h.gccRd(p.rx1Mux), h.gccRd(p.p2rr2pMux), h.gccRd(p.sysMux), h.gccRd(p.usb3Aux),
               h.gccRd(p.usb3ComAux), h.gccRd(p.usb3Pipe));
        if (p.clkref) printf("  reference clock: %08x\n", h.tcsrRd(p.clkref));
        for (unsigned pad = i ? 172 : 163, k = 0; k < 3; ++k) printf("  pad %u: %08x %08x\n", pad + k, h.tlmmRd((pad + k) * 4096), h.tlmmRd((pad + k) * 4096 + 4));
        printf("  plugged in:\n");
        if (plugged(i) < 0) printf("    USB 3 has no power\n");
        const uint32_t aux = h.gccRd(p.usb3Aux);
        if (power(p.phyGdscr) && power(p.usb30Gdscr) && aux & 1 && !(aux >> 31) && !(h.gccRd(p.usb3PhyPhyBcr) & 1)) {
            printf("  PHY:");
            for (const unsigned at : {0x00, 0x04, 0x08, 0x0c, 0x10, 0x1c, 0x100, 0x104, 0x108, 0x10c, 0x110}) printf(" %x=%02x", at, h.phyRd(at) & 255);
            printf("\n");
        } else printf("  PHY: not looked at, it has no power or no clock\n");
        for (unsigned s = 0, count = lab.get(LabSmmu, 0x20) & 255; s < count; ++s) {
            const uint32_t smr = lab.get(LabSmmu, 0x800 + 4 * s);
            if (smr >> 31 && !((smr ^ p.stream) & 0x7fff & ~(smr >> 16))) printf("  stream %#x: slot %u has it already: %08x %08x\n", p.stream, s, smr, lab.get(LabSmmu, 0xc00 + 4 * s));
        }
    }
}

// The chip's own number, which makes the router's identity: used, and never shown.
static uint32_t number()
{
    const QcomSmem smem = {lab.at(LabSmem), labPlaces[LabSmem].bytes};
    QcomSmemPartition part{};
    uint32_t at = 0, bytes = 0;
    if (qcom_smem_partition(&smem, QCOM_SMEM_HOST_GLOBAL, QCOM_SMEM_HOST_GLOBAL, &part) || qcom_smem_find(&smem, &part, 137, &at, &bytes) || bytes < 100) return 0;
    printf("the chip: form %u, kind %u\n", lab.get(LabSmem, at), lab.get(LabSmem, at + 4));
    const uint32_t v = lab.get(LabSmem, at + 96);
    return v == UINT32_MAX ? 0 : v;
}

static bool ask(Hard &h)
{
    using namespace x1e_usb4;
    h.memory = lab.memory(Hard::ringBytes);
    const auto pages = lab.memory(5 * 4096);
    Smmu smmu;
    surface6::AppsStream<Smmu> stream(smmu, reinterpret_cast<volatile uint64_t *>(pages.data), pages.at, 5);
    h.mark("stream");
    unsigned why = stream.map(Hard::window, h.memory.at, (Hard::ringBytes + 4095) & ~4095u, surface6::AppsStream<Smmu>::Plain);
    if (!why) why = stream.open();
    if (!why) why = stream.route(h.p.stream, 0);
    if (why) { printf("the SMMU: %u\n", why); stream.close(); return false; }
    h.mark("ring");
    NhiControlChannel<Hard> ring(h);
    bool good = false;
    if (const int rc = ring.start()) printf("the ring does not start: %d, paths %#x\n", rc, h.nhiRd(kNhiCaps));
    else {
        auto read = [&](const ConfigRead &r, uint32_t *to) { return ring.readConfig(r, to); };
        uint32_t cs[9]{};
        if (read(ConfigRead{0, 0, 9, 0, 0, Space::Router}, cs)) {
            printf("the router answers:");
            for (unsigned i = 0; i < 7; ++i) printf(" %08x", cs[i]);
            printf(", identity %s\n", cs[7] | cs[8] ? "there" : "empty");
            RootInfo root{};
            if ((good = discoverRoot(read, root))) {
                printf("USB4 version %#x, maker %04x, product %04x, revision %u, %u adapters\n", root.usb4Version, root.vendor, root.device, root.revision, root.maxAdapter);
                for (unsigned i = 1; i <= root.maxAdapter; ++i)
                    if (root.adapters[i].type) printf("  adapter %2u: %06x, paths %u in, %u out%s\n", i, root.adapters[i].type, root.adapters[i].maxIn, root.adapters[i].maxOut, root.adapters[i].plugged ? ", plugged" : "");
                unsigned wrong = 0;
                for (unsigned i = 0; i < 10000; ++i) { uint32_t again[9]{}; wrong += !read(ConfigRead{0, 0, 9, 0, 0, Space::Router}, again) || memcmp(again, cs, sizeof(cs)); }
                printf("10000 more answers, %u wrong\n", wrong);
                good = !wrong;
            } else printf("but its adapters do not fit\n");
        } else printf("no answer\n");
        const auto &s = ring.stats();
        printf("ring: %u sent, %u received, %u errors, %u too late, %u without a question (kind %u)\n", s.txCount, s.rxCount, s.errors, s.timeouts, s.rxUnhandled, s.lastEventPdf);
        ring.stop();
        usleep(1000);
    }
    uint64_t far = 0;
    if (const uint32_t f = stream.fault(far)) printf("not allowed: reason %#x at %#llx\n", f, far);
    if (const uint32_t all = lab.get(LabSmmu, 0x48)) printf("a stream that nobody knows: %#x, stream %#x\n", all, lab.get(LabSmmu, 0x54));
    h.mark("stream off");
    stream.close();
    return good;
}

static int attempt(unsigned index, const char *path)
{
    std::vector<uint8_t> program(port[index].firmwareBytes + 1);
    const int f = open(path, O_RDONLY);
    const ssize_t n = f < 0 ? -1 : read(f, program.data(), program.size());
    if (f >= 0) close(f);
    if (n != ssize_t(port[index].firmwareBytes)) { fprintf(stderr, "%s is not the program of %s\n", path, port[index].name); return 1; }
    printf("%s, what is plugged in:\n", port[index].name);
    if (const int there = plugged(index)) { fprintf(stderr, there < 0 ? "USB 3 has no power\n" : "pull the plug out of this port first\n"); return 1; }
    const uint32_t serial = number();
    if (!serial) { fprintf(stderr, "the chip's number is not there\n"); return 1; }
    if ((trail = open("usb4-trail.txt", O_WRONLY | O_CREAT | O_APPEND, 0644)) < 0) { perror("usb4-trail.txt"); return 1; }
    // Nobody ends it in the middle: the port would not come back.
    for (const int s : {SIGINT, SIGTERM, SIGHUP, SIGPIPE}) signal(s, SIG_IGN);
    Hard h{index};
    Router<Hard> r(h, index);
    const uint64_t began = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    const int rc = r.start(program.data(), size_t(n), [](const uint8_t *d, size_t bytes, uint8_t *out) { CC_SHA256(d, CC_LONG(bytes), out); }, serial);
    printf("%s: %d, register %08x, %.1f ms; paths %#x, shared memory %#x, PHY %08x, calibrated %u times (%02x %02x)\n", r.step, rc, r.value,
           double(clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - began) / 1e6, r.caps, r.shared, r.phy.status, r.phy.rounds, r.phy.laneA & 255, r.phy.laneB & 255);
    bool good = false;
    if (!rc) {
        printf("lane 0: %08x\n", h.rtrRd(r.m.lane0));
        good = ask(h);
    }
    r.stop();
    printf("stopped, %d registers of USB 3 written back\n%s now:\n", r.restored, port[index].name);
    (void)plugged(index);
    return good ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "look")) { if (!lab.open()) return 1; look(); return 0; }
    if (argc == 4 && !strcmp(argv[1], "try") && (!strcmp(argv[2], "0") || !strcmp(argv[2], "1"))) return lab.open() ? attempt(argv[2][0] - '0', argv[3]) : 1;
    fprintf(stderr, "usage: usb4 look | usb4 try 0|1 PROGRAM\n");
    return 2;
}
