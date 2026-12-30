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
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#include "Evidence.h"
#include "handoff/PowerOff.h"
#if M5_PORT == 2
#include <sys/errno.h>
#include <sys/sysctl.h>
#include "EndNow.h"

// In the emulator only: root writes debug.surface_end=1, and the system ends as with an empty battery (tests/system/run_internal.py off WORK empty).
static int endSwitch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    int wanted = 0, err = SYSCTL_OUT(req, &wanted, sizeof(wanted));
    if (err || !req->newptr) return err;
    if ((err = SYSCTL_IN(req, &wanted, sizeof(wanted)))) return err;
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
    return surface6::launch<SurfaceOff, &SurfaceOff::tell>(this);
}

// One line for the journal.
void SurfaceOff::tell()
{
    surface6::PlatformClient platform;
    if (!platform.find(30)) return;
    platform.line("Surface M61 poweroff why=%u regions=%u pages=%u\n", why, why && why < Attributes ? 0 : record->regions, why && why < Attributes ? 0 : record->used);
    platform.close();
}

extern "C" kern_return_t surface_off_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
extern "C" kern_return_t surface_off_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
