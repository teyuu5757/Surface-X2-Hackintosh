# M7 · Adreno X2-85 与桌面流畅度

**开发约定**　每项新功能动手前，先查[国光原项目](https://github.com/sqlsec/Snapdragon-Hackintosh)的对应实现。按功能需要，对照实机日志核对硬件版本、内存映射和接口要求，区分实测与推断。适配初期优先直接复用已确认兼容的代码，保留许可声明。记录上游版本、复用位置和因硬件差异需要改写的部分。

**M7.1–M7.3 · 26C60 桌面试验版 r6，已通过一次实机验收。** 只有一个启动选项。WindowServer 继续使用 [CPU Metal][desktop] 和 GOP。独立线程执行一次 GPU 测试，屏幕上不会出现测试色块。

## 可以复用什么

| 来源 | 可用部分 | 移植边界 |
| --- | --- | --- |
| [国光 X1-85][x1] | 沿用 [NativeAdreno 用户客户端 ABI][abi]、缓冲区句柄、围栏和主机测试 | [upstream] X1 固定了设备编号、3 MiB GMEM 和 UBWC 参数。页表算法可以复测，地址宽度、上下文和电源时序要重新确认。 |
| [Metal 插件][metal] | 沿用 Metal 前端、资源管理和像素回归工具 | [upstream] 当前命令生成器针对 A740。需要支持 Gen8 的着色器编译、描述符和 PM4 命令。 |
| [Linux Mahua][mahua]、[Surface 2076][board] | 用作 GPU、GMU、时钟、中断和内存映射的规格参考 | [upstream] Omarchy 补丁在 LCD 版验证，另有 [X2-85 的 WebGL 记录][oled]。Linux 驱动代码不移入 Darwin。 |

## 证据与限制

- [measured] 目标机为 X2-85，GOP 为 2880 × 1920、每像素 4 字节。M5 的 Windows IORT 清单记录了类型 3 的 0x03da0000、长度 0x40000。r15 的 [GPU0 检查][acpi]仅验证显示窗口。Wi-Fi 的 SMMUv3 位于 0x15480000。
- [inferred] [完整帧路径][gop]先复制到桌面副本，再复制到 GOP，每帧合计 42.1875 MiB。只移动光标不会触发这两次全帧复制。此数值不代表实际帧率或内存总线流量。
- [upstream] [硬件资源][soc]显示 GPU 用独立 MMU-500。GPU 的流 ID 为 0、1，GMU 为 5。[Gen8 目录][gpu]对应 gen80100 的 GMU、SQE、AQE 三份固件。[分片规则][slices]从 0x44060000 和实际启用的分片推导设备编号。三片时为 0x44060030、15.75 MiB GMEM。
- [measured] [只读检查][probe]在[公开固件样本][sample]的 DSDT 中找到 0x03d00000 窗口，随后三个原始中断号为 332、336、333。样本 IORT 的字节和模 256 为 0x72，检查已拒绝它。不能据此判定实机表损坏或授权访问硬件。

## 从 r1 实机记录到 r2

- [measured] 同次启动的 EFI 和内核日志记录了 `0x2700231f`、1,103 个已准备页面和有效电源档位表。r1 在第 5 步停止，`fail=9009`、`last=08000000`。故障码等于寄存器偏移加一。偏移 `0x9008` 的 CXO_AON 没有读回第 0 位。清理成功，此时尚未接管专用 MMU 或启动固件。初始两次 CPU 画面复制平均耗时 134.619 毫秒，样本不足以推算桌面帧率。
- [upstream] [Glymur 时钟表][gates]依次列出 CB、CXO_AON 和 RSCC_XO_AON。[时钟控制器][cc]发出开启请求，[分支状态检查][status]使用停钟位和 NoC 状态字段。[GMU 启动流程][startup]和 [X2-85 总线配置][qsb]用于核对固件启动和消息传递。
- [inferred] r1 的请求位检查可能误拒绝已运行的时钟。r2 先发出三路请求再检查运行状态，保留锁定与超时检查，记录前后读数。固件内存核对后配置四路总线端口，释放复位前同步写入日志，消息内容写回后才更新队列索引。解析器区分时钟故障、固件就绪、HFI 就绪、消息应答和两个 MMU 上下文的错误。保留原 r1 日志。
- [measured] 使用固定版本固件和 r1 时钟读数的模拟总线测试已通过，主机解析了按驱动实际格式生成的 45 份模拟日志。

## r2 实机结果与 r3 页表权限修复

- [measured] Surface 上的 r2 记录到 `0x2701231f`，12 路时钟全部运行，PLL 已锁定，3 个分片启用（掩码 `0x7`），GMEM 为 15.75 MiB。两个 MMU 上下文均已绑定，固件读回值为 `0x50020026`。GMU 启动停在第 9 步，`ready=0`、`FSR=0x408`、`FSYNR0=0x50063`，尚未进入 HFI。清理成功，CPU 桌面可用。r2 没有记录故障地址。
- [upstream] Linux 为 [GMU 固定缓存][priv]指定 `IOMMU_PRIV`，在[第一级转换页表][pte]中清除非特权访问位。[故障状态寄存器][fsr]的第 10–9 位表示地址转换格式，单独出现 `0x400` 不代表故障。
- [inferred] r2 的寄存器读数指向特权取指时的第 3 级页表权限故障。首要怀疑是缓存映射权限，具体故障页仍待确认。
- r3 在解除复位前检查固件缓存、占位区和调试区的 1,031 个特权专用页，以及 HFI、日志和图形区的 72 个共享页。清理前分别保存两个上下文的首次故障。解析器在 `context_faults` 中报告 64 位设备地址（IOVA）、流 ID、访问类型、页表层级和页面属性。读数不稳定时标记地址无效。三个中断号均匹配时，EFI 标记为 `0x2702231f`。
- [measured] 主机解析了 54 份 r3 模拟日志，其中用模拟地址回放了 r2 的故障状态。

## r3 实机结果与 r4 消息应答

- [measured] r3 同一次启动的 EFI 标记为 `0x2702231f`，固件状态为 `0x100`，HFI 状态为 `1`，未检测到有效的 MMU 故障。第一条性能表请求（`0x0010110f`）在 43 微秒后收到应答头 `0x0001030f`。r3 在第 11 步拒绝了编号 `0x0f`，尚未检查回显的请求与错误码。没有提交图形命令。旧日志中的 `bad=256` 是计数器初值。清理成功。
- [upstream] [HFI 格式][hfiheader]区分应答头、回显的请求头及错误码。[Linux][hfiack]检查返回的请求序号和固件状态。[Gen8 命令处理器][cpinit]初始化后等待空闲。
- [inferred] r3 对固定应答编号的检查可以解释本次停止。由于缺少回包正文，尚不能判断固件是否接受了性能表。
- [r4][protocol] 接受类型为 1 且编号为原命令编号或 `0x7e` 的应答。回显的命令编号和请求序号必须匹配，错误码必须为零。每次通信（含休眠请求）都同步写一条 `reply`。解析结果的 `replies` 保留原始字、队列索引、耗时和校验结果。读取范围受队列已发布长度和 19 个字的上限约束，标记缺失或截断的回包。
- `render_phase` 区分命令环初始化、等待空闲、提交、完成标记和读回。验收需确认 `checked=256`、像素与两个保护区错误数均为零、完成标记正确且恢复成功。提前退出时 `checked=0`。三个中断号匹配时，EFI 标记为 `0x2703231f`。
- [measured] 主机解析了 72 份 r4 模拟日志。回放 r3 实机应答头时使用了模拟正文。r1–r3 实机报告保持一致。

## r4 实机结果与 r5 命令处理器启动

- [measured] Surface 上的 r4（`0x2703231f`）完成了 GMU 初始化和图形核心上电。包括休眠在内的 6 次 HFI 通信都返回了匹配的请求头和零错误码。第 17 步因 `secure=1` 停在命令提交前。读写指针和 `checked` 均为零。清理成功。前四次 EFI 日志均记录到 EL2 和相同的板载设备标记（`0x100ff`）。
- [upstream] [高通的 Glymur 说明][platform]介绍了无需单独加载 ZAP 固件的 EL2 笔记本平台。[Linux Gen8 启动流程][modes]先初始化命令处理器并等待空闲，再根据平台选择图形模式。
- [inferred] r4 的模式检查过早。r5 要求 ACPI 设备清单、三个中断号、GPU 路由、EL2、平台初始化结果、三个分片和实测 MMU 编号全部匹配。完整 EFI 标记为 `0x2704235f`。
- r5 先只提交 10 个初始化字。引擎已占用、存在受保护区域、模式未知或读回失败都会停止测试。确认空闲并读回普通模式后，才准备 16 × 16 离屏写入。`engine_history` 的 7 个采样点覆盖入口、配置、初始化、模式读回、提交前检查、像素读回和停机前状态。提前退出时结合 `render_phase` 和 `context_faults` 定位。
- [measured] 主机解析了 88 份 r5 模拟日志。回放使用了 r4 实机的 6 条完整应答，后续模式切换和写入由主机模拟。在 94 个中间行末分别截断日志，解析器均判定为未完成。

## r5 离屏读回与 r6 停机

- [measured] r5 实机完成命令处理器初始化，模式从 1 切到 0。环形队列读写指针均为 277，完成标记匹配，256 个像素全部正确，两处保护区均未改变。只收到 5 条 HFI 应答，最终为 `cp=0 slumber=0 halt=1 released=0` 和 `restore=0`。日志没有记录请求停机后的 SQE 读数。
- [upstream] Linux 在[故障恢复][recovery]时请求 SQE 停机。[GMU 正常停机][stop]先等空闲，再等待 [GBIF 两级应答][bus]、请求休眠、确认总线活动结束，最后复位 CM3。[Gen8 状态寄存器][gxstatus]分别标记 GX 时钟关闭和电源关闭。
- [inferred] r5 要求 SQE 控制位立即回显停机请求，这项检查挡住了休眠流程。原日志无法判断是回显延迟，还是寄存器返回了其他值。
- r6（`0x2705235f`）在 GPU 保持唤醒时核对队列和完成标记，仅在故障恢复时请求 SQE 停机。撤销唤醒请求后，依次检查客户端与仲裁器应答，清除总线请求，核验第 6 条 HFI 应答。连续两次确认 GX 已断电、忙碌位清零后，再核对 CM3 复位、控制寄存器、流路由、上下文、内存释放和时钟恢复。
- `drain_history` 记录五个检查点及耗时。`path` 为 0 表示引擎尚未启动，1 为正常停机，2 为故障恢复。`drain_error` 标出首次失败。完整恢复要求 `routes=7 sync=3 banks=3`、`released=1` 和 `restore=1`。即使停机失败，`pixel_readback_verified` 也可单独确认像素读回。整轮验收以 `cp-fill-verified` 为准。
- [measured] 主机按驱动格式解析了 104 份 r6 模拟日志。回放匹配 r5 的 7 次命令处理器采样及前 5 条应答，第 6 条应答取自 r4。99 个截断位置均判定为未完成，r1–r5 实机报告保持一致。
- [measured] r6 的 EFI 和内核日志匹配同一次 Surface 启动。命令处理器写入的 256 个像素全部正确，两处保护区完好。包括休眠在内的 6 条 HFI 应答均通过校验。驱动连续两次确认 GX 断电，复位 CM3，恢复 3 条流路由和 2 组上下文，释放锁定内存并恢复时钟。未记录到 MMU 故障。解析结果为 `cp-fill-verified`，`restore=1` 且 `pass=1`。
- [measured] r5 在 45.075 毫秒时终止，未完成停机。r6 全程用时 54.266 毫秒，从开始停机到最后一个恢复检查点用时 7.957 毫秒。两版各测一次，计时包含日志同步写入。Metal 性能和桌面帧率尚未测量。

## r6 在一次开机中验证什么

1. **M7.1 资源和基线**。EFI 将 DSDT、GPU0 窗口、中断、IORT 路由和命令数据库保留区的核对结果放到 `SURFLOG/M66.BIN` 的 board 高 32 位。内核记录主画面复制次数、平均和峰值耗时、超过 16.67 ms 的次数。计时范围是送屏复制，不含应用渲染。
2. **M7.2 上电与固件**。[独立线程][driver]最多等首帧 120 秒，再等 5 秒。仅在本机资源匹配且首条日志同步写入后，才读取电源档位、检查时钟和占用状态、建立 GPU 与 GMU 各自的[页表][mem]，加载 GMU 并等待 HFI 应答。遇到已有流映射或活动上下文即停止，不改 Wi-Fi 的 SMMUv3。
3. **M7.3 离屏写入**。[命令处理器测试][trial]使用 SQE 和 AQE，在独立的 16 × 16 缓冲区写入固定颜色。逐个检查 256 个像素、页内保护区、队列读写指针、独立完成标记和故障状态。只有停机和恢复也通过才记为成功。无法确认 DMA 已停止或页表已恢复时，保留相关内存至重启。

## 构建和验收

- [upstream] 本地准备 [linux-firmware][fw] 的 `gen80100_gmu.bin`、`gen80100_sqe.fw`、`gen80100_aqe.fw`。将 `SURFACE_M7_FIRMWARE` 指向这三个文件的目录，在 26C60 双 USB + SAM 桌面的内核集合、EFI 和打包步骤保持一致。[构建检查][pin]核对长度和 SHA-256。固件和生成物仅限本地。省略该变量可构建原 CPU 桌面。
- [measured] `python3 -B -m unittest discover -s tools/surface-m7/tests` 覆盖 ARM64 编译、ACPI、7 个原有 GPU 测试、[模拟设备][sim]与日志。ASan 和 UBSan 下通过 110 种故障场景、32 种资源条件不匹配测试。提供上述环境变量可用真实固件重复模拟。M5–M7 共 112 项通过。QEMU 验证了 USB 启动、拒绝旧内核和 EFI 日志写回，未模拟 X2-85 执行。
- **复测步骤** 进入桌面，拖动窗口，停留约 1 分钟后正常关机。Data 上的 `/private/var/log/surface-m7-r6.log` 逐阶段同步写入，也用来防止同版重复执行。该文件已存在时保留 CPU 桌面并跳过 GPU 测试。硬件无响应仍可能导致首轮开机卡住。
- 用[解析器][report]核对同一次启动的两份日志。按下方命令在日志副本目录运行，路径按实际位置调整。仅有 EFI 日志时可省略第一个文件。检查 `last`、`status` 和 `efi.later_boot`。只有 `cp-fill-verified` 表示命令处理器写入、读回和清理均通过。
- [计划] 后续接入 Gen8 着色器、Metal 和 WindowServer，按[基准方法][bench]比较拖窗帧率、1% low 和送屏耗时，像素回归要求 21/21。目前没有实机加速或帧率提升结论。

```sh
python3 -B tools/surface-m7/gpu_report.py surface-m7-r6.log --efi SURFLOG/M66.BIN
```

[driver]: ../../tools/surface-m7/GpuDriver.h
[mem]: ../../tools/surface-m7/GpuMemory.h
[trial]: ../../tools/surface-m7/GpuTrial.h
[sim]: ../../tools/surface-m7/tests/trial.cpp
[pin]: ../../tools/surface-m7/firmware.py
[report]: ../../tools/surface-m7/gpu_report.py
[fw]: https://kernel.googlesource.com/pub/scm/linux/kernel/git/firmware/linux-firmware/+/0364daaa28a266252de482995109d7baff1959e8/
[gop]: ../../tools/surface-m5/SurfaceScanout.h#L118-L136
[desktop]: ../../tools/surface-m5/desktop.py#L138
[acpi]: ../../tools/surface-m6/TabletAcpi.h#L248-L249
[abi]: ../../tools/stage1-kc/native-gpu/NativeAdrenoABI.h
[probe]: ../../tools/surface-m7/AdrenoProbe.h
[tests]: ../../tools/surface-m7/tests/test_gpu.py
[bench]: benchmarks.md
[x1]: https://github.com/sqlsec/Snapdragon-Hackintosh/blob/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a/tools/stage1-kc/native-gpu/X1EAdrenoService.cpp#L989-L1006
[metal]: https://github.com/sqlsec/Snapdragon-Hackintosh/blob/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a/tools/stage4-native-metal/build-bundle-on-mac.sh#L103-L111
[mahua]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/arch/arm64/boot/dts/qcom/mahua.dtsi#L141-L147
[soc]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/arch/arm64/boot/dts/qcom/glymur.dtsi#L4253-L4468
[gpu]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/gpu/drm/msm/adreno/a8xx_catalog.c#L1624-L1666
[slices]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/gpu/drm/msm/adreno/a8xx_gpu.c#L90-L125
[board]: https://github.com/omacom/omarchy-pkgs/blob/7330f3d46c5a4805b3a61ba89c4d103c5150eb47/pkgbuilds/linux-omarchy-dtbs/0132-arm64-dts-qcom-mahua-microsoft-surface-pro-12th-edition-Enable-GPU-and-HBR3.patch
[oled]: https://arewearmyet.com/models/microsoft-surface-pro-12th-edition/
[sample]: https://github.com/birkskyum/arewearmyet/blob/fc7b6a4dffb5751ce5d08a81f46acca32b97fee3/acpi/firmware/microsoft-surface-pro-12th-edition/SOURCE.md
[gates]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/clk/qcom/gpucc-glymur.c#L524-L528
[cc]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/clk/qcom/common.c#L351-L363
[status]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/clk/qcom/clk-branch.c#L40-L56
[startup]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/gpu/drm/msm/adreno/a6xx_gmu.c
[qsb]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/gpu/drm/msm/adreno/a8xx_catalog.c
[priv]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/gpu/drm/msm/adreno/a6xx_gmu.c#L1460-L1470
[pte]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/iommu/io-pgtable-arm.c#L476-L488
[fsr]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/iommu/arm/arm-smmu/arm-smmu.h#L183-L217
[protocol]: ../../tools/surface-m7/GpuProtocol.h
[hfiheader]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/gpu/drm/msm/adreno/a6xx_hfi.h#L51-L72
[hfiack]: https://codebrowser.dev/linux/linux/drivers/gpu/drm/msm/adreno/a6xx_hfi.c.html#183
[cpinit]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a8xx_gpu.c#L476-L522
[platform]: https://lore.gitlab.freedesktop.org/drm-ai-reviews/20260522-glymur-gpu-dt-v5-0-562c406b210c%40oss.qualcomm.com/
[modes]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a8xx_gpu.c#L745-L779
[recovery]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a8xx_gpu.c#L831-L854
[stop]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a6xx_gmu.c#L1335-L1396
[bus]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a8xx_gpu.c#L1243-L1264
[gxstatus]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/registers/adreno/a6xx_gmu.xml#L108-L130
