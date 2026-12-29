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
