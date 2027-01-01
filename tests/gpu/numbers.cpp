// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// A ring is asked for its last finished job only while there is one that it has not told of (drivers/gpu/turnip/hardware/0008). Here the interrupt comes
// before the number, the number comes without an interrupt, other rings have something to say meanwhile, and the GPU is started anew in between: no
// job's end may be missed, and none may be seen before its time. Built and run by drivers/gpu/turnip/build.py rings.
#include "GpuRig.h"
#include <thread>

int main()
{
    Rig rig;
    Client one(rig,"one"),two(rig,"two",false,101),desktop(rig,"desktop",true,102);
    Client *const all[]={&one,&two,&desktop};
    GpuQueueCreated queues[3];
    for(int i=0;i<3;++i)queues[i]=all[i]->queue();
    const GpuIb ibs[]={one.ib(1),two.ib(2),desktop.ib(3)};
    uint64_t last[3]={};
    const auto said=[&](int i) {return all[i]->slot(queues[i].value_slot);};

    uint32_t dice=3;
    const auto roll=[&](uint32_t n) {dice=dice*1664525+1013904223;return (dice>>16)%n;};
    for(int round=0;round<3000;++round) {
        for(uint32_t k=1+roll(3);k;--k) {const int i=int(roll(3));last[i]=all[i]->submit(queues[i].handle,{{ibs[i]}});}
        rig.settle();
        while(rig.onRing()) {
            uint64_t before[3];
            for(int i=0;i<3;++i)before[i]=said(i);
            /* The interrupt, and nothing behind it yet: whoever looks now sees what was there before. */
            for(uint32_t k=roll(4);k;--k) {rig.device.completed();rig.device.retired();}
            for(int i=0;i<3;++i)CHECK(said(i)==before[i]);
            const uint32_t left=rig.onRing();
            if(!rig.step()) {rig.rings.look();rig.settle();continue;}
            CHECK(rig.onRing()==left-1);                 /* seen at once, whoever asks */
            /* Its number is there now, and no interrupt comes any more: the next look by anybody has to find it. */
            rig.device.retired();
            rig.settle();
            uint64_t more=0;
            for(int i=0;i<3;++i)more+=said(i)-before[i];
            CHECK(more>=1);
        }
        for(int i=0;i<3;++i)CHECK(said(i)==last[i]);
        if(round%500==499) {                             /* hung, and started anew: the numbers go on. Three times the same one, and its work is refused */
            const int i=round/500%3;
            last[i]=all[i]->submit(queues[i].handle,{{ibs[i]}});
            rig.settle();
            uint32_t given[GpuRings::Count],now[GpuRings::Count];
            for(unsigned ring=0;ring<GpuRings::Count;++ring)given[ring]=rig.rings[ring].lastSubmitted();
            rig.device.halt(true);rig.wipe();
            uint32_t replayed=0;
            rig.device.rewind(true,&replayed);
            rig.restart();
            /* No number is given out twice: what a ring has told before is never taken for the end of a later job. */
            for(unsigned ring=0;ring<GpuRings::Count;++ring) {
                now[ring]=rig.rings[ring].lastSubmitted();
                CHECK(now[ring]==given[ring] && rig.rings[ring].completed()==given[ring]);
            }
            rig.device.halt(false);rig.device.retired();rig.settle();
            rig.run();
            CHECK(!rig.onRing());
            const uint64_t after=all[i]->submit(queues[i].handle,{{ibs[i]}});
            last[i]=after;
            rig.run();
            bool further=false;
            for(unsigned ring=0;ring<GpuRings::Count;++ring) {CHECK(int32_t(rig.rings[ring].lastSubmitted()-given[ring])>=0);further|=rig.rings[ring].lastSubmitted()!=given[ring];}
            CHECK(further);
            rig.device.retired();rig.settle();
            CHECK(said(i)==last[i]);
        }
    }

    /* Somebody waits, the interrupt comes too early and not again. */
    for(int i=0;i<20;++i) {
        const uint64_t value=two.submit(queues[1].handle,{{ibs[1]}});
        rig.settle();
        IOReturn how=kIOReturnIOError;
        std::thread waits([&] {how=two.wait({{queues[1].handle,value}},GpuNow()+UINT64_C(30000000000));});
        rig.device.completed();
        while(!rig.step())rig.rings.look();
        waits.join();
        CHECK(how==kIOReturnSuccess && two.slot(queues[1].value_slot)==value);
    }
    if(!failures)std::printf("no end is missed when its number comes late: ok\n");
    return failures!=0;
}
