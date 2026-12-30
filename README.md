<h1 align="center">Surface X2 Hackintosh</h1>

<p align="center">
  让搭载骁龙 X2 的微软 Surface 设备原生运行 macOS。
</p>

<p align="center">
  <code>ARM64</code> <code>Snapdragon X2</code> <code>macOS 27</code> <a href="LICENSE"><code>MIT License</code></a>
</p>

<p align="center">
  <b>简体中文</b> · <a href="README.en.md">English</a>
</p>

<p align="center">
  <a href="docs/zh-CN/changelog.md">更新记录</a> · <a href="docs/zh-CN/source-layout.md">源码结构</a> · <a href="CONTRIBUTING.md">参与贡献</a>
</p>

---

这不是虚拟机。Surface 用自己的 UEFI 启动苹果开源的 XNU 内核，再由我们的驱动直接操作硬件。现在可以从内置硬盘启动到 macOS 桌面，和 Windows 并存，也可以从外接固态硬盘启动。画面由 GPU 绘制，120 Hz 下拖动窗口平均 119.7 帧。声音、摄像头、触控、自动亮度、电池和 Wi-Fi 可用。

这是只在一台测试机上开发的项目，还不能睡眠，请不要装在你要用的电脑上。

| | |
| --- | --- |
| **测试机** | Surface Pro 13 英寸第 12 版（SKU 2076）· 骁龙 X2 Elite、Adreno X2-85、16 GB |
| **macOS** | 27.3（26C60） |
| **当前版本** | `27.3-0.2.3`：音量键可用，静止的画面降到 30 Hz，风扇和开机时间正常。2026-12-31 在 Surface 上确认 |

> [!CAUTION]
> `27.3-0.0.21` 到 `27.3-0.1.1`，在 GPU 被占满一秒以上时可能突然重启。不要用它们运行 SurfaceTurnip、游戏或其他长时间占满 GPU 的程序。

## 设备路线图

| 设备 | 状态 |
| --- | --- |
| Surface Pro 13 英寸（第 12 版），X2 Elite | **开发中** |
| Surface Pro，X2 Plus | 计划中 |
| 其他骁龙 X2 Surface 设备 | 考虑中 |

代码是为第一款写的，也只在它上面测试过。请不要拿到其他机型上尝试。

## 现在能用什么

下面都是在 Surface 上实际看到的结果。写“没测过”的，就是还不知道行不行。

| 功能 | 状态 | 说明 |
| --- | --- | --- |
| 启动 | 可用 | 从内置硬盘约 28 秒点亮屏幕，从外接三星 T5 约 33–38 秒。开机菜单里也有 Windows（这一项还没在 Surface 上试过），见[内置硬盘双系统](docs/zh-CN/internal-disk.md) |
| 处理器和内存 | 可用 | 12 个核心全部运行。16 GB 内存中 macOS 能用 12 GB。按负载和温度自动调频，两组核心最高 3.42 和 4.03 GHz |
| 图形 | 可用 | 桌面和应用都用 GPU，按负载和温度在 310–1350 MHz 之间调频。见[图形性能](#图形性能) |
| 内置屏幕 | 可用 | 2880 × 1920，120 Hz 或 60 Hz，可在系统设置里选择。画面静止一秒后自动降到 30 Hz，有变化立即恢复。深色画面会不会闪还没有专门看过 |
| 触控 | 可用 | macOS 把它当作内置显示器的触摸屏，支持多指。双指手势和旋转后的位置没单独测过，触控笔没测过 |
| Safari | 可用 | 网页由 GPU 绘制。换到现在的 GPU 驱动后，没有逐项检查过网页的显示 |
| 扬声器 | 可用 | 左右声道正确。音频插件里的限幅器让声音够响又不破音，没有和 Windows 对比过响度 |
| 麦克风 | 可用 | 27.3-0.1.13 起录音放大 16 分贝，这个音量还没有单独测过 |
| 摄像头 | 可用 | 前置摄像头在 Photo Booth 里可用，开着时指示灯亮。后置摄像头拍过测试照片，还没在 App 里试过。画面由 CPU 处理 |
| 亮度 | 可用 | 能按环境光自动调节，也能手动调节，最高 600 尼特 |
| 音量键 | 可用 | 左键减小，右键增大。电源键暂时没有作用，长按仍可强制关机 |
| 风扇 | 可用 | 由机器按温度控制。12 个核心满载约 75 秒后开始转，约每分钟 3000 转，凉下来后停 |
| 电池和温度 | 可用 | 显示电量和是否接通电源。续航没测过 |
| Wi-Fi | 可用 | 能搜索和加入网络，开机后自动连接。长时间传输没测过 |
| 蓝牙 | 部分可用 | 能收到附近设备的广播，搜索能收到设备回应。配对没测过 |
| 内置固态硬盘 | 可用 | 驱动只允许写我们自己的三个分区，Windows 分区只读。顺序读写约 1–1.2 GB/s，随机 4K 读约 26 MB/s。硬盘本身能更快，驱动目前一次只发一条命令 |
| USB | 部分可用 | 启动盘，以及另一个接口上经集线器连接的鼠标。键盘已识别，没专门测过 |

**还不能用：** 睡眠和唤醒、键盘盖和触控板、自动旋转、外接显示器、USB4、视频硬件解码、NPU。

声音、摄像头和自动亮度目前只装在内置硬盘的 macOS 里，外接硬盘上的还没有。

### 已知问题

- **睡眠后不能恢复。** 牵涉的部件太多，等其他硬件都适配好再做。现在系统设为不自动睡眠，请不要手动让它睡眠。
- **GPU 只能用一个命令环：原因已找到，修复还没在 Surface 上试过。** 切换命令环会让 41 个寄存器变成 0，之后画的内容全是空的，所以所有程序排在一个队伍里：很重的任务会挡住桌面，GPU 卡住后也不能单独恢复。原因是命令处理器的微码：命令环没有特权时，它会忽略初始化包，不知道换环后要恢复哪些寄存器（在 Mac 上执行这份微码确认）。源码里已经补上这一项特权；自测不通过、GPU 启动失败，或两次没有正常结束，就自动退回一个命令环。
- **有一次开机停在文字画面。** 27.3-0.1.4 第一次启动时，macOS 的日志服务停止工作，桌面没有出来，重新启动后正常。原因没查清。
- **音频处理器停机后不能单独恢复。** 声音和自动亮度会一起停，要重新启动。27.3-0.1.12 修正了已知的一次，之后没有再出现。
- **偶尔短暂停顿。** 多数出现在别的程序正占用 GPU 的时候，也有一次原因不明。

## 图形性能

[`SurfaceDrag`](diagnostics/drag.m) 自动移动一个窗口 15 秒，记录每一帧到达屏幕的时间。下面是 27.3-0.1.2 在 120 Hz 下的一次测量，GPU 最高 1350 MHz。

| | 实测 | 基本目标 | 理想目标 |
| --- | ---: | ---: | ---: |
| 平均 | 119.7 FPS | ≥ 109.3 ✓ | ≥ 118 ✓ |
| 95% 的帧不超过 | 8.7 毫秒 | ≤ 10.5 ✓ | ≤ 8.75 ✓ |
| 99% 的帧不超过 | 9.3 毫秒 | ≤ 17.5 ✓ | ≤ 13.1 ✓ |
| 最慢的 1% | 106.2 FPS | ≥ 85.3 ✓ | ≥ 100 ✓ |
| 漏掉的刷新 | 0% | — | ≤ 0.5% ✓ |

两档目标是国光项目的标准，按 120 Hz 换算。这是同一次开机里两轮测量的第二轮；第一轮平均 119.5 FPS，最慢的 1% 为 87.7 FPS，只达到基本目标。那次开机里，TurnipMetal 自带的 360 个 GPU 测试用例也全部通过，其中 26 个因不支持而跳过。

### 我们走过的 GPU 路线

让 macOS 用上这颗 GPU，我们先后试过四种办法，现在用的是第四种。

| 路线 | 版本 | 拖动平均 | 最慢的 1% | 结果 |
| --- | --- | ---: | ---: | --- |
| **1. CPU 绘制**<br>Mesa 的 CPU 渲染器 | GPU 可用之前 | 没测过 | 没测过 | 能显示桌面，很慢。后来只作后备，现在不用了 |
| **2. 自己生成 GPU 命令**<br>按固定模板画图层 | r1–rc5 | 1.1–1.9 FPS | — | 支持的绘制太少，约九成仍由 CPU 完成。弃用 |
| **3. Metal 转 Vulkan**<br>再交给 Mesa 的 Turnip | rc6–27.3-0.0.15 | 59.6 FPS（60 Hz）<br>119.5 FPS（120 Hz） | 38.5 FPS<br>93.2 FPS | 拖窗流畅，但浏览网页时要拷贝大量图片，停顿多，个别图标画错。弃用 |
| **4. TurnipMetal**<br>原生 Metal 驱动 | 27.3-0.0.16 起 | 119.7 FPS（120 Hz） | 106.2 FPS | 不经过 Vulkan。**现在使用** |

- 第三条的 60 Hz 是 27.3-0.0.1 的成绩，120 Hz 是 27.3-0.0.7 同一次开机里两次测量中较好的一次；另一次后台更忙，为 109.8 和 47.3 FPS。
- 第四条是 27.3-0.1.2 的成绩，见上表。第三条和第四条的平均值几乎相同，因为都到了屏幕 120 Hz 的上限。两者的差别在浏览和日常使用，还没有用同一项测试对比过。
- 第四条刚开始只有约 7 帧/秒（27.3-0.0.20），画面改由 GPU 拷贝后才流畅（27.3-0.0.21）。

前面几条的代码、完整数据和放弃的原因在 [`deprecated/gpu/`](deprecated/gpu/README.md)。

## 工作原理

```
Surface UEFI
  └─ UniXNU、DarwinBoot     先是启动菜单，再由引导程序加载内核，并交给它固件掌握的硬件信息
       └─ XNU               运行在 EL2，使用全部 12 个核心
                 ├─ 我们的驱动     每个设备一个，互不等待
                 └─ macOS 27.3     WindowServer 和应用
                      └─ Metal → TurnipMetal → GPU
```

- **内核**是苹果开源的 XNU，加上针对这颗芯片的补丁。macOS 本身是苹果的。
- **设备**各有独立的驱动：显示、GPU、声音、摄像头、电池、蓝牙、触控、Wi-Fi、USB。它们同时启动，一个出错不会拖住其他的。
- **图形**由 [TurnipMetal](https://github.com/yzddmr6/TurnipMetal) 直接把苹果的 Metal 变成 GPU 命令。我们把它从 Adreno 830 移植到了 X2-85。GPU 的供电、时钟和固件由我们自己的驱动负责。

## 版本号

版本号由两部分组成，前面是对应的 macOS，后面是我们的移植版本：

```
27.3-0.1.0
└┬─┘ └─┬─┘
macOS  移植版本
```

以前按阶段（M0–M8）和候选版（rc1–rc32）计数，到 rc32 为止，`27.3-0.0.1` 从那里接着做。每一版的内容都在[更新记录](docs/zh-CN/changelog.md)里。

## 参与开发

| 目录 | 内容 |
| --- | --- |
| [`boot/`](boot/) | 引导程序和它的补丁 |
| [`kernel/`](kernel/) | XNU 补丁，以及把内核和驱动构建在一起 |
| [`platform/`](platform/) | 设备启动之前这台机器需要的部分：固件表、处理器、内存、电池背后的串行集线器 |
| [`drivers/`](drivers/) | 每类设备一个目录 |
| [`installer/`](installer/) | 准备和检查启动盘 |
| [`diagnostics/`](diagnostics/) | 日志解读和拖窗测试 |
| [`scripts/`](scripts/) | 构建和检查一个版本 |
| [`tests/`](tests/) | 在 Mac 或 QEMU 上运行的测试 |
| [`userspace/`](userspace/) | 不进 macOS 时用来验证启动的小程序 |
| [`deprecated/`](deprecated/gpu/README.md) | 已弃用的 GPU 路线，只供查阅 |
| [`third_party/`](third_party/) | Surface 还没有用到的上游代码 |

运行测试需要 Python 3.9 或更高版本，以及 Xcode 命令行工具：

```sh
zsh scripts/release/tests.sh
```

构建一个版本还需要 Linux 容器，以及仓库里没有的文件：苹果的 macOS，和你自己那台 Surface 的固件。步骤见[源码结构](docs/zh-CN/source-layout.md)。

> [!WARNING]
> 只在出了问题也能承受的机器上尝试，先从外接硬盘启动，并保留回到 Windows 的办法。装进内置硬盘前先备份 Windows 里的文件。绝不要写固件分区，也不要改启动顺序。上游项目的分区和部署脚本是给另一款笔记本用的，不要在 Surface 上运行。

### 过程记录

每一步试过什么、测到什么：[启动和硬件检查](docs/zh-CN/surface-probe.md) · [内核](docs/zh-CN/surface-m2.md) · [最初的程序](docs/zh-CN/surface-m3.md) · [处理器和内存](docs/zh-CN/surface-m4.md) · [USB 和启动盘](docs/zh-CN/surface-m5.md) · [电池、触控、Wi-Fi 和蓝牙](docs/zh-CN/surface-m6.md) · [GPU、显示和启动时间](docs/zh-CN/surface-m7.md)

下面几页来自上游项目，讲的是联想 Yoga Slim 7x，不是 Surface：[架构](docs/zh-CN/architecture.md) · [安装指南](docs/zh-CN/install.md) · [跑分](docs/zh-CN/benchmarks.md) · [启动踩坑](docs/zh-CN/bringup-pitfalls.md) · [NPU](docs/zh-CN/npu.md) · [USB 3 方向](docs/zh-CN/usb3-orientation.md)和[吞吐](docs/zh-CN/usb3-throughput.md)

## 致谢与许可

本项目建立在 sqlsec（国光）的 [Snapdragon Hackintosh](https://github.com/sqlsec/Snapdragon-Hackintosh) 之上，这里的许多驱动都从它起步。GPU 驱动来自 [yzddmr6](https://github.com/yzddmr6) 的 TurnipMetal 和 onepluspad-2pro-macos。同时使用了这些项目和作者的成果：[UniXNU](https://github.com/UniXNU)、[macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM)、[Snapintosh](https://github.com/Snapintosh)、[xnulinux](https://github.com/AFK-surf/xnulinux)、[Mesa](https://gitlab.freedesktop.org/mesa/mesa)、[metal2vulkan](https://github.com/steelbrain/metal2vulkan)、[Apple XNU](https://github.com/apple-oss-distributions/xnu)、[lenzhang](https://github.com/lenzhang/UniXNU-xiaomipad8pro)、[CyberK1911](https://github.com/CyberK1911) 和 [mccding](https://github.com/mccding)。完整来源见 [`scripts/fetch-refs.sh`](scripts/fetch-refs.sh)。

我们自己的代码采用 [MIT 许可证](LICENSE)，其他人的代码保留原许可证，见 [NOTICE](NOTICE)。仓库不含苹果系统文件和厂商固件。本项目与苹果、微软、高通均无关联。
