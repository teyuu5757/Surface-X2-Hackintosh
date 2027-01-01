// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
#include "../../drivers/wifi/WifiLink.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
using surface6::WifiLink;
using Bytes = std::vector<uint8_t>;
static Bytes element(unsigned id, Bytes data) { Bytes e{uint8_t(id), uint8_t(data.size())}; e.insert(e.end(), data.begin(), data.end()); return e; }
static Bytes operator+(Bytes a, const Bytes &b) { a.insert(a.end(), b.begin(), b.end()); return a; }
static void expect(const Bytes &ie, uint32_t mhz, uint32_t kind, uint32_t width)
{
    // In memory of exactly this size, so that a look beyond it is found.
    auto *p = static_cast<uint8_t *>(malloc(ie.size() ? ie.size() : 1));
    if (!ie.empty()) memcpy(p, ie.data(), ie.size());
    const auto l = WifiLink::of(p, unsigned(ie.size()), mhz);
    free(p);
    if (l.kind != kind || l.width != width) { fprintf(stderr, "kind %x width %x, not %x %x\n", l.kind, l.width, kind, width); abort(); }
}
int main()
{
    using L = WifiLink;
    const Bytes ssid = element(0, {'a', 'b'}), ht = element(45, Bytes(26)), vht = element(191, Bytes(12)), he = element(255, Bytes{35} + Bytes(20)), eht = element(255, Bytes{108} + Bytes(12));
    const auto htop = [](unsigned v) { return element(61, Bytes{36, uint8_t(v)} + Bytes(20)); };
    const auto vhtop = [](unsigned w, unsigned a, unsigned b) { return element(192, {uint8_t(w), uint8_t(a), uint8_t(b), 0, 0}); };
    const auto ehtop = [](unsigned present, unsigned w) { return element(255, {106, uint8_t(present), 0, 0, 0, 0, uint8_t(w), 42, 50}); };
    expect({}, 2412, L::G, L::W20);
    expect(ssid, 5180, L::A, L::W20);
    expect(ssid, 5955, L::Ax, L::W20);
    expect(ssid + ht + htop(5), 2412, L::N, L::W40);
    expect(ssid + ht + htop(1), 2412, L::N, L::W20);            // there is a second channel, but it is not to be used
    expect(ssid + ht + htop(5) + vht + vhtop(0, 0, 0), 5180, L::Ac, L::W40);
    expect(ssid + ht + htop(5) + vht + vhtop(1, 42, 0), 5180, L::Ac, L::W80);
    expect(ssid + ht + htop(5) + vht + vhtop(1, 42, 50) + he, 5180, L::Ax, L::W160);        // as today
    expect(ssid + ht + htop(5) + vht + vhtop(2, 50, 0) + he, 5180, L::Ax, L::W160);         // as it was
    // The Surface's network: Wi-Fi 7 with 160 MHz at channel 36.
    expect(ssid + ht + htop(5) + vht + vhtop(1, 42, 50) + he + ehtop(0, 0) + eht, 5180, L::Be, L::W160);
    // The 6 GHz band has neither HT nor VHT.
    const auto he6 = [](unsigned flags, Bytes before, unsigned w) { return element(255, Bytes{36, 0, uint8_t(flags), 2, 0, 0, 0} + before + Bytes{37, uint8_t(w), 39, 47, 0}); };
    for (unsigned w = 0; w < 4; ++w) {
        const uint32_t width[] = {L::W20, L::W40, L::W80, L::W160};
        expect(ssid + he + he6(0, {}, w), 5975, L::Ax, width[w]);
        expect(ssid + he + he6(0xc0, Bytes(4), w), 5975, L::Ax, width[w]);
        expect(ssid + he + ehtop(1, w), 5975, L::Be, width[w]);
    }
    expect(ssid + he + he6(0, {}, 3) + ehtop(1, 4) + eht, 5975, L::Be, L::W160);
    // Anything at all: no look beyond the end.
    srand(3);
    for (unsigned i = 0; i < 200000; ++i) {
        Bytes b(rand() % 40);
        for (auto &v : b) v = uint8_t(rand() % 5 ? rand() % 12 : (const uint8_t[]){255, 192, 61, 106, 108, 36}[rand() % 6]);
        auto *p = static_cast<uint8_t *>(malloc(b.size() ? b.size() : 1));
        if (!b.empty()) memcpy(p, b.data(), b.size());
        (void)WifiLink::of(p, unsigned(b.size()), 5180);
        free(p);
    }
    puts("PASS WifiLink.h: every kind of Wi-Fi and every width, with the old words and the new");
}
