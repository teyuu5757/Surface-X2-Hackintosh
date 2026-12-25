# M7 · Adreno X2-85 and desktop responsiveness

**Development rule** Before starting any feature, inspect [Guoguang’s upstream project](https://github.com/sqlsec/Snapdragon-Hackintosh). Check the target hardware revision, memory mappings and interface requirements against device logs where applicable. Distinguish measurements from assumptions. During initial bring-up, reuse compatible code directly and retain license notices. Record the revision, reused paths and any hardware differences that require changes.

**M7.8 · 26C60 desktop r20, partially verified on Surface.** One boot entry retains the [CPU Metal][desktop] compatibility and recovery paths. Other peripherals move to M8.

## r20 · Surface test results

[measured] Source snapshot `f2a2739627`. A 13-inch Surface Pro, 12th Edition, with X2 Elite, Adreno X2-85, 16 GB and the internal 2880 × 1920 display booted the 26C60 desktop from a T5. EFI record 28 matched the kernel journal. WindowServer logged the matching plug-in revision. Only one GPU session ran. **M7.8 is partially verified. The desktop still stutters.**

| Area | Result | Scope |
| --- | --- | --- |
| Metal connection and probes | Passed | Upload and readback, fill, copy and fixed triangle passed. The GPU also completed 10 clears. |
| Final pass and display | Passed | The GPU handled 26 frames and released all 26 source mappings. Of 24 indexed draws of already composed images, 23 flipped directly. Across all paths the DPU latched 24 of 24 asynchronous flips, with 0 pending. |
| Hardware cursor | Passed this session | 79 updates, 0 losses. Sustained operation remains unverified. |
| App and WindowServer shaders | Failed | The initial checks rejected 13/13 app and 65/65 WindowServer pipeline attempts. Each group recorded 0 GPU draws and no publications. |
| GPU shutdown and resource restoration | Failed | The scheduled readback mismatch ran at about 21.12 seconds. The bus handshake failed with `halt=0`, `released=0` and `restore=0`. The driver kept GPU mappings wired and blocked restart. The CPU path remained available. |
| Rendering after wake | Did not run | There was no second session. The initial copy probe provides no evidence of a post-wake copy. |

### Stutter and measurement scope

[measured] One boot each of r19 and r20. The [display driver](../../tools/surface-m5/SurfaceDisplay.cpp) snapshot includes startup. For the first 33 frames, mean presentation time changed from 133.67 ms to 110.88 ms. The count taking at least 16.67 ms went from 33 to 28. First GPU presentation took 79.56 ms on r19 and 80.64 ms on r20. The r20 source check took 70.62 ms. The first indexed draw also required a separate 62.79 ms full-frame check.

[measured] Mean presentation time during the r20 GPU session was 14.14 ms over 26 frames and 8.65 ms for the 20 frames after the first checkpoint. Both samples time presentation alone. The workloads differed. These samples cannot establish desktop FPS, CPU utilization or a sustained speedup.

### Open issues and retest criteria

1. **Shutdown**. [measured] Before releasing the GMU graphics vote, the driver saw `req=0 initialack=3`. Rewriting zero left `redrive=1 clear=3 beforedrop=0` and `bus-in-use`. [inference] Reading ACK earlier did not resolve the failure. Compare the successful r17 and r18 sessions and trace GX and CX requests, acknowledgments and clocks by phase. Confirm release and restoration, then verify wake, copy and presentation in a second session.
2. **Shaders**. [measured] `wps=wstate=65`, `aps=astate=13`, `issued=0`. The [pipeline checks](../../tools/surface-m7/metal-plugin/SurfaceLayer.h) group several rejection causes together. The exact condition remains unknown. Separate AIR reader, function constant, format, blend and depth/stencil checks. Require both GPU completion and plug-in publication for apps (`appok/acommit`) and WindowServer (`wsok/wcommit`).
3. **Responsiveness**. [PENDING_USER] Once both issues are resolved, repeat window dragging and scrolling under a matched workload and measure 1% lows using the retest steps below and the [benchmark procedure][bench]. On failed shutdown, read confirmed earlier work from `pre_shutdown` and keep the session marked `stopped`.

r20 has one boot entry. The [historical r8 patch](../../patches/efi/surface-m7/0001-r8-recovery.patch) is inactive. If the desktop fails to start, match the external disk to its backup, then restore the corresponding boot files from the full pre-update EFI backup. Keep the original CPU plug-in, Data and other boot entries intact.

### r20 implementation and host tests

- [upstream and implementation] We checked Guoguang’s `X1EAdrenoCp.cpp`, `stage4-native-metal` and [display code][original15] at `eaa3489`. A separate plug-in retains xnulinux `4dd4027` resources and queues and translates Metal AIR. [SnapMetal][snap] `8fe64cb`, [air2ir3][air] `55865cc` and the [Snapintosh][si] `940eeb9` command validator generate and check fixed programs for the X2-85 memory and shader layout. The kernel accepts validated data only.
- [implementation] The plug-in implements a subset of app and WindowServer vertex and fragment programs. One BGRA8/RGBA8 pass can transform triangles and quads, interpolate colors, sample a texture, apply per-channel multiply/add operations and blend premultiplied colors. Linear BGRA IOSurface plane zero can be imported in place. Staging and readback still use the CPU. Complex control flow, multiple passes, compute and unsupported state keep the CPU path. Publish only a complete batch or replay it in order.
- [measured, Mac] Across both architectures, 16 [comparisons](../../tools/surface-m7/tests/layer_host.py) matched exactly for colors and failure replay, with texture differences of at most 1 code value. All 21 r19/r20 compatibility comparisons were identical and 5 interrupted writes rolled back. The Mac GPU ran the equivalent program. Adreno commands were generated, validated and exercised in simulation.

## r19 · WindowServer stores and asynchronous flips

- [measured] During Surface EFI boot 26, r18 verified CB2 and CB107 with both translation stages disabled. Two GPU sessions imported 190 frames, latched 188 direct flips and recorded 2,288 hardware cursor updates and 591 GPU clears. One indexed request produced zero final draws. Both render probes passed. The second fill/copy test failed verification and the second journal ended at a live checkpoint.
- [measured] Excluding each first frame, mean presentation time was 16.69 ms on r18 and 9.22 ms on r17. The r18 flip waited 9.60 ms on average. The workloads differed. [inferred] Whole-surface metadata could have excluded plane-backed images in r18. The old logs cannot prove which field rejected a frame.
- [implementation] Normalize plane 0 using [Guoguang’s][original15] linear and 16-line `&BGA` conventions and [SnapMetal’s][snap] per-plane queries. Match the completed WindowServer store to the actual swap. Only the kernel can validate the 2880 × 1920 BGRA backing and map it read-only. The GPU uses the [air2ir3][air] indexed program on already composed frames. Count encoded source draws in `backing` separately from `final.draws` and `window.wsdraw`. General application shaders and compute remain on CPU.
- [implementation] Keep at most one flip pending. Wait for the previous cursor update before programming VIG. The display timer checks flush completion, frame advance and both addresses. Never reuse either slot until those checks pass. Inspect `flip.posted`, `latched`, `pending`, `abandoned` and `waitus`. The private blit test waits for command completion, accepts only a current-epoch receipt and retries transient failures on fresh queues. A pixel mismatch stops retries.
- [measured, host] 149 tests, 144 simulated journals, 21 r18/r19 pixel comparisons and five interrupted-update rollbacks passed. QEMU reached EL2. [pending] Verify the Surface’s `windowserver_final_pass_verified`, `indexed_scanout_flips`, `asynchronous_flip_verified`, `blit` and `panel.cmdack` in both GPU sessions. Compare presentation time, cursor continuity and visible artifacts.

## r18 · CB2 translation, DPU 12.2 and the WindowServer final pass

- [measured] On Surface, r17 matched and released 65 + 61 frames in two GPU sessions during EFI boot 25. First-frame verification took 70.226 and 68.325 ms. WindowServer recorded 306 GPU clears, zero application draws on the GPU, zero flips and zero hardware pointer moves. Presentation resumed after the first shutdown. The second journal ends at a live checkpoint.
- [upstream] Keep [Guoguang’s][original15] read-only APPS checks and split cursor coordinates. [measured] Both display streams selected CB2 with `CBAR=0x36b03`. [inferred] Under the [Arm SMMUv2 layout][arm18], type 3 selects CB107 for stage 2 with VMID 3. Its live state needs a hardware reading. [Implementation][domain18] checks both stages, including translation of stage 1 table addresses. It supports disabled stages, 4 KiB stage 1 and 4/16 KiB stage 2 tables. Direct scanout requires the entire GOP and display allocation to resolve to their expected physical addresses. The driver leaves the shared SMMU unchanged.
- [upstream] The [Glymur][catalog15] [layer mixers][lm18] select sources on DPU 12.2. The [controller][ctl18] tracks active pipes and fetches separately. [implementation] Check LM0/1, both VIG sources and the free overlay before touching the hardware cursor. Handle shared and paired layouts. Restore both masks and the blend state on exit. Flip only to the inactive, fenced slot and require a frame advance, completed flush and address readback.
- [implementation] The [SnapMetal][snap], [air2ir3][air] and [Snapintosh][si] build produces three fixed command buffers for X2-85 with 16 relocations each. The [plug-in][render15] matches the WindowServer store to a pinned, read-only 2880 × 1920 BGRA8 IOSurface. A full-screen indexed draw reads the already composed frame. Check all 22,118,400 bytes in private memory before allowing the GPU to render directly into a scanout slot. General application shaders and compute still use CPU compatibility.
- [measured, host] All 145 tests, 144 journal replays and 21 r17/r18 pixel comparisons passed. The model exercised three indexed presentations and two direct flips. Corrupting the first frame blocked the flip. QEMU reached the EL2 handoff. [pending] Correlate `M7 nested`, `mixer` and `final` with `zero_copy_flip_verified` and `hardware_cursor_verified`. Track `windowserver_final_pass_verified` separately from `windowserver_draw_verified` and `full_metal_rendering_verified`.

## r17 · First frame, display routing and automatic GPU wake

- [measured] r16 imported and unmapped 171 frames on Surface. First-frame validation took 3,424.657 ms. The remaining 170 presentations averaged 9.36 ms after excluding the slowest frame. The DPU counter did not advance. There were zero flips, zero hardware pointer moves and zero successful replies to 41 WindowServer probes. The last checkpoint was in the first session.
- [upstream] Reuse display address checks, counter enablement and split-screen cursor handling from [Guoguang][original15] `eaa3489`, scanline sampling from [SnapAdreno][beam17] `a2d43d0`, the [Snapintosh][intf15] INTF5 layout and M5 stream matching. [inferred] The public IORT sample for this model has a byte sum of `0x72`. Use its routes only as hypotheses. Require a valid IORT from this boot.
- [implementation] `proof=31` requires three memory checks and both display routes. Inspect all 186 APPS MMU-500 slots and current translations read-only. After matching the panel and pipes, enable frame and line counters if needed. Check scanline wrap, latched flips and cursor position, then restore the previous state on exit. Inspect `M7 apps`, `beam` and `dpu`. Direct flips skip CPU frame copies. GPU transfers remain.
- [implementation] Read back the first imported frame in bulk once and compare all 22,118,400 bytes in cache. Compare `service.firstus`, `service.checked` and `source.verifyus`. Reuse [SnapMetal][fill17] fill commands for eligible mixed-pass clears. Retry the Metal probe while idle and check receipts per session. Use `wsclear` and `wsdraw` to separate real work from the probe. General shaders, indexed draws and compute still run on the CPU.
- [implementation] Request a stop after about 20 seconds of first-session service (`service.end=2`). Restart the GPU automatically only after complete resource recovery. Check `automatic_resume_presented` and `gpu_wake_verified` across adjacent journals. System sleep requires a separate test.
- [measured, host] 142 tests, 144 simulated journal replays and 21 pixel comparisons between the r16 and r17 plug-ins passed. Simulations covered two direct flips, cursor travel across the seam, presentation after wake and fallback on failure. [pending] Verify frame and pointer visibility, first-frame latency, acceleration coverage and presentation after wake on Surface.

## r16 · Presenting WindowServer frames and restarting the GPU

- [measured] On Surface, r15 completed 522 jobs. Across 22 changed and 3 unchanged frames, presentation averaged 67.84 ms, including 61.60 ms fetching the source. No DPU flips or hardware pointer moves were confirmed. The only Metal draw was the probe. The next GPU session stopped at ownership with firmware result 0x100 and HFI status 1.
- [upstream] The display uses [Guoguang’s][original15] `ioSurfaceID`, split-plane layout and `X1EAdrenoGmu.cpp` restart sequence at `eaa3489`. It retains [Snapintosh INTF5][intf15] `940eeb9` and [SnapMetal][snap15] `8fe64cb` with air2ir3 `55865cc`. The 26C60 bridge uses typed operations on X2-85. The separate xnulinux overlay at `4dd4027` keeps its own license.
- [implementation] SAM keeps the sealed EFI snapshot before the radio reuses its pages. The display checks the session, mapping, active pipes and moving frame counter. A single prepared, linear 2880 × 1920 swap is temporarily mapped read-only in CB0. The first imported frame of each session is compared byte for byte. Later direct flips render into the inactive slot without CPU staging or a shadow copy. Unmap follows the GPU fence and ASID sync. Restore reads the last latched slot. Padded transparent pointer borders can be trimmed to fit the split 128 × 128 planes.
- [implementation] After the first verified idle shutdown the worker exercises one automatic GPU restart. Later restarts require activity. A single-use ticket, held reset, powered-down GX, quiet bus and new acknowledgements protect the warm path. System sleep requires separate verification.
- [acceptance] Check `wake` and `gpu_wake_verified`, `handoff`, `source.direct`, `dpu.flips` and `dpu.moves`. A direct flip removes CPU frame copies but still uses a GPU transfer. `window.matched` correlates a WindowServer Metal store with the actual swap. `wsclear` counts GPU fills and `wsdraw` excludes probes. Mixed render passes can use a GPU-filled stripe for compatible clear operations. General draw shaders and compute still use the CPU compatibility renderer. Keep `full_metal_rendering_verified` false.
- [measured, host] The simulated warm session imported and unmapped three frames and flipped two. A deliberately corrupted first frame stopped the path and retained its pin through teardown. Eight contradictory records were rejected. [pending] Measure presentation and verify visible cursor movement on Surface.

## r15 · Render commands, presentation and pointer

- [measured] The last complete r14 sample recorded 3,513 GPU submissions. It covered 32 changed desktops and one unchanged frame. Preparation took 90.772 s of 91.001 s across those 33 attempts. WindowServer reported 524 compatibility render passes, 25 compute passes and three blits. The journal ended before shutdown. These counts cannot establish CPU utilization or frame rate.
- [upstream] Followed [Guoguang’s display implementation][original15] at `eaa3489` for cached comparison, dual VIG scanout, split DMA cursor clipping and rollback. [Snapintosh][intf15] at `940eeb9` supplies the INTF5 clock and frame counter definitions. The [Glymur hardware catalog][catalog15] and [device tree][soc15] are specifications only. X2 uses independent SMMUv3 checks in [DisplayBoard][board15]. No X1 stream or context writes are reused.
- [implementation] The fallback reads each source row once before comparing cached 16-row bands. The previous pointer stays visible during staging. [SplitDisplay][engine15] updates the cursor asynchronously and coalesces motion. The old GOP remains available when the panel layout, RAM ownership, both display streams or latch checks fail.
- [implementation] EFI reserves either two private scanout buffers and two 128 × 128 cursor images, only the cursor pair, or neither. The GPU renders to the inactive scanout buffer. The DPU can display that buffer without another framebuffer copy. The initial IOSurface read and a CPU recovery shadow remain. End-to-end zero-copy and general WindowServer GPU composition are pending.
- [implementation] [SurfaceRender][render15] accepts isolated shared BGRA8/RGBA8 clears and one exact 64 × 64 BGRA8 pipeline from [SnapMetal][snap15] `8fe64cb` and air2ir3 `55865cc`. Check the 4,096-pixel probe separately from application work. Mixed encoders, other shaders and compute retain the compatibility path.
- [measured] Host tests covered 140 checks, three ring wraps in 290 submissions, 21 reference pixel comparisons and delayed or missing display acknowledgements. [pending] On Surface, verify `M7 dpu` and `M7 native`. `route` 0, 1 and 2 select GOP, cursor only and paired scanout respectively. Compare `targets` with `flips`, check `moves`, `reason`, `lost` and `drawack`, then compare `fetchus`, `diffus` and `packus` with r14. Application draws exclude `drawtest`. A `live_checkpoint` cannot certify shutdown.

[measured] On Surface, r13 completed the WindowServer handshake, a 16 KiB Metal test upload and 67 main-frame transfers. Changed blocks accounted for 68,408,832 bytes, 4.62% of those frames. GPU copies averaged about 1.20 ms. Presentation of the first 65 frames including warm-up averaged 108.095 ms. These figures cover different samples. There were no ordinary uploads, and CPU code blended the pointer.

## M7.8 · GPU presentation and Metal commands

- [implementation] The [desktop broker][broker] packs changed bands of 16 rows and presents up to eight contiguous runs. It merges more fragmented updates into a bounding span. The first frame and any frame following CPU fallback repaint the entire panel. Identical frames increment only `unchanged`. The GPU blends a premultiplied pointer in a private tile, writes the visible crop and restores the old position from the clean desktop on movement.
- [implementation] The display provider verifies the 2880 × 1920 console and 11,520-byte stride. Only a contiguous, aligned physical extent disjoint from the wired pool can supply the fixed GPU target. All 5,400 pages are non-executable with an unmapped page at either end. Clients cannot specify addresses, mappings or packets. The GPU never samples the panel. CPU presentation remains available during startup, with no panel mapping, on contention or after errors.
- [implementation] The [Metal plug-in][plugin] retains xnulinux resource and queue handling. Ordinary shared uploads, copies and fills support 16 KiB through 4 MiB with private kernel padding. Independent copies and fills execute in order at commit. Other encoders, events, unresolved dependencies and unsupported resources use the compatibility path. General shaders, compute and WindowServer's internal window composition still use CPU rendering. SnapMetal and air2ir3 cover a fixed triangle.
- [implementation] Each session lasts up to ten minutes or about 8,192 commands. From the second session, idle shutdown requires at least 28 seconds of service and 10 seconds of inactivity. Renewed activity can restart the GPU after verified shutdown, unmapping and resource restoration. Each session uses a new `surface-m7-r20.log` or four-digit suffixed file, with 2,048 slots. A logging or recovery failure stops GPU use.
- [acceptance] Inspect `M7 panel` and `M7 work`. Check `gpu_panel_fence_verified`, `gpu_cursor_composition_verified`, `metal_command_probe_verified` and `application_blits` separately. The display fence reports completion. Check the visible image on the panel. Plug-in counters `legacyrender`, `legacycompute` and `legacyblit` are diagnostic. Full hardware Metal rendering remains unverified.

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

## M7.4 · Gen8 2D rendering and the desktop cursor

- [upstream] The [Surface Linux device tree][board] describes the board. The [original driver's blit tests][blitprobe] cover cache ordering. The [Mesa X2-85 profile][dev7], [cache layout][cache7], [register descriptions][reg7] and [Turnip 2D path][tu7] specify Gen8 command fields. The original A740 Metal bundle cannot be used unchanged here.
- After the r6 write test, the [2D renderer][raster7] draws four overlapping rectangles, copies the result to a second texture and blends a premultiplied layer with it. Each pass checks two completion events, 4,096 pixels, the source and guard pages. Only private memory enters the GPU mappings. The display driver retains CPU scanout.
- The [cursor handoff][layer7] copies a small foreground and background tile. The worker tries up to 48 submissions, stopping after eight presentations. Stale, hidden, rotated or oversized cursors stay on the CPU. The display never waits. After eight presentations and verified shutdown, identical layer pixels can reuse the last composited tile. The journal excludes actual desktop pixels and cursor positions.
- [measured] On the Surface, r7 completed the 256-word CP test. The first 2D pass signaled completion after 77 µs with both pointers at 373. All 4,096 pixels differed. The first was zero instead of `0xff1b2345`. No cursor tile was submitted. SQE control stayed at 1 during recovery and the DMA allocation remained wired.
- [upstream] The Linux [X2-85 cache settings][cache8], [render pipe selector][pipe8] and [GMEM setup][gmem8] describe the hardware. [inferred] Missing cache setup or a bad color writeback could explain the r7 mismatch. Neither cause is confirmed on hardware.
- r8 (`0x2707235f`) checks UCHE, CCHE and the render pipe's 15.75 MiB GMEM limit. It checks [render completion and cache writeback][events8] separately. If only the solid color comparison fails, it rechecks the idle queue, fences, mappings, guards and source, then tries four single-texel rectangles once. A fresh target must pass the same exact pixel checks. `rectangle_path` reports the successful method.
- The cursor worker crops transparent padding and clips to the screen. It rechecks the sprite and background before presentation. The `cache8.rejected` bits 1, 2 and 4 mean unavailable, empty and oversized. Only synthetic tiles log pixel samples. Recovery paths 3 and 4 require proof of idle after a pixel error or before the first draw. `pixel_error_recovered` and `setup_error_recovered` report cleanup separately from rendering.
- [measured] Surface r8 passed solid rectangles, texture copy and alpha blending in 93, 115 and 85 µs respectively. All 12,288 comparisons matched. Queue pointers reached 574, six HFI replies arrived and normal shutdown released the allocation. The cursor timed out at `attempts=0 skipped=2`. There was no pixel error to recover from.

## r9 · Independent cursor and recovery test

- [upstream] The [X1E GOP driver][plane9] documents that WindowServer combines the cursor into the main frame when `CursorPlane` is absent. [inferred] This explains why r8 could see a desktop without receiving a cursor surface. The r8 journal alone cannot confirm it.
- r9 (`0x2708235f`) reserves the CPU buffers before advertising the plane at framebuffer startup. The display workloop combines signed motion with the swap origin, handles hide and show, and uses the CPU when a tile changes. `pointer` counts swaps, mapped images, clears, failures, moves, captures, presentations and CPU draws. `waited` is the extra wait in milliseconds. The additional `cache8.rejected` bits 8, 16, 32, 64 and 128 indicate a hidden cursor, missing image, rotation, off-screen bounds and invalid geometry.
- Once the cursor trial ends, the GPU copies a private test texture with one deliberately different source pixel. Only `op=6` may pass with exactly one difference at pixel zero, expected `0xff1b2345` and observed `0xff13c8b2`. Both completions, source and guards must match. `controlled_recovery_verified` requires `path=3`, five shutdown checkpoints, all six replies, restored mappings and clocks, and released memory. This tests recovery after a completed draw. It does not force a GPU hang.
- [measured] The host decoded 134 simulated journals, a textured retry and five CPU fallback cases. All 131 truncated prefixes stayed incomplete. r1–r8 field reports were unchanged. The Mac pixel probe matched in 21/21 cases across two runs.
- [measured] r9 stalled at the Apple progress screen. The EFI ring contains two r9 entries. The latest matches the kernel journal. At least two main swaps completed. Rectangles, copy and blending passed all 12,288 comparisons in 131, 102 and 124 µs respectively. The last record is the end of pass 3. No cursor submission, recovery or shutdown record follows. [inferred] Early cursor negotiation is a candidate. The journal cannot establish the cause.

## r10 · Restoring desktop startup

- The driver follows the [single-plane GOP design][plane9] again. WindowServer handles the cursor in the main image. The worker waits for at least 12 main swaps and progress in two separate one-second samples after the first 15 seconds. The 75-second deadline runs from the first observed frame. On timeout, `gate.enabled=0` and `cpu-only` record a skipped trial. A live display allows the 2D tests and controlled pixel-error recovery. Separate cursor presentation is deferred.
- The optional r8 menu item belonged to r10–r12. [measured] Omitting zero pages reduced 89,292,800 bytes to 65,156,392. The [EFI decoder][pack10] reproduced the exact kernel in a host test. QEMU booted both options to the EL2 handoff and rejected a corrupt recovery kernel and device tree separately. The recovery tag starts with `0x27f8` and cannot arm r8 GPU access.
- [measured] r10 on Surface reached 29 desktop frames after 42 seconds. Rectangles, copy and alpha blending took 132, 133 and 134 µs. All 12,288 comparisons matched. The deliberate one-pixel mismatch took recovery path 3, with all five shutdown checks complete after 7,795 µs. This covers an idle engine with incorrect output. Recovery from a hard GPU hang remains unverified.

## r11 · Gen8 shaders and SnapMetal offscreen rendering

- [upstream] [SnapMetal][snap] targets X2-90 and uses [SnapAdreno][sa] through IOGPU. [air2ir3][air] translates AIR through Mesa NIR and ir3.
- [measured] On the Mac, the [recorder][mh] compiles one Metal vertex/fragment pair for the X2-85 with air2ir3 (ABI 6, `0x44070031`). The physical resource check remains `0x44060030`. SnapMetal uses six CCUs and 15.75 MiB of GMEM. The Mac reference image matched the independent integer edge test at 4,096/4,096 centres. The [validator][mv] runs Snapintosh’s [relocator and allowlist][sib] and builds the [two-thread submission][sring]. The recorder simulates IB availability and captures the commit. The Surface receives only this hash-pinned workload.
- [measured] Surface r11 completed the [offscreen draw][sm] in 173 µs. All 4,096 pixels matched, including 1,152 foreground and 2,944 background pixels. Controlled recovery and release passed. WindowServer stayed on the CPU during this test.

## r12 · Metal and WindowServer transfers

- [implementation] The existing IOAccelerator selects a separate [xnulinux Metal plug-in][plugin] for r12. It reuses the original CPU runtime. Shared, default-cache `newBufferWithBytes:length:options:` uploads from 16 KiB to 4 MiB in multiples of 4 KiB can use a [fixed copy request][client]. Shaders for ordinary applications, compute and window composition still run on the CPU. The pinned SnapMetal triangle remains a separate test.
- [implementation] After the triangle, one 2880 × 1920 calibration must match byte for byte. A [single owner][broker] then serializes transfers through two private buffers. Only the kernel builds packets. No application or GOP memory is mapped for DMA. WindowServer can send the final unrotated frame through the GPU. The CPU checks the entire result and writes changed 256-byte blocks to GOP. Contention or failure uses the CPU path. The first frame after a CPU swap is written in full.
- [implementation] A 16 KiB WindowServer upload checks the Metal entry and return value. The worker records calibration, periodic samples, final counts and recovery in the one-shot journal. After an initial 28 seconds, 10 quiet seconds end the session. Limits are 8,192 transfers or approximately ten minutes. The CPU takes over afterward. A pre-existing r12 journal prevents a second hardware run.

- [measured] The r12 Surface trial calibrated a 2880 × 1920 GPU copy in 1,201 µs. The kernel counted 69 WindowServer clients before IOKit checked access. The system log recorded 54 explicit denials for `SurfaceMetalClient`. No Metal probe, upload or desktop transfer completed. All 33 desktop frames used CPU copies (134,069 µs mean). The cursor layer supplied 228 images and one clear. The old eligibility check excluded any frame with a cursor.

## r13 · Accelerator ownership and cursor-compatible presentation

- [implementation] [IOAccelerator][accel13] creates, attaches and starts its own user client. Only the private transfer broker is obtained from the display. The system checks the connection against the accelerator. The driver requests no wildcard sandbox grant for this build. A denied open stops retries. An accepted status call, GPU completion, delivery and Metal readback are separate checkpoints.
- [implementation] [Scanout][gop] keeps a clean desktop. It restores the old cursor before a sparse update, publishes the new frame and blends the current pointer on the CPU. Cursor-only swaps avoid GPU submission. Rotation, contention and failed readback retain CPU presentation.
- [measured] r13 acknowledged the test upload and submitted main frames with the pointer displayed. The shutdown and resource restoration checks passed.

## What r20 checks in one boot

1. **M7.1 Resources and baseline**. EFI stores DSDT, GPU0 aperture, interrupt, IORT routing and command database reservation checks in the high 32 bits of board in `SURFLOG/M66.BIN`. The kernel records main frame copy count, mean and peak time, and copies taking over 16.67 ms. These timings exclude application rendering.
2. **M7.2 Power and firmware**. A [separate worker][driver] waits up to 120 seconds for a first frame, then applies the progress checks above. Matching resources and a synced first journal entry are required before reading power levels, checking clocks and ownership, installing separate [page tables][mem] for the GPU and GMU, loading the GMU and waiting for HFI replies. Conflicting streams and active contexts stop the test. The Wi-Fi SMMUv3 stays untouched.
3. **M7.3 Offscreen writes**. The [command processor test][trial] uses SQE and AQE to write a fixed color to a private 16 × 16 buffer. It checks all 256 pixels, the page guard, queue pointers, a separate completion marker and faults. Success also requires shutdown and restoration. If DMA quiescence or table restoration cannot be confirmed, the allocation remains wired until reboot.
4. **M7.4–M7.6** Run the 2D checks and the 64 × 64 triangle. The two `M7 triangle` records must bracket a successful readback with matching BV/BR timestamps, 1,152 foreground and 2,944 background pixels and intact guards and code.
5. **M7.7** Match the hardware receipt, Metal readback and desktop frames separately. Check the controlled mismatch and resource restoration after transfers stop.
6. **M7.8** Check the display streams, DPU flips, hardware cursor, first-frame time and actual WindowServer Metal operations. Match the first shutdown to presentation after wake.

## Build and acceptance

- [upstream] Prepare `gen80100_gmu.bin`, `gen80100_sqe.fw` and `gen80100_aqe.fw` from [linux-firmware][fw] locally. Set `SURFACE_M7_FIRMWARE` to their directory throughout the 26C60 dual USB + SAM desktop collection, EFI and packaging steps. The [build checks][pin] verify lengths and SHA-256 digests. Keep firmware and build products local. Unset the variable to build the original CPU desktop.
- Use local clones of [Snapintosh][si], [SnapMetal][snap], [air2ir3][air] and Mesa at the pinned revisions. The [host build][mh] requires macOS arm64 with Xcode Metal tools, static LLVM 22.1.8, zstd, pkg-config, Meson, Ninja and Mesa’s Python dependencies. It creates `snap-x285-v1.bin`, `snap-window-v1.bin` and `snap-layer-v1.bin` next to the three firmware files. Keep all six local. To reuse a Mac air2ir3 tree with `build/libAdrenoCompiler.dylib`, omit `--mesa` and `--llvm`.

```sh
python3 -B tools/surface-m7/metal_host.py \
  --snapintosh refs/Snapintosh_Snapintosh --snapmetal refs/Snapintosh_SnapMetal \
  --air refs/Snapintosh_air2ir3 --mesa "$MESA_SRC" --llvm "$LLVM_PREFIX" \
  --firmware "$SURFACE_M7_FIRMWARE"
```

- Build the side-by-side plug-in on an arm64 Mac with the 27 SDK, the pinned xnulinux checkout and the CPU bundle matching Data. Verify the signature and install the new bundle beside `XnuCpuMetal.bundle` in `/Library/GPUBundles` on the target Data volume before switching the EFI files. Preserve the CPU bundle and keep binaries out of Git.

```sh
python3 -B tools/surface-m7/metal-plugin/build.py refs/AFK-surf_xnulinux \
  "$CPU_BUNDLE" "$OUT/SurfaceMetalR20.bundle"
codesign --verify --strict --all-architectures "$OUT/SurfaceMetalR20.bundle"
```

- [measured] `python3 -B -m unittest discover -s tools/surface-m7/tests` covers ARM64 compilation, ACPI, seven existing GPU tests, a [simulated device][sim] and logs. ASan and UBSan runs passed 153 fault scenarios and 32 resource mismatches. Setting the variable above repeats the simulation with the actual firmware files. All 150 M5–M7 tests passed. QEMU verified USB boot, stale kernel rejection and EFI logging. It did not emulate X2-85 execution.
- [measured] The host passed six Metal uploads and five blits with the CPU fallback, 21/21 reference pixel tests and 144 simulated journals. A 292-transfer simulation crossed three ring wraps. The host exercised the client with mock descriptors, two sparse cursor positions and a clear. QEMU reached EL2 with one r20 entry. These tests cannot simulate the guest sandbox.
- **Test** Boot r20. Stay on the desktop for at least two minutes. Open a few apps, drag a window, scroll and move the pointer across the center and into all four corners. Repeat after one minute and shut down normally.
- Match each [report][report] to the EFI session. Compare `round`, `active_cpu_frames`, `active_cpu_cursors`, `gpu_frame_mean_us` and `present_mean_us` across sessions. `hybrid-transfer-verified` covers a test upload and frame transfers. Verify `controlled_recovery_verified` separately.
- [pending] Measure window-drag FPS, 1% lows and frame copy times on Surface using the [benchmark procedure][bench]. A faster desktop has yet to be demonstrated.

```sh
python3 -B tools/surface-m7/gpu_report.py surface-m7-r20.log --efi SURFLOG/M66.BIN
python3 -B tools/surface-m7/gpu_report.py --latest-desktop . --efi SURFLOG/M66.BIN
```

[accel13]: ../../tools/stage1-kc/native-display/X1ECpuMetal.cpp
[plugin]: ../../tools/surface-m7/metal-plugin/build.py
[client]: ../../tools/surface-m7/MetalClient.h
[broker]: ../../tools/surface-m7/MetalBridge.h
[driver]: ../../tools/surface-m7/GpuDriver.h
[mem]: ../../tools/surface-m7/GpuMemory.h
[trial]: ../../tools/surface-m7/GpuTrial.h
[sim]: ../../tools/surface-m7/tests/trial.cpp
[pin]: ../../tools/surface-m7/firmware.py
[report]: ../../tools/surface-m7/gpu_report.py
[fw]: https://kernel.googlesource.com/pub/scm/linux/kernel/git/firmware/linux-firmware/+/0364daaa28a266252de482995109d7baff1959e8/
[gop]: ../../tools/surface-m5/SurfaceScanout.h#L136-L197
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
[blitprobe]: ../../tools/stage4-native-metal/probes/native-metal/blit.cpp
[raster7]: ../../tools/surface-m7/GpuBlit.h
[plane9]: ../../tools/stage1-kc/native-display/X1EGopDisplay.cpp#L5256-L5260
[layer7]: ../../tools/surface-m7/CursorLayer.h
[dev7]: https://github.com/chaotic-cx/mesa-mirror/blob/main/src/freedreno/common/freedreno_devices.py
[cache7]: https://github.com/chaotic-cx/mesa-mirror/blob/main/src/freedreno/common/fd6_gmem_cache.h
[reg7]: https://github.com/chaotic-cx/mesa-mirror/blob/main/src/freedreno/registers/adreno/a6xx.xml
[tu7]: https://github.com/chaotic-cx/mesa-mirror/blob/main/src/freedreno/vulkan/tu_clear_blit.cc
[cache8]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a8xx_catalog.c#L264-L305
[pipe8]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a8xx_gpu.c#L17-L65
[gmem8]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a8xx_gpu.c#L780-L786
[events8]: https://github.com/chaotic-cx/mesa-mirror/blob/main/src/freedreno/common/freedreno_gpu_event.h
[pack10]: ../../tools/surface-m7/CompactKernel.h
[snap]: https://github.com/Snapintosh/SnapMetal/tree/8fe64cb8599dcb37e6d922eb9204477d60a7c719
[sa]: https://github.com/Snapintosh/SnapAdreno/tree/a2d43d0c9d9d6b0035d3da9f361d7ccfa5bfd37e
[air]: https://github.com/Snapintosh/air2ir3/tree/55865cc84c1523d48fa469fff693c2164bf9c1b9
[si]: https://github.com/Snapintosh/Snapintosh/tree/940eeb95ba637528dc45ba098e6b8091163dd489
[sib]: https://github.com/Snapintosh/Snapintosh/blob/940eeb95ba637528dc45ba098e6b8091163dd489/compat/adreno-ib-command.c
[sring]: https://github.com/Snapintosh/Snapintosh/blob/940eeb95ba637528dc45ba098e6b8091163dd489/compat/adreno-ib.c#L61-L90
[sm]: ../../tools/surface-m7/GpuMetal.h
[mh]: ../../tools/surface-m7/metal_host.py
[mv]: ../../tools/surface-m7/metal_validate.c

[original15]: https://github.com/sqlsec/Snapdragon-Hackintosh/blob/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a/tools/stage1-kc/native-display/X1EGopDisplay.cpp
[intf15]: https://github.com/Snapintosh/Snapintosh/blob/940eeb95ba637528dc45ba098e6b8091163dd489/compat/dpu-intf.h
[snap15]: https://github.com/Snapintosh/SnapMetal/blob/8fe64cb8599dcb37e6d922eb9204477d60a7c719/harness/native-texture.m
[catalog15]: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/msm/disp/dpu1/catalog/dpu_12_2_glymur.h
[soc15]: https://raw.githubusercontent.com/torvalds/linux/master/arch/arm64/boot/dts/qcom/glymur.dtsi
[board15]: ../../tools/surface-m7/DisplayBoard.h
[engine15]: ../../tools/surface-m7/DisplayEngine.h
[render15]: ../../tools/surface-m7/metal-plugin/SurfaceRender.h
[beam17]: https://github.com/Snapintosh/SnapAdreno/blob/a2d43d0c9d9d6b0035d3da9f361d7ccfa5bfd37e/src/AdrenoDisplayBeam.h
[fill17]: https://github.com/Snapintosh/SnapMetal/blob/8fe64cb8599dcb37e6d922eb9204477d60a7c719/AdrenoMetal/AdrenoFillCommands.m

[arm18]: https://documentation-service.arm.com/static/5f900d34f86e16515cdc08fb#page=247
[domain18]: ../../tools/surface-m7/DisplayDomain.h
[lm18]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/disp/dpu1/dpu_hw_lm.c
[ctl18]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/disp/dpu1/dpu_hw_ctl.c
