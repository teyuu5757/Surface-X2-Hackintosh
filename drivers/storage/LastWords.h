// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.7.4. What the kernel said last, when it has crashed. The kernel's core keeps everything that goes to its console in a ring and calls the disk's
// driver at the end (Guoguang's patch 0019, kernel/patches/xnu-x1e; his driver X1ENVMeBlock.cpp writes it to sectors that he keeps free). Here it goes to
// a file of our start partition, LASTWORD.LOG, which installer/last_words.py puts there and reads: a page that says what it is, and 128 pages.
//
// Nothing asks the file system where the file lies: it is the first one on the volume, so the driver looks for its first page at the beginning of the
// partition when it starts. Every page has its number in it, and only if all of them follow each other the file is used; after that the first page says so.
//
// DISK: read(sector, n), one command alone into DATA(); last(sector, n, fill), which works when no thread runs any more. PORT: tests/storage/last.cpp.
#pragma once
#include <stdint.h>
#include <string.h>

namespace surface6 {
struct LastWords {
    static constexpr unsigned page = 4096, pages = 128, look = 2048;          // LOOK: pages of the partition that are searched, 8 MiB
    static constexpr char mark[17] = "SURFACE LASTWORD";
    // The first page. STATE: 0 as installed, 1 checked and empty, 2 there is something. POSITION: characters since the start; the ring holds the last CAP.
    struct Head { char mark[16]; uint32_t number, state, times, position, cap, kind; uint64_t milliseconds; char version[24]; };
    static_assert(sizeof(Head) == 72);
    uint64_t at = 0;                // the first sector, 0: there is no such file
    unsigned each = 8, times = 0;   // sectors of a page; how often it was written until now
    Head before{};                  // what the first page said at the start

    static bool is(const uint8_t *p, uint32_t number) { uint32_t n; memcpy(&n, p + 16, 4); return !memcmp(p, mark, 16) && n == number; }
    // Reads PIECE pages at once. READ(sector, n) brings them to DATA. FIRST, COUNT: our partition.
    template<class Read> bool find(uint64_t first, uint64_t count, unsigned sectorBytes, const uint8_t *data, unsigned piece, Read read)
    {
        each = page / sectorBytes;
        for (unsigned n = 0; n < look && (n + piece) * uint64_t(each) <= count; n += piece) {
            if (!read(first + n * each, piece * each)) return false;
            for (unsigned i = 0; i < piece; ++i) {
                if (!is(data + i * page, 0)) continue;
                memcpy(&before, data + i * page, sizeof(before));
                const uint64_t head = first + (n + i) * uint64_t(each);
                if (head + uint64_t(pages + 1) * each > first + count) return false;
                if (!before.state && !whole(head, data, piece, read)) return false;
                times = before.times;
                at = head;
                return true;
            }
        }
        return false;
    }
    static constexpr unsigned frames = 200;         // a crash within a crash takes 11 of them, up to five times
    // The way to the crash: return addresses, the last one first, as text for SAY(character). FRAME: the frame pointer; COPY(from, to, n) reads the kernel's
    // memory and says how much it could. An address may be signed in its upper bits, which are all 1 in the kernel.
    template<class Copy, class Say> static unsigned trace(uint64_t frame, uint64_t known, Copy copy, Say say)
    {
        const auto text = [&](const char *t) { while (*t) say(*t++); };
        const auto number = [&](uint64_t v) { for (int i = 60; i >= 0; i -= 4) say("0123456789abcdef"[v >> i & 15]); };
        text("Surface trace, panic() is at "); number(known); say('\n');
        unsigned n = 0;
        for (uint64_t two[2]; n < frames && frame >> 39 == 0x1ffffff && !(frame & 7); ++n) {
            if (copy(frame, two, sizeof(two)) != sizeof(two) || !two[1]) break;
            number(two[1] | 0xffffff8000000000ULL);
            say(n % 4 == 3 ? '\n' : ' ');
            if (two[0] == frame) break;
            frame = two[0];
        }
        say('\n');
        return n;
    }
    // At the very end. TEXT: a ring of CAP characters, POSITION of them written since the start. FILL(to, page) puts a page into the disk's memory, WRITE(sector,
    // n) sends n pages of it, PIECE at the most.
    template<class Fill, class Write> bool write(const char *text, uint32_t cap, uint32_t position, unsigned kind, uint64_t now, const char *version, unsigned piece, Fill fill, Write write)
    {
        if (!at || !text || cap != pages * page) return false;
        bool good = true;
        for (unsigned n = 0; n < pages; n += piece) {
            for (unsigned i = 0; i < piece; ++i) fill(i, reinterpret_cast<const uint8_t *>(text) + (n + i) * page);
            good = write(at + (1 + n) * uint64_t(each), piece * each) && good;
        }
        alignas(8) static uint8_t first[page];
        Head h{};
        memcpy(h.mark, mark, 16);
        h.state = 2; h.times = times + 1; h.position = position; h.cap = cap; h.kind = kind; h.milliseconds = now;
        for (unsigned i = 0; i + 1 < sizeof(h.version) && version[i]; ++i) h.version[i] = version[i];
        memset(first, 0, sizeof(first));
        memcpy(first, &h, sizeof(h));
        fill(0, first);
        return write(at, each) && good;
    }
private:
    template<class Read> bool whole(uint64_t head, const uint8_t *data, unsigned piece, Read read)
    {
        for (unsigned n = 1; n <= pages; n += piece) {
            const unsigned some = pages + 1 - n < piece ? pages + 1 - n : piece;
            if (!read(head + n * uint64_t(each), some * each)) return false;
            for (unsigned i = 0; i < some; ++i) if (!is(data + i * page, n + i)) return false;
        }
        return true;
    }
};
} // namespace surface6
