// SPDX-License-Identifier: BSD-2-Clause-Patent
// First instructions of k27 start_first_cpu. Preserve x0 (boot_args PA).
// No firmware calls, no stack, no hard-coded framebuffer or UART addresses.
    mrs     x9, CurrentEL
    cmp     x9, #8
    b.ne    Lsurface_bad_entry
    mrs     x9, hcr_el2
    tbz     x9, #34, Lsurface_bad_entry      // E2H
    tbz     x9, #27, Lsurface_bad_entry      // TGE
    tbnz    x9, #0, Lsurface_bad_entry       // VM
    mrs     x9, spsel
    cbz     x9, Lsurface_bad_entry
    mrs     x9, sctlr_el2
    tbnz    x9, #0, Lsurface_bad_entry
    mrs     x9, daif
    and     x9, x9, #0x3c0
    cmp     x9, #0x3c0
    b.ne    Lsurface_bad_entry
    cbz     x0, Lsurface_bad_entry
    ldr     w9, [x0]
    mov     w10, #2
    movk    w10, #2, lsl #16
    cmp     w9, w10
    b.ne    Lsurface_bad_entry
    // Magenta square below the loader's green stripe. DarwinBoot checks
    // console GOP, format, physical span and stride before exiting UEFI.
    ldr     x9, [x0, #0x28]
    ldr     x10, [x0, #0x38]
    ldr     x11, [x0, #0x40]
    ldr     x12, [x0, #0x48]
    cbz     x9, Lsurface_bad_entry
    cmp     x11, #64
    b.lo    Lsurface_bad_entry
    cmp     x10, x11, lsl #2
    b.lo    Lsurface_bad_entry
    cmp     x12, #128
    b.lo    Lsurface_bad_entry
    lsr     x12, x12, #3
    madd    x9, x10, x12, x9
    mov     w11, #0xffff00ff
    mov     x12, #64
Lsurface_row:
    mov     x13, #64
    mov     x14, x9
Lsurface_pixel:
    str     w11, [x14], #4
    subs    x13, x13, #1
    b.ne    Lsurface_pixel
    add     x9, x9, x10
    subs    x12, x12, #1
    b.ne    Lsurface_row
    dsb     sy
    b       Lsurface_good_entry
Lsurface_bad_entry:
    wfe
    b       Lsurface_bad_entry
Lsurface_good_entry:
