# Surface Pro 13 英寸第 12 版 X2 Elite · M0 和 M1

**开发约定**　每项新功能动手前，先查[国光原项目](https://github.com/sqlsec/Snapdragon-Hackintosh)的对应实现。按功能需要，对照实机日志核对硬件版本、内存映射和接口要求，区分实测与推断。适配初期优先直接复用已确认兼容的代码，保留许可声明。记录上游版本、复用位置和因硬件差异需要改写的部分。

仅做硬件调查。两项工具独立运行，不启动 macOS。不要把 Yoga 的安装、部署、NVMe 探测或日志脚本用于 Surface。只连接本次使用的 USB 启动介质。

**[measured] 目标机基线**　机主提供的 Windows 输出显示 SKU 为 `Surface_Pro_13in_12th_Ed_Snapdragon_2076`，X2 Elite @ 4.03 GHz，12 核 12 线程，UEFI `7.4560.155`，Adreno X2-85 驱动 `32.0.147.10`。三星 `MZ9L8512HFLU-00BMV-SAMSUNG` 的逻辑扇区为 512 B，物理扇区为 4096 B。机主确认 16 GB、512 GB、OLED。固件和驱动版本是对照值，更新后可能不同。

| 公开资料 [upstream] | 本机对照与待测项 |
|---|---|
| [微软 SKU 表](https://learn.microsoft.com/en-us/surface/surface-system-sku-reference)显示第 11 版和第 12 版消费机均可能以 2076 结尾 | 完整 SKU 确认为第 12 版，不能只匹配后缀 |
| [同代商用版规格](https://learn.microsoft.com/en-us/surface/tech-specs/surface-pro-13inch-12thedition-snapdragon)列出 12 核 X2 Elite、16 GB 和 512 GB 选项，以及 2880 × 1920 OLED | 配置与这些选项相符。SSD 扇区由 Windows 报告，GOP 模式由 M1 实测 |

## M0 · 在 Windows 里采集

1. 将 `SurfaceProbe-M0-M1-arm64.zip` 解压到一个空的可写文件夹。打开该目录下的 Windows PowerShell 5.1 或 PowerShell 7。先用普通权限，检查脚本，并将两个哈希与 `SHA256SUMS.txt` 比对。一致后再运行最后一行。清单只能检查文件是否一致，不能认证来源。

```powershell
Get-FileHash .\Collect-Surface.ps1, .\EFI\BOOT\BOOTAA64.EFI -Algorithm SHA256
Get-Content .\SHA256SUMS.txt
.\Collect-Surface.ps1
```

2. 查看当前目录新建的 `surface-m0-日期-时间.json`。也可以用 `.\Collect-Surface.ps1 -OutputPath .\surface-m0-run2.json` 指定新文件名。脚本拒绝覆盖旧文件。若系统策略阻止脚本，请记录报错并停下，保留现有策略。
3. 核对 `target2076`、内存、显卡、NVMe、`secureBoot`、系统卷保护状态和 `unavailable`。`candidate` 表示完整 SKU、CPU 型号、12 核和 GPU 匹配。`different` 或 `incomplete` 需要核查。匹配结果不能证明面板类型、启动兼容性或磁盘可写。`null` 表示未知。保护状态 `off` 不能证明磁盘未加密。
4. [upstream] [Confirm-SecureBootUEFI](https://learn.microsoft.com/powershell/module/secureboot/confirm-securebootuefi) 需要管理员权限。若该项未知，可在有权限的管理员 PowerShell 中单独运行 `Confirm-SecureBootUEFI` 并记录布尔值。无需以管理员身份重跑整个脚本。

脚本只输出选定字段，包括设备型号 ID、错误码及 [Windows 可提供的 ACPI 表](https://learn.microsoft.com/windows/win32/api/sysinfoapi/nf-sysinfoapi-getsystemfirmwaretable)摘要。`APIC` 和 `FACP` 先检查校验和。缺表不代表没有该硬件。脚本不上传信息，不导出原始固件、设备实例路径、序列号、MAC、卷标识或恢复密钥。**分享前人工检查 JSON 和照片，遮盖个人信息。**

## M1 · 一次性从 U 盘运行

**该 EFI 未签名。** [upstream] [Surface UEFI 安全启动策略](https://learn.microsoft.com/zh-cn/surface/manage-surface-uefi-settings)可能阻止加载。制盘时无需更改安全启动。安全启动开启时，这个未签名版本通常无法运行。变更设置可能触发 BitLocker 恢复。先备份重要数据，在另一台设备确认能取回适用的 [BitLocker 恢复密钥](https://support.microsoft.com/zh-cn/windows/security/encryption/find-your-bitlocker-recovery-key)，密钥只由机主保管。保留现有 Windows 和 Linux 启动入口。

仅在设备策略允许、恢复条件已确认且 M0 匹配时进行以下测试。保持安全启动开启时需使用固件信任的签名版本。若机主选择临时关闭安全启动，应在 Surface UEFI 手动操作，记录原配置并在测试后立即恢复。不要清空 TPM、删除密钥或更改启动顺序。策略受限、状态不明或出现签名错误时停止。

1. 把解压后的 `EFI` 文件夹复制到**空白 FAT32 U 盘根目录**，确认路径为 `\EFI\BOOT\BOOTAA64.EFI`。不要覆盖恢复盘、内置 EFI 系统分区或已有引导器。断开其他 USB 设备。
2. [upstream] 按[微软的一次性 USB 启动说明](https://support.microsoft.com/zh-cn/surface/drivers-firmware/boot-surface-from-a-usb-device)关机后插入 U 盘，按住音量减，按下并松开电源键，见到标志下方转圈后松开音量减。
3. 用手机拍下四页。每页约 15 秒，默认轮播两轮，约 120 秒后返回固件。若有可用键盘，`N` 或空格前进，`P` 后退，`Q` 或 `Esc` 退出。按键不会延长总时限。
4. 返回固件后使用原 Windows Boot Manager，或关机拔掉 U 盘后正常启动。若策略拒绝、屏幕无输出、反复重启或出现恢复提示，停止重复测试，记录最后可见现象，不拍密钥。只有第一次正常返回 Windows 后才做第二次冷启动。

| 页 | 拍摄重点 | 后续用途 [inference] |
|---|---|---|
| 1 | CurrentEL、启动核 MPIDR、CNTFRQ、页粒度字段、GOP 模式、行距和帧缓冲 | 选择 EL1 / EL2 交接路径。`first handle` 未确认对应内屏，`BltOnly` 不能证明有线性帧缓冲 |
| 2 | 内存图版本、各类容量、最大的六段常规内存，结束地址不包含在内 | 比较两次冷启动的布局。每段为独立描述符，未试分配 |
| 3 | ACPI 根表、拒绝数、GICD、首个 GICR 区间（如有）、ITS 数量和最多 16 个已启用核各自的 MPIDR 与 GICR 地址 | 与 M0 的 APIC 交叉检查，不能凭核数推断簇编号 |
| 4 | FADT 的 PSCI 标志、GTDT 中断、IORT / PPTT、DSDT 指针及最多八个 MCFG 段 | 复核中断及总线线索。表存在不能证明设备可用 |

v1.2 的第 3、4 页共用一次 ACPI 解析结果。若 `rejected` 非零，请拍全该行。`first #` 是首个被拒条目在根表中的序号，从 1 开始。其后是表签名和原因。表头无法安全读取时显示 `----`，异常字符显示 `?`。`null pointer` 为空指针，`header range` / `body range` 表示表头或整张表无法落入单个允许读取的内存描述符。`length` 表示长度超出 36 B 至 1 MiB，`checksum`、`layout` 和 `duplicate` 分别表示校验和错误、表结构异常和 APIC 或 MCFG 重复。计数本身不能判定固件损坏。

[upstream] 程序通过 [UEFI](https://uefi.org/specs/UEFI/2.11/04_EFI_System_Table.html) 控制台显示，只解析内存描述符允许范围内的 [ACPI](https://uefi.org/specs/ACPI/6.6/05_ACPI_Software_Programming_Model.html) 摘要。内存图缓冲区为 256 KiB。超限、异常或缺失的数据可能显示为不可用。程序不执行 AML、不扫描设备寄存器、不写磁盘或固件变量、不切换显示模式，也不调用 `ExitBootServices`。

## 验收和复建

**[measured] 首轮真机**　v1.1 显示全部四页，机主确认已正常回到 Windows。启动核位于 EL2，亲和性为 0，计数器频率为 19.2 MHz。GOP 为 2880 × 1920、行距 2880 像素、BGRX8。最大单段常规内存为 13 GiB。12 对 MPIDR / GICR 和 8 个 MCFG 段均与 M0 相符。XSDT 共 18 项，拒绝 1 项，v1.1 未记录原因。

**[measured] 第二轮真机**　v1.2 四页照片确认 EL2、启动核、计时器、页粒度、GOP、最大六段常规内存、全部 12 对 MPIDR / GICR 和 8 段 MCFG 与首轮相同。内存描述符总数从 319 变为 315。之后 Windows SSH 可用。第 3、4 页均为 `first #2 RGRT length`。Windows 读到 [RGRT 监管图形资源表](https://uefi.org/specs/ACPI/6.6/05_ACPI_Software_Programming_Model.html) 长 2,343,266 字节，校验和为零，超过探针的 1 MiB 上限。保留限制。[M2](surface-m2.md) 不使用该表。

**[measured] 可选只读探针**　默认构建保留 v1.2。用 `python3 diagnostics/surface-probe/build.py --vhe` 将 v1.3 单独输出到 `build/surface-probe/v1.3/`。第 1 页增加 `ID_AA64MMFR1_EL1` 的 `VH`、GIC 接口字段，只在 EL2 读取 `HCR_EL2`。请拍全第 1 页。QEMU 已验证 EL1、EL2 有 VHE 和 EL2 无 VHE 时的输出和退出。

**[measured] 第三轮实机**  v1.3 冷启动的四页读数已核对。启动核位于 EL2，`ID_AA64MMFR1_EL1=0x1000110111312122`，`VH=1`，GIC 接口字段为 3。`HCR_EL2=0x88000010`，`E2H=0`、`TGE=1`、`VM=0`。315 个内存描述符、GOP、12 对 MPIDR / GICR 和 8 段 ECAM 与第二轮相同。RGRT 仍因长度上限被跳过。该探针仅读取寄存器，未切换 E2H。

从仓库根目录运行。构建需要 Python 3.9+、Clang 和 `lld-link`（也支持 Rust 工具链附带版本，或设置 `CLANG` 和 `LLD_LINK`）。产物在 `build/surface-probe/`。无需 `machine.env`。测试另需 PowerShell、支持 ASan / UBSan 的 Clang 和 `qemu-system-aarch64`。将 `EDK2_CODE` 指向 QEMU 自带的 `edk2-aarch64-code.fd`。

```sh
python3 diagnostics/surface-probe/build.py
pwsh -NoProfile -File tests/diagnostics/collector.ps1
T=diagnostics/surface-probe
clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
  -I"$T/efi" "$T/efi/facts.c" tests/diagnostics/facts.c -o build/surface-probe/test-facts
build/surface-probe/test-facts
python3 tests/diagnostics/probe_qemu.py "$EDK2_CODE"
python3 tests/diagnostics/probe_qemu.py "$EDK2_CODE" --el 2 --automatic
```

[measured] 在 Mac 上使用模拟 Windows 数据和合成固件表测试。QEMU 11.2 的 EL1 无 GOP 和 EL2 有 GOP 两种情况都能翻页并退出到固件菜单。EL2 无按键测试通过两轮自动翻页和退出。测试不连接物理磁盘。
