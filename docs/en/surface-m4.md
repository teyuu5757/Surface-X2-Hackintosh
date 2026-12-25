# M4 · SMP and usable memory

**Development rule** Before starting any feature, inspect [Guoguang’s upstream project](https://github.com/sqlsec/Snapdragon-Hackintosh). Check the target hardware revision, memory mappings and interface requirements against device logs where applicable. Distinguish measurements from assumptions. During initial bring-up, reuse compatible code directly and retain license notices. Record the revision, reused paths and any hardware differences that require changes.

**[measured] 2026-12-24 · Surface 2076 passed keys 4, 5 and 9. All six profiles passed in QEMU.** [M3](surface-m3.md) has one documented single-CPU hardware pass and a normal return to Windows. M4 continues to use native EL2, 4 KiB pages and a read-only RAM disk. CPU frequency control, internal NVMe, an APFS system volume and a desktop remain out of scope.

## Hardware acceptance

[measured] One photographed result per profile. Keys 4 and 5 used 4 GiB and reported second-core affinities `000100` and `010000` respectively. Both passed 2/2 in the kernel and userspace. Key 9 reported `registered=12 available=12`. Both clusters matched the device tree. The tester confirmed a normal return to Windows. Keys 6, 7 and 8 have simulator results only.

[measured] All three profiles tested on the Surface showed `SURFACE M4 PASS`. All 12 cores took timer interrupts, received cross-calls and ran bound workers. PID 1 reported 12,288 MiB and reaped 12 children with exit code 42 and signal 0.

## External media and test order

[inference] Use a verified external diagnostic drive. Keep a backup of the previous media and retain the Windows recovery entry. Select USB for one boot and leave BootOrder unchanged. After 10 seconds the menu defaults to M1 v1.3. Key `2` opens M2 and `3` opens single-CPU M3. Start with `4`. Select one profile per cold boot and advance only after a pass. Capture each result. Power off, unplug the drive and check that Windows starts normally.

| Key | Profile | Physical Surface CPU indices | Expected CPUs | Window | MiB at EL0 |
| --- | --- | --- | --- | --- | --- |
| 4 | A | 0, 1 in one group | 2 | 4 GiB | 4096 |
| 5 | B | 0, 6 across groups | 2 | 4 GiB | 4096 |
| 6 | C | 0–3, 6–9 | 8 | 4 GiB | 4096 |
| 7 | D | 0–11 | 12 | 4 GiB | 4096 |
| 8 | E | 0–11 | 12 | 8 GiB | 8192 |
| 9 | F | 0–11 | 12 | 12 GiB | 12288 |

[measured] This example shows the last lines of a simulated F boot. Each CPU must have a unique `aff`, at least 2 for `timer+`, at least 1 for `sgi+`, and `ipi=1 work=1`. Counts vary with load. PID 1 sleeps after printing the result to keep the screen visible.

```text
======== SURFACE M4   SMP + memory ========
PID=1 cpus=12 page=4096 RAM MiB=12288 check=3145740
EL0 probe + wait4 exit 42, signal 0: 12/12
SURFACE M4 PASS
```

[inference] For `firmware retained`, check all package digests first. Larger profiles can run out of contiguous conventional RAM. Record the refusal and keep the last successful result. If a boot stalls at `PSCI CPU_ON`, reboots unexpectedly or displays `FAIL`, capture the full screen with the CPU number, affinity, return code and last messages. Stop increasing the profile. Single-CPU M3 is available for comparison. A progress bar, missing report or wrong CPU count cannot establish a pass.

## Implementation and evidence

- [measured] The [profiles](../../tools/surface-m4/profiles.py) use M0, M1 and GTDT measurements. Aff2 identifies two groups of six CPUs, Aff1 identifies a CPU within a group and Aff0 is zero. GICD is at `0x17000000`. GICR starts at `0x17080000` with a stride of `0x40000`. B spans the redistributor frames of unselected CPUs. Both groups use the same SMP scheduling policy without assuming performance classes.
- [upstream] k27 boots each processor inside `ml_processor_register`. PSCI SMC64 CPU_ON reaches the [secondary entry](../../tools/surface-m4/secondary.inc), which checks EL2 and VHE, sets E2H and TGE, and keeps VM=0. The [driver patches](../../patches/xnu-surface-m4/) configure the local GIC, physical timer IRQ 26 and SGI 0 per CPU. The [kernel check](../../tools/surface-m4/surface_m4.inc) waits for registration, scheduler availability and the initial SGI. It binds one worker per CPU, sends cross-calls in a ring and checks the receiver, Aff2 through Aff0, timer progress and read-only root mount.
- [measured] [EFI](../../patches/efi/surface-m4/) checks [half-open ranges](../../tools/surface-m4/SurfaceRanges.h) before allocation and again before exiting boot services. One conventional RAM descriptor must cover the window and the prefix of its first 2 MiB block. After allocation one non-runtime loader code descriptor must own the same range. Reserved regions, aliases, GOP overlap, overflow and undersized ranges fail closed. The kernel gets only the contiguous window. CRCs detect mixed builds of the kernel and device tree. The RAM disk and the module identifying the two local programs are checked byte for byte.
- [measured] Under the small 4 KiB kernel layout the default compressor pool exhausts kernel virtual space at 12 GiB. M4 caps that pool at 4 GiB with `vm_compression_limit=1048576`. The first D, E and F QEMU runs of the final build showed 1,010,659, 2,043,137 and 3,074,348 managed pages. These counts include free pages and vary between boots. Memory outside the 12 GiB maximum test window remains unverified.
- [measured] The read-only `kern.surface_m4` value is `(MiB << 8) | CPUs` on success and zero on failure. [Test PID 1](../../tools/surface-m4/init.c) checks page size, CPU count, memory, read-only mount and kernel result. It forks one child per CPU. Each child writes and verifies 512 private pages, runs the M3 probe and reports through a pipe. The parent checks every PID, exit code 42, signal 0 and copy-on-write isolation. Bound kernel workers establish per-CPU execution. The scheduler places user processes.

## Local reproduction

[upstream] Complete the [M2](surface-m2.md) and [M3](surface-m3.md) toolchain, pinned inputs and local diagnostic packages first. Keep the M3 kernel, KC, EFI, generated header, programs and `diagnostic/`. Run commands from the repository root. Use authorized local inputs for internal tests. Keep artifacts out of Git and distribution.

1. Build a separate k27 DEVELOPMENT kernel and KC in a fresh directory on Linux. Retain the M3 header, build environment and kernel for the layout calculation.

```sh
bash tools/surface-m2/prepare-kernel.sh --m4 build/surface-m2/k27
JOBS=8 python3 tools/surface-m2/kc.py build --m4
```

2. Copy `kernel-surface-m4.macho` and `kc/` from `build/surface-m4/` to the same relative paths on the Mac. Use Xcode to build the programs, six device trees and matching header.

```sh
python3 tools/surface-m2/kc.py verify --m4
python3 tools/surface-m4/ramdisk.py
```

3. Copy `build/surface-m4/SurfaceM4.h` to the same path on Linux and build EFI.

```sh
bash tools/build-unixnu-efi.sh --surface-m4
```

4. Copy `build/surface-m4/efi/` back to the Mac. Reuse the M3 measurement and AArch64 EDK2 firmware variables. Use `--qemu` to specify a QEMU 11.2 executable.

```sh
python3 -m unittest discover -s tools/surface-m4/tests
python3 tools/surface-m4/diagnostic.py --m0 "$M0" --m1 "$M1_V13" --gtdt "$GTDT"
(cd build/surface-m4/diagnostic && shasum -a 256 -c SHA256SUMS)
python3 tools/surface-m4/tests/run_qemu.py "$EDK2_CODE" --repeat 2 --hold 68
```

[measured] The [packager](../../tools/surface-m4/diagnostic.py) refuses to overwrite an existing directory. Append `--verify` to the packaging command to check a previous build. Regenerate the header, EFI and package after rebuilding the kernel, userspace or trees. It preserves M1, M2 and M3 files, replaces the shared loader and menu and adds the M4 files.

[measured] The [suite](../../tools/surface-m4/tests/) covers 14 host tests. The emulator boots a temporary read-only copy and checks native kernel services, read-only root, per-CPU evidence and EL0 result registers. Logs and screenshots are in `build/surface-m4/logs/`. QEMU uses virt GICv4, consecutive Aff0 IDs and logical grouping.

[measured] The command above boots 25 times. It tests each profile twice, observes one boot for 68 seconds without a debugger, checks all three earlier entries and exercises nine refusal cases. Damaged kernel, RAM disk or module, wrong arguments, missing RAM disk or tree, swapped trees of the same or different window sizes, and insufficient RAM all led to refusal before exiting boot services. Six additional F boots also passed. Five of eight F boots with register checks waited for late CPUs.
