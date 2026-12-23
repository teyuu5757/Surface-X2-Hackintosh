# M5 · USB storage and macOS 27.3 boot

**[measured] 2026-12-24 · Surface 2076 passed the USB route check. QEMU mounted the sealed System snapshot and reached Apple's `launchd`. Desktop acceptance remains open.** This stage reuses [M4](surface-m4.md) with native EL2 VHE, 12 CPUs, a 12 GiB memory window and 4 KiB pages.

## Surface results and test procedure

[measured] The T5 has one M5 entry. Select it with `1`, Enter or the 10-second timeout. The nine previous entries and their dedicated files have been removed from the drive. Their build tools remain in Git. The packager only creates local directories. Before deploying, back up both GPT copies and the entire FAT32 boot partition on the external disk. Verify the model, capacity and partition layout. Leave the internal drive, firmware partitions and BootOrder untouched.

| Build | Result and scope |
| --- | --- |
| v1 | [measured] Stopped at `stage=3` before scanning. The program incorrectly limited the table to 128 entries. |
| v2 | [measured] `M5 ROUTE PASS`. URS0 at `0x0a600000` reported a connection mask of 2. Of 186 slots, 17 were valid. SID `0x1420` matched only slot 3, with `SMR=80001420` and `S2CR=03000003`. Four other routes share CB3. The root device was `md0`. |
| v3 | [measured] `M5 T5 READ INCOMPLETE` at stage 7. No bank was selected and no DMA buffers were mapped. |
| v3.1 | [measured] `stage=7 step=2`. Six banks had routes. The other 104 were disabled and skipped for nonzero TTBRs. No route switched and no disk read started. The owner confirmed Windows booted normally. |
| v3.2 | [measured] Selected CB106. At `step=0x14`, TCR2 returned `0x38061` after a write of `0x38001`. The saved values were restored. |
| v3.3 | [measured] CB106 passed TCR2 and table checks. At `step=0x21` SCTLR returned `0x27` after a write of `0x1027`. The screen showed `restored=1` and the route still addressed CB3. Windows SSH was available afterwards. |
| v3.4 | [measured] The T5 has one boot entry. All ten files read back correctly. Both GPT copies remained unchanged. The hardware read remains unconfirmed. |

[measured] In v3.1 the hexadecimal field `TTBR=00000068` counts excluded banks. The TTBR check preceded fault inspection, so `faults=0` tells us nothing about faults on those banks. Windows reported 20 physical memory ranges ending at or below the 48 GiB boundary.

[measured] v3.2 first excludes routed, enabled, faulted or synchronizing banks, then reserves any nonzero TTBR that could point into the low 64 GiB. It rechecks state before writing and reads back each change. On failure, check `want`, `got` and `restored`. Host tests reproduce the counts with two synthetic address sets and inject failures at ten register writes. On the tablet v3.2 selected CB106.

[upstream] [Arm SMMUv2 chapter 16](https://kib.kiev.ua/x86docs/ARM/SMMU/IHI0062D_c_system_mmu_architecture_specification.pdf#page=338) specifies when TBI0 and TBI1 apply. [ASIDPNE](https://kib.kiev.ua/x86docs/ARM/SMMU/IHI0062D_c_system_mmu_architecture_specification.pdf#page=318) is a broadcast invalidation hint. On the measured 40-bit input bus, v3.4 accepts only the two TCR2 values above and selects a 4 KiB granule. It reserves an unused nonzero VMID and requires an exact SCTLR readback of `0x27` before switching URS0.

[upstream] The [SMMUv2 register definitions](https://codebrowser.dev/linux/linux/drivers/iommu/arm/arm-smmu/arm-smmu.h.html) place NUMSMRG in the low eight bits of ID0. The route build checks the extent of each array. The active build requires the measured URS0, a halted host and the exact route. It preserves CB3, searches for an unused bank and directs only that stream to a private IOMapper. The 32 MiB device address window starts empty. Only pages belonging to submitted transfers can be mapped. The driver stops if no bank is available or a check fails.

[inference] Taking over the controller may hang the machine. Connect only the T5 to the original port. Shut down fully. Hold Volume Down and press Power, then release Volume Down at the Surface logo. Wait about 30 seconds after `URS0 STORAGE`. Photograph the fields from `host` through the result. If nothing changes for 90 seconds, capture the last screen. Power off before unplugging the drive and confirm Windows boots. Only `M5 T5 READ 8192 PASS` confirms the diagnostic opened the whole USB disk read-only, checked GPT and both FAT copies, then read all of `M5CHECK.BIN`. This test does not install macOS.

## Build and test

[measured] Complete the [M2](surface-m2.md), [M3](surface-m3.md) and [M4](surface-m4.md) builds first. The kernel collection uses pinned 27.2 26B123 vma2 providers. The system and three trust caches come from 27.3 26C60. Keep machine reports, images, vendor inputs and outputs under local `build/`. Collect topology in an elevated Windows PowerShell session.

```powershell
powershell.exe -NoProfile -File .\tools\surface-m5\Collect-Usb.ps1 | Out-File -Encoding utf8 .\windows.json
```

Place the report at `build/surface-m5/windows.json` on the Mac. Run the following on macOS.

```bash
bash tools/surface-m5/export-headers.sh
python3 -B tools/surface-m5/board.py build/surface-m5/windows.json
python3 -B -m unittest discover -s tools/surface-m5/tests
```

Copy `headers/` and `windows.json` to the same paths in the Linux environment with the pinned references. Preserve earlier outputs before building a new kernel and three separate collections.

```bash
bash tools/surface-m2/prepare-kernel.sh --m5
python3 -B tools/surface-m5/collection.py --virt --build-kernel
python3 -B tools/surface-m5/collection.py --usb build/surface-m5/windows.json
python3 -B tools/surface-m5/collection.py --storage build/surface-m5/windows.json
```

Copy `kernel-surface-m5.macho` and the `m5.kc` and `record.json` pairs from `virt/`, `surface/` and `storage/` back to the Mac at the same paths. Generate the RAM disks and headers.

```bash
python3 -B tools/surface-m5/package.py build --virt
python3 -B tools/surface-m5/package.py build --usb build/surface-m5/windows.json
python3 -B tools/surface-m5/package.py build --storage build/surface-m5/windows.json
```

Return each `SurfaceM5.h` to the corresponding Linux directory. Build each EFI variant.

```bash
bash tools/build-unixnu-efi.sh --surface-m5-virt
bash tools/build-unixnu-efi.sh --surface-m5
bash tools/build-unixnu-efi.sh --surface-m5-storage
```

Copy each `efi/` directory back to the Mac. Preserve any existing `diagnostic/` first. For existing packages replace `stage` with `verify`. Use only the matching hardware package on the Surface. The `virt*` directories are for QEMU.

```bash
python3 -B tools/surface-m5/package.py stage --virt
python3 -B tools/surface-m5/package.py stage --usb build/surface-m5/windows.json
python3 -B tools/surface-m5/package.py stage --storage build/surface-m5/windows.json
python3 -B tools/surface-m5/tests/run_qemu.py "$EDK2_CODE" --timeout 160
```

[measured] Seventeen host tests exercise mapping, rollback, topology, corrupt media and snapshots. Nine QEMU boots cover normal readback, corrupt data, missing disk, missing mouse, missing controller and four mismatched inputs. QMP injects F12 and relative pointer motion. These checks cover USB reports. Desktop event delivery is still untested.

[measured] Test file readback in a single hardware run. First replay the T5 backup locally. Supply a ZIP and a matching `.hash` file containing its hexadecimal SHA-256 digest. The ZIP holds only `primary.bin` (first 34 sectors), `secondary.bin` (last 33 sectors) and `esp.bin` (512 MiB). The command creates a temporary sparse disk and leaves the backup read-only. The v3.4 model read 62 sectors and released every mapping. QEMU separately read 8192 bytes from the same backup over virtual xHCI. The physical DWC3 and SMMU still need confirmation.

```bash
python3 -B tools/surface-m5/tests/run_qemu.py "$EDK2_CODE" --timeout 160 --t5-backup "$T5_ZIP"
```

## System image

[measured] Use an Apple silicon Mac, your own 26C60 IPSW and new output directories. The installer creates a 96 GiB sparse image. The read-only checks cover both GPT copies, iSC, System, Data, Preboot, the volume group, sealed snapshot, active signed manifest and trust caches. Keep the VM stopped during inspection.

```bash
B=build/surface-m5
T=tools/surface-m5
xcrun swiftc "$T/install.swift" -o "$B/install"
codesign --force -s - --entitlements "$T/virtualization.plist" "$B/install"
"$B/install" "$IPSW" "$B/vm-26C60"
D="$B/vm-26C60/disk.img"
python3 -B "$T/system_image.py" "$D" "$IPSW" "$B/verified"
python3 -B "$T/virt_apfs.py" "$D" --metadata "$B/verified"
```

[upstream] The [installed boot properties](https://github.com/Snapintosh/Snapintosh/blob/main/docs/FULL-INSTALL.md) distinguish the System volume, volume group and root snapshot. This profile omits the RAM disk and forwards the installer's signed material to APFS. Copy `virt-apfs/SurfaceM5.h` to Linux, run `bash tools/build-unixnu-efi.sh --surface-m5-virt-apfs`, then return the corresponding `efi/` directory to the Mac.

```bash
python3 -B "$T/virt_apfs.py" "$D" --metadata "$B/verified" --verify
python3 -B "$T/tests/run_apfs.py" "$EDK2_CODE" "$D" --metadata "$B/verified"
python3 -B "$T/tests/run_apfs.py" "$EDK2_CODE" "$D" --metadata "$B/verified" --clone --seconds 42 --timeout 150
```

[measured] The image is read-only by default. With `--clone`, only the disposable block device permits writes. The 70-member collection validated the root hash in QEMU. The kernel confirmed that the sealed System snapshot was the read-only root (`stage=2`) and mounted separate Preboot and Data volumes read-only by role from the same volume group (`roles=3`). Apple's `launchd` ran as PID 1. No panic appeared for 42 seconds after mount.

[measured] The screen stopped at `libignition`. Repeated paused samples showed the PID 1 thread waiting in an AppleImage4 `sysctl` call. The AppleImage4 startup thread was waiting for `IOAESAccelerator`. AMFI threads were also waiting for `AKSKernelServices` and `AppleCredentialManager`. The Apple AES driver in the source VM collection matches `aes,s8000`. The Surface device tree does not advertise this hardware. The tablet diagnostic still runs on `md0`, so these waits are VM observations only.

Writable Data, WindowServer, software rendering, hardware keyboard and mouse input, a 30-minute light workload and three cold boots remain unverified.
