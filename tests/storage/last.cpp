// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// drivers/storage/LastWords.h: the file is found wherever it begins, used only if it is in one piece, written to its own sectors alone, and read again
// at the next start. ARGV: the file as installer/last_words.py makes it, and where to leave a partition with a record for its reader.
#include "../../drivers/storage/LastWords.h"
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
using W = surface6::LastWords;

int main(int, char **argv)
{
    std::vector<uint8_t> file((W::pages + 1) * W::page);
    FILE *f = fopen(argv[1], "rb");
    assert(f && fread(file.data(), 1, file.size(), f) == file.size() && fgetc(f) == EOF);
    fclose(f);
    constexpr unsigned piece = 32;
    for (const unsigned sector : {512u, 4096u}) for (const unsigned at : {0u, 1u, 31u, 32u, 700u, W::look - 1}) {
        const unsigned each = W::page / sector;
        const uint64_t first = 1000 * each, count = 5000 * each;
        std::vector<uint8_t> disk((first + count + 100) * sector, 0xee), data(piece * W::page);
        memcpy(&disk[first * sector + at * W::page], file.data(), file.size());
        unsigned fails = ~0u, reads = 0;
        const auto read = [&](uint64_t s, unsigned n) { assert(s >= first && s + n <= first + count && n <= piece * each); if (reads++ == fails) return false; memcpy(data.data(), &disk[s * sector], n * sector); return true; };
        const auto whole = disk;
        W w; assert(w.find(first, count, sector, data.data(), piece, read) && w.at == first + at * each && w.before.state == 0);
        // Not in one piece, not all there, or a disk that does not read: not used.
        for (const unsigned page : {1u, 64u, W::pages}) { disk[first * sector + (at + page) * W::page + 16] ^= 1; W x; assert(!x.find(first, count, sector, data.data(), piece, read) && !x.at); disk = whole; }
        for (unsigned k = 0; k < 3; ++k) { reads = 0; fails = k; W x; assert(!x.find(first, count, sector, data.data(), piece, read)); }
        fails = ~0u;
        { W x; assert(!x.find(first, (at + W::pages) * each, sector, data.data(), piece, read)); }
        // The kernel crashes twice: a short life, and one that has filled the ring three times.
        std::vector<char> ring(W::pages * W::page);
        uint32_t position = 0;
        const auto say = [&](const std::string &t) { for (char c : t) ring[position++ % ring.size()] = c; };
        for (unsigned life = 1; life <= 2; ++life) {
            position = 0;
            std::fill(ring.begin(), ring.end(), 0);
            for (unsigned i = 0; i < (life == 1 ? 100u : 60000u); ++i) say("[" + std::to_string(i) + "] line\n");
            say("panic(cpu 3 caller 0x1): life " + std::to_string(life) + "\nend\n");
            W y; assert(y.find(first, count, sector, data.data(), piece, read) && y.times == life - 1 && y.before.state == (life == 1 ? 0 : 2));
            const auto old = disk;
            const auto fill = [&](unsigned i, const uint8_t *from) { assert(i < piece); memcpy(&data[i * W::page], from, W::page); };
            const auto write = [&](uint64_t s, unsigned n) { assert(s >= y.at && s + n <= y.at + (W::pages + 1) * each && n <= piece * each); memcpy(&disk[s * sector], data.data(), n * sector); return true; };
            assert(!y.write(ring.data(), 4096, position, 1, 5000, "27.3-0.7.4", piece, fill, write) && disk == old);
            assert(y.write(ring.data(), uint32_t(ring.size()), position, 1, 12345, "27.3-0.7.4", piece, fill, write));
            W z; assert(z.find(first, count, sector, data.data(), piece, read) && z.before.state == 2 && z.before.times == life && z.before.position == position && z.before.milliseconds == 12345);
            for (uint64_t i = 0; i < disk.size(); ++i) if (i < y.at * sector || i >= (y.at + (W::pages + 1) * each) * sector) assert(disk[i] == old[i]);
        }
        if (at == 700 && sector == 512) { f = fopen(argv[2], "wb"); assert(fwrite(&disk[first * sector], 1, count * sector, f) == count * sector); fclose(f); }
        // No such file, and none of ours.
        W none; assert(!none.write(ring.data(), uint32_t(ring.size()), position, 1, 0, "", piece, [](unsigned, const uint8_t *) { assert(false); }, [](uint64_t, unsigned) { assert(false); return false; }));
        std::fill(disk.begin(), disk.end(), 0);
        W x; assert(!x.find(first, count, sector, data.data(), piece, read));
    }
    // The way to the crash: a chain of frames, with signed addresses, that ends, runs in a circle, or leads out of the kernel's memory.
    {
        constexpr uint64_t base = 0xfffffff000010000;
        std::vector<uint64_t> stack(1000);
        const auto copy = [&](uint64_t from, uint64_t *to, unsigned n) { if (from < base || from + n > base + 8000) return 0u; memcpy(to, &stack[(from - base) / 8], n); return n; };
        const auto walk = [&](uint64_t from) { std::string t; const unsigned n = W::trace(from, 0xfffffff00a000000, copy, [&](char c) { t += c; }); return std::make_pair(n, t); };
        for (unsigned i = 0; i < 10; ++i) { stack[i * 10] = i == 9 ? 0 : base + (i + 1) * 80; stack[i * 10 + 1] = 0x1234567f0a000100 + i; }
        auto [n, text] = walk(base);
        assert(n == 10 && text.substr(0, 67) == "Surface trace, panic() is at fffffff00a000000\nffffffff0a000100 ffff" && text.find("ffffffff0a000109") != std::string::npos);
        stack[30] = base + 240; assert(walk(base).first == 3);             // to itself
        stack[30] = base; assert(walk(base).first == W::frames);
        stack[30] = base + 8000; assert(walk(base).first == 4);
        for (const uint64_t from : {uint64_t(0), uint64_t(0x16f000000), base + 4, base + 7996, base - 16}) assert(walk(from).first == 0);
    }
    puts("PASS the kernel's last words: found, written where they belong, and read again");
}
