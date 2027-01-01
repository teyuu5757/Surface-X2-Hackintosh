// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#include "../../drivers/wifi/WifiCountry.h"
#include <cassert>
#include <vector>
using surface6::WifiCountry;
using Elements = std::vector<uint8_t>;

static Elements country(char a, char b) { return {0, 3, 'n', 'e', 't', 7, 6, uint8_t(a), uint8_t(b), ' ', 36, 4, 23, 48, 1, 0}; }
static unsigned ask(const std::vector<Elements> &networks, char (&out)[3])
{
    WifiCountry c;
    out[0] = out[1] = out[2] = 0;
    for (const auto &e : networks) c.add(e.data(), unsigned(e.size()));
    return c.answer(out);
}
int main()
{
    char out[3];
    assert(!ask({}, out) && !out[0]);
    assert(ask({country('A', 'U')}, out) == 1 && out[0] == 'A' && out[1] == 'U' && !out[2]);
    // One access point from abroad does not decide; a tie does not either.
    assert(ask({country('U', 'S'), country('A', 'U'), country('A', 'U')}, out) == 2 && out[0] == 'A');
    assert(!ask({country('U', 'S'), country('A', 'U')}, out) && !out[0]);
    assert(!ask({country('U', 'S'), country('A', 'U'), country('N', 'Z')}, out));
    // No country, an unknown one, digits, small letters, too short, cut off.
    assert(!ask({{0, 1, 'x'}, {}, {7}, {7, 6}, {7, 6, 'A', 'U'}, {7, 2, 'A', 'U'}, {7, 0}}, out));
    assert(!ask({country('X', 'X'), country('Z', 'Z'), country('0', '0'), country('a', 'u'), country(0, 0)}, out));
    assert(ask({country('X', 'X'), country('0', '0'), country('A', 'U')}, out) == 1);
    // More kinds than there is room for: the later ones are not counted, and nothing is written past the end.
    std::vector<Elements> many;
    for (char a = 'A'; a < 'M'; ++a) many.push_back(country(a, 'Q'));
    assert(!ask(many, out));
    // Every cut of a real element list, each in memory of its own.
    const Elements whole = country('D', 'E');
    for (unsigned n = 0; n <= whole.size(); ++n) {
        const Elements part(whole.begin(), whole.begin() + n);
        assert(ask({part}, out) == (n >= 13 ? 1u : 0u));
    }
}
