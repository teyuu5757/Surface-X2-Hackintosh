# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Build only the cold CPU assembly from the staged k27 tree with Xcode.

Use the real headers and macro bodies. Stop at the arm_init ABI with a
QEMU-only observer. No warm-reset, production linker or Darwin C runtime.
"""
from pathlib import Path
import subprocess as sp

HERE = Path(__file__).resolve().parent


def build(work, source):
    arm = source / "osfmk/arm64"
    if (arm / "surface_el2_entry.inc").read_bytes() != (HERE.parents[1] / "kernel/surface_el2_entry.inc").read_bytes():
        raise ValueError("restage the Surface k27 tree after changing the EL2 entry")
    # Stand in for the cold-path subset of genassym.c. BootArgs.h contains the
    # corresponding ABI checks. 48 pages from the shared X1E 0001 patch.
    if "#define BOOTSTRAP_TABLE_SIZE (ARM_PGBYTES * 48)" not in (source / "osfmk/arm/pmap/pmap.h").read_text():
        raise ValueError("missing k27 bootstrap patch")
    (work / "assym.s").write_text("""#define BA_VIRT_BASE 8
#define BA_PHYS_BASE 16
#define BA_MEM_SIZE 24
#define BA_BOOT_FLAGS 0x470
#define BOOTSTRAP_TABLE_BYTES (48 * 4096)
#define PGBYTES 4096
#define VM_KERNEL_LINK_ADDRESS 0xfffffff007004000
""")
    (work / "mach_assert.h").touch()
    cc = ["xcrun", "clang", "-target", "arm64e-apple-ios26.0", "-Wno-incompatible-sysroot"]
    pp = ["-x", "assembler-with-cpp", "-ffreestanding", "-nostdinc", "-I", work,
          "-I", source / "osfmk", "-I", source / "pexpert", "-I", source / "bsd", "-I", source,
          "-DKERNEL", "-DKERNEL_PRIVATE", "-DMACH_KERNEL_PRIVATE", "-DXNU_KERNEL_PRIVATE",
          "-DARM64_BOARD_CONFIG_BCM2837", "-DXNU_NATIVE_PAN=1", "-DXNU_NATIVE_ARCH_TIMER=1",
          "-DCONFIG_KERNEL_TBI=1", "-E", "-P"]
    start = sp.check_output([*cc, *pp, arm / "start.s"], text=True)
    # Keep the entry trampoline, reset exception vectors and all bootstrap
    # macros. Remove the unused secondary and warm CPU paths with no assym.
    cold = (start[:start.index(".globl _LowResetVectorBase")] +
            start[start.index(".globl __start"):start.index(".globl _resume_idle_cpu")] +
            start[start.index(".macro create_l1_table_entry"):start.index("Ltrampoline:")] +
            "Ltrampoline: b .\n")
    if "_surface_m2_el2_start" not in cold or "Lsurface_bad_entry" not in cold:
        raise ValueError("not a Surface EL2 source tree")
    routines = (arm / "machine_routines_asm.s").read_text()
    a = routines.index(".globl EXT(set_mmu_ttb)")
    b = routines.index("\n\tret", a)
    ttb = sp.check_output([*cc, *pp, "-include", "arm64/asm.h", "-"],
                          input=routines[a:b] + "\n\tret\n", text=True)
    cold += ttb[ttb.index(".globl _set_mmu_ttb"):]
    (work / "cold.s").write_text(cold)
    sp.run([*cc, "-c", work / "cold.s", "-o", work / "cold.o"], check=True)
    sp.run([*cc, "-c", HERE / "k27-probe.S", "-o", work / "probe.o"], check=True)
    # Compile the exact C check used by arm_init against k27's boot_args.
    # The test never links the rest of arm_init or fabricates a VM result.
    boot = (source / "pexpert/pexpert/arm64/boot.h").read_text()
    init = (source / "osfmk/arm/arm_init.c").read_text()
    declarations = boot[boot.index("#define BOOT_LINE_LENGTH"):boot.index("#define SOC_DEVICE_TYPE_BUFFER_SIZE")]
    check = init[init.index("int surface_m2_host_ready("):init.index("/* End Surface M2 host validation.")]
    c = "#include <stdint.h>\n#include <stddef.h>\n" + declarations + check
    c += '_Static_assert(offsetof(boot_args, deviceTreeP) == 0x60 && sizeof(boot_args) == 0x480, "boot_args ABI");\n'
    sp.run([*cc, "-O2", "-ffreestanding", "-fno-stack-protector", "-x", "c", "-c", "-",
            "-o", work / "check.o"], input=c, text=True, check=True)
    image = work / "cold.macho"
    sp.run(["xcrun", "ld", "-arch", "arm64e", "-static", "-pagezero_size", "0", "-e", "__start",
            "-segaddr", "__TEXT", "0xfffffff007004000", "-platform_version", "ios", "26.0", "26.0",
            work / "cold.o", work / "probe.o", work / "check.o", "-o", image], check=True)
    return image
