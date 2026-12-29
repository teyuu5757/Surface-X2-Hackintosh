# Source layout

The sources are in folders by what they do in the system: Wi-Fi is in `drivers/wifi/`, the GPU in `drivers/gpu/`, and their tests are in the folder of the same name below `tests/`. The [README](../../README.en.md) says what each folder is for.

M numbers are kept for the roadmap, milestones, Git history and tags, test records and earlier documents. They also remain in boot arguments, bundle identifiers, names of log files and folders below `build/`: changing those would affect booting or the decoding of earlier logs.

## From an earlier folder to its place now

`git log --follow <file>` shows the history before the move.

| Earlier folder | Now in |
| --- | --- |
| `tools/surface-probe` | `diagnostics/surface-probe/` |
| `tools/surface-m2` | `kernel/`, `boot/` |
| `tools/surface-m3` | `userspace/`, `installer/`, `kernel/` |
| `tools/surface-m4` | `platform/smp/`, `userspace/`, `installer/`, `boot/` |
| `tools/surface-m5` | `drivers/usb/`, `drivers/storage/`, `drivers/display/`, `installer/`, `kernel/` |
| `tools/surface-m6` | `platform/`, `drivers/wifi/`, `drivers/bluetooth/`, `drivers/touch/`, `drivers/sensors/`, `drivers/display/`, `installer/`, `diagnostics/` |
| `tools/surface-m7` | `drivers/gpu/`, `drivers/display/`, `diagnostics/` |
| `tools/surface-m*/tests` | `tests/` |
| `tools/stage1-kernel` | `kernel/` |
| `tools/stage1-kc` | `kernel/`, `drivers/`, `third_party/snapdragon-hackintosh/stage1-kc/` |
| `tools/stage5-wifi` | `drivers/wifi/` |
| `tools/stage5-bt` | `drivers/bluetooth/bluetool/` |
| `tools/frame-pacing` | `diagnostics/frame-pacing/` |
| `tools/stage4-*`, `stage5-camera`, `macos`, `perf-suite`, `cdsp-npu`, `usb4` | `third_party/snapdragon-hackintosh/` |
| `patches/efi` | `boot/patches/` |
| `patches/xnu-*`, `patches/drivers/Arm*` | `kernel/patches/` |
| `patches/drivers/Ath12kWifi-*` | `drivers/wifi/patches/` |

## Files with more than one function

- `platform/SurfacePlatform.cpp` keeps the loader's memory map and the shared clocks and passes on the lines of their journal, for the other drivers, which reach it through `platform/Platform.h`.
- `diagnostics/SurfaceJournal.cpp` writes the tablet's journal for SAM, Bluetooth, touch and the radio check, each of which is a driver of its own.
- `drivers/usb/SurfaceHost.cpp` handles both USB and the storage mapping of the boot disk.
- `drivers/gpu/SurfaceGPU.cpp` is the GPU's own service and starts its worker thread. It is linked into the display's extension, because the two share one structure (`SurfaceGPU.h`).
- `drivers/cpu/` is the CPU's clock: the driver and its self-test (`SurfaceCPU.cpp`), the choice of a level by load (`CpuScale.h`) and the protocol to the power processor (`Scmi.h`).
- `platform/Shared.h` has what the clocks need to know from other drivers, frames and power, and `platform/Tsens.h` reads the chip's temperature sensors.
- `drivers/gpu/GpuLadder.h` decides which rows of the GPU's frequency table may be used, and `platform/Aoss.h` sends a message to the always-on processor.
- `drivers/gpu/translator/` is the layer that translates Metal to Vulkan: our bridge, our patches to the library and the script that builds it. The plug-in of `drivers/gpu/native/` carries the library it makes.
- `drivers/gpu/turnip/` holds the scripts and patches that build [TurnipMetal](https://github.com/yzddmr6/TurnipMetal) (commit 9800a18; BSD-2-Clause-Patent, its kernel part and Mesa patches MIT) for the Surface's Adreno X2-85. `pin.toml` names two upstream commits: TurnipMetal, and the hardware driver its kernel core was written with, [onepluspad-2pro-macos](https://github.com/yzddmr6/onepluspad-2pro-macos) (commit c19de4b, MIT, for the Adreno 830). `patches/` change the chip from the Adreno 830 to the X2-85 and let upstream's host tests run on a Mac; `hardware/` gives the hardware driver's four rings and its layout of GPU addresses the values of the Surface's GPU. `SurfaceTurnip.cpp` (with `SurfaceTurnip.h`, `X285Lists.h` and, for the checks at the start, `RingChecks.h`) starts all this behind the Surface driver's own power-up: the SMMU on the core's tables, the microcode, the four rings, the register list a switch of rings needs (Linux's three lists for this GPU), then the core. `build.py` builds and tests on a Mac (`rings` runs upstream's kernel tests, `tests/gpu/turnip_context.cpp` and `tests/gpu/turnip_start.cpp` on the four rings), and `kernel_objects.py` compiles the kernel core, the rings and the start to objects the way the Surface's drivers are compiled. `kernel/collection.py` links them into the display's extension when `build.py sources` has brought the two upstream trees to the build container (`scripts/release/kernel.sh` does that). Since 27.3-0.0.17 a kernel that has this route takes it at every start (`takeRoute` in `drivers/gpu/GpuDriver.h`), and since 27.3-0.0.20 its driver draws the desktop and the programs too (named in `drivers/gpu/X1ECpuMetal.cpp`); built without it, the GPU starts as before. `build.py programs` builds upstream's test programs `metal-conformance` and `metal-bench`, and `SurfaceTurnip.app` (`tool.m`), which is opened by hand: it runs the two test programs on the system's own device and puts each line they print on the disk. `diagnostics/turnip_report.py` reads the kernel's journal of that start and this output. Since 27.3-0.0.22 the clock of the GPU on this route follows load and temperature by `turnipTune` in `drivers/gpu/GpuDriver.h`, with the rules of the route before it (`GpuScale.h`, `GpuLadder.h`); its host test is `tests/gpu/clock.cpp`. On the Surface this route draws and shows the desktop in 27.3-0.0.21, and the test programs all pass.
- `drivers/display/SurfacePanel.cpp` handles the panel's brightness and the touch driver's requests, apart from the display's driver in the same extension.

## Upstream code

`third_party/snapdragon-hackintosh/` holds the parts of Guoguang's project (eaa3489) that the Surface does not use yet. The folders it does use have moved to `drivers/`, `kernel/` and others with their license notices; `drivers/wifi/patches/` and `drivers/gpu/translator/` are GPL-2.0 and kept apart. When upstream is merged, Git finds the new places by renames.

## Building and checking a candidate

From the root of the repository, with the candidate's folder, which has the firmware in `firmware/`:

```sh
D=build/surface-m7/$(python3 platform/version.py)
zsh scripts/release/tests.sh "$D"
bash scripts/release/kernel.sh "$D"
bash scripts/release/plugin.sh "$D"
bash scripts/release/usb.sh "$D"
```

The scripts that write the boot disk contain its identifiers and stay out of the repository.
