// SPDX-License-Identifier: BSD-2-Clause-Patent
// PSCI CPU_ON starts at the physical reset vector, not at DarwinBoot. Enter
// EL2 host mode before touching VBAR_EL1, TPIDR_EL1 or any page table.
    msr     DAIFSet, #15
    mrs     x9, CurrentEL
    cmp     x9, #8
    b.ne    Lsurface_secondary_park
    mrs     x9, ID_AA64MMFR1_EL1
    ubfx    x9, x9, #8, #4
    cmp     x9, #1
    b.ne    Lsurface_secondary_park
    mrs     x9, SCTLR_EL2
    tbnz    x9, #0, Lsurface_secondary_park
    bic     x9, x9, #4
    bic     x9, x9, #0x1000
    msr     SCTLR_EL2, x9
    isb
    msr     SPSel, #1
    mov     x9, #(1 << 31)
    orr     x9, x9, #(1 << 34)
    orr     x9, x9, #(1 << 27)
    msr     HCR_EL2, x9
    isb
    mrs     x9, HCR_EL2
    tbz     x9, #34, Lsurface_secondary_park
    tbz     x9, #27, Lsurface_secondary_park
    tbnz    x9, #0, Lsurface_secondary_park
    msr     CNTV_CTL_EL0, xzr
    msr     CNTHP_CTL_EL2, xzr
    mrs     x9, ICC_SRE_EL2
    orr     x9, x9, #1
    msr     ICC_SRE_EL2, x9
    isb
    mrs     x9, ICC_SRE_EL2
    tbz     x9, #0, Lsurface_secondary_park
    tlbi    alle2
    ic      iallu
    dsb     sy
    isb
    b       Lsurface_secondary_ready
Lsurface_secondary_park:
    wfe
    b       Lsurface_secondary_park
Lsurface_secondary_ready:
