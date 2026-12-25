# M6 · Surface 2076 驱动复用评估

**开发约定**　每项新功能动手前，先查[国光原项目](https://github.com/sqlsec/Snapdragon-Hackintosh)的对应实现。按功能需要，对照实机日志核对硬件版本、内存映射和接口要求，区分实测与推断。适配初期优先直接复用已确认兼容的代码，保留许可声明。记录上游版本、复用位置和因硬件差异需要改写的部分。

**M6 · 本轮收尾** · 自动旋转待实现。蓝牙配对、Wi-Fi 自动重连与持续传输留待复测。键盘盖及其触控板延期。

**[measured] M6.1 r2 电池图标与供电切换通过实机验收。** 2026-12-24，Surface 2076 的 26C60 桌面显示电池图标，拔下和接回充电器时状态均正常更新。回读 T5 日志确认，同一次启动中第 44 次采样断电，第 46 次恢复，末次记录为第 56 次。SAM 原始波特率为 0，按 `SUBR/_INI` 选定 4 Mbps、RTS/CTS。末次记录的超时、重试和 CRC 错误均为 0。电量精度与续航估算仍待验证。

## M6.5 · r15 蓝牙设备发现

[measured] r15 收到 1,915 条低功耗广播报告。独立工具本次列出 38 项，经典蓝牙查询结果为 0，驱动未在广播中识别到 HID 服务，也没有配对请求。此前两次系统设置的搜索记录包含 `Pairing`、`BLEHID` 和 `ClassicScan`。独立工具按不限服务类型的条件扫描，两处的计数不能直接比较。

[measured] [安装工具][manual-bt]已停止创建登录项。现有 T5 的旧登录项已备份并移出登录目录。只读回读确认应用签名、蓝牙与 Wi-Fi 服务文件保持不变。需要查看低功耗广播时，从“应用程序”手动打开 [Surface Bluetooth][r5-app]。

[inferred] 本次没有特意让配件进入配对模式，系统设置的空列表不足以判定发现功能故障。后续可按 [Apple 的连接说明][bt-pairing-help]让已知配件进入可发现状态，再单独验证系统设置中的显示和配对。

[manual-bt]: ../../tools/surface-m6/picker.py
[bt-pairing-help]: https://support.apple.com/zh-cn/guide/mac-help/blth1004/mac

## M6.6 · Tablet r15 的 Wi-Fi 列表与连接

[measured] 测试者在 Surface 2076 上确认 r15 的 Wi-Fi 已可用。T5 上的 5 个启动文件均通过只读回读校验，GPT 保持不变。此次记录只覆盖基本使用。

[measured] r15 实机日志记录了 4,204 条成功交付的扫描记录、123 次非空列表正常结束和 1 次成功关联。读取扫描结果时没有回退到 IOCTL，也没有复制错误。记录数包含重复扫描。关闭蓝牙工具自动启动后，M5 的 46 项和 M6 的 44 项主机测试全部通过。

[measured] r14 实机固件进入运行态，扫描计数达到 25，缓存峰值为 45 条 BSS。一个网络名可能对应多个 BSS。系统识别了 en0，系统设置中的列表为空。此次启动中，`airportd` 打开用户客户端被拒 6 次，回退后有 67 次 GET 11 返回 −1，均紧接着出现扫描失败。23 个采样点均未观察到已连接状态。

[measured] r15 为 Surface 的 en0 指定单一进程名 `airportd`，与现有内核的匹配规则一致。每个用户客户端独立读列表，复制成功后才推进位置。列表结束返回 5，读取失败另记。新缓存先发送 BSD 事件 15，再发送 10。[参考项目的接口权限][r15-owner]和[事件定义][r15-events]说明了这两个约定。46 项 M5 和 43 项 M6 主机测试通过，包含 ASan 和 UBSan 下的两种请求格式、并行读者交错访问、空列表、短写和重试。QEMU 从 USB 启动到 EL2 交接点。

[inferred] 复测时打开系统设置的 Wi-Fi，选择一个已知网络并打开网页。保留桌面约 30 秒再关机。[日志报告][r14-log]里的 `wifiuc` 记录用户客户端和回退路径，`wifilist` 区分记录复制、非空列表结束、空列表和错误，`wifijoin` 记录加入请求、连接与掉线。计数只反映驱动边界，列表显示和互联网访问需要分别验证。

[r15-owner]: https://github.com/lenzhang/UniXNU-xiaomipad8pro/blob/223b22cc92e5acff648c715b906cb41df5c450a1/package/PianoWifi/PianoWifi80211.h#L1299-L1309
[r15-events]: https://github.com/lenzhang/UniXNU-xiaomipad8pro/blob/223b22cc92e5acff648c715b906cb41df5c450a1/package/PianoWifi/WifiApple80211.h#L112-L125

## M6.6 · Tablet r14 的 Wi-Fi 启动和 PCIe 转发

[measured] r13 在提交 512 KiB 后收到 BHI 状态 3、错误码 0xef128100。CPU 回读与固件一致。根端口新增状态位 0x0B，包含不支持的请求，网卡端为零。r13 没有记录根端口的总线主控位，也无法把错误归因到某一笔读取。

[upstream] [Linux DesignWare][r14-root] 启用根端口转发，并提供[按包类型计数][r14-ras]的接口。[同机型支持包][r14-board]和[设备树][r14-tree]分别记录了板级配置、链路省电及硬件无线开关问题。

[measured] r14 在驱动启动前核对独占链路和隔离映射。根端口缺少总线主控位时才补开，启动失败时检查恢复结果。上下文内存仍提前同步，运行期寄存器延至 READY 才写。保留软件无线开关，跳过错误的硬件输入，限制网卡链路进入 ASPM L1。先匹配实际板号，指定通用型号匹配失败时才尝试 3378 记录。现有文件内的参考记录为 88,872 字节，摘要与上游一致。

[measured] 46 项 M5 和 41 项 M6 测试通过，15 份历史启动摘要一致。两条模拟加载路径进入运行态，三种注入故障均被识别。QEMU 从 USB 启动到 EL2 交接前，成功回读 FAT 日志。临时副本通过更新中断、回退和旧日志保留检查。

[inferred] 关机后用[报告工具][r14-log]对照 forwarding、milestones、aer、traffic、eventq 和 boarddata。仅在确认[计数能力][r14-trace]后解读数据。计数包含采样窗口内的其他事务。缺失计数、队列溢出或无法读取队列时，故障归因保持未知。

[r14-root]: https://github.com/torvalds/linux/blob/v7.3/drivers/pci/controller/dwc/pcie-designware-host.c#L1143-L1147
[r14-ras]: https://github.com/torvalds/linux/blob/v7.3/drivers/pci/controller/dwc/pcie-designware-debugfs.c#L208-L226
[r14-board]: https://github.com/omacom/omarchy-pkgs/blob/f3c8595a41062a67f6a9e1df1b4928bff9f721bf/pkgbuilds/microsoft-surface-pro-12th-edition-support/README.package.md#L9-L20
[r14-tree]: https://github.com/birkskyum/arewearmyet/blob/eb029a809b28045293e084e2befa51b7edb4f383/device-trees/microsoft-surface-pro-12th-edition/mahua-microsoft-surface-pro-12th-edition.dts#L689-L719
[r14-trace]: ../../tools/surface-m6/WifiTrace.h
[r14-log]: ../../tools/surface-m6/report.py

## M6.6 · Tablet r13 的 Wi-Fi 首段传输

[measured] r12 的第 4 组 EFI 与内核快照和桌面日志匹配。独立映射切换成功，驱动提交了 512 KiB 首段。网卡在 BHI 应答时报告状态 3、错误码 `0xef128100`。内层返回 `-5`，外层返回 `-110`，没有 BHIe 提交或硬件扫描。三份固件文件校验通过，原流表恢复成功。

[upstream] [Linux MHI](https://codebrowser.dev/linux/linux/drivers/bus/mhi/host/boot.c.html#292) 将状态 3 归为传输错误。[UniXNU 的另一款平板](https://unixnu.com/devices/gts7xlwifi)报告过通过缓存维护消除同一错误码的案例。[inferred] Surface 的具体原因仍未确认。

[measured] r13 优先复用验证通过的已有映射。[独立 Stage 2](../../tools/surface-m6/WifiPrivate.h) 让设备地址与预留的低地址内存一致，仍只映射数据区。首个 2 MiB 控制区保持隔离。[传输检查](../../tools/surface-m6/WifiMhi.h)同步三组 MHI 上下文，写回并使缓存失效后重新比对固件和向量，核对首段地址与长度寄存器后才通知网卡。

[measured] 46 项 M5 和 39 项 M6 测试通过。独立页表遍历验证了 95 种内存位置与容量组合。两条模拟加载路径都进入运行态，三种注入故障均被识别。14 次历史启动的解析结果一致。QEMU 到达 EL2 交接前，T5 的 5 个启动文件通过只读回读。实机扫描与联网待验证。

用默认桌面入口测试。查看 `report.py` 的 `delivery`。当 `contexts=7`、`reread=1` 或 `3`、`txmatch=7` 时，三组上下文已同步、首段通过 CPU 回读、地址和长度寄存器相符。另查 `download.bhi`、`download.bhie`、`network` 确认设备应答和实际联网。`evtalias=0` 表示无法确定事件队列是否变化。

## M6.6 · Tablet r12 的 Wi-Fi 固件启动

[measured] r11 实机的 EFI、内核和桌面日志来自同一次启动。其余 2,047 个目录项共用 Wi-Fi 所在的二级流表。驱动切换到独立副本，映射 63 个 2 MiB 块，随后恢复原表。未再出现 `Alias`。ath12k 初始化返回 `-110`，未记录 BHIe 提交或硬件扫描。旧记录无法判断网卡是否收到 BHI 首段。

[measured] [r12 启动检查](../../tools/surface-m6/WifiMhi.h)在原有 200 毫秒等待后复核复位和引导状态，最多再轮询 500 毫秒。驱动检查上下文初始化结果，把 MHI 可用地址限定在 DMA 数据区。提交前逐段比对固件并写回缓存，保留开头 2 MiB 控制区。[独立构建的 MHI 组件](../../tools/stage5-wifi/surface_mhi.py)在恢复映射前记录首个错误。

[measured] 46 项 M5、38 项 M6 主机测试通过，13 次历史启动的解析结果一致。实机固件离线校验覆盖 512 KiB 首段及整包 12 段。模拟网卡用两种加载路径均进入运行态。注入首段拒绝、整包拒绝、首段超时后，外层均返回 `-110`，内层分别记录 `bhi-reply/-5`、`bhie-reply/-5`、`bhi-reply/-110`。QEMU 写入测试 FAT 日志并到达 EL2 交接前。T5 更新了 5 个启动文件，只读回读确认 GPT、旧日志和 4 组回退文件未变。

[inferred] r11 的首个故障点仍未确认。r12 实机启动后打开 Wi-Fi，看到热点时试连，随后正常关机。用 `report.py` 检查 `preflight`、`startup.first_error`、`download` 和 `network`，分别确认映射、首次失败、固件应答和联网情况。

## M6.6 · Tablet r11 的 Wi-Fi 流表共享与对齐

[measured] r10 实机在第一次检查流表时返回 `Alias`，未修改流表，未提交同步命令。旧日志缺少触发冲突的目录项和地址范围，无法确认实机属于哪一种情况。

[upstream] [Arm SMMUv3 §5.1][r11-l1] 规定二级流表按自身大小对齐。硬件忽略指针中落在表内的低位。[§4.3.2][r11-range] 定义了按范围使流表缓存失效的命令。

[measured] [r11 驱动][r10-domain]按硬件使用的基址检查范围，保留原始描述符供复核和恢复。若其他目录项也引用 Wi-Fi 所在的表，驱动会在设备无法访问的控制区复制 16 KiB，复核其余 255 项，再[切换 Wi-Fi 所在的一级目录项][r11-switch]。原表保持只读。目录、队列、DMA 池发生真实重叠，或复核发现其他项变化时，驱动停止启用 DMA。

[measured] 46 项 M5 和 37 项 M6 主机测试通过。用 r10 实机记录搭配模拟目录、内存和队列，基准、共享和低位偏移三种场景均通过安装与恢复，另五种危险情况均在提交命令前被拦截。QEMU 将日志写入测试 FAT 卷并到达 EL2 交接前。r11 实机结果见上节。

实测时用默认桌面入口。运行 `report.py` 查看 `aliases` 下的 `result`、`l1`、`l2`、`rounded`、`shared` 和 `moved`。`wifi_private_leaf` 仅说明独立副本切换成功。另查 `transfer` 和 `network` 确认固件传输、扫描与联网。

[r11-l1]: https://documentation-service.arm.com/static/63d7a2d5e4378a55c5e045b9#page=206
[r11-range]: https://documentation-service.arm.com/static/63d7a2d5e4378a55c5e045b9#page=168
[r11-switch]: ../../tools/surface-m6/WifiSmmu.h

## M6.6 · Tablet r10 的 Wi-Fi DMA 交接

[measured] r9 的 FAT 与内核记录属于同一次启动。EFI 早期采样时目标流表的一级项为空。在发布 Wi-Fi 就绪通知之前，内核已读到仅启用 Stage 2 的有效表项。根表属于保留内存，19 次后续采样中固件传输和硬件扫描均为零。两帧记录无法确认具体写入者。

[measured] r10 保留一个桌面入口。[交接采样][r10-edge]在每次退出启动服务前后记录目标流表状态和队列位置，最多三轮。此时只暂存到已分配的内存，进入内核后写入原来的双阶段日志。运行 `probe.py` 查看 `exit_samples`、原始固件修订号和 IORT 结果。原有 FAT 记录保留。

[upstream] [Arm SMMUv3][r8-arm] 定义了表项更新和翻译缓存失效的顺序。[Linux 的常规流程][r10-linux]在控制器级别初始化流表和队列。

[measured] 本机型的[驱动][r10-domain]先验证已有映射覆盖全部数据页。如果根表位于已识别的固件保留区，或在可读的表中找不到可用窗口，驱动才评估独立的 Stage 2 域。切换要求同一启动的交接证据、唯一设备路由、无冲突的保留内存声明、停止总线主控、可写的普通控制内存和两次空闲 VMID 检查。只更新 Wi-Fi 流表项，首 2 MiB 保持在设备映射之外。驱动不读取保留页表，不重置共享控制器。同步失败会保持 DMA 关闭。只有在队列和流表状态仍可信时才尝试恢复。

[measured] 46 项 M5 和 37 项 M6 主机测试通过。用 r9 的实机表项配合模拟的交接记录和队列，验证了 126 MiB 数据窗口和原表项恢复。QEMU 的 USB 测试到达 EL2 交接前并成功写入测试 FAT 日志。实机映射、扫描、联网和启动耗时尚待验证。

实机测试时按默认项进入桌面，打开 Wi-Fi，等待网络列表刷新。若列表出现，尝试连接已知网络，随后正常关机。查看 `report.py` 的 `wifi_stage2_reused`、`wifi_private_stage2`、`cmdq`、`binding`、`transfer` 和 `network`，分别确认映射选择、队列、固件传输、扫描与连接结果。

[r10-edge]: ../../tools/surface-m6/WifiHandoff.h
[r10-domain]: ../../tools/surface-m6/WifiPrivate.h
[r10-linux]: https://github.com/torvalds/linux/blob/v7.3/drivers/iommu/arm/arm-smmu-v3/arm-smmu-v3.c#L5581-L5604

## M6.6 · Tablet r9 双阶段 Wi-Fi 诊断

[measured] r8 的 18 次实机采样均读到 Stage 2 STE，根页表访问在本地内存类型检查处停止。`kind=0 rejected=8` 表示 EFI 保留内存，未实际读取根页表。映射是否连续、设备读写权限以及固件交接前后是否变化仍待确认。

[measured] r9 保留单一桌面入口。[EFI 采集器][r9-efi]记录已校验的 MCFG、IORT 路由和 PCIe 配置。网卡配置头取自原有初始化前，SMMU 快照在原有 BAR 检查恢复命令字、尝试预留内存后采集。[内核采集器][r9-kernel]在 SAM 工作线程发布 Wi-Fi 就绪通知前复测。[两阶段共用的探针][r9-path]记录 CPU 状态、桥窗口、SMMU 能力与错误、流表和目标 STE。只检查已验证格式的页表及本次 DMA 预留区，跳过前 2 MiB。每阶段页表检查预算 20 ms，固件调用和磁盘 I/O 另计。保留内存只记录描述符和可取得的 CPU 翻译信息，不读取其内容。探针不发起 DMA 或地址转换命令。原有 Wi-Fi 驱动仍独立检查映射。

[measured] [EFI 日志][r9-file]仅使用已验证的 USB 启动卷第 4 分区上的 `SURFLOG/M66.BIN`。在外置 ESP 离线部署时预置 [probe.py][r9-reader] 的 `EMPTY` 模板，共 17 KiB。第一个块为标记，余下 16 个 1 KiB 块循环使用。缺少文件、介质只读或回读失败时继续启动。内核在 Data 的 `private/var/log/surface-m66-NN.bin` 保存 EFI 副本和内核记录，权限为 0600。摘要见原日志的 `capture` 行，`saved=0` 表示写入成功。下方命令按会话与 CRC 匹配，支持只提供一侧。`--raw` 含物理地址，仅供本地分析。

[measured] 81 项主机测试通过。QEMU 从模拟 USB FAT32 启动到 EL2 交接点，最终一次 EFI 采集 49 µs，文件操作 1,401 µs，校验通过。模拟机没有 Surface 网卡。[inference] 实机耗时及两阶段可读范围待测。默认启动到桌面后等约 1 分钟，正常关机再取盘。

```sh
python3 -B tools/surface-m6/probe.py --fat "$ESP" --data "$DATA"
python3 -B tools/surface-m6/report.py "$DATA"
```

[r9-efi]: ../../tools/surface-m6/ProbeEfi.h
[r9-kernel]: ../../tools/surface-m6/ProbeKernel.h
[r9-path]: ../../tools/surface-m6/ProbePath.h
[r9-file]: ../../tools/surface-m6/ProbeFile.h
[r9-reader]: ../../tools/surface-m6/probe.py

## M6.5 · Tablet r8 Wi-Fi 映射复用

[measured] r7 实机预留 128 MiB，一级流表和命令队列权限检查通过。此后 16 次采样均为 `step=5 prior=13 fault=0x105`，硬件扫描为 0 次。旧日志没有记录页表内容。

[upstream] 按 [Arm SMMUv3 规范 §5.2][r8-arm]，低四位 13 表示有效且仅启用 Stage 2。是否为 1:1 映射取决于具体页表。

[measured] r8 的[页表检查][r8-walk]只读访问 Wi-Fi 现有的 Stage 2 映射。先验证物理地址，再在 4 GiB 以下查找以 2 MiB 对齐的连续替代地址。预留区首 2 MiB 留给 CPU。驱动检查其余所有缓冲区的地址、权限和内存属性，在启用总线主控前再次核对。复用路径不修改流表或命令队列。无法证明现有 Stage 2 映射可用时，保持网卡 DMA 关闭。

[measured] `stage2.method` 为 0、1、2 时分别表示未选中、原址和替代地址。`direct` 和 `error` 分别说明原址检查和最终选择的结果。`walk` 记录覆盖量、复核次数、空洞和权限拒绝。`wlan`、`transfer`、`network` 分别记录启动进度、固件传输和扫描连接状态。新字段不包含地址或网络名称。

[measured] 46 项 M5、32 项 M6 主机测试通过。使用 r7 的表布局和模拟页表覆盖 4、16、64 KiB 页，以及启动途中映射变化。9 份旧日志解析结果一致。QEMU 到达 EFI 交接点并拒绝旧内核。实机映射、扫描和联网待验证。T5 的 5 个启动文件已只读复核。主备 GPT、4 套回退包、蓝牙组件和 Data 保持不变。

[inference] 默认启动后，在系统设置打开 Wi-Fi，尝试加入已知网络并加载网页。等待 20 秒再正常关机，便于日志写入。

[r8-walk]: ../../tools/surface-m6/WifiStage2.h
[r8-arm]: https://documentation-service.arm.com/static/63d7a2d5e4378a55c5e045b9#page=180

## M6.5 · Tablet r7 Wi-Fi

[measured] r6 实机首次预留 128 MiB 成功，三个固件文件通过校验。28 次采样均在一级流表检查处停止，记录为 `step=2 cause=5 rejected=4`。系统设置发起 4 次扫描，网卡实际扫描 0 次。蓝牙应用发现 29 个不同的低功耗设备，其中 18 个标记可连接。没有连接或配对请求，r7 沿用 r6 蓝牙组件。

[inference] 按实测的两级表参数（宽度 19、拆分 8），一级表为 16 KiB。旧日志无法区分区间边界、保护属性和内存类型，尚不能确定哪项导致拒绝。

[measured] [启动程序][r6-loader]细分属性不一致的内存区间，逐页查询访问和缓存模式，在每次退出启动服务前核对最终内存表。[驱动][r5-dma]只读检查已有目录，对命令队列和需要修改的表项单独核对写权限。内存存在空洞、类型改变或权限无法确认时停用 DMA。`ranges` 记录两份内存表的区间数量和页面统计，`access` 分别记录一级表和命令队列的内存类型、权限及拒绝原因，不记录地址。

[measured] 46 项 M5、31 项 M6 主机测试通过。使用实机表参数的模型通过读表、同步、回退及拒绝写入测试。8 份旧日志的解析结果不变。QEMU 到达 EFI 交接点并拒绝旧内核。实机扫描和联网待验证。T5 的 5 个启动文件已更新并只读复核。主备 GPT、4 套回退包和蓝牙组件保持不变，Data 卷仅以只读方式挂载。

[inference] 保持默认启动项，进入桌面后打开系统设置的 Wi-Fi 页面，尝试加入已知网络并加载网页。无论是否成功，等 20 秒再正常关机。

[upstream] 参考 [UEFI 内存属性协议][r7-attr]、[Arm PAR_EL1][r7-par] 和 [SMMUv3][r5-arm]。

[r7-attr]: https://uefi.org/sites/default/files/resources/UEFI_Spec_2_10_A_Aug8.pdf#page=2034
[r7-par]: https://support.arm.com/documentation/111107/2026-12/AArch64-Registers/PAR-EL1--Physical-Address-Register?lang=en

## M6.5 · Tablet r6 无线设备联测

[measured] r5 实机识别出 WCN7850。内核收到的 DMA 内存从 r4 的 128 MiB 降到 0 MiB，未进入 SMMU 映射。系统设置发起 10 次扫描，全部在硬件扫描前失败。蓝牙收到 1,750 条低功耗广播报告，982 条标记可连接，135 条含名称。计数可能重叠和重复。经典蓝牙完成 4 轮查询，设备结果为 0。未发起连接或配对。r5 日志无法区分内存申请失败和内存表校验失败。

[measured] [r6 启动程序][r6-loader]在已预留的空间内读取内存表，检查可写的数据区间，交接前清空临时副本。[驱动][r5-dma]检查表项归属，选取未占用的地址空间标识符并回读页表。首 2 MiB 仅供 CPU 使用，无法验证映射时保持 DMA 关闭。[日志工具][r5-reader]分别记录内存预留 `reserve`、交接和页表校验 `domain`、同步与回退 `smmu`、固件传输缓冲区 `transfer` 和网络活动 `network`。

[measured] r6 的 [Surface Bluetooth][r5-app]在登录桌面后自动打开，先查询经典蓝牙，再不限服务类型地搜索低功耗设备，合并后续收到的名称和可连接标志。选中设备并点击按钮后才会请求经典配对或低功耗连接。低功耗连接后只尝试读取标准设备信息或电量，安全提示由 macOS 管理。建立连接不能单独证明配对成功。关闭应用即停止应用搜索。`btair` 和 `btsecurity` 分别统计发现和配对事件。`report.py --picker <Data>` 读取有大小上限的数字日志，找不到时回查统一日志。应用不记录设备名、地址、PIN 或密钥。

[measured] 46 项 M5 和 30 项 M6 主机测试通过，覆盖 14 个预留场景、25 种 SMMU 异常及蓝牙事件解析。重放 7 份历史日志，结果一致。QEMU 到达 EFI 交接点并拒绝旧内核。应用签名、离线界面和副本中断回退验证通过。联网和配对待实机验证。T5 的 5 个启动文件、签名应用和登录项已只读复核，主备 GPT 和 4 套回退包均保留。

**一次启动 [inference]** 保持默认启动项。让已知设备进入配对模式，允许蓝牙访问，等待搜索窗口运行最多 50 秒，尝试配对或连接。再到系统设置尝试加入熟悉的 Wi-Fi。最后等 20 秒再正常关机。

[upstream] 参考 [UEFI 内存描述符][r6-map]、[Arm 地址转换检查][r6-at]、[SMMUv3][r5-arm]、[Core Bluetooth][r6-cb] 和[经典蓝牙配对接口][r5-pair]。

[r6-loader]: ../../tools/surface-m6/WifiReserve.h
[r6-map]: https://uefi.org/specs/UEFI/2.10/07_Services_Boot_Services.html
[r6-at]: https://support.arm.com/documentation/111107/2026-03/AArch64-Instructions/AT-S1E2W--Address-Translate-Stage-1-EL2-Write
[r6-cb]: https://developer.apple.com/documentation/corebluetooth/cbcentralmanager

## M6.5 · Tablet r5 无线设备联测

[measured] 2026-12-25，r4 的 725 条现场记录中，Wi-Fi 连续 28 次停在 SMMU 地址转换检查。设置页 4 次搜索均返回错误，硬件扫描次数为 0。蓝牙服务在重启后进入 PoweredOn，系统记录 2,049 次低功耗广播事件。设置页打开期间完成 4 轮经典蓝牙搜索，未见进入配对流程的记录。该期间未出现添加过滤规则失败，无法据此认定空列表的原因。

[measured] r5 在同一套 26C60 双口桌面中加入 [Wi-Fi 专用映射][r5-dma]。只接管 ACPI 已核对的 PCI4 网卡流。检查总线主控、表项归属、内存范围和命令队列，保留全局 SMMU 配置。单独保留 2 MiB 存放控制结构，其余空间按块映射。无法确认同步时停止启动网卡。补齐轮询时的网络事件处理。

[measured] [蓝牙适配][r5-bt]扩大主动扫描的监听窗口，补全事件掩码，在需要时把扩展报告中的完整传统广播转交给旧版接口。配对确认由用户完成。新增前台应用 [Surface Bluetooth][r5-app]，打开时并行查询经典蓝牙和低功耗设备。经典设备可以发起配对，低功耗设备可以请求连接。仅广播的设备不可连接。低功耗连接成功不代表已经配对。

[measured] 108 个内核集合成员，46 项 M5 和 27 项 M6 主机测试通过。覆盖 22 种 SMMU 异常、H4 分帧、配对拒绝与加密事件。6 份历史日志重放一致。QEMU 到达 EFI 交接点并拒绝旧内核。应用签名、离线界面检查和副本中断回退通过。备份主备 GPT、完整 EFI 和服务配置后，T5 的 5 个启动文件与新应用已只读复核。原有 10 个无线文件、服务开关、GPT 及 4 套回退包不变。联网和配对待实机验证。自动旋转待实现。

**一次启动 [inference]** 默认启动 `USB + Tablet r5`，进桌面等 1 分钟。试搜 Wi-Fi 并加入熟悉的网络。让已知的耳机或鼠标进入配对模式，在系统设置中搜索并尝试配对。如果列表仍为空，关闭设置页，打开“应用程序”中的 Surface Bluetooth，允许蓝牙访问并等待 25 秒。只选择自己认识的设备。最后等 20 秒再正常关机。

[measured] [读取工具][r5-reader]支持 512 KiB 的 r5 日志。看 `smmu` 的阶段、同步和回退，`network` 的扫描和认证客户端，`btscan` 的可连接广播及名称计数，`btpair` 的连接、认证和加密事件。`--picker` 从统一日志单独汇总应用计数，排除设备名、地址和配对码。用 [构建脚本][r5-build]在 Mac 上生成应用。

[upstream] 采用 [Arm SMMUv3 规范][r5-arm]第 4–6 章、[蓝牙 HCI 规范][r5-hci]及 Apple 的[设备查询][r5-inquiry]和[配对接口][r5-pair]。

[r5-dma]: ../../tools/surface-m6/WifiSmmu.h
[r5-bt]: ../../tools/surface-m6/BluetoothDiscovery.h
[r5-app]: ../../tools/surface-m6/SurfaceBluetooth.m
[r5-reader]: ../../tools/surface-m6/report.py
[r5-build]: ../../tools/surface-m6/build-bluetooth-app.sh
[r5-arm]: https://documentation-service.arm.com/static/66c5c097882fec713ef4a8ff
[r5-hci]: https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core_v7.0/out/en/host-controller-interface/host-controller-interface--hci--functional-specification.html
[r5-inquiry]: https://developer.apple.com/documentation/iobluetooth/iobluetoothdeviceinquiry
[r5-pair]: https://developer.apple.com/documentation/iobluetooth/iobluetoothdevicepair

## M6.5 · Tablet r4 蓝牙和 Wi-Fi 联测

[measured] 2026-12-25，r3 实机收到 38 次蓝牙低功耗广播，发布了 `/dev/cu.BLTH`，系统打开次数为 0。Data 上的启动配置禁用了 `com.apple.bluetoothd`，也没有安装适配的 BlueTool。Wi-Fi 通过 64 位 ECAM 识别到 WCN7850，链路为 PCIe Gen3 ×2。EFI 只记录了配置头，未确认 MHI。

[measured] r4 在同一个 26C60 双口桌面中启用系统蓝牙守护进程，安装 [BlueTool 服务](../../tools/stage5-bt/x1e-bluetool.c)并补齐蓝牙设备树节点。[Wi-Fi 驱动](../../tools/surface-m6/WifiBoard.h)重新核对 EFI 分配的地址、MHI、3 个固件文件和 DMA 内存。SMMU 正在转换地址、拒绝直通或状态不确定时停止初始化。驱动就绪后才启动认证客户端，不预置任何网络或密码。**自动旋转待实现**，保留手动旋转。

[measured] 108 个内核集合成员，46 项 M5 和 24 项 M6 主机测试通过。QEMU 通过无目标硬件的 EFI 交接检查并拒绝旧内核。副本中断后成功回退。备份主备 GPT、完整 EFI 和原启动服务配置后，T5 的 5 个启动文件、Data 的 10 个无线文件和 4 个服务开关通过只读复核。两份 GPT 和 4 套回退包保持不变。无线文件独立重建后逐字节一致。尚未实测配对或联网。

**一次启动 [inference]** 让 `USB + Tablet r4` 自动启动，进桌面等 1 分钟。打开蓝牙设置，让附近设备进入配对模式，尝试配对。打开 Wi-Fi 设置，查看列表并尝试加入熟悉的网络。等 20 秒后正常关机。无需拍照或测试旋转。

[推断方法][r4-report] [inference] 依次看 `btos` 的服务监听与脚本结果、`transport` 的打开与双向收发、`wlan.step` 和 `dma_gate` 的初始化进度、`network` 的扫描与连接状态。看到广播或热点仍需单独验证配对和网络访问。

[measured] [构建工具][r4-build]使用 `--wpa-objects` 指定独立编译的 `out/wpa-macos`，用 `--firmware` 指定本地 [WCN7850 hw2.0 文件][r4-fw]和许可声明，用 `--output` 指定新目录。[安装模块][r4-data]校验文件并备份原配置。独立构建的 [Ath12kWifi][r4-ath] 版本由 `collection.py` 锁定。厂商文件与编译产物留在本地。

[r4-report]: ../../tools/surface-m6/report.py
[r4-build]: ../../tools/surface-m6/build-services.py
[r4-data]: ../../tools/surface-m6/services.py
[r4-fw]: https://gitlab.com/kernel-firmware/linux-firmware/-/tree/main/ath12k/WCN7850/hw2.0
[r4-ath]: https://unixnu.com/drivers/ath12k-wifi

## M6.2–6.5 · Tablet r3 单次启动测试

[measured] 2026-12-25，r2 实机反馈触控和亮度可用。T5 上同一次启动的 543 条记录包含 132 份触控报告、9 次按下和 9 次抬起，触控错误为 0。4 次亮度请求全部读回成功，读到 9 路温度。EFI 识别到 WCN7850，内核停在 PCIe 根端口。蓝牙标准 HCI 查询有回复，板号为空。36 次查找未发现内置加速度计。ADSP 共享目录有 GLINK 描述符和发送队列，缺少接收队列。

[measured] r3 沿用 26C60 双口桌面，共 107 个内核集合成员。46 项 M5 与 20 项 M6 主机测试通过，覆盖 64 位地址、错误恢复、被动扫描和方向报告。QEMU 在无目标硬件时到达 EFI 交接点，并拒绝 r2 内核。副本模拟中断后成功恢复。T5 已备份完整 EFI 和主备 GPT，更新 5 个启动文件后只读复核通过。GPT 与 4 套回退包保持不变。未写系统或 Data 卷。

| r3 路径 [measured] | 看哪些日志 [inference] |
| --- | --- |
| Wi-Fi 按 EFI 分配的 BAR 检查 MHI/BHI 启动状态。仅对符合条件且未开总线主控的设备临时启用内存访问并恢复。交接后核对控制器地址和 ACPI，分别支持 64 位 ECAM 和低地址 CFG0。 | `wcn.phase`、`mem_restore`、`bridge.stop`、`wifi_after_handoff`、`wifi_same_bar`。未开启 DMA、加载网卡固件或接入网络。 |
| 蓝牙沿用已运行的控制器，校验 HCI 能力和本机地址后进行 1.5 秒被动接收。标准复位成功后交给 H4 和仅限 root 的 `/dev/cu.BLTH`。不写厂商固件，不记录设备地址、名称或报文。 | `receive.phase` 定位扫描步骤。`bt_receive` 表示收到广播，`bt_host_open`、`bt_host_io` 分别表示系统打开和双向通信。配对仍待验证。 |
| 自动旋转识别内置 HID 组合设备中的直接方向、重力向量和三轴加速度。稳定 5 次且手指离屏才请求转向。仅查看 ADSP 保留区和队列元数据。 | `queues`、`sources.source`、`motion.samples`、`auto_turn` 区分回传队列、传感器、读数和显示结果。未启动完整 ADSP 固件。缺少数据源时不会自动旋转。 |

[upstream] 对照 [Glymur 资源][soc]、[高通 PCIe 寄存器][parf]、[蓝牙 HCI][hci-spec]和 [HID 传感器用法][hid-spec]。沿用[国光项目][yoga]的 BSD H4 和串口设备代码。

**一次实测 [inference]** 让唯一的 `USB + Tablet r3` 自动启动。进桌面等 1 分钟，打开蓝牙设置观察 30 秒。竖起平板，手指离开屏幕，左右各转 90°，每次停 5 秒，转回后试拖窗和亮度。此轮先不要长按左上角，以免和手动旋转混淆。等 20 秒后关机。无线检查自动记录，不用输入网络密码或拍照。

## M6.2–6.5 · Tablet r2 实机测试包

[measured] 2026-12-25，r1 的 340 条记录全部可读。温度 9 路共 99 个读数。触屏复位后读到 1468 字节描述符，连续 25 次快照停在布局解析，未发布指针。27 次面板快照均为 1188/4095，写入 0 次。WindowServer 读到对应的亮度值 18543，同时把屏幕识别为 `external-0`。EFI 发现网卡，内核在电源检查停止。蓝牙能读版本，板号无效。ADSP 目录只有 GLINK 描述与发送项。

[measured] r2 保留双口 USB 和电池功能。107 个内核集合成员、46 项 M5 和 19 项 M6 主机测试通过。用 r1 的坐标偏移、范围和输入长度构造 3 种描述，旧解析器接受 1 种，新版接受 3 种。未取得实机原始描述符。QEMU 自动到达 EFI 交接点并拒绝旧内核。副本回退演练通过。备份完整 EFI 和主备 GPT 后，T5 更新了 5 个启动文件。只读复核通过，GPT、系统、Data 和 4 套回退包保留。

| r2 改动 [measured] | 待实机核对 [inference] |
| --- | --- |
| 触屏支持用法范围、长字段和二值按下标志。缺少按下标志时，只接受同一报告的触点数。 | 查看 `finger.reason`、出错位置和 `hid` 长度统计。确认按下、抬起和四角响应。 |
| 通过面板检查后标为内屏，启动显示时发布背光控制。支持右边缘滑动。 | `backlight` 区分手势、系统请求和失败次数。`panel.writes` 只统计成功读回的写入。 |
| 重新检查 ADSP 两端的目录，轮询内置 HID 三轴加速度计。方向稳定 5 次再请求旋转。 | 上次未发现完整的传感器通路。若 `motion.step` 为 `no-accelerometer`，仅手动旋转可测。未启动 ADSP 固件。 |
| 依据 [X2 PCIe4 电源状态][gdsc]复查时钟、配置窗口与链路。蓝牙在板号无效但允许继续发命令时查询标准 HCI 版本、功能和缓冲区。 | 比较 EFI 与内核读数。核对 `pcie`、`edl` 和 `hci`。本版不提供 Wi-Fi 联网或蓝牙配对。 |

**一次启动 [inference]** 默认启动 `USB + Tablet r2`。进桌面等 1 分钟，依次测试四角、拖窗、系统亮度和最右边缘中段上下滑。竖起设备，左右各转 90°，每个方向停 3 秒。最后长按物理左上角 4 秒松手，单独检查手动旋转。等 20 秒后正常关机，无线自动记录。

## M6.2–6.5 · r1 · 单一桌面测试版

[measured] 2026-12-25，26C60 只提供一个 `USB + Tablet` 启动项，默认等待 10 秒。保留双口 USB 和 M6.1 电源驱动。107 个内核集合成员通过构建检查，主机通过 46 项 M5 与 18 项 M6 测试。QEMU 在缺少对应硬件时自动到达 EFI 交接点，拒绝旧内核集合。副本上的中断恢复及更新后校验均通过。以下新增功能仍待实机测试。

| 项目 | 本版已实现 [measured] | 实机判据和限制 [inference] |
| --- | --- | --- |
| M6.2 温度 | 读取 [SAM 温度通道][temps]掩码，每轮最多查询两个通道。按通道发布十分之一摄氏度数值，日志保留原始值与错误。 | 查看 `thermal.readings`。不把通道号当成 CPU 或电池标签。 |
| M6.3 亮度 | 读取 DP3 AUX 时钟、面板能力、模式和位宽。仅在现有 [DPCD][dpcd] 模式支持时接受亮度请求，写后读回。 | 观察屏幕变化并核对 `brightness_readback`。无滑块时保留 `panel` 和 `dpcd`，不切换面板模式。 |
| M6.4 触控与旋转 | I²C9 按描述符解析单指，支持点击、拖动及手动旋转。供电时序须匹配该机型 ACPI。记录布局与计数，省略触点坐标。 | 核对四角、按下、抬起和 `manual_turn`。竖屏居中留黑边，重启回横屏。`sensor` 仅检查保留内存中的 ADSP 通信目录，自动旋转尚未接通。 |
| M6.5 无线 | 核对 PCIe4 路由和设备，蓝牙仅在已供电且串口空闲时查询版本与板号。 | `wifi_endpoint` 和 `bt_controller` 仅证明可见或有回复。尚未启用 Wi-Fi 联网、蓝牙配对或固件加载。 |

**一次启动操作 [inference]** 保留 T5 和键鼠拓展坞原接法。进桌面等约 1 分钟，若有亮度滑块，稍微调低再调回。距四角边缘约一指宽各点一次，拖动窗口。按住屏幕物理左上角最靠边处约 4 秒后松手，观察旋转和触点位置。每次旋转 90°。无响应也继续等 20 秒再正常关机。温度与无线自动记录，无需拍照、配对或切换版本。

[upstream] [国光项目][yoga]提供 I²C、HID、背光和 AUX 实现。[linux-surface][lsam]、[Glymur][soc]、[同机型设备树][touch]及 [ACPI 样本][acpi-sample]用于核对协议、地址和上电顺序。[Surface Pro 专用的 ADSP 配置][model-dsp]与 Laptop 分开。Linux 和 Windows 资料只作规格参考。

[measured] 本地用[微软 26.091.14453.0 包][msi]和[机型文件清单][model-fw]核对了 5 个 ADSP 文件，记录了 8 个无线文件的校验值。以下可选命令检查本地已提取的文件目录。仅当该次启动的 ROM 和板号均匹配时才给出蓝牙候选文件。厂商文件不进入仓库和启动包。

```sh
python3 -B tools/surface-m6/firmware.py "$EXTRACTED"
python3 -B tools/surface-m6/report.py "$DATA" --firmware "$EXTRACTED"
```

## M6.1 · 26C60 双口桌面版

[measured] 2026-12-24，新增独立的 [SurfaceSAM 驱动][driver]，保留 M5 双口 USB 和显示驱动。107 个内核集合成员通过构建检查。未启用全量 USB 跟踪。46 项 M5 和 13 项 M6 主机测试通过。合成 ACPI、模拟 UART 和 SAM 回复覆盖了资源冲突、超时、坏帧、无效容量和电源切换。QEMU 验证了没有 SAM 时的 EFI 交接，并拒绝了旧内核集合。T5 写入前备份了主备 GPT 与完整 EFI，更新后只读复核通过，GPT 未变。

[measured] 首次实机启动在 Data 卷留下了 8 组诊断记录。每组都是 `acpi=1eb stage=0 tx=0 rx=0`，串口参数检查未通过，尚未发送 SAM 命令。旧版没有记录原始波特率。

[measured] 在 Mac 上用[同机型另一版固件的 ACPI 表][acpi-sample]回放，旧检查返回 `0x1eb`，r2 返回 `0x1df`。该样本的 UR23 波特率初值为 0，`SUBR` 和 `_INI` 两个分支都指向 4,000,000，格式为 8N1、RTS/CTS。分别改动速率、字段偏移、分支常量、钩子名称或赋值目标，五个反例均被拒绝。

[inference] 本机可能使用相同模板。r2 在访问串口前记录 `uart`，包含原始速率、`SUBR`、选定速率、来源、格式标志、校验方式、控制线、收发缓冲区大小、描述符版本和拒绝原因。仅当确认 `SBUF`、`BAUD` 的位置、`SUBR`、`_INI` 和 `_CRS` 一致时才接受初值 0。报告中的 `effective` 是选定速率。实际时钟和 SAM 回复细节需要另行核对。

[measured] r2 启动菜单带有 `SAM UART`。写入前在副本上模拟中断，上一版恢复校验通过。T5 更新后重新只读挂载，核对了全部启动文件、四套保留的启动包和主备 GPT。系统和 Data 卷未写入。

[upstream] [串口与时钟][soc]、[GCC][gcc]、[引脚][tlmm]、[电池][pack]和[电源适配器][ac]仅作硬件与协议规格参考。

[inference] [EFI 检查][gates]识别静态 AML 资源，不执行 AML。只在确认 SAM、UR23、串口窗口和 4 Mbaud 8N1 后尝试 [GENI UART][geni]。驱动会设置所需的时钟、引脚和 FIFO，轮询收发，不启用 DMA。只读范围指 [SAM 命令][frames]，仅查询版本、主电池是否存在、容量、状态与外接电源。握手、确认和重试均有限制。连续三轮采样失败后撤下过期读数。

**一次启动验收 [inference]** 保持 T5 与键鼠拓展坞原位，接电启动，进入桌面约 1 分钟后只断开充电线 30 秒，再接回至少 30 秒。没有独立供电线时保留现有接法，先验主电池。正常关机后取回 T5。无需输入命令或拍照。

[measured] [独立日志][journal]按启动新建 `private/var/log/surface-m61-NN.log`，最多 64 个文件，每个不超过 64 KiB。只记录数值，拒绝符号链接，不覆盖旧文件。以只读方式挂载 T5 的 Data 卷，在 Mac 上运行下列命令。也可将 [读取工具][reader]的参数换成 Data 下的 `private/var/db/diagnostics`，单独分析统一日志。每次启动独立判断。

```sh
python3 -B tools/surface-m6/report.py "$DATA"
```

[inference] `ac-cycle-recorded` 表示同一启动有可信读数、驱动已发布电源属性并记录了两次相反的供电切换。仍需人工确认菜单显示。满电时接电但没有充电可能正常。遇到 `blocked-*` 先检查 `probe.missing` 和 `probe.step`，遇到 `query-*` 查看命令、收发计数、CRC 与超时。

**本地构建**　沿用 [M5](surface-m5.md) 的 26C60 环境和准备盘，给 `collection.py` 与 `desktop.py` 的存储命令都加上 `--urs1 --sam`，EFI 选择 `X1E_KC_PROFILE=26C60 bash tools/build-unixnu-efi.sh --surface-m6-sam`。使用独立的 `26C60/storage-urs1-sam` 目录。

## 已有证据

- [measured] M0 的 Windows 清单包含 `ACPI\MSHW0084`、无线网卡 `17cb:1107` 和内屏 `SDC423A`。ACPI 摘要没有提供 SAM 的串口资源或触屏的 HID 报告描述符。
- [upstream] [Surface 串行协议][protocol]把 `MSHW0084` 对应到 SAM。[同机型设备树][ec]指向 UART22（ACPI UR23）。[同机型电源说明][power]把主电池与外接电源交给 SAM。另一次 [OLED 测试][oled]读到的是触控设备的电量，无法据此确认主电池状态。
- [measured] 对照[国光 Yoga 源码][yoga] `eaa3489`，下列 5 组[主机测试][tests]涉及的 14 个上游文件与本分支逐字节一致。两边均通过 Clang ASan 和 UBSan 测试。上游新增的 [Wi-Fi 扫描缓存通知][notify]单独通过了原版测试，本分支尚未合入。

```sh
python3 -B -m unittest discover -s tools/surface-m6/tests -v
```

## 最初的复用评估

| 功能 | 原样运行的主机测试 [measured] | 需要适配或核对 [inference] |
| --- | --- | --- |
| 电池与供电 | [电流换算与续航估算][battery] | 通过 SAM 读取主电池和外接电源并发布 [macOS 电源属性][publish]。核对电量单位与估算精度。不使用 Yoga 的 ADSP GLINK 电池通路或固定 7720 mV 假设。 |
| 温度 | 尚无 | 分别确认 SAM 温度通道与 X2 片上温度通道的含义。禁用 Yoga EC 风扇访问和 X1E 的 TSENS 地址表。 |
| 亮度 | 尚无 | 可沿用 [CoreBrightness 接口设计][backlight]。[OLED 走 eDP AUX][panel]，先读取面板能力，再确定亮度范围和写入方式。 |
| 触屏与旋转 | [I²C HID][hid] 描述符、报告长度和异常输入，使用合成数据 | 核对 [I²C9][touch] 和本机描述符，替换 Yoga 的 Goodix 固定格式。先验单点与四角，再验证姿态传感器和旋转后的坐标。 |
| Wi-Fi | 信号质量与[扫描策略][scan] | [WCN7850 / PCIe4][wifi] 与网卡 ID 相符。核对供电、复位、DMA、MSI 和板级固件。GPL 的 ath12k 组件保持独立构建。 |
| 蓝牙 | [H4][h4] 的 BLE 扫描共存逻辑 | 核对 [UART14][bt]、时钟、使能引脚和固件初始化。此串口与 SAM 分开。 |

## M6.1 首轮实机验收 [inference]

1. 从本机 ACPI 核对 SAM 的 UART、速率、流控和中断。先只读查询控制器版本，校验帧、序号、应答和超时。失败时保留 M5 桌面并记录错误。
2. 读取主电池的剩余容量、满充容量、单位、充放电状态及外接电源。要求来源明确、单位一致、满充容量有效。缺失或过期时显示未知，接电和充电分开判断。
3. 同一次启动中记录接电、断电和重新接电的状态变化。只保留脱敏结果，不记录电池序列号，不调整充电或风扇策略。

[yoga]: https://github.com/sqlsec/Snapdragon-Hackintosh/tree/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a/tools/stage1-kc
[notify]: https://github.com/sqlsec/Snapdragon-Hackintosh/commit/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a
[protocol]: https://docs.kernel.org/driver-api/surface_aggregator/ssh.html
[ec]: https://github.com/birkskyum/arewearmyet/blob/a230f00acdb2580cdb8156e41d6235331d20e6b1/device-trees/microsoft-surface-pro-12th-edition/mahua-microsoft-surface-pro-12th-edition.dts#L1234-L1250
[power]: https://github.com/omacom/omarchy-pkgs/blob/a15ffe417bf528911596ee55ed1e1b66a16e5b7f/pkgbuilds/linux-omarchy-aarch64/README.md#L487
[oled]: https://arewearmyet.com/models/microsoft-surface-pro-12th-edition/
[panel]: https://github.com/birkskyum/arewearmyet/blob/a230f00acdb2580cdb8156e41d6235331d20e6b1/device-trees/microsoft-surface-pro-12th-edition/mahua-microsoft-surface-pro-12th-edition.dts#L638-L659
[touch]: https://github.com/birkskyum/arewearmyet/blob/a230f00acdb2580cdb8156e41d6235331d20e6b1/device-trees/microsoft-surface-pro-12th-edition/mahua-microsoft-surface-pro-12th-edition.dts#L535-L560
[wifi]: https://github.com/birkskyum/arewearmyet/blob/a230f00acdb2580cdb8156e41d6235331d20e6b1/device-trees/microsoft-surface-pro-12th-edition/mahua-microsoft-surface-pro-12th-edition.dts#L689-L723
[bt]: https://github.com/birkskyum/arewearmyet/blob/a230f00acdb2580cdb8156e41d6235331d20e6b1/device-trees/microsoft-surface-pro-12th-edition/mahua-microsoft-surface-pro-12th-edition.dts#L276-L315
[tests]: ../../tools/surface-m6/tests/
[battery]: ../../tools/stage1-kc/native-display/X1EBatteryPolicy.h
[publish]: ../../tools/stage1-kc/native-display/X1EBattery.h#L350-L378
[backlight]: ../../tools/stage1-kc/native-display/X1EBacklight.h
[hid]: ../../tools/stage1-kc/native-input/i2c-hid.c
[scan]: ../../tools/stage1-kc/native-wifi/WifiScanPolicy.h
[h4]: ../../tools/stage1-kc/native-bt/X1EBtH4.c
[driver]: ../../tools/surface-m6/SurfaceSAM.cpp
[reader]: ../../tools/surface-m6/report.py
[journal]: ../../tools/surface-m6/Journal.h
[frames]: ../../tools/surface-m6/Sam.h
[gates]: ../../tools/surface-m6/SamAcpi.h
[geni]: ../../tools/surface-m6/Uart.h
[ac]: https://github.com/torvalds/linux/blob/master/drivers/power/supply/surface_charger.c
[pack]: https://github.com/torvalds/linux/blob/master/drivers/power/supply/surface_battery.c
[gcc]: https://github.com/torvalds/linux/blob/master/drivers/clk/qcom/gcc-glymur.c
[soc]: https://github.com/torvalds/linux/blob/master/arch/arm64/boot/dts/qcom/glymur.dtsi
[tlmm]: https://github.com/torvalds/linux/blob/master/drivers/pinctrl/qcom/pinctrl-glymur.c
[acpi-sample]: https://github.com/birkskyum/arewearmyet/blob/fc7b6a4dffb5751ce5d08a81f46acca32b97fee3/acpi/firmware/microsoft-surface-pro-12th-edition/SOURCE.md
[lsam]: https://github.com/linux-surface/surface-aggregator-module
[temps]: https://github.com/torvalds/linux/blob/master/drivers/hwmon/surface_temp.c
[dpcd]: https://github.com/torvalds/linux/blob/master/include/drm/display/drm_dp.h
[model-dsp]: https://github.com/omacom/omarchy-pkgs/blob/master/pkgbuilds/linux-omarchy-dtbs/0022-arm64-dts-qcom-mahua-microsoft-surface-pro-12.patch
[model-fw]: https://github.com/omacom/omarchy-pkgs/blob/master/pkgbuilds/microsoft-surface-pro-12th-edition-firmware/PKGBUILD
[msi]: https://www.microsoft.com/en-us/download/details.aspx?id=108706
[gdsc]: https://github.com/torvalds/linux/blob/master/drivers/clk/qcom/gdsc.c#L56-L78
[parf]: https://github.com/torvalds/linux/blob/master/drivers/pci/controller/dwc/pcie-qcom.c
[hci-spec]: https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core_v7.0/out/en/host-controller-interface/host-controller-interface--hci--functional-specification.html
[hid-spec]: https://www.usb.org/sites/default/files/hut1_5.pdf
