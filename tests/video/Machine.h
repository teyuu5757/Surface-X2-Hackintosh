// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// A Snapdragon X2 as far as its video unit needs one: clocks and switches that come on in time, the secure world, the SMMU, and the unit's
// firmware up to its first word. What would stop the real machine ends the test: a register without power or clock, the second codec, which
// this chip does not have, memory that no table gives.
#pragma once
#undef NDEBUG
#include "../../platform/RailVotes.h"
#include <cassert>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <array>
#include <functional>
#include <map>
#include <string>
#include <vector>

struct Machine {
    enum Place : unsigned { Rsc, CmdDb, Smmu, Gcc, Video, VideoCc, VideoRam, Places };
    static constexpr uint32_t workBytes = 262144;
    struct Memory { volatile uint8_t *data = nullptr; uint64_t at = 0; uint32_t bytes = 0; };
    struct Answer { int64_t x0; uint64_t x1, x2, x3; bool fine() const { return !x0 && !x1; } };

    std::map<uint32_t, uint32_t> reg[Places];
    std::vector<uint8_t> ram = std::vector<uint8_t>(0xc00000, 0xa5), names = std::vector<uint8_t>(0x20000), file, scratch = std::vector<uint8_t>(workBytes);
    alignas(4096) static inline uint8_t pool[32u << 20];
    uint32_t used = 0, poolBytes = sizeof pool;
    static constexpr uint64_t poolAt = 0x8c4000000, heapAt = 0x8d0000000, ramAt = 0x92900000;
    uint8_t *heap = nullptr;                    // the kernel's memory, if a test has some
    uint64_t heapBytes = 0;
    std::string said, broken;                   // BROKEN: what does not work this time
    uint64_t now = 0;
    bool held = false, authenticated = false, initialized = false, placed = false, booted = false;
    unsigned parts = 0, asked = 0, smcs = 0, pllConfig = 0;
    std::map<std::string, uint32_t> votes;
    std::function<void(uint32_t, uint32_t)> wrote;    // the unit's side of its registers

    // ---- what a driver is given
    uint8_t *work() { return scratch.data(); }
    void alone(bool on) { assert(held != on); held = on; }
    surface6::RailWishes wishes{};
    surface6::RailWishes &rails() { assert(held); return wishes; }
    void pause(unsigned us) { now += us; }
    void say(const char *f, ...) { char t[400]; va_list v; va_start(v, f); vsnprintf(t, sizeof t, f, v); va_end(v); said += t; }
    // The firmware's place: seen by the processor only while nobody runs there.
    bool shown = true;
    bool show(Place p) { assert(p == VideoRam && !authenticated); return shown = broken != "show"; }
    void hide(Place p) { assert(p == VideoRam); shown = false; }
    volatile uint8_t *at(Place p) { assert(p == VideoRam && shown); return ram.data(); }
    static uint64_t address(Place p) { assert(p == VideoRam); return ramAt; }
    static uint64_t bytes(Place p) { assert(p == VideoRam); return 0xc00000; }
    uint64_t size() { return file.size(); }
    int read(uint64_t o, void *to, size_t n) { if (o > file.size() || n > file.size() - o) return -1; memcpy(to, file.data() + o, n); return 0; }
    Memory memory(uint32_t n)
    {
        n = (n + 16383) & ~16383u;
        if (n > poolBytes - used) return {};
        Memory m{pool + used, poolAt + used, n};
        memset(pool + used, 0, n);
        used += n;
        return m;
    }

    // ---- memory as a device finds it
    uint8_t *physical(uint64_t a)
    {
        if (a >= ramAt && a < ramAt + ram.size()) return ram.data() + (a - ramAt);
        if (a >= heapAt && a < heapAt + heapBytes) return heap + ((a - heapAt) ^ 4096);        // no two pages in a row, as engine.cpp gives them
        assert(a >= poolAt && a < poolAt + sizeof pool);
        return pool + (a - poolAt);
    }
    // The SMMU remembers where a page led until it is told to forget: a table that was changed counts only then. What led nowhere is not remembered.
    std::map<std::pair<unsigned, uint64_t>, std::pair<uint64_t, uint64_t>> known;
    // Where ADDRESS leads for STREAM, or 0. LEAF gets the entry.
    uint64_t walk(unsigned stream, uint64_t address, uint64_t *leaf = nullptr)
    {
        auto &s = reg[Smmu];
        for (unsigned i = 0; i < 64; ++i) {
            const uint32_t e = s[0x800 + 4 * i];
            if (!(e >> 31) || ((e ^ stream) & 0x7fff & ~(e >> 16))) continue;
            const unsigned base = 4096 * (128 + (s[0xc00 + 4 * i] & 255));
            if (!(s[base] & 1)) return 0;
            if (const auto k = known.find({base, address >> 12}); k != known.end()) { if (leaf) *leaf = k->second.second; return k->second.first + (address & 4095); }
            uint64_t t = (s[base + 0x20] | uint64_t(s[base + 0x24]) << 32) & 0xfffffff000ULL, e64 = 0;
            for (int shift = 30; shift >= 12; shift -= 9) {
                memcpy(&e64, physical(t + 8 * (address >> shift & 511)), 8);
                if (!(e64 & 1)) return 0;
                if (shift > 12 && !(e64 & 2)) { if (leaf) *leaf = e64; return (e64 & 0xffffe00000ULL) + (address & 0x1fffff); }
                t = e64 & 0xfffffff000ULL;
            }
            if (leaf) *leaf = e64;
            known[{base, address >> 12}] = {t, e64};
            return t + (address & 4095);
        }
        return 0;
    }

    // ---- the clocks
    bool is(Place p, unsigned o, uint32_t bits) { return (reg[p][o] & bits) == bits; }
    bool runs(Place p, unsigned o) { return is(p, o, 1) && !(reg[p][o] & 4); }
    bool ccUp() { return runs(Gcc, 0x32004); }
    bool pllUp() { return is(VideoCc, 0, 5) && is(VideoCc, 4, 1) && broken != "pll"; }
    bool powered(unsigned o) { return !(reg[VideoCc][o] & 1) && broken != (o == 0x8034 ? "controller" : "codec"); }
    bool sourceUp() { return (reg[VideoCc][0x8004] >> 8 & 7) == 0 || pllUp(); }
    bool controllerUp() { return powered(0x8034) && runs(VideoCc, 0x805c) && runs(VideoCc, 0x804c) && runs(Gcc, 0x32030) && pllUp() && reg[VideoCc][0x8004] >> 8 == 1; }
    // After a reset the unit holds its codec's clock back and lets its interrupts through.
    void cold() { reg[Video][0xb0088] = 1; reg[Video][0xb0010] = 0; }
    bool codecUp() { return controllerUp() && powered(0x8068) && runs(VideoCc, 0x807c) && runs(VideoCc, 0x808c) && runs(Gcc, 0x3201c); }
    static bool second(Place p, unsigned o)
    {
        if (p == Gcc) return o == 0x32044 || o == 0x32010;
        if (p == VideoCc) return (o >= 0x80a0 && o <= 0x80c8) || o == 0x80d8 || o == 0x8118;
        return p == Video && ((o >= 0x40000 && o < 0x80000));
    }
    void check(Place p, unsigned o)
    {
        assert(!(o & 3) && !second(p, o));
        if (p == Gcc) assert(o >= 0x32000 && o < 0x33000);
        if (p == VideoCc) { assert(o < 0x10000); assert(ccUp()); }
        if (p == Video) { assert(o < 0xf0000); assert(controllerUp()); if (o < 0xa0000) assert(codecUp()); }
    }
    uint32_t get(Place p, uint32_t o)
    {
        check(p, o);
        if (p == Rsc) return rsc(o);
        if (p == Smmu) return smmu(o);
        uint32_t v = 0;
        if (p == CmdDb) { memcpy(&v, names.data() + o, 4); return v; }
        v = reg[p][o];
        if (p == Gcc) return clock(p, o, v);
        if (p == VideoCc) {
            if (o == 0) return (v & ~(1u << 31)) | (v & 4 && locked && broken != "pll" ? 1u << 31 : 0);
            if (o == 0x8000) return (v & ~(1u << 31)) | (v & 2 || users() ? 0 : 1u << 31);
            if (o == 0x8034 || o == 0x8068) return (v & ~(1u << 31)) | (powered(o) ? 1u << 31 : 0);
            if (o == 0x8038 || o == 0x806c) return powered(o - 4) ? 1u << 16 : 1u << 15;
            if (o == 0x809c) return 2;
            if (o == 0x8060) return 1;
            return clock(p, o, v);
        }
        if (p == Video) {
            if (o == 0xb0080) return codecUp() ? 2 : 0;
            if (o >= 0x70 && o < 0x80) return 1u << 22;
            if (o == 0xe0004 || o == 0xe0030 || o == 0xb0060) return reg[p][o - 4] & 1;
            if (o == 0xb0058) return 0;
        }
        return v;
    }
    bool users() { return runs(VideoCc, 0x804c) || runs(VideoCc, 0x805c); }
    bool locked = false;
    // Bit 31 of a clock's register: it stands still.
    uint32_t clock(Place p, uint32_t o, uint32_t v)
    {
        bool source = true;
        if (p == Gcc && o == 0x32004) source = broken != "ahb";
        if (p == VideoCc && (o == 0x804c || o == 0x805c)) source = powered(0x8034) && sourceUp() && broken != "controllerClock";
        if (p == VideoCc && (o == 0x807c || o == 0x808c)) source = powered(0x8068) && sourceUp() && broken != "codecClock";
        return (v & ~(1u << 31)) | (v & 1 && !(v & 4) && source ? 0 : 1u << 31);
    }
    void set(Place p, uint32_t o, uint32_t v)
    {
        check(p, o);
        if (p == Rsc) { rsc(o, v); return; }
        if (p == Smmu) { smmu(o, v); return; }
        if (p == VideoCc) {
            // The PLL may be set up only while it is still, and the switches fall only once nothing uses them.
            if (o >= 0x10 && o <= 0x28 && o != 0x18) { assert(!locked); reg[p][o] = v; return; }
            if (o == 4 && !(v & 1)) { assert(!users() || (reg[p][0x8004] >> 8 & 7) == 0); locked = false; }
            if (o == 4 && v & 1) {
                assert(is(p, 0, 4) && reg[p][0x20] == 0x25c400e7 && reg[p][0x24] == 0x0a8060e0 && reg[p][0x28] == 0xf51dea20 && reg[p][0x1c] == 2);
                assert((reg[p][0x10] >> 16) == 0x44);
                locked = true;
            }
            if (o == 0x8000 && v & 1) v = broken == "source" ? v : v & ~1u;
            if (o == 0x8068 && v & 1) assert(!runs(p, 0x807c) && !runs(p, 0x808c));
            if (o == 0x8034 && v & 1) assert(!powered(0x8068) && !runs(p, 0x804c) && !runs(p, 0x805c));
            if (o == 0x8068 && !(v & 1)) assert(powered(0x8034));
            if (o == 0x8034 && v & 1) cold();
        }
        reg[p][o] = v;
        if (p == Video) { if (o == 0xa0048) boot(); if (wrote) wrote(o, v); }
    }
    unsigned mhz() { return unsigned(((uint64_t(reg[VideoCc][0x10] & 0xffff) << 16 | (reg[VideoCc][0x14] & 0xffff)) * 192 / 10 + 32768) >> 16); }

    // ---- the box for power votes, as QcomRpmh.c uses it: what is asked for counts at once
    uint32_t rsc(uint32_t o) { return o == 0 ? reg[Rsc].count(0) ? reg[Rsc][0] : 0x00030000 : (done ? 2 : 0) | (o == 0xd00 ? reg[Rsc][o] : 0); }
    bool done = false;
    void rsc(uint32_t o, uint32_t v) { reg[Rsc][o] = v; done = broken != "votes"; }

    // ---- the SMMU as it was found on the Surface, with 128 banks and 111 of them real
    uint32_t smmu(uint32_t o)
    {
        auto &s = reg[Smmu];
        if (o == 0) return 0x00250406;
        if (o == 0x24) return 0x6000006f;
        if (o == 0x20) return 64;
        if (o >= 0x1000 && o < 0x1400 && (!s.count(o) || !s[o])) return 0x20000;
        if (o >= 0x80000 && (o & 0xfff) == 0x7f4) return 0;
        return s.count(o) ? s[o] : 0;
    }
    void smmu(uint32_t o, uint32_t v)
    {
        if (o >= 0x800 && o < 0x1400) assert(held);         // shared with other drivers
        if (o >= 0x80000 && (o & 0xfff) == 0x58) { reg[Smmu][o] &= ~v; return; }
        if (o >= 0x80000 && ((o & 0xfff) == 0x618 || !(o & 0xfff))) for (auto k = known.begin(); k != known.end();) k = k->first.first == (o & ~0xfffu) ? known.erase(k) : std::next(k);
        reg[Smmu][o] = v;
    }

    // ---- the secure world
    Answer call(uint32_t what, uint32_t kinds, uint64_t a = 0, uint64_t b = 0, uint64_t c = 0, uint64_t d = 0)
    {
        ++smcs;
        if (what == 0xc08) {
            assert(authenticated && kinds == 4 && !b);
            static constexpr uint64_t want[3][3] = {{0, 0, 0x1000000}, {1, 0x1000000, 0x24800000}, {5, 0x25800000, 0xda600000}};
            assert(asked < 3 && a == want[asked][0] && c == want[asked][1] && d == want[asked][2]);
            ++asked;
            if (broken == "parts") return {-1, 0, 0, 0};
            ++parts;
            return {0, 0, 0, 0};
        }
        assert(what >> 8 == 2 && a == 9);
        switch (what & 255) {
        case 7: return {0, broken != "known", 0, 0};
        case 1: assert(kinds == 0x82 && b >= poolAt && !memcmp(physical(b), "\x7f" "ELF", 4)); initialized = broken != "header"; return {initialized ? 0 : -1, 0, 0, 0};
        case 2: assert(initialized && b == ramAt && c <= ram.size()); placed = broken != "place"; return {0, placed ? 0ull : 5ull, 0, 0};
        case 5: assert(!shown && initialized && codecUp() && firmwareSeen() && !reg[Video][0xb0088] && (reg[Video][0xb0010] & 12) == 12); authenticated = broken != "start"; return {authenticated ? 0 : -1, 0, 0, 0};
        case 6: assert(initialized); initialized = authenticated = placed = booted = false; parts = asked = 0; return {0, 0, 0, 0};
        }
        assert(!"an unknown call");
        return {};
    }
    // The firmware finds itself at 0, privileged, and nothing behind its end; the data's streams do not see it.
    bool firmwareSeen()
    {
        for (uint64_t a = 0; a < ram.size(); a += 4096) {
            uint64_t leaf = 0;
            if (walk(0x19e2, a, &leaf) != ramAt + a || leaf & 0xc0) return false;
            assert(!walk(0x1940, a));
        }
        return !walk(0x19e2, ram.size());
    }
    void boot()
    {
        auto &v = reg[Video];
        assert(v[0xa0048] == 1);
        if (broken == "silent") return;
        const uint32_t at = v[0xa0064], n = v[0xa0068];
        bool good = authenticated && parts == 3 && at >= 0x25800000 && !(at & 0xfffff) && n && !(n & 0xfffff) && v[0xa0054] == at && v[0xa0050] == 1 && v[0xa0058] == 0;
        for (uint32_t o = 0; good && o < n; o += 4096) good = walk(0x1940, at + o) && walk(0x1944, at + o) && walk(0x19e0, at + o);
        if (good) good = (v[0xa005c] & 3) == 1 && walk(0x1940, v[0xa005c] & ~3u);
        booted = good;
        v[0xa004c] = good ? 1 : 4;
    }

    // ---- an image with three pieces to load, one of them larger in memory than in the file, and the names of the votes
    static void put32(std::vector<uint8_t> &to, size_t at, uint32_t v) { if (to.size() < at + 4) to.resize(at + 4); memcpy(&to[at], &v, 4); }
    static void put16(std::vector<uint8_t> &to, size_t at, uint16_t v) { memcpy(&to[at], &v, 2); }
};
