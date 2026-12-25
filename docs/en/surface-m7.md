# M7 · Adreno X2-85 and desktop responsiveness

**Development rule** Before starting any feature, inspect [Guoguang’s upstream project](https://github.com/sqlsec/Snapdragon-Hackintosh). Check the target hardware revision, memory mappings and interface requirements against device logs where applicable. Distinguish measurements from assumptions. During initial bring-up, reuse compatible code directly and retain license notices. Record the revision, reused paths and any hardware differences that require changes.

**M7.1–M7.3 · 26C60 desktop trial r6 passed one hardware run.** There is one boot entry. WindowServer still uses [CPU Metal][desktop] and GOP. A background thread runs the GPU test once. The test pattern stays off screen.

## Reuse and porting work

| Source | Reuse | Porting work |
| --- | --- | --- |
| [X1-85 driver][x1] | Keep the [NativeAdreno user client ABI][abi], buffer handles, fences and host tests. | [upstream] X1 fixes the device ID, 3 MiB of GMEM and UBWC parameters. Retest the page table algorithms and verify address widths, context banks and power sequencing. |
| [Metal plug-in][metal] | Keep the Metal front end, resource management and pixel tests. | [upstream] The command generator targets A740. Shader compilation, descriptors and PM4 commands need Gen8 support. |
| [Linux Mahua][mahua] and [Surface 2076][board] | Use GPU, GMU, clock, interrupt and memory mapping information as specifications. | [upstream] The Omarchy patch was tested on the LCD model. A separate [WebGL result][oled] reports X2-85. Linux driver code stays out of Darwin. |

## Evidence and limits

- [measured] The target has an X2-85 and a 2880 × 1920 GOP with four bytes per pixel. The M5 Windows IORT inventory records a type 3 node at 0x03da0000 spanning 0x40000. The [r15 GPU0 check][acpi] only confirms the display aperture. Wi-Fi uses SMMUv3 at 0x15480000.
- [inferred] The [full-frame path][gop] copies pixels into a shadow buffer and then to GOP. The two copies total 42.1875 MiB per desktop frame. Cursor-only updates skip them. Actual frame rate and memory bus traffic remain unmeasured.
- [upstream] The [SoC description][soc] gives the GPU a dedicated MMU-500. GPU stream IDs are 0 and 1, with 5 for the GMU. The [Gen8 catalog][gpu] selects gen80100 GMU, SQE and AQE firmware. The [slice rules][slices] derive the driver ID from 0x44060000 and the active slices. Three slices give 0x44060030 and 15.75 MiB of GMEM.
- [measured] The [read-only probe][probe] found a 0x03d00000 aperture followed by raw interrupt numbers 332, 336 and 333 in the [public firmware sample][sample] DSDT. Its IORT failed validation with a byte sum of 0x72 modulo 256. This result says nothing about the live table's checksum and grants no hardware access.

## From the r1 hardware run to r2

- [measured] The matching EFI and kernel records showed `0x2700231f`, 1,103 prepared pages and a valid power level table. r1 stopped at step 5 with `fail=9009` and `last=08000000`. The driver encodes failures as register offset plus one. CXO_AON at offset `0x9008` did not echo bit 0. Cleanup succeeded before the private MMU or firmware started. Two initial CPU copies averaged 134.619 ms. This sample cannot establish a desktop frame rate.
- [upstream] The [Glymur clock list][gates] orders CB, CXO_AON and RSCC_XO_AON together. The [clock controller][cc] requests enablement. [Branch status][status] uses the clock-off and NoC state fields. The [GMU sequence][startup] and [X2-85 bus configuration][qsb] guide the firmware and message checks.
- [inferred] The r1 request-bit check can reject a running branch. r2 issues all three requests before checking status, keeps lock and timeout checks and records before and after values. It verifies firmware memory, configures the four bus ports, syncs a journal entry before releasing reset and publishes each queue index after the payload. The decoder reports clock failure, firmware readiness, HFI readiness, responses and individual MMU faults. The r1 journal stays intact.
- [measured] The r1 clock value passed in a simulated bus run with the pinned firmware. The host decoded 45 simulated journals from the driver format.

## r2 hardware results and r3 page permissions

- [measured] On the Surface, r2 recorded `0x2701231f`, all 12 clock branches running, PLL lock, three active slices (`0x7`) and 15.75 MiB of GMEM. Both MMU contexts were bound. Firmware readback gave `0x50020026`. GMU startup stopped at step 9 before HFI, with `ready=0`, `FSR=0x408` and `FSYNR0=0x50063`. Cleanup succeeded and the CPU desktop stayed available. r2 did not record the fault address.
- [upstream] Linux uses `IOMMU_PRIV` for the [fixed GMU cache][priv]. This keeps the unprivileged access bit clear in [stage 1 descriptors][pte]. The [fault status register][fsr] uses bits 10–9 for the translation format. A value of `0x400` alone does not signal a fault.
- [inferred] The r2 syndrome indicates a level 3 permission fault on a privileged instruction fetch. The cache mapping is the leading suspect. The exact page remains unconfirmed.
- r3 checks 1,031 privileged-only pages for firmware, dummy and debug memory and 72 shared pages for HFI, logs and graphics before releasing reset. Before cleanup it saves the first fault per context. The decoder reports the 64-bit device address (IOVA), stream ID, access type, level and page attributes in `context_faults`. It marks unstable addresses invalid. The EFI tag with all three interrupts matched is `0x2702231f`.
- [measured] The host decoded 54 simulated r3 journals, including a replay of the r2 syndrome with a synthetic address.

## r3 hardware results and r4 HFI replies

- [measured] The matching r3 boot recorded `0x2702231f`, firmware status `0x100`, HFI status `1` and no active MMU fault. The first performance table request (`0x0010110f`) received header `0x0001030f` in 43 µs. r3 rejected ID `0x0f` at step 11 before inspecting the echoed request and error code. No graphics commands were submitted. The previous `bad=256` was the initial counter. Cleanup succeeded.
- [upstream] The [HFI header][hfiheader] separates the outer response, echoed request and error code. [Linux][hfiack] checks the returned sequence and firmware status. The [Gen8 command processor][cpinit] waits for idle after initialization.
- [inferred] The exact-ID check in r3 explains the early stop. The missing response body leaves the firmware's decision unknown.
- [r4][protocol] accepts a type 1 ACK with either the command ID or `0x7e`. The echoed ID and sequence must match and status must be zero. Each exchange, including slumber, gets a synchronous `reply` record. The `replies` array contains the original words, indices, latency and validation result. The capture is bounded by the published queue and 19 words. Missing and truncated replies are flagged.
- `render_phase` tracks ring initialization, idle checks, submission, fence and readback. Verify `checked=256`, zero pixel and guard errors, the completion cookie and restoration. An early exit leaves `checked=0`. The EFI tag with all three interrupts is `0x2703231f`.
- [measured] The host decoded 72 simulated r4 journals. The r3 header replay used a synthetic reply body. The r1–r3 hardware reports were unchanged.

## r4 hardware results and r5 command processor startup

- [measured] The Surface r4 boot (`0x2703231f`) reached GMU ready and graphics power-up. All six HFI exchanges, including slumber, returned the expected request and zero status. Step 17 stopped at `secure=1` before command submission. Both ring pointers and `checked` were zero. Cleanup succeeded. All four EFI journals recorded EL2 and the same board flags (`0x100ff`).
- [upstream] [Qualcomm's Glymur notes][platform] describe EL2 laptops that do not require a separate ZAP image. [Linux Gen8 initialization][modes] runs CP initialization and waits for idle before choosing the graphics mode according to the platform.
- [inferred] r4 checked the mode too early. r5 requires the matching ACPI inventory, three IRQs, GPU routes, EL2, platform initialization, three slices and the measured MMU IDs. The full EFI tag is `0x2704235f`.
- r5 submits only the ten initialization words first. An occupied engine, a protected region, an unknown mode or a failed readback stops the test. Only after idle and confirmed normal mode does the driver prepare the 16 × 16 write. The seven `engine_history` samples cover entry, setup, initialization, mode readback, pre-submit checks, pixel readback and shutdown entry. Use `render_phase` and `context_faults` to locate an early exit.
- [measured] The host decoded 88 simulated r5 logs. The replay used all six actual r4 replies and simulated the subsequent mode and write operations. Truncation at each of 94 intermediate lines yielded an incomplete result.

## r5 readback and r6 shutdown

- [measured] On the Surface, r5 switched from mode 1 to 0 after CP initialization. Both ring pointers reached 277. The completion marker matched, all 256 pixels matched and neither guard changed. The journal ended with five HFI replies, `cp=0 slumber=0 halt=1 released=0` and `restore=0`. No SQE read after the halt request was recorded.
- [upstream] Linux uses [SQE halt during recovery][recovery]. [Normal GMU shutdown][stop] waits for idle, drains [both GBIF stages][bus], requests slumber and checks activity before CM3 reset. [The Gen8 status registers][gxstatus] distinguish clock gating from loss of GX power.
- [inferred] r5 required the SQE control bits to echo the halt request immediately. This gate prevented slumber. The log cannot distinguish a delayed readback from a different register response.
- r6 (`0x2705235f`) checks the drained ring and fence while holding the GPU awake. It reserves SQE halt for recovery. After dropping the vote, it checks the client and arbiter acknowledgements, clears the bus request and verifies the sixth HFI reply. Two consecutive samples must show GX powered off and the activity bit clear. The driver then verifies CM3 reset, saved controls, stream routes, context banks, memory release and clocks.
- `drain_history` records five checkpoints with elapsed times. `path` is 0 before engine startup, 1 for normal shutdown or 2 for recovery. `drain_error` identifies the first failure. Full restoration requires `routes=7 sync=3 banks=3`, `released=1` and `restore=1`. `pixel_readback_verified` can remain true after a shutdown failure. Only `cp-fill-verified` passes the entire trial.
- [measured] The host decoded 104 simulated r6 logs using the driver's journal format. Replay matched the seven r5 CP samples and first five replies, with the sixth reply taken from r4. All 99 truncated prefixes were incomplete. Reports for hardware revisions r1–r5 were unchanged.
- [measured] The r6 EFI and kernel journals matched one Surface boot. The command processor wrote all 256 pixels correctly and both guards were intact. All six HFI replies passed, including slumber. The driver observed GX power off twice, reset CM3, restored all three stream routes and both context banks, released the wired memory and restored the clocks. No MMU fault was recorded. The decoder returned `cp-fill-verified` with `restore=1` and `pass=1`.
- [measured] The r5 trial stopped after 45.075 ms without completing shutdown. The r6 trial completed in 54.266 ms and reached the last shutdown checkpoint after 7.957 ms of teardown. Each time covers one run with synchronous logging. Neither run measured Metal performance or desktop frame rate.

## What r6 checks in one boot

1. **M7.1 Resources and baseline**. EFI stores DSDT, GPU0 aperture, interrupt, IORT routing and command database reservation checks in the high 32 bits of board in `SURFLOG/M66.BIN`. The kernel records main frame copy count, mean and peak time, and copies taking over 16.67 ms. These timings exclude application rendering.
2. **M7.2 Power and firmware**. A [separate worker][driver] waits up to 120 seconds for the first frame, then waits five seconds. Matching resources and a synced first journal entry are required before reading power levels, checking clocks and ownership, installing separate [page tables][mem] for the GPU and GMU, loading the GMU and waiting for HFI replies. Conflicting streams and active contexts stop the test. The Wi-Fi SMMUv3 stays untouched.
3. **M7.3 Offscreen writes**. The [command processor test][trial] uses SQE and AQE to write a fixed color to a private 16 × 16 buffer. It checks all 256 pixels, the page guard, queue pointers, a separate completion marker and faults. Success also requires shutdown and restoration. If DMA quiescence or table restoration cannot be confirmed, the allocation remains wired until reboot.

## Build and acceptance

- [upstream] Prepare `gen80100_gmu.bin`, `gen80100_sqe.fw` and `gen80100_aqe.fw` from [linux-firmware][fw] locally. Set `SURFACE_M7_FIRMWARE` to their directory throughout the 26C60 dual USB + SAM desktop collection, EFI and packaging steps. The [build checks][pin] verify lengths and SHA-256 digests. Keep firmware and build products local. Unset the variable to build the original CPU desktop.
- [measured] `python3 -B -m unittest discover -s tools/surface-m7/tests` covers ARM64 compilation, ACPI, seven existing GPU tests, a [simulated device][sim] and logs. ASan and UBSan runs passed 110 fault scenarios and 32 resource mismatches. Setting the variable above repeats the simulation with the actual firmware files. All 112 M5–M7 tests passed. QEMU verified USB boot, stale kernel rejection and EFI logging. It did not emulate X2-85 execution.
- **Procedure** After login, drag a window, stay on the desktop for about one minute and shut down normally. Data's `/private/var/log/surface-m7-r6.log` is synced at each checkpoint and prevents a second attempt with this revision. If it exists, the CPU desktop skips the GPU trial. Unresponsive hardware can still hang the first run.
- Use the [decoder][report] to match both logs from one boot. Adjust the command below to point at local copies. Omit the first file for an EFI-only report. Check `last`, `status` and `efi.later_boot`. Only `cp-fill-verified` confirms command processor writes, readback and teardown.
- [planned] Integrate Gen8 shaders, Metal and WindowServer. Compare window-drag FPS, 1% lows and presentation time using the [benchmark procedure][bench]. Require 21/21 pixel tests. No hardware acceleration or frame rate improvement has been measured.

```sh
python3 -B tools/surface-m7/gpu_report.py surface-m7-r6.log --efi SURFLOG/M66.BIN
```

[driver]: ../../tools/surface-m7/GpuDriver.h
[mem]: ../../tools/surface-m7/GpuMemory.h
[trial]: ../../tools/surface-m7/GpuTrial.h
[sim]: ../../tools/surface-m7/tests/trial.cpp
[pin]: ../../tools/surface-m7/firmware.py
[report]: ../../tools/surface-m7/gpu_report.py
[fw]: https://kernel.googlesource.com/pub/scm/linux/kernel/git/firmware/linux-firmware/+/0364daaa28a266252de482995109d7baff1959e8/
[gop]: ../../tools/surface-m5/SurfaceScanout.h#L118-L136
[desktop]: ../../tools/surface-m5/desktop.py#L138
[acpi]: ../../tools/surface-m6/TabletAcpi.h#L248-L249
[abi]: ../../tools/stage1-kc/native-gpu/NativeAdrenoABI.h
[probe]: ../../tools/surface-m7/AdrenoProbe.h
[tests]: ../../tools/surface-m7/tests/test_gpu.py
[bench]: benchmarks.md
[x1]: https://github.com/sqlsec/Snapdragon-Hackintosh/blob/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a/tools/stage1-kc/native-gpu/X1EAdrenoService.cpp#L989-L1006
[metal]: https://github.com/sqlsec/Snapdragon-Hackintosh/blob/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a/tools/stage4-native-metal/build-bundle-on-mac.sh#L103-L111
[mahua]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/arch/arm64/boot/dts/qcom/mahua.dtsi#L141-L147
[soc]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/arch/arm64/boot/dts/qcom/glymur.dtsi#L4253-L4468
[gpu]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/gpu/drm/msm/adreno/a8xx_catalog.c#L1624-L1666
[slices]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/gpu/drm/msm/adreno/a8xx_gpu.c#L90-L125
[board]: https://github.com/omacom/omarchy-pkgs/blob/7330f3d46c5a4805b3a61ba89c4d103c5150eb47/pkgbuilds/linux-omarchy-dtbs/0132-arm64-dts-qcom-mahua-microsoft-surface-pro-12th-edition-Enable-GPU-and-HBR3.patch
[oled]: https://arewearmyet.com/models/microsoft-surface-pro-12th-edition/
[sample]: https://github.com/birkskyum/arewearmyet/blob/fc7b6a4dffb5751ce5d08a81f46acca32b97fee3/acpi/firmware/microsoft-surface-pro-12th-edition/SOURCE.md
[gates]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/clk/qcom/gpucc-glymur.c#L524-L528
[cc]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/clk/qcom/common.c#L351-L363
[status]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/clk/qcom/clk-branch.c#L40-L56
[startup]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/gpu/drm/msm/adreno/a6xx_gmu.c
[qsb]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/gpu/drm/msm/adreno/a8xx_catalog.c
[priv]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/gpu/drm/msm/adreno/a6xx_gmu.c#L1460-L1470
[pte]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/iommu/io-pgtable-arm.c#L476-L488
[fsr]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/iommu/arm/arm-smmu/arm-smmu.h#L183-L217
[protocol]: ../../tools/surface-m7/GpuProtocol.h
[hfiheader]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/gpu/drm/msm/adreno/a6xx_hfi.h#L51-L72
[hfiack]: https://codebrowser.dev/linux/linux/drivers/gpu/drm/msm/adreno/a6xx_hfi.c.html#183
[cpinit]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a8xx_gpu.c#L476-L522
[platform]: https://lore.gitlab.freedesktop.org/drm-ai-reviews/20260522-glymur-gpu-dt-v5-0-562c406b210c%40oss.qualcomm.com/
[modes]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a8xx_gpu.c#L745-L779
[recovery]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a8xx_gpu.c#L831-L854
[stop]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a6xx_gmu.c#L1335-L1396
[bus]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a8xx_gpu.c#L1243-L1264
[gxstatus]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/registers/adreno/a6xx_gmu.xml#L108-L130
