<h1 align="center">Snapdragon SurfaceDarwin</h1>

<p align="center">
  <b>Surface Pro 13-inch, 12th Edition · Native Darwin and macOS 27 port</b><br>
  Snapdragon X2 Elite · Adreno X2-85 · 16 GB RAM · 512 GB NVMe · OLED 2880 × 1920
</p>

<p align="center">
  <b>English</b> · <a href="README.zh-CN.md">简体中文</a> · <a href="README.zh-TW.md">繁體中文</a>
</p>

<p align="center">
  <a href="docs/en/surface-probe.md">M0 / M1 hardware diagnostics</a> · <a href="docs/en/surface-m2.md">M2 build and tests</a> · <a href="docs/en/surface-m3.md">M3 RAM disk</a> · <a href="docs/en/surface-m4.md">M4 SMP and memory</a> · <a href="docs/en/surface-m5.md">M5 USB and APFS</a> · <a href="CONTRIBUTING.en.md">Contributing</a>
</p>

The goal is to boot XNU directly from Surface UEFI and reach a usable macOS desktop. The `surface-pro-x2e` branch targets only the 13-inch Surface Pro, 12th Edition with Snapdragon X2 Elite. XNU uses native VHE at EL2. We keep the EL1 path for comparison and reserve `main` for upstream updates.

> [!IMPORTANT]
> **M5 · Surface boots 26C60 from the T5 and accepts mouse movement on the second USB-C port**
>
> [measured] XNU runs on all 12 CPUs at EL2 with VHE. The Surface booted from a Samsung T5 to the 26C60 desktop and displayed Finder, the Dock and the wallpaper on the internal screen. A mouse connected through the hub on the other USB-C port now moves the pointer normally. The tester reported noticeable system-wide stutter.
>
> [measured] QEMU passed USB keyboard and mouse checks and offline Data readback after an 80-minute run. Keyboard input, Data writes and readback, and stability still need verification on the Surface.
>
> [M5 USB and APFS](docs/en/surface-m5.md) · The current T5 has only the M5 entry. M1–M4 key numbers below apply to the archived packages.

## Eight development milestones

| Milestone | Progress [measured] | Acceptance criteria [inference] |
| --- | --- | --- |
| **M0** · Device inventory | **Complete** · Windows hardware inventory and ACPI summary collected. | Confirm the full SKU, CPU, memory, sector sizes, UEFI version and Secure Boot state. |
| **M1** · Firmware probe | **Passed on hardware** · Three cold boots entered EL2. Probe v1.3 confirmed VHE support. | Recheck the boot CPU, counter, framebuffer and memory map. Verify that Windows boots again. |
| **M2** · First kernel output | **Passed on hardware** · One CPU, 4 KiB pages, 13 IRQ 26 interrupts and a normal return to Windows. | Observe `SURFACE M2 PASS` on the Surface with one CPU, 4 KiB pages and a positive timer interrupt count. Boot Windows again. |
| **M3** · RAM disk | **Functional test passed on hardware** · One documented `SURFACE M3 PASS` and a normal return to Windows. | PID 1 starts `probe.bin` and `wait4` reaps that child with exit code 42 and signal 0. Check the return to Windows. Three consecutive cold boots remain a separate stability check. |
| **M4** · SMP and usable memory | **Hardware passed** · Keys 4, 5 and 9 passed with two cores in one cluster, two across clusters and all 12 cores respectively. | Bring up two cores in one cluster, then span clusters and reach all 12 cores. Verify per-core IPIs and timers. Keep reserved ranges out of usable memory. |
| **M5** · Usable desktop | **Pointer movement confirmed on Surface** · The desktop still stutters. Keyboard, Data and stability tests are pending. | Boot an external APFS system volume prepared with the upstream hosted flow (unsealed root, `lp-sip0`, staged cryptex contents). Verify WindowServer software composition, USB input and file readback during 30 minutes of light use and across three cold boots. |
| **M6** · Tablet features | [**Power, touch and brightness verified on hardware**](docs/en/surface-m6.md) · [measured] Tablet r11 passed offline replay and QEMU boot checks. | r6 verified Wi-Fi DMA reservation and Bluetooth LE discovery. Wi-Fi scanning, connectivity and Bluetooth pairing await hardware validation. Automatic rotation is pending. Type Cover and trackpad work is deferred. |
| **M7** · Subsystem optimization | **Planned** | Start internal NVMe testing read-only. Validate Metal, audio, cameras, video codecs, NPU, USB4 and sleep/wake independently. |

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
| Adreno X2-85 · Metal / OpenCL |  |  |
| Internal OLED · brightness and refresh rates | Desktop visible | M5 · 26C60. Brightness and refresh-rate tests pending. |
| Internal NVMe / APFS |  |  |
| External SSD / APFS | Booted to desktop | M5 · 26C60 on the T5. Data write and readback pending. |
| Keyboard cover and trackpad |  |  |
| Touchscreen and pen |  |  |
| USB peripherals and storage | T5 readback and pointer movement confirmed | URS0 read back 8192 bytes. The mouse works through the URS1 hub. Keyboard input awaits a hardware test. |
| Wi-Fi |  |  |
| Bluetooth |  |  |
| AirDrop |  |  |
| Speakers and microphones |  |  |
| Battery, charging and thermals |  |  |
| Front and rear cameras |  |  |
| Hexagon NPU |  |  |
| Hardware video encoding and decoding |  |  |
| External displays and touch |  |  |
| Thunderbolt / USB4 |  |  |
| Sleep and wake |  |  |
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

Run the host unit tests with Python 3.9 or later from the repository root. The [M2 test guide](docs/en/surface-m2.md) lists build dependencies and emulator cases. See the [M3 guide](docs/en/surface-m3.md) for the boot screen and hardware acceptance steps. The [M4 guide](docs/en/surface-m4.md) maps keys 4–9 to test profiles and explains the per-CPU report.

```sh
python3 -m unittest discover -s tools/surface-m2/tests
python3 -m unittest discover -s tools/surface-m3/tests
python3 -m unittest discover -s tools/surface-m4/tests
python3 -m unittest discover -s tools/surface-m5/tests
```

> [!WARNING]
> Run supervised diagnostics from external media and preserve the existing system and recovery paths. Keep upstream partitioning and deployment scripts off the Surface. VM-specific EFI builds, kernel collections, trust caches and test images are for local testing only. Keep them off physical boot media.

## Upstream projects and licensing

This branch builds on [Snapdragon Hackintosh](https://github.com/sqlsec/Snapdragon-Hackintosh) by sqlsec. Thanks to [UniXNU](https://github.com/UniXNU), [macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM), [Snapintosh](https://github.com/Snapintosh), [xnulinux](https://github.com/AFK-surf/xnulinux), [Mesa](https://gitlab.freedesktop.org/mesa/mesa), [Apple XNU](https://github.com/apple-oss-distributions/xnu), [lenzhang](https://github.com/lenzhang/UniXNU-xiaomipad8pro), [yzddmr6](https://github.com/yzddmr6), [CyberK1911](https://github.com/CyberK1911) and [mccding](https://github.com/mccding). See the [dependency list](tools/fetch-refs.sh) for additional sources.

Original code is available under the [MIT License](LICENSE). Third-party code retains its own licenses and copyright notices. See [NOTICE](NOTICE). This repository does not distribute Apple system files or vendor firmware.
