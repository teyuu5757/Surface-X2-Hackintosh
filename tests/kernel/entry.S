#if TEST_EL == 2
#define TIMER_IRQ 26
#define TVAL cnthp_tval_el2
#define CTL cnthp_ctl_el2
#define COUNTER cntpct_el0
#else
#define TIMER_IRQ 27
#define TVAL cntv_tval_el0
#define CTL cntv_ctl_el0
#define COUNTER cntvct_el0
#endif
// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// QEMU virt only. Synthetic Mach-O entry, independent of XNU and its symbols.
// No stack or firmware calls. Only this test knows the virt PL011 and GIC map.
.text
.global _start
_start:
    mrs x2, midr_el1
    mov x3, #0x0510
    movk x3, #0xf, lsl #16       // QEMU "max"
    cmp x2, x3
    b.ne park
#if TEST_EL == 2
#include "../../kernel/surface_el2_entry.inc"
#endif
    mov x19, x0
    adr x0, entered
    bl write
    mrs x2, CurrentEL
    cmp x2, #(TEST_EL << 2)
    b.ne fail
#if TEST_EL == 2
    mrs x2, hcr_el2
    tbz x2, #34, fail
    tbz x2, #27, fail
    tbnz x2, #0, fail
    mrs x2, spsel
    cbz x2, fail
#endif
    mrs x2, sctlr_el1
    tst x2, #1
    b.ne fail
    tst x2, #4
    b.ne fail
    tst x2, #0x1000
    b.ne fail
    mrs x2, daif
    and x2, x2, #0x3c0
    cmp x2, #0x3c0
    b.ne fail
    // DarwinBoot's boot_args v2. Check the physical/virtual mapping and
    // the ADT root in the loaded image, not in the host's input file.
    ldr w2, [x19]
    mov w3, #2
    movk w3, #2, lsl #16
    cmp w2, w3
    b.ne fail
    ldp x3, x4, [x19, #8]         // virtual, physical
    adr x6, _start
    cmp x4, x6
    b.ne fail
    eor x2, x4, x3
    tst x2, #0x1fffff
    b.ne fail
    ldr x5, [x19, #24]
    mov x2, #0x100000000
    cmp x5, x2
    b.ne fail
    cmp x4, x2
    b.lo fail
    ldr x2, [x19, #0x478]
    cmp x2, x5
    b.ne fail
    ldr x6, [x19, #0x60]
    sub x6, x6, x3
    ldr w7, [x19, #0x68]
    cmp x7, #128
    b.lo fail
    cmp x6, x5
    b.hs fail
    add x8, x6, x7
    cmp x8, x5
    b.hi fail
    add x6, x6, x4
    // ADT properties have 4-byte alignment, the MMU is still off.
    add x9, x6, #DRAM_BASE_OFFSET
    ldr w10, [x9]
    ldr w11, [x9, #4]
    orr x10, x10, x11, lsl #32
    cmp x10, x4
    b.ne fail
    add x9, x6, #DRAM_SIZE_OFFSET
    ldr w10, [x9]
    ldr w11, [x9, #4]
    orr x10, x10, x11, lsl #32
    cmp x10, x5
    b.ne fail
    add x6, x6, #92             // root name, then compatible value
    adr x7, board
check_name:
    ldrb w8, [x7], #1
    ldrb w9, [x6], #1
    cmp w8, w9
    b.ne fail
    cbnz w8, check_name
    adr x0, args_ok
    bl write
    ldr x6, [x19, #0x28]         // GOP base, marker painted by DarwinEnter
    cbz x6, fail
    ldr w7, [x6]
    mov w8, #0xff00ff00
    cmp w7, w8
    b.ne fail
    ldr x7, [x19, #0x38]         // row bytes
    ldr x8, [x19, #0x40]         // width
    cmp x7, x8, lsl #2
    b.lo fail
#if TEST_EL == 2
    ldr x9, [x19, #0x48]
    lsr x9, x9, #3
    madd x9, x7, x9, x6
    ldr w9, [x9]
    mov w10, #0xffff00ff
    cmp w9, w10
    b.ne fail
#endif
    adr x0, video_ok
    bl write
    adr x2, vectors
    msr vbar_el1, x2
    isb
#if TEST_EL == 2
    mrs x3, vbar_el2
    cmp x2, x3
    b.ne fail
#endif
#include "virt-gic.inc"
    adr x0, passed
    bl write
park:
    wfe
    b park
irq:
    mrs x20, icc_iar1_el1
    msr CTL, xzr
    isb
    msr icc_eoir1_el1, x20
    eret
fail:
    adr x0, failed
    bl write
    b park
write:
    mov x1, #0x09000000
1:  ldrb w2, [x0], #1
    cbz w2, 2f
    str w2, [x1]
    b 1b
2:  ret
board:   .asciz "microsoft,surface-pro-13-12-snapdragon"
entered: .asciz "M2-TEST after EBS: Mach-O entry\n"
#if TEST_EL == 2
args_ok: .asciz "M2-TEST EL2h VHE, MMU off, boot_args v2, ADT and 4 GiB OK\n"
#else
args_ok: .asciz "M2-TEST EL1, MMU off, boot_args v2, ADT and 4 GiB OK\n"
#endif
video_ok:.asciz "M2-TEST GOP marker OK\n"
#if TEST_EL == 2
passed:  .asciz "M2-TEST GICv3 CNTHP IRQ 26 PASS\n"
#else
passed:  .asciz "M2-TEST GICv3 CNTV IRQ 27 PASS\n"
#endif
failed:  .asciz "M2-TEST FAIL\n"

.balign 2048
vectors:
    .rept 5
        b fail
        .balign 128
    .endr
    b irq
    .balign 128
    .rept 10
        b fail
        .balign 128
    .endr
