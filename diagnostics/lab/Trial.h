// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Development only. What `lab serve` keeps while it runs, for the trials that are sent to it (dynamic libraries, trials/*.cpp): the audio
// processor is started once and stays, as it will with the later driver. A trial has the entry `trial`.
#pragma once
#include <fcntl.h>
#include <initializer_list>
#include <stdarg.h>
#include <sys/stat.h>
#include <time.h>
#include "Lab.h"
#include "../../drivers/audio/AdspStart.h"
#include "../../drivers/audio/AdspLink.h"

// What the later drivers have from their kernel side, here from the running system.
struct Board {
    using Place = LabWhich;
    using Memory = Lab::Memory;
    static constexpr Place Smem = LabSmem, Mutex = LabMutex, Ipcc = LabIpcc, Rsc = LabRsc, CmdDb = LabCmdDb, Adsp = LabAdsp, AdspDtb = LabAdspDtb,
                           Smmu = LabSmmu, Lpass = LabLpass, Tlmm = LabTlmm;
    Lab &lab;
    int file[2] = {-1, -1};
    explicit Board(Lab &l) : lab(l) {}
    bool files(const char *folder)
    {
        static const char *const names[2] = {"adsp_dtbs.elf", "qcadsp8480.mbn"};
        for (unsigned i = 0; i < 2; ++i) {
            char path[512];
            snprintf(path, sizeof(path), "%s/%s", folder, names[i]);
            if ((file[i] = ::open(path, O_RDONLY)) < 0) { perror(path); return false; }
        }
        return true;
    }
    uint64_t size(unsigned i) const { struct stat s; return fstat(file[i], &s) ? 0 : uint64_t(s.st_size); }
    int read(unsigned i, uint64_t offset, void *to, size_t n) const { return pread(file[i], to, n, off_t(offset)) != ssize_t(n); }
    volatile uint8_t *at(Place p) { return lab.at(p); }
    uint32_t get(Place p, uint32_t o) { return lab.get(p, o); }
    void set(Place p, uint32_t o, uint32_t v) { lab.set(p, o, v); }
    static uint64_t address(Place p) { return labPlaces[p].at; }
    static uint64_t bytes(Place p) { return labPlaces[p].bytes; }
    Memory memory(uint32_t n) { return lab.memory(n); }
    Lab::Answer call(uint32_t what, uint32_t kinds, uint64_t a = 0, uint64_t b = 0, uint64_t c = 0, uint64_t d = 0) { return lab.call(what, kinds, a, b, c, d); }
    unsigned tell(const char *t) { return lab.tell(t); }
    void pause(unsigned us) { usleep(us); }
    void alone(bool) {}
    static constexpr uint32_t workBytes = 256 * 1024;
    uint8_t *work() { static uint8_t w[workBytes]; return w; }
    uint64_t now() const { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000; }
    __attribute__((format(printf, 2, 3))) void say(const char *f, ...) { va_list v; va_start(v, f); vprintf(f, v); va_end(v); }
};
using Start = surface8::AdspStart<Board>;
using Link = surface8::AdspLink<Board>;
struct Bench {
    Lab &lab;
    Board &board;
    Start &dsp;
    Link &talk;
    void *kept[16]{};       // of trials, for later ones
    int (*tick)(Bench &) = nullptr;     // of a trial, for as long as the program runs: together with the link's poll
    int step() { const int rc = talk.poll(); return rc ? rc : tick ? tick(*this) : 0; }
    // Looks at a stream's bank and at the SMMU as a whole, and says what was refused.
    void faults(const char *name, Start::Stream *s)
    {
        uint64_t far = 0;
        const uint32_t why = s ? s->fault(far) : 0;
        if (why) { printf("%s, not allowed: reason %#x at %#llx, syndrome %#x\n", name, why, far, lab.get(LabSmmu, s->base() + 0x68)); s->forgive(); }
        const uint32_t all = lab.get(LabSmmu, 0x48);
        if (all) { printf("a stream that nobody knows: %#x, stream %#x\n", all, lab.get(LabSmmu, 0x54)); lab.set(LabSmmu, 0x48, all); }
    }
};
static inline double now() { return double(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)) / 1e6; }
extern "C" int trial(Bench &, int argc, char **argv);
