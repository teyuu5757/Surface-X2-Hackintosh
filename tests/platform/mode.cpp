// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The performance mode as the drivers see it (platform/Shared.h, mode) and as a program asks for it (ModeWord.h).
#undef NDEBUG
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "../../platform/ModeWord.h"
using surface6::ModeWord;
using surface6::Shared;

static Shared s{};
static bool says(const char *want) { char t[ModeWord::room]; const int n = ModeWord::print(&s, t, sizeof t); return n == int(strlen(want)) && !strcmp(t, want); }
int main()
{
    // Nobody is there, and a start: balanced, whatever the power.
    assert(Shared::mode(nullptr) == Shared::Balanced);
    char t[ModeWord::room];
    ModeWord::print(nullptr, t, sizeof t);
    assert(!strcmp(t, "v=1 wanted=0 now=0 external=0"));
    for (bool ac : {false, true}) { s = {}; s.power(ac, 50, 0, 1); assert(Shared::mode(&s) == Shared::Balanced); }
    // From each mode to each other, with external power and without.
    for (bool ac : {false, true}) for (unsigned from = 0; from < Shared::Modes; ++from) for (unsigned to = 0; to < Shared::Modes; ++to) {
        s = {};
        s.power(ac, 50, 0, 1);
        for (unsigned m : {from, to}) {
            const char word[2] = {char('0' + m), 0};
            unsigned wanted = 9;
            assert(ModeWord::take(word, m & 1 ? 1 : 2, wanted) && wanted == m);
            Shared::store(s.wantedMode, wanted);
            assert(Shared::mode(&s) == (m == Shared::Performance && !ac ? unsigned(Shared::Balanced) : m));
        }
    }
    // External power goes and comes back while performance is wanted: balanced at once, and performance again, without a word. The other two do not mind.
    for (unsigned m = 0; m < Shared::Modes; ++m) {
        s = {};
        s.wantedMode = m;
        for (bool ac : {true, false, true, false}) {
            s.power(ac, 80, ac ? 0 : 9000, 5);
            assert(Shared::mode(&s) == (ac || m != Shared::Performance ? m : unsigned(Shared::Balanced)));
        }
    }
    s = {}; s.wantedMode = 2;
    assert(says("v=1 wanted=2 now=0 external=0"));
    s.power(true, 80, 0, 5);
    assert(says("v=1 wanted=2 now=2 external=1"));
    s.external = 7;                                 // whatever else the SAM's driver may put there
    assert(says("v=1 wanted=2 now=2 external=1"));
    // A number that nobody can write would count as balanced, and is said as it is.
    s.wantedMode = 77;
    assert(Shared::mode(&s) == Shared::Balanced && says("v=1 wanted=77 now=0 external=1"));
    // What is not taken: nothing, other numbers, more than one, a number of four bytes, words.
    unsigned wanted = 5;
    assert(!ModeWord::take("", 0, wanted) && !ModeWord::take("3", 1, wanted) && !ModeWord::take("/", 1, wanted) && !ModeWord::take("-1", 2, wanted) && !ModeWord::take("10", 2, wanted) &&
           !ModeWord::take("1\n", 2, wanted) && !ModeWord::take("\0\0", 2, wanted) && !ModeWord::take("\1\0\0", 4, wanted) && !ModeWord::take("2 ", 2, wanted) && !ModeWord::take("on", 2, wanted));
    assert(wanted == 5);
    puts("the performance mode: three words, every change, and performance only with external power");
}
