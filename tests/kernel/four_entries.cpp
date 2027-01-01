// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Pages of 16 KB on tables of 4 KB (kernel/patches/surface-desktop/0038): the four entries of a page, written by one core while another looks at the first of them and acts on it. No
// machine shows this by itself: it takes an interrupt between two stores. So the order is forced here. The kernel's own lines are compiled in (WRITE: the
// body of write_pte_fast() for four entries, ENTER: how pmap_enter_pte() calls it; test_pages.py takes both from the patch), and every store and every barrier of them is noted.
// Then each moment is tried at which the other core could come, and for each of them every way in which the stores since the last barrier may have arrived: all, none, and
// any of them without the others, as the architecture allows.
#undef NDEBUG
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <vector>

using Word = uint64_t;
constexpr Word EMPTY = 0, COMPRESSED = Word(1) << 63, VALID = 3, AF = 1 << 10, RO = 1 << 7;
constexpr unsigned ZEROS = 4;                               // the fifth place: what is in the page. 1: the zeros, 0: what was there before
struct Step { bool barrier; unsigned at; Word value; };
static std::vector<Step> *notes;

// An entry that writes down what is done to it.
struct Entry {
    unsigned at;
    struct Ref { unsigned at; void operator=(Word v) const { notes->push_back({false, at, v}); } };
    Ref operator*() const { return {at}; }
    Entry operator+(unsigned n) const { return {at + n}; }
    Ref operator[](unsigned n) const { return {at + n}; }
};
#define DMB_ISH 0xb
#define DMB_ISHST 0xa
#define __builtin_arm_dmb(kind) notes->push_back({true, 0, 0})
#define ARM_PTE_EMPTY EMPTY
#define ARM_PTE_COMPRESSED_MASK COMPRESSED
static void write_pte_fast(Entry ptep, Word pte)
{
#include "write.inc"
}
static void zero(unsigned) { notes->push_back({false, ZEROS, 1}); }
static std::vector<Step> noted(const std::function<void()> &f) { std::vector<Step> s; notes = &s; f(); notes = nullptr; return s; }

struct Memory {
    Word e[5]{};
    void put(const std::vector<Step> &s) { for (const auto &x : s) if (!x.barrier) e[x.at] = x.value; }
    static bool same(Word a, Word first, unsigned k) { return first == EMPTY || first == COMPRESSED ? a == first : a == (first | Word(k) << 12); }
    bool whole() const { for (unsigned k = 0; k < 4; ++k) if (!same(e[k], e[0], k)) return false; return true; }
};

// OTHER is done at every moment of STEPS and with every set of stores that may have arrived by then; the rest arrives afterwards. END looks at what has become of it.
static unsigned tries;
static bool everyMoment(const Memory &before, const std::vector<Step> &steps, const std::function<void(Memory &)> &other, const std::function<bool(const Memory &)> &end)
{
    for (size_t now = 0; now <= steps.size(); ++now) {
        size_t from = 0;
        for (size_t i = 0; i < now; ++i) if (steps[i].barrier) from = i + 1;
        const size_t loose = now - from;
        for (unsigned set = 0; set < 1u << loose; ++set) {
            Memory m = before;
            std::vector<Step> late;
            for (size_t i = 0; i < steps.size(); ++i) {
                if (i < from || (i < now && set >> (i - from) & 1)) { if (!steps[i].barrier) m.e[steps[i].at] = steps[i].value; }
                else late.push_back(steps[i]);
            }
            other(m);
            m.put(late);
            ++tries;
            if (!end(m)) return false;
        }
    }
    return true;
}

constexpr Word X = 0x900000000 | AF | VALID, Y = 0x940004000 | AF | VALID;
static Memory with(Word page) { Memory m; m.put(noted([&] { write_pte_fast(Entry{0}, page); })); return m; }

int main()
{
    assert(with(X).whole() && with(X).e[3] == (X | 0x3000) && with(EMPTY).whole() && with(COMPRESSED).whole());

    // A page is taken away from everybody, under its own lock (pmap_page_protect). Another core holds the lock of the tables (pmap_remove_range_options, then
    // pmap_enter): while the first entry still names the page it has to wait for the page's lock; once it does not, the core clears what is left and enters another page.
    for (const Word gone : {COMPRESSED, EMPTY}) {
        const auto takes = noted([&] { write_pte_fast(Entry{0}, gone); });
        const auto other = [&](Memory &m) {
            if (m.e[0] == X) return;                        // waits; what it does afterwards it does alone
            assert(m.e[0] == gone);
            if (m.e[0] == COMPRESSED) m.put(noted([&] { write_pte_fast(Entry{0}, EMPTY); }));
            m.put(noted([&] { write_pte_fast(Entry{0}, Y); }));
        };
        const auto end = [&](const Memory &m) { return m.whole() && (m.e[0] == gone || m.e[0] == Y); };
        if (!everyMoment(with(X), takes, other, end)) { puts("three quarters of a page lost to the core that took the page before it away"); return 1; }
        // And a page entered straight over the marker.
        const auto over = [&](Memory &m) { if (m.e[0] == gone) m.put(noted([&] { write_pte_fast(Entry{0}, Y); })); };
        if (!everyMoment(with(X), takes, over, end)) { puts("the same over a marker"); return 1; }
    }

    // A page is entered. Whoever finds the first entry finds the others, and whoever finds any of them finds the zeros in its page.
    for (const Word before : {EMPTY, COMPRESSED}) {
        const auto enters = noted([&] {
            zero(0);
            const Entry pte_p{0}; const Word new_pte = Y; bool success = false;
#include "enter.inc"
            assert(success);
        });
        bool early = false, part = false;
        const auto looks = [&](Memory &m) {
            unsigned there = 0;
            for (unsigned k = 0; k < 4; ++k) there += m.e[k] & VALID ? 1 : 0;
            early |= there && !m.e[ZEROS];
            part |= (m.e[0] & VALID) && there != 4;
        };
        if (!everyMoment(with(before), enters, looks, [](const Memory &m) { return m.whole() && m.e[0] == Y && m.e[ZEROS]; })) { puts("a page not entered as a whole"); return 1; }
        if (early) { puts("an entry before the zeros of its page"); return 1; }
        if (part) { puts("the first entry before the others"); return 1; }
    }

    // Rights that change for the same page: at no moment is there anything but the old entry or the new one, each in its place.
    for (const auto &way : {std::pair<Word, Word>{X, X | RO}, {X | RO, X}, {X & ~Word(AF), X}}) {
        bool strange = false;
        const auto looks = [&](Memory &m) { for (unsigned k = 0; k < 4; ++k) strange |= m.e[k] != (way.first | Word(k) << 12) && m.e[k] != (way.second | Word(k) << 12); };
        assert(everyMoment(with(way.first), noted([&] { write_pte_fast(Entry{0}, way.second); }), looks, [&](const Memory &m) { return m.whole() && m.e[0] == way.second; }) && !strange);
    }
    printf("four entries: %u orders of two cores, ok\n", tries);
    return 0;
}
