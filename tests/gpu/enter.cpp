// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// A ring gets another program while somebody looks after the rings (drivers/gpu/turnip/hardware/0007: enter() takes no lock). What the newcomer has
// had of the GPU must never be lost to the sum that the look was just working on. Built and run by drivers/gpu/turnip/build.py rings.
#include "GpuRig.h"
#include <atomic>
#include <thread>

int main()
{
    Rig rig;
    Client app(rig);
    const auto q=app.queue();
    for(int i=0;i<3;++i)app.submit(q.handle,{{app.ib(1)}});
    for(rig.settle();rig.onRing()>1;)if(rig.step())rig.interrupt();
    const unsigned ring=rig.rings.current();
    CHECK(ring!=GpuRings::Desktop && rig.onRing(ring)==1);          // a program's ring, and work on it: each look adds to its time

    constexpr uint64_t Step=UINT64_C(1000000000000);                // far more than all looks between two newcomers can add
    std::atomic<bool> over=false;
    std::atomic<uint64_t> looked=0;
    std::thread looks([&] {while(!over) {rig.rings.look();++looked;}});
    uint32_t dice=7;
    for(uint64_t i=1;i<=200000;++i) {
        /* A whole look since the last newcomer, or there is nothing that could be added; and then at any moment of the next one. */
        for(const uint64_t seen=looked;looked<seen+2;) {}
        dice=dice*1664525+1013904223;
        for(volatile uint32_t wait=dice>>24;wait;)wait=wait-1;
        const uint64_t had=i*Step;
        rig.rings.enter(ring,had);
        for(int k=0;k<4;++k) {
            const uint64_t used=rig.rings.used(ring);
            CHECK(used>=had && used-had<Step/2);
        }
    }
    over=true;
    looks.join();
    // And it is still counted for.
    const uint64_t before=rig.rings.used(ring);
    for(int i=0;i<5;++i)rig.rings.look();
    CHECK(rig.rings.used(ring)>before);
    rig.run();
    CHECK(!rig.onRing());
    if(!failures)std::printf("a ring changes hands while it is looked after: ok\n");
    return failures!=0;
}
