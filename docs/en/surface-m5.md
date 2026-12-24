# M5 · USB storage and macOS 27.3 boot

**[measured] 2026-12-24 · Surface 2076 read the test file from the T5. The 26C60 desktop build mounted the live System, Preboot and Data volumes in QEMU, launched Apple's `launchd` and registered the TimeSync clock.** This stage reuses [M4](surface-m4.md) with native EL2 VHE, 12 CPUs, a 12 GiB memory window and 4 KiB pages.

## Boot flow comparison

M5 uses software compatibility and a locally prepared system image to evaluate a usable desktop. The functional checks cover WindowServer, USB keyboard and mouse input, APFS Data reads and writes, and sustained operation.

[upstream] The Snapdragon-Hackintosh 26C60 desktop flow starts at Insyde UEFI, runs UniXNU and DarwinBoot, and hands off to EL1 XNU under Gunyah. Apple's installer creates the original disk. The hardware desktop uses a copy prepared for the hosted flow and a development compatibility configuration. [Upstream boot flow](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/359899021b9aefd60f2b47acd942dbb0fc907efa/docs/en/architecture.md#L5-L16) · [Upstream disk preparation](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/359899021b9aefd60f2b47acd942dbb0fc907efa/docs/en/install.md#L118-L129)

[measured] The Surface 26C60 EL2 diagnostic in QEMU mounted System, Preboot and Data and started `launchd`. AppleImage4 accepted the Cryptex signature, identity and version policy. During the subsequent anti-replay evaluation, it reported `unable to obtain previous stage digest` and refused the graft. A separate `pid1-hcr` rerun completed 104 signed-page checks at EL2 and ran Apple's signed `dyld`. That rerun covers userspace code signing.

[inference] The signed-boot diagnostic above is kept as a historical experiment. M5 follows the upstream compatibility route: the preparation script unseals the System volume and stages the OS and App cryptex contents on Preboot, and the kernel mounts the unauthenticated root with `lp-sip0` and mounts Preboot before `launchd`. dyld finds the shared cache in the staged files, so no Cryptex graft, ignition blob or previous-stage digest is ever requested. This path is identical at EL1 and EL2. Apple documents how iBoot publishes the Cryptex manifest measurement that the retired experiment tried to satisfy. [Apple LocalPolicy documentation](https://support.apple.com/en-gb/guide/security/secc745a0845/web)

## 26C60 desktop compatibility diagnostics

[upstream] The desktop build uses the original Snapdragon-Hackintosh 26C60 vma2 collection and macOS 27.3 disk preparation, including [xnulinux's disk preparation script](https://github.com/AFK-surf/xnulinux/blob/4dd4027498bb24ceaf84b9903b94004a89b9d973/scripts/mk-macvm-disk.sh). The script copies the Cryptex contents into Preboot, adds missing libraries to the live System and installs the CPU Metal bundle and local test account.

[measured] Both 26C60 collections contain 106 members. The retained Apple driver code matches the original collection. Software AES, EAN, CPU Metal and Ethernet use the upstream implementations and metadata. The original `X1ENVMeBlock` identifies its storage as `Virtual Interface` and `Internal`. Surface publishes the same properties on the two GPT-identified boot partitions under its USB controller to select the original live APFS mount path. In QEMU, Preboot and Data mounted read-write and a 4096-byte Data marker was read back. The upstream TimeSync matching configuration waits for `X1EEthernet` to publish its built-in en0. QEMU confirmed that the clock manager registered with this driver included. Tests run offline.

[measured] The original Surface scanout port panicked at `IOMobileFramebufferLegacy::dropSwap_gated + 0x100` on WindowServer's first empty swap. With the upstream queue completion logic restored, the guest completed the first empty swap and continued running for over six minutes. The same GOP driver's completed-surface reuse and held swap notifications are also included in the desktop build.

[measured] WindowServer's first 800×600 surface used `&BGA`, with a 3328-byte row and four-byte elements in plane 0. Reusing the original GOP driver's linear plane handling produced the first BGRA scanout, including the graphical Apple boot progress indicator. The single-USB-disk guest also read back the Data marker after the scanout run.

[upstream] [DroidVM's first-login notes](https://github.com/Droid-VM/macOS-DroidVM/blob/68afa90f8a39b41d1dfbfc30572a0a3b71986007/TODO.md) describe a delayed workspace start when loginwindow holds the graphical session. The disk preparation can apply the original one-shot `--run` job to a separate prepared image. It waits for the local test user's GUI session, allows 120 seconds for normal launch, and calls `launchctl kickstart` for any missing Dock, Finder or SystemUIServer agent. [measured] In QEMU, all three agents started through this job.

[measured] The subsequent 80-minute diagnostic boot completed the account updater and loginwindow reported `ContinueAfterDesktopReady`. The USB mouse moved the visible pointer, and keyboard shortcuts opened Finder's Go to Folder panel and a Finder window. The offline Data marker readback passed after the run. Finder's LaunchServices database was seeding during the run, and WallpaperAgent reported a timeout creating the aerial wallpaper.

[measured] One concurrent 12-vCPU TCG run reached a ticket spinlock timeout during first-login service startup, at guest time 2743 seconds. [upstream] DroidVM applies `ml-timeout-lock-scale=40` and `ml-timeout-debug-ack-scale=100` for host-scheduled vCPUs. The Surface QEMU package now uses both arguments. [DroidVM startup arguments](https://github.com/Droid-VM/macOS-DroidVM/blob/68afa90f8a39b41d1dfbfc30572a0a3b71986007/scripts/droidvm-app.py).

[measured] The first-login prepared single-USB image reached the end of the graphical startup progress bar after about 23 minutes of TCG wall time. The Dock appeared after 27 minutes. The run reported `LoginComplete`, displayed the Finder menu and full Utilities directory, moved the pointer and entered characters in Spotlight using the virtual USB keyboard. It ran for 80 minutes before the operator stopped it, with no observed kernel panic and a successful independent 4096-byte Data marker readback. During the first-login services' initialization, application icon and Spotlight indexing were slow, and the Keyboard Setup Assistant opened for QEMU keyboard 0627:0001.

[measured] A second boot of a disposable copy with the initialized Data volume and the original keyboard-type preference for QEMU 0627:0001 also reached `LoginComplete`. The upstream one-shot task launched Terminal through `open`. At 44 minutes of TCG wall time, the stock macOS wallpaper, Dock, status menu and software-rendered pointer were all visibly displayed.

[measured] During interactive observation, Terminal displayed the local zsh prompt. Virtual USB keyboard input executed `echo surface-m5-desktop>m5-gui.txt`, `cat m5-gui.txt` and `sync`. Terminal displayed the expected text, and a separate read-only clone of the guest disk independently verified the exact file bytes and the 4096-byte Data marker. Terminal's 39507-byte preferences file and a zsh session record were also created on the guest Data volume.

[measured] The interactive run stopped before the 30-minute acceptance interval finished. The file readback above used a read-only clone taken during the run.

[measured] To reduce the initial account migration work under TCG, a separate copy of the original installer disk was initialized with xnulinux's `tools/hosted/gui-user.py` and booted through Apple's Virtualization.framework. Its stock desktop appeared after 45 seconds. The clone's GPT and APFS Data volume passed verification after the VM stopped. Use a stock installed VM disk with the same 26C60 volume group and the local first-login work completed as the `SRC` for the original preparation script.

### Diagnostic image build record

Use the original 26C60 IPSW and install and verify the disk as described in the system-disk section below. Retain the installer image and `verified/`. On the Mac, run the upstream preparation script with the absolute path to xnulinux's `XnuCpuMetal.bundle` (v2026.12.7 in the measured build) in `GPU`. For a first-login installer copy, set `SRC_DISK` to its absolute disk image path.

```bash
B="$PWD/build/surface-m5"
T="$PWD/tools/surface-m5"
mkdir -p "$B/empty-apps"
sudo -v
(
  umask 022
  cd refs/AFK-surf_xnulinux
  SRC="${SRC_DISK:-$B/vm-26C60/disk.img}" OUT_DIR="$B/macvm-original" \
    GPU="$GPU" APPS="$B/empty-apps" \
    bash scripts/mk-macvm-disk.sh
)
python3 -B "$T/desktop.py" "$B/macvm-original/mac.img" --workspace-copy "$B/macvm-workspace"
D="$B/macvm-workspace/mac.img"
python3 -B "$T/desktop.py" "$D" --identity-only
```

Reuse the M2–M5 source, toolchain and SDK headers in the Linux build environment. Supply the original 26C60 vma2 kernelcache (`build/26C60/kc-26C60-vma2.bin`), private `26C60/machine.env` and the measured URS0 report containing the SMMU length field (`v35probe.json` in this build). Use the same IONetworkingFamily-188 headers as the upstream build.

```bash
git clone --depth 1 --branch IONetworkingFamily-188 \
  https://github.com/apple-oss-distributions/IONetworkingFamily.git build/IONetworkingFamily-188
export X1E_KC_PROFILE=26C60
bash tools/surface-m2/prepare-kernel.sh --m5
python3 -B tools/surface-m5/collection.py --virt-apfs --build-kernel
python3 -B tools/surface-m5/collection.py --storage "$USB_REPORT"
```

Copy the kernel and both sets of `m5.kc` and `record.json` under `build/surface-m5/26C60/` back to the Mac at their original paths. Generate the matching boot arguments and device trees.

```bash
python3 -B "$T/desktop.py" "$D" --virt
python3 -B "$T/desktop.py" "$D" --storage "$USB_REPORT"
```

Copy each `SurfaceM5.h` to the corresponding Linux directory and build the EFI binaries.

```bash
X1E_KC_PROFILE=26C60 bash tools/build-unixnu-efi.sh --surface-m5-virt-apfs
X1E_KC_PROFILE=26C60 bash tools/build-unixnu-efi.sh --surface-m5-storage
```

Return their `efi/` directories to the Mac and create the two single-entry ESPs. Retain any existing output directories first.

```bash
python3 -B "$T/desktop.py" "$D" --virt --stage "$B/26C60/virt-apfs/esp"
python3 -B "$T/desktop.py" "$D" --storage "$USB_REPORT" --stage "$B/26C60/storage/esp"
cp -c "$D" "$B/26C60/storage/surface-m5-26C60.img"
cp -c "$D" "$B/26C60/virt-apfs/mac-26C60-virt.img"
```

Run the following on the shared image copies in a Linux environment with `sgdisk` (gdisk) and `mtools` installed. The assembler preserves the three installer GPT partitions and their identifiers, appends a 512 MiB ESP and verifies every boot file by reading it back.

```bash
python3 -B tools/surface-m5/desktop_disk.py "$D" "$B/26C60/storage/surface-m5-26C60.img" "$B/26C60/storage/esp"
python3 -B tools/surface-m5/desktop_disk.py "$D" "$B/26C60/virt-apfs/mac-26C60-virt.img" "$B/26C60/virt-apfs/esp"
```

On the Mac, record the SHA-256 digest of the Surface diagnostic disk image.

```bash
(cd "$B/26C60/storage" && shasum -a 256 surface-m5-26C60.img > surface-m5-26C60.img.sha256)
```

QEMU boots from the ESP on the virtual USB image itself. The test runner permits writes only to a disposable clone.

```bash
python3 -B tools/surface-m5/tests/run_desktop.py "$EDK2_CODE" "$B/26C60/virt-apfs/mac-26C60-virt.img" --timeout 2400 --seconds 1800
```

For interactive acceptance, add `--gui --timeout 7200` to the test command. The runner accepts JSON batches of QMP USB keyboard and mouse events in its output directory's `events.json`. After confirming the visible desktop and USB interaction, create `desktop-ready` in the local output directory to start the stability interval. During that interval, use the guest's keyboard to write `surface-m5-desktop` followed by a newline to `~/m5-gui.txt`. The runner verifies the file by mounting the stopped guest's Data volume read-only.

### Hardware acceptance

Hardware acceptance uses the same upstream compatibility image that reached the desktop in QEMU. The earlier requirement that the Surface image pass signature and anti-replay verification is dropped: the upstream desktop flow boots an unsealed root and never exercises the graft path. Results from the current 26C60 image are recorded under desktop compatibility diagnostics.

[inference] Use a dedicated T5 with 512-byte logical sectors for hardware testing. Before imaging the entire drive, back up both existing GPT copies, the complete old ESP and all data, and verify the destination model and capacity. Relocate the backup GPT to the end of a larger destination drive. Use the measured URS0 port and a one-time USB boot by holding Volume Down and Power. Preserve the existing BootOrder and Windows/Linux recovery entries.

Hardware acceptance requires three cold boots to the desktop, functional WindowServer software composition, USB keyboard and mouse operation, readback of a newly created Data file, 30 minutes of light use and successful return to Windows.

## Historical Surface diagnostic results

[measured] The T5 has one M5 entry. Select it with `1`, Enter or the 10-second timeout. The nine previous entries and their dedicated files have been removed from the drive. Their build tools remain in Git. The packager only creates local directories. Before deploying, back up both GPT copies and the entire FAT32 boot partition on the external disk. Verify the model, capacity and partition layout. Leave the internal drive, firmware partitions and BootOrder untouched.

| Build | Result and scope |
| --- | --- |
| v1 | [measured] Stopped at `stage=3` before scanning. The program incorrectly limited the table to 128 entries. |
| v2 | [measured] `M5 ROUTE PASS`. URS0 at `0x0a600000` reported a connection mask of 2. Of 186 slots, 17 were valid. SID `0x1420` matched only slot 3, with `SMR=80001420` and `S2CR=03000003`. Four other routes share CB3. The root device was `md0`. |
| v3 | [measured] `M5 T5 READ INCOMPLETE` at stage 7. No bank was selected and no DMA buffers were mapped. |
| v3.1 | [measured] `stage=7 step=2`. Six banks had routes. The other 104 were disabled and skipped for nonzero TTBRs. No route switched and no disk read started. The owner confirmed Windows booted normally. |
| v3.2 | [measured] Selected CB106. At `step=0x14`, TCR2 returned `0x38061` after a write of `0x38001`. The saved values were restored. |
| v3.3 | [measured] CB106 passed TCR2 and table checks. At `step=0x21` SCTLR returned `0x27` after a write of `0x1027`. The screen showed `restored=1` and the route still addressed CB3. Windows SSH was available afterwards. |
| v3.4 | [measured] On the Surface, `stage=5 step=0x30`, URS0 switched to CB106. 35 mappings, 89 polled deliveries, no rejections or SMMU faults. `PORT2=0x0e001663`, `USB=0 disks=0`. No file read. Windows booted normally afterwards. |
| v3.5 | [measured] `M5 T5 READ 8192 PASS` on the tablet. U0 observed after one wake request, `PORT2=0x0e001603`. One USB device, storage interface, SCSI device, block device and whole disk. 63 sector reads, `lastLBA=0x9e07`, `file=1`. No read errors, rejected mappings or SMMU faults. |

[measured] The tablet ran the storage build from commit `2d6d21f`, rooted on `md0`. One cold boot established read-only access. Hardware APFS, writes and keyboard or mouse input remain unverified.

[upstream] [xHCI 4.19.1.1.12](https://www.intel.cn/content/dam/www/public/us/en/documents/technical-specifications/extensible-host-controler-interface-usb-xhci.pdf#page=318) defines USB 3 suspend and host-initiated resume. [inference] The final v3.4 photograph shows a connected port in U3. The timing of the suspend is unknown.

[measured] v3.5 checks speed ID 5 and five consecutive U3 samples on URS0 port 2 alone. It rechecks the controller, route and fault status before requesting U0, preserving power and wake enables. Requests are at least 250 polls apart, up to eight attempts. The first whole disk observation ends the intervention. `PLSmask` records observed link states by bit. `wakes` counts requests and `U0` counts observations of U0 following those requests. `ifaces`, `mass`, `SCSI` and `blocks` show driver attachment. `reads`, `lastLBA` and `readErrors` track sector reads. All values are hexadecimal.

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

[measured] QEMU now uses `IOUSBHostHIDDevice`, `IOHIDInterface` and `IOHIDEventDriver` for the keyboard and mouse. The RAM disk diagnostic observes the parsed HID elements without opening either USB interface. It saw F12 press and release, relative mouse movement in both directions and an 8192-byte file read in the same boot. All 12 USB cases passed, including missing devices, unrelated or incomplete input, corrupt media and four mismatched boot files. Desktop delivery and physical input remain untested.

[measured] Test file readback in a single hardware run. First replay the T5 backup locally. Supply a ZIP and a matching `.hash` file containing its hexadecimal SHA-256 digest. The ZIP holds only `primary.bin` (first 34 sectors), `secondary.bin` (last 33 sectors) and `esp.bin` (512 MiB). The command creates a temporary sparse disk and leaves the backup read-only. The v3.4 model read 62 sectors and released every mapping. QEMU separately read 8192 bytes from the same backup over virtual xHCI. The updated v3.5 backup required 63 sectors for the same 8192-byte check. The Surface matched the v3.5 backup replay for sector count and file verification.

```bash
python3 -B tools/surface-m5/tests/run_qemu.py "$EDK2_CODE" --timeout 160 --t5-backup "$T5_ZIP"
```

## System image

[measured] Use an Apple silicon Mac, your own 26C60 IPSW and new output directories. The installer creates a 96 GiB sparse image. The read-only checks cover both GPT copies, iSC, System, Data, Preboot, the volume group, sealed snapshot, active signed manifest and trust caches. Keep the VM stopped during inspection.

Separately run `python3 -B tools/surface-m5/collection.py --virt-apfs` on Linux and return `virt-apfs/m5.kc` and `virt-apfs/record.json` to the same paths on the Mac. Keep these files separate from the USB RAM diagnostic in `virt/`.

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

[measured] The image is read-only by default. With `--clone`, only the disposable block device permits writes. The 78-member collection validated the root hash in QEMU. The kernel confirmed that the sealed System snapshot was the read-only root (`stage=2`) and mounted separate Preboot and Data volumes read-only by role from the same volume group (`roles=3`). Apple's `launchd` ran as PID 1. No panic appeared for 42 seconds after mount.

[measured] The earlier 70-member collection stalled at `libignition`. AMFI waited for `AKSKernelServices` and `AppleCredentialManager`. The earlier 78-member collection added the original `AppleVPKeyStore`, `AppleVPCredentialManager`, `AppleS8000AES` and their dependencies. QEMU logged a ready `AppleCredentialManager` and `AMFI: finished: 1 1`. At 42 seconds after mount, PID 1 still waited in an AppleImage4 `sysctl`. Both AppleImage4 and AppleVirtualPlatform awaited `IOAESAccelerator`. The original AES driver requires `aes,s8000`, absent from the QEMU device tree.

### QEMU display

The standard `--virt-apfs` collection now includes a 79th member, `SurfaceDisplay`. It registers a single `IOMobileFramebufferLegacy` using the console reported by EFI. The 26B123 driver ABI is pinned independently of macOS 27.3 on disk. Only linear, full-size BGRA frames and premultiplied BGRA cursors are supported. The driver leaves the physical panel and display registers alone.

[measured] QEMU reported 800 × 600, 32 bits per pixel, 3200 bytes per row. The first 60 software refresh callbacks completed with `registered=1 frames=0`. The nominal cadence is 60 Hz. The host compositor exercised pointer movement, clipping and background restoration. At the end of the APFS run only PID 1 was present. No WindowServer frame or physical scanout has been observed.

### Writable Data on a disposable QEMU disk

Use a stopped 27.3 VM and the 79-member `virt-apfs` collection. Generate a dedicated EFI header on the Mac.

```bash
python3 -B "$T/virt_apfs.py" "$D" --metadata "$B/verified" --data-clone
```

Copy `virt-data/SurfaceM5.h` to the same path on Linux, build with `bash tools/build-unixnu-efi.sh --surface-m5-virt-data` and copy `virt-data/efi/` back. Use `--data-clone` on its own. The runner checks the image and volume group, opens a private copy for QEMU and keeps the original out of the guest. Both the preflight and offline readback mount only the copy’s Data volume read-only. The copy is discarded when the test ends.

```bash
python3 -B "$T/virt_apfs.py" "$D" --metadata "$B/verified" --data-clone --verify
python3 -B "$T/tests/run_apfs.py" "$EDK2_CODE" "$D" --metadata "$B/verified" --data-clone --seconds 42 --timeout 150
```

[measured] The 27.3 (26C60) guest kept the sealed System snapshot and Preboot read-only. The Data role first mounted read-only. A kernel `MNT_UPDATE` on the same volume succeeded. The kernel exclusively created a new 4096-byte file, flushed, closed and reopened it, then compared every byte (`data_stage=4`). After QEMU exited, macOS read the same bytes from the copy in both runs (12 and 42 seconds after root mount). The source image retained its file identity, size and modification time. All 12 CPUs were online. Only PID 1 was present at 42 seconds, with no panic. This test covers one kernel write in QEMU. The T5 has only been tested for reads on the Surface.

### AppleImage4 control boots

[measured] The early 71-member probe reported `encryption failed` in AppleImage4. The current 79-member probe includes `SurfaceVirtualAES` alongside the original virtual platform drivers. XNU corecrypto passed AES-CBC known-answer and decryption tests at 128, 192 and 256 bits across the 4096-byte buffer boundary. Only caller-supplied keys are supported. A hardware key request returned `kIOReturnUnsupported`. This boot stopped before mounting root when `AppleVirtualPlatformXART` reported `Failed to derive xART key`. The runner logged `aes=hardware-key-unsupported` and exited nonzero. No substitute device keys were supplied or signature checks changed.

The separate QEMU probe can panic. Run `collection.py --virt-aes-probe` on Linux. Copy `m5.kc` and `record.json` from `virt-aes-probe/` to the Mac. Add `--aes-probe` to the `virt_apfs.py` commands above. Copy the header from the new directory to Linux, build with `--surface-m5-virt-aes-probe`, then return its `efi/` directory to the Mac. This keeps both sets of outputs separate.

```bash
python3 -B "$T/tests/run_apfs.py" "$EDK2_CODE" "$D" --metadata "$B/verified" --aes-probe
```

[measured] A control boot used the same 26C60 installation on an Apple silicon Mac with Virtualization.framework. The commands below clone the disk and auxiliary storage, leave networking disconnected and capture only the process’s own VM display. The graphical welcome screen appeared by 30 seconds and Setup Assistant was still running at 90 seconds. No account was created. The control uses Apple firmware, kernel and display devices. Surface desktop acceptance still requires the custom kernel.

```bash
xcrun swiftc "$T/tests/control.swift" -o "$B/control"
codesign --force -s - --entitlements "$T/virtualization.plist" "$B/control"
"$B/control" "$B/vm-26C60" "$B/control-results"
```

### Upstream software AES compatibility experiment

[upstream] The repository already contains the X Elite software `IOAESAccelerator` implementation in `tools/stage1-kc/native-aes/`. The separate `virt-aes-compat` collection reuses `X1ESoftwareAES.cpp`, `IOAESAcceleratorABI.h` and `X1EBlockModes.hpp` unchanged, including the original kext personality and ABI. Nonzero device-key selectors use synthetic software keys, not Apple hardware-backed secrets. This is not a secure key store or an implementation of SEP; use only a disposable, offline test installation with no personal data. The experiment includes no `X1EEAN` and does not change the root hash, signed manifest, trust cache or original kernel-extension code checks.

[inference] Test whether this independent provider can progress beyond the earlier xART error. The strict `virt-aes-probe` and ordinary `virt-apfs` remain separate controls, and the RAM/Surface packaging refuses the new member. Do not deploy the experiment on the Surface or a real external SSD. `--clone` is rejected even for a disposable writable image; `--data-clone` and `--aes-compat` are mutually exclusive. All three AES source files participate in the build fingerprint. Because the common collection script changed, rebuild older M5 collections before staging them; do not reuse their stale records.

On Linux, build the KC with:

```bash
python3 -B tools/surface-m5/collection.py --virt-aes-compat
```

Copy `virt-aes-compat/m5.kc` and `virt-aes-compat/record.json` to the same paths on the Mac and use the existing verified test image:

```bash
python3 -B "$T/virt_apfs.py" "$D" --metadata "$B/verified" --aes-compat
```

Return `virt-aes-compat/SurfaceM5.h` to Linux and build its separate EFI:

```bash
bash tools/build-unixnu-efi.sh --surface-m5-virt-aes-compat
```

Return its `efi/` directory to the Mac, then verify and observe:

```bash
python3 -B "$T/virt_apfs.py" "$D" --metadata "$B/verified" --aes-compat --verify
python3 -B "$T/tests/run_apfs.py" "$EDK2_CODE" "$D" --metadata "$B/verified" --aes-compat --seconds 42 --timeout 150
```

[measured] Host-side APFS and profile tests: 25 passed after integration (17 existing, 8 AES compatibility tests). The synthetic provider's registration is reported as `aes_compat=registered-synthetic`; xART and Image4 failure markers produce distinct failure statuses. Registration alone does not prove nonce derivation or cryptographic correctness. The root-level acceptance requires the existing read-only APFS/group, credential and AMFI checks, 12 CPUs, no panic and no bad code-signing page hash. The native KC/EFI build and QEMU boot have not been performed for this profile; resolving AppleImage4 and reaching WindowServer remain unverified.

Data writes on the Surface, WindowServer, software rendering, hardware keyboard and mouse input, a 30-minute light workload and three cold boots remain unverified.
