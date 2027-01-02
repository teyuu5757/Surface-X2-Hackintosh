// SPDX-License-Identifier: MIT
// 27.3-0.1.7. Switching the machine off. The kernel used to ask the processor's firmware for it (PSCI SYSTEM_OFF, SMC), which only knows the
// power management chip: that went off, and the Surface's own controller started it again at once. The machine's UEFI is asked now, as Windows
// and Linux do (ResetSystem with EfiResetShutdown), with the page tables that the loader has left (handoff/PowerOff.h). Before that the
// controller is told that the system ends (sam/SurfaceSAM.cpp).
//
// This is the very last step: the file systems are unmounted, every driver has had its message, and nobody comes back from it. Whatever goes
// wrong in the firmware, a fault or a return, ends in SYSTEM_OFF as before. If it does not end at all, the kernel's own limit of 30 s resets
// the machine. A restart goes the old way, which works.
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOService.h>
#include <arm/machine_routines.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#include <sys/errno.h>
#include <sys/sysctl.h>
#include "EndNow.h"
#include "Evidence.h"
#include "SleepHold.h"
#include "Watch.h"
#include "handoff/PowerOff.h"

// 27.3-0.7.0: x1e-boot-wdog=SECONDS among the kernel's arguments, which the loader adds for a version on trial (boot/TrialStart.h): the machine
// restarts by itself after that time, unless root has written debug.x1e_boot_wdog=0. Only somebody who gets into the system can do that, over the
// network or at the screen, so a version whose Wi-Fi, login or whole system does not come up goes, and the loader takes the version before.
//
// Argument, switch and limits are those of Guoguang's patch 0029 (kernel/patches/xnu-x1e, BSD-2-Clause-Patent), which our kernel's core, built
// before it, does not have. Here the system first gets a minute to end in good order.
static surface6::Watch watch;
static uint64_t trialHold;          // no sleep before somebody has confirmed the version: nobody could reach a machine that sleeps, and its battery would end the trial
static void bootWatch(void *, wait_result_t)
{
    for (;;) {
        IOSleep(1000);
        const auto what = watch.second();
        if (what == surface6::Watch::End) thread_terminate(current_thread());
        if (what == surface6::Watch::Over) break;
    }
    IOLog("Surface: the time is over, and nobody has said that all is well\n");
    (void)surface6::endNow(RB_AUTOBOOT);
    IOSleep(60000);
    if (PE_halt_restart) (void)PE_halt_restart(kPERestartCPU);
    panic("Surface: nobody has said that all is well, and the system does not end");
}
static bool watchFor(int seconds)
{
    bool start;
    thread_t t;
    if (!watch.want(seconds, start)) return false;
    if (!seconds) (void)surface6::SleepHold::set(trialHold, false);
    if (!start) return true;
    if (kernel_thread_start(bootWatch, nullptr, &t) == KERN_SUCCESS) { thread_deallocate(t); return true; }
    watch = {};
    return false;
}
static int watchSwitch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    int now = int(__atomic_load_n(&watch.left, __ATOMIC_RELAXED)), wanted = 0, err = SYSCTL_OUT(req, &now, sizeof(now));
    if (err || !req->newptr) return err;
    if ((err = SYSCTL_IN(req, &wanted, sizeof(wanted)))) return err;
    return watchFor(wanted) ? 0 : EINVAL;
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, x1e_boot_wdog, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, watchSwitch, "I", "Seconds until the machine restarts, 0: it does not");
#if M5_PORT == 2

// In the emulator only: root writes debug.surface_end=1, and the system ends as with an empty battery (tests/system/run_internal.py off WORK empty).
// 2 and 3: it crashes as it did on the Surface with 27.3-1.1.14, when a driver's thread that had switched the interrupts off called another processor without a parameter, which ends in panic()
// (off WORK crash driver). With 3 all the others stand still with their interrupts off as well, so that none of them answers.
extern "C" kern_return_t cpu_xcall(int cpu, void (*what)(void *), void *with);
static void crashAsDriver(void *all, wait_result_t)
{
    static unsigned stand;
    if (all) for (int i = 0; i <= ml_get_max_cpu_number(); ++i) {
        if (i == ml_get_cpu_number_local()) continue;
        (void)cpu_xcall(i, [](void *) { (void)ml_set_interrupts_enabled(FALSE); for (;;) __asm__ volatile("wfe"); }, &stand);
    }
    IOSleep(all ? 50 : 1);
    (void)ml_set_interrupts_enabled(FALSE);
    (void)cpu_xcall(ml_get_cpu_number_local() ? 0 : 1, [](void *) {}, nullptr);
}
static int endSwitch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    int wanted = 0, err = SYSCTL_OUT(req, &wanted, sizeof(wanted));
    if (err || !req->newptr) return err;
    if ((err = SYSCTL_IN(req, &wanted, sizeof(wanted)))) return err;
    if (wanted == 2 || wanted == 3) {
        thread_t t;
        if (kernel_thread_start(crashAsDriver, wanted == 3 ? static_cast<void *>(&t) : nullptr, &t) == KERN_SUCCESS) thread_deallocate(t);
        return 0;
    }
    return wanted == 1 && surface6::endNow() ? 0 : EINVAL;
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_end, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, endSwitch, "I", "Ends the system");
#endif

extern "C" __attribute__((noreturn)) void surface_off_enter(uint64_t root, uint64_t tcr, uint64_t sctlr, uint64_t reset, void *stack, uint64_t record);
static_assert(offsetof(X2OffRecord, stage) == 40);

// The kernel's own mapping stays, so this code and the stack are where they were; only the lower half of the addresses changes hands. Every
// slot of the vectors is the same branch, so that a table of 2 KiB can begin at any address: the linker keeps no such alignment.
__asm__(R"(
    .text
    .p2align 2
Loff_vectors:
    .rept 1024
    b Loff_back
    .endr
Loff_back:
    mrs x1, tpidr_el0
    msr tpidr_el0, xzr          // a fault in the next lines comes here once more, without the mark
    cbz x1, 1f
    mov w2, #4                  // X2OffBack
    str w2, [x1, #40]
    dsb sy
1:  movz x0, #0x0008            // PSCI SYSTEM_OFF
    movk x0, #0x8400, lsl #16
    mov x1, xzr
    mov x2, xzr
    mov x3, xzr
    smc #0
2:  wfe
    b 2b

    .globl _surface_off_enter
    .p2align 2
_surface_off_enter:
    msr daifset, #15
    msr S3_0_C4_C6_0, xzr       // ICC_PMR_EL1: no interrupt gets through, whatever the firmware unmasks
    isb
    adr x6, Loff_vectors
    add x6, x6, #2047
    and x6, x6, #~2047
    msr vbar_el1, x6
    orr x7, x1, #(1 << 7)       // EPD0: nobody walks the lower half while it changes
    msr tcr_el1, x7
    isb
    msr ttbr0_el1, x0
    isb
    msr sctlr_el1, x2
    isb
    tlbi vmalle1
    dsb nsh
    isb
    msr tcr_el1, x1
    isb
    ic iallu
    dsb nsh
    isb
    .inst 0xd500409f            // msr pan, #0
    msr spsel, #1
    mov sp, x4
    msr tpidr_el0, x5
    mov x16, x3
    mov x29, xzr
    mov x30, xzr
    mov x0, #2                  // EfiResetShutdown
    mov x1, xzr                 // EFI_SUCCESS, no data
    mov x2, xzr
    mov x3, xzr
    blr x16
    b Loff_back
)");

class SurfaceOff : public IOService {
    OSDeclareDefaultStructors(SurfaceOff)
public:
    bool start(IOService *provider) override;
    void tell();
private:
    static int halt(unsigned type);
    static int (*before)(unsigned type);
    static X2OffRecord *record;
    static uint64_t tcr, sctlr;
    static unsigned taken;
    static uint8_t stack[16384] __attribute__((aligned(16)));
    enum Why : unsigned { Fine, NoRecord, NoMapping, BadRecord, Attributes, NoHook };
    unsigned prepare();
    unsigned why;
    uint64_t batteryHold;
};
OSDefineMetaClassAndStructors(SurfaceOff, IOService)

int (*SurfaceOff::before)(unsigned);
X2OffRecord *SurfaceOff::record;
uint64_t SurfaceOff::tcr, SurfaceOff::sctlr;
unsigned SurfaceOff::taken;
uint8_t SurfaceOff::stack[16384];

int SurfaceOff::halt(unsigned type)
{
    // Only once: whoever comes later finds the old way.
    if ((type == kPEHaltCPU || type == kPEUPSDelayHaltCPU) && !__atomic_exchange_n(&taken, 1u, __ATOMIC_ACQ_REL)) {
        record->stage = X2OffCalled;
        __asm__ volatile("dsb sy");
        surface_off_enter(record->root, tcr, sctlr, record->reset, stack + sizeof(stack), record->self);
    }
    return before ? before(type) : -1;
}

unsigned SurfaceOff::prepare()
{
    uint64_t at = 0, mair;
    if (!PE_parse_boot_argn("x2-off", &at, sizeof(at)) || !at || (at & (X2_OFF_PAGE - 1))) return NoRecord;
    auto *d = IOMemoryDescriptor::withPhysicalAddress(at, X2_OFF_PAGE, kIODirectionInOut);
    // The loader has written its pages back to memory, and the processor reads the tables there.
    auto *map = d ? d->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    OSSafeReleaseNULL(d);
    if (!map) return NoMapping;
    record = reinterpret_cast<X2OffRecord *>(map->getVirtualAddress());     // and stays mapped
    if (!X2OffValid(record, at)) return BadRecord;
    __asm__ volatile("mrs %0, mair_el1" : "=r"(mair));
    __asm__ volatile("mrs %0, tcr_el1" : "=r"(tcr));
    __asm__ volatile("mrs %0, sctlr_el1" : "=r"(sctlr));
    // Attribute 0 is memory with all caches, 3 a device, as the tables have them. Tables of the kind with 52 bits are none of ours.
    if ((mair & 0xff) != 0xff || (mair >> 24 & 0xff) > 1 || (tcr >> 59 & 1)) return Attributes;
    // The lower half: 48 bits, 4 KiB, walks through the caches. The rest is the kernel's.
    tcr = (tcr & ~0xffbfULL & ~(1ULL << 41)) | 16 | 1 << 8 | 1 << 10 | 3 << 12;
    // The firmware's memory can be written and run at once, and its code was not built to be careful with addresses.
    sctlr &= ~(1ULL << 19 | 1ULL << 1);
    if (!PE_halt_restart) return NoHook;
    before = PE_halt_restart;
    record->stage = X2OffHooked;
    PE_halt_restart = halt;
    return Fine;
}

bool SurfaceOff::start(IOService *provider)
{
    if (!IOService::start(provider)) return false;
    why = prepare();
    setProperty("Why", why, 32);
    IOLog("Surface off: why=%u regions=%u pages=%u\n", why, why && why < Attributes ? 0 : record->regions, why && why < Attributes ? 0 : record->used);
#if M5_PORT == 2
    sysctl_register_oid(&sysctl__debug_surface_end);
#endif
#if M5_PORT != 2        // the emulator has no battery
    batteryHold = surface6::SleepHold::make(this, true, "Surface: nobody looks after the battery in a sleep yet");
#endif
    uint32_t seconds = 0;
    if (PE_parse_boot_argn("x1e-boot-wdog", &seconds, sizeof(seconds)) && seconds) {
        trialHold = surface6::SleepHold::make(this, true, "Surface: nobody has confirmed this version yet");
        (void)watchFor(int(surface6::Watch::within(seconds)));
    }
    return surface6::launch<SurfaceOff, &SurfaceOff::tell>(this);
}

// One line for the journal, and the switch, which needs the system's other half.
void SurfaceOff::tell()
{
    if (auto *match = IOService::resourceMatching("IOBSD")) {
        auto *there = IOService::waitForMatchingService(match, 120ULL * NSEC_PER_SEC);
        match->release();
        if (there) { there->release(); sysctl_register_oid(&sysctl__debug_x1e_boot_wdog); }
    }
    surface6::PlatformClient platform;
    if (!platform.find(30)) return;
    if (auto *shared = platform.shared()) __atomic_store_n(&shared->batteryHold, batteryHold, __ATOMIC_RELEASE);
    platform.line("Surface M61 poweroff why=%u regions=%u pages=%u watch=%u\n", why, why && why < Attributes ? 0 : record->regions, why && why < Attributes ? 0 : record->used,
                  unsigned(watch.left));
    platform.close();
}

extern "C" kern_return_t surface_off_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
extern "C" kern_return_t surface_off_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
