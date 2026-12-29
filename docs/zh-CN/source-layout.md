# 源码布局

源码按操作系统的功能分目录：修 Wi-Fi 去 `drivers/wifi/`，修 GPU 去 `drivers/gpu/`，对应的测试在 `tests/` 下的同名目录。目录用途见 [README](../../README.md)。

M 编号只用于路线图、里程碑、Git 历史与标签，以及测试记录和历史文档。以下名字里的 M 编号没有改，因为改了会影响启动或旧日志的解码：启动参数、驱动标识、日志文件名，以及 `build/` 里的目录名。

## 从旧目录找到新位置

`git log --follow <文件>` 能看到搬迁前的历史。

| 旧目录 | 现在的位置 |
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

## 跨功能的文件

- `platform/SurfacePlatform.cpp` 保管引导程序交接的内存表和共用时钟，并转交各驱动的日志行，别的驱动通过 `platform/Platform.h` 取用。
- `diagnostics/SurfaceJournal.cpp` 替 SAM、蓝牙、触控和无线检查写日志；这几项各是独立的驱动。
- `drivers/usb/SurfaceHost.cpp` 同时处理 USB 和启动盘的存储映射。
- `drivers/gpu/SurfaceGPU.cpp` 是 GPU 自己的服务，启动它的工作线程。它链接在显示扩展里，因为两者共用一个结构（`SurfaceGPU.h`）。
- `drivers/cpu/` 是 CPU 调频：驱动和自检（`SurfaceCPU.cpp`）、按负载选档位（`CpuScale.h`）、与电源处理器通信的协议（`Scmi.h`）。
- `platform/Shared.h` 存放供调频使用的画面计数和供电状态，`platform/Tsens.h` 读取芯片的温度探头。
- `drivers/gpu/GpuLadder.h` 决定可以使用 GPU 频率表的哪些档，`platform/Aoss.h` 向常开处理器发送消息。
- `drivers/gpu/translator/` 是 Metal 到 Vulkan 的翻译层：我们的桥接代码、对翻译库的补丁和编译脚本。它编译出的库由 `drivers/gpu/native/` 的插件携带。
- `drivers/gpu/turnip/` 是把 [TurnipMetal](https://github.com/yzddmr6/TurnipMetal)（提交 9800a18；BSD-2-Clause-Patent，其内核部分和 Mesa 补丁为 MIT）编给 Surface 的 Adreno X2-85 的脚本和补丁。`pin.toml` 记录两个上游提交：TurnipMetal，以及它的内核核心所配的硬件驱动 [onepluspad-2pro-macos](https://github.com/yzddmr6/onepluspad-2pro-macos)（提交 c19de4b，MIT，为 Adreno 830 写的）。`patches/` 把芯片从 Adreno 830 换成 X2-85，并让上游的主机测试能在 Mac 上运行；`hardware/` 把硬件驱动的四个命令环和 GPU 地址布局改成 Surface 这颗 GPU 的数值。`SurfaceTurnip.cpp`（连同 `SurfaceTurnip.h`、`X285Lists.h` 和启动时自测用的 `RingChecks.h`）把这些接在 Surface 驱动自己的上电流程之后启动：SMMU 换到核心的页表、装微码、启动四个命令环、写切换命令环所需的寄存器清单（Linux 为这颗 GPU 列的三张表），然后启动核心。`build.py` 在 Mac 上编译和测试（`rings` 在四个命令环上跑上游的内核测试、`tests/gpu/turnip_context.cpp` 和 `tests/gpu/turnip_start.cpp`），`kernel_objects.py` 把内核核心、四环代码和启动代码按编译 Surface 驱动的方式编成目标文件。`build.py sources` 把两份上游源码送进构建容器后（`scripts/release/kernel.sh` 会做这一步），`kernel/collection.py` 把它们链接进显示扩展。从 27.3-0.0.17 起，编入这条路线的内核每次启动都走它（`drivers/gpu/GpuDriver.h` 的 `takeRoute`）；从 27.3-0.0.20 起，桌面和程序也由它的驱动绘制（驱动名在 `drivers/gpu/X1ECpuMetal.cpp`）；没有编入时 GPU 的启动和以前一样。`build.py programs` 编出上游的测试程序 `metal-conformance` 和 `metal-bench`，以及手动打开的 `SurfaceTurnip.app`（`tool.m`）：它在系统的默认显卡上运行这两个测试程序，输出逐行落盘。`diagnostics/turnip_report.py` 读那次启动的内核日志和这份输出。从 27.3-0.0.22 起，这条路线的 GPU 频率由 `drivers/gpu/GpuDriver.h` 的 `turnipTune` 按负载和温度调节，规则和以前的路线相同（`GpuScale.h`、`GpuLadder.h`），主机测试是 `tests/gpu/clock.cpp`。在 Surface 上，27.3-0.0.21 的桌面由这条路线绘制并显示，测试程序全部通过。
- `drivers/display/SurfacePanel.cpp` 处理面板亮度和触控驱动的请求，与同一扩展里的显示驱动分开。

## 上游代码

`third_party/snapdragon-hackintosh/` 是国光项目（eaa3489）中 Surface 尚未使用的部分。用到的目录已移进 `drivers/`、`kernel/` 等处，保留原来的许可声明；`drivers/wifi/patches/` 和 `drivers/gpu/translator/` 是 GPL-2.0，单独存放。合并上游时，Git 会按重命名找到新位置。

## 构建和检查一个候选版本

在仓库根目录运行，参数是候选目录，固件放在其中的 `firmware/`：

```sh
D=build/surface-m7/$(python3 platform/version.py)
zsh scripts/release/tests.sh "$D"
bash scripts/release/kernel.sh "$D"
bash scripts/release/plugin.sh "$D"
bash scripts/release/usb.sh "$D"
```

写入启动盘的脚本含有磁盘标识，不进仓库。
