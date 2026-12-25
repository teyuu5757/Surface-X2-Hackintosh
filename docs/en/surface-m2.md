# Surface Pro 13-inch 12th Edition X2 Elite · M2 native EL2

**Development rule** Before starting any feature, inspect [Guoguang’s upstream project](https://github.com/sqlsec/Snapdragon-Hackintosh). Check the target hardware revision, memory mappings and interface requirements against device logs where applicable. Distinguish measurements from assumptions. During initial bring-up, reuse compatible code directly and retain license notices. Record the revision, reused paths and any hardware differences that require changes.

**Internal development tests.** [measured] [M0 and three M1 runs](surface-probe.md) completed on the Surface. In QEMU the full k27 kernel passed single-CPU native EL2, console and timer checks. A separate kernel collection registered AMFI and ran PID 1's `dyld` at EL0. The Surface passed its M2 cold boot. Preserve the Windows, Linux and M1 recovery paths. Keep VM payloads off physical boot media.

## Evidence and entry requirements

- [measured] All three boots reported EL2, affinity 0, BGRX8 console GOP at 2880 × 1920 with 11520 bytes per row and a largest conventional range of 13 GiB. Publish only the boot CPU and its GICR RD and SGI frames. Keep the remaining 11 measurements offline and leave secondary CPUs parked.
- [measured] Windows detected a hypervisor. In the [processor registry mapping](https://github.com/Dr-Noob/cpufetch/blob/master/src/arm/midr.c), `CP 4039` indicated VH=0 on all 12 CPUs. `CP 4038` differed from the firmware MMFR0. M1 v1.2 did not read MMFR1. The v1.3 hardware run reported EL2, `VH=1`, `GIC=3` and `HCR_EL2=0x88000010` (E2H=0, TGE=1, VM=0). Pass `--require-vhe` with `--m0` and `--m1` to check the raw and decoded fields. The loader still checks the live CPU state.
- [measured] The Windows [GTDT](https://uefi.org/specs/ACPI/6.6/05_ACPI_Software_Programming_Model.html) passed checksum validation. Non-secure physical, virtual, non-secure EL2 and virtual EL2 timer GSIVs were 30, 27, 26 and 0. EL2 uses CNTHP and PPI 26. The EL1 control uses CNTV and PPI 27. The Surface received 13 IRQ 26 interrupts.

## Handoff and observations

[upstream] [Arm HCR_EL2](https://support.arm.com/documentation/111107/2026-06/AArch64-Registers/HCR-EL2--Hypervisor-Configuration-Register?lang=en) defines E2H and TGE. [inference] The Surface profile explicitly selects native EL2 with `-v cpus=1 sheng-smp=0 surface-m2=2`. Entry must already be at EL2 with VH=1 and VM=0. Only an EL1 entry accepts `surface-m2=1`. There is no automatic downgrade. Building without flags preserves the original X1E EL1 sources and output locations.

1. [measured] Surface DarwinBoot requires console GOP. Allocate 4 GiB plus the leading part of the first 2 MiB block from a single high conventional descriptor. The loader owns the prefix. Write the actual physical base and 4 GiB size into `boot_args` and `/chosen/dram-*`. Recheck ownership of the entire allocation on the final memory map. Never reuse the Yoga framebuffer address.
2. [measured] A green stripe marks the start of the handoff after ExitBootServices. The loader disables caches and translation, sets and reads back E2H/TGE, then branches directly into EL2h. A magenta square marks the `start_first_cpu` guard passing. Neither marker proves C initialization. The kernel uses VHE register aliases, switches to SP0 and uses EL2 exception return state.
3. [measured] QEMU 11.2 passed EL1 and EL2 handoff plus refusals for missing arguments, mismatched level, absent VHE, stale DRAM address and insufficient memory. An eighth test uses Xcode to assemble k27’s actual `__start`, `start_first_cpu`, page tables and `set_mmu_ttb`. A test stub at `arm_init` checks high virtual addresses, 4 KiB pages, TTBR1, SP0 and boot arguments. A test vector takes IRQ 26 and executes ERET. QEMU firmware already set E2H=1. See below for early VM initialization, driver interrupts and read-only root tests.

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

## Full kernel and virtual memory test

[measured] Built on ARM64 Ubuntu 24.04 using Python 3.12 and [LLVM 21](https://apt.llvm.org/). Use a Linux path without spaces and prepare the sources and ADT above. Enable the LLVM repository and install the listed packages in a dedicated environment. The toolchain defaults to `build/surface-m2/linux-dvm`. Alternatively set `DVM_DIR` to a prepared toolchain and skip the preparation script.

[upstream] This k27 toolchain uses the headers and arm64e target settings from `iPhoneOS26.5.sdk` with `XNU_TARGET_OS_OSX`. The script checks out just this SDK from the pinned third-party mirror and checks the commit and SDKSettings against the lock. It extracts the kernel runtime from CLTools and headers from the KDK, then prepares bin26, fakeroot and libfirehose_kernel.a. It needs no IPSW, Darling or phone drivers. Keep downloads and kernel outputs local.

```sh
xargs -a tools/surface-m2/linux-packages.txt sudo apt-get install --no-install-recommends
python3 tools/surface-m2/prepare-linux.py --jobs 8
JOBS=8 bash tools/stage1-kernel/build-xnu-x1e.sh --surface-m2
python3 tools/stage1-kernel/verify_stage1.py --board surface-pro-x2e
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case full
```

[measured] The linked 22.85 MiB arm64e Mach-O has zero undefined symbols. Validation rejects the stub from test eight. Test nine runs the same linked kernel with a temporary ADT that changes only the GIC geometry for QEMU virt. The counter runs at 19.2 MHz. A private QMP socket reads `surface_m2_stage` using the actual load address. The test ends when it observes stage 3, a high PC and EL2t. See `build/surface-m2/qemu-full.log`.

## Verify corecrypto registration and BSD initialization in QEMU

[measured] A longer run of the original baseline aborted at FAR `0x150` in `crypto_random_kmem_ctx_size`. The VM map code reached a null `g_crypto_funcs` before the GIC was ready. The baseline still tests only early VM. The Surface patch now reports a missing provider explicitly before using its callbacks.

[upstream] The optional check uses a separate local checkout of [Apple corecrypto](https://github.com/apple/corecrypto/tree/9612a959abb6eac0aac3ee6a7245c46365c9d81b) in `refs/apple-corecrypto`. The [internal use license](https://github.com/apple/corecrypto/blob/9612a959abb6eac0aac3ee6a7245c46365c9d81b/License.txt) limits use to internal security and correctness verification for 90 days from download on controlled equipment. Retain the notice. Do not distribute the source, archives or linked test kernels. The BSD check additionally uses [libpthread-539.100.4](https://github.com/apple-oss-distributions/libpthread/tree/1f4f5265b319111142f1bf3a27d4484ef5a98314) in `refs/apple-libpthread`. Neither input is downloaded by these scripts.

Keep any previous `kernel-el2` directory elsewhere before staging updated patches. Build the DEVELOPMENT baseline above first. The test builds use separate `kernel-surface-crypto.macho` and `kernel-surface-pthread.macho` files under `build/surface-m2`. Keep each with its `.crypto-hmac.json` build record and `License-corecrypto.txt`. The file check alone cannot establish runtime success.

```sh
python3 tools/surface-m2/tests/test_provider.py
JOBS=8 bash tools/stage1-kernel/build-xnu-x1e.sh --surface-m2 --verify-corecrypto refs/apple-corecrypto
python3 tools/stage1-kernel/verify_stage1.py --board surface-pro-x2e --require-corecrypto
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case crypto
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case timer

JOBS=8 bash tools/stage1-kernel/build-xnu-x1e.sh --surface-m2 \
  --verify-corecrypto refs/apple-corecrypto --with-pthread refs/apple-libpthread
python3 tools/stage1-kernel/verify_stage1.py --board surface-pro-x2e --require-pthread
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case pthread
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case root-search
```

[measured] Each run uses a fresh temporary ADT seed and a private QMP socket. The observer logs flags and counters without PRNG contents. Each row includes the previous checks.

| Case | Last observation |
| --- | --- |
| `crypto` | The provider starts between `InitIOKit` and `ConfigureIOKit`. Its default POST, XNU registration, PRNG, digest and HMAC checks pass. The VM map code initializes its per-CPU random context and reaches `crypto_stage=4`. |
| `timer` | The boot CPU installs a handler before enabling the GIC if the controller is absent. ArmCpu handles CNTHP interrupt 26 and returns to `irq_phase=0`. |
| `pthread` | The crypto-only kernel later panics at the missing pthread table. The second build registers both callback tables and allocates the global hash table and cleanup call in BSD initialization. |
| `root-search` | `IOFindBSDRoot` begins looking for a device. Observed `root_searches=1` and `root_vnode=0`. The fixture has no mounted root filesystem or userspace. |

These checks establish functional behavior on one emulated CPU. They do not establish certification, OS boot or Surface hardware support.

## Read-only RAM disk and VHE transition

[measured] The default loader rejects RAM disks. The `root-search` case retains the original control without a root device. The isolated `--root-test` build uses patches 0009 and 0044 and k27's `mockfs`. It accepts one 16 KiB N4KROOT v1 data image, a zeroed 16-byte `/chosen/memory-map/RAMDisk` slot and the fixed EL2 arguments with `rd=md0` appended. The usual EFI, ADT and EL1 outputs stay separate. The test needs no USB or NVMe drivers.

Complete the baseline and optional builds above under the same internal verification license. Stage a fresh `kernel-el2-root` tree. Keep `efi-root` and `kernel-surface-root.macho` with the build record and license. Run the first four commands on Linux. The full suite uses the Mac setup above. The separate VHE test needs Clang, LLD, QEMU and the pinned DarwinBoot source.

```sh
bash tools/surface-m2/prepare-kernel.sh --root-test build/surface-m2/k27
CLANG_BIN=/usr/lib/llvm-21/bin/ bash tools/build-unixnu-efi.sh --surface-m2 --root-test
JOBS=8 bash tools/stage1-kernel/build-xnu-x1e.sh --surface-m2 \
  --verify-corecrypto refs/apple-corecrypto --with-pthread refs/apple-libpthread --root-test
python3 tools/stage1-kernel/verify_stage1.py --board surface-pro-x2e --require-root
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case root-mount
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --with-k27 --with-root
python3 tools/surface-m2/tests/vhe_switch.py --cpu max --cpu max-v8 --cpu cortex-a76 --cpu neoverse-v1
```

[measured] `root-mount` uses a BSD memory device. With a RAM root, no parent and no registered IOMedia class, there are no media to publish. This case is handled only in the test build. Stage 1 checks the device name. Stage 2 follows successful `vfs_mountroot`. Stage 3 confirms the root vnode, read-only flags and filesystem type. Stage 4 follows an eight-byte VFS read from offset 4092 in `/probe.bin`. The host compares it with the per-run random sample. A QEMU execution breakpoint on a private Unix socket stops the guest at `bsd_utaskbootstrap`. QMP checks the PC, EL2t and absence of a panic. The three rejection cases check a damaged image, a stale RAMDisk address and the default loader's refusal before exiting boot services.

[measured] The image contains no userspace executable. In a separate extended run, the first process encountered a data abort in `IOCurrentTaskHasEntitlement` with a null `amfi` interface. The mount check does not establish APFS, system volume or userspace support. A separate test starts with the MMU off and `HCR_EL2=0x88000010`, then executes the loader's actual `DarwinEnter` assembly. Four emulated CPUs switched to E2H=1, TGE=1, VM=0 while preserving EL2h and x0. The hardware diagnostic confirmed native EL2 execution after handoff.

## Standalone M2 console diagnostic

[measured] `--checkpoint-test` links the internal corecrypto and pthread verification libraries separately. It prints a synchronous result from `setconf` and parks before calling `IOFindBSDRoot`. It loads no root disk, KC or user files. The native EL2 EFI menu defaults to the v1.3 probe after 10 seconds. Press `2` for M2. QEMU exercised both timeout and manual selection. The observer verifies EL2t, no panic, zero root searches and the final console message. It saves the screen to `build/surface-m2/checkpoint.ppm`.

Build the default EFI and internal verification dependencies above first. Preserve the relative paths under `build/surface-m2/` when copying `kernel-surface-checkpoint.macho`, its `.crypto-hmac.json`, `License-corecrypto.txt` and `efi/` from Linux to the Mac. Use the measured M1 v1.3 binary. Set `M0`, `M1_V13` and `GTDT` to the three local JSON files. Staging creates a fresh `build/surface-m2/checkpoint/` locally, refuses to overwrite an existing directory and never deploys to a device. The same internal-use terms apply.

```sh
# Linux
bash tools/surface-m2/prepare-kernel.sh --checkpoint-test build/surface-m2/k27
JOBS=8 bash tools/stage1-kernel/build-xnu-x1e.sh --surface-m2 \
  --verify-corecrypto refs/apple-corecrypto --with-pthread refs/apple-libpthread --checkpoint-test

# macOS
python3 tools/surface-probe/build.py --vhe
python3 tools/stage1-kernel/verify_stage1.py --board surface-pro-x2e --require-checkpoint
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case fallback
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case checkpoint
python3 tools/surface-m2/checkpoint.py --m0 "$M0" --m1 "$M1_V13" --gtdt "$GTDT"
(cd build/surface-m2/checkpoint && shasum -a 256 -c SHA256SUMS)
```

**Hardware cold boot [measured]** The Surface 2076 console displayed `SURFACE M2 PASS`, `CurrentEL=2 E2H=1 TGE=1 CPU=1 page=4096`, `arm_vm_init stage=3 crypto=4 GIC=1` and `CNTHP IRQ 26 count=13 CNTFRQ=19200000 Hz`. The kernel stopped before root discovery as designed. The owner confirmed that Windows booted normally after shutdown and removal of the external drive. This completes M2 hardware acceptance. The mount and EL0 results below are from separate QEMU tests.

## Native AMFI and PID 1 at EL0

[measured] The data-only control lacked AMFI. The isolated `--kc-test` uses k27's own kext startup and static trust cache initialization, without the verification archives above. Keeping AMFI dependencies and the security extensions including Sandbox, Quarantine, EndpointSecurity and AppleSystemPolicy produced AMFI and CoreEntitlements registration. The observer verifies callback addresses against their owning extensions, policy logs, corecrypto power-on self-tests and a cross-page read from read-only md0. The `amfi` case stops at `load_init_program` with zero external trust cache modules.

[upstream] `kc.py` uses scripts from the pinned DroidVM commit above to fetch the macOS 27.2 26B123 manifest and unencrypted vma2 kernelcache with range requests. It checks the member and decompressed digests, links up to twice and verifies actual segment addresses. The collection contains our XNU and 14 extensions. Each extension's `__TEXT_EXEC` matches its source byte for byte. Only the temporary QEMU tree gets the VM identity and a digest of the local build record.

[measured] PID 1 tests also require the Mac's local 26B131 `launchd`, `dyld` and matching OS static trust cache. The test checks the Apple signatures, identifiers, digests, manifest and cache membership for both arm64e slices and uses one original cache module unchanged. EFI compares the entire image and cache, refusing a damaged image or a changed or missing cache. No trust entries are added and permissive launch is off. Keep the generated header, both PID 1 EFI variants, collection, image and cache local to VM testing. Never commit, redistribute or stage them on the T5.

Use the baseline and `--root-test` builds above. Copy `kc-test/kc27.bin` and `kc-test/SurfacePid1.h` from the Mac under the same paths in `build/surface-m2/` on Linux. Copy back `kernel-surface-kc.macho`, `kc-test/{surface.kc,record.json}`, `efi-pid1/` and `efi-pid1-hcr/`. For the `amfi` case alone, omit the 26B131 inputs and both PID 1 EFI builds.

```sh
# macOS
python3 tools/surface-m2/kc.py fetch
python3 tools/surface-m2/tests/pid1.py

# Linux
bash tools/surface-m2/prepare-kernel.sh --kc-test build/surface-m2/k27
JOBS=8 python3 tools/surface-m2/kc.py build
bash tools/build-unixnu-efi.sh --surface-m2 --pid1-test
bash tools/build-unixnu-efi.sh --surface-m2 --pid1-hcr-test

# macOS
python3 tools/surface-m2/kc.py verify
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case amfi
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case pid1
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case pid1-hcr
python3 -m unittest discover -s tools/surface-m2/tests
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --with-k27 --with-root --with-kc --with-checkpoint
```

[measured] Three independent QEMU 11.2 boots recorded PID 1, 104 signed page checks each and 51–52 completed system calls at 18–19 distinct sites. The observer derives the load address from the first EL0 return and the `dyld` entry. It matches the `svc #0x80` instruction, the EL0-to-EL2 exception and ERET to the same ELR. After UEFI exit with translation and caches off, `pid1-hcr` sets and reads back `0x88000010`, executes the normal VHE transition and reaches the same checkpoint. This reproduces only the HCR input. QEMU does not emulate the Surface firmware or GICv4 here.

[measured] Observation ends in signed `dyld` at EL0. The kernel reported `vm_shared_region_start_address() returned 0x1`. This read-only fixture lacks the dyld shared cache and a full system volume. It does not establish entry to `launchd` main, child reaping, M3, desktop startup or hardware acceptance.

This result describes the M2 Apple dyld fixture. [M3](surface-m3.md) runs two separate static test programs and checks the child status independently.
