// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// What a submission costs, by place (drivers/gpu/turnip/patches/0025, GpuPrice.h): nothing is counted while it is off, a wait is told from a hold, each
// change of the CPU is put where it belongs, and the text stays within its room. Built and run by drivers/gpu/turnip/build.py rings.
#undef NDEBUG
#include "GpuRig.h"                 // TurnipMetal's stand-ins for the kernel; its Rig is not used here
#include "GpuPrice.h"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

static std::string text(size_t room=3072)
{
    std::string all(room+8,'#');
    const size_t used=gpuPrice.tell(all.data(),room);
    assert(used<room && !all[used] && strlen(all.c_str())==used && all.substr(room)=="########");
    return all.substr(0,used);
}
static void rest(int ms) {std::this_thread::sleep_for(std::chrono::milliseconds(ms));}
// The stand-in's clock goes on by 100 us at the most from one look to the next (HostSched.cpp): a rest is that, and what does not wait is far less.
static bool rested(uint64_t ticks) {return GpuAbsToNs(ticks)>=90000;}

int main()
{
    static GpuMutex lock;
    lock.init();
    const auto all=[] {
        uint64_t n=0;
        for(const auto &s:gpuPrice.locks)n+=s.count;
        for(const auto &s:gpuPrice.steps)n+=s.count;
        for(const auto &s:gpuPrice.ways)n+=s.count;
        return n+gpuPrice.jobs;
    };
    const auto once=[] {
        {GpuPriced held(lock,GpuPrice::RingsGive);}
        {GpuPriced held(lock,GpuPrice::DeviceSubmit);}
        {const GpuTimed time(GpuPrice::Answer);}
        gpuPrice.job();gpuPrice.interrupt();
    };
    once();
    assert(!all() && text().find("on=0 ")==0);
    gpuPrice.turn(true);
    assert(!all() && gpuPrice.clock);

    // One waits while the other holds, and then holds it itself.
    std::thread other;
    {
        GpuPriced held(lock,GpuPrice::DeviceDrive);
        other=std::thread([] {GpuPriced held(lock,GpuPrice::DeviceSubmit);rest(10);});
        rest(20);
    }
    other.join();
    const auto &submit=gpuPrice.locks[GpuPrice::DeviceSubmit],&drive=gpuPrice.locks[GpuPrice::DeviceDrive];
    assert(submit.count==1 && rested(submit.wait) && rested(submit.held) && drive.count==1 && !rested(drive.wait) && rested(drive.held));
    assert(!gpuPrice.ways[0].count);                    // only the rings' lock is followed from CPU to CPU

    // Two from the same CPU, one from its neighbour, one from the other six, and back again.
    for(unsigned cpu:{2u,2u,5u,6u,11u,0u}) {HostCpu=cpu;GpuPriced held(lock,GpuPrice::RingsEnter);}
    assert(gpuPrice.ways[GpuPrice::Same].count==2 && gpuPrice.ways[GpuPrice::Near].count==2 && gpuPrice.ways[GpuPrice::Far].count==2);
    HostCpu=7;once();
    {const GpuTimed time(GpuPrice::Answer);rest(5);}
    assert(gpuPrice.jobs==1 && gpuPrice.submits[7]==1 && gpuPrice.interrupts[7]==1 && gpuPrice.steps[GpuPrice::Answer].count==2 && rested(gpuPrice.steps[GpuPrice::Answer].held));

    const std::string said=text();
    for(const char *line:{"on=1 ","jobs=1\n","rings: enter ","n=6 ","device: submit ","the GMU is asked whether it came","submissions by CPU: 0 0 0 0 0 0 0 1 0 0 0 0\n"})
        assert(said.find(line)!=std::string::npos);
    assert(said.find("rings: look in the handler")==std::string::npos);      // nobody was there
    for(size_t room:{size_t(1),size_t(2),size_t(40),size_t(333)})text(room);

    gpuPrice.turn(false);
    const uint64_t before=all();
    once();
    assert(all()==before && text().find("on=0 ")==0 && text().find("n=6 ")!=std::string::npos);
    gpuPrice.turn(true);
    assert(!all());
    puts("what a submission costs, by place: ok");
}
