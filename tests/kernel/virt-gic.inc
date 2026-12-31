// SPDX-License-Identifier: BSD-2-Clause-Patent
// Only for QEMU virt. PPI enable, wait up to one counter second, verify IAR.
    mov x4, #0x080a0000
    ldr w5, [x4, #0x14]
    bic w5, w5, #2
    str w5, [x4, #0x14]
wait_awake:
    ldr w5, [x4, #0x14]
    tbnz w5, #2, wait_awake
    add x4, x4, #0x10000
    mov w5, #(1 << TIMER_IRQ)
    ldr w6, [x4, #0x80]
    orr w6, w6, w5
    str w6, [x4, #0x80]
    mov w6, #0x80
    strb w6, [x4, #(0x400 + TIMER_IRQ)]
    str w5, [x4, #0x100]
    mov x4, #0x08000000
    ldr w5, [x4]
    orr w5, w5, #3
    str w5, [x4]
    dsb sy
    mov x6, #1
    msr icc_sre_el1, x6
    isb
    mov x5, #0xff
    msr icc_pmr_el1, x5
    msr icc_igrpen1_el1, x6
    isb
    mov x20, #0
    mrs x5, cntfrq_el0
    cbz x5, fail
    mrs x7, COUNTER
    lsr x8, x5, #8
    msr TVAL, x8
    msr CTL, x6
    isb
    msr daifclr, #2
wait_irq:
    mrs x8, COUNTER
    sub x8, x8, x7
    cmp x8, x5
    b.hs fail
    cbz x20, wait_irq
    msr daifset, #2
    cmp x20, #TIMER_IRQ
    b.ne fail
