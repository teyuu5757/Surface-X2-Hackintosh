<h1 align="center">Snapdragon SurfaceDarwin</h1>

<p align="center">
  <b>Surface Pro 13 英寸第 12 版 · Darwin / macOS 27 原生启动适配</b><br>
  Snapdragon X2 Elite · Adreno X2-85 · 16 GB RAM · 512 GB NVMe · OLED 2880 × 1920
</p>

<p align="center">
  <a href="README.md">English</a> · <b>简体中文</b> · <a href="README.zh-TW.md">繁體中文</a>
</p>

<p align="center">
  <a href="docs/zh-CN/surface-probe.md">M0 / M1 实机诊断</a> · <a href="docs/zh-CN/surface-m2.md">M2 构建与验证</a> · <a href="docs/zh-CN/surface-m3.md">M3 内存盘</a> · <a href="docs/zh-CN/surface-m4.md">M4 多核与内存</a> · <a href="docs/zh-CN/surface-m5.md">M5 USB 与 APFS</a> · <a href="docs/zh-CN/surface-m6.md">M6 平板体验</a> · <a href="docs/zh-CN/surface-m7.md">M7 GPU 加速</a> · <a href="CONTRIBUTING.md">参与贡献</a>
</p>

本项目的目标是让 Surface 从 UEFI 直接启动 XNU，并最终进入可操作的 macOS 桌面。`surface-pro-x2e` 只适配搭载 Snapdragon X2 Elite 的 Surface Pro 13 英寸第 12 版。XNU 采用原生 VHE EL2 启动路径，保留 EL1 路径作对照。`main` 保留上游代码，方便后续同步。

> [!IMPORTANT]
> **M7 进行中 · WindowServer 和普通应用已用上 GPU（rc27）**
>
> [measured] Surface 已从三星 T5 启动 26C60 桌面。XNU 在原生 EL2 VHE 下运行 12 核，内屏显示 Finder 和 Dock。另一个 USB-C 口可通过拓展坞接入鼠标。实机已验证电池与外接电源切换、触控、亮度调节和 Wi-Fi 连接。
>
> [measured] QEMU 已通过 USB 键鼠交互、30 分钟桌面观察和 80 分钟运行后的 Data 离线读回。
>
> [measured] 从 rc18 起，WindowServer 经原生路线在 Adreno X2-85 上合成：苹果的 Metal 前端接 Mesa 的 Turnip Vulkan 驱动，再接我们自己的内核提交接口。rc27 桌面和 Dock 显示正确，普通应用也用上 GPU，反复开关窗口没有再卡死，GPU 最高 572 MHz。指针和手动拖窗流畅，自动拖窗平均 59.3 FPS，1% 低帧 29.5 FPS，未达到 B 档。这条路线上睡眠和唤醒没有处理。
>
> [M5 USB 与 APFS](docs/zh-CN/surface-m5.md) · [M6 平板体验](docs/zh-CN/surface-m6.md) · [M7 GPU 加速](docs/zh-CN/surface-m7.md) · T5 当前只有一个桌面启动项。下文 M1–M4 的按键编号仅适用于历史诊断包。

**开发约定**　每项新功能动手前，先查[国光原项目](https://github.com/sqlsec/Snapdragon-Hackintosh)的对应实现。按功能需要，对照实机日志核对硬件版本、内存映射和接口要求，区分实测与推断。适配初期优先直接复用已确认兼容的代码，保留许可声明。记录上游版本、复用位置和因硬件差异需要改写的部分。

## 八个开发阶段

| 阶段 | 当前进度 [measured] | 验收目标 [inference] |
| --- | --- | --- |
| **M0** · 机器确认 | **已完成** · 已采集 Windows 硬件清单和 ACPI 摘要。 | 核对完整 SKU、CPU、内存、磁盘扇区、UEFI 版本和安全启动状态。 |
| **M1** · 固件探针 | **实机通过** · 三轮冷启动均处于 EL2，v1.3 确认支持 VHE。 | 复测启动核、时钟、显示缓冲区和内存图，确认可返回 Windows。 |
| **M2** · 首次内核输出 | **实机通过** · 单核、4 KiB 页、IRQ 26 计数 13，已正常返回 Windows。 | 在 Surface 上看到 `SURFACE M2 PASS`，确认单核、4 KiB 页、定时器中断计数大于零，并能返回 Windows。 |
| **M3** · RAMDisk | **实机功能通过** · 已记录一次 `SURFACE M3 PASS`，随后正常回到 Windows。 | PID 1 启动 `probe.bin`，`wait4` 回收同一子进程，退出码 42、信号 0，确认能回到 Windows。连续三次冷启动单列为稳定性复测。 |
| **M4** · 多核与可用内存 | **实机功能通过** · 同簇双核、跨簇双核和双簇 12 核分别通过 4、5、9 档。 | 从同簇双核扩展到跨簇全 12 核。逐核验证 IPI 和定时器，扩展可用内存时避开保留区。 |
| **M5** · 可操作桌面 | **暂时完成** · T5 启动、内屏桌面和第二个 USB-C 口的鼠标输入已实机通过。 | 从外置 SSD 启动以上游 hosted 流程准备的 APFS 系统卷（未密封根、`lp-sip0`、预铺 cryptex 内容）。验证 WindowServer 软件渲染、USB 键鼠、文件读回、30 分钟轻载和三次冷启动。 |
| **M6** · 平板体验 | [**本轮收尾**](docs/zh-CN/surface-m6.md) · 电源、触控、亮度和 Wi-Fi 实机可用，已收到蓝牙低功耗广播。 | 自动旋转待实现。蓝牙配对、Wi-Fi 自动重连与持续传输留待复测。键盘盖及其触控板延期。 |
| **M7** · GPU 加速 | [**进行中 · 原生路线，rc27**](docs/zh-CN/surface-m7.md) · [measured] WindowServer 由 GPU 合成，桌面和 Dock 显示正确，普通应用也用上 GPU。自动拖窗平均 59.3 FPS、P95 17.3 ms、P99 17.7 ms，1% 低帧 29.5 FPS，未达到 B 档。 | 第一条路线（自己生成 GPU 命令，r1–rc5）实机拖窗 1.1–2.0 FPS，已搁置。原生路线，均为实机 [measured]：离屏渲染逐像素一致（rc8–rc14）；WindowServer 切到 GPU（rc18）；GPU 地址窗口扩到 3 GiB，解决内存耗尽崩溃（rc19）；按 Linux 的做法写入纹理排列寄存器，修好 Dock 乱码（rc20）；GPU 频率 310 → 572 MHz，每个命令缓冲快 1.68 倍，但帧率没有提高（rc21）。异步提交、按负载调频和温度保护已实机运行，但拖窗时 GPU 在 915 MHz 停机（rc22）。频率封顶 572 MHz，其他应用上 GPU（rc23）；上下文重置与 Linux 对齐后没有再卡死，首次测到拖窗帧率（rc24）；指针几乎跟上每次刷新（rc27）。待做：拖窗中剩余的停顿、572 MHz 以上的档位、停机恢复、睡眠唤醒。 |
| **M8** · 其他设备 | 待开发 | 摄像头、音频、内置 NVMe（先只读）、视频编解码、NPU、USB4。 |
| **后续独立阶段** · 电源管理 | 待实现 | 系统睡眠、GPU 空闲断电、唤醒和恢复显示。 |

## 实机与模拟器分别验证了什么

- **Surface 实机 [measured]**　完整 SKU 为 `Surface_Pro_13in_12th_Ed_Snapdragon_2076`，UEFI 版本为 `7.4560.155`。M1 测到 19.2 MHz 计数器和 2880 × 1920 的 BGRX8 显示缓冲区。固件入口为 `HCR_EL2=0x88000010`，支持 VHE，入口时 `E2H=0`。
- **M2 实机 [measured]**　诊断屏显示 `CurrentEL=2 E2H=1 TGE=1 CPU=1 page=4096`、`arm_vm_init stage=3 crypto=4 GIC=1`。19.2 MHz 计时器触发了 13 次 IRQ 26，内核按设计停在根设备查找前。
- **M3 实机 [measured]**　照片显示 AMFI 和 Sandbox 已加载，`mockfs` 根盘只读，单核、4 KiB 页。[测试 PID 1](tools/surface-m3/userspace/init.c) 在 EL0 执行 `/probe.bin`，XNU 与 `wait4` 的回收结果一致，均为 PID 2、状态 `0x2a00`。两个静态程序无需 dyld 共享缓存。尚未验证连续三次实机冷启动。
- **M4 实机 [measured]** 三档均显示 `SURFACE M4 PASS`。12 核均收到定时器中断和跨核回调，完成绑定任务。PID 1 读到 12,288 MiB，全部 12 个子进程退出码为 42、信号为 0。
- **M4 模拟 [measured]** QEMU 已通过[六档多核测试](tools/surface-m4/profiles.py)。6、7、8 档仅在模拟器中验证。
- **M4 回归 [measured]**　[M4 测试套件](tools/surface-m4/tests/)通过 14 项主机测试和 31 次模拟启动，其中包含 9 次拒绝异常输入、6 次额外的 12 GiB 复测和 1 次无调试器的 68 秒观察。
- **回归测试 [measured]**　2026-12-24 的 [M2 测试套件](tools/surface-m2/tests/)通过了 25 项主机单元测试和 25 项 QEMU 用例。[M3 测试套件](tools/surface-m3/tests/)通过了 13 项主机测试和 14 次 QEMU 启动，其中 8 次验证异常输入会被拒绝。

## Surface 实测记录

下表只填写这台 Surface 的实测结果。空白表示尚未验收。固件识别到的硬件和 QEMU 的测试结果不计入 macOS 驱动支持。

<details>
<summary><b>硬件与系统功能</b></summary>

| 项目 | 实机状态 | 测试版本与备注 |
| --- | --- | --- |
| CPU 多核与调频 | 12 核通过 | M4 · 两簇各 6 核，调频待测 |
| 内存与稳定性 | 12 GiB 窗口通过 | M4 · 4 KiB 页，全容量和长期稳定性待测 |
| Adreno X2-85 · Metal / OpenCL | WindowServer 经 Metal 由 GPU 合成；离屏 Metal 场景逐像素一致 | rc27 · 自动拖窗平均 59.3 FPS，仍有停顿，未达到 B 档。普通应用可用 GPU，OpenCL 未测 |
| 内置 OLED · 亮度与刷新率 | 亮度调节通过 | M6 · 内屏已显示桌面，刷新率待测 |
| 内置 NVMe / APFS |  |  |
| 外置 SSD / APFS | 从 T5 进入桌面 | 26C60 · 已读回 Data 上的诊断日志，用户文件读写待复测 |
| 键盘盖与触控板 |  |  |
| 触摸屏与手写笔 | 触控通过 | M6 · 手写笔待测 |
| USB 外设与存储 | T5 读回通过，鼠标可移动 | URS0 读回 8192 字节。URS1 通过拓展坞接入鼠标，键盘待实机验证 |
| Wi-Fi | 实机可用（测试者反馈） | M6.6 · Tablet r15 · 26C60 · 自动重连和持续传输待测 |
| 蓝牙 | 低功耗扫描可用 | M6.5 · r15 · 系统配对待验证，诊断工具改为手动打开 |
| 隔空投送 |  |  |
| 扬声器与麦克风 |  |  |
| 电池、充电与温控 | 电池图标和外接电源切换通过 | M6 · 已采集温度，温控策略和续航待测 |
| 前后摄像头 |  |  |
| Hexagon NPU |  |  |
| 视频硬件编解码 |  |  |
| 外接显示器与触控 |  |  |
| 雷电 / USB4 |  |  |
| 睡眠与唤醒 | 待实现 | 后续独立阶段 |
| iPhone 镜像、随航与接力 |  |  |
| App Store 的 iOS / iPadOS 应用 |  |  |

</details>

<details>
<summary><b>性能与流畅度</b></summary>

| 测试项 | macOS | 同机 Windows | 对比与测试条件 |
| --- | --- | --- | --- |
| Geekbench 7 · CPU 单核 |  |  |  |
| Geekbench 7 · CPU 多核 |  |  |  |
| Geekbench 7 · Metal 纯 GPU |  |  |  |
| Geekbench 7 · Metal 与 NPU 协同 |  |  |  |
| Geekbench 7 · OpenCL |  |  |  |
| 窗口拖动 · 平均 FPS |  |  |  |
| 窗口拖动 · 1% low FPS |  |  |  |
| 帧耗时超过 16 ms 的比例 |  |  |  |
| 多应用启动时拖窗 · 平均 FPS |  |  |  |
| GPU 显存带宽（GB/s） |  |  |  |
| CPU 内存带宽（GB/s） |  |  |  |

</details>

## 开发入口

| 路径 | 用途 |
| --- | --- |
| [`tools/surface-probe/`](tools/surface-probe/) | Windows 采集工具和只读 EFI 探针 |
| [`tools/stage1-kernel/surface_m2.py`](tools/stage1-kernel/surface_m2.py) | 单核 Apple 设备树（ADT）的生成与校验 |
| [`patches/efi/surface-m2/`](patches/efi/surface-m2/) | DarwinBoot 交接、内存窗口和虚拟机测试补丁 |
| [`patches/xnu-surface-m2/`](patches/xnu-surface-m2/) | XNU 原生 EL2、启动阶段标记和中断处理 |
| [`tools/surface-m2/`](tools/surface-m2/) | 内核构建、屏幕诊断打包和虚拟机内核集合 |
| [`tools/surface-m2/tests/`](tools/surface-m2/tests/) | 主机单元测试、VHE 切换和 QEMU 回归 |
| [`tools/surface-m3/`](tools/surface-m3/) | 测试 PID 1、探针、只读内存盘和三入口诊断包 |
| [`tools/surface-m4/`](tools/surface-m4/) | 核组配置、内存区间检查、九入口诊断包和模拟测试 |
| [`tools/surface-m5/`](tools/surface-m5/) | 双口 USB 桌面、APFS 启动、端点 0 日志分析和 QEMU 测试 |
| [`tools/surface-m6/`](tools/surface-m6/) | 平板驱动、Wi-Fi 启动与扫描、蓝牙和实机日志分析 |
| [`tools/surface-m7/`](tools/surface-m7/) | Adreno X2-85 识别、GMU 启动、离屏测试和日志解析 |

在仓库根目录用 Python 3.9 或更高版本运行主机单元测试。完整的构建依赖和模拟器用例见 [M2 验证指南](docs/zh-CN/surface-m2.md)。终屏示例和实机验收步骤见 [M3 指南](docs/zh-CN/surface-m3.md)。[M4 指南](docs/zh-CN/surface-m4.md)列出了按键 4–9 对应的配置和逐核验收方法。

```sh
python3 -m unittest discover -s tools/surface-m2/tests
python3 -m unittest discover -s tools/surface-m3/tests
python3 -m unittest discover -s tools/surface-m4/tests
python3 -m unittest discover -s tools/surface-m5/tests
python3 -m unittest discover -s tools/surface-m6/tests
python3 -m unittest discover -s tools/surface-m7/tests
```

> [!WARNING]
> 仅在外置介质上进行有人值守的诊断，保留原有系统和恢复入口。不要在 Surface 上运行上游机型的分区或部署脚本。虚拟机专用 EFI、内核集合、信任缓存和测试镜像仅供本地验证，不得写入实机启动盘。

## 上游与许可

本分支基于国光（sqlsec）的 [Snapdragon Hackintosh](https://github.com/sqlsec/Snapdragon-Hackintosh)。感谢 [UniXNU](https://github.com/UniXNU)、[macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM)、[Snapintosh](https://github.com/Snapintosh)、[xnulinux](https://github.com/AFK-surf/xnulinux)、[Mesa](https://gitlab.freedesktop.org/mesa/mesa) 和 [Apple XNU](https://github.com/apple-oss-distributions/xnu) 等上游项目。也感谢 [lenzhang](https://github.com/lenzhang/UniXNU-xiaomipad8pro)、[yzddmr6](https://github.com/yzddmr6)、[CyberK1911](https://github.com/CyberK1911) 和 [mccding](https://github.com/mccding) 的贡献。更多来源见[依赖清单](tools/fetch-refs.sh)。

原创代码采用 [MIT 许可证](LICENSE)。第三方代码保留各自的许可和版权声明，详见 [NOTICE](NOTICE)。本仓库不分发 Apple 系统文件或厂商固件。
