# M5 · USB 存储与 macOS 27.3 启动

**[measured] 2026-12-24 · Surface 2076 已从 T5 读回测试文件。QEMU 已挂载封印的系统快照并进入系统自带的 `launchd`。桌面尚未通过。** 本阶段延续 [M4](surface-m4.md) 的原生 EL2 VHE、12 核、12 GiB 内存窗口和 4 KiB 页。

## 启动流程对照

M5 的兼容性目标是通过软件兼容层和本地准备的系统镜像验证可操作桌面，覆盖 WindowServer、USB 键鼠、APFS Data 读写和持续运行。

[upstream] 国光的 26C60 桌面流程从 Insyde UEFI 进入 UniXNU 和 DarwinBoot，再交接给 Gunyah 下的 EL1 XNU。系统盘先经 Apple 安装器创建，实机使用经 hosted 流程准备的副本和开发兼容配置。[原版启动链](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/359899021b9aefd60f2b47acd942dbb0fc907efa/docs/zh-CN/architecture.md#L5-L16)

[measured] Surface 的 26C60 EL2 QEMU 诊断已挂载 System、Preboot 和 Data，并启动 `launchd`。AppleImage4 通过 Cryptex 签名、身份和版本策略检查，随后在防重放检查记录 `unable to obtain previous stage digest` 并拒绝挂载。独立复测的 `pid1-hcr` 在 EL2 完成 104 次签名页检查并运行 Apple 签名的 `dyld`。该复测覆盖用户态代码签名。

[inference] 当前软件阻塞是上一启动阶段的授权交接。相同启动策略与镜像下仅切换 EL1/EL2 的 Cryptex 对照仍待验证。Surface 桌面版仍缺少可供 AppleImage4 验证的启动授权。Apple 的文档说明了 iBoot 如何从本机启动策略向 XNU 发布 Cryptex 清单的校验依据。[Apple LocalPolicy 文档](https://support.apple.com/en-gb/guide/security/secc745a0845/web)

## 桌面兼容性诊断

[measured] 交互观察中，终端显示本地 zsh 提示符，虚拟 USB 键盘执行 `echo surface-m5-desktop>m5-gui.txt`、`cat m5-gui.txt` 和 `sync`。终端显示预期内容，独立只读的虚拟机磁盘副本逐字节校验该文件与 4096 字节 Data 校验文件均通过。Data 卷也新建了 39507 字节的终端偏好文件和 zsh 会话记录。

[measured] 本轮交互观察在 30 分钟验收区间完成前停止。上述文件读回取自观察期间的唯读磁盘副本。

## 实机结果与操作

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

实机 Data 写入、WindowServer、软件渲染、实机键鼠、30 分钟轻载与三次冷启动仍待验证。
