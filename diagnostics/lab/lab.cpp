// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Development only: the steps to sound, sensors and cameras, one by one, on the running Surface (diagnostics/SurfaceLab.cpp).
//   lab survey          looks, and changes nothing
//   lab names           all names of the power processor's directory
//   lab load DIR        loads the audio processor from the files of DIR, reads what it wants to reach, and lets go of it again
//   lab serve DIR       starts it, opens the link, and runs trials (Trial.h) until it is ended
//   lab stop            stops the processor. The machine has restarted by itself after that once
#include <dlfcn.h>
#include "Trial.h"
extern "C" {
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/QcomRpmh.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/QcomScm.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/QcomSmem.h"
}

static Lab lab;

static Board board{lab};

static void table(unsigned image, const uint32_t *w, unsigned n)
{
    if (n < 4) return;
    printf("table of image %u: version %u, %u entries\n", image, w[0], w[1]);
    for (unsigned i = 0; i < w[1] && 4 + i < n; ++i) {
        const uint32_t *e = w + w[4 + i] / 4;
        if (w[4 + i] / 4 + 6 > n) break;
        // remoteproc.h: carveout (0) da, pa, len, flags, reserved, name; devmem (1) the same.
        printf("  %u: kind %u da=%#x pa=%#x len=%#x flags=%#x name=%.32s\n", i, e[0], e[1], e[2], e[3], e[4], reinterpret_cast<const char *>(e + 6));
    }
    if (n < 400) { for (unsigned i = 0; i < n; ++i) printf("%s%08x", i % 12 ? " " : i ? "\n    " : "    ", w[i]); printf("\n"); }
}

static void words(LabWhich which, uint32_t offset, unsigned n)
{
    for (unsigned i = 0; i < n; ++i) printf("%s%08x", i ? " " : "", lab.get(which, offset + 4 * i));
}

static void sharedMemory()
{
    const QcomSmem smem = {lab.at(LabSmem), labPlaces[LabSmem].bytes};
    printf("directory of the shared memory: ");
    words(LabSmem, 0x1ff000, 8);
    printf("\n");
    static const struct { uint16_t host; const char *name; } hosts[] = {{QCOM_SMEM_HOST_GLOBAL, "all"}, {1, "modem"}, {2, "audio"}, {3, "sensors"},
                                                                      {5, "compute"}, {8, "spss"}, {14, "soccp"}};
    for (const auto &h : hosts) {
        QcomSmemPartition p{};
        const int rc = qcom_smem_partition(&smem, h.host == QCOM_SMEM_HOST_GLOBAL ? QCOM_SMEM_HOST_GLOBAL : QCOM_SMEM_HOST_APPS, h.host, &p);
        if (rc) { printf("  %-8s no partition (%d)\n", h.name, rc); continue; }
        printf("  %-8s at %#x, %#x bytes, items:", h.name, p.offset, p.size);
        for (unsigned i = 0; i < 1024; ++i) {
            uint32_t at = 0, bytes = 0;
            if (!qcom_smem_find(&smem, &p, uint16_t(i), &at, &bytes)) printf(" %u(%u)", i, bytes);
        }
        printf("\n");
        if (h.host != 2) continue;
        for (uint16_t item : {443, 429, 478}) {
            uint32_t at = 0, bytes = 0;
            if (qcom_smem_find(&smem, &p, item, &at, &bytes)) continue;
            printf("    item %u: ", item);
            words(LabSmem, at, bytes < 64 ? bytes / 4 : 16);
            printf("\n");
        }
    }
}

static void votes()
{
    printf("always-on processor's box: ");
    static uint8_t db[0x20000];
    for (unsigned i = 0; i < sizeof(db); i += 4) { const uint32_t w = lab.get(LabCmdDb, i); memcpy(db + i, &w, 4); }
    printf("(not looked at here)\nvotes: id=%08x\n", lab.get(LabRsc, 0));
    for (const char *name : {"lcx.lvl", "lmx.lvl", "cx.lvl", "mx.lvl", "mmcx.lvl", "mxc.lvl", "mxa.lvl", "ldob1", "ldob15", "ldob18", "ldoe3", "bobb1", "xo.lvl"}) {
        QcomRpmhResource r{};
        const int rc = qcom_cmd_db_find(db, sizeof(db), name, &r);
        printf("  %-8s rc=%d address=%#x levels:", name, rc, r.address);
        for (unsigned i = 0; !rc && i < r.level_count; ++i) printf(" %u", r.levels[i]);
        printf("\n");
    }
}

static void secureWorld()
{
    for (uint32_t what : {0x0201u, 0x0202u, 0x0205u, 0x0206u, 0x0207u, 0x0221u, 0x0c1cu, 0x0c1eu}) {
        const auto r = lab.call(0x0601, 1, 0x42000000u | what);
        printf("call %#06x: asked x0=%lld, there=%llu\n", what, r.x0, r.x1);
    }
    for (uint32_t image : {1u, 36u}) {
        const auto r = lab.call(QCOM_SCM_SVC_PIL << 8 | QCOM_SCM_PAS_IS_SUPPORTED, qcom_scm_args(1, 0, 0, 0), image);
        printf("image %u: x0=%lld supported=%llu\n", image, r.x0, r.x1);
    }
}

static void streams()
{
    const uint32_t id0 = lab.get(LabSmmu, 0x20), id1 = lab.get(LabSmmu, 0x24), id2 = lab.get(LabSmmu, 0x28);
    const unsigned groups = id0 & 255, banks = id1 & 255, page = id1 >> 31 ? 65536 : 4096, pages = 1u << ((id1 >> 28 & 7) + 1);
    printf("smmu: cr0=%08x id=%08x %08x %08x groups=%u banks=%u (stage 2 only %u) page=%u pages=%u\n", lab.get(LabSmmu, 0), id0, id1, id2, groups, banks,
           id1 >> 16 & 255, page, pages);
    printf("  faults: gfsr=%08x gfar=%08x%08x syn=%08x %08x %08x\n", lab.get(LabSmmu, 0x48), lab.get(LabSmmu, 0x44), lab.get(LabSmmu, 0x40),
           lab.get(LabSmmu, 0x50), lab.get(LabSmmu, 0x54), lab.get(LabSmmu, 0x58));
    bool used[256]{};
    for (unsigned i = 0; i < groups; ++i) {
        const uint32_t smr = lab.get(LabSmmu, 0x800 + 4 * i), route = lab.get(LabSmmu, 0xc00 + 4 * i);
        if (!(smr >> 31)) continue;
        printf("  slot %3u: stream %04x mask %04x -> %s %u (%08x)\n", i, smr & 0x7fff, smr >> 16 & 0x7fff,
               (route >> 16 & 3) == 0 ? "bank" : (route >> 16 & 3) == 1 ? "bypass" : "fault", route & 255, route);
        if ((route >> 16 & 3) == 0 && (route & 255) < banks) used[route & 255] = true;
    }
    for (unsigned b = 0; b < banks; ++b) {
        const uint32_t bar = lab.get(LabSmmu, page + 4 * b), base = page * (pages + b);
        if (used[b] && (bar >> 16 & 3) == 3) used[bar >> 8 & 255] = true;
        if (!used[b]) {
            printf("  free %3u: cbar=%08x sctlr=%08x ttbr0=%08x%08x ttbr1=%08x%08x fsr=%08x\n", b, bar, lab.get(LabSmmu, base), lab.get(LabSmmu, base + 0x24),
                   lab.get(LabSmmu, base + 0x20), lab.get(LabSmmu, base + 0x2c), lab.get(LabSmmu, base + 0x28), lab.get(LabSmmu, base + 0x58));
            continue;
        }
        printf("  bank %3u: cbar=%08x cba2r=%08x sctlr=%08x ttbr0=%08x%08x tcr=%08x tcr2=%08x mair=%08x fsr=%08x far=%08x%08x\n", b, bar,
               lab.get(LabSmmu, page + 0x800 + 4 * b), lab.get(LabSmmu, base), lab.get(LabSmmu, base + 0x24), lab.get(LabSmmu, base + 0x20),
               lab.get(LabSmmu, base + 0x30), lab.get(LabSmmu, base + 0x10), lab.get(LabSmmu, base + 0x38), lab.get(LabSmmu, base + 0x58),
               lab.get(LabSmmu, base + 0x64), lab.get(LabSmmu, base + 0x60));
    }
}

static void pins()
{
    static const struct { unsigned pin; const char *what; } known[] = {{76, "camera power chip"}, {85, "rear light"}, {109, "infrared reset"}, {111, "rear reset"},
                                                                     {113, "front light"}, {204, "amplifiers"}, {239, "front reset"}};
    for (const auto &k : known) printf("pin %3u (%s): %08x %08x\n", k.pin, k.what, lab.get(LabTlmm, 0x1000 * k.pin), lab.get(LabTlmm, 0x1000 * k.pin + 4));
}

static int names()
{
    static uint8_t db[0x20000];
    for (unsigned i = 0; i < sizeof(db); i += 4) { const uint32_t w = lab.get(LabCmdDb, i); memcpy(db + i, &w, 4); }
    auto half = [](unsigned at) { return unsigned(db[at] | db[at + 1] << 8); };
    for (unsigned s = 0; s < 8 && half(8 + 16 * s); ++s) {
        const unsigned heads = 144 + half(10 + 16 * s), count = half(14 + 16 * s);
        printf("kind %u:", half(8 + 16 * s));
        for (unsigned e = 0; e < count && heads + 24 * e + 24 <= sizeof(db); ++e) {
            uint32_t a;
            memcpy(&a, db + heads + 24 * e + 16, 4);
            printf(" %.8s=%#x", db + heads + 24 * e, a);
        }
        printf("\n");
    }
    return 0;
}

static Start dsp{board};
static Link talk{dsp};
static Start::Stream *own;

// The three streams that are the audio processor's: entries of a run before this one, when the processor is off.
static void clean()
{
    for (unsigned i = 16; i < (lab.get(LabSmmu, 0x20) & 255); ++i) {
        const uint32_t e = lab.get(LabSmmu, 0x800 + 4 * i), to = lab.get(LabSmmu, 0xc00 + 4 * i), id = e & 0x7fff;
        if (!(e >> 31) || (to >> 16 & 3) || id < 0x1000 || id > 0x1067) continue;
        printf("(stream %#x of an earlier run: entry %u, bank %u)\n", id, i, to & 255);
        lab.set(LabSmmu, 0x800 + 4 * i, 0);
        lab.set(LabSmmu, 0xc00 + 4 * i, 1u << 17);
        lab.set(LabSmmu, 4096 * (128 + (to & 255)), 0);
        lab.set(LabSmmu, 0x1000 + 4 * (to & 255), 0x20000);
    }
}

static int end()
{
    dsp.loaded[0] = dsp.loaded[1] = dsp.voted = true;
    dsp.stop();
    if (dsp.loaded[0] || dsp.loaded[1]) { printf("FAILED: it does not stop\n"); return 1; }
    clean();
    lab.store()->keep = 0;
    return 0;
}

static int begin(const char *folder)
{
    if (lab.store()->keep) { printf("(one from before is ended first)\n"); if (end()) return 1; lab.arena->used = LabPage; }
    if (!board.files(folder)) return 1;
    clean();
    int rc = dsp.prepare();
    if (rc) { printf("prepare: %d\n", rc); dsp.stop(); return rc; }
    // As remoteproc does it: everything may be reached before anything starts; the device tree first, then the processor.
    static uint32_t words[16384];
    const auto memory = lab.memory(Start::tablePages * 4096);
    own = new Start::Stream{dsp.registers, reinterpret_cast<volatile uint64_t *>(memory.data), memory.at, Start::tablePages};
    unsigned have = 0;
    if ((rc = dsp.load(0)) || !(have = dsp.wants(1, words, 16384)) || (rc = dsp.allow(*own, words, have))) {
        printf("FAILED: %u words, %d\n", have, rc);
        own->close();
        dsp.stop();
        return 1;
    }
    lab.arena->keep = 1;
    if ((rc = dsp.go(0)) || (rc = dsp.load(1)) || (rc = dsp.go(1))) { end(); return rc; }
    const double from = now();
    uint32_t last = ~0u;
    for (unsigned i = 0; i < 500; ++i) {
        const uint32_t v = dsp.look();
        if (v != last) { printf("%6.1f ms: states %#x%s%s%s\n", now() - from, v, v & 1 ? " FATAL" : "", v & 2 ? " ready" : "", v & 4 ? " handover" : ""); last = v; }
        if (v & 1 || (v & 6) == 6) break;
        usleep(10000);
    }
    if ((last & 3) == 2) { dsp.voted = !dsp.vote(false); return 0; }
    char text[160];
    dsp.reason(text, sizeof(text));
    printf("FAILED: %s\n", text);
    end();
    return 1;
}

static int load(const char *folder)
{
    if (!board.files(folder)) return 1;
    static uint32_t words[16384];
    int rc = dsp.prepare();
    for (unsigned i = 0; !rc && i < Start::Images; ++i) if (!(rc = dsp.load(i))) table(Start::numbers[i], words, dsp.wants(i, words, 16384));
    dsp.stop();
    printf("%s\n", rc ? "FAILED" : "PASS: both images are accepted");
    return rc;
}

// Starts the processor and the link, keeps both going, and runs what is asked for: a file lab.run with the path of a trial and its words.
// What it prints goes to lab.out, with a last line "exit N".
static int serve(const char *folder)
{
    if (begin(folder)) return 1;
    int rc = talk.open();
    if (!rc) rc = talk.openRouter();
    printf("link and router: %d; its channels: %s\n", rc, talk.glink.unknown_names);
    if (rc) return rc;
    printf("serving\n");
    static Bench bench{lab, board, dsp, talk};
    const int own1 = dup(1);
    uint32_t last = dsp.value;
    for (;;) {
        if ((rc = bench.step())) { printf("the link is broken, or what a trial has left: %d\n", rc); bench.tick = nullptr; if (talk.poll()) return rc; }
        const uint32_t v = dsp.look();
        if (v != last) {
            char text[160] = "";
            if (v & 1) dsp.reason(text, sizeof(text));
            printf("states %#x %s\n", last = v, text);
        }
        if (FILE *f = fopen("lab.run", "r")) {
            char line[1024] = "", *words[16];
            (void)fgets(line, sizeof(line), f);
            fclose(f);
            unlink("lab.run");
            int n = 0;
            for (char *w = strtok(line, " \n"); w && n < 16; w = strtok(nullptr, " \n")) words[n++] = w;
            if (n && !strcmp(words[0], "quit")) {
                const double from = now();
                const bool ready = talk.leave();
                printf("it is %s to go after %.0f ms, states %#x\n", ready ? "ready" : "NOT ready", now() - from, dsp.value);
                fflush(stdout);
                return ready ? end() : 1;
            }
            const int out = ::open("lab.out", O_WRONLY | O_CREAT | O_TRUNC, 0644);
            fflush(stdout);
            dup2(out, 1);
            close(out);
            void *code = n ? dlopen(words[0], RTLD_NOW | RTLD_LOCAL) : nullptr;
            auto *go = code ? reinterpret_cast<int (*)(Bench &, int, char **)>(dlsym(code, "trial")) : nullptr;
            if (!go) printf("no trial: %s\n", dlerror());
            rc = go ? go(bench, n, words) : 1;
            bench.faults("the processor", own);
            printf("exit %d\n", rc);
            fflush(stdout);
            dup2(own1, 1);
        }
        usleep(bench.tick ? 300 : 2000);
    }
}

int main(int argc, char **argv)
{
    setvbuf(stdout, nullptr, _IOLBF, 0);
    if (argc < 2 || !lab.open()) return 1;
    if (!strcmp(argv[1], "survey")) {
        // In the order of what could go wrong: the last line that is there says where.
        sharedMemory();
        votes();
        pins();
        streams();
        secureWorld();
        printf("done\n");
        return 0;
    }
    if (!strcmp(argv[1], "names")) return names();
    if (!strcmp(argv[1], "stop")) return end();
    if (!strcmp(argv[1], "load") && argc > 2) return load(argv[2]);
    if (!strcmp(argv[1], "serve") && argc > 2) return serve(argv[2]);
    return 1;
}
