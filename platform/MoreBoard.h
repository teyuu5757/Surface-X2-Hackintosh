// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// What MoreMemory.h has under it in the kernel, and when it does what. Included by SurfacePlatform.cpp alone, which holds the loader's map.
//
//   sysctl debug.surface_more_memory              how many pages of each kind there are, stay and were taken
//   sudo sysctl debug.surface_more_memory=wait    nothing more is taken from now on
//   sudo sysctl debug.surface_more_memory=go      it goes on
// surface-memory=0 in the start arguments leaves everything beside the window alone, 1 takes what the firmware calls free, 2 programs too, 3 (as without
// it) all of it.
#pragma once
#include <sys/errno.h>
#include <sys/sysctl.h>
#include <IOKit/IOPlatformExpert.h>
#include <pexpert/pexpert.h>
#include "MoreMemory.h"
#include "Timeline.h"
#include "Window.h"
#include "handoff/ProbeKernel.h"

extern "C" uint32_t ml_adopt_outside_pages(uint32_t first, uint32_t count);
inline void *operator new(size_t, void *p) noexcept { return p; }

namespace surface6 {
struct MoreBoard {
    static constexpr unsigned piece = 256u << 10;
    const M6Ram *ram;
    uint64_t window, windowEnd;
    unsigned lost = ~0u;                                    // the kind of memory that a table was not read from, and why
    Window appsPage, pciePage;
    struct View { ExactWindow window; const volatile uint64_t *data = nullptr; uint64_t at = 0; unsigned bytes = 0; } views[4];      // tables, and nothing beside them
    struct Page { IOMemoryMap *map = nullptr; uint64_t at = 0; unsigned bytes = 0; } page;                  // plain pages that are added up
    MoreBoard(const M6Ram *map, uint64_t from, uint64_t to) : ram(map), window(from), windowEnd(to) {}
    bool open() { return appsPage.open(0x15000000, 0x100000) && pciePage.open(0x15480000, 4096); }
    void letGo()
    {
        for (auto &v : views) { v.window.close(); v.data = nullptr; }
        OSSafeReleaseNULL(page.map);
    }
    void close()
    {
        appsPage.close();
        pciePage.close();
        letGo();
    }
    uint32_t apps(unsigned at) const { return appsPage.get(at); }
    uint32_t pcie(unsigned at) const { return pciePage.get(at); }
    uint64_t pcie64(unsigned at) const { return *reinterpret_cast<const volatile uint64_t *>(pciePage.data + at); }
    static const volatile uint64_t *show(View &v, uint64_t at, unsigned bytes, bool nc)
    {
        if (!v.data || v.at != at || v.bytes != bytes) {
            v.data = v.window.open(at, bytes, false, nc);
            v.at = at;
            v.bytes = bytes;
        }
        return v.data;
    }
    // Memory of the firmware that its own tables let it read: the processor reads ahead wherever there is a place, so nothing else gets one.
    const volatile uint64_t *view(uint64_t at, unsigned bytes, unsigned slot)
    {
        if (slot >= 4) return nullptr;
        if (at >= window && at + bytes <= windowEnd) return show(views[slot], at, bytes, false);       // one of our drivers' directories
        if (!MoreMemory<MoreBoard>::readable(ram, at, bytes)) {
            const M6RamRun *run = M6FindRun(ram->finalMap, ram->finalCount, at);
            lost = run ? run->kind | M6Cover(ram, at, bytes, 0, 0).reason << 8 : M6Other;
            return nullptr;
        }
        return show(views[slot], at, bytes, M6Cover(ram, at, bytes, 0, 0).nc);
    }
    // All of the kernel's page that AT is in: that much gets a place when it is added up.
    bool plain(uint64_t at) const { const M6Access may = M6Cover(ram, trunc_page_64(at), PAGE_SIZE, 1, 0); return !may.reason && !may.nc; }
    // PLAIN pages alone. As much of the run around the page as is plain is shown at once.
    uint32_t sum(uint64_t at)
    {
        if (!page.map || at < page.at || at + 4096 > page.at + page.bytes) {
            const uint64_t from = trunc_page_64(at);
            unsigned bytes = PAGE_SIZE;
            while (bytes < piece && !M6Cover(ram, from, bytes * 2, 1, 0).reason) bytes *= 2;
            OSSafeReleaseNULL(page.map);
            if (!(page.map = ProbeMemory::readMap(from, bytes, false))) return 0;
            page.at = from;
            page.bytes = bytes;
        }
        const auto *p = reinterpret_cast<const volatile uint64_t *>(page.map->getVirtualAddress() + (at - page.at));
        uint64_t a = 0x9e3779b97f4a7c15ull;
        for (unsigned i = 0; i < 512; ++i) a = (a ^ p[i]) * 0x100000001b3ull + (a >> 47);
        // Nothing of it stays in the caches: a device that does not write through them would not be noticed the next time.
        for (unsigned i = 0; i < 512; i += 8) __asm__ volatile("dc civac, %0" :: "r"(p + i) : "memory");
        __asm__ volatile("dsb sy" ::: "memory");
        return uint32_t(a ^ a >> 32);
    }
    uint32_t adopt(uint32_t first, uint32_t count) { return ml_adopt_outside_pages(first, count); }
    void rest(unsigned ms) { IOSleep(ms); }
};

using Beside = MoreMemory<MoreBoard>;
// What came of it, for the terminal and for the journal.
struct MoreReport {
    unsigned stage = 0, hold = 0, level = 3, looked = 0, began = 0, done = 0;      // STAGE: 1 waits for the desktop, 2 looks, 3 takes, 4 is done
    Beside::Count of[Beside::Steps];
    uint32_t odd = 0;
    unsigned why = 0, banks = 0, streams = 0, tables = 0, looks = 0, lost = ~0u;
    void from(const Beside &b)
    {
        for (unsigned i = 0; i < Beside::Steps; ++i) of[i] = b.of[i];
        lost = b.io.lost; odd = b.odd; why = b.why; banks = b.banks; streams = b.streams; tables = b.tables;
    }
    // In MiB, but for what is held and moved, which are pages. LOOKED, FROM and TO: milliseconds since the kernel started.
    int print(char *text, unsigned room) const
    {
        return snprintf(text, room, "stage=%u why=%u banks=%u streams=%u tables=%u free=%u/%u/%u code=%u/%u/%u data=%u/%u/%u/%u odd=%u refused=%u looks=%u looked=%u from=%u to=%u lost=%x windows=%u", stage, why, banks,
                        streams, tables, of[0].taken >> 8, of[0].pages >> 8, of[0].held, of[1].taken >> 8, of[1].pages >> 8, of[1].held, of[2].taken >> 8, of[2].pages >> 8,
                        of[2].held, of[2].moved, odd, of[0].refused + of[1].refused + of[2].refused, looks, looked, began, done, lost, __atomic_load_n(&ExactWindow::held, __ATOMIC_RELAXED));
    }
};
static MoreReport moreReport;
static int moreSwitch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    char text[320], word[8]{};
    const int n = moreReport.print(text, sizeof(text));
    int err = SYSCTL_OUT(req, text, size_t(n) + 1);
    if (err || !req->newptr) return err;
    if (!req->newlen || req->newlen >= sizeof(word)) return EINVAL;
    if ((err = SYSCTL_IN(req, word, req->newlen))) return err;
    const bool wait = !strncmp(word, "wait", 5);
    if (!wait && strncmp(word, "go", 3)) return EINVAL;
    __atomic_store_n(&moreReport.hold, unsigned(wait), __ATOMIC_RELEASE);
    return 0;
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_more_memory, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, moreSwitch, "A", "Surface: the memory beside the loader's window");

// SAY(text), SAYBESIDE(text): a line for the journal. DESKTOP(): the display has shown pictures. For a thread of its own; it is done in some minutes.
template<class Desktop, class Say, class SayBeside> void haveMore(const M6Ram *ram, const Beside::Piece (&pieces)[2], uint64_t window, uint64_t windowEnd, Desktop desktop, Say say, SayBeside sayBeside)
{
    static constexpr unsigned settle = 1000;                // the desktop's first second is its own
    auto &r = moreReport;
    sysctl_register_oid(&sysctl__debug_surface_more_memory);
    if (PE_parse_boot_argn("surface-memory", &r.level, sizeof(r.level)) && !r.level) return;
    const auto tell = [&] { char text[320]; r.print(text, sizeof(text)); say(text); };
    auto *board = IONewZero(MoreBoard, 1);
    auto *b = IONewZero(Beside, 1);
    const uint32_t pages = Beside::pagesOf(pieces);
    const size_t bits = (pages + 63) / 64 * 8;
    if (!board || !b) return;
    new (board) MoreBoard(ram, window, windowEnd);
    new (b) Beside(*board, ram);
    b->piece[0] = pieces[0];
    b->piece[1] = pieces[1];
    b->window = window;
    b->windowEnd = windowEnd;
    b->held = static_cast<uint64_t *>(IOMallocZeroData(bits));
    b->seen = static_cast<uint64_t *>(IOMallocZeroData(bits));
    b->unit = PAGE_SIZE / Beside::page;
    if (b->unit > 1) b->ready = static_cast<uint64_t *>(IOMallocZeroData(bits));
    {
        const ExactClose<MoreBoard> closing(*board);            // on every way out of here
        const bool opened = board->open();
        // The picture of the start, in which the kernel writes what it says at its end.
        PE_Video video{};
        if (b->held && IOService::getPlatform() && IOService::getPlatform()->getConsoleInfo(&video) == kIOReturnSuccess) {
            b->picture = video.v_baseAddr & ~uint64_t(3);
            b->pictureBytes = uint64_t(video.v_rowBytes) * video.v_height;
            b->hold(b->picture, b->pictureBytes);
        }
        // Before our drivers have their devices: the firmware's tables, and what its data is now. Until 27.3-1.0.4 the data was looked at only after the
        // desktop was there, and then for three minutes. Nothing ever changed in them, and what the drivers set going at the start was over.
        bool known = false;
        if (b->held && b->seen && opened) {
            // With the firmware's tables, and before those of our drivers.
            auto *beside = b->beside = static_cast<TableNeighbours *>(IOMallocZeroData(sizeof(TableNeighbours)));     // only numbers, all from 0
            const bool fine = b->survey();
            b->beside = nullptr;
            if (beside) {
                char text[480];
                beside->print(text, sizeof(text));
                sayBeside(text);
                IOFreeData(beside, sizeof(TableNeighbours));
            }
            b->room = b->of[Beside::Data].pages;
            if (fine && r.level > 2 && b->room) b->sums = static_cast<uint32_t *>(IOMallocZeroData(b->room * sizeof(uint32_t)));
            known = b->sums && b->remember();
        }
        r.looked = uptimeMs();
        r.from(*b);
        r.stage = 1;
        for (unsigned i = 0; i < 3000 && !desktop(); ++i) IOSleep(20);
        IOSleep(settle);
        while (__atomic_load_n(&r.hold, __ATOMIC_ACQUIRE)) IOSleep(500);
        r.began = r.done = uptimeMs();
        r.stage = 2;
        if (b->held && b->seen && opened) {
            // And with our drivers' tables. Of each step what the map calls so, and of the data what nobody has touched all the while, up to the last moment.
            (void)b->survey();
            r.stage = 3;
            for (unsigned s = Beside::Free; s < Beside::Steps && s < r.level; ++s) {
                if (s == Beside::Data) {
                    if (!known || b->why || b->of[s].pages != b->room) break;
                    b->compare();
                    ++r.looks;
                }
                b->take(Beside::Step(s));
                r.from(*b);
            }
        }
    }
    if (b->sums) IOFreeData(b->sums, b->room * sizeof(uint32_t));
    r.from(*b);
    r.done = uptimeMs();
    r.stage = 4;
    tell();                     // windows=0: nothing of the firmware's has a place any more
    if (b->held) IOFreeData(b->held, bits);
    if (b->seen) IOFreeData(b->seen, bits);
    if (b->ready) IOFreeData(b->ready, bits);
    IODelete(b, Beside, 1);
    IODelete(board, MoreBoard, 1);
}
} // namespace surface6
