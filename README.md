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
  <a href="#现在能用什么">现在能用什么</a> · <a href="#性能">性能</a> · <a href="#已知问题">已知问题</a> · <a href="#工作原理">工作原理</a> · <a href="#参与开发">参与开发</a> · <a href="docs/zh-CN/changelog.md">更新记录</a>
</p>

---

macOS 直接运行在 Surface 上，不是虚拟机。机器从自己的 UEFI 启动苹果开源的 XNU 内核，硬件由我们的驱动操作，画面由 GPU 绘制。

现在它能从内置硬盘启动到桌面，和 Windows 并存。屏幕、触控、自动旋转、声音、摄像头、Wi-Fi、电池、风扇和硬件视频解码都能用，还不能睡眠。

| | |
| --- | --- |
| **测试机** | Surface Pro 13 英寸第 12 版（SKU 2076）· 骁龙 X2 Elite、Adreno X2-85、16 GB |
| **macOS** | 27.3（26C60） |
| **当前版本** | `27.3-0.8.0`，已在 Surface 上确认 |

> [!WARNING]
> 这个项目还在开发，只在一台测试机上运行过。请不要装在你要用的电脑上，也不要拿到其他机型上尝试。

## 现在能用什么

下面都是在 Surface 上实际看到的结果。写“没测过”的，就是还不知道行不行。

### 基本

| 功能 | 状态 | 说明 |
| --- | :---: | --- |
| 启动 | 🟢 | 可用。从内置硬盘约 28 秒点亮屏幕，从外接三星 T5 约 33–38 秒。开机菜单里也有 Windows，这一项还没在 Surface 上试过。见[内置硬盘双系统](docs/zh-CN/internal-disk.md) |
| 处理器 | 🟢 | 可用。12 个核心全部运行，按负载和温度调频，两组核心最高 3.42 和 4.03 GHz，优先使用快的一组 |
| 内存 | 🟢 | 可用。16 GB 中 macOS 能用 12 GB |
| 图形 | 🟢 | 可用。桌面、应用和 Safari 的网页都由 GPU 绘制，310–1350 MHz 自动调频。没有逐项检查过网页的显示 |
| NPU | 🟢 | 可用。系统的 Core ML 用它计算。文字识别约 0.4 秒，实况文本约 0.5 秒，结果和 M4 Mac 基本一致，很大的字偶尔漏认。开机头 90 秒由 CPU 代替 |
| 内置硬盘 | 🟢 | 可用。只允许写我们自己的三个分区，Windows 分区只读 |
| 风扇 | 🟢 | 可用。由机器按温度控制 |
| 电池和温度 | 🟢 | 可用。电量、容量和循环次数，插拔充电器约半秒内就能看到。没接电源且只剩 2% 时自动关机，这一项只在模拟器里试过。整机亮屏待机约 8 瓦，放 4K 60 帧视频约 15 瓦，折算约 6.5 和 3.5 小时，没有实际用到没电过 |

### 屏幕、声音和摄像头

| 功能 | 状态 | 说明 |
| --- | :---: | --- |
| 内置屏幕 | 🟢 | 可用。2880 × 1920，120 Hz 或 60 Hz。画面静止一秒后降到 30 Hz，有变化立即恢复。深色画面会不会闪还没专门看过 |
| 亮度 | 🟢 | 可用。按环境光自动调节，也能手动调，从 2 到 600 尼特 |
| 触控 | 🟢 | 可用。支持多指，每秒最多报告 122 次。单指沿右边缘上下滑动可以调亮度。双指手势和触控笔没测过 |
| 自动旋转 | 🟢 | 可用。四个方向都能转正，触摸位置和音量键跟着换。画面倒过来时左右声道对调，这一项还没听过 |
| 运动传感器 | 🟢 | 可用。加速度计、陀螺仪、磁力计、重力和朝向，能读 HID 传感器的程序可以用 |
| 扬声器 | 🟢 | 可用。左右声道正确，没有和 Windows 比较过响度 |
| 麦克风 | 🟢 | 可用。录音放大 16 分贝，这个音量没单独测过 |
| 摄像头 | 🟢 | 可用。前置摄像头在 Photo Booth 里可用，开着时指示灯亮。后置摄像头拍过测试照片，还没在 App 里试过 |
| 视频编解码 | 🟢 | 可用。由芯片的视频单元完成，QuickTime 和 Safari 都会用。解码 H.264、HEVC、VP9 和 AV1，最高 8K，最多同时 16 路，超出的由 CPU 解码。编码 H.264 和 8 位 HEVC，10 位 HEVC 由 CPU 编码，很慢 |
| 音量键 | 🟢 | 可用。左键增大，右键减小。电源键暂时没有作用，长按仍可强制关机 |

### 连接

| 功能 | 状态 | 说明 |
| --- | :---: | --- |
| Wi-Fi | 🟢 | 可用。能搜索和加入网络，开机后自动连接，自动识别所在国家。测速下行约 836 Mbit/s、上行约 91 Mbit/s，也受网络本身限制。长时间传输和隔空投送没测过 |
| 蓝牙 | 🟡 | 部分可用。能搜到附近的设备，和蓝牙芯片之间的传输为 3.2 Mbaud。配对没测过 |
| USB | 🟡 | 部分可用。启动盘和鼠标可用。键盘已识别，没专门测过 |
| 网络共享和光盘 | 🟡 | 部分可用。光盘镜像能打开。SMB 和 NFS 的内核部分已经有了，没有试过真正的共享文件夹 |

### 还不能用

| 功能 | 状态 | 说明 |
| --- | :---: | --- |
| 睡眠和唤醒 | 🔴 | 不可用。系统已设为不自动睡眠，请不要手动让它睡眠，见[已知问题](#已知问题) |
| 键盘盖和触控板 | 🔴 | 不可用。还没有适配到 Surface |
| 外接显示器 | 🔴 | 不可用。还没有适配到 Surface |
| USB4 | 🔴 | 不可用。还在开发，没有在 Surface 上试过 |

声音、摄像头、自动亮度、视频编解码和 NPU 目前只装在内置硬盘的 macOS 里，外接硬盘上的还没有。

## 性能

### 内置硬盘

内置硬盘是 512 GB 的三星 PM9C1b。最初的驱动一次只处理一条命令，现在最多同时处理 42 条。

| 测试 | 最初 | 现在 | 提升 |
| --- | ---: | ---: | ---: |
| 顺序读，4 个程序 | 1035 MB/s | **6600 MB/s** | 6.4 倍 |
| 顺序读，1 个程序 | 991 MB/s | **4690 MB/s** | 4.7 倍 |
| 顺序写，4 个程序 | 没测过 | **4720 MB/s** | — |
| 顺序写，1 个程序 | 965 MB/s | **2920 MB/s** | 3.0 倍 |
| 随机读 4 KB，32 个程序 | 30 MB/s | **410 MB/s** | 14 倍 |
| 随机读 4 KB，16 个程序 | 33 MB/s | **320 MB/s** | 9.7 倍 |
| 随机读 4 KB，1 个程序 | 31 MB/s | **33 MB/s** | 基本不变 |
| 随机写 4 KB，16 个程序 | 38 MB/s | **118 MB/s** | 3.1 倍 |

“最初”是 27.3-0.2.4，“现在”是 27.3-0.2.8 连测三遍的平均。测试绕过系统缓存，读写一个 2 GB 的文件，工具是 [`diskspeed`](diagnostics/diskspeed.c)。另外写入 2 GB 再读回，逐字节一致。没有和 Windows 比较过。

### 图形

[`SurfaceDrag`](diagnostics/drag.m) 自动移动一个窗口 15 秒，记录每一帧到达屏幕的时间。下面是 27.3-0.3.0 在 120 Hz 下的一次成绩。

| | 实测 | 基本目标 | 理想目标 |
| --- | ---: | ---: | ---: |
| 平均 | **119.7 FPS** | ≥ 109.3 ✓ | ≥ 118 ✓ |
| 最慢的 1% | **101.1 FPS** | ≥ 85.3 ✓ | ≥ 100 ✓ |
| 95% 的帧不超过 | **8.7 毫秒** | ≤ 10.5 ✓ | ≤ 8.75 ✓ |
| 99% 的帧不超过 | **9.4 毫秒** | ≤ 17.5 ✓ | ≤ 13.1 ✓ |
| 漏掉的刷新 | **0.06%** | — | ≤ 0.5% ✓ |

两档目标是国光项目的标准，按 120 Hz 换算。

别的程序占满 GPU 时，桌面也能插到前面。27.3-0.3.0 之前，所有程序只能排一个队：

| GPU 被另一个程序占满时 | 27.3-0.2.8 | 27.3-0.3.0 |
| --- | ---: | ---: |
| 平均 | 12.9 FPS | **110.3 FPS** |
| 最慢的 1% | 10.9 FPS | **53.6 FPS** |
| 画面提交后多久显示 | 232 毫秒 | **13 毫秒** |

被打断的程序，画出和算出的结果逐字节正确。TurnipMetal 自带的 360 个 GPU 测试用例也全部通过，其中 26 个因不支持而跳过。

### 视频

按原速播放一段视频，看能不能放顺，以及整台机器用了多少 CPU 时间。

| 视频 | 帧率，CPU 解码 | 帧率，现在 | CPU 时间，CPU 解码 | CPU 时间，现在 |
| --- | ---: | ---: | ---: | ---: |
| 4K60 H.264，3 秒 | 23 FPS | **60 FPS** | 9.0 秒 | **1.9 秒** |
| 4K60 HEVC，3 秒 | 60 FPS | **60 FPS** | 7.5 秒 | **1.9 秒** |
| 4K60 HEVC 10 位，3 秒 | 60 FPS | **60 FPS** | 14.8 秒 | **2.0 秒** |
| 1080p60 H.264，4 秒 | 60 FPS | **60 FPS** | 3.4 秒 | **2.1 秒** |

“CPU 解码”是 27.3-0.3.0，“现在”是 27.3-0.3.2。

不限速时每秒最多能解码多少帧（27.3-0.3.9）：

| | H.264 | HEVC | HEVC 10 位 | AV1 | VP9 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1080p | 583 | 610 | | 403 | 592 |
| 4K | 173 | 178 | 161 | 128 | 175 |
| 8K | **85** | **82** | 58 | 41 | 55 |

20 段测试视频的每一帧都和 ffmpeg 解码的结果一致。编码 4K 每秒约 65 帧，1080p 约 209 帧。

## 已知问题

- **内存用完时系统会卡死**，只能强制关机，先别同时开太多程序。27.3-0.8.1 改为像 Mac 一样换出到硬盘，在模拟器里测过，还没有写到 Surface 上。
- **睡眠后不能恢复。** 牵涉的部件太多，等其他硬件都适配好再做。系统已设为不自动睡眠，请不要手动让它睡眠。
- **GPU 卡死后不能单独恢复。** 桌面会跟着停住，要重新启动。
- **单个很重的 GPU 任务仍会拖慢桌面。** 一次约 46 毫秒的绘制和计算不停进行时，拖窗口平均约 53 FPS。
- **音频处理器停机后不能单独恢复。** 声音和自动亮度会一起停，要重新启动。27.3-0.1.12 修正了已知的一次，之后没有再出现。
- **有一次开机停在文字画面。** 27.3-0.1.4 第一次启动时，macOS 的日志服务停止工作，重新启动后正常。原因没查清。
- **偶尔短暂停顿。** 多数出现在别的程序正占用 GPU 的时候，也有一次原因不明。

## 设备路线图

| 设备 | 状态 |
| --- | --- |
| Surface Pro 13 英寸（第 12 版），X2 Elite | **开发中** |
| Surface Pro，X2 Plus | 计划中 |
| 其他骁龙 X2 Surface 设备 | 考虑中 |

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
- **设备**各有独立的驱动，同时启动，一个出错不会拖住其他的。
- **图形**由 [TurnipMetal](https://github.com/yzddmr6/TurnipMetal) 直接把苹果的 Metal 变成 GPU 命令。我们把它从 Adreno 830 移植到了 X2-85。GPU 的供电、时钟和固件由我们自己的驱动负责。

### 走过的 GPU 路线

让 macOS 用上这颗 GPU，我们先后试过四种办法，现在用的是第四种。

| 路线 | 版本 | 拖动平均 | 最慢的 1% | 结果 |
| --- | --- | ---: | ---: | --- |
| **1. CPU 绘制**<br>Mesa 的 CPU 渲染器 | GPU 可用之前 | 没测过 | 没测过 | 能显示桌面，很慢。弃用 |
| **2. 自己生成 GPU 命令**<br>按固定模板画图层 | r1–rc5 | 1.1–1.9 FPS | — | 支持的绘制太少，约九成仍由 CPU 完成。弃用 |
| **3. Metal 转 Vulkan**<br>再交给 Mesa 的 Turnip | rc6–27.3-0.0.15 | 59.6 FPS（60 Hz）<br>119.5 FPS（120 Hz） | 38.5 FPS<br>93.2 FPS | 拖窗流畅，但浏览网页时停顿多，个别图标画错。弃用 |
| **4. TurnipMetal**<br>原生 Metal 驱动 | 27.3-0.0.16 起 | 119.7 FPS（120 Hz） | 101.1 FPS | 不经过 Vulkan。**现在使用** |

第三条和第四条的平均值几乎相同，因为都到了屏幕 120 Hz 的上限。两者的差别在浏览和日常使用，还没有用同一项测试对比过。前三条的代码、完整数据和放弃的原因在 [`deprecated/gpu/`](deprecated/gpu/README.md)。

## 参与开发

先看[参与贡献](CONTRIBUTING.md)和[源码结构](docs/zh-CN/source-layout.md)。

| 目录 | 内容 |
| --- | --- |
| [`boot/`](boot/) | 引导程序和它的补丁 |
| [`kernel/`](kernel/) | XNU 补丁，以及把内核和驱动构建在一起 |
| [`platform/`](platform/) | 设备启动之前这台机器需要的部分：固件表、处理器、内存、电池背后的串行集线器 |
| [`drivers/`](drivers/) | 每类设备一个目录 |
| [`installer/`](installer/) | 准备和检查启动盘 |
| [`diagnostics/`](diagnostics/) | 日志解读，拖窗和硬盘测试 |
| [`scripts/`](scripts/) | 构建和检查一个版本 |
| [`tests/`](tests/) | 在 Mac 或 QEMU 上运行的测试 |
| [`userspace/`](userspace/) | 不进 macOS 时用来验证启动的小程序 |
| [`deprecated/`](deprecated/gpu/README.md) | 已弃用的 GPU 路线，只供查阅 |
| [`third_party/`](third_party/) | Surface 还没有用到的上游代码 |

运行测试需要 Python 3.9 或更高版本，以及 Xcode 命令行工具：

```sh
zsh scripts/release/tests.sh
```

构建一个版本还需要 Linux 容器，以及仓库里没有的文件：苹果的 macOS，和你自己那台 Surface 的固件，视频单元的固件来自高通的 Windows 显卡驱动。

> [!CAUTION]
> 只在出了问题也能承受的机器上尝试，先从外接硬盘启动，并保留回到 Windows 的办法。装进内置硬盘前先备份 Windows 里的文件。绝不要写固件分区，也不要改启动顺序。上游项目的分区和部署脚本是给另一款笔记本用的，不要在 Surface 上运行。

### 版本号

版本号前面是对应的 macOS，后面是我们的移植版本，例如 `27.3-0.2.8`。更早的工作按阶段（M0–M8）和候选版（rc1–rc32）计数，`27.3-0.0.1` 从 rc32 接着做。

请用最新版。旧版本里有三处要特别避开：`27.3-0.0.21` 到 `27.3-0.1.1` 在 GPU 被长时间占满时可能突然重启，`27.3-0.2.2` 会自己把音量调高，`27.3-0.3.1` 到 `27.3-0.3.8` 放视频时可能突然重启或者在 Safari 里花屏。

### 过程记录

每一步试过什么、测到什么：[启动和硬件检查](docs/zh-CN/surface-probe.md) · [内核](docs/zh-CN/surface-m2.md) · [最初的程序](docs/zh-CN/surface-m3.md) · [处理器和内存](docs/zh-CN/surface-m4.md) · [USB 和启动盘](docs/zh-CN/surface-m5.md) · [电池、触控、Wi-Fi 和蓝牙](docs/zh-CN/surface-m6.md) · [GPU、显示和启动时间](docs/zh-CN/surface-m7.md)

下面几页来自上游项目，讲的是联想 Yoga Slim 7x，不是 Surface：[架构](docs/zh-CN/architecture.md) · [安装指南](docs/zh-CN/install.md) · [跑分](docs/zh-CN/benchmarks.md) · [启动踩坑](docs/zh-CN/bringup-pitfalls.md) · [NPU](docs/zh-CN/npu.md) · [USB 3 方向](docs/zh-CN/usb3-orientation.md)和[吞吐](docs/zh-CN/usb3-throughput.md)

## 致谢与许可

特别感谢 sqlsec（国光）的 [Snapdragon Hackintosh](https://github.com/sqlsec/Snapdragon-Hackintosh)。本项目从它起步，许多驱动最初参考或改写自它的代码，视频编解码和 NPU 等部分至今仍在使用。GPU 驱动来自 [yzddmr6](https://github.com/yzddmr6) 的 TurnipMetal 和 onepluspad-2pro-macos。

同时使用了这些项目和作者的成果：[UniXNU](https://github.com/UniXNU)、[macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM)、[Snapintosh](https://github.com/Snapintosh)、[xnulinux](https://github.com/AFK-surf/xnulinux)、[Mesa](https://gitlab.freedesktop.org/mesa/mesa)、[metal2vulkan](https://github.com/steelbrain/metal2vulkan)、[Apple XNU](https://github.com/apple-oss-distributions/xnu)、[lenzhang](https://github.com/lenzhang/UniXNU-xiaomipad8pro)、[CyberK1911](https://github.com/CyberK1911) 和 [mccding](https://github.com/mccding)。完整来源见 [`scripts/fetch-refs.sh`](scripts/fetch-refs.sh)。

我们自己的代码采用 [MIT 许可证](LICENSE)，其他人的代码保留原许可证，见 [NOTICE](NOTICE)。仓库不含苹果系统文件和厂商固件。本项目与苹果、微软、高通均无关联。
