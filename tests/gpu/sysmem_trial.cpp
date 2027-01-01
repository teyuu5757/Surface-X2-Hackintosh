// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Which way a pass of two tiles goes (drivers/gpu/turnip/patches/0024, Mesa's tu_sysmem_trial.h), played with times that were measured on the Surface:
// that it finds the faster way, that a wrong try is rare, and that nothing it knows outlives the scene it was about.
#undef NDEBUG
#include "tu_sysmem_trial.h"
#include <cassert>
#include <deque>

namespace {
constexpr uint64_t Ms=1000000, Second=1000*Ms;

struct Player {
    tu_sysmem_trial trial;
    unsigned flight;                                     // pictures that are recorded before the first of them has run
    uint64_t now=Second;
    std::deque<std::pair<bool,uint64_t>> waiting;
    unsigned sysmem=0, gmem=0;                           // how the last pictures went
    explicit Player(unsigned flight):flight(flight) {}
    void play(unsigned pictures,uint64_t inSysmem,uint64_t inGmem,uint64_t vertices=12834816,bool worth=true) {
        sysmem=gmem=0;
        for (unsigned i=0;i<pictures;i++) {
            now+=8*Ms;
            const bool s=trial.use_sysmem(worth,vertices,now);
            ++(s ? sysmem:gmem);
            waiting.push_back({s,s ? inSysmem:inGmem});
            while (waiting.size()>flight) {
                trial.took(waiting.front().first,waiting.front().second,now);
                waiting.pop_front();
            }
        }
    }
};
}

int main() {
    for (unsigned flight=0;flight<4;flight++) {
        // The shadows of the test scene, in us: found within twenty pictures, and from then on one in ten seconds or fewer looks back.
        Player p(flight);
        p.play(20,1326,2481);
        p.play(1200,1326,2481);
        assert(p.gmem<=1);

        // A pass that SYSMEM makes 4.7 times as long: tries after 0, 10, 30, 70, 150, 310, 630 s, then every 320 s. Three in
        // a minute, 16 in an hour.
        Player q(flight);
        q.play(60*125,7777,1647);
        assert(q.sysmem>=1 && q.sysmem<=3);
        q.play(3540*125,7777,1647);
        assert(q.sysmem<=13);

        // Another scene in the same images: not one picture more the slow way than it takes to find out, in both directions, and no rest from before.
        p.play(20,7777,1647,6000000);
        p.play(500,7777,1647,6000000);
        assert(p.sysmem==0);
        q.play(20,1326,2481,2000000);
        q.play(500,1326,2481,2000000);
        assert(q.gmem==0);

        // The same number of vertices, but seen from where SYSMEM is the slower one, by less than what ends it at once: a look back finds it.
        Player r(flight);
        r.play(20,1326,2481);
        r.play(1300,1700,1400);
        r.play(125,1700,1400);
        assert(r.sysmem<=1);

        // Hardly any difference is none.
        Player s(flight);
        s.play(20000,1000,1050);
        assert(s.sysmem<=5);

        // Not worth a try: never.
        Player t(flight);
        t.play(5000,1326,2481,12834816,false);
        assert(t.sysmem==0);
    }

    // A try whose picture never ran does not stop the next one, and there is no second while it is waited for.
    tu_sysmem_trial lost;
    assert(!lost.use_sysmem(true,90000,Second));
    lost.took(false,2481,Second);
    assert(lost.use_sysmem(true,90000,2*Second));
    assert(!lost.use_sysmem(true,90000,2*Second+500*Ms));
    assert(lost.use_sysmem(true,90000,3*Second+Ms));

    // A try of the scene before says nothing of this one.
    tu_sysmem_trial old;
    old.use_sysmem(true,90000,Second);
    old.took(false,1647,Second);
    assert(old.use_sysmem(true,90000,Second+8*Ms));
    assert(!old.use_sysmem(true,900000,Second+16*Ms));
    old.took(true,7777,Second+24*Ms);
    old.took(false,2481,Second+32*Ms);
    assert(old.use_sysmem(true,900000,Second+40*Ms));
}
