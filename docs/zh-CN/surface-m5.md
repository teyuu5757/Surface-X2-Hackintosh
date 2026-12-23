# M5 · USB 存储与 macOS 27.3 启动

**[measured] 2026-12-24 · Surface 2076 已通过 USB 路由采样。QEMU 已挂载封印的系统快照并进入系统自带的 `launchd`。桌面尚未通过。** 本阶段延续 [M4](surface-m4.md) 的原生 EL2 VHE、12 核、12 GiB 内存窗口和 4 KiB 页。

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
| v3.4 | [measured] 已部署唯一的 T5 入口，10 个文件读回一致，主备 GPT 未变。实机读盘未确认。 |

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

[measured] 17 项主机测试覆盖地址转换和失败回滚、拓扑、损坏介质与快照。9 次 QEMU 启动覆盖正常读回、损坏文件、缺盘、缺鼠标、缺控制器和四种错误启动输入。F12 和鼠标移动由 QMP 注入，只验证 USB 报告。未验证桌面事件分发。

[measured] 将实机验证合并成一次完整的文件读回。本地可先用 T5 备份复测。输入是本地 ZIP 及同名 `.hash` 文件，后者保存 ZIP 的 SHA-256 十六进制摘要。ZIP 仅包含 `primary.bin`（前 34 个扇区）、`secondary.bin`（末 33 个扇区）和 `esp.bin`（512 MiB）。命令在临时目录重建稀疏盘，原备份只读。v3.4 模型读取了 62 个扇区并释放了所有映射。QEMU 另用虚拟 xHCI 从同一备份读回 8192 字节。实机 DWC3 和 SMMU 仍需独立确认。

```bash
python3 -B tools/surface-m5/tests/run_qemu.py "$EDK2_CODE" --timeout 160 --t5-backup "$T5_ZIP"
```

## 系统盘验证

[measured] 使用 Apple 芯片 Mac、自备的 26C60 IPSW 和新的输出目录。安装器创建 96 GiB 稀疏镜像。只读检查两份 GPT、iSC、System、Data、Preboot、卷组、封印快照、激活的签名清单及信任缓存。仅在虚拟机停止时使用镜像。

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

[measured] 默认只读，`--clone` 只向临时副本开放块设备写入。QEMU 中 70 个成员的内核集合通过根哈希验证。内核确认 System 封印快照为只读根卷（`stage=2`），又从同一卷组按角色分别只读挂载 Preboot 和 Data（`roles=3`）。PID 1 进入系统自带的 `launchd`，挂载后观察 42 秒，未见 panic。

[measured] 画面停在 `libignition`，多次暂停采样显示 PID 1 线程在 AppleImage4 的 `sysctl` 调用中等待。AppleImage4 的启动线程在等待 `IOAESAccelerator`，AMFI 的线程还在等待 `AKSKernelServices` 和 `AppleCredentialManager`。作为构建来源的 VM 驱动集合中的 Apple AES 驱动匹配 `aes,s8000`，Surface 设备树未声明此硬件。实机诊断仍在 `md0` 上，不能据此推断实机系统卷会有相同的等待状态。

可写 Data、WindowServer、软件渲染、实机键鼠、30 分钟轻载与三次冷启动仍待验证。
