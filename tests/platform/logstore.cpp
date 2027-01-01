// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The lines of several drivers on their way to the journal: whole, in order,
// counted if lost, and none that blocks those behind it.
#include <cstdint>
#include "../../platform/LogStore.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
using surface6::LogStore;
using surface6::LogPace;

int main()
{
    std::vector<char> memory(LogStore::size);
    LogStore s;
    char out[1536];
    assert(!s.add("x\n", 2) && s.dropped == 1 && !s.take(out, sizeof(out)));    // no memory
    s = {};
    s.text = memory.data();
    assert(!s.add("", 0) && !s.add("no end", 6) && s.dropped == 2);
    s.dropped = 0;
    // Against a plain model, many times around the ring, with a reader that comes and goes.
    std::string model, want, got;
    unsigned lost = 0;
    srand(31);
    for (unsigned i = 0; i < 200000; ++i) {
        std::string line = "Surface M61 line n=" + std::to_string(i) + std::string(rand() % 300, 'a' + i % 26) + "\n";
        const bool fits = model.size() + line.size() <= LogStore::size;
        assert(s.add(line.data(), unsigned(line.size())) == fits);
        if (fits) { model += line; want += line; } else ++lost;
        if (rand() % ((i / 5000) % 2 ? 900 : 6)) continue;
        while (const unsigned n = s.take(out, sizeof(out))) {
            assert(n <= sizeof(out) && out[n - 1] == '\n' && !model.compare(0, n, out, n));
            model.erase(0, n);
            got.append(out, n);
        }
        assert(model.empty() && !s.used);
    }
    while (const unsigned n = s.take(out, sizeof(out))) got.append(out, n);
    assert(got == want && lost && s.dropped == lost);
    // A line that the reader has no room for goes, the next one comes.
    const std::string big(3000, 'b'), end = "\n";
    assert(s.add((big + end).data(), 3001) && s.add("next\n", 5));
    const unsigned before = s.dropped;
    assert(s.take(out, sizeof(out)) == 5 && !memcmp(out, "next\n", 5) && s.dropped == before + 1 && !s.used);
    // At once, five times after 3 seconds, then every 15.
    LogPace p;
    std::string at;
    for (uint64_t t = 7000000; t < 70000000; t += 1000000) if (p.due(t)) at += std::to_string(t / 1000000 - 7) + " ";
    assert(at == "0 3 6 9 12 15 30 45 60 ");
    puts("PASS lines of the tablet's drivers: whole, in order, counted when lost");
}
