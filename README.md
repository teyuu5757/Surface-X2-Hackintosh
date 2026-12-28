<h1 align="center">Snapdragon SurfaceDarwin</h1>

<p align="center">
  <b>Surface Pro 13-inch, 12th Edition · Native Darwin and macOS 27 port</b><br>
  Snapdragon X2 Elite · Adreno X2-85 · 16 GB RAM · 512 GB NVMe · OLED 2880 × 1920
</p>

<p align="center">
  <b>English</b> · <a href="README.zh-CN.md">简体中文</a> · <a href="README.zh-TW.md">繁體中文</a>
</p>

<p align="center">
  <a href="docs/en/surface-probe.md">M0 / M1 hardware diagnostics</a> · <a href="docs/en/surface-m2.md">M2 build and tests</a> · <a href="docs/en/surface-m3.md">M3 RAM disk</a> · <a href="docs/en/surface-m4.md">M4 SMP and memory</a> · <a href="docs/en/surface-m5.md">M5 USB and APFS</a> · <a href="docs/en/surface-m6.md">M6 tablet features</a> · <a href="docs/en/surface-m7.md">M7 GPU acceleration</a> · <a href="CONTRIBUTING.en.md">Contributing</a>
</p>

The goal is to boot XNU directly from Surface UEFI and reach a usable macOS desktop. The `surface-pro-x2e` branch targets only the 13-inch Surface Pro, 12th Edition with Snapdragon X2 Elite. XNU uses native VHE at EL2. We keep the EL1 path for comparison and reserve `main` for upstream updates.

> [!IMPORTANT]
> **M7 in progress · WindowServer and ordinary apps use the GPU (rc27)**
>
> [measured] The Surface boots the 26C60 desktop from a Samsung T5. XNU runs on all 12 cores at EL2 with VHE. The internal display shows Finder and the Dock. A mouse works through a hub on the other USB-C port. Hardware tests also confirmed battery and external power transitions, touch, brightness adjustment and Wi-Fi association.
>
> [measured] QEMU passed USB keyboard and mouse checks, a 30-minute desktop observation and offline Data readback after an 80-minute run.
>
> [measured] Since rc18 WindowServer composes on the Adreno X2-85 through the native route: Apple's Metal front end over the Mesa Turnip Vulkan driver and a kernel submission interface of our own. With rc27 the desktop and the Dock are right, ordinary apps use the GPU too, opening and closing windows many times no longer froze it, and the GPU runs at up to 572 MHz. The pointer and dragging by hand are smooth; the automatic drag averages 59.3 FPS with a 1% low of 29.5 FPS: tier B is not reached. Sleep and wake are not handled on this route.
>
> [M5 USB and APFS](docs/en/surface-m5.md) · [M6 tablet features](docs/en/surface-m6.md) · [M7 GPU acceleration](docs/en/surface-m7.md) · The T5 has a single desktop boot entry. M1–M4 key numbers below apply to archived diagnostic packages.

**Development rule** Before starting any feature, inspect [Guoguang’s upstream project](https://github.com/sqlsec/Snapdragon-Hackintosh). Check the target hardware revision, memory mappings and interface requirements against device logs where applicable. Distinguish measurements from assumptions. During initial bring-up, reuse compatible code directly and retain license notices. Record the revision, reused paths and any hardware differences that require changes.

## Eight development milestones

| Milestone | Progress [measured] | Acceptance criteria [inference] |
| --- | --- | --- |
| **M0** · Device inventory | **Complete** · Windows hardware inventory and ACPI summary collected. | Confirm the full SKU, CPU, memory, sector sizes, UEFI version and Secure Boot state. |
| **M1** · Firmware probe | **Passed on hardware** · Three cold boots entered EL2. Probe v1.3 confirmed VHE support. | Recheck the boot CPU, counter, framebuffer and memory map. Verify that Windows boots again. |
| **M2** · First kernel output | **Passed on hardware** · One CPU, 4 KiB pages, 13 IRQ 26 interrupts and a normal return to Windows. | Observe `SURFACE M2 PASS` on the Surface with one CPU, 4 KiB pages and a positive timer interrupt count. Boot Windows again. |
| **M3** · RAM disk | **Functional test passed on hardware** · One documented `SURFACE M3 PASS` and a normal return to Windows. | PID 1 starts `probe.bin` and `wait4` reaps that child with exit code 42 and signal 0. Check the return to Windows. Three consecutive cold boots remain a separate stability check. |
| **M4** · SMP and usable memory | **Hardware passed** · Keys 4, 5 and 9 passed with two cores in one cluster, two across clusters and all 12 cores respectively. | Bring up two cores in one cluster, then span clusters and reach all 12 cores. Verify per-core IPIs and timers. Keep reserved ranges out of usable memory. |
| **M5** · Usable desktop | **Complete for now** · Hardware tests confirmed T5 boot, the desktop on the internal screen and mouse input on the second USB-C port. | Boot an external APFS system volume prepared with the upstream hosted flow (unsealed root, `lp-sip0`, staged cryptex contents). Verify WindowServer software composition, USB input and file readback during 30 minutes of light use and across three cold boots. |
| **M6** · Tablet features | [**Current round complete**](docs/en/surface-m6.md) · Power, touch, brightness and Wi-Fi work on hardware. Bluetooth LE reception is confirmed. | Automatic rotation remains unimplemented. Bluetooth pairing, Wi-Fi reconnection and sustained transfers await testing. Type Cover and trackpad work is deferred. |
| **M7** · GPU acceleration | [**In progress · native route, rc27**](docs/en/surface-m7.md) · [measured] WindowServer composes on the GPU with the desktop and the Dock right, and ordinary apps use the GPU too. The automatic drag averages 59.3 FPS, P95 17.3 ms, P99 17.7 ms, 1% low 29.5 FPS; tier B is not reached. | The first route (our own command generation, r1–rc5) reached 1.1–2.0 FPS of dragging on Surface and was set aside. Native route, each [measured] on Surface: off-screen rendering pixel-exact (rc8–rc14); WindowServer on the GPU (rc18); a GPU address window of 3 GiB ends the out-of-memory crash (rc19); texture layout registers written as Linux writes them fix the garbled Dock (rc20); GPU frequency 310 → 572 MHz makes a command buffer 1.68 times faster without raising the frame rate (rc21). Asynchronous submission and frequency scaling with a thermal guard have run on Surface, but the GPU hung at 915 MHz during a drag (rc22). A cap at 572 MHz and other apps on the GPU (rc23); with the context reset as on Linux it has not frozen again, and the drag frame rate was measured for the first time (rc24). The pointer now follows nearly every refresh (rc27). Open: the last pauses while dragging, rows above 572 MHz, recovery from a hang, sleep and wake. |
| **M8** · Other devices | Planned | Camera, audio, internal NVMe (read-only first), video codecs, NPU and USB4. |
| **Dedicated future phase** · Power management | Pending | System sleep, GPU idle power-down, wake and display restoration. |

## Hardware and emulator evidence

- **Surface hardware [measured]** The test unit reports SKU `Surface_Pro_13in_12th_Ed_Snapdragon_2076` and UEFI `7.4560.155`. M1 measured a 19.2 MHz counter and a 2880 × 1920 BGRX8 framebuffer. Firmware entered with `HCR_EL2=0x88000010`. The CPU supports VHE and starts with `E2H=0`.
- **M2 hardware [measured]** The diagnostic screen reported `CurrentEL=2 E2H=1 TGE=1 CPU=1 page=4096` and `arm_vm_init stage=3 crypto=4 GIC=1`. The 19.2 MHz timer delivered 13 IRQ 26 interrupts. The kernel stopped before root discovery as designed.
- **M3 hardware [measured]** The photographed boot shows AMFI and Sandbox loaded, a read-only `mockfs` root, one CPU and 4 KiB pages. The [test PID 1](tools/surface-m3/userspace/init.c) ran `/probe.bin` at EL0. XNU and `wait4` both reported PID 2 and status `0x2a00`. The static programs require no dyld shared cache. Three consecutive cold boots have not been verified.
- **M4 hardware [measured]** All three profiles tested on the Surface showed `SURFACE M4 PASS`. All 12 cores took timer interrupts, received cross-calls and ran bound workers. PID 1 reported 12,288 MiB and reaped 12 children with exit code 42 and signal 0.
- **M4 simulation [measured]** All six [SMP profiles](tools/surface-m4/profiles.py) passed in QEMU. Keys 6, 7 and 8 have simulator results only.
- **M4 regression [measured]** The [M4 suite](tools/surface-m4/tests/) passed 14 host tests and 31 simulated boots, including nine refusals, six extra 12 GiB runs and a 68-second observation without a debugger.
- **Regression tests [measured]** The [M2 test suite](tools/surface-m2/tests/) passed 25 host unit tests and 25 QEMU cases on 2026-12-24. The [M3 suite](tools/surface-m3/tests/) passed 13 host tests and 14 QEMU boots, including eight rejection cases.

## Surface test results

These tables are reserved for measurements on the target Surface. Blank cells mean verification is pending. Firmware detection and QEMU tests alone do not establish macOS driver support.

<details>
<summary><b>Hardware and system features</b></summary>

| Feature | Device result | Test build and notes |
| --- | --- | --- |
| CPU cores and frequency scaling | 12 cores passed | M4 · Six cores per cluster. Frequency scaling remains untested. |
| Memory and stability | 12 GiB window passed | M4 · 4 KiB pages. Full capacity and sustained load remain untested. |
| Adreno X2-85 · Metal / OpenCL | WindowServer composes on the GPU through Metal; off-screen Metal scenes pixel-exact | rc27 · Automatic drag averages 59.3 FPS but still has pauses, short of tier B. Ordinary apps can use the GPU. OpenCL untested |
| Internal OLED · brightness and refresh rates | Brightness adjustment passed | M6 · Desktop visible on the internal display. Refresh rates remain untested. |
| Internal NVMe / APFS |  |  |
| External SSD / APFS | Booted from the T5 | 26C60 · Data journals were read back. User file write and readback tests are pending. |
| Keyboard cover and trackpad |  |  |
| Touchscreen and pen | Touch input confirmed | M6 · Pen input remains untested. |
| USB peripherals and storage | T5 readback and pointer movement confirmed | URS0 read back 8192 bytes. The mouse works through the URS1 hub. Keyboard input awaits a hardware test. |
| Wi-Fi | Working on hardware (tester report) | M6.6 · Tablet r15 · 26C60 · Automatic reconnection and sustained transfers remain untested. |
| Bluetooth | LE discovery verified | M6.5 · r15 · System pairing pending. Launch the diagnostic app manually. |
| AirDrop |  |  |
| Speakers and microphones |  |  |
| Battery, charging and thermals | Battery icon and external power transitions confirmed | M6 · Temperature readings captured. Thermal control and battery life remain untested. |
| Front and rear cameras |  |  |
| Hexagon NPU |  |  |
| Hardware video encoding and decoding |  |  |
| External displays and touch |  |  |
| Thunderbolt / USB4 |  |  |
| Sleep and wake | Pending | Dedicated future phase |
| iPhone Mirroring, Sidecar and Handoff |  |  |
| App Store iOS / iPadOS apps |  |  |

</details>

<details>
<summary><b>Performance and frame pacing</b></summary>

| Test | macOS | Windows on the same device | Comparison and conditions |
| --- | --- | --- | --- |
| Geekbench 7 · CPU single-core |  |  |  |
| Geekbench 7 · CPU multi-core |  |  |  |
| Geekbench 7 · Metal, GPU only |  |  |  |
| Geekbench 7 · Metal with NPU offload |  |  |  |
| Geekbench 7 · OpenCL |  |  |  |
| Window dragging · mean FPS |  |  |  |
| Window dragging · 1% low FPS |  |  |  |
| Frames over 16 ms (%) |  |  |  |
| Window dragging during app launches · mean FPS |  |  |  |
| GPU memory bandwidth (GB/s) |  |  |  |
| CPU memory bandwidth (GB/s) |  |  |  |

</details>

## Development

| Path | Purpose |
| --- | --- |
| [`tools/surface-probe/`](tools/surface-probe/) | Windows inventory tool and read-only EFI probe |
| [`tools/stage1-kernel/surface_m2.py`](tools/stage1-kernel/surface_m2.py) | Single-CPU Apple Device Tree (ADT) generation and checks |
| [`patches/efi/surface-m2/`](patches/efi/surface-m2/) | DarwinBoot handoff, memory window and VM test patches |
| [`patches/xnu-surface-m2/`](patches/xnu-surface-m2/) | Native EL2, XNU boot checkpoints and interrupt handling |
| [`tools/surface-m2/`](tools/surface-m2/) | Kernel builds, console diagnostic staging and VM kernel collection |
| [`tools/surface-m2/tests/`](tools/surface-m2/tests/) | Host unit tests, VHE transition and QEMU regression suite |
| [`tools/surface-m3/`](tools/surface-m3/) | Test PID 1, probe, read-only RAM disk and three-entry diagnostics |
| [`tools/surface-m4/`](tools/surface-m4/) | CPU groups, memory checks, nine-entry diagnostic and emulator tests |
| [`tools/surface-m5/`](tools/surface-m5/) | Dual-controller USB desktop, APFS boot, endpoint zero log analysis and QEMU tests |
| [`tools/surface-m6/`](tools/surface-m6/) | Tablet drivers, Wi-Fi initialization and scanning, Bluetooth and hardware log analysis |
| [`tools/surface-m7/`](tools/surface-m7/) | Adreno X2-85 identification, GMU startup, offscreen test and log decoder |

Run the host unit tests with Python 3.9 or later from the repository root. The [M2 test guide](docs/en/surface-m2.md) lists build dependencies and emulator cases. See the [M3 guide](docs/en/surface-m3.md) for the boot screen and hardware acceptance steps. The [M4 guide](docs/en/surface-m4.md) maps keys 4–9 to test profiles and explains the per-CPU report.

```sh
python3 -m unittest discover -s tools/surface-m2/tests
python3 -m unittest discover -s tools/surface-m3/tests
python3 -m unittest discover -s tools/surface-m4/tests
python3 -m unittest discover -s tools/surface-m5/tests
python3 -m unittest discover -s tools/surface-m6/tests
python3 -m unittest discover -s tools/surface-m7/tests
```

> [!WARNING]
> Run supervised diagnostics from external media and preserve the existing system and recovery paths. Keep upstream partitioning and deployment scripts off the Surface. VM-specific EFI builds, kernel collections, trust caches and test images are for local testing only. Keep them off physical boot media.

## Upstream projects and licensing

This branch builds on [Snapdragon Hackintosh](https://github.com/sqlsec/Snapdragon-Hackintosh) by sqlsec. Thanks to [UniXNU](https://github.com/UniXNU), [macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM), [Snapintosh](https://github.com/Snapintosh), [xnulinux](https://github.com/AFK-surf/xnulinux), [Mesa](https://gitlab.freedesktop.org/mesa/mesa), [Apple XNU](https://github.com/apple-oss-distributions/xnu), [lenzhang](https://github.com/lenzhang/UniXNU-xiaomipad8pro), [yzddmr6](https://github.com/yzddmr6), [CyberK1911](https://github.com/CyberK1911) and [mccding](https://github.com/mccding). See the [dependency list](tools/fetch-refs.sh) for additional sources.

Original code is available under the [MIT License](LICENSE). Third-party code retains its own licenses and copyright notices. See [NOTICE](NOTICE). This repository does not distribute Apple system files or vendor firmware.
