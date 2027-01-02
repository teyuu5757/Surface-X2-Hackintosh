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
//              of registers a general client needs (GpuRegisters.h), and what Linux writes for a switch of rings (a8xx_hw_init)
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
// Up to 27.3-0.2.8 the CP put none of the list back (measured in 27.3-0.0.19): a switch left 41 registers of the 3D pipes at 0 (GRAS, PC, VFD,
// VPC, RB and three of SP_HLSQ; not those of UCHE, TPL1, RBBM and the CP), RB_GC_GMEM_PROTECT among them, and all that is drawn becomes 0.
// The cause is in the CP's microcode, whose instructions microcode.c runs on a Mac with this start's own packet and list: CP_ME_INIT is passed
// over unless the ring's packets have privilege (CP_APRIV_CNTL, RBPRIVLEVEL), so the CP never hears where the list is. Linux and upstream write
// that register before the CP starts; here it was left as it resets. Setup::privilege says how much of it is written. If a switch still
// loses registers, the CP stays on ring 0 as before, where the 360 cases of upstream's conformance program passed but for two.
//
// Not run on the Surface: AllPrivilege (written to a CP that ran already, it reset the machine in rc7).
#pragma once
#include "RingChecks.h"
#include <stddef.h>
#include <stdint.h>

namespace turnip {
// How much of CP_APRIV_CNTL is written before the CP starts: nothing; the ring's own packets alone; all that Linux and upstream have, with
// which the CP's buffers are mapped for privileged access only.
enum Privilege : uint32_t {NoPrivilege,RingPrivilege,AllPrivilege};

struct Bus {
    void *cookie;
    uint32_t (*rd)(void *,uint32_t reg);                    // a register of the GPU or its GMU, counted in words
    void (*wr)(void *,uint32_t reg,uint32_t value);
    uint32_t (*mmu)(void *,uint32_t at);                    // the GPU's SMMU, in bytes
    void (*mmuPut)(void *,uint32_t at,uint32_t value);
    void (*mmuWide)(void *,uint32_t at,uint64_t value);     // one store of 64 bits
    void (*delay)(void *,uint32_t us);
    bool (*prepare)(void *,uint32_t privilege);
    bool (*normal)(void *);
    bool (*healthy)(void *);                                // neither the GMU nor an SMMU context reports anything
    void (*step)(void *,uint32_t step,uint64_t value);      // a step begins; returns once that is on the disk
    void (*log)(void *,const char *line);                   // what the core has to say, a line at a time: from any thread
    // The GPU's interrupt line, for heed(). LISTEN: from now on HANDLER is called with CONTEXT whenever the GPU raises it; asked once, and false:
    // there is no such line. SILENCE: from now on it is not called, whatever the GPU does; from any context, the handler's too. Both may be null.
    bool (*listen)(void *,void (*handler)(void *),void *context);
    void (*silence)(void *);
    // 27.3-1.1.12, where the GPU may switch itself off (../GpuOff.h). Before any register of it is touched: HOLD from the service's thread, which may wait, and LET afterwards; ALIVE from the
    // interrupt's handler, which may not. False or 0: nothing of it may be touched now; 2: DONE has to follow. All four may be null, and then it is always on.
    bool (*hold)(void *);
    void (*let)(void *);
    uint32_t (*alive)(void *);
    void (*done)(void *);
    // A job has found it off: how long until it took the job, and how long it had had none before, in microseconds. LEFT, LIT: when it was first seen that the GMU had left its rest, and that GX had
    // power; US if neither was before. On the thread that hands the job in, with the rings locked. May be null.
    void (*woke)(void *,uint32_t us,uint32_t rested,uint32_t left,uint32_t lit);
};

struct Setup {
    Bus bus;
    uint32_t id0,id1,id2;               // the SMMU's, as surveyed
    uint32_t contexts;                  // where its context banks begin, in bytes
    uint32_t bank,asid;                 // the GPU's bank and its ASID, as the Surface's driver has them
    uint32_t slot,lpacSlot;             // the stream slots that already route streams 0 and 1 to that bank
    const void *sqe,*aqe;               // the microcode without its first word
    uint32_t sqeBytes,aqeBytes;
    Privilege privilege;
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
    uint32_t lock[4];                   // the list's first words behind the switches: the CP's lock, and the three lengths. The third is 1 once
                                        // the CP has read the list
    // What the microcode had of its own as it left ring 0 for the first time, from that ring's record: which levels of commands have privilege
    // (bit 0 the ring's), and the list's address and mode as it took them from CP_ME_INIT, 0 if it did not.
    uint32_t level,kept[3];
    uint32_t alone;                     // the CP stays on ring 0
    uint32_t loses;                     // 1: writes to pages without memory are lost; 0: each is a page fault
};

// Once. 0, or the IOReturn of the step in report.step.
uint32_t start(const Setup &,Report &);
// From the service thread, about every millisecond while there is work and more rarely without, or if the interrupt is relied on. Stands in for
// it: jobs that ended, a switch of rings that is done. false: the GPU does not go on (hang), and either halt() and revive() follow, or stop().
bool round();
// 27.3-1.0.12. The service thread's rest between two calls of round(), MS at most. A job of a program that has had none for RestNs ends it, and
// lifted() is true once then: its work would find the GPU's clock at the lowest step (GpuScale.h, lifts). The desktop's own jobs do neither.
constexpr uint64_t RestNs=150000000;
// A GPU that was off and has not taken a job after this long is put on by the service's thread.
constexpr uint64_t SlowWakeNs=1000000;
void rest(uint32_t ms);
bool lifted();
bool calling();                         // the same, but it stays true
// How long ago, in microseconds, the last job was handed in that called for the clock.
uint32_t sinceLift();
uint32_t lifts();                   // how often, since the start
// 27.3-1.1.7, for GpuEase.h. hurry(): ends the rest the same way, from another thread of the driver's. alone(): microseconds since a program last gave the GPU a job.
void hurry();
uint32_t alone();
// 27.3-1.1.12: how often a write for a new job found the GPU off, and how long it took until one was taken, in microseconds: in all and at the most.
struct Wakes {uint32_t count,sum,most;};
// Behind a RingFailed: what it was. BY: 1 to 6 as in NativeAdrenoRingTrouble (NativeAdrenoRing.h; 4: a write that the GPU did not take), 7 the scheduler was refused, 0 nothing is known. US: how long
// the write had been tried.
struct Trouble {uint32_t by,ring,reg,value,us;};
Trouble trouble();
// The GPU is put to sleep as a whole (../GpuTrial.h, napLook). DOZE: nobody gives it a job from now on; false: somebody is at it, and nothing has changed. Who has a job for it waits. Then
// halt(), and QUIET() for as long as it may: it rests for MS at most, and is true while nobody waits. To come back, revive(), which lets everybody go on; or stop(). Doze.h has all of it.
bool doze();
bool quiet(uint32_t ms);
Wakes wakes();
// 27.3-0.8.2. Why round() was false: a register did not take a write of the driver's; a switch of rings has taken five seconds, for a program's work
// does not make room; the command processor stood still for as long with nothing busy behind it.
enum Hang : uint32_t {NoHang,RingFailed,Overdue,StoodStill};
Hang hang();
// A recovery, in the order of upstream's (adreno830/A830Recovery.cpp of onepluspad-2pro-macos): halt(); the Surface's driver takes the power of all
// of the GPU but its SMMU, brings the GMU and the GPU up as in the start, and revive() starts the command processor. The programs keep their
// memory and their queues: between the two their jobs wait, and changes of the page tables go on.
//
// Behind halt() no register of the GPU's is touched and its interrupt is off. POWERED: they can still be touched.
void halt(bool powered);
// BLAME: the job that the GPU stood in can be at fault, so it is skipped, and with it the rest of its queue; its program is told so. All others run
// again from their beginning. 0, or as start(): then only stop() is left. After three hangs within a minute a program gets no more of the GPU.
struct Given {uint32_t skipped,again;};
uint32_t revive(bool blame,Report &,Given &);
// Whether the GPU may switch itself off between two jobs (../GpuOff.h). Before revive(), which begins with it; the jobs then tell both halves of the
// CP where their ring's record is (hardware/0011).
void rests(bool on);
// How long nobody asks for a GPU that has dropped a write because it was off, in microseconds; 0: all the time until it is there (hardware/0012). Any thread.
void naps(uint32_t us);
// The interrupt that the GPU raises at the end of each job and of each switch of rings. The Surface's driver never took it: it looks every
// millisecond while there is work and every 4 without, and a program that waits looks every millisecond. With four rings a job that waits for
// another program's, as WindowServer's do for what a program has drawn, only starts when that look has come.
//
// HeedNot is how every start begins. Listen: the interrupt is taken, but only its time is noted, and all goes on by looking: so the journal shows
// how late the looks are. Rely: jobs go on by the interrupt. The service thread still looks, for one that gets lost; if some do, or if the line
// stays raised whatever is done, it is given up and all is as before (fault).
enum Heed : uint32_t {HeedNot,Listen,Rely};
enum HeedFault : uint32_t {HeedFine,NoLine,NotTaken,Storm,LostSome};       // no such line, the mask did not take, raised without end, missing
struct Late {                           // from the interrupt to the moment the end is noticed, in microseconds
    static constexpr uint32_t steps[6]={50,200,500,1000,2000,4000};
    uint32_t count,sum,most,in[7];      // IN: below each of STEPS, and more
};
struct Heard {
    uint32_t heed,fault;
    uint32_t calls,ends,moves,empty;    // of the handler; with a job's end; with a switch; with neither, or one that stayed
    uint32_t lost;                      // ends without an interrupt
    Late late[2];                       // while listening, and while relying
};
// From the service thread. 0, or an IOReturn: then it is HeedNot.
uint32_t heed(Heed);
Heard heard();
// A page fault of the GPU's context, already recorded and cleared by the caller.
void faulted(uint64_t address);
// Jobs on the rings that have not ended.
uint32_t pending();
// What a submission costs the processor, by place (patches/0025, GpuPrice.h). Switched on it begins anew; any thread. price(text,room) returns the bytes.
void price(bool on);
size_t price(char *text,size_t room);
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
// How often the CP has gone from one ring to another since the start.
uint32_t switched();
// Who has the GPU at this moment, in one line of at most SIZE characters: for the journal, when a frame takes long.
size_t busyWith(char *out,size_t size);
uint32_t showOpen(uint64_t physical,uint32_t width,uint32_t height,uint32_t row);
// The frame whose first pixel is at OFFSET of MEMORY, an IOSurface's (IOSurface::getMemoryDescriptor), to picture 1 or 2, behind all that
// draws it and before anything drawn to it later. One at a time. The answers are FrameGate's (Broker.h): taken, not this surface, the
// GPU is lost, not now.
enum ShowCode : uint32_t {ShowTaken=0,ShowRefused=1,ShowLost=3,ShowBusy=4};
// RIGHT, DOWN: so many pixels beside its place, less than 64 each way. PLACED: a frame of another size, and its
// place and size in the picture, black around it; null: it has the picture's.
struct Placed {uint32_t width,height,row,left,top,shownWidth,shownHeight;};
uint32_t show(void *memory,uint64_t offset,uint32_t picture,int right=0,int down=0,const Placed *placed=nullptr);
// Of the last one: 1 it is there, 0 not yet, -1 it never will be.
int shown();
// A program opens the GPU: what the accelerator, which IOKit asks, hands to the GPU's service ("SurfaceTurnipClient"). `type`
// decides what for (gpu_abi.h). kIOReturnNotReady unless this start runs.
struct Open {void *provider,*task,*security;uint32_t type;void *properties;void **handler;};
#ifdef KERNEL
int client(const Open &);
#endif
}
