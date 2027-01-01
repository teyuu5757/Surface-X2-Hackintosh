// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The memory beside the window (platform/MoreMemory.h) on a model of the machine: its memory with the firmware's map, and both SMMUs with tables as the
// architecture has them. Whoever makes a table here writes down where it lies, and no such page may ever be given away.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <vector>
#include "../../platform/TableViews.h"

using Page = std::vector<uint64_t>;
#ifndef KERNEL_PAGE
#define KERNEL_PAGE 4096            // test_memory.py runs all of this with 16384 as well
#endif
constexpr unsigned unit = KERNEL_PAGE / 4096;
constexpr uint64_t MiB = 1ull << 20, GiB = 1ull << 30, window = 0x8c0000000ull, windowEnd = 0xbffe04000ull;
enum : unsigned { LoaderCode = 1, LoaderData, BootCode, BootData, RuntimeCode, RuntimeData, Conventional, Reserved = 0 };

// What has a place at the moment, as the kernel sees it: FIRST to LAST in the memory, and a copy of what is there. Whoever reads it after it was closed is noticed.
struct Place { uint64_t first, last; std::vector<uint64_t> data; };
struct Machine;
static Machine *machine;                // the one that the kernel's functions below belong to
struct Own { uint64_t place = 0; const volatile uint64_t *open(uint64_t at, unsigned bytes); void close(); };
struct Machine {
    std::map<uint64_t, Page> memory;
    std::map<unsigned, uint32_t> appsRegs, pcieRegs;
    std::unique_ptr<M6Ram> ram = std::make_unique<M6Ram>();
    std::set<uint64_t> used, barred;
    // The pages that macOS has got.
    struct Given {
        std::vector<uint8_t> is = std::vector<uint8_t>(0x8c0000);
        uint64_t n = 0;
        bool add(uint64_t a) { auto &v = is[a >> 12]; n += !v; return !v++; }
        size_t count(uint64_t a) const { return a >> 12 < is.size() && is[a >> 12]; }
        uint64_t size() const { return n; }
        bool empty() const { return !n; }
    } given;

    Page &at(uint64_t a) { auto &p = memory[a & ~4095ull]; if (p.empty()) p.resize(512); return p; }
    void put(uint64_t a, uint64_t v) { shut(); at(a)[(a & 4095) / 8] = v; }
    void run(unsigned kind, uint64_t base, uint64_t bytes, uint64_t attributes = 0xf)
    {
        ram->finalMap[ram->finalCount] = {base, bytes, kind, 0};
        ram->finalAttributes[ram->finalCount++] = attributes;
        if (kind == BootData || kind == LoaderData) ram->runs[ram->count++] = {base, bytes, kind, M6RamRW};
    }
    const M6RamRun *in(uint64_t a) const { return M6FindRun(ram->finalMap, ram->finalCount, a); }

    // What MoreMemory asks for.
    std::map<uint64_t, Place> places;           // by where the processor sees them
    Place added{};                              // the piece that is added up
    surface6::TableViews<Own> views{ram.get(), window, windowEnd};              // the driver's own lines
    Machine() = default;
    ~Machine() { shut(); assert(places.empty()); }
    void shut() { machine = this; views.close(); }
    Machine(const Machine &) = delete;
    uint64_t show(uint64_t a, unsigned bytes)
    {
        Place p{a, a + bytes, {}};
        for (unsigned i = 0; i < bytes / 8; ++i) p.data.push_back(at(a + 8 * i)[((a + 8 * i) & 4095) / 8]);
        const auto to = uint64_t(p.data.data());
        places[to] = std::move(p);
        return to;
    }
    void letGo() { shut(); added = {}; }
    const volatile uint64_t *view(uint64_t a, unsigned bytes, unsigned slot)
    {
        assert(!(a % 8) && bytes);
        machine = this;
        return views.view(a, bytes, slot);
    }
    bool plain(uint64_t a) const { return !M6Cover(ram.get(), a & ~uint64_t(KERNEL_PAGE - 1), KERNEL_PAGE, 1, 0).reason; }
    uint32_t apps(unsigned a) const { auto i = appsRegs.find(a); return i == appsRegs.end() ? 0 : i->second; }
    uint32_t pcie(unsigned a) const { auto i = pcieRegs.find(a); return i == pcieRegs.end() ? 0 : i->second; }
    uint64_t pcie64(unsigned a) const { return pcie(a) | uint64_t(pcie(a + 4)) << 32; }
    uint32_t sum(uint64_t a) { assert(plain(a)); if (a < added.first || a >= added.last) added = {a, a + 4096 * 64, {}}; auto i = memory.find(a); uint32_t s = 1; if (i != memory.end()) for (auto v : i->second) s = s * 31 + uint32_t(v ^ v >> 32); return s; }
    uint32_t adopt(uint32_t first, uint32_t count)
    {
        // FIRST and COUNT are the kernel's pages, as ml_adopt_outside_pages() takes them. It tries every part of one before it takes it.
        assert(count && count * unit <= 256);
        for (uint32_t i = 0; i < count * unit; ++i) {
            const uint64_t a = uint64_t(first) * KERNEL_PAGE + i * 4096ull;
            if (!(i % unit)) for (unsigned k = 0; k < unit; ++k) if (barred.count(a + 4096 * k)) return i / unit;
            const auto *r = in(a);
            for (const auto &[to, p] : places) assert(a < p.first || a >= p.last);  // 27.3-1.0.3 ended here
            assert(a < added.first || a >= added.last);
            assert(r && (r->kind == Conventional || r->kind == LoaderCode || r->kind == LoaderData || r->kind == BootCode || r->kind == BootData));
            assert(a < window && !used.count(a) && given.add(a));
            assert(!M6Inside(a, 4096, ram->pool, ram->bytes) && !M6Inside(a, 4096, ram->displayBase, ram->displayBytes));
        }
        return count;
    }
    void rest(unsigned) {}

    void apps64(unsigned a, uint64_t v) { appsRegs[a] = uint32_t(v); appsRegs[a + 4] = uint32_t(v >> 32); }
    void setPcie64(unsigned a, uint64_t v) { pcieRegs[a] = uint32_t(v); pcieRegs[a + 4] = uint32_t(v >> 32); }
    void mark(uint64_t a, uint64_t bytes) { for (uint64_t p = a & ~4095ull; p < a + bytes; p += 4096) used.insert(p); }
};

// The kernel, patch 0040: no exact window onto memory that it manages, which is its window and what it has adopted, or longer than 64 KB. test_exact_window.py has its own lines.
// Until 27.3-1.0.14 this model showed whatever was asked for, and did not notice that the disk's table, in the kernel's memory, was refused on the Surface.
extern "C" vm_offset_t ml_exact_window_open(uint64_t pa, uint32_t bytes, bool write, bool)
{
    assert(!(pa % 4096) && bytes && !(bytes % 4096) && !write);
    if (bytes > 65536 || pa + bytes > 1ull << 40) return 0;
    for (uint64_t a = pa; a < pa + bytes; a += 4096) if ((a >= window && a < windowEnd) || machine->given.count(a)) return 0;
    return machine->show(pa, bytes);
}
extern "C" void ml_exact_window_close(vm_offset_t at) { assert(machine->places.erase(at) == 1); }
// Whole pages of the kernel's own: nobody else may be in one of them.
const volatile uint64_t *Own::open(uint64_t at, unsigned bytes)
{
    close();
    assert((at & ~uint64_t(KERNEL_PAGE - 1)) >= window && ((at + bytes + KERNEL_PAGE - 1) & ~uint64_t(KERNEL_PAGE - 1)) <= windowEnd);
    return reinterpret_cast<const volatile uint64_t *>(place = machine->show(at, bytes));
}
void Own::close() { if (place) assert(machine->places.erase(place) == 1); place = 0; }

// Makes tables of pages from FROM on. Each level has entries that lead to memory (blocks and pages), entries that lead nowhere, and the next tables.
struct Maker {
    Machine &m;
    uint64_t next;
    uint64_t take(uint64_t bytes, uint64_t align) { next = (next + align - 1) & ~(align - 1); const uint64_t a = next; next += bytes; m.mark(a, bytes); return a; }
    uint64_t tree(unsigned level, unsigned shift, unsigned bytes, unsigned fan)
    {
        const uint64_t a = take(bytes, bytes < 64 ? 64 : bytes);
        const unsigned count = bytes / 8;
        for (unsigned i = 0; i < count; ++i) {
            uint64_t v = 0;
            if (i % 7 == 3) v = ((0x8c0000000ull + uint64_t(i) * GiB) & ~((1ull << shift) - 1)) | (level == 3 ? 0x703 : level ? 0x701 : 0);   // leads to memory
            m.put(a + 8 * i, v);
        }
        if (level < 3) for (unsigned i = 0; i < fan; ++i) m.put(a + 8 * ((i * 97 + 1) % count), tree(level + 1, shift, 1u << shift, fan) | 3);
        return a;
    }
};
using More = surface6::MoreMemory<Machine>;
struct Bench {
    Machine m;
    std::vector<uint64_t> held, seen, ready;
    std::vector<uint32_t> sums;
    std::unique_ptr<More> b;
    Bench()
    {
        auto &r = *m.ram;
        memset(&r, 0, sizeof(r));
        r.magic = M6_RAM_MAGIC;
        r.sealed = 1;
        r.pool = 0xf0000000; r.bytes = 128 * MiB;
        r.displayBase = 0xed000000; r.displayBytes = 0x2a30000 + 0x20000;
        m.appsRegs[0x24] = 0x6000006f;
        m.appsRegs[0] = 0x00250406;
    }
    // SMALL: with less that is free, where only the rest matters.
    void surface(bool small = false)
    {
        // As the tablet's map: 2 GiB below 4 GiB in many parts, one GiB before the window, and 10 MiB that are somebody's between them.
        m.run(Reserved, 0x80000000, 0x13f00000);
        m.run(Conventional, 0x93f00000, small ? 0x100000 : 0x12d00000);
        m.run(BootCode, 0xa6c00000, 0x1400000);
        m.run(Conventional, 0xa8000000, 0x1000000, 0x800000000000000full);      // a runtime service's
        m.run(Conventional, 0xa9000000, 0x1000000, 0x200f);                     // not to be read
        m.run(BootData, 0xaa000000, 0x6000000);
        m.run(LoaderData, 0xb0000000, 0x8000000);
        m.run(RuntimeData, 0xb8000000, 0x800000);
        m.run(LoaderCode, 0xb8800000, 0x800000);
        m.run(Conventional, 0xd9dc0000, small ? 0x240000 : 0x13240000);
        m.run(BootData, 0xed000000, 0xb000000);                                 // with the pools of our drivers
        m.run(Conventional, 0xfbd20000, 0x2ee0000);
        m.run(Conventional, 0x880000000ull, small ? 0x5fe000 : 0x3f5fe000);
        m.run(Reserved, 0x8bf5fe000ull, 0xa02000);
        m.run(LoaderCode, window, windowEnd - window);
    }
    More &start()
    {
        b = std::make_unique<More>(m, m.ram.get());
        b->piece[0] = {0x880000000ull, 0x8c0000000ull};
        b->piece[1] = {0x80000000, 0x100000000ull};
        b->window = window; b->windowEnd = windowEnd;
        assert(More::pagesOf(b->piece) == 786432);
        held.assign(786432 / 64, 0); seen = held;
        ready = held;
        b->held = held.data(); b->seen = seen.data();
        b->unit = unit; if (unit > 1) b->ready = ready.data();
        return *b;
    }
    uint64_t kind(unsigned k) const { uint64_t n = 0; for (unsigned i = 0; i < m.ram->finalCount; ++i) if (m.ram->finalMap[i].kind == k && m.ram->finalMap[i].base < window && m.ram->finalAttributes[i] == 0xf) n += m.ram->finalMap[i].bytes >> 12; return n; }
    // What macOS may have got at the most, counted without MoreMemory: the pages of these kinds that lie in one of the kernel's pages together with nothing else.
    uint64_t whole(std::set<unsigned> kinds, bool butHeld = false) const
    {
        uint64_t n = 0;
        for (const auto &p : b->piece) for (uint64_t at = p.first; at < p.last; at += KERNEL_PAGE) {
            bool all = true;
            for (unsigned i = 0; all && i < unit; ++i) {
                const uint64_t a = at + 4096ull * i;
                const M6RamRun *run = m.in(a);
                all = run && kinds.count(run->kind) && m.ram->finalAttributes[run - m.ram->finalMap] == 0xf && !(butHeld && b->isHeld(a));
            }
            n += all ? unit : 0;
        }
        return n;
    }
    void watchRoom() { sums.assign(b->of[More::Data].pages, 0); b->sums = sums.data(); b->room = uint32_t(sums.size()); }
};

static void bank(Machine &m, unsigned b, uint32_t bar, bool wide, uint32_t tcr, uint64_t low, uint64_t high = 0)
{
    const unsigned at = 4096 * (128 + b);
    m.appsRegs[at] = 1; m.appsRegs[0x1000 + 4 * b] = bar; m.appsRegs[0x1800 + 4 * b] = wide; m.appsRegs[at + 0x30] = tcr;
    m.apps64(at + 0x20, low); m.apps64(at + 0x28, high);
}

int main()
{
    // Nothing in use: all that is free, and the programs; and then the data but for our own pools.
    {
        Bench t; t.surface();
        auto &b = t.start();
        assert(b.survey() && !b.why && b.odd == 8192 && b.of[More::Free].pages == t.kind(Conventional) && b.of[More::Code].pages == t.kind(BootCode) + t.kind(LoaderCode));
        b.take(More::Free);
        assert(t.m.given.size() == t.whole({Conventional}) && b.of[More::Free].taken == t.m.given.size() && !b.of[More::Free].refused);
        assert(unit > 1 || t.m.given.size() == t.kind(Conventional));
        b.take(More::Code);
        assert(t.m.given.size() == t.whole({Conventional, BootCode, LoaderCode}));
        t.watchRoom();
        assert(b.remember());
        b.compare();
        b.take(More::Data);
        const uint64_t pools = (t.m.ram->bytes + t.m.ram->displayBytes) >> 12;
        assert(b.of[More::Data].taken == t.whole({BootData, LoaderData}) - pools && !b.of[More::Data].moved);
        assert(unit > 1 ? b.of[More::Data].held >= pools : b.of[More::Data].held == pools && b.of[More::Data].taken == t.kind(BootData) + t.kind(LoaderData) - pools);
        assert(!t.m.given.count(0xa8000000) && !t.m.given.count(0xa9000000) && !t.m.given.count(0xb8000000) && !t.m.given.count(0x8bf5fe000ull) && !t.m.given.count(0x8bffff000ull));
    }
    // Every format of a table, in the firmware's data, the tables of our own drivers in macOS's memory among them, which nobody may look at here.
    {
        Bench t; t.surface();
        Machine &m = t.m;
        Maker k{m, 0xaa000000};
        struct Way { unsigned shift, bits; };
        unsigned n = 0;
        for (const Way w : {Way{12, 48}, Way{12, 39}, Way{12, 36}, Way{12, 32}, Way{14, 47}, Way{14, 36}, Way{16, 42}, Way{16, 48}}) {
            unsigned first = 3;
            while (first && w.bits > w.shift + (w.shift - 3) * (4 - first)) --first;
            const unsigned bytes = 8u << (w.bits - w.shift - (w.shift - 3) * (3 - first));
            const uint64_t low = k.tree(first, w.shift, bytes, 3), high = k.tree(first, w.shift, bytes, 2);
            const unsigned tg0 = w.shift == 12 ? 0 : w.shift == 16 ? 1 : 2, tg1 = w.shift == 12 ? 2 : w.shift == 14 ? 1 : 3;
            bank(m, n++, 0x1f300, true, (64 - w.bits) | tg0 << 14 | (64 - w.bits) << 16 | tg1 << 30, low, high);
            bank(m, n++, 0x1f300, true, (64 - w.bits) | tg0 << 14 | 1u << 23, k.tree(first, w.shift, bytes, 2), 0xdead000);    // the upper half is off
            // The second stage may begin one level further down, with up to 16 tables in a row.
            for (unsigned start = first; start <= first + 1 && start < 3; ++start) {
                const unsigned below = w.shift + (w.shift - 3) * (3 - start);
                if (w.bits <= below || w.bits > below + w.shift - 3 + 4) continue;
                bank(m, n++, 0, true, (64 - w.bits) | ((w.shift == 12 ? 2 : 3) - start) << 6 | tg0 << 14, k.tree(start, w.shift, 8u << (w.bits - below), 3));
            }
        }
        bank(m, n++, 0x1f300, false, 1u << 31, k.tree(1, 12, 32, 2), k.tree(1, 12, 32, 2));                     // 32-bit devices
        bank(m, n++, 0x1f300, false, 1u << 31 | 1u << 23 | 2, k.tree(2, 12, 4096, 4));
        bank(m, n++, 0, false, 1u << 6, k.tree(1, 12, 32, 3));
        bank(m, n++, 0x1f300, true, 0x809c201c, 0x8c1000000ull);                                                // our own
        bank(m, n++, 0x1f300, true, 28, k.tree(1, 12, 512, 2), 0);                                              // upper half on, and nothing there
        m.appsRegs[4096 * (128 + n)] = 0; m.apps64(4096 * (128 + n) + 0x20, 0x1234567000ull);                     // off, with chance values
        // The PCI Express ports: two levels of devices, the second stage for one, the first for another, both, and entries that do not translate.
        const uint64_t directory = k.take(8 * 2048, 16384), devices = k.take(64 * 256, 16384), context = k.take(64 * 4, 4096);
        m.pcieRegs[0x20] = 0xf; m.pcieRegs[0x88] = 1u << 16 | 8u << 6 | 19;
        m.setPcie64(0x80, 1ull << 62 | directory);
        m.setPcie64(0x90, k.take(4096, 4096) | 8);
        m.setPcie64(0xa0, k.take(8192, 8192) | 8);
        m.setPcie64(0xc0, k.take(16384, 16384) | 10);
        m.put(directory + 8 * 5, devices | 9);
        const uint64_t second = k.tree(1, 12, 8192, 4);         // 40 bits from level 1: two tables in a row
        m.put(devices + 64 * 0, 1 | 6 << 1); m.put(devices + 64 * 0 + 16, 24ull << 32 | 1ull << 38); m.put(devices + 64 * 0 + 24, second);
        m.put(devices + 64 * 3, 1 | 5 << 1 | context | 2ull << 59);
        m.put(devices + 64 * 4, 1 | 7 << 1 | context); m.put(devices + 64 * 4 + 16, 24ull << 32 | 1ull << 38); m.put(devices + 64 * 4 + 24, second);
        m.put(devices + 64 * 5, 1 | 4 << 1); m.put(devices + 64 * 6, 1); m.put(devices + 64 * 7, 0xffffffff0 << 1);
        m.put(context, 1ull << 41 | 1ull << 31 | 1ull << 30 | 16); m.put(context + 8, k.tree(0, 12, 4096, 2));
        m.put(context + 64, 1ull << 41 | 1ull << 31 | 1ull << 14 | 25ull << 16 | 2ull << 22); m.put(context + 64 + 16, k.tree(1, 12, 4096, 2));
        assert(k.next < 0xb0000000 && n < 100);
        // And as the Surface's firmware has it: 10900 devices, each with an entry, and nearly all with the same table.
        const uint64_t crowd = k.take(64 * 256, 16384);
        for (unsigned i = 0; i < 256; ++i) { m.put(crowd + 64 * i, 1 | 6 << 1); m.put(crowd + 64 * i + 16, 24ull << 32 | 1ull << 38); m.put(crowd + 64 * i + 24, second); }
        for (unsigned i = 0; i < 43; ++i) m.put(directory + 8 * (1000 + i), crowd | 9);
        // Two roots in one page, one of them with more below it than the other.
        const uint64_t both = k.take(4096, 4096), below = k.tree(2, 12, 4096, 3), other = k.tree(2, 12, 4096, 2);
        m.put(both, below | 3); m.put(both + 64, other | 3);
        bank(m, n++, 0x1f300, true, 31 | 1u << 23, both);
        bank(m, n++, 0x1f300, true, 31 | 1u << 23, both + 64);
        auto &b = t.start();
        if (!b.survey()) { printf("why %u after %u banks %u streams\n", b.why, b.banks, b.streams); return 1; }
        assert(b.banks == n && b.streams == 3 + 43 * 256 && b.tables < 1200);
        for (uint64_t p : m.used) assert(b.isHeld(p));
        b.take(More::Free); b.take(More::Code);
        // Then our drivers come. The disk's has a copy of the directory in macOS's memory, with an entry of its own, and the rest still names the firmware's
        // tables; the old one may be needed again. One bank gets new tables of ours, and the firmware's stay all the same.
        const uint64_t copy = window + 64 * MiB;
        for (unsigned i = 0; i < 4 * 512; ++i) m.put(copy + 8 * i, m.at(devices + 8 * i)[(devices + 8 * i) % 4096 / 8]);
        m.put(copy + 64 * 0 + 24, window + 65 * MiB);
        const uint64_t late = k.tree(1, 12, 8192, 3);
        m.put(copy + 64 * 9, 1 | 6 << 1); m.put(copy + 64 * 9 + 16, 24ull << 32 | 1ull << 38); m.put(copy + 64 * 9 + 24, late);
        m.put(directory + 8 * 5, copy | 9);
        m.apps64(4096 * 128 + 0x20, window + 66 * MiB);
        assert(b.survey() && b.streams == 4 + 43 * 256);
        for (uint64_t p : m.used) assert(b.isHeld(p));
        t.watchRoom();
        assert(b.remember());
        b.compare();
        b.take(More::Data);
        const uint64_t pools = (m.ram->bytes + m.ram->displayBytes) >> 12;
        const uint64_t rest = t.kind(BootData) + t.kind(LoaderData) - pools - m.used.size();
        assert(b.of[More::Data].taken <= rest && b.of[More::Data].moved == 0 && b.of[More::Data].taken == t.whole({BootData, LoaderData}, true));
        assert(unit > 1 || b.of[More::Data].taken + 64 > rest);
    }
    // As the Surface has it (the journal's line, 27.3-1.0.13): 2048 places in the directory that all name one branch with 256 devices, each with the same table. At the second look
    // the disk has a branch of its own in macOS's memory, at 0x501. 27.3-1.0.14 was refused there, after 327936 devices, and gave up the firmware's data.
    {
        Bench t; t.surface();
        Machine &m = t.m;
        Maker k{m, 0xaa000000};
        const uint64_t directory = k.take(16384, 16384), devices = k.take(16384, 16384), everybody = k.tree(1, 12, 8192, 3), copy = window + 32 * MiB + 16384;
        m.pcieRegs[0x20] = 1;
        m.pcieRegs[0x88] = 19 | 8 << 6 | 1 << 16;
        m.setPcie64(0x80, directory);
        for (unsigned i = 0; i < 2048; ++i) m.put(directory + 8 * i, devices | 9);
        for (unsigned i = 0; i < 256; ++i) { m.put(devices + 64 * i, 13); m.put(devices + 64 * i + 16, 24ull << 32 | 1ull << 38); m.put(devices + 64 * i + 24, everybody); }
        auto &b = t.start();
        assert(b.survey() && b.streams == 524288 && m.views.lost == ~0u);
        t.watchRoom();
        assert(b.remember());
        for (unsigned i = 0; i < 2048; ++i) m.put(copy + 8 * i, m.at(devices + 8 * i)[(devices + 8 * i) % 4096 / 8]);
        m.put(copy + 24, window + 33 * MiB);
        m.put(directory + 8 * 0x501, copy | 9);
        if (!b.survey() || b.streams != 524288 || m.views.lost != ~0u) { printf("the disk's branch: why=%u streams=%u lost=%x\n", b.why, b.streams, m.views.lost); return 1; }
        b.take(More::Free); b.take(More::Code);
        b.compare();
        b.take(More::Data);
        assert(b.of[More::Data].taken && !b.of[More::Data].moved && b.of[More::Data].taken == t.whole({BootData, LoaderData}, true));
        // Each refusal has a name of its own. The last one is memory that macOS has got in between.
        assert(!m.view(0x80000000ull - 4096, 4096, 0) && m.views.lost == unsigned(M6Other) && !m.view(0xaa000000, 65536 + 4096, 0) && m.views.lost == 0x10000);
        assert(!m.view(window, 4096, 4) && m.views.lost == 0x30000 && m.view(window + MiB, 4096, 3) && m.given.count(0x93f00000));
    }
    // What is not understood: none of the data, and everything else as ever. A wrong format, a table in somebody else's memory, one that names itself.
    for (unsigned way = 0; way < 9; ++way) {
        Bench t; t.surface(true);
        Machine &m = t.m;
        Maker k{m, 0xaa000000};
        unsigned why = More::Format;
        if (way == 0) bank(m, 0, 0x1f300, true, 28 | 3u << 14, k.tree(1, 12, 512, 2));
        if (way == 1) bank(m, 0, 0x1f300, false, 0, k.tree(1, 12, 64, 2));
        if (way == 2) { bank(m, 0, 0x1f300, true, 28 | 1u << 23, 0xc1000000); why = More::Unreadable; }
        if (way == 3) { const uint64_t a = k.take(4096, 4096), c = k.take(4096, 4096); m.put(a, c | 3); m.put(c, c | 3); m.put(c + 8, a | 3); bank(m, 0, 0x1f300, true, 16 | 1u << 23, a); why = More::Fine; }
        if (way == 4) { m.pcieRegs[0x20] = 1; m.pcieRegs[0x88] = 19; m.setPcie64(0x80, k.take(4096, 4096)); }
        if (way == 5) { m.appsRegs[0] = ~0u; why = More::Registers; }
        if (way == 7) { bank(m, 0, 0x1f300, true, 28 | 1u << 23, 0x8bf600000ull); for (unsigned i = 0; i < m.ram->finalCount; ++i) if (!m.ram->finalMap[i].kind) m.ram->finalMap[i].kind = 9; why = More::Unreadable; }
        // As on the Surface: the firmware's tables are where nothing is ever taken. One of them names one that is in its data.
        if (way == 8) { Maker r{m, 0x81000000}; const uint64_t a = r.tree(1, 12, 8192, 3), c = k.take(4096, 4096); m.put(a + 8 * 500, c | 3); bank(m, 0, 0, true, 24 | 1u << 6, a); why = More::Fine; }
        if (way == 6) { const uint64_t a = k.take(4096, 4096); m.put(a, 0xd00000000ull | 3); bank(m, 0, 0x1f300, true, 28 | 1u << 23, a); why = More::Fine + 4; }
        auto &b = t.start();
        assert(b.survey() == (why == More::Fine) && b.why == why);
        b.take(More::Free); b.take(More::Code);
        const uint64_t free = t.whole({Conventional}), both = t.whole({Conventional, BootCode, LoaderCode});
        assert(b.of[More::Free].taken == free && b.of[More::Code].taken == both - free && t.m.given.size() == both);
        t.watchRoom();
        if (why) { assert(!b.remember()); b.take(More::Data); assert(!b.of[More::Data].taken); }
    }
    // A page that changes stays, with a MiB on each side, also when that is seen late; also at the edge of a part.
    {
        Bench t; t.surface(true);
        auto &b = t.start();
        assert(b.survey());
        t.watchRoom();
        assert(b.remember());
        b.compare();
        assert(!b.of[More::Data].moved);
        t.m.put(0xac000010, 7);
        b.compare();
        assert(b.of[More::Data].moved == 513);
        t.m.put(0xb0000000, 9);
        b.compare();
        t.m.mark(0xabf00000, 2 * MiB + 4096);
        t.m.mark(0xaff00000, 2 * MiB + 4096);
        assert(b.of[More::Data].moved == 1026);
        b.take(More::Data);
        assert(b.of[More::Data].taken == t.whole({BootData, LoaderData}, true));
        assert(unit > 1 || b.of[More::Data].taken + b.of[More::Data].held + 1026 == b.of[More::Data].pages);
    }
    // As it goes on the Surface since 27.3-1.0.5: the first look before our drivers have their devices, and the comparison once they have. A table that is
    // found only the second time stays, and so does what a device wrote in between; the pages are counted as in the first look.
    {
        Bench t; t.surface(true);
        Maker k{t.m, 0xaa000000};
        bank(t.m, 0, 0x1f300, true, 28 | 1u << 23, k.tree(1, 12, 512, 2));
        auto &b = t.start();
        assert(b.survey());
        t.watchRoom();
        assert(b.remember());
        bank(t.m, 1, 0x1f300, true, 28 | 1u << 23, k.tree(1, 12, 512, 3));
        t.m.put(0xae000000, 1);
        t.m.mark(0xadf00000, 2 * MiB + 4096);
        assert(b.survey() && b.of[More::Data].pages == b.room);
        b.take(More::Free); b.take(More::Code);
        b.compare();
        b.take(More::Data);
        for (uint64_t p : t.m.used) assert(!t.m.given.count(p));
        assert(b.of[More::Data].moved >= 513 && b.of[More::Data].taken > t.kind(LoaderData));
    }
    // Memory that another owner does not let us read: that part ends there, and the next one is asked for.
    {
        Bench t; t.surface();
        for (uint64_t a = 0x94000000; a < 0xa0000000; a += 4096) t.m.barred.insert(a);
        auto &b = t.start();
        assert(b.survey());
        b.take(More::Free);
        assert(t.m.given.count(0x93fff000) && !t.m.given.count(0xa5000000) && t.m.given.count(0xd9dc0000) && t.m.given.count(0x880000000ull));
        assert(b.of[More::Free].taken == (t.whole({Conventional}) - ((0xa6c00000 - 0x94000000) >> 12)) && b.of[More::Free].taken + b.of[More::Free].refused == t.whole({Conventional}));
    }
    // Parts that meet within one of the kernel's pages: free and a program make a whole one, given with the program. With the firmware's data beside it none
    // is made, for the data could not be looked at alone; and one page that is held, barred or somebody else's keeps the others of its four.
    {
        Bench t;
        Machine &m = t.m;
        m.run(Conventional, 0x90000000, 0x12000);               // ends in the middle of four
        m.run(BootCode, 0x90012000, 0x3000);
        m.run(Conventional, 0x90015000, 0x3000);
        m.run(Reserved, 0x90018000, 0x1000);
        m.run(Conventional, 0x90019000, 0xb000);
        m.run(BootData, 0x90024000, 0xa000);
        m.run(Conventional, 0x9002e000, 0x12000);
        m.run(BootData, 0x90040000, 0x10000);
        m.run(Conventional, 0x90050000, 0x2000);                // and one of which a part turns out to be in use between two steps
        m.run(BootCode, 0x90052000, 0x2000);
        auto &b = t.start();
        b.hold(0x90030000);
        m.barred.insert(0x90036000);
        assert(b.survey());
        b.take(More::Free);
        const auto has = [&](uint64_t from, uint64_t bytes) { uint64_t n = 0; for (uint64_t a = from; a < from + bytes; a += 4096) n += m.given.count(a); return n; };
        if (unit == 1) assert(has(0x90000000, 0x12000) == 18 && has(0x90015000, 0x3000) == 3 && !m.given.count(0x90030000) && has(0x9002e000, 0x8000) == 7 && !has(0x90036000, 0xa000));
        else assert(has(0x90000000, 0x10000) == 16 && !has(0x90010000, 0x8000) && !has(0x90018000, 0x4000) && has(0x9001c000, 0x8000) == 8 && !has(0x9002c000, 0x14000));
        b.hold(0x90051000);
        b.take(More::Code);
        assert(has(0x90010000, 0x8000) == 8 && !m.given.count(0x90018000) && has(0x90050000, 0x4000) == (unit == 1 ? 4u : 0u));
        t.watchRoom();
        assert(b.remember());
        b.compare();
        b.take(More::Data);
        assert(has(0x90024000, 0x8000) == 8 && has(0x9002c000, 0x2000) == (unit == 1 ? 2u : 0u) && has(0x90040000, 0x10000) == 16);
    }
    // What lies in the same 16 KB as a table is counted, by the place and by what the map calls it, and nothing else comes of it.
    {
        using Near = surface6::TableNeighbours;
        Bench t;
        Machine &m = t.m;
        m.run(Reserved, 0x9197c000, 0x84000);               // the end of another processor's piece, and the GPU's microcode, 8 KB
        m.run(Conventional, 0x96000000, 0x2000);
        m.run(BootData, 0x96002000, 0xe000);
        m.run(RuntimeData, 0x96010000, 0x1000);
        m.run(BootData, 0x96011000, 0x6000);                // the page behind it is in no map
        m.run(Reserved, 0x96018000, 0x8000);
        m.run(BootData, 0x96020000, 0x10000);
        m.run(10, 0x96030000, 0x2000);
        m.run(BootData, 0x96032000, 0x2000);
        m.run(BootData, 0x96040000, 0x3000);
        m.run(Reserved, 0x96043000, 0x1000);
        auto near = std::make_unique<Near>();
        const auto flat = [&](unsigned b, uint64_t at) { m.mark(at, 4096); bank(m, b, 0x1f300, true, 25 | 1u << 23, at); };     // 39 bits: one page, with nothing in it
        const auto is = [&](Near::Place p, unsigned clean, unsigned blocks, std::vector<unsigned> of) {
            const auto &c = near->count[p];
            if (c.clean != clean || c.blocks != blocks || memcmp(c.of, of.data(), sizeof(c.of))) { char s[480]; near->print(s, sizeof(s)); printf("place %u: %s\n", p, s); return false; }
            return of.size() == Near::Kinds;
        };
        auto &b = t.start();
        b.beside = near.get();
        flat(0, 0x96003000);                                // free memory and data beside it
        flat(1, 0x96006000); flat(2, 0x96007000);           // two tables in one block
        assert(b.survey() && is(Near::Apps, 2, 2, {2, 3, 0, 0, 0, 0, 0, 0}) && !near->count[Near::Ports].blocks);
        flat(3, 0x96011000);                                // a runtime service's page, twice data
        flat(4, 0x96015000);                                // memory that nobody knows
        flat(5, 0x96018000);                                // in memory that the firmware keeps for itself, and so are all three neighbours
        flat(6, 0x96033000);                                // two pages of ACPI's, once data
        flat(7, 0x9197d000);                                // within another processor's piece: three times
        flat(8, 0x919fd000);                                // the microcode, twice, and once the same part of the map
        flat(10, 0x96042000);                               // reserved, and twice data
        assert(b.survey() && is(Near::Apps, 2, 9, {2, 10, 4, 1, 1, 2, 1, 5}));
        {   // All four are reserved, in the part where the table is as well: a table alone in start data that our check may not read is the other case.
            const auto &w = near->count[Near::Apps].what;
            assert(w[0].kind == Reserved && w[0].reason == 8 && w[0].times == 4 && !w[1].times);
        }
        {   // Start data of which the firmware's own tables say nothing: kind 4, reason 4.
            Bench u;
            Machine &n = u.m;
            n.run(BootData, 0x96000000, 0x4000);
            n.ram->runs[0].bytes = 0x2000;
            auto two = std::make_unique<Near>();
            n.mark(0x96001000, 4096);
            bank(n, 0, 0x1f300, true, 25 | 1u << 23, 0x96001000);
            auto &v = u.start();
            v.beside = two.get();
            const auto &c = two->count[Near::Apps];
            assert(v.survey() && c.blocks == 1 && !c.clean && c.of[Near::Data] == 1 && c.of[Near::Same] == 2);
            assert(c.what[0].kind == BootData && c.what[0].reason == 4 && c.what[0].times == 2);
            char said[480];
            two->print(said, sizeof(said));
            assert(strstr(said, "apps=0/1:f0,d1,o2,r0,s0,a0,n0,x0(4/4x2) ports"));
        }
        {   // The picture of the start, 2880 x 1920: on 16 KB it has no neighbours, 4 KB further it has one before it and three behind it.
            for (const uint64_t off : {0ull, 0x1000ull}) {
                Bench u;
                Machine &n = u.m;
                n.run(Reserved, 0x96000000, 0x2000000);
                auto two = std::make_unique<Near>();
                auto &v = u.start();
                v.beside = two.get();
                v.picture = 0x96004000 + off;
                v.pictureBytes = 2880 * 1920 * 4;
                const auto &c = two->count[Near::Picture];
                assert(v.survey() && c.blocks == 2 && c.clean == (off ? 0u : 2u) && c.of[Near::Same] == (off ? 4u : 0u));
                v.window = v.picture;
                v.windowEnd = v.picture + v.pictureBytes;
                assert(v.survey() && !c.blocks);
            }
        }
        // The other SMMU: a queue of 16 KB fills its block, a directory of one page has data around it, one entry for devices and a context share a block.
        m.pcieRegs[0x20] = 1 | 8; m.pcieRegs[0x88] = 1u << 16 | 8u << 6 | 17;
        m.setPcie64(0x80, 0x96021000); m.setPcie64(0x90, 0x96024000 | 10);
        m.put(0x96021000, 0x96028000 | 9); m.put(0x96028000, 1 | 5 << 1 | 0x9602d000);
        m.put(0x9602d000, 1ull << 41 | 1ull << 31 | 1ull << 30 | 25); m.put(0x9602d008, 0x9602e000);
        assert(b.survey() && is(Near::Queues, 1, 1, {0, 0, 0, 0, 0, 0, 0, 0}) && is(Near::Directory, 1, 1, {0, 3, 0, 0, 0, 0, 0, 0}) && is(Near::Devices, 1, 1, {0, 0, 0, 0, 0, 0, 0, 0}));
        assert(is(Near::Contexts, 1, 1, {0, 2, 0, 0, 0, 0, 0, 0}) && is(Near::Ports, 1, 1, {0, 2, 0, 0, 0, 0, 0, 0}) && !near->more);
        // Our own drivers' tables in macOS's memory are not among them, and too many are said to be too many.
        bank(m, 9, 0x1f300, true, 25 | 1u << 23, window + 4096);
        const unsigned before = near->used;
        assert(b.survey() && near->used == before);
        near->add(Near::Apps, 1ull << 33, 4096ull * (Near::most + 5));
        assert(near->more == before + 5 && near->used == Near::most);
        for (auto &c : near->count) { c.blocks = c.clean = 65536; for (auto &k : c.of) k = 196608; }
        near->more = ~0u;
        char text[640];
        printf("the longest line has %d characters\n", near->print(text, sizeof(text)));
        const auto given = m.given.size();
        b.beside = nullptr;
        assert(b.survey() && m.given.size() == given);
    }
    // No map, or one that the loader did not finish.
    for (unsigned way = 0; way < 3; ++way) {
        Bench t; t.surface(true);
        if (way == 0) t.m.ram->magic = 0;
        if (way == 1) t.m.ram->sealed = 0;
        if (way == 2) t.m.ram->finalCount = 0;
        auto &b = t.start();
        assert(!b.survey() && b.why == More::NoMap);
        for (auto s : {More::Free, More::Code, More::Data}) b.take(s);
        assert(t.m.given.empty());
    }
    printf("the memory beside the window, pages of %u: ok\n", unsigned(KERNEL_PAGE));
}
