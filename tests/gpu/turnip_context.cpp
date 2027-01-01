// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The GPU's own address space as drivers/gpu/turnip/hardware lays it out for the Surface's X2-85: the hardware driver's
// NativeAdrenoGpuContext brings it up on TurnipMetal's stand-ins for the kernel (tests/kernel) and on an SMMU that takes
// every write, and the tables it made are walked here.
//
// The model that upstream's kernel cases run on (adreno830/tests/GpuMachine.h) maps the rings itself and never maps a
// record, so nothing else looks at where hardware/series put the records and how much the microcode gets.
// Built and run by drivers/gpu/turnip/build.py rings.
#include "GpuRig.h"                 // TurnipMetal's stand-ins for the kernel, IOSurface included; its Rig is not used here
#include "A830Regs.h"
#include "NativeAdrenoGpuContext.h"

namespace {
// What the Surface has, from this repository: drivers/gpu/GpuRegisters.h (GMEM as measured) and drivers/gpu/firmware.py.
constexpr uint64_t gmemBytes=3*5376*1024,sqeFile=119828,aqeFile=31940;
constexpr uint64_t recordBytes=17712*1024;      // Linux a8xx_catalog.c, chip 0x44060000
constexpr uint64_t page=Page;

struct Smmu : GpuModel {
    enum : uint64_t {Cb=0x20000};
    ArmSmmu4KIo io{};
    NativeAdrenoSmmuProgrammer programmer{};
    static Smmu *self(void *c) {return static_cast<Smmu *>(c);}
    Smmu()
    {
        io={this,0x40000,
            [](void *,size_t,uint32_t *value) {*value=0;return 0;},nullptr,
            [](void *c,size_t,uint32_t) {self(c)->tlb_.clear();return 0;},
            [](void *c,size_t,uint64_t value) {self(c)->flushPage((value<<12)&((UINT64_C(1)<<49)-1));return 0;},
            [](void *) {return 0;}};
        programmer={this,&io,A830_SMMU_IDR0_S1TS|A830_SMMU_IDR0_SMS,0,A830_SMMU_IDR2_SM8750,
            [](void *,unsigned,const ArmSmmu4KStream *) {return kIOReturnSuccess;},
            [](void *c,unsigned,const ArmSmmu4KContextImage *image,uint64_t,NativeAdrenoSmmuProgramReport *report) {
                self(c)->root_=image->ttbr0&((UINT64_C(1)<<48)-1)&~UINT64_C(4095);
                report->context_offset=Cb;report->want=*image;
                return kIOReturnSuccess;},
            [](void *,unsigned,const ArmSmmu4KStream *) {return kIOReturnSuccess;},
            [](void *,unsigned,const ArmSmmu4KStream *,size_t) {return kIOReturnSuccess;},
            [](void *,unsigned,const ArmSmmu4KStream *,size_t) {return kIOReturnSuccess;},
            [](void *,unsigned) {return kIOReturnSuccess;},
            [](void *c,unsigned,uint64_t physical) {return self(c)->discard(physical);}};
    }
};

struct Want {unsigned buffer;uint64_t iova,bytes;bool written;};
}

int main()
{
    static Smmu smmu;
    static NativeAdrenoGpuContext context;
    NativeAdrenoGmuContextReport report{};
    CHECK(!context.bringUp({&smmu.programmer,0,1,0,3,0,1,false},&report) && report.step==NativeAdrenoGpuContext::Ready && report.streams==2);
    NativeAdrenoGpuBuffer buffers[GpuBufferCount]{};
    CHECK(!context.buffers(buffers));

    // The microcode of the Surface's GPU fits, without its first dword and in whole pages.
    CHECK(GpuSqeBytes>=sqeFile-4 && GpuSqeBytes-(sqeFile-4)<page && GpuAqeBytes>=aqeFile-4 && GpuAqeBytes-(aqeFile-4)<page);

    std::vector<Want> wanted={{GpuBufferSqe,0x100000,GpuSqeBytes,false},{GpuBufferAqe,0x180000,GpuAqeBytes,false},
        {GpuBufferPwrup,0x301000,page,true},{GpuBufferScratch,0x302000,page,true},{GpuBufferSmmuInfo,0x304000,page,false},
        {GpuBufferPostamble,0x305000,page,false}};
    for(unsigned ring=0;ring<GpuRings::Count;++ring) {
        wanted.push_back({GpuBufferRing+ring,0x200000+ring*UINT64_C(0x8000),0x8000,false});
        wanted.push_back({GpuBufferMemptrs+ring,0x310000+ring*page,page,true});
        wanted.push_back({GpuBufferRecord+ring,0x10000000+ring*UINT64_C(0x1200000),recordBytes,true});
    }
    CHECK(wanted.size()==GpuBufferCount);
    // Each buffer is where it is said to be, all of it is mapped, and the GPU may write only what it has to.
    for(const Want &w:wanted) {
        const NativeAdrenoGpuBuffer &b=buffers[w.buffer];
        CHECK(b.iova==w.iova && b.bytes==w.bytes && b.cpu);
        for(uint64_t at=0;at<w.bytes;at+=page) {
            if(!smmu.reach(w.iova+at) || bool(smmu.reach(w.iova+at,true))!=w.written) {
                std::printf("buffer %u at %#llx: page %#llx\n",w.buffer,static_cast<unsigned long long>(w.iova),static_cast<unsigned long long>(at));
                ++failures;
                break;
            }
        }
        // Nothing of one is in another.
        for(const Want &other:wanted)CHECK(&other==&w || other.iova>=w.iova+w.bytes || w.iova>=other.iova+other.bytes);
        // Behind it comes a page of nothing, so that running off its end faults.
        CHECK(w.buffer==GpuBufferRing+0 || w.buffer==GpuBufferRing+1 || w.buffer==GpuBufferRing+2 ||
              w.buffer==GpuBufferMemptrs+0 || w.buffer==GpuBufferMemptrs+1 || w.buffer==GpuBufferMemptrs+2 ||
              w.buffer==GpuBufferPwrup || w.buffer==GpuBufferSmmuInfo || !smmu.reach(w.iova+w.bytes));
    }

    // The records are past the GMEM, and between the GMEM's start and the records nothing can be had: that is kept free.
    CHECK(GpuRecordIova>=GpuGmemIova+gmemBytes && A830_PREEMPT_RECORD_BYTES==recordBytes);
    for(uint64_t at=GpuGmemIova;at<GpuRecordIova;at+=0x400000)CHECK(!smmu.reach(at));
    GpuRange inside;
    CHECK(context.space().reserveAt(&inside,GpuGmemIova,page) && context.space().reserveAt(&inside,GpuRecordIova-page,page) &&
          context.space().reserveAt(&inside,GpuRecordIova+page,page));
    // What reads address 0 gets zeros and cannot write there.
    CHECK(smmu.reach(0) && !smmu.reach(0,true) && smmu.reach(GpuNullBytes-page)==smmu.reach(0));
    // The clients' addresses begin where upstream's do, behind the last record.
    GpuRange client;
    CHECK(!context.space().reserve(&client,0x100000) && client.iova==GpuPoolStart &&
          GpuRecordIova+GpuRings::Count*uint64_t(GpuRecordStride)<=GpuPoolStart);
    context.space().release(&client);

    std::printf(failures?"turnip context: FAILED\n":"turnip context: ok\n");
    HostShutdown();
    return failures!=0;
}
