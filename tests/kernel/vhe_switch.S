// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// QEMU virt only, raw -kernel payload. Replay the observed HCR with MMU off.
// DarwinEnter is linked from the same patched source as the normal EFI loader.
.text
.global _start
_start:
    mrs x8, CurrentEL
    cmp x8, #8
    b.ne fail
    mrs x8, sctlr_el2
    tbnz x8, #0, fail
    mrs x8, id_aa64mmfr1_el1
    ubfx x8, x8, #8, #4
    cmp x8, #1
    b.ne fail
    mov x8, #0x10
    movk x8, #0x8800, lsl #16
    msr hcr_el2, x8
    isb
    mrs x9, hcr_el2
    cmp x9, x8
    b.ne fail
    adr x0, ready
    bl write
    mov x0, #0x2076
    adr x1, arrived
    mov x2, #0x40200000
    mov x3, #0x1000
    mov x4, xzr
    mov x5, xzr
    b DarwinEnter
arrived:
    mov x8, #0x2076
    cmp x0, x8
    b.ne fail
    mrs x8, CurrentEL
    cmp x8, #8
    b.ne fail
    mrs x8, hcr_el2
    tbz x8, #34, fail
    tbz x8, #27, fail
    tbnz x8, #0, fail
    mrs x8, spsel
    cbz x8, fail
    mrs x8, sctlr_el2
    tbnz x8, #0, fail
    mrs x8, daif
    and x8, x8, #0x3c0
    cmp x8, #0x3c0
    b.ne fail
    adr x0, passed
    bl write
    b park
fail:
    adr x0, failed
    bl write
park:
    wfe
    b park
write:
    mov x1, #0x09000000
1:  ldrb w2, [x0], #1
    cbz w2, 2f
    str w2, [x1]
    b 1b
2:  ret
ready:  .asciz "M2-SWITCH EL2 HCR=0x88000010 E2H=0 TGE=1 VM=0\n"
passed: .asciz "M2-SWITCH EL2h E2H=1 TGE=1 VM=0 MMU off x0 preserved PASS\n"
failed: .asciz "M2-SWITCH FAIL\n"
