# M3 · Boot PID 1 from a read-only RAM disk

**Development rule** Before starting any feature, inspect [Guoguang’s upstream project](https://github.com/sqlsec/Snapdragon-Hackintosh). Check the target hardware revision, memory mappings and interface requirements against device logs where applicable. Distinguish measurements from assumptions. During initial bring-up, reuse compatible code directly and retain license notices. Record the revision, reused paths and any hardware differences that require changes.

**[measured] 2026-12-24 · M3 functional test passed on the Surface and in QEMU.** [M2](surface-m2.md) stopped before root discovery on the Surface. M3 reaches EL0 and exercises `fork`, `execve`, a pipe and `wait4`. It targets Surface 2076 with native EL2, one CPU, 4 KiB pages and a 4 GiB memory window. The build has no internal NVMe driver, APFS system volume or desktop.

[measured] One hardware photo shows `SURFACE M3 PASS`, a read-only root, PID 2 reaped by PID 1, exit code 42 and signal 0. The owner confirmed a normal return to Windows. Three consecutive hardware cold boots remain unverified. The three QEMU boots below are independent of this count.

## Console and hardware acceptance

[measured] Three independent QEMU boots produced the following result. The kernel assigns the child PID. Its value must agree across all reports.

```text
init pid=1  hw.ncpu=1  hw.pagesize=4096
statfs64 /  type=mockfs  root=1  readonly=1
Surface M3: PID 1 reaped pid=2 status=0x2a00
fork pid=2  /probe.bin pid=2  ppid=1
wait4 pid=2  exit_code=42  sig=0
SURFACE M3 PASS
```

[inference] Use verified external media for a supervised one-time boot. Keep Windows, recovery entries and a backup of the original media. The menu defaults to M1 v1.3 after 10 seconds. Press `2` for M2 or `3` for M3. PID 1 sleeps after printing the result so it remains visible. Capture the full result, power off, remove the external drive and verify that Windows starts normally. For an optional stability check, keep a separate record of three consecutive cold boots. If the test reports `FAIL`, restarts unexpectedly or stalls, record the final screen and stop the series. Leave BootOrder and the internal disk untouched.

| Last visible output | What to check [inference] |
| --- | --- |
| `firmware retained` | Verify all checksums and check that the menu, ADT, driver, KC and disk belong together. |
| `BSD root: md0` without PID 1 | Capture the output around `/sbin/launchd`, AMFI messages and any panic. |
| `statfs64` failure | `1` indicates missing root or read-only flags, `2` a different filesystem type and a negative number a syscall error. |
| `wait4` or probe failure | `120` means bad cross-page data, `121` wrong parent or child, `122` a pipe write failure, `126` a descriptor duplication failure and `127` an exec failure. Any nonzero signal also fails. |

## Boot path and scope

- [measured] The KC includes a separate k27 DEVELOPMENT kernel and 14 extensions. The [M2 linker checks](../../tools/surface-m2/kc.py) compare each extension's `__TEXT_EXEC` byte for byte with its pinned input. The [wait4 observer](../../patches/xnu-surface-m3/) records the PID and status after reaping, leaving syscall results unchanged.
- [measured] Read-only N4KROOT contains two static programs built from this repository. [Test PID 1](../../tools/surface-m3/userspace/init.c) occupies `/sbin/launchd` without depending on Apple's launchd, dyld or shared cache. It verifies the root mount via `statfs64` and reads the [probe's](../../tools/surface-m3/userspace/probe.c) PID, PPID, CPU count and page size over a pipe. The kernel reads eight bytes across the page boundary at offset 4092 through VFS. The probe checks both parts of the mapped pattern too.
- [measured] Both programs use local ad hoc signatures and 4 KiB SHA-256 CodeDirectories. The dedicated 80-byte static trust module contains just the two CDHashes from this build. [EFI](../../patches/efi/surface-m3/) checks the disk and module byte for byte. The development environment reports developer mode enabled, AMFI and Sandbox loaded and a zero permissive launch flag. These checks provide neither an Apple signature nor production security certification.
- [measured] The [device tree](../../tools/surface-m3/surface_tree.py) keeps the Surface GICD at `0x17000000` and boot CPU GICR at `0x17080000` and omits VM identities. A SHA-384 digest of the build records identifies the local build. Only temporary QEMU copies use the virt GIC layout. The emulator does not reproduce the Surface firmware or GICv4.

## Local reproduction

[upstream] Follow the [M2 guide](surface-m2.md) for pinned sources, the Linux toolchain, baseline kernel, M2 console diagnostic, M1 v1.3 and applicable licenses. Run commands from the repository root. Use locally obtained, authorized inputs for internal validation only. Keep generated binaries out of Git and distribution, and keep M2 VM fixtures off physical boot media.

1. On a Mac with Xcode, prepare the KC input and build the test programs. This path does not read the host OS trust cache.

```sh
python3 tools/surface-m2/kc.py fetch
python3 tools/surface-m3/build.py
```

2. Copy `build/surface-m2/kc-test/kc27.bin` and `build/surface-m3/SurfacePid1.h` to the same paths on Linux. Start with a fresh `build/surface-m3/kernel-el2`. Preserve any older staging directory first.

```sh
bash tools/surface-m2/prepare-kernel.sh --m3 build/surface-m2/k27
JOBS=8 python3 tools/surface-m2/kc.py build --m3
bash tools/build-unixnu-efi.sh --surface-m3
```

3. Copy `kernel-surface-m3.macho`, `kc/` and `efi/` from Linux back to the same paths under `build/surface-m3/` on the Mac. Point `M0`, `M1_V13` and `GTDT` at the three local JSON captures and `EDK2_CODE` at AArch64 EDK2 firmware. Use QEMU 11.2. The optional `--qemu` argument selects its executable.

```sh
python3 -m unittest discover -s tools/surface-m3/tests
python3 tools/surface-m2/kc.py verify --m3
python3 tools/surface-m3/media.py --m0 "$M0" --m1 "$M1_V13" --gtdt "$GTDT"
(cd build/surface-m3/diagnostic && shasum -a 256 -c SHA256SUMS)
python3 tools/surface-m3/tests/qemu.py "$EDK2_CODE" --repeat 3 --hold 68
```

[measured] The [packager](../../tools/surface-m3/media.py) builds only `build/surface-m3/diagnostic/` and refuses to overwrite it. Append `--verify` to the same packaging command to recheck an existing directory. Rebuild EFI and the package after changing the programs. The tests use a temporary read-only FAT volume and save results under `build/surface-m3/logs/`.

[measured] The [suite](../../tools/surface-m3/tests/) passed 13 host tests and 14 QEMU boots. Three M3 boots used an execution breakpoint to compare EL0 results with the kernel's reaping record. One more ran without a debugger and checked the report and timer at 1, 34 and 68 seconds. Two boots covered M1 and M2. The other eight rejected a corrupt disk, an incorrect or absent module, missing or stale address slots, wrong arguments, a missing initrd or the wrong kernel type before exiting firmware services.
