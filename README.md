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

## 设备路线图

| 设备 | 状态 |
| --- | --- |
| Surface Pro 13 英寸（第 12 版），X2 Elite | **开发中** |
| Surface Pro，X2 Plus | 计划中 |
| 其他骁龙 X2 Surface 设备 | 考虑中 |

下面的内容都针对第一款。现在的代码是为它写的，也只在它上面测试过。请不要拿到其他机型上尝试。

## 目前进展

这不是虚拟机：XNU 由 Surface 自己的 UEFI 启动，直接驱动硬件。现在可以从外接固态硬盘启动到 macOS 桌面。访达、程序坞和普通应用都由 Adreno GPU 绘制，触控、亮度、电池和 Wi-Fi 可用。这是只在一台测试机上开发的项目，还没有睡眠、声音和摄像头，请不要装在你要用的电脑上。

| | |
| --- | --- |
| **测试机** | Surface Pro 13 英寸第 12 版（SKU 2076）· 骁龙 X2 Elite、Adreno X2-85、16 GB |
| **macOS** | 27.3（26C60） |
| **最新版本** | `27.3-0.0.23`：2026-12-29 在 Surface 上运行过约 4 分半钟，很流畅，没有死机，GPU 测试程序的 360 个用例全部通过（其中 26 个因不支持而跳过）。GPU 频率随负载在 310 到 1350 MHz 之间调节，120 Hz 下拖动窗口平均 119.5 帧。睡眠后还不能恢复。不要使用 `27.3-0.0.22`，GPU 满载时会让整机复位 |

## 现在能用什么

下面都是在 Surface 上实际看到的结果。写“没测过”的，就是还不知道行不行。

| 功能 | 状态 | 说明 |
| --- | --- | --- |
| 启动 | 可用 | 从外接三星 T5 启动。内核启动后 33–38 秒点亮屏幕 |
| 处理器和内存 | 可用 | 12 个核心全部运行。16 GB 内存中 macOS 能用 12 GB。按负载和温度自动调频，两组核心最高 3.42 和 4.03 GHz，已实测两次启动 |
| 图形 | 可用，偶有停顿 | WindowServer 和应用都用 GPU，按负载和温度调频，最高 1350 MHz。见[拖动窗口](#拖动窗口) |
| 内置屏幕 | 可用 | 2880 × 1920，120 Hz 或 60 Hz，可在系统设置里选择 |
| 触控 | 可用 | macOS 把它当作内置显示器的触摸屏，支持多指。双指手势和旋转后的位置没单独测过，触控笔没测过 |
| Safari | 可用 | 网页由 GPU 绘制。显示大网页时显存地址会用满，部分内容可能缺失 |
| 亮度 | 可用 | rc32 改过驱动后，还没有再次确认手动调节 |
| 电池和温度 | 可用 | 显示电量和是否接通电源。续航没测过 |
| Wi-Fi | 可用 | 能搜索和加入网络。`27.3-0.0.2` 修复了开机后常常不自动连接的问题，之后几次启动都自动连上了。长时间传输没测过 |
| 蓝牙 | 部分可用 | 能收到附近设备的广播，搜索能收到设备回应。配对没测过 |
| USB | 部分可用 | 启动盘，以及另一个接口上经集线器连接的鼠标。键盘没测过 |

**还不能用：** 睡眠和唤醒、扬声器和麦克风、摄像头、内置固态硬盘、键盘盖和触控板、自动旋转、外接显示器、USB4、视频硬件解码、NPU。声音和摄像头的早期工作在单独的分支上，没有合并。

### 拖动窗口

用 [`SurfaceDrag`](diagnostics/drag.m) 测量，它会自动移动一个窗口 15 秒。

| | 60 Hz（27.3-0.0.1） | 120 Hz（27.3-0.0.7，两次） | 60 Hz 的目标 |
| --- | ---: | ---: | ---: |
| 平均 | 59.6 FPS | 109.8 / 119.5 FPS | ≥ 55 |
| 95% 的帧不超过 | 17.1 毫秒 | 16.7 / 8.7 毫秒 | ≤ 21 |
| 99% 的帧不超过 | 17.8 毫秒 | 17.1 / 9.3 毫秒 | ≤ 35 |
| 最慢的 1% | 38.5 FPS | 47.3 / 93.2 FPS | ≥ 42.7 |

同一次开机连续测了两次，第一次后台更忙。GPU 还固定在 572 MHz 时（27.3-0.0.2），平均只有 87.2 FPS，最慢的 1% 为 22.4 FPS。第一次打开某个应用或显示某种效果时，仍可能短暂卡一下，因为要从移动硬盘读取或现场编译绘图程序。

## 工作原理

```
Surface UEFI
  └─ UniXNU、DarwinBoot     先是启动菜单，再由引导程序加载内核，并交给它固件掌握的硬件信息
       └─ XNU               运行在 EL2，使用全部 12 个核心
                 ├─ 我们的驱动     每个设备一个，互不等待
                 └─ macOS 27.3     WindowServer 和应用
                      └─ Metal → Vulkan（Mesa Turnip）→ 我们的 GPU 驱动
```

- **内核**是苹果开源的 XNU，加上针对这颗芯片的补丁。macOS 本身是苹果的。
- **设备**各有独立的驱动：显示、GPU、电池、蓝牙、触控、Wi-Fi、USB。它们同时启动，一个出错不会拖住其他的。
- **图形**从苹果的 Metal 转换成 Vulkan，经过 Mesa 的开源 Adreno 驱动，再到我们自己的内核驱动。
- **长期目标（待实现）**：原生 Metal 驱动，也就是国光项目用的 NativeAdrenoMetalV2，不经过 Vulkan 转换。它现在只支持上一代 Adreno，等上游支持 X2 这一代后再适配。在那之前继续用上面这条转换路线。

## 版本号

版本号由两部分组成，前面是对应的 macOS，后面是我们的移植版本：

```
27.3-0.0.1
└┬─┘ └─┬─┘
macOS  移植版本
```

以前按阶段（M0–M8）和候选版（rc1–rc32）计数，到 rc32 为止。`27.3-0.0.1` 从 rc32 接着做。两边的内容都在[更新记录](docs/zh-CN/changelog.md)里。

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
| [`third_party/`](third_party/) | Surface 还没有用到的上游代码 |

运行测试需要 Python 3.9 或更高版本，以及 Xcode 命令行工具：

```sh
zsh scripts/release/tests.sh
```

构建一个版本还需要 Linux 容器，以及仓库里没有的文件：苹果的 macOS，和你自己那台 Surface 的固件。步骤见[源码结构](docs/zh-CN/source-layout.md)。

> [!WARNING]
> 只在出了问题也能承受的机器上尝试，从外接硬盘启动，并保留回到 Windows 的办法。绝不要写固件分区，也不要改启动顺序。上游项目的分区和部署脚本是给另一款笔记本用的，不要在 Surface 上运行。

### 过程记录

每一步试过什么、测到什么：[启动和硬件检查](docs/zh-CN/surface-probe.md) · [内核](docs/zh-CN/surface-m2.md) · [最初的程序](docs/zh-CN/surface-m3.md) · [处理器和内存](docs/zh-CN/surface-m4.md) · [USB 和启动盘](docs/zh-CN/surface-m5.md) · [电池、触控、Wi-Fi 和蓝牙](docs/zh-CN/surface-m6.md) · [GPU、显示和启动时间](docs/zh-CN/surface-m7.md)

下面几页来自上游项目，讲的是联想 Yoga Slim 7x，不是 Surface：[架构](docs/zh-CN/architecture.md) · [安装指南](docs/zh-CN/install.md) · [跑分](docs/zh-CN/benchmarks.md) · [启动踩坑](docs/zh-CN/bringup-pitfalls.md) · [NPU](docs/zh-CN/npu.md) · [USB 3 方向](docs/zh-CN/usb3-orientation.md)和[吞吐](docs/zh-CN/usb3-throughput.md)

## 致谢与许可

本项目建立在 sqlsec（国光）的 [Snapdragon Hackintosh](https://github.com/sqlsec/Snapdragon-Hackintosh) 之上，这里的许多驱动都从它起步。同时使用了这些项目和作者的成果：[UniXNU](https://github.com/UniXNU)、[macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM)、[Snapintosh](https://github.com/Snapintosh)、[xnulinux](https://github.com/AFK-surf/xnulinux)、[Mesa](https://gitlab.freedesktop.org/mesa/mesa)、[metal2vulkan](https://github.com/steelbrain/metal2vulkan)、[Apple XNU](https://github.com/apple-oss-distributions/xnu)、[lenzhang](https://github.com/lenzhang/UniXNU-xiaomipad8pro)、[yzddmr6](https://github.com/yzddmr6)、[CyberK1911](https://github.com/CyberK1911) 和 [mccding](https://github.com/mccding)。完整来源见 [`scripts/fetch-refs.sh`](scripts/fetch-refs.sh)。

我们自己的代码采用 [MIT 许可证](LICENSE)，其他人的代码保留原许可证，见 [NOTICE](NOTICE)。仓库不含苹果系统文件和厂商固件。本项目与苹果、微软、高通均无关联。
