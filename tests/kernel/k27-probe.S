// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// QEMU-only link partners for the real k27 cold path. No C arm_init or OS.
// A high-VA fetch through TTBR1 must work before the UART result is possible.
.text
.align 11
.globl _ExceptionVectorsBase
_ExceptionVectorsBase:
    b .
    .align 7
    b Lirq
    .align 7
.rept 14
    b .
    .align 7
.endr
Lirq:
    mrs x20, icc_iar1_el1
    msr cnthp_ctl_el2, xzr
    isb
    msr icc_eoir1_el1, x20
    mrs x21, spsr_el1
    mrs x22, spsr_el2
    cmp x21, x22
    b.ne fail
    and x21, x21, #15
    cmp x21, #8
    b.ne fail
    eret
fail:
    b fail
.globl _arm_init
_arm_init:
    mrs x9, midr_el1
    mov x10, #0x0510
    movk x10, #0xf, lsl #16
    cmp x9, x10
    b.ne .
    // Exercise the production C handoff validator on the real high stack.
    mov x19, x0
    bl _surface_m2_host_ready
    cmp w0, #1
    b.ne fail
    mov x0, x19
    mrs x9, CurrentEL
    cmp x9, #8
    b.ne .
    mrs x9, hcr_el2
    tbz x9, #34, .
    tbz x9, #27, .
    mrs x9, spsel
    cbnz x9, .
    mrs x9, sctlr_el2
    tbz x9, #0, .
    mrs x10, tcr_el2
    ubfx x10, x10, #30, #2
    cmp x10, #2                     // TG1 = 4 KiB
    b.ne .
    adr x10, _arm_init
    tbz x10, #63, .
    tbz x0, #63, .
    ldp x11, x12, [x0, #8]
    adrp x13, __mh_execute_header@page
    add x13, x13, __mh_execute_header@pageoff
    cmp x13, x11
    b.ne .
    ldr w13, [x11]
    mov w14, #0xfacf
    movk w14, #0xfeed, lsl #16
    cmp w13, w14
    b.ne .
    ldr x13, [x0, #0x60]
    ldr w14, [x13]
    cbz w14, .
    adrp x14, _intstack_top@page
    add x14, x14, _intstack_top@pageoff
    cmp sp, x14
    b.ne .
    mrs x14, ttbr1_el2
    and x14, x14, #0x0000fffffffff000
    adrp x15, _bootstrap_pagetables@page
    sub x15, x15, x11
    add x15, x15, x12
    add x15, x15, #4096
    cmp x14, x15
    b.ne .
    // Test only: L1[0] is empty since DarwinBoot allocated above 4 GiB.
    // Add one non-executable Device-nGnRnE L2 block for virt's GIC.
    mrs x15, mair_el2
    ubfx x15, x15, #24, #8
    cbnz x15, fail
    adrp x15, _bootstrap_pagetables@page
    ldr x16, [x15]
    cbnz x16, fail
    adrp x16, Lgic_table@page
    mov x17, #0x40d
    movk x17, #0x0800, lsl #16
    movk x17, #0x60, lsl #48
    str x17, [x16, #(64 * 8)]
    sub x16, x16, x11
    add x16, x16, x12
    orr x16, x16, #3
    dsb ishst
    str x16, [x15]
    dsb ish
    tlbi alle2
    dsb ish
    isb
#define TIMER_IRQ 26
#define TVAL cnthp_tval_el2
#define CTL cnthp_ctl_el2
#define COUNTER cntpct_el0
#include "virt-gic.inc"
    // Return to the identity mapping before turning off translation to
    // access virt's physical PL011. Do not add that device to XNU's maps.
    adr x10, Lidentity
    sub x10, x10, x11
    add x10, x10, x12
    br x10
Lidentity:
    bic x9, x9, #1
    bic x9, x9, #4
    bic x9, x9, #0x1000
    dsb sy
    msr sctlr_el2, x9
    isb
    mov x1, #0x09000000
    adr x0, Lsuccess
1:  ldrb w2, [x0], #1
    cbz w2, 2f
    str w2, [x1]
    b 1b
2:  wfe
    b 2b
Lsuccess: .asciz "M2-K27 EL2t MMU ON 4K TTBR1 high VA boot_args SP0 IRQ26 ERET PASS (arm_init stub)\n"

.data
.align 12
.globl _bootstrap_pagetables, _cpu_ttep, _intstack_top, _excepstack_top
_bootstrap_pagetables:
    .space 48 * 4096
Lgic_table:
    .space 4096
_cpu_ttep:
    .space 4096
    .space 16384
_intstack_top:
    .space 16384
_excepstack_top:
    .space 16
