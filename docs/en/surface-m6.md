# M6 · Driver reuse on Surface 2076

**Development rule** Before starting any feature, inspect [Guoguang’s upstream project](https://github.com/sqlsec/Snapdragon-Hackintosh). Check the target hardware revision, memory mappings and interface requirements against device logs where applicable. Distinguish measurements from assumptions. During initial bring-up, reuse compatible code directly and retain license notices. Record the revision, reused paths and any hardware differences that require changes.

**M6 · Current round complete** · Automatic rotation remains unimplemented. Bluetooth pairing, Wi-Fi reconnection and sustained transfers await testing. Type Cover and trackpad work is deferred.

**[measured] M6.1 r2 passed the battery icon and external power checks on hardware.** On 2026-12-24 the Surface 2076 running 26C60 showed the battery icon and both charger transitions. The T5 journal confirmed loss of AC at sample 44 and reconnection at sample 46 in the same boot. The last recorded sample was 56. The raw SAM baud rate was zero. `SUBR/_INI` selected 4 Mbps with RTS/CTS. The last diagnostic reported zero timeouts, retries and CRC errors. Percentage accuracy and remaining runtime still need validation.

## M6.5 · Bluetooth discovery on r15

[measured] r15 received 1,915 LE advertising reports. The diagnostic app listed 38 entries. Classic inquiry returned no results, the driver identified no HID service in the advertising data, and no pairing started. Two earlier Settings sessions requested `Pairing`, `BLEHID` and `ClassicScan`. The diagnostic app scans without a service filter. The two lists have different selection criteria.

[measured] The [installer][manual-bt] no longer creates a login item. The existing T5 login item was backed up and moved out of LaunchAgents. Read-only verification confirmed the signed app and the Bluetooth and Wi-Fi service files remained intact. Open [Surface Bluetooth][r5-app] manually from Applications to inspect nearby LE broadcasts.

[inferred] No accessory was deliberately put into pairing mode during this test. An empty list therefore leaves discovery in Settings inconclusive. For a separate discovery and pairing test, make a known accessory discoverable as described in [Apple's connection guide][bt-pairing-help].

[manual-bt]: ../../tools/surface-m6/picker.py
[bt-pairing-help]: https://support.apple.com/en-us/guide/mac-help/blth1004/mac

## M6.6 · Tablet r15 Wi-Fi list delivery and association

[measured] The tester confirmed that Wi-Fi works on the Surface 2076 running r15. All five boot files on the T5 passed read-only verification after remount. The GPT was unchanged. This result covers basic use only.

[measured] The r15 hardware journal recorded 4,204 delivered scan records across repeated scans, 123 normal ends of nonempty lists and one successful association. Scan result reads had no IOCTL fallback or copy errors. All 46 M5 and 44 M6 host tests passed after the change to manual Bluetooth app launch.

[measured] On r14 hardware the firmware reached mission mode. The scan counter reached 25 and the cache peaked at 45 BSS entries. Several entries can share one network name. macOS recognized en0, but Settings showed an empty list. In this boot `airportd` saw six denied user client opens. After fallback all 67 GET 11 returns of −1 immediately preceded scan errors. None of the 23 samples showed an active connection.

[measured] The Surface en0 interface in r15 specifies `airportd` alone to match the kernel's single-name check. Each client advances its own cursor after a successful copy. List end returns 5. Read failures are tracked separately. A fresh cache posts BSD event 15 before 10. See the reference project's [interface policy][r15-owner] and [event definitions][r15-events]. All 46 M5 and 43 M6 host tests passed. ASan and UBSan coverage includes both request sizes, interleaved readers, empty results, short writes and retries. QEMU reached the USB EL2 handoff.

[inferred] For a repeat test, open Wi-Fi in Settings, join a known network and load a web page. Leave the desktop up for about 30 seconds before shutting down. In the [report][r14-log], `wifiuc` tracks client and fallback traffic, `wifilist` counts copies, nonempty list ends, empty lists and errors, and `wifijoin` tracks join requests, connections and link loss. Verify visible networks and internet access separately from the driver counters.

[r15-owner]: https://github.com/lenzhang/UniXNU-xiaomipad8pro/blob/223b22cc92e5acff648c715b906cb41df5c450a1/package/PianoWifi/PianoWifi80211.h#L1299-L1309
[r15-events]: https://github.com/lenzhang/UniXNU-xiaomipad8pro/blob/223b22cc92e5acff648c715b906cb41df5c450a1/package/PianoWifi/WifiApple80211.h#L112-L125

## M6.6 · Tablet r14 Wi-Fi startup and PCIe forwarding

[measured] On r13, the 512 KiB transfer returned BHI status 3 and error 0xef128100. The CPU readback matched the firmware. The root port gained status bits 0x0B including Unsupported Request. The endpoint gained none. r13 did not capture the bridge master bit or identify the failing request.

[upstream] [Linux DesignWare][r14-root] enables root port forwarding and exposes [packet counters][r14-ras]. The [Surface support package][r14-board] and [device tree][r14-tree] document board selection, link power management and a stuck hardware radio input.

[measured] r14 checks the dedicated link and isolated DMA mapping before enabling a missing bridge master bit and checks restoration on startup failure. Host contexts are synced early. The runtime registers wait for READY. The driver retains software radio control, skips the faulty hardware input and limits endpoint ASPM L1. A missing match for the known generic board tuple permits a fallback to the 3378 record. The local 88,872-byte reference record matches the upstream digest.

[measured] 46 M5 and 41 M6 tests passed. All 15 historical boot summaries matched. Both simulated firmware paths reached mission mode and all three injected failures were identified. QEMU reached the EL2 handoff checkpoint over USB. The FAT record passed readback. An interrupted update, rollback and log retention passed on a disposable copy.

[inferred] After shutdown, compare forwarding, milestones, aer, traffic, eventq and boarddata in the [report][r14-log]. Check [counter validity][r14-trace] first. Counts include other transactions in the sampling interval. Missing counters, queue overflow or inaccessible records leave attribution open.

[r14-root]: https://github.com/torvalds/linux/blob/v7.3/drivers/pci/controller/dwc/pcie-designware-host.c#L1143-L1147
[r14-ras]: https://github.com/torvalds/linux/blob/v7.3/drivers/pci/controller/dwc/pcie-designware-debugfs.c#L208-L226
[r14-board]: https://github.com/omacom/omarchy-pkgs/blob/f3c8595a41062a67f6a9e1df1b4928bff9f721bf/pkgbuilds/microsoft-surface-pro-12th-edition-support/README.package.md#L9-L20
[r14-tree]: https://github.com/birkskyum/arewearmyet/blob/eb029a809b28045293e084e2befa51b7edb4f383/device-trees/microsoft-surface-pro-12th-edition/mahua-microsoft-surface-pro-12th-edition.dts#L689-L719
[r14-trace]: ../../tools/surface-m6/WifiTrace.h
[r14-log]: ../../tools/surface-m6/report.py

## M6.6 · Tablet r13 Wi-Fi first segment

[measured] The fourth pair of EFI and kernel snapshots matches the r12 desktop journal. The private mapping was active when the driver submitted the 512 KiB first segment. The BHI reply reported status 3 and error `0xef128100`. The inner result was `-5`, the outer result was `-110`, and there was no BHIe submission or hardware scan. All three firmware files matched. The driver restored the original stream table.

[upstream] [Linux MHI](https://codebrowser.dev/linux/linux/drivers/bus/mhi/host/boot.c.html#292) treats status 3 as a transfer error. [Another UniXNU tablet](https://unixnu.com/devices/gts7xlwifi) resolved the same error code with cache maintenance. [inferred] The specific cause on Surface remains unconfirmed.

[measured] r13 still prefers a verified existing mapping. [Private Stage 2](../../tools/surface-m6/WifiPrivate.h) now maps the payload at the same numeric address as its reserved low RAM, keeping the first 2 MiB of control memory inaccessible to the device. The [transfer checks](../../tools/surface-m6/WifiMhi.h) synchronize three MHI context arrays, clean and invalidate cache lines, compare the firmware and vector again, and check the first address and size registers before ringing the doorbell.

[measured] All 46 M5 and 39 M6 tests passed. A separate page table walker checked 95 combinations of reserved base and size. Both simulated loading paths reached mission mode and the tests identified three injected faults. The summaries of 14 prior boots were unchanged. QEMU reached the point before EL2 handoff. All five updated T5 boot files passed read-only verification. Scanning and connectivity on hardware remain unverified.

Boot the default desktop. In the `delivery` record from `report.py`, `contexts=7`, `reread=1` or `3`, and `txmatch=7` mean all three contexts were synchronized, the CPU read back the first segment, and the address and size registers matched. Check `download.bhi`, `download.bhie` and `network` separately for device replies and connectivity. An `evtalias` of zero is inconclusive about event queue activity.

## M6.6 · Tablet r12 Wi-Fi firmware startup

[measured] The r11 EFI, kernel and desktop records match a single hardware boot. The other 2,047 directory entries shared the Wi-Fi level-two stream table. The driver switched to a private copy, mapped 63 blocks of 2 MiB each and restored the original table. The `Alias` check passed. ath12k initialization returned `-110` with no recorded BHIe submission or hardware scan. The journal cannot establish whether the device received the first BHI segment.

[measured] The [r12 startup checks](../../tools/surface-m6/WifiMhi.h) poll reset and boot ROM state for up to 500 ms after the existing 200 ms delay. The driver checks context initialization and confines MHI addresses to the DMA payload area. It compares the firmware segments and cleans the cache before submission, excluding the first 2 MiB of control memory. The [separately built MHI component](../../tools/stage5-wifi/surface_mhi.py) records the first error before mapping recovery.

[measured] All 46 M5 and 38 M6 host tests passed. The summaries of 13 prior boots were unchanged. Offline checks covered the 512 KiB first segment and all 12 segments of the device firmware. Both loading paths reached mission mode on a simulated controller. Rejection of the first segment, rejection of the full image and a first-segment timeout all returned `-110` externally. The inner results were `bhi-reply/-5`, `bhie-reply/-5` and `bhi-reply/-110`, respectively. QEMU wrote the test FAT log and reached the point before EL2 handoff. The T5 update changed five boot files. Read-only verification confirmed the GPT, existing logs and four fallback packages were unchanged.

[inferred] The first failure on r11 remains unknown. Boot r12 on hardware, open Wi-Fi, try joining a visible network and shut down normally. Use `report.py` to inspect `preflight`, `startup.first_error`, `download` and `network` for mapping, the earliest failure, firmware replies and connectivity, respectively.

## M6.6 · Tablet r11 Wi-Fi stream table sharing and alignment

[measured] On hardware, r10 reported `Alias` during the first stream table check. It made no table edits and submitted no sync commands. The old journal omitted the directory index and conflicting range, so the exact trigger remains unknown.

[upstream] [Arm SMMUv3 §5.1][r11-l1] aligns each level-two array to its size. Hardware ignores the low pointer bits within that array. [Section 4.3.2][r11-range] defines range invalidation for cached stream table entries.

[measured] The [r11 driver][r10-domain] checks effective ranges and keeps the raw descriptor for comparison and recovery. If another directory entry references the Wi-Fi array, the driver copies 16 KiB into the CPU-only control region, checks the other 255 entries and [switches the Wi-Fi directory entry][r11-switch]. The shared original stays read-only. Overlap with the directory, queue or DMA pool, or a change to a peer during validation, keeps DMA disabled.

[measured] All 46 M5 and 37 M6 host tests passed. Replay used r10 hardware records with simulated directory entries, memory and queue. The baseline, shared array and low-bit offset cases passed installation and restoration. Five unsafe cases stopped before command submission. QEMU wrote the test FAT log and reached the point before EL2 handoff. See the section above for r11 hardware results.

Boot the default desktop. In the `report.py` output, inspect `result`, `l1`, `l2`, `rounded`, `shared` and `moved` under `aliases`. The `wifi_private_leaf` check confirms only the switch to a private copy. Check `transfer` and `network` separately for firmware transfer, scans and connectivity.

[r11-l1]: https://documentation-service.arm.com/static/63d7a2d5e4378a55c5e045b9#page=206
[r11-range]: https://documentation-service.arm.com/static/63d7a2d5e4378a55c5e045b9#page=168
[r11-switch]: ../../tools/surface-m6/WifiSmmu.h

## M6.6 · Tablet r10 Wi-Fi DMA handoff

[measured] The r9 FAT and kernel records match the same boot. The early EFI snapshot showed an empty first-level stream descriptor. The kernel observed a valid Stage 2-only entry before publishing Wi-Fi readiness. The root was reserved. All 19 subsequent samples reported zero firmware transfers and hardware scans. Two samples cannot identify the writer.

[measured] r10 keeps one desktop entry. The [handoff sampler][r10-edge] captures the target stream state and queue position before and after each ExitBootServices call, up to three attempts. It uses preallocated memory until the kernel saves the paired record. Use `probe.py` to read `exit_samples`, the raw firmware revision and IORT result. Existing FAT records remain intact.

[upstream] [Arm SMMUv3][r8-arm] specifies ordering for entry updates and translation invalidation. The [normal Linux probe][r10-linux] initializes stream tables and queues at controller scope.

[measured] The [board driver][r10-domain] first checks the existing mapping across the entire payload. A root in the recognized firmware reservation or a clean search with no usable window can trigger evaluation of a private Stage 2 domain. Switching requires matching boot evidence, a unique route, no conflicting reserved memory requirements, stopped bus mastering, writable ordinary control memory and two checks for a free VMID. Only the Wi-Fi stream is rebound. The first 2 MiB stay outside the device mapping. The driver never reads reserved page tables or resets the shared controller. A failed synchronization leaves DMA off. Recovery requires a consistent queue and stream state.

[measured] All 46 M5 and 37 M6 host tests passed. Replaying the measured r9 entry with simulated handoff and queue data verified a 126 MiB payload window and restoration of the original entry. The QEMU USB test reached the pre-handoff EL2 checkpoint and wrote the test FAT log. Mapping, scanning, connectivity and boot time on hardware remain unverified.

Boot the default desktop entry, open Wi-Fi and wait for the network list to refresh. If networks appear, try a known one. Shut down normally. In `report.py`, check `wifi_stage2_reused`, `wifi_private_stage2`, `cmdq`, `binding`, `transfer` and `network` for the mapping choice, queue status, firmware transfer, scan and connection results.

[r10-edge]: ../../tools/surface-m6/WifiHandoff.h
[r10-domain]: ../../tools/surface-m6/WifiPrivate.h
[r10-linux]: https://github.com/torvalds/linux/blob/v7.3/drivers/iommu/arm/arm-smmu-v3/arm-smmu-v3.c#L5581-L5604

## M6.6 · Tablet r9 Wi-Fi diagnostics across the EFI handoff

[measured] All 18 r8 samples on hardware reached a Stage 2 STE. The local memory policy stopped the walk before reading the root table. `kind=0 rejected=8` identifies EFI reserved memory. DMA continuity, permissions and any change across the firmware handoff remain open.

[measured] r9 retains one desktop entry. The [EFI collector][r9-efi] records validated MCFG and IORT routes and PCIe configuration. It saves the endpoint header before normal initialization and samples the SMMU after the existing BAR check restores the command word and the allocator attempts the DMA reservation. The [kernel collector][r9-kernel] runs on the SAM worker before it publishes Wi-Fi readiness. The [shared probe][r9-path] records CPU state, bridge windows, SMMU capabilities and errors, stream table configuration and the target STE. The walk checks the observed table format and this boot's DMA allocation, skipping the first 2 MiB. Each walk has a 20 ms budget. Firmware calls and disk I/O can take additional time. For reserved pages the probe records metadata and available CPU translation results only. It issues no DMA or SMMU translation requests. The existing Wi-Fi driver verifies mappings independently.

[measured] The [EFI logger][r9-file] uses only `SURFLOG/M66.BIN` on partition 4 of the verified USB boot volume. Provision the 17 KiB `EMPTY` template from [probe.py][r9-reader] during offline external ESP staging. The first block holds a marker followed by 16 rotating 1 KiB records. Missing files, read-only media or readback failure leave desktop startup enabled. The kernel writes the EFI mirror and kernel record to `private/var/log/surface-m66-NN.bin` on Data with mode 0600. The existing journal's `capture` line reports `saved=0` on success. The command below pairs sessions by token and CRC and accepts either volume alone. Keep `--raw` output local because it includes physical addresses.

[measured] 81 host tests passed. QEMU booted from emulated USB FAT32 to the EL2 handoff marker. The final EFI sample took 49 µs and the verified file operation took 1,401 µs. QEMU lacks the Surface endpoint. [inference] Hardware latency and coverage in both stages await testing. Boot the default desktop, wait about one minute and shut down before removing the drive.

```sh
python3 -B tools/surface-m6/probe.py --fat "$ESP" --data "$DATA"
python3 -B tools/surface-m6/report.py "$DATA"
```

[r9-efi]: ../../tools/surface-m6/ProbeEfi.h
[r9-kernel]: ../../tools/surface-m6/ProbeKernel.h
[r9-path]: ../../tools/surface-m6/ProbePath.h
[r9-file]: ../../tools/surface-m6/ProbeFile.h
[r9-reader]: ../../tools/surface-m6/probe.py

## M6.5 · Tablet r8 Wi-Fi mapping reuse

[measured] On the Surface, r7 reserved 128 MiB and passed the first-level stream table and command queue permission checks. The next 16 samples reported `step=5 prior=13 fault=0x105` with zero hardware scans. The old logs did not capture the contents of the translation tables.

[upstream] Under [Arm SMMUv3 §5.2][r8-arm], a low nibble of 13 indicates a valid entry with only stage 2 enabled. The page tables determine whether it maps addresses 1:1.

[measured] The [r8 table walker][r8-walk] reads the existing Wi-Fi stage 2 mappings. It tries the physical address first, then searches for a continuous alternative aligned to 2 MiB below 4 GiB. The CPU keeps the first 2 MiB of the allocation. The driver verifies addresses, permissions and memory attributes for the entire remaining payload and rechecks them before enabling bus mastering. Reuse leaves the stream table and command queue untouched. If it cannot verify a usable existing stage 2 mapping, Wi-Fi DMA stays off.

[measured] The `stage2.method` values 0, 1 and 2 mean no selection, identity and translated, respectively. The `direct` and `error` fields report the identity check and the final selection result. The `walk` record counts coverage, rechecks, gaps and denied accesses. The `wlan`, `transfer` and `network` records track startup, firmware transfer, scans and connectivity. The new fields contain no addresses or network names.

[measured] All 46 M5 and 32 M6 host tests passed. Tests used the measured r7 layout with synthetic 4, 16 and 64 KiB pages and included mapping changes during startup. Nine archived journals produced unchanged results. QEMU reached the EFI handoff point and rejected the stale kernel. Mapping, scans and connectivity await hardware validation. All five T5 boot files passed read-only verification. Both GPT copies, four fallback packages, Bluetooth components and Data were unchanged.

[inference] Let the default entry boot. Open Wi-Fi in System Settings, try to join a known network and load a web page. Allow 20 seconds for logging before a normal shutdown.

[r8-walk]: ../../tools/surface-m6/WifiStage2.h
[r8-arm]: https://documentation-service.arm.com/static/63d7a2d5e4378a55c5e045b9#page=180

## M6.5 · Tablet r7 Wi-Fi

[measured] On the Surface, r6 reserved 128 MiB on the first attempt and verified all three firmware files. All 28 samples stopped at the first-level stream table check with `step=2 cause=5 rejected=4`. Settings made four scan requests. The adapter performed zero scans. The Bluetooth app found 29 distinct low-energy devices, 18 marked connectable. It requested no connections or pairing. r7 retains the r6 Bluetooth components.

[inference] The observed two-level layout (width 19, split 8) implies a 16 KiB first-level table. The old logs cannot distinguish a range boundary from a protection or memory-type issue.

[measured] The [loader][r6-loader] subdivides ranges with inconsistent attributes, checks access and cache policy per page and captures the final memory map before each attempt to exit boot services. The [driver][r5-dma] inspects existing directories through read-only mappings. It checks write access separately for the command queue and entries it needs to modify. Gaps, changes in memory type or unresolved permissions keep DMA disabled. The `ranges` record counts intervals and page attributes. The `access` record reports memory types, permissions and reasons for rejecting the first-level table and the command queue separately. Neither record includes addresses.

[measured] All 46 M5 and 31 M6 host tests passed. With the measured layout, the model covered table reads, synchronization, rollback and denied writes. Parsing eight archived journals produced identical results. QEMU reached the EFI handoff point and rejected a stale kernel. Scanning and connectivity await hardware validation. The five boot files on T5 passed read-only verification after the update. Both GPT copies, four fallback packages and the Bluetooth components were unchanged. Data was mounted read-only.

[inference] Let the default entry boot, open Wi-Fi in System Settings, try joining a known network and load a web page. Allow 20 seconds for logging before a normal shutdown, even if the connection fails.

[upstream] See the [UEFI memory attribute protocol][r7-attr], [Arm PAR_EL1][r7-par] and [SMMUv3][r5-arm].

[r7-attr]: https://uefi.org/sites/default/files/resources/UEFI_Spec_2_10_A_Aug8.pdf#page=2034
[r7-par]: https://support.arm.com/documentation/111107/2026-12/AArch64-Registers/PAR-EL1--Physical-Address-Register?lang=en

## M6.5 · Tablet r6 wireless test

[measured] On r5 the WCN7850 was present. The kernel received 0 MiB of DMA memory, down from 128 MiB on r4. All ten Settings scan requests failed before hardware scanning or SMMU setup. Bluetooth recorded 1,750 LE reports, including 982 marked connectable and 135 with a name. These counts can overlap and include repeats. Four completed classic inquiries yielded no devices. No connections or pairing requests started. The r5 log could not distinguish a page allocation failure from rejection of the memory map.

[measured] The [r6 loader][r6-loader] uses part of its allocation for map scratch space. It checks writable data ranges and clears the scratch space before handoff. The [driver][r5-dma] checks ownership, selects an unused address space identifier and verifies its page tables. The first 2 MiB stay private to the CPU. DMA remains disabled on an unverified route. The [reader][r5-reader] distinguishes reservation (`reserve`), handoff and table checks (`domain`), synchronization and rollback (`smmu`), firmware buffers (`transfer`) and network activity (`network`).

[measured] On r6, [Surface Bluetooth][r5-app] opened at graphical login and started with a classic inquiry, then scanned for LE devices without a service filter. It merges later names and connectability flags. Only selecting a device and clicking the button initiates a classic pairing or LE connection. After the latter, the app tries read-only access to standard device information or battery level. macOS handles any security prompt. A link alone does not establish pairing. Closing the app stops its scan. `btair` and `btsecurity` record discovery and pairing counters. `report.py --picker <Data>` reads bounded numeric session logs or falls back to the unified log. No names, addresses, PINs or keys are recorded by the app.

[measured] 46 M5 and 30 M6 host tests passed, including 14 reservation scenarios, 25 SMMU failure cases and the Bluetooth event parser. Seven prior logs replayed unchanged. QEMU reached the EFI handoff and rejected a stale kernel. App signing, local UI checks and an interrupted installation on a copy passed. Wi-Fi connectivity and Bluetooth pairing still require hardware validation. The five T5 boot files, signed application and login agent passed read-only verification. Both GPT copies and four fallback packages were preserved.

**One boot [inference]** Leave the default entry selected. Put a known device in pairing mode, allow Bluetooth access and leave the window open for up to 50 seconds. Try pairing or connecting. Test Wi-Fi in Settings with a familiar network. Wait 20 seconds before a normal shutdown.

[upstream] See [UEFI memory descriptors][r6-map], [Arm translation checks][r6-at], [SMMUv3][r5-arm], [Core Bluetooth][r6-cb] and [classic pairing][r5-pair].

[r6-loader]: ../../tools/surface-m6/WifiReserve.h
[r6-map]: https://uefi.org/specs/UEFI/2.10/07_Services_Boot_Services.html
[r6-at]: https://support.arm.com/documentation/111107/2026-03/AArch64-Instructions/AT-S1E2W--Address-Translate-Stage-1-EL2-Write
[r6-cb]: https://developer.apple.com/documentation/corebluetooth/cbcentralmanager

## M6.5 · Tablet r5 radio test

[measured] The r4 journal from 2026-12-25 contained 725 records. Wi-Fi stopped at the SMMU translation check in 28 consecutive samples. Settings reported four scan errors and the hardware scan counter stayed at zero. After a restart, Bluetooth reached PoweredOn and the system counted 2,049 LE advertising events. Four classic inquiries completed while Settings was open. No pairing request was visible. Scan rule installation errors occurred outside that interval. The reason for the empty list remains unresolved.

[measured] The dual-port 26C60 desktop adds a [private Wi-Fi mapping][r5-dma] for the PCI4 stream verified in ACPI. It checks bus mastering, entry ownership, memory bounds and queue state. Global SMMU policy stays intact. The first 2 MiB holds control structures outside the device mapping. The rest is mapped in blocks. Unconfirmed synchronization stops startup. The polling path now processes network events.

[measured] The [Bluetooth adapter][r5-bt] widens active scan windows, completes event masks and translates complete legacy advertisements carried in extended reports for legacy hosts when needed. The user confirms pairing. The optional foreground [Surface Bluetooth app][r5-app] simultaneously searches for classic and LE devices when opened. It offers pairing for classic devices and a connection request for connectable LE peripherals. Broadcast-only devices remain unavailable for connection. An LE connection alone does not confirm pairing.

[measured] The kernel collection has 108 members. All 46 M5 and 27 M6 host tests passed, including 22 SMMU fault cases, fragmented H4 frames, pairing rejection and encryption events. All six historical journals replayed unchanged. QEMU reached EFI handoff and rejected the previous kernel. Application signature, offline layout and interrupted update recovery checks passed. After backing up both GPTs, the full ESP and service configuration, the Mac verified five boot files and the new app on T5 after a read-only remount. Ten existing radio files, service overrides, both GPTs and four fallback packages were unchanged. Pairing and networking await hardware testing. Automatic rotation is pending.

**One boot [inference]** Let `USB + Tablet r5` start and wait a minute at the desktop. Try joining a known Wi-Fi network. Put a familiar headset or mouse into pairing mode and try pairing in Settings. If the list is empty, close Settings, open Surface Bluetooth in Applications, allow Bluetooth access and wait 25 seconds. Select only a known device. Wait 20 seconds before a normal shutdown.

[measured] The [reader][r5-reader] supports 512 KiB r5 journals. Check `smmu` for phase, synchronization and rollback, `network` for scans and the authentication client, `btscan` for counts of connectable reports and names, and `btpair` for connections, authentication and encryption events. The `--picker` option summarizes app counters separately from the unified log, excluding names, addresses and pairing codes. The [build script][r5-build] produces the app on macOS.

[upstream] References include chapters 4–6 of the [Arm SMMUv3 specification][r5-arm], the [Bluetooth HCI specification][r5-hci] and Apple's [inquiry][r5-inquiry] and [pairing][r5-pair] interfaces.

[r5-dma]: ../../tools/surface-m6/WifiSmmu.h
[r5-bt]: ../../tools/surface-m6/BluetoothDiscovery.h
[r5-app]: ../../tools/surface-m6/SurfaceBluetooth.m
[r5-reader]: ../../tools/surface-m6/report.py
[r5-build]: ../../tools/surface-m6/build-bluetooth-app.sh
[r5-arm]: https://documentation-service.arm.com/static/66c5c097882fec713ef4a8ff
[r5-hci]: https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core_v7.0/out/en/host-controller-interface/host-controller-interface--hci--functional-specification.html
[r5-inquiry]: https://developer.apple.com/documentation/iobluetooth/iobluetoothdeviceinquiry
[r5-pair]: https://developer.apple.com/documentation/iobluetooth/iobluetoothdevicepair

## M6.5 · Tablet r4 Bluetooth and Wi-Fi test

[measured] On 2026-12-25 r3 received 38 Bluetooth LE advertisements on the Surface and published `/dev/cu.BLTH`. The host opened it zero times. The Data volume had `com.apple.bluetoothd` disabled and lacked the compatible BlueTool service. The kernel identified the WCN7850 through 64-bit ECAM on a PCIe Gen3 ×2 link. EFI recorded only the configuration header and did not confirm MHI.

[measured] The dual-port 26C60 desktop now enables the system Bluetooth daemon, installs the [BlueTool service](../../tools/stage5-bt/x1e-bluetool.c) and includes the Bluetooth device tree node. The [Wi-Fi driver](../../tools/surface-m6/WifiBoard.h) checks the EFI-assigned address, MHI, three firmware files and DMA memory. It stops if the SMMU translates addresses, blocks direct access or returns an uncertain state. The authentication client waits for the driver. No network or password is preconfigured. **Automatic rotation is pending.** Manual rotation remains available.

[measured] The kernel collection has 108 members. All 46 M5 and 24 M6 host tests passed. QEMU reached EFI handoff without target hardware and rejected the previous kernel. A disposable copy recovered after an interrupted update. The Mac backed up both GPTs, the complete ESP and the original service configuration. Five boot files, ten radio files on Data and four service overrides passed read-only verification on T5. Both GPTs and four fallback packages remained unchanged. An independent rebuild reproduced the radio files byte for byte. Pairing and network access still need hardware validation.

**One boot [inference]** Let `USB + Tablet r4` start automatically. Wait one minute at the desktop. Open Bluetooth settings, put a nearby device into pairing mode and try pairing. Open Wi-Fi settings, check the network list and try a familiar network. Wait 20 seconds before a normal shutdown. Skip rotation and photos.

[Reading the logs][r4-report] [inference] Check `btos` for the listener and script response, `transport` for host opens and bidirectional traffic, `wlan.step` and `dma_gate` for initialization, and `network` for scans and connection state. Verify pairing and network access separately after discovery.

[measured] The [service builder][r4-build] takes the separately compiled `out/wpa-macos` tree via `--wpa-objects`, local [WCN7850 hw2.0 files][r4-fw] with their notice via `--firmware`, and a new directory via `--output`. The [installer module][r4-data] checks inputs and saves the previous configuration. The separately built [Ath12kWifi][r4-ath] version is pinned in `collection.py`. Vendor files and build outputs stay local.

[r4-report]: ../../tools/surface-m6/report.py
[r4-build]: ../../tools/surface-m6/build-services.py
[r4-data]: ../../tools/surface-m6/services.py
[r4-fw]: https://gitlab.com/kernel-firmware/linux-firmware/-/tree/main/ath12k/WCN7850/hw2.0
[r4-ath]: https://unixnu.com/drivers/ath12k-wifi

## M6.2–6.5 · Tablet r3 single-boot test

[measured] On 2026-12-25 the tester confirmed touch and brightness on r2. The same boot produced 543 records on the T5, including 132 touch reports, nine presses, nine releases and zero touch errors. All four brightness changes passed readback. Nine temperature channels responded. EFI detected the WCN7850. The kernel stopped at the PCIe root port. Bluetooth answered standard HCI queries with an empty vendor board ID. No built-in accelerometer appeared in 36 searches. The ADSP directory contained the GLINK descriptor and transmit queue only.

[measured] r3 retains the dual-port 26C60 desktop with 107 kernel collection members. All 46 M5 and 20 M6 host tests passed, covering 64-bit addressing, failure recovery, passive scanning and orientation reports. QEMU reached the EFI handoff without target hardware and rejected the r2 kernel. A simulated interruption restored the previous build on a disposable copy. Both GPTs and the complete ESP were backed up on the Mac. All five updated T5 boot files passed read-only verification. Both GPTs and four fallback packages were unchanged. The installer left System and Data untouched.

| r3 path [measured] | Reading the results [inference] |
| --- | --- |
| Wi-Fi checks MHI/BHI through the EFI-assigned BAR. It briefly enables and restores memory decoding on an eligible endpoint with bus mastering off. After handoff it checks the controller against ACPI and supports 64-bit ECAM and low CFG0 windows. | Check `wcn.phase`, `mem_restore`, `bridge.stop`, `wifi_after_handoff` and `wifi_same_bar`. DMA, firmware loading and networking remain disabled. |
| Bluetooth checks the running controller's capabilities and local identity before a 1.5-second passive scan. A successful standard reset permits H4 and the root-only `/dev/cu.BLTH` endpoint. No vendor firmware writes. Logs omit addresses, names and packet contents. | `receive.phase` tracks the scan. `bt_receive` means advertisements arrived. `bt_host_open` and `bt_host_io` indicate host opens and two-way activity. Pairing remains unverified. |
| Automatic rotation reads simple orientation, gravity or three-axis acceleration from built-in composite HID devices. It requires five stable readings with no touch. ADSP checks cover reserved memory and queue metadata only. | `queues`, `sources.source`, `motion.samples` and `auto_turn` distinguish the receive queue, sensor, samples and applied turn. The full ADSP firmware is not started. Automatic rotation needs a data source. |

[upstream] References include [Glymur resources][soc], [Qualcomm PCIe registers][parf], [Bluetooth HCI][hci-spec] and [HID sensor usages][hid-spec]. The BSD H4 and character device code comes from [Guoguang’s project][yoga].

**One boot [inference]** Let the single `USB + Tablet r3` entry start automatically. Wait one minute on the desktop, then open Bluetooth settings for 30 seconds. Hold the tablet upright with fingers off the display, turn it 90° to each side and hold each position for five seconds. Turn back, drag a window and adjust brightness. Avoid the manual top-left rotation gesture during this test. Wait another 20 seconds, then shut down. Radio checks run automatically. No network credentials or photos are needed.

## M6.2–6.5 · Tablet r2 hardware test build

[measured] All 340 records from r1 were readable on 2026-12-25. Nine temperature channels returned 99 samples. The touch controller reset and supplied a 1468-byte descriptor. All 25 later snapshots stopped at layout parsing before pointer publication. All 27 panel snapshots showed 1188/4095 and zero writes. WindowServer read the equivalent slider value 18543 and classified the screen as `external-0`. EFI detected the Wi-Fi endpoint. The kernel stopped at the power check. Bluetooth returned its version with no usable board ID. The ADSP directory contained only the GLINK descriptor and transmit queue.

[measured] r2 retains dual USB and battery support. All 107 collection members, 46 M5 and 19 M6 host tests passed. With three synthetic descriptors matching r1 offsets, ranges and input length, the old parser accepted one and the new parser accepted all three. The original hardware descriptor was unavailable. QEMU reached the EFI handoff automatically and rejected a stale collection. A disposable copy passed rollback testing. After full EFI and primary and backup GPT backups, five boot files were updated on the T5. Read-only verification passed. GPT, System, Data and four fallback packages were preserved.

| r2 changes [measured] | Hardware checks [inference] |
| --- | --- |
| Touch supports usage ranges, long items and binary tip switches. Only a same-report contact count can substitute for a missing tip. | Inspect `finger.reason`, the item offset and `hid` length counters. Confirm presses, releases and four corners. |
| Treat a verified panel as internal and publish backlight control at display startup. Add a right-edge swipe. | `backlight` separates gestures, system requests and errors. `panel.writes` counts verified changes only. |
| Revisit both ends of the ADSP directory and poll a built-in HID three-axis accelerometer. Require five stable readings before requesting rotation. | The last boot lacked a complete sensor path. If `motion.step` is `no-accelerometer`, only manual rotation can be exercised. ADSP firmware is not started. |
| Recheck clocks, configuration window and link using [X2 PCIe4 power state][gdsc]. Request standard Bluetooth HCI version, features and buffers when credits allow after a bad board ID. | Compare the EFI and kernel readings. Inspect `pcie`, `edl` and `hci`. Wi-Fi connectivity and Bluetooth pairing are unavailable in this build. |

**One boot [inference]** Let `USB + Tablet r2` start. After one minute on the desktop, tap inside each corner, drag a window, try the system brightness slider and swipe vertically from the middle of the far right edge. Hold the device upright, rotate 90° each way and pause for three seconds per orientation. Finally hold the physical top left for four seconds and release to test manual rotation separately. Allow another 20 seconds before normal shutdown. Radio logs are automatic.

## M6.2–6.5 · r1 · Single desktop test build

[measured] On 2026-12-25 the 26C60 package has one `USB + Tablet` entry with a 10-second timeout. It retains both USB ports and M6.1 power support. All 107 kernel collection members passed build checks and the host passed 46 M5 and 18 M6 tests. QEMU reached the EFI handoff automatically with the devices absent and rejected a stale collection. A disposable copy passed interrupted-update recovery and post-update verification. The following additions await hardware testing.

| Feature | In this build [measured] | Hardware checks and limits [inference] |
| --- | --- | --- |
| M6.2 Temperature | Read the [SAM sensor mask][temps] and poll up to two channels per round. Publish tenths of a degree Celsius per channel and log raw values and errors. | Inspect `thermal.readings`. No CPU or battery identity is inferred from channel numbers. |
| M6.3 Brightness | Read the DP3 AUX clocks, panel capabilities, mode and width. Accept requests only in a supported [DPCD][dpcd] mode and read back each change. | Check the screen and `brightness_readback`. If the slider is absent, keep `panel` and `dpcd` results. The driver leaves the panel mode unchanged. |
| M6.4 Touch and rotation | Decode a single finger from the I²C9 descriptor for taps, dragging and manual rotation. Require matching ACPI for power sequencing. Log field layout and counters without contact coordinates. | Check four corners, press, release and `manual_turn`. Portrait has side bars. Reboot restores landscape. `sensor` checks only the ADSP directory in reserved memory. Automatic rotation is still pending. |
| M6.5 Radios | Check PCIe4 routes and the endpoint. Query Bluetooth version and board ID only when powered and the UART is idle. | `wifi_endpoint` and `bt_controller` indicate visibility or a reply. Wi-Fi connectivity, Bluetooth pairing and firmware loading remain disabled. |

**One boot [inference]** Keep the T5 and USB hub in their usual ports. Wait about one minute after the desktop appears. If a brightness slider is present, lower it slightly and restore it. Tap a finger-width inside each corner and drag a window. Hold the very top left of the physical screen for about four seconds and release. Check the 90° turn and touch alignment. Even if there is no response, wait another 20 seconds before normal shutdown. Temperature and radio checks run automatically. No photos, pairing or build selection are needed.

[upstream] [Guoguang’s project][yoga] supplies I²C, HID, backlight and AUX implementations. [linux-surface][lsam], [Glymur][soc], the [model device tree][touch] and the [ACPI sample][acpi-sample] describe protocols, addresses and power sequencing. The [Surface Pro ADSP configuration][model-dsp] differs from the Laptop. Linux and Windows sources are specification references only.

[measured] We checked five ADSP files against the [model manifest][model-fw] and recorded hashes for eight radio files from [Microsoft package 26.091.14453.0][msi]. The optional commands below inspect a locally extracted directory. A Bluetooth candidate requires a matching ROM and board ID from the same boot. Vendor files stay outside the repository and boot package.

```sh
python3 -B tools/surface-m6/firmware.py "$EXTRACTED"
python3 -B tools/surface-m6/report.py "$DATA" --firmware "$EXTRACTED"
```

## M6.1 · 26C60 dual-port desktop

[measured] On 2026-12-24 the standalone [SurfaceSAM driver][driver] joined the M5 dual-port USB and display drivers. All 107 kernel collection members passed build checks. Verbose USB tracing is off. The host passed 46 M5 and 13 M6 tests. Synthetic ACPI, simulated UART registers and SAM replies covered resource conflicts, timeouts, damaged frames, invalid capacity and plug changes. QEMU reached the EFI handoff with SAM absent and rejected a stale collection. Both GPT copies and the full EFI partition were backed up before updating the T5. Read-only verification passed and the GPT was unchanged.

[measured] The first physical boot saved eight diagnostic snapshots on Data. All showed `acpi=1eb stage=0 tx=0 rx=0`. The serial check stopped the driver before it sent a SAM command. The first build did not log the raw baud rate.

[measured] On the Mac, replaying [ACPI tables from another firmware revision of the same model][acpi-sample] returned `0x1eb` with the original check and `0x1df` with r2. The sample has a zero initial UR23 rate. Both branches of `_INI` agree with `SUBR` at 4,000,000 with 8N1 and RTS/CTS. Five separate mutations to the rate, field offset, branch constant, hook name and assignment target all failed the check.

[inference] The test device may use this template. Before accessing the port, r2 logs a `uart` record with the raw rate, `SUBR`, selected rate, source, format flags, parity, lines, buffer sizes, descriptor revisions and rejection reasons. A zero initial rate requires consistent evidence for `SBUF`, the `BAUD` offset, `SUBR`, `_INI` and `_CRS`. The report's `effective` field gives the selected rate. The actual clock and SAM reply details need separate verification.

[measured] The r2 boot menu includes `SAM UART`. An interrupted update on a disposable copy restored the previous build and passed verification. A read-only remount of the updated T5 verified the boot files, four retained boot packages and both GPT copies. The update left the system and Data volumes untouched.

[upstream] The [serial port and clocks][soc], [GCC][gcc], [pin map][tlmm], [battery][pack] and [AC adapter][ac] references serve only as hardware and protocol specifications.

[inference] The [EFI check][gates] recognizes static AML resources without executing AML. It requires SAM, UR23, the UART window and 4 Mbaud 8N1 before trying [GENI UART][geni]. The driver configures clocks, pins and FIFOs and polls without DMA. Read-only refers to the [SAM command set][frames]. Queries cover the controller version, main battery presence, capacity, status and external power. Handshakes, acknowledgments and retries are bounded. Three consecutive failed polls invalidate stale readings.

**One-boot test [inference]** Leave the T5 and USB input hub in place. Boot with external power. After about a minute on the desktop, disconnect just the charger for 30 seconds and reconnect for at least 30 seconds. If power cannot be disconnected independently, keep everything attached and check the main battery first. Shut down normally before retrieving the T5. No typing or photographs are needed.

[measured] The [journal][journal] creates a fresh `private/var/log/surface-m61-NN.log` per boot, up to 64 files of 64 KiB each. It stores numeric records, rejects symlinks and leaves prior files intact. Mount the T5 Data volume read-only on the Mac and run the following command. The [reader][reader] also accepts Data's `private/var/db/diagnostics` for separate unified log analysis. Boots remain independent.

```sh
python3 -B tools/surface-m6/report.py "$DATA"
```

[inference] `ac-cycle-recorded` means one boot has valid readings, a published power source and two opposite external power transitions. Check the menu visually as well. A full battery can stay on AC without charging. For `blocked-*`, check `probe.missing` and `probe.step`. For `query-*`, inspect the command, byte counts, CRCs and timeouts.

**Local build** Use the [M5](surface-m5.md) 26C60 environment and prepared disk. Add `--urs1 --sam` to both the `collection.py` and `desktop.py` storage commands. Build EFI with `X1E_KC_PROFILE=26C60 bash tools/build-unixnu-efi.sh --surface-m6-sam`. Use the separate `26C60/storage-urs1-sam` directory.

## Evidence

- [measured] The M0 Windows inventory includes `ACPI\MSHW0084`, Wi-Fi device `17cb:1107` and internal panel `SDC423A`. The ACPI summary lacks SAM serial resources and the touchscreen HID report descriptor.
- [upstream] The [Surface serial protocol][protocol] associates `MSHW0084` with SAM. The [model's device tree][ec] identifies UART22 (ACPI UR23). Its [power configuration][power] assigns the main battery and AC adapter to SAM. A separate [OLED test][oled] picked up the battery of a touch device and could not confirm the main battery reading.
- [measured] All 14 upstream files exercised by the five [host tests][tests] below match [sqlsec's Yoga tree][yoga] at `eaa3489` byte for byte. Both trees passed under Clang ASan and UBSan. The new [Wi-Fi scan cache notification][notify] also passed its separate upstream test and has yet to be merged here.

```sh
python3 -B -m unittest discover -s tools/surface-m6/tests -v
```

## Initial reuse assessment

| Feature | Unmodified components exercised on the host [measured] | Surface work [inference] |
| --- | --- | --- |
| Battery and power | [Current conversion and runtime estimator][battery] | SAM supplies main battery and external power data for [macOS power properties][publish]. Check capacity units and estimate accuracy. The driver omits Yoga's ADSP GLINK battery path and fixed 7720 mV assumption. |
| Temperature | None yet | Identify SAM and X2 on-chip temperature channels separately. Leave out Yoga EC fan access and the X1E TSENS address map. |
| Brightness | None yet | Adapt the [CoreBrightness interface][backlight]. The [OLED uses eDP AUX][panel]. Read panel capabilities before choosing a brightness range or write method. |
| Touch and rotation | [I²C HID][hid] descriptor, length and invalid input handling with synthetic data | Check [I²C9][touch] and the actual descriptor. Replace the fixed Yoga Goodix format. Check one contact and the four corners before testing orientation sensors and rotated coordinates. |
| Wi-Fi | Signal quality and [scan policy][scan] | The [WCN7850 on PCIe4][wifi] matches the PCI ID. Verify power, reset, DMA, MSI and board firmware. Keep the GPL ath12k component in a separate build. |
| Bluetooth | [H4][h4] BLE scan coexistence logic | Verify [UART14][bt], clocks, enable pins and firmware initialization. SAM has a separate UART. |

## M6.1 first hardware test [inference]

1. Check the SAM UART, baud rate, flow control and interrupts against this unit's ACPI resources. Start with a read-only controller version query. Check framing, sequence numbers, acknowledgments and timeouts. On failure, log the error and keep the M5 desktop available.
2. Read main battery remaining and full charge capacities, their units, charge/discharge state and external power. Require a confirmed source, consistent units and a valid full charge capacity. Report missing or stale data as unknown. Track external power and charging separately.
3. Log AC connected, disconnected and reconnected in one boot. Keep only sanitized results. Omit battery serial numbers and leave charging and fan policies untouched.

[yoga]: https://github.com/sqlsec/Snapdragon-Hackintosh/tree/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a/tools/stage1-kc
[notify]: https://github.com/sqlsec/Snapdragon-Hackintosh/commit/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a
[protocol]: https://docs.kernel.org/driver-api/surface_aggregator/ssh.html
[ec]: https://github.com/birkskyum/arewearmyet/blob/a230f00acdb2580cdb8156e41d6235331d20e6b1/device-trees/microsoft-surface-pro-12th-edition/mahua-microsoft-surface-pro-12th-edition.dts#L1234-L1250
[power]: https://github.com/omacom/omarchy-pkgs/blob/a15ffe417bf528911596ee55ed1e1b66a16e5b7f/pkgbuilds/linux-omarchy-aarch64/README.md#L487
[oled]: https://arewearmyet.com/models/microsoft-surface-pro-12th-edition/
[panel]: https://github.com/birkskyum/arewearmyet/blob/a230f00acdb2580cdb8156e41d6235331d20e6b1/device-trees/microsoft-surface-pro-12th-edition/mahua-microsoft-surface-pro-12th-edition.dts#L638-L659
[touch]: https://github.com/birkskyum/arewearmyet/blob/a230f00acdb2580cdb8156e41d6235331d20e6b1/device-trees/microsoft-surface-pro-12th-edition/mahua-microsoft-surface-pro-12th-edition.dts#L535-L560
[wifi]: https://github.com/birkskyum/arewearmyet/blob/a230f00acdb2580cdb8156e41d6235331d20e6b1/device-trees/microsoft-surface-pro-12th-edition/mahua-microsoft-surface-pro-12th-edition.dts#L689-L723
[bt]: https://github.com/birkskyum/arewearmyet/blob/a230f00acdb2580cdb8156e41d6235331d20e6b1/device-trees/microsoft-surface-pro-12th-edition/mahua-microsoft-surface-pro-12th-edition.dts#L276-L315
[tests]: ../../tools/surface-m6/tests/
[battery]: ../../tools/stage1-kc/native-display/X1EBatteryPolicy.h
[publish]: ../../tools/stage1-kc/native-display/X1EBattery.h#L350-L378
[backlight]: ../../tools/stage1-kc/native-display/X1EBacklight.h
[hid]: ../../tools/stage1-kc/native-input/i2c-hid.c
[scan]: ../../tools/stage1-kc/native-wifi/WifiScanPolicy.h
[h4]: ../../tools/stage1-kc/native-bt/X1EBtH4.c
[driver]: ../../tools/surface-m6/SurfaceSAM.cpp
[reader]: ../../tools/surface-m6/report.py
[journal]: ../../tools/surface-m6/Journal.h
[frames]: ../../tools/surface-m6/Sam.h
[gates]: ../../tools/surface-m6/SamAcpi.h
[geni]: ../../tools/surface-m6/Uart.h
[ac]: https://github.com/torvalds/linux/blob/master/drivers/power/supply/surface_charger.c
[pack]: https://github.com/torvalds/linux/blob/master/drivers/power/supply/surface_battery.c
[gcc]: https://github.com/torvalds/linux/blob/master/drivers/clk/qcom/gcc-glymur.c
[soc]: https://github.com/torvalds/linux/blob/master/arch/arm64/boot/dts/qcom/glymur.dtsi
[tlmm]: https://github.com/torvalds/linux/blob/master/drivers/pinctrl/qcom/pinctrl-glymur.c
[acpi-sample]: https://github.com/birkskyum/arewearmyet/blob/fc7b6a4dffb5751ce5d08a81f46acca32b97fee3/acpi/firmware/microsoft-surface-pro-12th-edition/SOURCE.md
[lsam]: https://github.com/linux-surface/surface-aggregator-module
[temps]: https://github.com/torvalds/linux/blob/master/drivers/hwmon/surface_temp.c
[dpcd]: https://github.com/torvalds/linux/blob/master/include/drm/display/drm_dp.h
[model-dsp]: https://github.com/omacom/omarchy-pkgs/blob/master/pkgbuilds/linux-omarchy-dtbs/0022-arm64-dts-qcom-mahua-microsoft-surface-pro-12.patch
[model-fw]: https://github.com/omacom/omarchy-pkgs/blob/master/pkgbuilds/microsoft-surface-pro-12th-edition-firmware/PKGBUILD
[msi]: https://www.microsoft.com/en-us/download/details.aspx?id=108706
[gdsc]: https://github.com/torvalds/linux/blob/master/drivers/clk/qcom/gdsc.c#L56-L78
[parf]: https://github.com/torvalds/linux/blob/master/drivers/pci/controller/dwc/pcie-qcom.c
[hci-spec]: https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core_v7.0/out/en/host-controller-interface/host-controller-interface--hci--functional-specification.html
[hid-spec]: https://www.usb.org/sites/default/files/hut1_5.pdf
