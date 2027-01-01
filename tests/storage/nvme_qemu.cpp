// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// drivers/storage/NvmeDisk.h and NvmeStream.h without a system, on QEMU's NVMe disk behind QEMU's SMMUv3: other people's reading of the two
// specifications. run_nvme.py builds and starts it. What is the Surface's alone, power, clocks and the numbers of the port, is made up here.
// The SMMU is set up first as the Surface's firmware leaves it: one entry for everything, with the bit S2S, which QEMU does not accept.
#include <stddef.h>
#include <stdint.h>
#include "../../drivers/storage/NvmeDisk.h"
using namespace surface6;
inline void *operator new(size_t, void *p) noexcept { return p; }

extern "C" void *memset(void *p, int v, size_t n) { auto *b = static_cast<volatile uint8_t *>(p); while (n--) *b++ = uint8_t(v); return p; }
extern "C" void *memcpy(void *p, const void *q, size_t n)
{
    auto *b = static_cast<volatile uint8_t *>(p); auto *c = static_cast<const volatile uint8_t *>(q);
    while (n--) *b++ = *c++;
    return p;
}
static volatile uint32_t &reg(uint64_t at) { return *reinterpret_cast<volatile uint32_t *>(at); }
static volatile uint64_t &wide(uint64_t at) { return *reinterpret_cast<volatile uint64_t *>(at); }
static void say(const char *t) { while (*t) reg(0x09000000) = uint8_t(*t++); }
static void number(const char *name, uint64_t v)
{
    char b[24]; int i = 23; b[i] = 0;
    do b[--i] = char('0' + v % 10); while (v /= 10);
    say(name); say(b + i);
}
[[noreturn]] static void off() { register uint64_t x0 __asm__("x0") = 0x84000008; for (;;) __asm__ volatile("hvc #0" : "+r"(x0)); }

constexpr uint64_t ecam = 0x3f000000, rp = ecam + (1 << 15), disk = ecam + 0x100000, smmu = 0x09050000, bar = 0x10400000;
struct Here {
    static constexpr unsigned segment = 5, rid = 0x100, who = 0x100;
    static constexpr uint64_t ecam = 0x7a0000000ULL;
    static constexpr bool fenced = true;
    static uint64_t bar(unsigned lo, unsigned) { return lo & ~15u; }
};
constexpr unsigned apart = 2097152;
alignas(apart) static uint8_t buffer[2 * apart];
alignas(16384) static uint64_t tables[4096], shared[2048], card[2048];
alignas(4096) static uint64_t directory[512], commands[512], events[512];

struct Board {
    void *buffer = ::buffer, *tables = ::tables;
    uint64_t bufferAt = uint64_t(::buffer), tablesAt = uint64_t(::tables);
    bool astray = false;
    unsigned big = 12, small = 30;
    using A = DiskArea;
    static uint64_t place(A a)
    {
        return a == A::Port ? rp : a == A::Disk ? disk : a == A::Registers ? ::bar : a == A::Smmu ? smmu : a == A::Events ? smmu + 0x10000 : 0;
    }
    bool open(A, uint64_t = 0) { return true; }
    uint32_t get(A a, unsigned at) const
    {
        switch (a) {
        case A::Clocks: return at == 4 ? 0x80000000 : at == 8 ? 0x10000 : 0;
        case A::Bus: case A::Votes: return 0;
        case A::Parf: return at == 0x1b0 ? 0x100 : at & 4 ? 7 : 0xa0000000;
        case A::Port:
            if (!at) return 0x012017cb;
            return reg(rp + at) | (at == link ? 0x20000000 : 0);
        default: return reg(place(a) + at);
        }
    }
    unsigned link = 0;                  // where the port has its link's state: QEMU does not say that it is up
    uint64_t get64(A a, unsigned at) const { return wide(place(a) + at); }
    void set(A a, unsigned at, uint32_t v) { __asm__ volatile("dsb sy"); reg(place(a) + at) = v; }
    void set16(A a, unsigned at, unsigned v) { *reinterpret_cast<volatile uint16_t *>(place(a) + at) = uint16_t(v); }
    const volatile uint64_t *table(uint64_t at, unsigned, unsigned) { return reinterpret_cast<const volatile uint64_t *>(at); }
    volatile uint64_t *command(uint64_t at, unsigned) { return reinterpret_cast<volatile uint64_t *>(at); }
    bool ours(uint64_t at) const { return at == uint64_t(card); }
    bool turn() { return true; }
    void given(bool) {}
    bool quiet() const { return !(reg(disk + 4) & 4); }
    void sync(unsigned, unsigned) const { __asm__ volatile("dsb sy" ::: "memory"); }
    void clean(volatile void *, unsigned) const { __asm__ volatile("dsb sy" ::: "memory"); }
    // ASTRAY: after its table is set, the disk is sent next to its buffer.
    bool step(unsigned n)
    {
        if (n == 4 && astray) { bufferAt += apart; buffer = ::buffer + apart; }
        return true;
    }
    static uint64_t now() { uint64_t t, f; __asm__ volatile("mrs %0, cntvct_el0\nmrs %1, cntfrq_el0" : "=r"(t), "=r"(f)); return t / (f / 1000000); }
    static void pause(unsigned us) { const uint64_t begin = now(); while (now() - begin < us) {} }
};

// CARDFIRST: the Wi-Fi card has a branch of its own already.
static void firmware(bool cardFirst)
{
    // The port and the disk: buses, a window, the disk's registers.
    reg(rp + 0x18) = 0x00010100;
    reg(rp + 0x20) = 0x10401040;
    *reinterpret_cast<volatile uint16_t *>(rp + 4) = 7;
    reg(disk + 0x10) = unsigned(bar);
    reg(disk + 0x14) = 0;
    *reinterpret_cast<volatile uint16_t *>(disk + 4) = 6;
    // The SMMU, with a directory of 256 words.
    reg(smmu + 0x20) = 0;
    for (unsigned i = 0; i < 256; ++i) {
        shared[8 * i] = 13; shared[8 * i + 1] = 0x201f00000000ULL; shared[8 * i + 2] = 0x064a255800000003ULL; shared[8 * i + 3] = 0x45380000;
        directory[i] = (uint64_t(shared) | 0x2000 | 9);
    }
    if (cardFirst) directory[2] = uint64_t(card) | 9;
    wide(smmu + 0x80) = uint64_t(directory);
    reg(smmu + 0x88) = 0x10000 | 8 << 6 | 16;
    wide(smmu + 0x90) = uint64_t(commands) | 8;
    reg(smmu + 0x98) = reg(smmu + 0x9c) = 0;
    wide(smmu + 0xa0) = uint64_t(events) | 7;
    reg(smmu + 0x100a8) = reg(smmu + 0x100ac) = 0;
    reg(smmu + 0x20) = 13;
    while (reg(smmu + 0x24) != 13) {}
}
static unsigned round(unsigned number_, bool astray)
{
    static NvmeDisk<Board, Here> *reader;
    alignas(16) static uint8_t room[3][sizeof(NvmeDisk<Board, Here>)], ground[3][sizeof(Board)];
    Board &io = *new (ground[number_]) Board;
    io.astray = astray;
    for (unsigned at = reg(rp + 0x34) & 255; at; at = reg(rp + at) >> 8 & 255) if ((reg(rp + at) & 255) == 16) io.link = at + 16;
    reader = new (room[number_]) NvmeDisk<Board, Here>(io);
    M6Disk d{};
    d.found = 1; d.segment = 5; d.rid = 0x100; d.id = reg(disk); d.klass = 0x010802; d.barLo = unsigned(bar) | 4;
    const unsigned why = reader->run(d);
    const auto &r = *reader;
    number("round astray=", astray); number(" why=", why); number(" place=", r.place); number(" table=", r.stream.why); number(" cause=", r.stream.domain.cause);
    number(" syncs=", r.stream.domain.synced); number(" events=", r.events); number(" kind=", r.refusal); number(" ours=", r.refusalOurs);
    number(" answers=", r.answers); number(" stopped=", r.stopped); number(" holds=", r.holds); number(" sectors=", r.sectors);
    number(" crc=", r.tableCrc + 2 * r.listCrc); number(" used=", r.used); number(" gerror=", reg(smmu + 0x60) ^ reg(smmu + 0x64)); number(" csts=", r.status);
    say("\n");
    for (unsigned i = 0; i < r.used && i < 16; ++i) { number("part type=", r.part[i].type); number(" first=", r.part[i].first); number(" sectors=", r.part[i].sectors); say("\n"); }
    // Parts of the disk that the runner has filled: their checksums, read in pieces of up to 128 KiB and a few odd ones.
    static constexpr struct { uint64_t first; unsigned count, piece; } parts[] = {
        {600000, 1, 1}, {600000, 9, 9}, {600003, 16, 16}, {600000, 256, 256}, {600001, 2000, 256}, {600001, 2000, 17}, {1000215216 - 300, 300, 256}};
    if (!why) for (const auto &p : parts) {
        unsigned x = ~0u, rc = 0;
        for (unsigned done = 0; done < p.count && !rc;) {
            const unsigned n = p.count - done < p.piece ? p.count - done : p.piece;
            rc = reader->read(p.first + done, n);
            const uint8_t *b = static_cast<uint8_t *>(io.buffer) + reader->dataAt;
            for (unsigned i = 0; i < n * 512; ++i) { x ^= b[i]; for (unsigned k = 0; k < 8; ++k) x = x >> 1 ^ (0xedb88320u & (0u - (x & 1))); }
            done += n;
        }
        number("read first=", p.first); number(" count=", p.count); number(" piece=", p.piece); number(" rc=", rc); number(" crc=", ~x & 0xffffffff); say("\n");
    }
    // 27.3-0.2.5. All big lanes at once, 4 MiB of what the runner has filled and of what it left empty: the sums of each piece, in whatever order they end.
    if (!why) {
        unsigned bad = 0, deep = 0, turned = 0, sums = 0;
        const uint64_t from = 599990;
        for (unsigned given = 0, back = 0, last = 0, of[12]; back < 32;) {
            while (given < 32 && reader->under < 12) {
                unsigned i = 0;
                while (reader->begin(i, reader->Read, from + given * 256, 256)) if (++i == 12) { ++bad; break; }
                if (i < 12) of[i] = given;
                ++given;
            }
            if (reader->under > deep) deep = reader->under;
            unsigned i, rc;
            if (!reader->next(i, rc)) { io.pause(5); continue; }
            ++back;
            bad += rc != 0;
            turned += of[i] < last;
            last = of[i];
            unsigned x = ~0u;
            const uint8_t *b = static_cast<uint8_t *>(io.buffer) + reader->dataOf(i);
            for (unsigned k = 0; k < 131072; ++k) { x ^= b[k]; for (unsigned n = 0; n < 8; ++n) x = x >> 1 ^ (0xedb88320u & (0u - (x & 1))); }
            sums ^= ~x * (2 * of[i] + 1);
        }
        // The small ones: the same sectors again, 16 KiB each, against what a big lane brings of them.
        for (unsigned k = 0; k < 30; ++k) bad += reader->begin(12 + k, reader->Read, from + k * 32, 32) != 0;
        if (reader->under == 30) deep += 30;
        for (unsigned i, rc; reader->under;) { if (reader->next(i, rc)) bad += rc != 0; else io.pause(5); }
        for (unsigned k = 0; k < 30; ++k) {
            if (!(k % 8)) bad += reader->read(from + k * 32, 256) != 0;
            const auto *x = static_cast<uint8_t *>(io.buffer) + reader->dataOf(12 + k), *y = static_cast<uint8_t *>(io.buffer) + reader->dataOf(0) + k % 8 * 16384;
            for (unsigned n = 0; n < 16384; ++n) bad += x[n] != y[n];
        }
        number("lanes bad=", bad); number(" deep=", deep); number(" turned=", turned); number(" sums=", sums & 0xffffffff); number(" events=", r.events); say("\n");
    }
    // Our own partitions: written, on the medium, and read back; one sector further on either side and everything of Windows is refused.
    if (!why && number_ == 1) {
        number("own why=", r.ownedWhy); number(" parts=", r.own.count);
        static constexpr unsigned lengths[] = {9, 256, 1};
        static constexpr uint64_t others[] = {0, 1, 2, 2048, 600000, 1000215215};
        unsigned bad = 0, refused = 0, sum = 0;
        auto *b = static_cast<uint8_t *>(io.buffer) + reader->dataAt;
        for (unsigned k = 0; k < r.own.count; ++k) {
            const uint64_t first = r.own.part[k].first, last = first + r.own.part[k].count - 1;
            for (unsigned n : lengths) for (unsigned end = 0; end < 2; ++end) {
                const uint64_t lba = end ? last + 1 - n : first;
                for (unsigned i = 0; i < n * 512; ++i) b[i] = uint8_t(i * 7 + (i >> 9) + lba + k);
                bad += reader->write(lba, n, end) != 0;
                for (unsigned i = 0; i < n * 512; ++i) b[i] = 0;
                bad += reader->read(lba, n) != 0;
                for (unsigned i = 0; i < n * 512; ++i) sum += b[i] != uint8_t(i * 7 + (i >> 9) + lba + k);
            }
            // The same from all lanes at once, big and small, behind its first sectors, and back, each into another lane of its kind.
            const auto place = [&](unsigned i) { return first + 1024 + (i < 12 ? i * 256 : 12 * 256 + (i - 12) * 32); };
            const auto other = [](unsigned i) { return i < 12 ? 11 - i : 12 + 41 - i; };
            for (unsigned i = 0; i < 42; ++i) {
                auto *d = static_cast<uint8_t *>(io.buffer) + reader->dataOf(i);
                for (unsigned x = 0; x < reader->roomOf(i); ++x) d[x] = uint8_t(x * 11 + (x >> 9) + i * 3 + k);
                bad += reader->begin(i, reader->Write, place(i), reader->roomOf(i) / 512) != 0;
            }
            for (unsigned i, rc; reader->under;) { if (reader->next(i, rc)) bad += rc != 0; else io.pause(5); }
            for (unsigned i = 0; i < 42; ++i) {
                auto *d = static_cast<uint8_t *>(io.buffer) + reader->dataOf(i);
                for (unsigned x = 0; x < reader->roomOf(i); x += 8) *reinterpret_cast<uint64_t *>(d + x) = 0;
                bad += reader->begin(i, reader->Read, place(other(i)), reader->roomOf(i) / 512) != 0;
            }
            for (unsigned i, rc; reader->under;) {
                if (!reader->next(i, rc)) { io.pause(5); continue; }
                bad += rc != 0;
                auto *d = static_cast<uint8_t *>(io.buffer) + reader->dataOf(i);
                for (unsigned x = 0; x < reader->roomOf(i); ++x) sum += d[x] != uint8_t(x * 11 + (x >> 9) + other(i) * 3 + k);
            }
            bad += reader->flush() != 0;
            // The three touch each other: across a border nothing is written, beyond the first and the last neither.
            refused += (reader->write(first - 1, 2) == reader->Refused) + (reader->write(last, 2) == reader->Refused);
            if (!k) refused += reader->write(first - 1, 1) == reader->Refused;
            if (k == 2) refused += reader->write(last + 1, 1) == reader->Refused;
        }
        for (uint64_t lba : others) refused += reader->write(lba, 1) == reader->Refused;
        number(" bad=", bad); number(" refused=", refused); number(" different=", sum); number(" events=", r.events); say("\n");
    }
    const unsigned beyond = why ? 0 : reader->read(1000215216, 1);
    reader->close();
    number("closed stopped=", r.stopped); number(" holds=", r.holds); number(" beyond=", beyond); number(" events=", r.events); say("\n");
    if (r.model[0]) { say("model="); for (unsigned i = 0; i < 40; ++i) { const char c[2] = {char(r.model[i / 4] >> (24 - 8 * (i % 4))), 0}; say(c); } say("\n"); }
    return why;
}
extern "C" [[noreturn]] void begin()
{
    firmware(false);
    round(0, false);
    firmware(true);
    round(1, false);
    firmware(true);
    round(2, true);
    say("end\n");
    off();
}
__asm__(".section .first,\"ax\"\n.globl _start\n_start: adrp x0, top\nadd x0, x0, :lo12:top\nmov sp, x0\nbl begin\n.bss\n.balign 16\n.space 65536\ntop:\n");
