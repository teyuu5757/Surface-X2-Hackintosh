// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// A Snapdragon X2 as far as the start of one of its Hexagon processors needs one: votes, the always-on processor, the secure world, the SMMU, the
// shared memory, and the processor itself, which reads and writes only what the SMMU gives it and answers calls. What the real machine would not
// survive, or would silently do wrong, ends the test.
//
// The processor of the kernel has caches, and the NPU does not see into them: what a program writes reaches the memory only with sync(), and
// what the NPU has written is seen only after it, unless something newer was in the caches: then that goes over it.
#pragma once
#undef NDEBUG
#include "../../platform/RailVotes.h"
#include <atomic>
#include <cassert>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>
extern "C" {
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-cdsp/X1ECdspCore.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/QcomGlink.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/QcomSmem.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/QcomSmp2p.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/X1EFastRpcCore.h"
}

// What a processor of this kind must be started with, written down here a second time: glymur.dtsi, qcom_q6v5_pas.c.
struct Kind {
    const char *name;
    unsigned tree, main, out, in, reason, pid, client, streams[2];
    uint64_t at, treeAt;
    uint32_t bytes;
    std::vector<std::string> rails;     // the first STAY have other users too, and never go below nominal
    unsigned stay;
    std::string way;
};

struct Machine {
    enum Place : unsigned { Smem, Mutex, Ipcc, Rsc, CmdDb, Smmu, Adsp, AdspDtb, Cdsp, CdspDtb, Places };
    static constexpr uint32_t workBytes = 262144;
    struct Memory { volatile uint8_t *data = nullptr; uint64_t at = 0; uint32_t bytes = 0; };
    struct Answer { int64_t x0; uint64_t x1, x2, x3; bool fine() const { return !x0 && !x1; } };

    const Kind &kind;
    std::map<uint32_t, uint32_t> reg[Places];
    std::vector<uint8_t> ram, tree = std::vector<uint8_t>(0x80000, 0xa5), names = std::vector<uint8_t>(0x20000), file[2], scratch = std::vector<uint8_t>(workBytes);
    std::vector<uint64_t> shared = std::vector<uint64_t>(0x200000 / 8);
    // The kernel's memory: first what lies past the caches (memory()), then the rest, of which DRAM is what the NPU finds and SEEN what the
    // caches had when they last agreed with it. Its pages of 16 KiB lie in another order than their addresses.
    static constexpr uint32_t plain = 4u << 20, poolSize = 64u << 20, leaf = 16384;
    alignas(16384) static inline uint8_t pool[poolSize], dram[poolSize], seen[poolSize];
    uint32_t used = 0, poolBytes = plain;
    static constexpr uint64_t poolAt = 0x8c4000000;
    std::string said, broken;                   // BROKEN: what does not work this time
    std::atomic<uint64_t> now{0};
    uint64_t startedAt = 0;
    bool held = false, on = false, header[2]{}, placed[2]{}, started[2]{}, shown[2]{}, handed = false, opens = true, done = false;
    unsigned lastNumber = 0, answered = 0, rings[3]{};
    std::map<std::string, uint32_t> votes;
    std::map<uint32_t, std::string> called;     // the votes' addresses

    explicit Machine(const Kind &k) : kind(k), ram(k.bytes, 0xa5)
    {
        uint8_t *s = smem();
        const uint32_t toc = 0x1ff000;
        const uint32_t parts[2][3] = {{0x10000, 0x20000, k.pid << 16}, {0x40000, 0x4000, 0xfffefffeu}};
        word(s, toc, 0x434f5424); word(s, toc + 4, 1); word(s, toc + 8, 2);
        for (unsigned i = 0; i < 2; ++i) {
            const uint32_t e = toc + 32 + 48 * i, at = parts[i][0], n = parts[i][1];
            word(s, e, at); word(s, e + 4, n); word(s, e + 12, parts[i][2]); word(s, e + 16, 64);
            word(s, at, 0x54525024); word(s, at + 4, parts[i][2]); word(s, at + 8, n); word(s, at + 12, 32); word(s, at + 16, n);
        }
        all = {smem(), 0x200000};
        assert(!qcom_smem_partition(&all, 0, uint16_t(k.pid), &part) && !qcom_smem_partition(&all, QCOM_SMEM_HOST_GLOBAL, QCOM_SMEM_HOST_GLOBAL, &global));
        // The directory of the votes: two more than are needed, so that a wrong one can be asked for.
        std::vector<std::string> list = k.rails;
        list.push_back(k.way); list.push_back("xo.lvl"); list.push_back("mx.lvl"); list.push_back("SH0");
        const unsigned n = unsigned(list.size());
        put32(names, 4, 0x0c0330db);
        put16(names, 8, 1); put16(names, 10, 0); put16(names, 12, uint16_t(24 * n)); put16(names, 14, uint16_t(n));
        for (unsigned i = 0; i < n; ++i) {
            const unsigned e = 144 + 24 * i;
            strncpy(reinterpret_cast<char *>(&names[e]), list[i].c_str(), 8);
            put32(names, e + 16, 0x30000 + 0x10 * i);
            called[0x30000 + 0x10 * i] = list[i];
            put16(names, e + 20, 8); put16(names, e + 22, uint16_t(8 * i));
            for (unsigned l = 0; l < 4; ++l) put16(names, 144 + 24 * n + 8 * i + 2 * l, uint16_t(l ? 128 * (l + 1) : 0));       // off, nominal, and two above
        }
    }

    static void word(uint8_t *to, uint32_t at, uint32_t v) { memcpy(to + at, &v, 4); }
    static void put16(std::vector<uint8_t> &f, unsigned at, uint16_t v) { memcpy(&f[at], &v, 2); }
    static void put32(std::vector<uint8_t> &f, unsigned at, uint32_t v) { memcpy(&f[at], &v, 4); }
    uint8_t *smem() { return reinterpret_cast<uint8_t *>(shared.data()); }

    // ---- what a driver is given
    uint8_t *work() { return scratch.data(); }
    surface6::RailWishes wishes{};
    surface6::RailWishes &rails() { return wishes; }
    // One lock for the whole machine, in place of all of the kernel's.
    static inline std::recursive_mutex core;
    static inline std::condition_variable_any bell;
    static inline thread_local bool ending = false;             // the thread is to end: its waits are cut short
    static inline unsigned depth = 0;
    using Lock = std::lock_guard<std::recursive_mutex>;
    struct Gate {
        static inline Machine *machine = nullptr;
        void lock() { core.lock(); ++depth; }
        void unlock() { assert(depth); --depth; core.unlock(); }
        // Time goes by for the NPU as well; another thread may come in.
        bool wait(void *, unsigned us, bool firm)
        {
            assert(depth == 1);
            if (ending && !firm) return false;
            if (machine) machine->pass(us < 1000 ? us : 1000);
            depth = 0;
            { std::unique_lock<std::recursive_mutex> l(core, std::adopt_lock); (void)bell.wait_for(l, std::chrono::microseconds(us < 50 ? us : 50)); l.release(); }
            depth = 1;
            return true;
        }
        void wake(void *) { bell.notify_all(); }
        void *l = this;
        void free() {}
    };
    void pass(uint64_t us) { Lock l(core); now += us; step(); }
    void alone(bool yes)
    {
        // Several drivers and threads want it.
        for (;;) { { Lock l(core); if (held != yes) { held = yes; return; } assert(yes); } std::this_thread::yield(); }
    }
    void pause(unsigned us) { pass(us); std::this_thread::yield(); }
    void spin(unsigned us) { pass(us); }
    // The number of the calling thread.
    static int32_t thread() { static std::atomic<int32_t> next{100}; thread_local const int32_t mine = ++next; return mine; }
    uint64_t clock() { return now; }
    uint64_t synced = 0;                        // bytes
    void sync(const void *data, uint64_t bytes)
    {
        Lock l(core);
        synced += bytes;
        const auto *p = static_cast<const uint8_t *>(data);
        assert(p >= pool + plain && p + bytes <= pool + poolSize);
        for (size_t a = size_t(p - pool) & ~size_t(63); a < size_t(p - pool) + bytes; a += 64) {
            if (memcmp(pool + a, seen + a, 64)) memcpy(dram + a, pool + a, 64); else memcpy(pool + a, dram + a, 64);
            memcpy(seen + a, pool + a, 64);
        }
    }
    // Pieces of whole 16 KiB, kept apart by size when they come back, full of 0xdd.
    static inline size_t heapAt = plain;
    static inline std::multimap<size_t, size_t> back;
    static inline size_t taken = 0;
    size_t leaves = ~size_t(0);                 // so many more there are
    uint8_t *some(uint64_t bytes)
    {
        Lock l(core);
        const size_t n = (size_t(bytes) + leaf - 1) & ~size_t(leaf - 1);
        if (n / leaf > leaves) return nullptr;
        if (leaves != ~size_t(0)) leaves -= n / leaf;
        size_t at;
        if (auto i = back.find(n); i != back.end()) { at = i->second; back.erase(i); }
        else { at = heapAt; heapAt += n; assert(heapAt <= poolSize); }
        taken += n;
        // The zeros are in the caches only.
        memset(pool + at, 0, n);
        memset(dram + at, 0xdd, n);
        memset(seen + at, 0xdd, n);
        return pool + at;
    }
    void none(uint8_t *p, uint64_t bytes)
    {
        Lock l(core);
        const size_t n = (size_t(bytes) + leaf - 1) & ~size_t(leaf - 1), at = size_t(p - pool);
        taken -= n;
        for (auto *m : {pool, dram, seen}) memset(m + at, 0xdd, n);
        back.emplace(n, at);
    }
    static uint64_t placeOf(size_t at) { return poolAt + ((at / leaf) ^ (at >= plain ? 7 : 0)) * leaf + at % leaf; }
    struct Held { uint8_t *data; uint64_t at; uint32_t bytes; };
    Held grab(uint32_t bytes) { assert(bytes == leaf); uint8_t *p = some(bytes); if (p) sync(p, bytes); return p ? Held{p, placeOf(size_t(p - pool)), bytes} : Held{}; }
    void drop(Held &h) { if (h.data) none(h.data, h.bytes); h = {}; }
    struct Pages {
        Machine *m;
        uint8_t *data;
        uint64_t bytes;
        bool fixed;
        bool whole;                             // a piece of its own, which goes back with it
        bool valid() const { return m; }
        uint64_t at(uint64_t o, uint64_t &run) const
        {
            if (foreign) { run = leaf - o % leaf; return foreign + o; }
            const size_t p = size_t(data - pool) + o; run = leaf - p % leaf; return placeOf(p);
        }
        bool sync(uint64_t o, uint64_t n) const { if (o > bytes || n > bytes - o) return false; if (!foreign) m->sync(data + o, n); return true; }
        // Memory of the test's own program, which has no part in the game of the caches: it is found at places of its own.
        uint64_t foreign = 0;
        static Pages of(uint32_t, uint64_t at, uint64_t bytes)
        {
            Lock l(core);
            auto *m = Gate::machine;
            const uint64_t place = m->others.empty() ? 0x900000000 : (m->others.rbegin()->first + m->others.rbegin()->second.second + 0x3fff) & ~0x3fffull;
            m->others[place] = {reinterpret_cast<uint8_t *>(at), bytes};
            ++m->lent;
            return {m, reinterpret_cast<uint8_t *>(at), bytes, false, false, place};
        }
        void drop() { if (m && foreign) { Lock l(core); m->others.erase(foreign); } if (m && whole) m->none(data, bytes); if (m) { Lock l(core); --m->lent; } *this = {}; }
    };
    std::map<uint64_t, std::pair<uint8_t *, uint64_t>> others;
    bool snoops = false;                        // the NPU sees the caches after all
    int lent = 0;
    Pages pages(uint64_t bytes, bool) { uint8_t *p = some(bytes); if (p) { Lock l(core); ++lent; } return p ? Pages{this, p, bytes, false, true, 0} : Pages{}; }
    Pages of(uint8_t *data, uint64_t bytes, bool fixed = false) { Lock l(core); ++lent; return {this, data, bytes, fixed, false, 0}; }
    void say(const char *f, ...) { char t[400]; va_list v; va_start(v, f); vsnprintf(t, sizeof t, f, v); va_end(v); said += t; }
    unsigned place(Place p) { assert(p >= Adsp); return p == Cdsp || p == Adsp; }           // 1: the firmware's, 0: the device tree's
    bool show(Place p) { if (broken == "addresses") return false; shown[place(p)] = true; return true; }
    void hide(Place p) { shown[place(p)] = false; }
    volatile uint8_t *at(Place p)
    {
        if (p == Smem) return smem();
        // Somebody else's memory from the moment on that the secure world has taken it over.
        assert(shown[place(p)] && !started[place(p)]);
        return place(p) ? ram.data() : tree.data();
    }
    uint64_t address(Place p) { return place(p) ? kind.at : kind.treeAt; }
    uint64_t bytes(Place p) { return place(p) ? ram.size() : tree.size(); }
    uint64_t size(unsigned i) { return file[i].size(); }
    int read(unsigned i, uint64_t o, void *to, size_t n) { if (o > file[i].size() || n > file[i].size() - o) return -1; memcpy(to, file[i].data() + o, n); return 0; }
    Memory memory(uint32_t n)
    {
        n = (n + 16383) & ~16383u;
        if (n > poolBytes - used) return {};
        Memory m{pool + used, poolAt + used, n};
        memset(pool + used, 0, n);
        used += n;
        return m;
    }
    unsigned tell(const char *text)
    {
        const std::string t = text, want = "{class: image, res: load_state, name: " + std::string(kind.name) + ", val: ";
        assert(t == want + "on}" || t == want + "off}");
        if (broken == "tell") return 5;
        on = t == want + "on}";
        return 0;
    }
    uint32_t get(Place p, uint32_t o)
    {
        Lock l(core);
        if (p == CmdDb) { uint32_t v; memcpy(&v, &names[o], 4); return v; }
        if (p == Mutex) return broken == "mutex" ? 7 : reg[p][o];
        if (p == Rsc) return o == 0 ? 0x00030000 : (done ? 2 : 0) | (o == 0xd00 ? reg[Rsc][o] : 0);
        assert(p == Smmu);
        return smmu(o);
    }
    void set(Place p, uint32_t o, uint32_t v)
    {
        Lock l(core);
        if (p == Smmu) return smmu(o, v);
        if (p == Rsc) return rsc(o, v);
        if (p == Mutex) { assert(o == 0 && v <= 1); reg[p][o] = v; return; }
        assert(p == Ipcc && o == 0xc && v >> 16 == kind.client && (v & 0xffff) <= 2);
        ++rings[v & 0xffff];
    }

    // ---- the box for power votes, as QcomRpmh.c uses it: what stands in it counts when it is told to go
    void rsc(uint32_t o, uint32_t v)
    {
        assert(held || o == 0);
        reg[Rsc][o] = v;
        if (broken == "votes") return;
        done = true;
        // The commands: a kind, an address and the data, 20 bytes apart (rpmh-rsc.c). The address is one of the directory's.
        if (const auto c = called.find(v); c != called.end()) lastVote = c->second;
        else if (!lastVote.empty() && last + 4 == o) { vote(lastVote, v); lastVote.clear(); }
        last = o;
    }
    std::string lastVote;
    uint32_t last = 0;
    void vote(const std::string &what, uint32_t v)
    {
        votes[what] = v;
        const bool rail = what.find(".lvl") != std::string::npos;
        if (started[1] && !handed && broken != "late" && broken != "fatal") assert(!"a vote is changed before the processor has its own");
        for (unsigned i = 0; i < kind.rails.size(); ++i) if (kind.rails[i] == what) assert(v == 3 || v == (i >= kind.stay ? 0u : 1u));
        if (what == kind.way) assert(v == (1u << 30 | 1u << 29 | 0x3fff) || v == 1u << 30);
        else if (what == "xo.lvl") assert(v == 3);
        else assert(rail && std::string("mx.lvl SH0").find(what) == std::string::npos);     // nobody else's
    }
    bool powered()
    {
        for (const auto &r : kind.rails) if (votes[r] != 3) return false;
        return on && votes[kind.way] >> 29 == 3 && votes["xo.lvl"] == 3;
    }
    // Afterwards: what is the processor's alone is off, the rest at nominal.
    bool dark()
    {
        for (unsigned i = 0; i < kind.rails.size(); ++i) if (votes[kind.rails[i]] != (i < kind.stay && votes.count(kind.rails[i]) ? 1u : 0u) && votes[kind.rails[i]]) return false;
        return !(votes[kind.way] >> 29 & 1);
    }

    // ---- memory as a device finds it, and the SMMU as it was found on the Surface
    uint8_t *physical(uint64_t a)
    {
        if (a >= kind.at && a < kind.at + ram.size()) return ram.data() + (a - kind.at);
        if (a >= kind.treeAt && a < kind.treeAt + tree.size()) return tree.data() + (a - kind.treeAt);
        if (a >= 0xffe00000 && a < 0x100000000) return smem() + (a - 0xffe00000);
        if (auto i = others.upper_bound(a); i != others.begin() && a < (--i)->first + i->second.second) return i->second.first + (a - i->first);
        assert(a >= poolAt && a < poolAt + sizeof pool);
        const size_t at = size_t(a - poolAt);
        return at < plain ? pool + at : dram + ((at / leaf) ^ 7) * leaf + at % leaf;
    }
    // It remembers where a page led until it is told to forget; what led nowhere is not remembered.
    std::map<std::pair<unsigned, uint64_t>, std::pair<uint64_t, uint64_t>> known;
    uint64_t walk(unsigned stream, uint64_t address, uint64_t *leaf = nullptr)
    {
        Lock l(core);
        auto &s = reg[Smmu];
        unsigned hits = 0;
        uint64_t found = 0;
        for (unsigned i = 0; i < 64; ++i) {
            const uint32_t e = s[0x800 + 4 * i];
            if (!(e >> 31) || ((e ^ stream) & 0x7fff & ~(e >> 16))) continue;
            ++hits;                                 // two that match: the SMMU stops both
            const unsigned base = 4096 * (128 + (s[0xc00 + 4 * i] & 255));
            if (!(s[base] & 1)) continue;
            uint64_t t = (s[base + 0x20] | uint64_t(s[base + 0x24]) << 32) & 0xfffffff000ULL, e64 = 0;
            if (address >> 36) continue;
            if (const auto k = known.find({base, address >> 12}); k != known.end()) { if (leaf) *leaf = k->second.second; found = k->second.first + (address & 4095); continue; }
            bool block = false;
            for (int shift = 30; t && shift >= 12; shift -= 9) {
                memcpy(&e64, physical(t + 8 * (address >> shift & 511)), 8);
                if (!(e64 & 1)) { t = 0; break; }
                if (shift > 12 && !(e64 & 2)) { block = true; t = e64 & 0xffffe00000ULL; break; }
                t = e64 & 0xfffffff000ULL;
            }
            if (leaf) *leaf = e64;
            found = t ? t + (address & (block ? 0x1fffff : 4095)) : 0;
            if (t) known[{base, address >> 12}] = {found & ~4095ull, e64};
        }
        assert(hits < 2);
        return found;
    }
    uint32_t smmu(uint32_t o)
    {
        auto &s = reg[Smmu];
        if (o == 0) return 0x00250406;
        if (o == 0x24) return 0x6000006f;
        if (o == 0x20) return 64;
        if (o >= 0x1000 && o < 0x1400 && (!s.count(o) || !s[o])) return 0x20000;
        if (o >= 0x80000 && (o & 0xfff) == 0x7f4) return 0;
        if (broken == "bank" && o >= 0x80000 && !(o & 0xfff)) return 0;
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
    static constexpr uint32_t reaches[3][3] = {{0xffe00000, 0x200000, 3}, {0x01f40000, 0x40000, 1}, {0x0c300000, 0x10000, 3}};
    Answer call(uint32_t what, uint32_t kinds, uint64_t a = 0, uint64_t b = 0, uint64_t c = 0, uint64_t d = 0)
    {
        assert(what >> 8 == 2 && (a == kind.tree || a == kind.main));
        const unsigned i = a == kind.main;
        switch (what & 255) {
        case 1:
            assert(kinds == 0x82 && !memcmp(physical(b), "\x7f" "ELF", 4) && !started[i] && powered());
            assert(!i || started[0]);                       // the device tree first (qcom_pas_start)
            header[i] = broken != (i ? "header" : "tree header");
            return {header[i] ? 0 : -1, 0, 0, 0};
        case 2: assert(header[i] && b == (i ? kind.at : kind.treeAt) && c <= (i ? ram.size() : tree.size())); placed[i] = broken != "place"; return {0, placed[i] ? 0ull : 5ull, 0, 0};
        case 5:
            assert(header[i] && placed[i] && powered() && whole(i) && sees());
            if (broken == (i ? "start" : "tree start")) return {-1, 0, 0, 0};
            started[i] = true;
            if (i) startedAt = now;
            return {0, 0, 0, 0};
        case 6: assert(header[i] && (!i || !linked)); header[i] = placed[i] = started[i] = false; return {0, 0, 0, 0};
        case 0x21: {
            assert(a == kind.main && c == 16);
            uint64_t to[2];
            memcpy(to, physical(d), 16);
            if (broken == "rights") return {0, 0, 0, 0};
            std::vector<uint32_t> w = {1, 3, 0, 0, 28, 28 + 48, 28 + 96};
            for (const auto &r : reaches) { w.insert(w.end(), {1, r[0], r[0], r[1], r[2], 0}); w.resize(w.size() + 6); }
            if (broken == "odd rights") w[8] = 0x1000;
            if (broken == "long rights" && to[1] < 20000) return {-1, 0, 20, 20000};
            assert(to[1] >= w.size() * 4);
            memcpy(physical(to[0]), w.data(), w.size() * 4);
            return {0, 0, 0, w.size() * 4};
        }
        }
        assert(!"an unknown call");
        return {};
    }
    // Every byte of the image's place: the pieces of the file, and zeros for what has none. (The secure world checks it by their hashes.)
    bool whole(unsigned i)
    {
        const auto &f = file[i], &r = i ? ram : tree;
        uint32_t head, flags;
        uint16_t count;
        memcpy(&head, &f[28], 4); memcpy(&count, &f[44], 2);
        for (unsigned k = 0; k < count; ++k) {
            uint32_t p[8];
            memcpy(p, &f[head + 32 * k], 32);
            flags = p[6];
            if (p[0] != 1 || (flags >> 24 & 7) == 2 || !p[5]) continue;
            const uint64_t at = p[3] - (i ? kind.at : kind.treeAt);
            if (at + p[5] > r.size() || memcmp(&r[at], &f[p[1]], p[4])) return false;
            for (uint32_t z = p[4]; z < p[5]; ++z) if (r[at + z]) return false;
        }
        return true;
    }
    // It reaches its two images, and what the secure world has named, at their own addresses, and nothing beside them.
    bool sees()
    {
        for (const unsigned s : kind.streams) {
            for (uint64_t a = kind.at; a < kind.at + ram.size(); a += 4096) if (walk(s, a) != a) return false;
            for (uint64_t a = kind.treeAt; a < kind.treeAt + tree.size(); a += 4096) if (walk(s, a) != a) return false;
            for (const auto &r : reaches) for (uint64_t a = r[0]; a < uint64_t(r[0]) + r[1]; a += 4096) {
                uint64_t leaf = 0;
                if (walk(s, a, &leaf) != a || !(leaf & 0x80) != !!(r[2] & 2)) return false;
            }
            const uint64_t end = kind.at + ram.size();         // the device tree's place may follow at once
            if (walk(s, kind.at - 4096) || (end != kind.treeAt && walk(s, end)) || walk(s, kind.treeAt + tree.size()) || walk(s, poolAt) || walk(s, 0x10000000)) return false;
        }
        return true;
    }

    // ---- the processor
    QcomSmem all{};
    QcomSmemPartition part{}, global{};
    QcomGlink far{};
    QcomGlinkChannel *service = nullptr;
    std::vector<uint8_t> storage = std::vector<uint8_t>(16 * 1024);
    bool linked = false;
    volatile uint8_t *item(unsigned id, uint32_t *n = nullptr)
    {
        uint32_t at = 0, bytes = 0;
        if (qcom_smem_find(&all, &part, uint16_t(id), &at, &bytes)) return nullptr;
        if (n) *n = bytes;
        return smem() + at;
    }
    void state(uint32_t v)
    {
        (void)qcom_smem_alloc(&all, &part, uint16_t(kind.in), QCOM_SMP2P_ITEM_BYTES);
        auto *w = reinterpret_cast<volatile uint32_t *>(item(kind.in));
        if (w[0] != QCOM_SMP2P_MAGIC) {
            QcomSmp2p s{};
            qcom_smp2p_init_out(&s, w, uint16_t(kind.pid), 0);
            (void)qcom_smp2p_add_entry(&s, "slave-kernel");
        }
        w[9] = v;
    }
    void step()
    {
        if (!started[1]) return;
        const uint64_t t = now - startedAt;
        if (broken == "fatal") {
            const char *why = "a test of the end";
            (void)qcom_smem_alloc(&all, &global, uint16_t(kind.reason), 64);
            uint32_t at, n;
            assert(!qcom_smem_find(&all, &global, uint16_t(kind.reason), &at, &n));
            strcpy(reinterpret_cast<char *>(smem() + at), why);
            state(1);
            return;
        }
        if (broken == "late") return;
        // It looks for the other side's states and queues when it begins.
        if (t < 30000) return;
        uint32_t v = 2;
        if (t >= 50000) { v |= 4; handed = true; }
        if ((broken == "dies" && linked && far.rx_data) || dying) v |= 1;
        const auto *ours = reinterpret_cast<volatile uint32_t *>(item(kind.out));
        assert(ours && ours[0] == QCOM_SMP2P_MAGIC && ours[2] == kind.pid << 16 && rings[2]);
        state(v);
        if (t >= 60000 && kind.pid == 5) link();
    }
    void link()
    {
        uint32_t n = 0;
        auto *w = reinterpret_cast<volatile uint32_t *>(item(478));
        volatile uint8_t *in = item(479, &n);
        assert(w && in && n == 16384);
        if (broken == "queue") return;
        if (!linked) {
            assert(!w[0] && !w[1] && !w[2] && !w[3]);
            assert(!qcom_smem_alloc(&all, &part, 480, 16384));
            qcom_glink_init(&far, {w + 3, w + 2, item(480), 16384}, {w + 1, w, in, n}, [](void *) {}, nullptr);
            linked = true;
            if (broken != "channel") {
                const QcomGlinkClient c{[](void *, QcomGlinkChannel *, int) {}, [](void *self, QcomGlinkChannel *, const uint8_t *data, uint32_t n) { static_cast<Machine *>(self)->take(data, n); }};
                service = qcom_glink_channel(&far, "fastrpcglink-apps-dsp", 1024, 16, storage.data(), &c, this, opens);
            }
            // It has other things to say as well, which nobody here has asked for.
            (void)qcom_glink_channel(&far, "IPCRTR", 64, 1, extra, &nobody, nullptr, 1);
        }
        assert(qcom_glink_poll(&far) >= 0);
        if (broken == "garbage" && far.rx_data) { volatile uint32_t *q = reinterpret_cast<volatile uint32_t *>(item(480)); for (unsigned i = 0; i < 4096; ++i) q[i] = 0xffffffff; w[3] = (w[3] + 64) % 16384; }
        speak();
        // A thread of the NPU that is free again takes what has waited for it.
        while (!ready.empty()) { const X1ECdspMsg m = ready.front(); ready.erase(ready.begin()); run(m); }
        for (size_t i = 0; i < answers.size();) {
            if (now < answers[i].at || qcom_glink_send(&far, service, answers[i].data, 16)) { ++i; continue; }
            answers.erase(answers.begin() + long(i));
        }
    }
    uint8_t extra[64]{};
    static inline const QcomGlinkClient nobody{[](void *, QcomGlinkChannel *, int) {}, [](void *, QcomGlinkChannel *, const uint8_t *, uint32_t) {}};
    struct Reply { uint8_t data[16]; uint64_t at; };
    std::vector<Reply> answers;
    // ONLYLATER: not before RELEASE. An answer that is to come too late must not hang on a time: this clock goes on with every thread, and on a busy Mac 30 ms of it were over before the one that waited looked.
    static constexpr uint32_t OnlyLater = ~0u;
    void answer(uint64_t mark, int32_t result, uint64_t after = 0) { Reply r{}; memcpy(r.data, &mark, 8); memcpy(r.data + 8, &result, 4); r.at = after == OnlyLater ? ~0ull : now + after; answers.push_back(r); released(mark); }
    void release() { Lock l(core); for (auto &r : answers) if (r.at == ~0ull) r.at = now; }
#include "Programs.h"
};
