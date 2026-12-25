# M5 · USB 存储与 macOS 27.3 启动

**开发约定**　每项新功能动手前，先查[国光原项目](https://github.com/sqlsec/Snapdragon-Hackintosh)的对应实现。按功能需要，对照实机日志核对硬件版本、内存映射和接口要求，区分实测与推断。适配初期优先直接复用已确认兼容的代码，保留许可声明。记录上游版本、复用位置和因硬件差异需要改写的部分。

**M5 · 暂时完成**

[measured] 实机已从外置 SSD 启动 26C60 桌面，并通过第二个 USB-C 口使用鼠标。当前单一桌面包为 [Tablet r15](surface-m6.md)。

[inference] 后续单独复测实机 USB 键盘输入、APFS Data 用户文件写入与读回、30 分钟轻载和连续三次冷启动。整机流畅度仍待优化，自动旋转归入 M6。

**[measured] 2026-12-24 · Surface 2076 已从直连的 T5 进入 26C60 桌面，通过另一个 USB-C 口的拓展坞可以移动鼠标指针。** 本阶段延续 [M4](surface-m4.md) 的原生 EL2 VHE、12 核、12 GiB 内存窗口和 4 KiB 页。

## 启动流程对照

M5 的兼容性目标是通过软件兼容层和本地准备的系统镜像验证可操作桌面，覆盖 WindowServer、USB 键鼠、APFS Data 读写和持续运行。

[upstream] 国光的 26C60 桌面流程从 Insyde UEFI 进入 UniXNU 和 DarwinBoot，再交接给 Gunyah 下的 EL1 XNU。系统盘先经 Apple 安装器创建，实机使用经 hosted 流程准备的副本和开发兼容配置。[原版启动链](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/359899021b9aefd60f2b47acd942dbb0fc907efa/docs/zh-CN/architecture.md#L5-L16) · [原版系统盘说明](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/359899021b9aefd60f2b47acd942dbb0fc907efa/docs/zh-CN/install.md#L118-L129)

[measured] Surface 的 26C60 EL2 QEMU 诊断已挂载 System、Preboot 和 Data，并启动 `launchd`。AppleImage4 通过 Cryptex 签名、身份和版本策略检查，随后在防重放检查记录 `unable to obtain previous stage digest` 并拒绝挂载。独立复测的 `pid1-hcr` 在 EL2 完成 104 次签名页检查并运行 Apple 签名的 `dyld`。该复测覆盖用户态代码签名。

[inference] 上述保留签名校验的诊断仅作为历史实验记录。M5 沿用上游兼容路线：准备脚本解除 System 卷密封并把 OS/App cryptex 内容铺到 Preboot，内核以 `lp-sip0` 挂载未认证根卷并在 `launchd` 之前挂载 Preboot。dyld 直接从预铺文件找到共享缓存，全程不请求 Cryptex graft、ignition blob 或上一阶段摘要，该路径在 EL1 与 EL2 下完全一致。Apple 的文档说明了 iBoot 如何发布 Cryptex 清单的校验依据，即已停用实验试图满足的机制。[Apple LocalPolicy 文档](https://support.apple.com/en-gb/guide/security/secc745a0845/web)

## 26C60 桌面兼容性诊断

[upstream] 延续国光项目的 26C60 vma2 内核集合和 macOS 27.3 系统盘方案，使用 [xnulinux 的原版系统盘准备脚本](https://github.com/AFK-surf/xnulinux/blob/4dd4027498bb24ceaf84b9903b94004a89b9d973/scripts/mk-macvm-disk.sh)。该脚本将 Cryptex 内容复制至 Preboot，并补齐 live System 缺少的库，安装 CPU Metal 插件和本地测试账户。

[measured] 两组 26C60 内核集合均为 106 个成员，验证保留的 Apple 驱动代码与原始集合一致。软件 AES、EAN、CPU Metal 和 Ethernet 使用原版实现及元数据。原版 `X1ENVMeBlock` 将存储接口标记为 `Virtual Interface` 与 `Internal`。Surface 仅对当前 USB 控制器下经过 GPT 校验的两个启动分区发布这两个属性，以匹配原本的 live APFS 挂载路径。QEMU 已以读写方式挂载 Preboot 和 Data，并从 Data 读回 4096 字节校验文件。TimeSync 原版服务顺序等待 `X1EEthernet` 发布内建 en0。补齐该驱动后 QEMU 确认时钟管理器完成注册。测试环境保持离线。

[measured] 早期 Surface 显示移植在 WindowServer 首次提交空交换请求时，于 `IOMobileFramebufferLegacy::dropSwap_gated + 0x100` 触发内核异常。恢复原版队列完成逻辑后，虚拟机完成首次空交换并继续运行超过六分钟。桌面版同时沿用该 GOP 驱动已完成画面复用和暂存交换通知的逻辑。

[measured] WindowServer 首个 800×600 画面使用 `&BGA` 格式，第 0 平面行长 3328 字节，元素为 4 字节。沿用原版 GOP 驱动的线性平面处理后，成功输出 BGRA 画面及苹果图形启动进度条。从单一 USB 镜像启动的虚拟机在绘图测试结束后也通过 Data 文件读回验证。

[upstream] [DroidVM 首次登录记录](https://github.com/Droid-VM/macOS-DroidVM/blob/68afa90f8a39b41d1dfbfc30572a0a3b71986007/TODO.md) 描述了 loginwindow 持有图形会话，导致桌面组件延迟启动的情况。系统盘准备工具可将原版一次性 `--run` 任务安装到独立的准备镜像副本。任务等待本地测试账户的 GUI 会话建立，留出 120 秒正常启动时间，再用 `launchctl kickstart` 启动缺失的 Dock、Finder 或 SystemUIServer。[measured] QEMU 中三个代理均已通过该任务启动。

[measured] 随后的 80 分钟诊断启动中，账户更新程序正常退出，loginwindow 报告 `ContinueAfterDesktopReady`。USB 鼠标可移动可见光标，键盘快捷键打开 Finder 的“前往文件夹”面板和 Finder 窗口。停止后 Data 校验文件读回通过。运行期间 Finder 的 LaunchServices 数据库仍在初始化，WallpaperAgent 报告航拍壁纸创建超时。

[measured] 一轮并行的 12 核 TCG 测试在首次登录启动服务期间，于虚拟机时间 2743 秒触发 ticket spinlock 超时。[upstream] DroidVM 为由宿主机调度的虚拟 CPU 使用 `ml-timeout-lock-scale=40` 和 `ml-timeout-debug-ack-scale=100`。Surface 的 QEMU 启动包沿用这两个参数。[DroidVM 启动参数](https://github.com/Droid-VM/macOS-DroidVM/blob/68afa90f8a39b41d1dfbfc30572a0a3b71986007/scripts/droidvm-app.py)。

[measured] 使用已完成原生首次登录的准备盘后，单一 USB 镜像在 TCG 宿主机时间约 23 分钟完成图形启动进度条、27 分钟出现 Dock。系统报告 `LoginComplete`，显示 Finder 菜单及完整的“实用工具”目录，USB 鼠标移动光标，USB 键盘在 Spotlight 输入字符。操作者在 80 分钟结束观察，期间未见内核 panic，独立读回 Data 中的 4096 字节校验文件。首次登录服务初始化期间，应用图标与 Spotlight 索引生成较慢，QEMU 键盘 0627:0001 弹出了键盘设置助理。

[measured] 从已初始化的 Data 副本再次启动，按原版键盘类型设置方式匹配 QEMU 0627:0001，系统也报告 `LoginComplete`。原版一次性任务通过 `open` 启动终端。TCG 宿主机时间 44 分钟时，原生 macOS 壁纸、Dock、状态菜单和软件渲染的鼠标光标均已实际显示。

[measured] 交互观察中，终端显示本地 zsh 提示符，虚拟 USB 键盘执行 `echo surface-m5-desktop>m5-gui.txt`、`cat m5-gui.txt` 和 `sync`。终端显示预期内容，独立只读的虚拟机磁盘副本逐字节校验该文件与 4096 字节 Data 校验文件均通过。Data 卷也新建了 39507 字节的终端偏好文件和 zsh 会话记录。

[measured] 本轮交互观察在 30 分钟验收区间完成前停止。上述文件读回取自观察期间的唯读磁盘副本。

[measured] 2026-12-24，在 Apple M4 Pro 上以 QEMU 11.2.0 和 12 个 TCG 虚拟 CPU 启动。确认 Finder、Dock 和 USB 输入可用后，连续观察桌面 30 分 3 秒。51 次 APFS 采样均符合预期的卷挂载和 Data I/O 状态，期间未见内核 panic。停机后只读校验 4096 字节 Data 标记通过。启动应用期间 Dock 曾将终端标为无响应，最终 `m5-gui.txt` 校验失败，交互验收脚本以状态 1 退出。

[measured] 为减少 TCG 执行初次账户迁移的时间，使用 xnulinux 的 `tools/hosted/gui-user.py` 初始化独立的原始安装器磁盘副本，再通过 Apple Virtualization.framework 启动。45 秒出现原生虚拟机桌面，停止后 GPT 和 APFS Data 文件系统校验通过。原版准备脚本的 `SRC` 可使用已经完成首次本地登录、且属于同一 26C60 卷组的原生安装器磁盘。

### 诊断镜像构建记录

先按照下方“系统盘验证”使用自备的 26C60 IPSW 生成并校验安装器磁盘。保留原始安装镜像及 `verified/`，在 Mac 上执行原版准备脚本。使用来自 xnulinux 的 `XnuCpuMetal.bundle`（实测使用 v2026.12.7），将 `GPU` 设置为其绝对路径。使用已首次登录的安装器副本时，将 `SRC_DISK` 设置为其磁盘映像绝对路径。

```bash
B="$PWD/build/surface-m5"
T="$PWD/tools/surface-m5"
mkdir -p "$B/empty-apps"
sudo -v
(
  umask 022
  cd refs/AFK-surf_xnulinux
  SRC="${SRC_DISK:-$B/vm-26C60/disk.img}" OUT_DIR="$B/macvm-original" \
    GPU="$GPU" APPS="$B/empty-apps" \
    bash scripts/mk-macvm-disk.sh
)
python3 -B "$T/desktop.py" "$B/macvm-original/mac.img" --workspace-copy "$B/macvm-workspace"
D="$B/macvm-workspace/mac.img"
python3 -B "$T/desktop.py" "$D" --identity-only
```

在 Linux 构建环境复用 M2–M5 的源码、工具链和 SDK 头文件，同时准备原版 26C60 vma2 kernelcache（`build/26C60/kc-26C60-vma2.bin`）、本地 `26C60/machine.env` 和含 SMMU 长度字段的 URS0 实测报告（本次为 `v35probe.json`）。网络头文件沿用原版构建选用的 IONetworkingFamily-188。

```bash
git clone --depth 1 --branch IONetworkingFamily-188 \
  https://github.com/apple-oss-distributions/IONetworkingFamily.git build/IONetworkingFamily-188
export X1E_KC_PROFILE=26C60
bash tools/surface-m2/prepare-kernel.sh --m5
python3 -B tools/surface-m5/collection.py --virt-apfs --build-kernel
python3 -B tools/surface-m5/collection.py --storage "$USB_REPORT"
```

将 `build/surface-m5/26C60/` 下的内核与两组 `m5.kc`、`record.json` 按原路径复制回 Mac，生成匹配的启动参数和设备树。

```bash
python3 -B "$T/desktop.py" "$D" --virt
python3 -B "$T/desktop.py" "$D" --storage "$USB_REPORT"
```

将各自的 `SurfaceM5.h` 同步至 Linux 对应目录，再构建 EFI。

```bash
X1E_KC_PROFILE=26C60 bash tools/build-unixnu-efi.sh --surface-m5-virt-apfs
X1E_KC_PROFILE=26C60 bash tools/build-unixnu-efi.sh --surface-m5-storage
```

取回对应的 `efi/`，在 Mac 上生成两组独立的单入口 ESP，先保留已有输出目录。

```bash
python3 -B "$T/desktop.py" "$D" --virt --stage "$B/26C60/virt-apfs/esp"
python3 -B "$T/desktop.py" "$D" --storage "$USB_REPORT" --stage "$B/26C60/storage/esp"
cp -c "$D" "$B/26C60/storage/surface-m5-26C60.img"
cp -c "$D" "$B/26C60/virt-apfs/mac-26C60-virt.img"
```

在有 `sgdisk`（gdisk）和 `mtools` 的 Linux 环境对共享的映像副本执行以下命令。组装工具保留安装器的三个 GPT 分区及 ID，追加 512 MiB ESP，逐项读回校验启动文件。

```bash
python3 -B tools/surface-m5/desktop_disk.py "$D" "$B/26C60/storage/surface-m5-26C60.img" "$B/26C60/storage/esp"
python3 -B tools/surface-m5/desktop_disk.py "$D" "$B/26C60/virt-apfs/mac-26C60-virt.img" "$B/26C60/virt-apfs/esp"
```

在 Mac 上记录 Surface 诊断镜像的 SHA-256 摘要。

```bash
(cd "$B/26C60/storage" && shasum -a 256 surface-m5-26C60.img > surface-m5-26C60.img.sha256)
```

QEMU 从虚拟 USB 映像自带的 ESP 启动，测试程序只对临时副本开放写入。

```bash
python3 -B tools/surface-m5/tests/run_desktop.py "$EDK2_CODE" "$B/26C60/virt-apfs/mac-26C60-virt.img" --timeout 2400 --seconds 1800
```

进行桌面交互验收时，在测试命令中加入 `--gui --timeout 7200`。测试程序通过输出目录下的 `events.json` 接收 QMP USB 键鼠事件批次。确认可见桌面和 USB 交互后，在本机输出目录创建 `desktop-ready`，开始计持续运行时间。在观察期间通过虚拟机键盘将 `surface-m5-desktop` 和换行写入 `~/m5-gui.txt`，结束后只读挂载虚拟机的 Data 卷校验该文件。

### 实机验收

[measured] 2026-12-24，Surface 2076 从直连的 T5 启动 26C60，内屏显示 Finder 菜单和 macOS 壁纸。同一次启动的后续照片显示了 Dock、状态栏图标和桌面小组件。键鼠通过另一个 USB-C 口上的 Type-C 拓展坞连接，无法使用。

[inference] 首次进入桌面的构建只接管 URS0 USB 控制器。开机时仅接受已实测的 SuperSpeed 连接状态，T5 和键鼠共用一个拓展坞的接法需单独验证启动。[控制器选择](../../tools/surface-m5/SurfaceHost.cpp) · [启动连接检查](../../tools/surface-m5/Stream.h)

[measured] T5 直连，键鼠拓展坞接另一个口。只读探针输出 `M5 ROUTE PASS`。URS1 地址为 `0x0a800000`，连接掩码为 `1`。Stream ID `0x1460` 唯一匹配槽 4，`SMR=80001460`、`S2CR=03000003`，另外四条路由共享 CB3。xHCI 命令和状态寄存器分别为 `0x00000000` 与 `0x00001019`，状态位 12 表示主控制器内部错误。[xHCI 5.4.2](https://cdrdv2-public.intel.com/625472/625472_xHCI_Rev1_2b.pdf#page=363)

[measured] 主机模拟测试中，两个控制器使用独立的 DMA 上下文。URS1 路由切换失败时，主控制器的上下文和路由保持原值。

[measured] 独立输入诊断恢复并接管了 URS1，终屏为 `stage=5`、`step=0x30`。URS0 使用 CB106，URS1 使用 CB105。URS1 状态为 `0x18`，47 次映射、146 次中断投递、上下文故障位为零，枚举到一个 USB 设备。GPT 检查返回零，键鼠均未识别。同一个拓展坞接到 Mac 后识别为 `05e3:0608` USB 2.0 集线器，下面有键盘、鼠标和 HDMI Billboard 接口。鼠标还会报告启动键盘接口。

[measured] 随后的实机测试经 URS0 一次读回并验证了 T5 的 GPT 头，读错误和映射拒绝均为零。URS1 仍报告零个集线器端口和零个 HID 接口，唯一的 USB 设备条目尚无 VID 和 PID 属性。`PORT1=0x0e000e63` 表示已连接并启用的高速 USB 2.0 端口处于 U3。[xHCI 4.15.2.2](https://cdrdv2-public.intel.com/625472/625472_xHCI_Rev1_2b.pdf#page=256)

[measured] 主机寄存器模拟重放了上述端口状态，验证驱动发出至少 20 毫秒的 Resume 信号，并仅在端口仍处于 Resume 时请求 U0。启动阶段的重试次数有限。USB 2.0 唤醒和键鼠输入仍待实机确认。

[measured] 首个 26C60 双口桌面版保留 106 个成员。与首次进入桌面的版本相比，内核和 99 个 Apple 组件的可执行代码、设备树、信任缓存及启动参数一致。QEMU 中新包到达 EFI 交接点，混入旧内核集合后被拒绝。另行测试的虚拟 USB 控制器通过了键鼠和读盘测试，以及缺少键盘、缺少鼠标和数据损坏三种反例。

在 26C60 桌面构建中，给 `collection.py` 和 `desktop.py` 的 `--storage` 命令加上 `--urs1`，EFI 使用 `--surface-m5-storage-urs1`。双口版目录为 `26C60/storage-urs1`。仅在 URS0 注册启动介质通知后，驱动才会启动 URS1。构建前用 `export-headers.sh` 导出同一套 SDK 中的 `USBDriverKit` 和 `IOKit` 头文件。

[measured] 首次双口桌面实测中，根端口唤醒逻辑已启用，拓展坞键鼠仍无响应。该次测试没有采集端口状态，无法确定设备识别停在哪一步。

[upstream] Yoga 使用 [I²C HID](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a/docs/zh-CN/architecture.md#L43-L44) 连接内置键盘和触控板。对外接 USB 设备，[主机驱动](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a/tools/stage1-kc/native-usb/X1EUsbXhci.cpp#L1298-L1318) 通过 `regWrite32` 尝试阻止根端口进入 U3，并运行[唤醒线程](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a/tools/stage1-kc/native-usb/X1EUsbXhci.cpp#L324-L328)。[PR #27](https://github.com/sqlsec/Snapdragon-Hackintosh/pull/27) 还处理了根端口已恢复但下游仍挂起的情况。该项目在 Yoga 上用网卡和硬盘验证了下游修复。

[inferred] Surface 可能也存在下游挂起。备用唤醒逻辑最多观察 URS1 高速 USB 2.0 根端口 10 秒，主动唤醒最多三次。键盘和鼠标事件驱动出现在两个不同的下游端口后提前停止。确认断开再接入可重新启动这段流程。对直接连接的 `05e3:0608`，在首次读取子设备描述符前检查对应端口，仅在连接、供电、使能、挂起且无待处理变化时请求恢复。

[measured] 主机模拟覆盖了复合鼠标、两个独立端口、断开再接入、URS0 隔离，以及共享驱动的 262,142 组状态和变化位。QEMU 使用独立虚拟 USB 控制器。

[measured] 下游修复版在 Surface 冷启动及重插拓展坞后，键鼠仍无响应。从 T5 只读提取的该次启动日志显示，URS1 进入 `stage=5`。系统在 `02100000` 首次读取拓展坞设备描述符时请求 18 字节，实际收到 0 字节，报 `0xe00002ed`。该次记录有 23 次控制器命令失败。两次唤醒结束状态均为 `PORTSC=0x0e440e03`、`wakes=1`、`U0=0`。链路状态掩码分别为 `0x8089` 和 `0x8009`。

[measured] 重放以上状态后复现了提前退出。端口已经启用并处于 U0，PEC 仍记录先前的禁用事件。修复后两组重放均通过。驱动仅在观察恢复结果时允许该组合，保留端口写入检查。[xHCI 端口变化位](https://cdrdv2-public.intel.com/625472/625472_xHCI_Rev1_2b.pdf#page=291)

[inferred] 时序测试版在读取根端口设备描述符前等待 10 毫秒稳定期，最多等待 100 毫秒。仅当 URS1 已停机、独占路由成立、识别为主机模式的 DWC3.1 或 3.2 且只有 USB 2.0 端口连接时，才尝试清除 USB 2.0 PHY 的 SUSPHY 和 ENBLSLPM。[USB 恢复时间](https://www.intel.com/content/www/us/en/developer/articles/technical/usb-resume-optimization-spec-minimum-delays.html) · [上游 PHY 设置](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a/tools/stage1-kc/native-usb/X1EUsbXhci.cpp#L1764-L1774)

[measured] 时序测试版在 Surface 冷启动和重插后均记录到 `wakes=3 U0=3`。PHY 寄存器保持 `0x102400`。对拓展坞的 24 次设备描述符请求均为请求 18 字节、收到 0 字节。7 次报事务错误，其中 1 次发生在断开时，另有 17 次请求超时。前三次请求前均观察到稳定 U0，且都在第一次控制器命令超时前失败。

[measured] 26C60 的端口对象通过 `setPortSC` 直接写寄存器。跟踪确认，分配地址后的 U3 写入绕过了控制器的 `regWrite32`。桌面候选版在 URS1 根端口 1 的高速设备启动前调用 `AppleUSBHostPort::setPowerFloor(3)`。启动失败、描述符缺失或不匹配、设备脱离时均释放请求。识别后只为单事务转换器的 USB 2.0 拓展坞 `05e3:0608` 保持端口工作。

[measured] 独立 QEMU 10.0.13 模型模拟 480 Mb/s 单事务转换器拓展坞，配置时保留 [xHCI 的 Hub 字段](https://cdrdv2-public.intel.com/625472/625472_xHCI_Rev1_2b.pdf#page=84)。在冷启动和重插两轮中，首次读描述符前进入 U3 的次数从 2 降为 0。对照版和候选版均在系统 HID 层收到 F12 按下、松开和鼠标右移、左移。另一次在候选版中注入单次事务错误，复现 `0xe00002ed`，系统自动重试成功。

[inferred] QEMU 在 U3 仍可传输数据。实验确认了上一版漏掉暂停请求的原因，尚不能确定 Surface 返回 0 字节的根因。

[measured] 只读扫描 T5 的 23 个跟踪文件，找回了时序测试中已知的全部 108 条 AppleUSBXHCI 记录，没有对应的 EP0 原始传输事件。在 26C60 的九组 QEMU 测试中，将完成码 4 注入 SETUP 或 DATA IN 阶段，系统原生传输计数均为 0 字节。注入 STATUS 阶段时，原生计数为 18 字节。三种情况下外层描述符长度均为 0。模拟环境可通过请求链起点与事件指针的相对位置识别出错的 TRB。

[inferred] 实机现有记录无法区分 SETUP 和 DATA IN。USB 2.0 总线事务错误可能来自超时、无效包标识或 CRC 校验失败。[xHCI 表 4-5](https://cdrdv2-public.intel.com/625472/625472_xHCI_Rev1_2b.pdf#page=178)

**一次启动采集 USB 日志**

在 `desktop.py --storage <报告> --urs1` 生成、验证和暂存桌面启动文件时都加上 `--usb-trace`。它只为本次构建增加 `IOUSBHostFamily-debug=0x4`，会记录两个控制器的传输，包括启动盘。日志量大，常规版省略该选项并重建 EFI。双口桌面驱动另为 URS1 根端口的前 32 次设备描述符读取保留摘要，约 60 秒后补写已完成的早期记录。摘要不含地址、按键或传输内容。

[measured] 在 26C60 QEMU 中，三次注入错误的原生事件和 URS1 摘要逐一吻合。冷启动和重连后，系统均收到键盘和鼠标的两次状态变化。另一次在独立 APFS 副本上启用原生调试，停止虚拟机后只读挂载，读回三台虚拟设备的首次 18 字节请求和完成事件。

[measured] 2026-12-24，Surface 2076 使用同时启用端口电源修复和原生 USB 跟踪的 26C60 双口桌面版。此前拓展坞上的鼠标没有响应，本轮测试者确认能移动光标，鼠标响应基本正常。整机运行仍有明显卡顿。本轮没有测量帧率或输入延迟，卡顿原因待查。尚未核对本次启动的实机传输日志。

选择 `M5 macOS 27.3 (26C60) + URS1 USB`。开机前将 T5 直连原来的口，带键鼠的拓展坞接另一个口。进入桌面后移动鼠标，点击打开文本编辑，输入测试文字。如果可以，保存并重新打开文件。即使键鼠均无响应，也让桌面运行约两分钟供日志落盘，无需重插拓展坞或拍照。关机后再将 T5 接回 Mac。

只读挂载这次测试的 Data 卷，运行 `python3 tools/surface-m5/ep0_report.py <Data挂载点>/private/var/db/diagnostics`。不同启动分开编号。`xHCI` 行来自两个控制器，仅在能匹配请求链时标注阶段。`URS1` 行来自位置 `02100000` 的原生完成记录。结合 `Surface M5 URS1 EP0` 摘要的请求编号和时间核对。只有 `verified` 非零时才采用 `phase`，1、2、3 依次表示 SETUP、DATA IN、STATUS。`status` 高 8 位是完成码，低 24 位是剩余字节数。缺少事件时无法判定阶段。

独立输入诊断在内核集合构建和打包时使用 `--storage <报告> --urs1`，在 EFI 构建时使用 `--surface-m5-storage-urs1`。测试经 URS0 读回 T5 主 GPT 头，经 URS1 检查 F12 按下和松开以及鼠标向右、向左移动。两项检查都通过后显示 `M5 URS1 INPUT + URS0 GPT PASS`。

实机验收使用与 QEMU 桌面相同的上游兼容镜像。此前"Surface 镜像需通过签名和防重放校验"的要求已取消：上游桌面流程挂载未密封根卷，不经过 graft 路径。当前 26C60 镜像的结果记录在桌面兼容性诊断中。

[inference] 实机测试使用逻辑扇区为 512 字节的专用 T5。全盘写入前备份 T5 的主备 GPT、整个旧 ESP 和所有数据，确认设备型号及容量。目标盘较大时将备份 GPT 迁至其末尾。使用 URS0 接口和一次性 USB 启动，按住音量减和电源键进入唯一的 M5 入口，保留原有 BootOrder 及 Windows/Linux 恢复入口。

实机通过标准是三次冷启动均进入桌面，WindowServer 软件合成正常，通过 USB 键盘和鼠标操作，Data 中新建文件能够读回，轻负载持续 30 分钟，并可正常退出回 Windows。

## 历史实机诊断结果与操作

[measured] T5 只保留一个 M5 入口，按 `1`、回车或等待 10 秒。旧九项及其专用文件已从盘上移除，仓库仍保留历史构建工具。打包器只生成本地目录。部署前备份外置盘的主备 GPT 与整个 FAT32 启动分区，核对设备型号、容量和分区。不要改内部盘、固件分区或 BootOrder。

| 版本 | 结果与边界 |
| --- | --- |
| v1 | [measured] `stage=3`。程序错误地限制为 128 项，在读取路由前退出。 |
| v2 | [measured] `M5 ROUTE PASS`。URS0 的主机地址为 `0x0a600000`，连接掩码为 2。186 个表项中有 17 个有效。SID `0x1420` 唯一命中槽 3，`SMR=80001420`、`S2CR=03000003`。另外 4 条路由共享 CB3。根盘仍为 `md0`。 |
| v3 | [measured] 终屏显示 `M5 T5 READ INCOMPLETE`。第 7 步没有选到独立的转换上下文，映射数为零。 |
| v3.1 | [measured] `stage=7 step=2`。6 个上下文已有路由，另 104 个已禁用，因 TTBR 非零被跳过。未切换路由，未发起读盘。用户确认正常回到 Windows。 |
| v3.2 | [measured] 选中 CB106。`step=0x14` 时 TCR2 写入 `0x38001`、读回 `0x38061`。原值已恢复。 |
| v3.3 | [measured] CB106 通过 TCR2 和页表复查。`step=0x21` 时 SCTLR 写入 `0x1027`、读回 `0x27`。`restored=1`，路由仍指向 CB3。之后 Windows SSH 可用。 |
| v3.4 | [measured] 实机 `stage=5 step=0x30`，URS0 切至 CB106。35 次映射，89 次轮询投递，无拒绝或 SMMU 故障。`PORT2=0x0e001663`，`USB=0 disks=0`。未读到文件，之后正常回到 Windows。 |
| v3.5 | [measured] 实机 `M5 T5 READ 8192 PASS`。一次唤醒后观测到 U0，`PORT2=0x0e001603`。USB、存储接口、SCSI、块设备和整盘各 1 个。63 次扇区读取，`lastLBA=0x9e07`，`file=1`。读取错误、映射拒绝和 SMMU 故障均为零。 |

[measured] 实机使用提交 `2d6d21f` 的存储诊断包，根盘仍为 `md0`。仅验证了一次冷启动的只读路径，不含实机 APFS、写入或键鼠验收。

[upstream] [xHCI 4.19.1.1.12](https://www.intel.cn/content/dam/www/public/us/en/documents/technical-specifications/extensible-host-controler-interface-usb-xhci.pdf#page=318) 定义 USB 3 端口的 U3 休眠和主机发起的恢复。[inference] v3.4 终屏显示端口已连接且处于 U3，单张照片无法确认它何时进入休眠。

[measured] v3.5 仅对已接管的 URS0 第二端口检查速度 ID 5 和连续 5 次 U3 采样。重新核对控制器、路由和故障状态后请求 U0，保留电源和唤醒位。两次请求至少间隔 250 个轮询周期，最多 8 次。检测到整盘后停止干预。`PLSmask` 按位记录链路状态，`wakes` 是请求数，`U0` 是请求后观测到 U0 的次数。`ifaces`、`mass`、`SCSI`、`blocks` 记录驱动层次，`reads`、`lastLBA`、`readErrors` 记录扇区读取。所有数字均为十六进制。

[measured] v3.1 终屏用十六进制，`TTBR=00000068` 是排除计数。该版本先判断 TTBR，再检查故障。因此 `faults=0` 不能说明这些上下文没有故障。Windows 报告的 20 段物理内存最高到 48 GiB 边界。

[measured] v3.2 先排除已占用、启用、有故障或处于同步中的上下文，再保留可能指向低 64 GiB 内存的非零 TTBR。写入前复查状态，逐项读回。失败时检查 `want`、`got` 和 `restored`。主机测试使用两组模拟地址复现相同计数，并对十处写入逐项注入故障。v3.2 实机最终选中了 CB106。

[upstream] [Arm SMMUv2 第 16 章](https://kib.kiev.ua/x86docs/ARM/SMMU/IHI0062D_c_system_mmu_architecture_specification.pdf#page=338)定义 TBI0 和 TBI1 的适用范围。[ASIDPNE](https://kib.kiev.ua/x86docs/ARM/SMMU/IHI0062D_c_system_mmu_architecture_specification.pdf#page=318) 是针对广播失效的提示。v3.4 在实测 40 位输入总线上只兼容上述两种 TCR2 值，使用 4 KiB 粒度。选用其他上下文未占用的非零 VMID，要求 SCTLR 精确读回 `0x27`，然后才能切换 URS0。

[upstream] [SMMUv2 寄存器定义](https://codebrowser.dev/linux/linux/drivers/iommu/arm/arm-smmu/arm-smmu.h.html)中 NUMSMRG 占 ID0 的低 8 位。v2 按表长检查两个数组的边界。v3 只允许实测的 URS0、停止状态和精确匹配的路由。它保留 CB3，寻找未使用的转换上下文，仅将这一条流切到专用 IOMapper。32 MiB 是设备虚拟地址窗口，初始没有有效数据页。控制器只获得已提交的缓冲区页。没有可用上下文或参数不符时停止。

[inference] v3 系列会临时接管控制器，可能卡住。只接 T5，使用采集时的接口。完全关机，按住音量减再按电源，出现 Surface 标志后松开。看到 `URS0 STORAGE` 后等约 30 秒。拍下从 `host` 到最后一行的全部字段。90 秒无进展则拍最后一屏，关机后拔盘再进 Windows。只有 `M5 T5 READ 8192 PASS` 表示从 USB 分支下的整盘设备只读打开，校验 GPT 和两份 FAT 后读回全部 `M5CHECK.BIN`。此测试不会安装系统。请确认 Windows 恢复情况。

## 构建与测试

[measured] 先完成 [M2](surface-m2.md)、[M3](surface-m3.md)、[M4](surface-m4.md) 的构建。内核集合沿用固定的 27.2 26B123 vma2 驱动，系统与三个信任缓存来自 27.3 26C60。所有设备记录、镜像、厂商文件和生成物均留在本地 `build/`。Windows 使用管理员 PowerShell 采集拓扑。

```powershell
powershell.exe -NoProfile -File .\tools\surface-m5\Collect-Usb.ps1 | Out-File -Encoding utf8 .\windows.json
```

将结果放入 Mac 的 `build/surface-m5/windows.json`。在 Mac 上运行以下命令。

```bash
bash tools/surface-m5/export-headers.sh
python3 -B tools/surface-m5/board.py build/surface-m5/windows.json
python3 -B -m unittest discover -s tools/surface-m5/tests
```

Linux 构建环境需有相同的 `headers/`、`windows.json` 和已固定的参考仓库。保留现有产物后构建新内核和三组互斥的内核集合。

```bash
bash tools/surface-m2/prepare-kernel.sh --m5
python3 -B tools/surface-m5/collection.py --virt --build-kernel
python3 -B tools/surface-m5/collection.py --usb build/surface-m5/windows.json
python3 -B tools/surface-m5/collection.py --storage build/surface-m5/windows.json
```

将 `kernel-surface-m5.macho` 以及 `virt/`、`surface/`、`storage/` 下的 `m5.kc` 和 `record.json` 按原路径复制回 Mac，生成只读内存盘和头文件。

```bash
python3 -B tools/surface-m5/package.py build --virt
python3 -B tools/surface-m5/package.py build --usb build/surface-m5/windows.json
python3 -B tools/surface-m5/package.py build --storage build/surface-m5/windows.json
```

将各自的 `SurfaceM5.h` 放回 Linux 原路径，分别构建 EFI。

```bash
bash tools/build-unixnu-efi.sh --surface-m5-virt
bash tools/build-unixnu-efi.sh --surface-m5
bash tools/build-unixnu-efi.sh --surface-m5-storage
```

将各自的 `efi/` 复制回 Mac。先保留原有 `diagnostic/`。已有目录可将 `stage` 换成 `verify`。仅将匹配硬件的目录用于实机，`virt*` 专供 QEMU。

```bash
python3 -B tools/surface-m5/package.py stage --virt
python3 -B tools/surface-m5/package.py stage --usb build/surface-m5/windows.json
python3 -B tools/surface-m5/package.py stage --storage build/surface-m5/windows.json
python3 -B tools/surface-m5/tests/run_qemu.py "$EDK2_CODE" --timeout 160
```

[measured] QEMU 的键鼠已由 `IOUSBHostHIDDevice`、`IOHIDInterface` 和 `IOHIDEventDriver` 驱动。内存盘程序观察系统解析后的 HID 元素，不占用 USB 接口。一次启动中确认了 F12 按下和松开、鼠标双向位移及 8192 字节文件读回。12 个 USB 用例均通过，覆盖缺设备、无关或不完整输入、损坏介质和四种启动文件不匹配。桌面事件分发和实机输入仍待验证。

[measured] 将实机验证合并成一次完整的文件读回。本地可先用 T5 备份复测。输入是本地 ZIP 及同名 `.hash` 文件，后者保存 ZIP 的 SHA-256 十六进制摘要。ZIP 仅包含 `primary.bin`（前 34 个扇区）、`secondary.bin`（末 33 个扇区）和 `esp.bin`（512 MiB）。命令在临时目录重建稀疏盘，原备份只读。v3.4 模型读取了 62 个扇区并释放了所有映射。QEMU 另用虚拟 xHCI 从同一备份读回 8192 字节。v3.5 更新后的备份读取了 63 个扇区，校验了相同的 8192 字节。实机结果与 v3.5 备份的读取次数和文件内容校验一致。

```bash
python3 -B tools/surface-m5/tests/run_qemu.py "$EDK2_CODE" --timeout 160 --t5-backup "$T5_ZIP"
```

## 系统盘验证

[measured] 使用 Apple 芯片 Mac、自备的 26C60 IPSW 和新的输出目录。安装器创建 96 GiB 稀疏镜像。只读检查两份 GPT、iSC、System、Data、Preboot、卷组、封印快照、激活的签名清单及信任缓存。仅在虚拟机停止时使用镜像。

在 Linux 另运行 `python3 -B tools/surface-m5/collection.py --virt-apfs`，将 `virt-apfs/m5.kc` 和 `virt-apfs/record.json` 按原路径复制回 Mac。该配置与 `virt/` 的 USB 内存盘诊断分开。

```bash
B=build/surface-m5
T=tools/surface-m5
xcrun swiftc "$T/install.swift" -o "$B/install"
codesign --force -s - --entitlements "$T/virtualization.plist" "$B/install"
"$B/install" "$IPSW" "$B/vm-26C60"
D="$B/vm-26C60/disk.img"
python3 -B "$T/system_image.py" "$D" "$IPSW" "$B/verified"
python3 -B "$T/virt_apfs.py" "$D" --metadata "$B/verified"
```

[upstream] [已安装系统的启动属性](https://github.com/Snapintosh/Snapintosh/blob/main/docs/FULL-INSTALL.md)区分系统卷、卷组和根快照。此路径移除内存盘，将安装器生成的签名数据交给 APFS。将 `virt-apfs/SurfaceM5.h` 同步至 Linux，运行 `bash tools/build-unixnu-efi.sh --surface-m5-virt-apfs`，再取回对应的 `efi/`。

```bash
python3 -B "$T/virt_apfs.py" "$D" --metadata "$B/verified" --verify
python3 -B "$T/tests/run_apfs.py" "$EDK2_CODE" "$D" --metadata "$B/verified"
python3 -B "$T/tests/run_apfs.py" "$EDK2_CODE" "$D" --metadata "$B/verified" --clone --seconds 42 --timeout 150
```

[measured] 默认只读，`--clone` 只向临时副本开放块设备写入。QEMU 中 78 个成员的内核集合通过根哈希验证。内核确认 System 封印快照为只读根卷（`stage=2`），又从同一卷组按角色分别只读挂载 Preboot 和 Data（`roles=3`）。PID 1 进入系统自带的 `launchd`，挂载后观察 42 秒，未见 panic。

[measured] 早期 70 成员集合在 `libignition` 处停住，AMFI 等待 `AKSKernelServices` 和 `AppleCredentialManager`。此前的 78 成员集合加入了原版 `AppleVPKeyStore`、`AppleVPCredentialManager`、`AppleS8000AES` 及其依赖。QEMU 日志显示 `AppleCredentialManager` 就绪和 `AMFI: finished: 1 1`。挂载后观察 42 秒，PID 1 仍在 AppleImage4 的 `sysctl` 中等待。AppleImage4 与 AppleVirtualPlatform 都在等待 `IOAESAccelerator`。原版 AES 驱动需要 `aes,s8000`，当前 QEMU 设备树中没有该设备。

### QEMU 显示

标准 `--virt-apfs` 内核集合新增第 79 个成员 `SurfaceDisplay`。它读取 EFI 留下的控制台信息，注册单屏 `IOMobileFramebufferLegacy`。显示接口固定为 26B123 驱动版本，系统盘使用 macOS 27.3。当前支持全分辨率线性 BGRA 主画面和预乘透明度的 BGRA 光标，未操作实机面板或显示寄存器。

[measured] QEMU 报告 800 × 600、32 位像素、每行 3200 字节。软件定时器目标为 60 Hz，前 60 次刷新回调完成时为 `registered=1 frames=0`。主机已验证光标移动、边缘裁剪和背景恢复。APFS 启动结束时仍只有 PID 1，未观察到 WindowServer 提交画面，也未验证实机显示输出。

### 在 QEMU 临时副本上验证 Data 写入

先停止 27.3 虚拟机，沿用上面的 79 成员 `virt-apfs` 内核集合。在 Mac 上生成独立的 EFI 头文件。

```bash
python3 -B "$T/virt_apfs.py" "$D" --metadata "$B/verified" --data-clone
```

将 `virt-data/SurfaceM5.h` 同步到 Linux 的相同路径，运行 `bash tools/build-unixnu-efi.sh --surface-m5-virt-data`，取回 `virt-data/efi/`。单独使用 `--data-clone`。脚本核对镜像与卷组，只把临时副本交给 QEMU。启动前检查和关机后读回均在主机上只读挂载副本的 Data 卷。测试结束后删除副本。

```bash
python3 -B "$T/virt_apfs.py" "$D" --metadata "$B/verified" --data-clone --verify
python3 -B "$T/tests/run_apfs.py" "$EDK2_CODE" "$D" --metadata "$B/verified" --data-clone --seconds 42 --timeout 150
```

[measured] 27.3（26C60）虚拟机中，System 封印快照和 Preboot 保持只读。Data 按卷角色挂载后起初也是只读，内核对同一卷发起 `MNT_UPDATE` 后可写。内核以独占方式新建文件，写入 4096 字节，刷盘、关闭并重新打开，逐字节校验通过（`data_stage=4`）。两次分别在根卷挂载后观察 12 秒和 42 秒，退出 QEMU 后，Mac 都从副本读回相同内容。源镜像的文件标识、大小和修改时间未变。42 秒时 12 核在线，只有 PID 1，未见 panic。该测试只覆盖虚拟机内核单文件写入，Surface 上的 T5 仅验证过读取。

### AppleImage4 对照测试

[measured] 早期 71 成员探针在 AppleImage4 报 `encryption failed`。当前 79 成员探针在原版虚拟平台驱动之外加入 `SurfaceVirtualAES`。XNU 的 corecrypto 通过 AES-CBC 128、192、256 位已知答案测试及跨 4096 字节边界的解密测试。该驱动只处理调用方提供的密钥。硬件密钥请求返回 `kIOReturnUnsupported`，本次在挂载前停于 `AppleVirtualPlatformXART` 的 `Failed to derive xART key`。测试程序输出 `aes=hardware-key-unsupported` 并以非零状态退出。未提供替代设备密钥，未修改签名验证。

测试包只用于 QEMU，可能发生 panic。Linux 运行 `collection.py --virt-aes-probe`，把 `virt-aes-probe/` 下的 `m5.kc` 和 `record.json` 复制回 Mac。在 Mac 给上述 `virt_apfs.py` 命令加 `--aes-probe`。将新目录下的头文件同步至 Linux，构建 `--surface-m5-virt-aes-probe`，再取回该目录的 `efi/`。两条路径的输出分开保存。

```bash
python3 -B "$T/tests/run_apfs.py" "$EDK2_CODE" "$D" --metadata "$B/verified" --aes-probe
```

[measured] 用同一套 26C60 安装文件做原生虚拟机对照。以下命令在支持 Virtualization.framework 的 Apple 芯片 Mac 上克隆磁盘和辅助存储，不连接网络，只采集本进程的虚拟显示窗口。第 30 秒出现图形欢迎界面，第 90 秒仍在设置助理，未创建账户。这个结果使用苹果原生固件、内核和显示设备，不能作为 Surface 自编内核通过桌面验收的依据。

```bash
xcrun swiftc "$T/tests/control.swift" -o "$B/control"
codesign --force -s - --entitlements "$T/virtualization.plist" "$B/control"
"$B/control" "$B/vm-26C60" "$B/control-results"
```

### 上游软件 AES 兼容性实验

[upstream] 仓库已有 X Elite 的软件 `IOAESAccelerator` 实现（`tools/stage1-kc/native-aes/`）。独立的 `virt-aes-compat` 集合原样复用 `X1ESoftwareAES.cpp`、`IOAESAcceleratorABI.h` 和 `X1EBlockModes.hpp`，沿用原 kext personality 和 ABI。非零设备密钥 selector 使用合成软件密钥，并非 Apple 硬件密钥。这不是安全密钥存储或 SEP 实现；仅限不含个人数据的离线、可丢弃测试安装。不引入 `X1EEAN`，不改变根哈希、签名清单、信任缓存或原版 kext 代码检查。

[inference] 用独立 provider 验证能否越过之前的 xART 错误。严格的 `virt-aes-probe` 与普通 `virt-apfs` 保留为独立对照；RAM/Surface 打包器拒绝新成员。禁止在 Surface 实机或真实外置 SSD 上部署此实验，且拒绝 `--clone`（即使是可丢弃的可写镜像）；`--data-clone` 与 `--aes-compat` 互斥。三个 AES 源文件全部纳入构建指纹。由于公共集合脚本变化，旧 M5 集合在打包前需要重建，不要沿用旧记录。

Linux 构建 KC：

```bash
python3 -B tools/surface-m5/collection.py --virt-aes-compat
```

将 `virt-aes-compat/m5.kc` 和 `virt-aes-compat/record.json` 返回 Mac 的相同路径，使用已验证的测试镜像：

```bash
python3 -B "$T/virt_apfs.py" "$D" --metadata "$B/verified" --aes-compat
```

将 `virt-aes-compat/SurfaceM5.h` 返回 Linux，构建独立 EFI：

```bash
bash tools/build-unixnu-efi.sh --surface-m5-virt-aes-compat
```

将其 `efi/` 目录返回 Mac，再验证与观察：

```bash
python3 -B "$T/virt_apfs.py" "$D" --metadata "$B/verified" --aes-compat --verify
python3 -B "$T/tests/run_apfs.py" "$EDK2_CODE" "$D" --metadata "$B/verified" --aes-compat --seconds 42 --timeout 150
```

[measured] 主机端 APFS 与配置测试 合并后 25 项通过（原有 17 项、AES 兼容性测试 8 项）。`aes_compat=registered-synthetic` 仅表示合成密钥 provider 已注册；xART 与 Image4 的失败标记分别报告，不将注册视为 nonce 派生成功或加密正确。根卷级通过仍要求原有的 APFS 只读卷组、凭据与 AMFI 检查、12 核、无 panic 和无代码签名坏页哈希。此配置尚未实际构建原生 KC/EFI 或在 QEMU 启动；解决 AppleImage4 与进入 WindowServer 仍待验证。

实机鼠标移动已确认。键盘输入、Data 文件写入和读回、30 分钟轻载与三次冷启动仍待验收。
