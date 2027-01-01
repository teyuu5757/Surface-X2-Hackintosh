// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The program's side of diagnostics/SurfaceLab.cpp. Development only.
#pragma once
#include <IOKit/IOKitLib.h>
#include <mach/mach_time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "LabMap.h"

struct Lab {
    io_connect_t link = 0;
    volatile uint8_t *place[LabPlaces]{};

    bool open()
    {
        const io_service_t s = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("SurfaceLab"));
        const kern_return_t why = s ? IOServiceOpen(s, mach_task_self(), 0, &link) : kIOReturnNotFound;
        if (s) IOObjectRelease(s);
        uint64_t version = 0;
        uint32_t n = 1;
        if (why || IOConnectCallScalarMethod(link, LabHello, nullptr, 0, &version, &n)) { fprintf(stderr, "no SurfaceLab: %#x\n", why); return false; }
        printf("SurfaceLab of revision %llu\n", version);
        return true;
    }
    volatile uint8_t *at(LabWhich which)
    {
        if (!place[which]) place[which] = map(which, labPlaces[which].bytes);
        if (!place[which]) { fprintf(stderr, "cannot map %s\n", labPlaces[which].name); exit(1); }
        return place[which];
    }
    uint32_t get(LabWhich which, uint32_t offset) { return *reinterpret_cast<volatile uint32_t *>(at(which) + check(which, offset)); }
    uint64_t get64(LabWhich which, uint32_t offset) { return get(which, offset) | uint64_t(get(which, offset + 4)) << 32; }
    void set(LabWhich which, uint32_t offset, uint32_t value)
    {
        *reinterpret_cast<volatile uint32_t *>(at(which) + check(which, offset)) = value;
        __asm__ volatile("dsb sy" ::: "memory");
    }
    struct Memory { volatile uint8_t *data = nullptr; uint64_t at = 0; uint32_t bytes = 0; };
    // One piece of 16 MiB for as long as the system runs, found again by the next run of the program. Its first page says what is in it; the
    // rest is given out from the front, and begins anew only when no device works in it any more (KEEP).
    struct Arena { uint64_t magic, at, bytes, used, keep; uint32_t notes[64]; };
    volatile Arena *arena = nullptr;
    volatile Arena *store()
    {
        if (arena) return arena;
        static constexpr uint64_t mark = 0x53757266414c4142;
        if (auto *old = map(LabBuffers, 0, true)) {
            arena = reinterpret_cast<volatile Arena *>(old);
            if (arena->magic != mark) { fprintf(stderr, "the memory of an earlier run is not whole\n"); exit(1); }
        } else {
            const uint64_t in = 16u << 20;
            uint64_t out[2]{};
            uint32_t n = 2;
            const kern_return_t why = IOConnectCallScalarMethod(link, LabBuffer, &in, 1, out, &n);
            if (why || out[0] != LabBuffers || !(old = map(LabBuffers, in))) { fprintf(stderr, "no memory: %#x\n", why); exit(1); }
            arena = reinterpret_cast<volatile Arena *>(old);
            arena->at = out[1];
            arena->bytes = in;
            arena->magic = mark;
        }
        if (!arena->keep) arena->used = LabPage;
        return arena;
    }
    Memory memory(uint32_t bytes)
    {
        auto *a = store();
        const uint32_t n = (bytes + LabPage - 1) / LabPage * LabPage;
        if (a->used + n > a->bytes) { fprintf(stderr, "no memory left\n"); exit(1); }
        Memory m;
        m.data = reinterpret_cast<volatile uint8_t *>(a) + a->used;
        m.at = a->at + a->used;
        m.bytes = n;
        a->used += n;
        for (uint32_t i = 0; i < n; i += 8) *reinterpret_cast<volatile uint64_t *>(m.data + i) = 0;
        __asm__ volatile("dsb sy" ::: "memory");
        return m;
    }
    struct Answer { int64_t x0; uint64_t x1, x2, x3, again; bool fine() const { return !x0 && !x1; } };
    Answer call(uint32_t what, uint32_t kinds, uint64_t a = 0, uint64_t b = 0, uint64_t c = 0, uint64_t d = 0)
    {
        const uint64_t in[8] = {0x42000000u | what, kinds, a, b, c, d, 0, 0};
        for (unsigned tries = 0;; ++tries) {
            uint64_t out[5]{};
            uint32_t n = 5;
            const kern_return_t why = IOConnectCallScalarMethod(link, LabCall, in, 8, out, &n);
            if (why) { fprintf(stderr, "call %#x refused: %#x\n", what, why); exit(1); }
            const Answer r{int64_t(out[0]), out[1], out[2], out[3], out[4]};
            if (r.x0 != -12 || tries == 20) return r;       // busy
            usleep(30000);
        }
    }
    unsigned tell(const char *text)
    {
        uint64_t out = 0;
        uint32_t n = 1;
        const kern_return_t why = IOConnectCallMethod(link, LabTell, nullptr, 0, text, strlen(text) + 1, &out, &n, nullptr, nullptr);
        return why ? unsigned(why) : unsigned(out);
    }

private:
    volatile uint8_t *map(unsigned type, uint64_t bytes, bool quiet = false)
    {
        mach_vm_address_t where = 0;
        mach_vm_size_t size = 0;
        const kern_return_t why = IOConnectMapMemory64(link, type, mach_task_self(), &where, &size, kIOMapAnywhere);
        if (why && quiet) return nullptr;
        if (why || size < bytes) { fprintf(stderr, "map %u: %#x, %llu bytes\n", type, why, size); return nullptr; }
        return reinterpret_cast<volatile uint8_t *>(where);
    }
    static uint32_t check(LabWhich which, uint32_t offset)
    {
        if (offset % 4 || offset > labPlaces[which].bytes - 4) { fprintf(stderr, "outside of %s: %#x\n", labPlaces[which].name, offset); exit(1); }
        return offset;
    }
};
