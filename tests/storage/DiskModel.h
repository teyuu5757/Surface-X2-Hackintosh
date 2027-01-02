// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The model of a disk, its port and the SMMU, for nvme.cpp and tests/usb4/serve.cpp. It ends the test at every write that is not expected, at every
// sector written outside of what may be written, and at every access of the disk that the SMMU would not let through.
#pragma once
#undef NDEBUG
#include <array>
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>
#define private public            // for the round through the end of a queue
#include "../../drivers/storage/NvmeDisk.h"
#undef private
#include "../../drivers/storage/DiskLanes.h"
#include "../../platform/Shared.h"
using namespace surface6;
using A = DiskArea;

static unsigned crc32(const uint8_t *p, unsigned n)
{
    unsigned x = ~0u;
    while (n--) { x ^= *p++; for (int b = 0; b < 8; ++b) x = x >> 1 ^ (x & 1 ? 0xedb88320u : 0); }
    return ~x;
}
static void put(uint8_t *p, uint64_t v, unsigned n) { while (n--) { *p++ = uint8_t(v); v >>= 8; } }
static uint64_t take(const uint8_t *p, unsigned n) { uint64_t v = 0; while (n--) v = v << 8 | p[n]; return v; }
// A type as people write it, into the order of the disk.
static void type(uint8_t *p, const char *text)
{
    unsigned a, b, c, d[8];
    assert(sscanf(text, "%8x-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x", &a, &b, &c, d, d + 1, d + 2, d + 3, d + 4, d + 5, d + 6, d + 7) == 11);
    put(p, a, 4); put(p + 4, b, 2); put(p + 6, c, 2);
    for (int i = 0; i < 8; ++i) p[8 + i] = uint8_t(d[i]);
}

// The drivers' own lines, which real_lines.py takes out of DiskBoard.h and TunnelBoard.h: whose branch of the stream table is known, and not read.
struct InsideBoard {
    const SmmuTurn *turns;
#include "disk_ours.inc"
};
struct VisitorBoard {
    const SmmuTurn *turns;
    struct Fence { unsigned who; uint64_t at; bool made; } fence[4];
    unsigned fences;
#include "tunnel_ours.inc"
};

struct Machine {
    static constexpr uint64_t streams = 0x140000000ULL, branch = 0x160000000ULL, refusals = 0x150000000ULL, ring = 0x170000000ULL;
    static constexpr uint64_t pool = 0x98000000ULL;     // of the Wi-Fi card's driver, with its own branch in it
    static constexpr unsigned inside = 0x50100;         // the disk in the machine; WHO is the one in question
    unsigned who = inside, topTag = 0xffde;
    // Who may look at what: the loader's map, asked by the same M6CheckRam() as on the Surface. In macOS's own memory are our drivers' buffers and tables.
    static constexpr uint64_t kernel = 0x200000000ULL, span = 0x200000000ULL;
    std::unique_ptr<M6Ram> ram = std::make_unique<M6Ram>();
    SmmuTurn shared{};                  // whose branch is where, as the drivers tell each other
    VisitorBoard visitor{};             // tables of other disks that came by cable
    std::map<unsigned, uint64_t> others;        // places in the directory that do not name the firmware's branch
    unsigned looks = 0, refusedLook = 0;        // the kernel has no place for the window: the so many-th look at a table or a queue
    void branchOf(unsigned index, uint64_t at) { others[index] = level1[index] = at | 9; }
    std::vector<uint8_t> store;         // the buffer, with a guard on both sides
    void *buffer, *tables;
    uint64_t bufferAt = 0x234600000ULL, tablesAt = 0x345678000ULL;
    std::vector<uint64_t> smmuMemory = std::vector<uint64_t>(2 * NvmeStream<Machine>::bytes / 8), queue = std::vector<uint64_t>(512);
    uint64_t cached[8]{};               // the disk's entry as the SMMU has it
    unsigned turns = 0, given_ = 0, syncs = 0, tagsFlushed = 0, answersSmmu = 0;
    std::map<uint64_t, std::vector<uint8_t>> disk;     // by sector
    std::map<unsigned, unsigned> clocks, bus, parf, port, card, smmu;
    unsigned votes = 0x17e, shift = 9;
    uint64_t sectors = 1000215216;
    uint64_t us = 100000000, barAt = 0x7a400000;
    std::vector<uint64_t> level1 = std::vector<uint64_t>(2048), level2 = std::vector<uint64_t>(2048), list = std::vector<uint64_t>(512);
    unsigned produced = 5;
    // The controller, as the firmware has left it.
    unsigned cc = 0x00460001, csts = 1, aqa = 0, capHi = 0x00100020, capLo = 0x140103ff;
    uint64_t asq = 0, acq = 0, sq[2]{}, cq[2]{};
    unsigned head[2]{}, tail[2]{}, phase[2] = {1, 1};
    bool made[2]{};
    std::vector<unsigned> steps, commands;
    unsigned maps = 0, sets = 0, commandWrites = 0;
    unsigned big = 12, small = 30;      // how large the buffer is
    unsigned extent() const { return NvmeDisk<Machine>::bytesFor(big, small); }
    bool lazy = false;
    unsigned deep = 0, awaited[2]{}, seen[2]{};         // most commands at once; answers that nobody has fetched; the last bell for them
    struct Entry { unsigned q; uint8_t b[64]; };
    std::vector<Entry> pending;
    std::minstd_rand dice{7};
    // What goes wrong.
    bool neverReady = false, neverStops = false, fatal = false, vanishes = false, noShutdown = false, blocked = false, foreign = false, noTables = false;
    bool busy = false, closedQueue = false, raced = false, expect0 = false, closed = false, deaf = false, errs = false, moves = false;
    unsigned refuse = 0, refuseWith = 0x4002, refusals_ = 1, flushes = 0, through = 0, wrongId = 0, failOpen = 99, silentFrom = 0, trailFails = 0;

    Machine()
    {
        store.assign(NvmeDisk<Machine>::bytes + 3 * 4096, 0xa5);
        pending.reserve(64);
        buffer = reinterpret_cast<void *>((reinterpret_cast<uintptr_t>(store.data()) + 8191) & ~uintptr_t(4095));
        tables = reinterpret_cast<void *>((reinterpret_cast<uintptr_t>(smmuMemory.data()) + 16383) & ~uintptr_t(16383));
        clocks = {{0x004, 0x80222001}, {0x008, 0x10000}, {0x024, 0x80000002}, {0x01c, 1}, {0x038, 2}, {0x04c, 1}, {0x05c, 0x80000000}};
        bus = {{0x4f8, 0x80000002}};
        parf = {{0x350, 0xa0000000}, {0x354, 7}, {0x380, 0xa0000000}, {0x384, 7}, {0x1b0, 0x100}};
        port = {{0, 0x012017cb}, {4, 0x00100007}, {12, 0x10000}, {0x18, 0x10100}, {0x20, 0x7a407a40}, {0x24, 0x0000fff0}, {0x34, 0x40},
                {0x40, 0x7001}, {0x70, 0x10}, {0x7c, 0x7ad845}, {0x80, 0x20440040}};
        card = {{0, 0xa80d144d}, {4, 0x00100006}, {8, 0x01080200}, {0x10, 0x7a400004}, {0x34, 0x40}, {0x40, 0x5001}, {0x44, 8}, {0x50, 0x7005}, {0x70, 0xb010}, {0x7c, 0x477844}, {0x80, 0x10440040}, {0xb0, 0x00070011}};
        smmu = {{0, 0x080e723b}, {0x14, 0x600012}, {0x20, 13}, {0x24, 13}, {0x44, 0}, {0x60, 0}, {0x64, 0}, {0x88, 0x10213}, {0x80, unsigned(streams)}, {0x84, 1},
                {0x90, unsigned(ring) | 8}, {0x94, 1}, {0x98, 0xfe}, {0x9c, 0xfe}, {0xa0, unsigned(refusals) | 7}, {0xa4, 1}};
        for (auto &w : level1) w = branch | 0x2000 | 9;     // one branch for all, not aligned to its size, as measured
        for (unsigned i = 0; i < 256; ++i) { level2[8 * i] = 13; level2[8 * i + 1] = 0x201f00000000ULL; level2[8 * i + 2] = 0x064a255800000003ULL; level2[8 * i + 3] = 0x85380000; }
        branchOf(0x401, pool + 65536);
        shared.branch[SmmuTurn::Card] = pool + 65536;
        memset(ram.get(), 0, sizeof(M6Ram));
        ram->magic = M6_RAM_MAGIC;
        ram->sealed = 1;
        ram->pool = pool; ram->bytes = 128u << 20;
        for (const auto &[at, n] : {std::pair<uint64_t, unsigned>{pool, 128u << 20}, {streams, 16384}, {refusals, 4096}, {branch, 16384}, {ring, 4096}}) {
            ram->finalAttributes[ram->finalCount] = 0xf;
            ram->finalMap[ram->finalCount++] = {at, n, M6BootData, 0};
            ram->runs[ram->count++] = {at, n, M6BootData, M6RamRW};
        }
        for (int i = 0; i < 8; ++i) cached[i] = level2[i];
        layout({{"C12A7328-F81F-11D2-BA4B-00A0C93EC93B", 2048, 534527}, {"E3C9E316-0B5C-4DB8-817D-F92DF00215AE", 534528, 567295},
                {"EBD0A0A2-B9E5-4433-87C0-68B6B72699C7", 567296, 997000000}, {"DE94BBA4-06D1-4D40-A16A-BFD50179D6AC", 997001216, 1000213503}});
    }
    static M6Disk found() { return {1, 5, 0x100, 0xa80d144d, 0x010802, 6, 0x7a400004, 0, 0x012017cb, 7, 0x10100, 0x7a407a40}; }

    uint8_t *sector(uint64_t n) { auto &s = disk[n]; s.resize(1u << shift); return s.data(); }
    struct P { const char *type; uint64_t first, last; };
    std::vector<P> parts_;
    void layout(const std::vector<P> &parts)
    {
        disk.clear();
        parts_ = parts;
        std::vector<uint8_t> all(16384);
        for (unsigned i = 0; i < parts.size(); ++i) {
            uint8_t *e = &all[128 * (i + (i > 2))];     // with an empty place in between
            type(e, parts[i].type);
            memset(e + 16, 0x77, 16);
            put(e + 32, parts[i].first, 8);
            put(e + 40, parts[i].last, 8);
        }
        for (unsigned i = 0; i < all.size() >> shift; ++i) memcpy(sector(2 + i), &all[i << shift], 1u << shift);
        uint8_t *h = sector(1);
        memcpy(h, "EFI PART", 8);
        put(h + 8, 0x10000, 4); put(h + 12, 92, 4); put(h + 24, 1, 8); put(h + 32, sectors - 1, 8); put(h + 40, 34, 8); put(h + 48, sectors - 34, 8);
        put(h + 72, 2, 8); put(h + 80, 128, 4); put(h + 84, 128, 4); put(h + 88, crc32(all.data(), 16384), 4);
        seal();
    }
    std::vector<P> mine;                // the partitions that may be written; a test that wants any says so
    size_t mineAre = 3;
    void seal() { uint8_t *h = sector(1); put(h + 16, 0, 4); put(h + 16, crc32(h, 92), 4); }

    // The board as the reader sees it.
    bool open(A a, uint64_t at = 0)
    {
        assert(!(maps >> unsigned(a) & 1) && (a == A::Registers) == (at != 0));
        if (a == A::Registers) assert(at == barAt);
        if (unsigned(a) == failOpen) return false;
        maps |= 1u << unsigned(a);
        // Nothing of the port before the first note, nothing of the disk's registers before the second.
        if (a >= A::Parf) assert(!steps.empty());
        if (a == A::Registers) assert(steps.back() == 2);
        if (a == A::Smmu) assert(!(card[4] & 4));
        return true;
    }
    bool step(unsigned n) { steps.push_back(n); return trailFails != n; }
    unsigned get(A a, unsigned at)
    {
        assert(maps >> unsigned(a) & 1 && !(at & 3));
        if (cut && (a == A::Disk || a == A::Registers)) return UINT32_MAX;
        auto read = [at](std::map<unsigned, unsigned> &m) { auto i = m.find(at); return i == m.end() ? 0 : i->second; };
        switch (a) {
        case A::Clocks: assert(clocks.count(at)); return read(clocks);
        case A::Bus: assert(at == 0x4f8); return read(bus);
        case A::Votes: assert(at == 0x30); return votes;
        case A::Parf: assert(parf.count(at)); return read(parf);
        case A::Port: return read(port);
        case A::Disk: return vanishes ? UINT32_MAX : read(card);
        case A::Smmu: assert(smmu.count(at)); return read(smmu);
        case A::Events: assert(at == 0xa8); return produced;
        default: break;
        }
        assert(port[4] & 2 && card[4] & 2);
        switch (at) {
        case 0: return capLo;
        case 4: return capHi;
        case 8: return 0x20000;
        case 0x14: return cc;
        case 0x1c: return csts;
        }
        assert(!"a register nobody has to read");
        return 0;
    }
    uint64_t get64(A a, unsigned at) { assert(a == A::Smmu); return get(a, at) | uint64_t(get(a, at + 4)) << 32; }
    void set16(A a, unsigned at, unsigned v)
    {
        if (cut && a == A::Disk) return;
        assert((a == A::Port || a == A::Disk) && !(v >> 16));
        if (at == 0x80) {
            // The link's rest: nothing but its two bits, the port before the disk and the disk before the port.
            auto &m = a == A::Port ? port : card;
            assert(!((v ^ m[0x80]) & 0xfffc) && !(v & 1) && (v & 2 ? port[0x80] & 2 || a == A::Port : !(card[0x80] & 2) || a == A::Disk));
            if (!(linkStuck && a == A::Disk)) m[0x80] = (m[0x80] & 0xffff0000) | v;
            ++linkWrites;
            return;
        }
        ++commandWrites;
        if (at != 4) {
            // Interrupts off, and nothing else of these two.
            assert(a == A::Disk && ((at == 0x52 && v == ((card[0x50] >> 16) & ~1u)) || (at == 0xb2 && v == ((card[0xb0] >> 16) & 0x7fff))));
            card[at - 2] = (card[at - 2] & 0xffff) | v << 16;
            return;
        }
        auto &m = a == A::Port ? port : card;
        m[4] = (m[4] & 0xffff0000) | v;
        // The disk may only reach the memory with its own queues set, and with the controller at rest.
        if (a == A::Disk && v & 4) assert(!(cc & 1) && !(csts & 1) && asq == bufferAt && acq == bufferAt + 4096 && aqa == 0x3f003f && syncs == 3 && steps.back() == 5);
    }
    void set(A a, unsigned at, unsigned v)
    {
        if (a == A::Smmu) { assert(at == 0x98); obey(v); return; }
        if (cut) { pending.clear(); order.clear(); return; }
        assert(a == A::Registers && port[4] & 2 && card[4] & 2);
        ++sets;
        if (at >= 0x1000) { bell((at - 0x1000) / 4, v); return; }
        switch (at) {
        case 0x14: {
            const unsigned old = cc;
            cc = v;
            if (!(v & 1)) {
                if (neverStops) return;
                csts = 0;
                for (int i = 0; i < 2; ++i) { made[i] = false; head[i] = tail[i] = awaited[i] = seen[i] = 0; phase[i] = 1; }
                pending.clear(); order.clear();
            } else if (!(old & 1)) {
                assert(v == 0x00460001 && card[4] & 4 && port[4] & 4 && steps.back() == 6 && !(card[0x50] >> 16 & 1) && !(card[0xb0] >> 31));
                csts = fatal ? 2 : !neverReady;
                sq[0] = asq; cq[0] = acq; made[0] = true;
            } else {
                // The one other thing that may be told: that it will be switched off.
                assert((v & ~0xc000u) == (old & ~0xc000u) && (v >> 14 & 3) == 1);
                if (!noShutdown) csts = (csts & ~12u) | 8;
            }
            return;
        }
        case 0x24: aqa = v; return;
        case 0x28: asq = (asq & ~0xffffffffULL) | v; return;
        case 0x2c: asq = (asq & 0xffffffff) | uint64_t(v) << 32; return;
        case 0x30: acq = (acq & ~0xffffffffULL) | v; return;
        case 0x34: acq = (acq & 0xffffffff) | uint64_t(v) << 32; return;
        }
        assert(!"a register nobody may write");
    }
    // The commands for the SMMU: forget the disk's entry, or the whole branch; forget a tag; all done.
    void obey(unsigned to)
    {
        assert(quiet() && smmu[0x98] == smmu[0x9c]);
        smmu[0x98] = to;
        ++answersSmmu;
        if (deaf) return;
        for (unsigned i = smmu[0x9c]; i != to; i = (i + 1) & 511) {
            const uint64_t a = queue[2 * (i & 255)], b = queue[2 * (i & 255) + 1];
            if ((a & 255) == 3 || (a & 255) == 4) {
                assert(a >> 32 == who && b == ((a & 255) == 4 ? 7u : 1u));
                const uint64_t base = M6LeafBase(level1[who >> 8]);
                const uint64_t *now = base == branch ? &level2[0] : base == tablesAt ? static_cast<uint64_t *>(tables) : nullptr;
                assert(now);
                for (int w = 0; w < 8; ++w) cached[w] = now[w];
            } else if ((a & 255) == 0x28) {
                assert(!b && a >> 32 <= topTag && a >> 32 > topTag - 32);
                ++tagsFlushed;
            } else assert(a == 0x46 && !b);
        }
        ++syncs;
        smmu[0x9c] = errs ? smmu[0x9c] | 1 << 24 : to;
        if (moves && syncs == 2) level2[8 * 77 + 3] ^= 4096;
    }
    // The walker's look at the tables: only at those of this disk.
    const volatile uint64_t *view(uint64_t at, unsigned n, unsigned)
    {
        assert(at >= tablesAt && at + n <= tablesAt + NvmeStream<Machine>::bytes);
        return static_cast<const uint64_t *>(tables) + (at - tablesAt) / 8;
    }
    // 0: goes through; otherwise what the SMMU answers. Under the firmware's entry the access is held, and the machine with it.
    unsigned refused(uint64_t at)
    {
        if (!(cached[0] & 1)) return 4;
        assert((cached[0] & 15) == 13 && cached[3] != 0x85380000 && !(cached[2] >> 57 & 1));
        M6Stage2 s{};
        s.physical = 0xa0000000ULL; s.bytes = 4096;
        assert(!s.parse(cached, smmu[0], smmu[0x14]) && s.rootBytes == 8192 && s.bound);
        s.bound = 1ULL << 40;
        M6Stage2::Cache c{};
        M6Stage2::Span span{};
        const unsigned rc = s.lookup(*this, c, at, span);
        assert(rc || (span.pa == at && span.attr == 15));
        return rc;
    }
    uint8_t *memory(uint64_t at, unsigned n)
    {
        for (uint64_t p = at & ~4095ULL; p < at + n; p += 4096) assert(!refused(p));
        assert(at >= bufferAt && at + n <= bufferAt + extent());
        return static_cast<uint8_t *>(buffer) + (at - bufferAt);
    }
    void event(unsigned stream, uint64_t where)
    {
        uint64_t *e = &list[4 * (produced++ % 128)];
        e[0] = 0x10 | uint64_t(stream) << 32;
        e[1] = 1ULL << 35 | 1ULL << 39;
        e[2] = where;
    }
    void bell(unsigned n, unsigned v)
    {
        const unsigned q = n / 2;
        assert(q < 2 && made[q] && v < 64 && csts & 1);
        if (n & 1) { const unsigned took = (v - seen[q]) & 63; assert(took && took <= awaited[q]); awaited[q] -= took; seen[q] = v; return; }
        if (silentFrom && commands.size() + 1 >= silentFrom) return;
        if (foreign) event(0x40100, 0x234600000ULL);
        if (blocked) return event(who, sq[q]);
        while (head[q] != v) {
            Entry e{q, {}};
            memcpy(e.b, memory(sq[q] + 64 * head[q], 64), 64);
            head[q] = (head[q] + 1) % 64;
            commands.push_back(q << 8 | e.b[0]);
            order.push_back(unsigned(commands.size()));
            // Flush comes alone, and nothing comes while it lasts. So does Dataset Management.
            for (const auto &p : pending) assert(!(q && (!e.b[0] || !p.b[0] || e.b[0] == 9 || p.b[0] == 9)));
            pending.push_back(e);
            assert(pending.size() + awaited[0] + awaited[1] < 64);
            if (pending.size() > deep) deep = unsigned(pending.size());
        }
        if (sleepy) { if (!wakeAt) wakeAt = us + wakes; }
        else if (!lazy) while (!pending.empty()) end(0);
    }
    std::vector<unsigned> order;        // the number of each command that is pending, as COMMANDS counts them
    void end(unsigned k)
    {
        const Entry held = pending[k];
        const unsigned nth = order[k], q = held.q;
        pending.erase(pending.begin() + k);
        order.erase(order.begin() + k);
        const uint8_t *e = held.b;
        const auto word = [e](unsigned i) { return unsigned(take(e + 4 * i, 4)); };
        assert(!e[1] && !word(2) && !word(3) && !word(4) && !word(5));
        const bool lending = !q && e[0] == 9 && word(10) == 0x0d;
        assert(lending || (!word(13) && !word(14) && !word(15)));
        if (lending) lentList = take(e + 52, 8), lentLines = word(15);
        const unsigned status = refuse && nth >= refuse && nth < refuse + refusals_ ? refuseWith : faults && q && dice() % faults == 0 ? 6 : 0;
        assert(q || !take(e + 32, 8));
        if (!status) run(q, e[0], word(1), take(e + 24, 8), take(e + 32, 8), word(10), word(11), word(12));
        uint8_t *back = memory(cq[q] + 16 * tail[q], 16);
        put(back, !q && e[0] == 10 && !status ? 0xffffff00u << 5 | 3u << 5 | stateNow : 0, 4);      // the workload's hint stands beside the state
        put(back + 4, 0, 4);
        put(back + 8, head[q], 2);
        put(back + 10, q, 2);
        put(back + 12, take(e + 2, 2) ^ (nth == wrongId), 2);
        put(back + 14, status << 1 | phase[q], 2);
        if (++tail[q] == 64) { tail[q] = 0; phase[q] ^= 1; }
        assert(++awaited[q] < 64);
    }
    bool told = false;                  // with LAZY: a command ends only when the test says so
    unsigned faults = 0;                // one in so many commands fails for now
    bool knowsFree = true, linkStuck = false;
    unsigned mdts = 0;                  // the most at once: 4 KiB << MDTS
    std::atomic<bool> cut{false};       // the cable is out: nothing beyond the port answers any more
    unsigned linkWrites = 0;
    // As a disk of this family describes itself: three states in which it works, and two of rest.
    std::vector<std::array<unsigned, 3>> restStates = {{{0, 0, 0}}, {{0, 0, 0}}, {{0, 0, 0}}, {{5000, 10000, 1}}, {{3900, 45700, 1}}};
    std::vector<std::array<unsigned, 3>> restWatts = {{{850, 0, 0}}, {{630, 0, 0}}, {{530, 0, 0}}, {{500, 0, 0}}, {{50, 0, 0}}};     // hundredths and tenths of thousandths
    unsigned stateNow = 0, stateAsks = 0;
    bool restsAlone = true, restOn = false;
    uint64_t restTable[32]{};
    unsigned restSets = 0;
    uint64_t freed = 0;
    void run(unsigned q, unsigned op, unsigned space, uint64_t to, uint64_t more, unsigned a, unsigned b, unsigned c)
    {
        if (q && !op) {
            assert(space == 1 && !to && !more && !a && !b && !c && mine.size() == mineAre);
            ++flushes;
        } else if (q && op == 9) {
            // Dataset Management: what is free reads as zeros from now on. As the disk understands it, not as the driver meant it.
            assert(knowsFree && space == 1 && !more && !(to & 4095) && a < 256 && b == 4 && !c && mine.size() == mineAre && handed[to - bufferAt] >= (a + 1) * 16);
            handed[to - bufferAt] = 0;
            const uint8_t *list = memory(to, (a + 1) * 16);
            for (unsigned i = 0; i <= a; ++i, list += 16) {
                const uint64_t n = take(list + 4, 4), first = take(list + 8, 8);
                bool inside = false;
                for (const auto &part : mine) inside |= n && first >= part.first && first + n - 1 <= part.last;
                assert(inside && !take(list, 4));
                freed += n;
                for (uint64_t k = 0; k < n && k < 5000; ++k) memset(sector(unsigned(first + k)), 0, 1u << shift);
            }
        } else if (q) {
            // The pages: the first, then the second or a list of all others.
            if (op == 1 && c >> 30 & 1) { ++through; c &= ~(1u << 30); }
            const uint64_t size = uint64_t(c + 1) << shift, count = (size + 4095) / 4096, all = a | uint64_t(b) << 32;
            if (op == 1) {
                bool inside = false;
                for (const auto &part : mine) inside |= all >= part.first && all + c <= part.last;
                assert(inside && mine.size() == mineAre && handed[to - bufferAt] >= size);
                handed[to - bufferAt] = 0;
            }
            assert(!mdts || size <= 4096u << mdts);
            // Several pages: from the beginning of a lane, and no further than it goes.
            const uint64_t in = to - bufferAt - NvmeDisk<Machine>::dataAt, bigs = big * 131072;
            assert(to >= bufferAt + 4 * 4096 && (count == 1 || (to - bufferAt >= NvmeDisk<Machine>::dataAt && (in < bigs ? !(in % 131072) : !((in - bigs) % 16384) && count <= 4))));
            assert((op == 1 || op == 2) && space == 1 && size <= 131072 && all + c < sectors && !(to & 4095) && (count > 1) == (more != 0) && !(more & (count > 2 ? 31 : 4095)));
            for (uint64_t i = 0; i <= c; ++i) {
                const uint64_t n = i << shift, k = n / 4096;
                const uint64_t base = !k ? to : count == 2 ? more : take(memory(more + 8 * (k - 1), 8), 8);
                uint8_t *here = memory(base + n % 4096, 1u << shift), *there = sector(all + i);
                op == 1 ? memcpy(there, here, 1u << shift) : memcpy(here, there, 1u << shift);
            }
        } else if (op == 9) {
            if (a == 0x0d) return borrow(b, c, to, more, space);
            // Set Features: only the disk's own rest, with its table of 32 places.
            assert(a == 0x0c && b <= 1 && !c && !space && !more && restsAlone);
            const uint8_t *t = memory(to, 256);
            for (unsigned i = 0; i < 32; ++i) restTable[i] = take(t + 8 * i, 8);
            restOn = b;
            ++restSets;
        } else if (op == 10) {
            // Get Features: only in which state it is.
            assert(a == 2 && !b && !c && !to && !more && !space);
            ++stateAsks;
        } else if (op == 2) {
            // Get Log Page: only the account of its state, 512 bytes, to the one place that is for it.
            assert(space == 0xffffffff && a == (127u << 16 | 2) && !b && !c && !more && to == bufferAt + 4096 + 2048);
            ++healths;
            memcpy(memory(to, 512), healthPage, 512);
        } else if (op == 6) {
            uint8_t *p = memory(to, 4096);
            memset(p, 0, 4096);
            assert(!b && !c && a <= 1 && space == !a);
            if (a) {
                memcpy(p + 4, "THE-SERIAL-NUMBER---", 20);
                memcpy(p + 24, "MZ9L8512HFLU-00BMV-SAMSUNG              ", 40);
                memcpy(p + 64, "NXA74M0Q", 8);
                put(p + 516, 1, 4);
                p[520] = uint8_t(0x5b | knowsFree << 2);
                p[263] = uint8_t(restStates.size() - 1);
                p[265] = restsAlone;
                p[77] = uint8_t(mdts);
                put(p + 272, wishes, 4);
                put(p + 276, least, 4);
                put(p + 332, piece, 4);
                for (size_t i = 0; i < restStates.size() && i < 32; ++i) {
                    p[2048 + 32 * i + 3] = uint8_t(restStates[i][2] << 1 | (restStates[i][2] && i < restWatts.size()));     // at rest in tenths of a milliwatt
                    if (i < restWatts.size()) put(p + 2048 + 32 * i, restWatts[i][0], 2);
                    if (i == 3) { put(p + 2064 + 32 * i, 300, 2); p[2066 + 32 * i] = 1 << 6; }
                    if (!i) { put(p + 2068, 450, 2); p[2070] = 2 << 6; }
                    put(p + 2052 + 32 * i, restStates[i][0], 4);
                    put(p + 2056 + 32 * i, restStates[i][1], 4);
                }
            } else {
                put(p, sectors, 8);
                p[25] = 1; p[26] = shift == 12;
                p[128 + 2] = 9; p[132 + 2] = 12;
            }
        } else if (op == 5) {
            assert(a == (63u << 16 | 1) && b == 1);
            cq[1] = to; memory(to, 1024);
        } else if (op == 1) {
            assert(a == (63u << 16 | 1) && b == (1u << 16 | 1) && cq[1]);
            sq[1] = to; memory(to, 4096);
            made[1] = true;
        } else {
            assert(!"a command nobody may give");
        }
    }
    unsigned healths = 0;
    uint8_t healthPage[512]{};
    // As a disk that has been used for a while describes itself.
    void healthy()
    {
        memset(healthPage, 0, sizeof(healthPage));
        put(healthPage + 1, 311, 2);
        healthPage[3] = 100; healthPage[4] = 10; healthPage[5] = 2;
        put(healthPage + 32, 7000000, 8); put(healthPage + 48, 9179687, 8);
        put(healthPage + 112, 412, 8); put(healthPage + 128, 312, 8); put(healthPage + 144, 31, 8); put(healthPage + 160, 0, 8);
    }
    // Memory of the machine's for the disk itself. What it wishes for, needs, and in one piece, in pages; where the machine has some, and how much.
    unsigned wishes = 0, least = 0, piece = 0, lentLines = 0, borrowed = 0, lendings = 0, asked = 0;
    uint64_t lentAt = 0x280000000ULL, lentRoom = 1ULL << 40, lentList = 0;
    uint64_t lend(unsigned size) { ++asked; assert(size && !(size & 0x1fffff)); return size <= lentRoom ? lentAt : 0; }
    void borrow(unsigned on, unsigned pages, uint64_t to, uint64_t more, unsigned space)
    {
        assert(wishes && on <= 1 && !to && !more && !space);
        ++lendings;
        if (!on) { assert(!pages && !lentList && !lentLines); borrowed = 0; return; }
        assert(!borrowed && pages >= least && pages <= wishes && lentLines == 1 && !(lentList & 15) && handed.count(lentList - bufferAt) == 0);
        const uint8_t *line = memory(lentList, 16);
        const uint64_t from = take(line, 8);
        assert(from == lentAt && take(line + 8, 4) == pages && !take(line + 12, 4) && pages >= piece);
        // All of it can be reached, and nothing beside it; and the buffer as before.
        for (uint64_t p = from; p < from + pages * 4096ULL; p += 4096) assert(!refused(p));
        const uint64_t end = from + (pages * 4096ULL + 0x1fffff) / 0x200000 * 0x200000;
        assert(refused(from - 4096) && refused(end) && !refused(bufferAt) && refused(bufferAt + extent()) && refused(bufferAt - 4096));
        borrowed = pages;
    }
    const volatile uint64_t *table(uint64_t at, unsigned size, unsigned slot)
    {
        assert(!(at & 4095) && slot < 3 && (size == 4096 || size == 16384));
        if (noTables || ++looks == refusedLook || M6CheckRam(ram.get(), at, size, kernel, span, 0).reason) return nullptr;
        if (at - streams < 16384) { assert(size == 4096); return &level1[(at - streams) / 8]; }
        if (at == branch) { assert(size == 16384); return level2.data(); }
        if (at == refusals) return list.data();
        assert(!"a table nobody has");
        return nullptr;
    }
    volatile uint64_t *command(uint64_t at, unsigned n)
    {
        // DiskBoard.h, command().
        const M6Access may = M6CheckRam(ram.get(), at, n, kernel, span, 1);
        if (closed || ++looks == refusedLook || may.reason || may.nc || !M6Private::controlRam(ram.get(), at, n)) return nullptr;
        if (at == ring && n == 4096) return closedQueue ? nullptr : queue.data();
        assert(at == streams + (who >> 8) * 8 && n == 8);
        if (raced) level1[who >> 8] ^= 0x1000;
        return &level1[who >> 8];
    }
    bool ours(uint64_t at) const
    {
        if (who == inside) return InsideBoard{&shared}.ours(at);
        VisitorBoard b = visitor;
        b.turns = &shared;
        return b.ours(at);
    }
    bool quiet() const { return !(card.at(4) & 4); }
    void clean(volatile void *, unsigned n) { assert(n); }
    // The queue to itself, and the word that it is done with: before the disk may reach the memory.
    bool turn() { assert(steps.back() == 3 && !(card[4] & 4) && !turns); return ++turns, !busy; }
    void given(bool made) { assert(turns == 1 && !(card[4] & 4) && !given_); given_ = 1 + made; }
    std::map<uint64_t, unsigned> handed;    // by lane: bytes of the data that have left the processor's cache since the last command that writes
    void sync(unsigned at, unsigned n)
    {
        assert(n && at + n <= extent());
        if (at >= NvmeDisk<Machine>::dataAt && n > handed[at]) handed[at] = n;
    }
    // STANDS: the kernel has crashed, so no other thread and no interrupt is there, and nobody may sleep. SLEEPY: the disk is in its rest, and its next answer comes WAKES microseconds after it was
    // asked for something.
    bool stands = false, sleepy = false;
    uint64_t wakes = 0, wakeAt = 0;
    void pause(unsigned n) { assert(!stands); us += n; }
    void spin() { ++us; }
    uint64_t now()
    {
        if (sleepy && wakeAt && us >= wakeAt) { sleepy = false; wakeAt = 0; if (!lazy) while (!pending.empty()) end(0); }
        if (!sleepy && lazy && !told && !cut && !pending.empty() && !silentFrom && dice() % 3 == 0) end(unsigned(dice() % pending.size()));
        return us;
    }
    // Whatever happened: the disk is out of the memory, the port is as it was, and nothing around the buffer was touched.
    void after(unsigned holds, unsigned portWas)
    {
        if (commandWrites) assert(!(card[4] & 4) && (port[4] & 0xffff) == portWas);
        // Everybody else on PCIe has what it had.
        for (unsigned i = 0; i < 2048; ++i) if (i != who >> 8) assert(level1[i] == (others.count(i) ? others[i] : branch | 0x2000 | 9));
        if (!holds && made[0]) assert((csts & 12) == 8);
        if (!buffer) return;
        const auto *b = static_cast<uint8_t *>(buffer);
        for (const uint8_t *p = store.data(); p < b; ++p) assert(*p == 0xa5);
        for (const uint8_t *p = b + extent(); p < store.data() + store.size(); ++p) assert(*p == 0xa5);
    }
};
