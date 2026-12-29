// SPDX-License-Identifier: MIT
// The Surface's GPU under TurnipMetal's kernel core (yzddmr6/TurnipMetal, kernel/) and the four command rings of its hardware driver
// (yzddmr6/onepluspad-2pro-macos, drivers/soc/gpu/Sm8750Gpu/adreno830): what the Surface's own driver calls, and what it has to
// do for them. Nothing of either project is included here, so that drivers/gpu/GpuTrial.h and its host test need none of it.
//
// The Surface's driver powers the GPU, starts the GMU and surveys the SMMU as it always did (GpuTrial.h, measured on the device).
// Where it would start the command processor on its one ring, start() takes over:
//
//   Tables     the GPU's SMMU context walks the core's page tables; the microcode, four rings, their records and what goes with
//              them are mapped at upstream's addresses (hardware/0001 has the Surface's sizes)
//   Hardware   Bus::prepare: what the Surface's driver has always written before its ring (GBIF, GMEM range, caches), the groups
//              of registers a general client needs (GpuNative.h), and what Linux writes for a switch of rings (a8xx_hw_init)
//   Ring       ring 0 in the CP's registers
//   List       the registers the CP puts back after a switch, as Linux's a8xx_patch_pwrup_reglist lists them for this GPU
//   Engine     the microcode started, CP_ME_INIT, which is told where that list is
//   Normal     Bus::normal: out of the mode the CP comes up in, as the Surface's driver leaves it
//   Checks     a fill and a copy, one after the other in the states of RingChecks.h: the first two here, the others behind Switching
//   List       a second time (value 1): what the registers hold out of that mode
//   Switching  a8xx_preempt_start: the CP may leave a ring from here on. If it does not draw behind a switch, it stays on ring 0
//   Discard    the SMMU loses what is written to pages without memory
//   Clock      the GPU's counter at an instant of the CPU's
//   Core       GpuDevice starts; programs may open it
//
// On the Surface (27.3-0.0.19, measured) the CP puts none of the list back: a switch leaves 41 registers of the 3D pipes at 0 (GRAS, PC, VFD,
// VPC, RB and three of SP_HLSQ; not those of UCHE, TPL1, RBBM and the CP), RB_GC_GMEM_PROTECT among them, and all that is drawn becomes 0.
// Written back by the CPU, they are right again. It makes no difference whether the list is there when CP_ME_INIT runs. Why is not known;
// so the CP stays on ring 0, and there the 360 cases of upstream's conformance program passed but for two of sparse textures.
//
// Not run on the Surface: CP_APRIV_CNTL before the CP starts (after it, rc7 reset the machine).
#pragma once
#include "RingChecks.h"
#include <stddef.h>
#include <stdint.h>

namespace turnip {
struct Bus {
    void *cookie;
    uint32_t (*rd)(void *,uint32_t reg);                    // a register of the GPU or its GMU, counted in words
    void (*wr)(void *,uint32_t reg,uint32_t value);
    uint32_t (*mmu)(void *,uint32_t at);                    // the GPU's SMMU, in bytes
    void (*mmuPut)(void *,uint32_t at,uint32_t value);
    void (*mmuWide)(void *,uint32_t at,uint64_t value);     // one store of 64 bits
    void (*delay)(void *,uint32_t us);
    bool (*prepare)(void *,bool privileged);
    bool (*normal)(void *);
    bool (*healthy)(void *);                                // neither the GMU nor an SMMU context reports anything
    void (*step)(void *,uint32_t step,uint64_t value);      // a step begins; returns once that is on the disk
    void (*log)(void *,const char *line);                   // what the core has to say, a line at a time: from any thread
};

struct Setup {
    Bus bus;
    uint32_t id0,id1,id2;               // the SMMU's, as surveyed
    uint32_t contexts;                  // where its context banks begin, in bytes
    uint32_t bank,asid;                 // the GPU's bank and its ASID, as the Surface's driver has them
    uint32_t slot,lpacSlot;             // the stream slots that already route streams 0 and 1 to that bank
    const void *sqe,*aqe;               // the microcode without its first word
    uint32_t sqeBytes,aqeBytes;
    bool privileged;                    // CP_APRIV_CNTL before the CP starts, as Linux and upstream have it
    uint32_t chip,gmemBytes,highestBankBit,swizzle,ubwc,macrotile,cores;
    uint32_t compressor;                // RB_CMP_NC_MODE_CNTL as Bus::prepare wrote it: it reads back without bit 17
    uint32_t caches;                    // RB_CCU_CACHE_CNTL as the Surface's driver has it in its own commands
    uint64_t gmemBase,trapBase;
    uint64_t budget,reserve;            // bytes programs may have; of these, what only the render server may take
    void *service;                      // the IOService programs open
};

enum Step : uint32_t {Idle,Tables,Microcode,Hardware,Attach,Ring,Engine,Init,Normal,List,Switching,Clock,Core,Running,Stopped,Checks,Discard};

struct Lost {uint32_t at,from,to;};       // a register, with its pipe from bit 16 on

struct Report {
    uint32_t step;                      // the last one begun
    uint32_t status;                    // 0, or the IOReturn it ended with
    uint32_t detail,value;              // where in the step, and what was read there
    uint32_t tablesStep,streams,outputBits,mismatch;
    uint64_t ttbr0;
    uint32_t listBytes,pairs,triplets;
    uint64_t gpuClock,cpuClock;
    uint32_t checked;                   // so many of them, in the order they ran
    Check checks[CheckMost];
    uint32_t blind;                     // registers that could not be read for the first list, which is empty then
    uint32_t differs;                   // registers that read something else for the second
    uint32_t lost;                      // registers of the list that the switches left with another value, and the first of them
    Lost losses[64];
    uint32_t lock[4];                   // the list's first words behind the switches: the CP's lock, and the three lengths
    uint32_t alone;                     // the CP stays on ring 0
    uint32_t loses;                     // 1: writes to pages without memory are lost; 0: each is a page fault
};

// Once. 0, or the IOReturn of the step in report.step.
uint32_t start(const Setup &,Report &);
// From the service thread, about every millisecond while there is work and more rarely without. Stands in for the interrupts the
// Surface's driver does not take: jobs that ended, a switch of rings that is done. false: the rings failed, and the device is lost.
bool round();
// A page fault of the GPU's context, already recorded and cleared by the caller.
void faulted(uint64_t address);
// Jobs on the rings that have not ended.
uint32_t pending();
// What the core says of itself, for the journal: the length written.
size_t describe(char *out,size_t size);
// Every program is refused, and when this returns no register is touched any more and nothing of Bus is called: the caller may
// take the GPU's power, and may go away. There is no way back in this start.
void stop();
bool running();
// For the display, before it reads an IOSurface: waits until the GPU has written it, of what was submitted by now, at most NS. false: it
// has not. At once where this start does not run.
bool drawn(const void *surface,uint64_t ns);
// 27.3-0.0.21. The two pictures that the display shows by itself, one behind the other from PHYSICAL on, and the GPU's copy of a frame to
// one of them. After start(), from one thread at a time. 0, or an IOReturn: then frames are not copied here.
// What the governor of the GPU's clock wants to know (GpuScale.h): how long the GPU has worked since the start, counted from a submission
// to the look that finds it done, and how many jobs have ended. Both wrap. SERVED: WindowServer has the GPU open.
struct Load {uint32_t busyUs,jobs;bool served;};
Load load();
// Who has the GPU at this moment, in one line of at most SIZE characters: for the journal, when a frame takes long.
size_t busyWith(char *out,size_t size);
uint32_t showOpen(uint64_t physical,uint32_t width,uint32_t height,uint32_t row);
// The frame whose first pixel is at OFFSET of MEMORY, an IOSurface's (IOSurface::getMemoryDescriptor), to picture 1 or 2, behind all that
// draws it and before anything drawn to it later. One at a time. The answers are NativeGate's (MetalBridge.h): taken, not this surface, the
// GPU is lost, not now.
enum ShowCode : uint32_t {ShowTaken=0,ShowRefused=1,ShowLost=3,ShowBusy=4};
uint32_t show(void *memory,uint64_t offset,uint32_t picture);
// Of the last one: 1 it is there, 0 not yet, -1 it never will be.
int shown();
// A program opens the GPU: what the accelerator, which IOKit asks, hands to the GPU's service ("SurfaceTurnipClient"). `type`
// decides what for (gpu_abi.h). kIOReturnNotReady unless this start runs.
struct Open {void *provider,*task,*security;uint32_t type;void *properties;void **handler;};
#ifdef KERNEL
int client(const Open &);
#endif
}
