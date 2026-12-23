# Surface Pro 13-inch 12th Edition X2 Elite · M2 native EL2

**Development and QEMU only.** [measured] [M0 and two M1 runs](surface-probe.md) completed on the Surface. M2 executed the k27 cold boot assembly in QEMU. The full kernel link and ExitBootServices on the Surface are pending. Keep M2 and test payloads off boot media. Preserve Windows, Linux and M1 recovery paths.

## Evidence and entry requirements

- [measured] Both boots reported EL2, affinity 0, BGRX8 console GOP at 2880 × 1920 with 11520 bytes per row and a largest conventional range of 13 GiB. Publish only the boot CPU and its GICR RD and SGI frames. Keep the remaining 11 measurements offline and leave secondary CPUs parked.
- [measured] Windows detected a hypervisor. In the [processor registry mapping](https://github.com/Dr-Noob/cpufetch/blob/master/src/arm/midr.c), `CP 4039` indicated VH=0 on all 12 CPUs. `CP 4038` differed from the firmware MMFR0. M1 v1.2 did not read MMFR1. [inference] Confirm bare-metal VH on page 1 of the read-only v1.3 build. Stop the VHE path on VH=0. Never force HCR.
- [measured] The Windows [GTDT](https://uefi.org/specs/ACPI/6.6/05_ACPI_Software_Programming_Model.html) passed checksum validation. Non-secure physical, virtual, non-secure EL2 and virtual EL2 timer GSIVs were 30, 27, 26 and 0. EL2 uses CNTHP and PPI 26. The EL1 control uses CNTV and PPI 27. GIC access and interrupt delivery on the device remain untested.

## Handoff and observations

[upstream] [Arm HCR_EL2](https://support.arm.com/documentation/111107/2026-06/AArch64-Registers/HCR-EL2--Hypervisor-Configuration-Register?lang=en) defines E2H and TGE. [inference] The Surface profile explicitly selects native EL2 with `-v cpus=1 sheng-smp=0 surface-m2=2`. Entry must already be at EL2 with VH=1 and VM=0. Only an EL1 entry accepts `surface-m2=1`. There is no automatic downgrade. Building without flags preserves the original X1E EL1 sources and output locations.

1. [measured] Surface DarwinBoot requires console GOP. Allocate 4 GiB plus the leading part of the first 2 MiB block from a single high conventional descriptor. The loader owns the prefix. Write the actual physical base and 4 GiB size into `boot_args` and `/chosen/dram-*`. Recheck ownership of the entire allocation on the final memory map. Never reuse the Yoga framebuffer address.
2. [measured] A green stripe marks the start of the handoff after ExitBootServices. The loader disables caches and translation, sets and reads back E2H/TGE, then branches directly into EL2h. A magenta square marks the `start_first_cpu` guard passing. Neither marker proves C initialization. The kernel uses VHE register aliases, switches to SP0 and uses EL2 exception return state.
3. [measured] QEMU 11.2 passed EL1 and EL2 handoff plus refusals for missing arguments, mismatched level, absent VHE, stale DRAM address and insufficient memory. An eighth test uses Xcode to assemble k27’s actual `__start`, `start_first_cpu`, page tables and `set_mmu_ttb`. A test stub at `arm_init` checks high virtual addresses, 4 KiB pages, TTBR1, SP0 and boot arguments. A test vector takes IRQ 26 and executes ERET. QEMU firmware already set E2H=1. Real C initialization, full locore, ArmCpu and OS boot remain untested.

[measured] The eighth test also runs the patched kernel C function `surface_m2_host_ready` against the k27 `boot_args` definition. [inference] In the full kernel, inspect `surface_m2_stage` in a debugger. Stage 1 marks the C handoff check, 2 marks agreement between DRAM properties and boot arguments just before `arm_vm_init`, and 3 confirms EL2 after it returns. The test stub never sets these stage values.

## Reproduce

Use Bash, Git, Python 3.9+ and a C compiler. The scripts check the k27 tree against the [DroidVM lock](https://github.com/Droid-VM/macOS-DroidVM/blob/68afa90f8a39b41d1dfbfc30572a0a3b71986007/configs/env.lock.json) and apply only X1E patches 0001, 0002, 0005 and 0031 plus the Surface overlay. Preserve any existing staging directory separately. Optionally pass local inventory and photo transcription JSON files with `--m0` and `--m1` to the ADT generator. Add `--gtdt` for a decoded timer summary.

```sh
bash tools/surface-m2/fetch-sources.sh
bash tools/surface-m2/prepare-kernel.sh build/surface-m2/k27
python3 tools/stage1-kernel/surface_m2.py
python3 tools/stage1-kernel/verify_stage1.py --board surface-pro-x2e --adt-only
python3 tools/surface-m2/tests/test_adt.py
cc -std=c11 -Wall -Wextra -Werror tools/surface-m2/tests/window.c -o build/surface-m2/test-window
build/surface-m2/test-window
```

Build EFI on Linux with EDK2 prerequisites, Clang, LLVM and LLD. Make `build/surface-m2/efi/` available to QEMU. Point `EDK2_CODE` at QEMU’s `edk2-aarch64-code.fd` and set `CLANG` and `LD_LLD` as needed. Tests use TCG, transient read-only FAT media and up to 8 GiB of guest RAM.

```sh
bash tools/build-unixnu-efi.sh --surface-m2
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE"
```

Use the same EFI directory and staged source on a Mac with Xcode for the eighth test. It links only the cold path with test assym constants, stacks and exception vectors. Run all eight with `--with-k27`. See `build/surface-m2/qemu-*.log` for logs.

```sh
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case k27
```

The full link requires a prepared Linux `DVM_DIR` including bin26 target-clang and target-clang++, gunyah-linux.mk, fakeroot, KDK headers, libfirehose_kernel.a and IIG outputs. This build path is experimental and still needs a full link. The full validator requires VM and platform symbols and rejects the cold test stub.

```sh
bash tools/stage1-kernel/build-xnu-x1e.sh --surface-m2
python3 tools/stage1-kernel/verify_stage1.py --board surface-pro-x2e
```
