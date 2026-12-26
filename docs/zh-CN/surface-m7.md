# M7 · Adreno X2-85 与桌面流畅度

**开发约定**　每项新功能动手前，先查[国光原项目](https://github.com/sqlsec/Snapdragon-Hackintosh)的对应实现。按功能需要，对照实机日志核对硬件版本、内存映射和接口要求，区分实测与推断。适配初期优先直接复用已确认兼容的代码，保留许可声明。记录上游版本、复用位置和因硬件差异需要改写的部分。

**M7.8 · 26C60 桌面版 r30c 已实测，连续拖窗未达到 B 档。** 保留单一启动入口、硬件光标和 [CPU Metal][desktop] 故障回退。通用应用内部的着色器另测，其他外设移到 M8。

## r30c · 渲染附件、目标纹理依赖与片元着色器

- [measured，r30b 实机] 60 Hz 下自动拖窗 15 秒匹配 27 次翻页（1.80 FPS），手动 10.85 秒匹配 25 次（2.30 FPS，时长不足以分档）。两段都没有新增的 WindowServer GPU 图层绘制。52 次匹配中有 48 条最终命令可追踪，全部含 CPU 兼容绘制，首次回退都在附件检查。36 次拆分尝试中 30 次无法排除重叠。整次启动 190 条管线中仅 3 条符合 GPU 路径条件，172 条在片元解析时受阻。
- [inferred] 附件检查决定能否接收整轮绘制。前序写入尚未完成时，混合需要的旧背景可能无效。片元转换另在创建管线时决定哪些效果可以执行。三组计数会重叠。r30b 没有记录每次失败的附件字段，无法把这些数字换算成耗时或 GPU 占比。
- [upstream / implementation] 参考国光 eaa3489 的 `photos/frontend.patch` 和 `X1ESurfaceFence.h`，对照 [SnapMetal][snap] 8fe64cb 的 `AdrenoFillCommands.m` 检查实际绘制范围。[适配器][layer23]允许编码时暂未确定、执行前已明确保存的颜色附件。较小的绘制区域须保留原内容。对于同一命令内待写的单平面 BGRA8 目标，先证明独立的纹理和缓冲区、无混合且完整覆盖的矩形，再按顺序只写回该区域。后续混合只能读已覆盖的区域。越界、输入有别名或提交失败时，按原顺序回放尚未发布的编码器。
- [implementation] 依据 [air2ir3][air] 55865cc 的 `a8xx_sampler.c` 核对像素坐标和边界模式。[转换器][air21]支持整次绘制不变的有限浮点比较、透明边界双线性采样和 SkyLight 红通道转阴影透明度。复用 X2-85 固定指令包，CPU 仍做纹理整理和兼容回放。未覆盖任意逐像素分支和非线性运算。
- [measured，Mac] 171 项测试通过，r30b 与 r30c 的 21 组像素对照均在容差内。使用 26C60 系统库，在 arm64 和 arm64e 上完成 348 组 AIR 和 28 组格式对照。[新增用例 161–189][host24]在 arm64 上从 0 组完成 GPU 绘制增至 21 组，共完成 24 笔。另 8 组未发布 GPU 结果。通道误差超过 1 的用例从 5 组降至 0 组。主机用 Apple GPU 执行提交，这些用例不能代表实机覆盖率。
- [measured，r30c 实机] 26C60、2880 × 1920、60 Hz。两轮均按下文 SurfaceDrag 轨迹，每次位置变化最多配对一次主画面翻页。窗口从 640 × 480 点变为 640 × 481 点。每版各测一次。

| 阶段 | 时长（秒） | 匹配数 | 有效 FPS | 中位帧间隔（ms） | 最长帧间隔（ms） |
|---|---:|---:|---:|---:|---:|
| 自动 · r30b | 15.00 | 27 | 1.800 | 382.5 | 1199.0 |
| 自动 · r30c | 15.00 | 28 | 1.867 | 386.0 | 2057.2 |
| 手动 · r30b | 10.85 | 25 | 2.305 | 358.3 | 1283.8 |
| 手动 · r30c | 8.26 | 19 | 2.301 | 393.1 | 682.7 |

- [measured] 自动段多 1 次匹配，未达到 B 档。两次手动段均不足 15 秒，未分档。两段前、中、后各三分之一的 GPU 图层绘制增量均为 0。零拷贝翻页和硬件光标正常。唯一一次 GPU 图层绘制与写回发生在测试前。
- [measured] r30c 的 47 次匹配中有 44 条最终命令可追踪，均含 CPU 兼容绘制，3 条归因未知。`command_costs.by_first_replay` 记录 31 条提前回退、11 条绘制区域不兼容、2 条不支持。提前回退可能跳过附件检查。12 次拆分中，`denied_commands` 记录 8 次前序写入未确认，另外 4 次识别出同一目标后未通过输入缓冲区检查。`target_regions` 中局部写回排队和复用均为 0。
- [measured] 同一批命令的首条被拒管线中，38 条受阻于片元控制流，2 条涉及半精度调用，4 条受阻于顶点转换。此字段和首次回退原因可能对应不同绘制。内核最后一次快照在自动段约 10.94 秒，258 条 WindowServer 管线仅 3 条就绪，232 条片元解析失败。后续数据来自拖窗工具。
- [inferred] 31 条提前回退的命令中，21 条回放了 8 个编码器，6 条回放了 16 个。应对照 [8 个编码器的暂存上限](../../tools/surface-m7/metal-plugin/build.py)复现，逐条区分容量、编码器状态和混合命令限制。当前记录无法确认各自占比。持续 GPU 合成、特效和跟手性仍待验收。

## r30b · 共享纹理与拖窗耗时

- [measured，r30 实机] 第二次启动进入桌面。60 Hz 下自动拖窗 15 秒，29 次位置变化匹配到翻页，折合 1.93 FPS。手动拖窗 24.39 秒，匹配 56 次，折合 2.30 FPS，最长停顿 1.78 秒。两段都没有新增 GPU 图层绘制，未达到 B 档。
- [measured，r30 实机] 在两段能与内核记录对齐的区间里，516 次回放有 475 次未尝试拆分。其余 41 次都无法确认读取窗口和原背景是否安全。整次启动只有 3/194 条管线满足 GPU 路径条件。次数不能用来推算耗时或 GPU 覆盖率。
- [upstream / implementation] 参考国光 eaa3489 的 `X1ESurfaceFence.h` 和 [SnapMetal][snap] 8fe64cb 的平面检查和命令计时。X2-85 通过 XCM 核对直接映射的 IOSurface、先前写入及缓冲区别名，GPU 返回后再次核对内容版本。只有依赖明确的绘制才能发布结果。写入未完成、内容变更或副本状态未知时按原顺序回放。索引和顶点缓冲区也要通过检查。
- [measured，Mac] 170 项主机测试通过。r30 与 r30b 的 21 组像素对照均在容差内。[用例 148][host24] 同时读取共享窗口和背景，第二笔绘制由回放变为一次提交和写回。149–155 的冲突和故障均未发布结果。156–160 的 SkyLight 绘制完成写回。仅用例 159 的目标数据从整幅 64 行的 737280 字节缩至 23 行的 264960 字节，裁剪区外像素保持不变。主机用 Apple GPU 对照，QEMU 验证到 EFI 交接。
- [implementation] 保持下文的 r30 启动入口、日志名、拖窗轨迹和评分规则。报告里的 `command_costs` 仅统计与位置变化和主画面翻页匹配的最终命令，列出首次回放原因、纹理读取、提交等待、上传和写回。计时可能重叠，不能相加。缺失的记录单列。CPU 仍参与搬运和兼容回放。
- [measured，r30b 实机] 连续拖窗未达到 B 档。实测结果见上方 r30c 的基线。

## r30 · WindowServer 合成与连续拖窗

- [measured，r29 实机] Metal 自测通过。WindowServer 有 3/195 条管线就绪，5 次 GPU 绘制完成写回。80 次混合拆分中有 79 次依赖受阻，158 次查询无法证明读取安全。127 次索引送屏和 126 次翻页确认缺少操作标记，无法计算拖窗帧率。
- [upstream / implementation] 复用国光 eaa3489 的 [AppKit 轨迹](../../tools/frame-pacing/native_window_drag.m)和[分档公式](../../tools/frame-pacing/report.py)，参考 [SnapMetal][snap] 8fe64cb 的父纹理跟踪和 [air2ir3][air] 55865cc 的透明蒙版场景。针对 X2-85 重新生成固定包 `snap-layer-v3.bin`，与 `SurfaceMetalR30.bundle` 配套。仅在匹配的 AIR 形式下处理越界透明采样和浮点 RGB 转 SDR。按根纹理、层级和切片区分写入。重叠视图、未知写入和未完成的依赖保留兼容回放。
- [measured，Mac] 169 项主机测试通过，r29 与 r30 的 21 组像素对照无差异。26C60 在 arm64 和 arm64e 上共通过 [310 组对照][host24]。用例 130 从回放转为 1 次候选提交，最大通道误差为 1。131–134 的透明蒙版误差为 0。135–144 的后续绘制有 5 组提交写回、5 组按序回放。测试把设备提交转到 Apple GPU，QEMU 只验证到 EFI 交接。
- [实机步骤] 在“应用程序”打开 `SurfaceDrag.app`。先观察 3 秒移动背景，检查模糊和阴影，再等自动轨迹运行 15 秒。看到提示后按住标题栏往返拖动约 15 秒，途中突然反向，松手后等窗口自行关闭。程序不截屏，不添加登录项。主日志为 `surface-m7-r30.log`，分段记录在 `~/Library/Logs/SurfaceDrag-r30-*.json`。
- [implementation] 从仓库根目录运行 `python3 tools/surface-m7/build_drag.py OUTPUT` 构建工具，用 `python3 tools/surface-m7/drag_report.py LOG.json` 分析。`auditws` 分开记录原始绘制、完成、失败、兼容编码、计算、拷贝、跳过和 CPU 搬运。`available=0` 表示没有记录能力。位置变化只能匹配一次主画面翻页确认。分三段比较 `shader_jobs_delta` 及 `mixedok/wcommit/retired` 增量。前端约每秒汇报一次，缺失区间保留未知。硬件光标、重复回调及单次翻页均不能证明图层已由 GPU 合成。
- [待验证] 60 Hz 的 B 档要求平均至少 55 FPS、1% low 至少 42.7 FPS、P95 不超过 21 ms、P99 不超过 35 ms，争取 A 档。还须验证实际跟手、画面逐帧更新和原生特效完整。CPU 仍参与纹理暂存、格式转换和兼容回放。拖窗、缩放、叠放、菜单、控制中心、最小化及调度中心均须分别实测。

## r29 · Metal 回读、多颜色输出与纹理依赖

- [measured，r28 实机] 179 次源帧导入和解除映射，177 次索引送屏和翻页确认，995 次硬件光标更新。送屏首帧 47.979 ms，平均 8.120 ms，其中缓存清理 4.798 ms，映射 0.190 ms。两轮对照均未读到旧值，179 帧全部清理。WindowServer 有 3/199 条管线就绪，3 次 GPU 绘制完成写回。应用有 1/17 条就绪，完成 0 次。56 次拆分都遇到依赖冲突。64 × 64 自测已提交但回读未通过，缺少失败原因和停机尾段。
- [upstream / implementation] 核对国光 X1E eaa3489 的只读导入、[Snapintosh][si] 940eeb9 的一致性探测和 [SnapMetal][snap] 8fe64cb 的附件规则。保留 X2-85 的固定指令包。在同一条自测命令上等待完成，1 秒后最多再等 5 秒，检查状态和全部 4096 个像素。核对 [air2ir3][air] 55865cc 的采样、整数转换和限幅语义。[转换器][air21]只在源数据范围可证时消除 SDR 缩放，将线性色彩投影并入顶点准备，保留 GPU 插值和偏置。
- [implementation] [适配器][layer23]对等大、清屏后保存、不混合的 2 或 3 个颜色输出分别绘制，全部绘制成功才安排写回。深度和模板只接受能证明整次绘制结果的只读测试。逐像素改写、未确认的别名和跨命令依赖沿用兼容路径。优先取同一命令缓冲区中最近一次写入的精确层级和切片。已知写入集合允许读取无关的私有纹理。
- [implementation / inferred] [缓存测试][trial]保留原有两轮正反对照。两种页都读到新值时，额外比较两轮冷读、热读和围栏后读耗时，作为驻留的间接证据。索引送屏首帧仍须全量比对。证据不足继续清理，GPU 写路径不变。`method=0/1/2` 分别代表继续清理、旧值对照通过、双轮时序条件通过。
- [measured，Mac] 两种架构共 [282 组像素对照][host24]，包括 230 组八位对照、28 组格式、2 组半精度分带和 22 组系统函数。SkyLight 的 `ColorFillYCbCr` 通过 R8 和 RG8 双输出比对。测试覆盖第二次提交失败、私有纹理读写冲突、深度和模板比较、延迟 1.2 秒以及单像素损坏。使用 `uint4(0)` 且不屏蔽辅助输出时，26C60 RenderBox 的 35 个双初始化片元函数中，32 个仍因条件参数存活、3 个因控制流回退。此输入不代表实机参数。
- [待实机] 在 `M7 passws/passapp` 核对 `ok/timeout/cmderror/mismatch`、`splitdraw/splitok`、`depthpass/depthfail` 和 `history/fresh/unknown`。结合 `wsok/appok`、`wcommit/acommit` 核对成功写回。用 `M7 cache` 的 `method/checked/cached/cleaned` 和 `M7 pin` 核对清理成本。送屏耗时不含应用渲染。
## r28 · 只读缓存一致性、片元转换和附件依赖

- [measured，r27 实机] 195 次 GPU 送屏，194 次翻页确认，1725 次硬件光标更新。首帧 48.437 ms，送屏平均 8.982 ms，其中源帧缓存清理 5.900 ms，映射 0.201 ms。这些时间不含应用绘制。WindowServer 的 175 条管线中 3 条就绪，157 条在片元解析时失败。3 次 GPU 绘制均完成写回。应用的 14 条管线中 11 条卡在初始化。应用绘制和混合命令均无 GPU 成功记录，日志缺少停机尾段。
- [upstream / implementation] 参考国光 X1E eaa3489 的只读导入和 [Snapintosh][si] 940eeb9 的内存属性，保留 X2-85 的页表、围栏和指令缓冲区。[双轮测试][trial]在私有缓冲区交替对调可缓存页和非缓存对照页。每轮至少 1024 个对照位置读到旧值，可缓存页和其他位置全部正确，才对符合条件的线性源帧尝试省去整帧缓存清理。首个实际帧仍须逐字节比对，证据不足继续清理。GPU 写入路径不变。
- [implementation] [AIR 转换器][air21]参考 [air2ir3][air] 55865cc 的多初始化函数和纹理读取参数布局。只传播唯一且无条件的写入，检查动态附件索引。新增受限的像素坐标读取、半精度最近点采样、单位向量点积和线性混合。[适配器][layer23]按 [SnapMetal][snap] 8fe64cb 核对 mip 层和切片，保留辅助附件清屏。上一写入未知时，只有能证明完整覆盖、无混合且不依赖未完成输入的绘制可跳过目标读取。其他情况按原顺序回放。
- [measured，Mac] arm64 和 arm64e 共 [240 组像素对照][host24]。188 组八位对照最大通道误差 1，28 组格式和 2 组半精度分带逐字节一致，22 组系统函数各 4096 像素一致。用 26C60 RenderBox 的 35 个双初始化片元函数、测试值 `uint4(0)` 和未屏蔽的辅助输出对照，两版完成初始化的数量分别为 0 和 35。r28 完整转换 0 个，32 个需要颜色槽 1，2 个需要槽 2，1 个仍受控制流限制。此输入不代表应用实机参数。
- [待实机] `M7 cache` 的 `tests/control/stale/other/proven` 记录对照结果，`cached/cleaned/checked/refused` 记录真实源帧，配合 `M7 pin` 的 `cleanus/samples` 看平均开销。`whyws/whyapp` 分开统计初始化、未支持的片元调用、附件和依赖。对照 `rejected_signatures`、`wsok/appok`、`wcommit/acommit` 和 `outws/outapp` 的 `retired`，分别确认转换、执行、写回与完成。

## r27 · 片元运算、顶点分支与纹理子资源

- [measured，r26 实机] 169 次 GPU 送屏，168 次翻页，2107 次硬件光标更新。WindowServer 完成 4 次 GPU 着色和 4 次私有纹理写回，186 条管线中 3 条就绪，169 条在片元解析阶段失败。应用的 14 条管线有 10 条遇到顶点控制流限制，着色完成 0 次。混合命令成功 0 次。日志缺停机尾段。一次送屏平均耗时 8.794 ms，其中固定并映射源帧的整段平均 5.934 ms，含缓存维护。该计时不含应用渲染。
- [upstream / implementation] [AIR 转换器][air21]参考 [air2ir3][air] 55865cc 的处理顺序，先特化常量，再内联有限的辅助函数、提升局部变量。先解析片元，按所有可用分支的输入裁掉未使用的顶点输出。支持浮点取负、融合乘加和已验证的末端限幅。两阶段的分支组合最多 12 种，按顶点编号选择时只接受 0–7。未证明等价的分支交还原渲染器。
- [implementation] 参照 [SnapMetal][snap] 8fe64cb 的层级、切片和行距检查，[适配器][layer23]支持单采样二维目标的 mip 层和二维数组的单个切片。同一命令缓冲区内最多追踪 8 个编码器，按最近一次完整写入处理加载与采样。源采样限二维第 0 层。多重采样、无法排除的别名、未追踪的写入和事件依赖保留兼容路径。X2-85 沿用 [Snapintosh][si] 的已验证指令包。CPU 仍负责准备数据和选分支。
- [implementation] 对照国光 X1E eaa3489 的缓存维护和完成顺序，保留 X2-85 的只读映射。固定页表的物理页号只排序一次，逐段二分查找冲突。每帧重新枚举源页，缓存清理循环每轮处理四行，保留末尾屏障。`M7 pin` 的 `holdus/mapus/cleanus/syncus` 分开累计持有与空闲检查、建表、缓存清理和页表同步耗时。
- [measured，Mac] arm64 与 arm64e 共 [214 组像素对照][host24]。162 组八位对照最大通道误差 1，28 组格式和 2 组半精度分带逐字节一致，22 组系统函数各 4096 像素一致。包括 26C60 的 QuartzCore 颜色分支和配测试片元的 RenderBox 顶点分支。绑定由测试构造，执行设备为 Mac GPU。另有 1848 个映射区间与原检查结果一致。
- [待实机] 分别核对 `wsok/appok`、`wcommit/acommit` 和 `outws/outapp` 的 `retired`。`execws/execapp` 的 `arm/missing` 记录分支选择和缺失，`mip/array/multi` 是附件检查计数，`stored` 只表示已编码，`order/load/sample/hazard` 记录依赖处理。比对相同操作下的耗时和兼容路径次数。片元优先会改变失败分类的分布。

## r26 · 目标纹理写回与着色器调度

- [measured，r25 实机] 115 帧 GPU 送屏、114 次翻页、916 次硬件光标更新。WindowServer 的 3 次源纹理中转和 3 次 GPU 绘制均成功，随后写回失败 3 次。应用着色器完成 0 次。111 条 WindowServer 管线中，73 条片元控制流未能转换，应用端另有 10 条顶点控制流失败。日志缺少停机尾段。
- [measured，Mac / inferred，Surface] 在相同提交尺寸下，私有纹理直接写入返回 `CpuAccessPrivate`，通过共享缓冲区按行拷贝成功。r25 没记录目标的存储类型，尚需实机确认原因。
- [upstream / implementation] 参考国光 X1E 的拷贝同步和完成顺序、[SnapMetal][snap] 的行距和偏移检查。[适配器][layer23]在原命令缓冲区排入私有目标写回，直接写入失败也可中转。中转总量上限为每个命令缓冲区 48 MiB。后续加载和采样可复用同一纹理最近一次完整写入。别名、未知写入、计算和事件依赖保留同步限制。X2-85 仍使用已验证的 [Snapintosh][si] 指令包。
- [implementation] [AIR 解析器][air21]参考 [air2ir3][air] 的常量特化，在创建管线时折叠常量向量的 `any/all`，处理编号 0–7 的顶点选择、融合乘加、片元减法和单字段返回值。同一个只读标志字的所有用途都能证明只依赖至多两位时，预先转换最多四条路径。逐像素条件和未验证的路径由 CPU 兼容层执行。CPU 仍收集输入、选择路径并转换格式。
- [measured，Mac] 使用 26C60 系统库，在 arm64 和 arm64e 完成 [184 组像素对照][host24]。136 组八位结果最大通道误差 1，28 组格式和 2 组半精度分带结果逐字节一致，18 组系统函数各 4096 像素一致。覆盖 RenderBox 顶点、QuartzCore 常量分支、写回后加载与采样、越界回放及失败回执。绑定由测试构造，执行设备为 Mac GPU。
- [待实机] 同次启动分别看 `wsok/appok` 和 `wcommit/acommit`。`outws/outapp` 的 `private`、`directfail`、`denied` 标明目标与写入失败，`queued`、`retired`、`cmderr` 区分排队、完成与报错。`forward`、`load`、`block` 和 `pathws/pathapp` 的 `mixedok` 记录依赖处理。`fold`、`intrinsic`、`flag`、`arith` 记录转换路径。拒绝目标的特征由 `decode_masks` 解析。送屏数、着色器写回和桌面流畅度分别验收。

## r25 · 源纹理、AIR 分支与混合命令

- [measured，r24 实机] 记录 120 帧 GPU 送屏、119 次翻页和 901 次硬件光标更新。WindowServer 的 169 条管线中，151 条在片元解析阶段失败，3 条可转换。3 次绘制通过了顶点读取，都在读取源纹理时失败。另有 2094 次渲染编码遇到混合命令限制。应用的 14 条管线中，11 条顶点解析失败，3 条缺少片元函数。两类着色器完成和写回均为零。日志没有记录失败纹理的存储类型。
- [upstream / implementation] 核对国光 X1E 的拷贝同步，沿用 [SnapMetal][snap] 的行距检查和纹理到缓冲区拷贝方式。[适配器][layer23]只对已验证的原位 IOSurface 加只读锁并逐行复制。私有纹理或直接读取失败时，使用独立队列和共享缓冲区中转，最多等待 25 ms。超时后保留资源到命令结束，当前绘制走兼容路径。
- [implementation] [AIR 解析器][air21]参考 [air2ir3][air]，在创建管线时化简分支、选择和 PHI 合流。每阶段最多一个只读整数条件，最多 4 个显式分支，两个阶段合计最多 8 种组合。绘制时读取实际绑定值选择已验证的路径。新增半精度颜色读取、打包颜色解码、末端饱和与半精度写入。X2-85 沿用已核验的 [Snapintosh][si] 指令包。逐像素分支、未知布局和无法保持精度的操作回退。
- [implementation] 前面的命令走兼容路径后，后续绘制若只依赖内联数据或字面量，且无需加载原目标，可在 GPU 上独立绘制，再按原顺序写回。需要外部缓冲区、纹理或原目标时回放。事件和计算命令保留同步边界。CPU 仍负责收集数据、选择分支、格式转换及兼容回放。
- [measured，Mac] 使用 26C60 系统库在 arm64 和 arm64e 完成 [146 项像素对照][host24]。102 项八位对照最大通道误差为 1，28 项格式对照和 2 项半精度分带测试逐字节一致，14 项系统函数对照各 4096 像素一致。验证了直接读取失败后的中转和二次失败后的回放。使用 Mac GPU，系统函数及绑定组合由测试构造。
- [待实机] 同次启动的 `pathws/pathapp` 分别记录 `rows/directok/stageok`、`directfail/timeout`、`vflow/fflow` 与 `split/mixedok/hazard`。`ready` 表示存在可用的转换结果。分别核对 `wsok/appok` 和 `wcommit/acommit`，才能判断两类着色器是否实际执行并写回。流畅度需另测。

## r24 · 函数常量、顶点数据与混合命令

- [upstream / implementation] 先核对国光 X1E 的常量长度与 [SnapMetal][snap] 的顶点和像素布局。[AIR 解析器][air21]按 [air2ir3][air] 的思路，在匹配绘制前按名称或索引核对类型，折叠标量、向量和条件分支。初始化写入和读取须在 AIR 布局下对应到同一字段。缺值、类型不符或无法证明条件输出时回退。
- [implementation] [适配器][layer23]提交时从当前有效的共享或 NoCopy 数据读取顶点，检查偏移、步长和索引，支持按 vertex_id 访问有界常量表。缓冲区填充、拷贝与绘制按编码顺序处理。传输失败后从失败处回放，未发布的绘制整段回放。事件、计算、活动深度模板和不支持的着色器沿用 XCM。
- [implementation] X2-85 仍只接受已核验的 [Snapintosh][si] 绘制包。新增 R16F、RG16F、RGBA/BGRA 8 位 sRGB 和 RGB/BGR 10:10:10:2 的读写，借用线性 RGBA16F 中间缓冲区。CPU 仍负责顶点收集、格式转换和回退。sRGB 和 10 位目标启用混合时回退。零颜色掩码保留附件操作，不记为 GPU 绘制。
- [measured，Mac] [像素对照][host24]在 arm64 和 arm64e 使用目标系统库，共 108 项。76 项八位对照的最大通道误差为 1，28 项格式对照逐字节一致，4 项系统着色器对照各 4096 像素一致。包含人为构造的 QuartzCore 常量组合、提交前修改 NoCopy 顶点及中途拷贝失败。测试使用 Mac GPU 代替 Surface 提交接口。
- [待实机] 对照同一次启动的 `detailws/detailapp` 和 `masksws/masksapp`。解析器在 `rejections_ws`、`rejections_app` 中解码格式、常量索引、绑定槽位和回退原因。分别检查 `wsok/appok` 与 `wcommit/acommit` 是否持续增加。送屏、自测和主机结果不能证明实机应用着色器已接管。

## r23 · 提取 AIR 和适配渲染格式

- [measured，r22 实机] 最后一个有效采样点约在第 97 秒，累计完成 151 次索引送屏、150 次异步翻页、1578 次硬件光标更新。首帧送屏 49.475 ms，后续均值 8.369 ms。日志没有停机记录，无法判断 CX 释放。WindowServer 有 117 次顶点字节码提取失败，43 次格式拒绝。WindowServer 和应用的着色器完成数均为零。
- [upstream / implementation] [提取器][library23]参考国光 X1E 前端的内嵌 MTLB 处理和 [SnapMetal][snap] 的切片选择、函数目录及哈希检查。26C60 的 QuartzCore 库含 21 个切片，选择 air64 v13，按函数原名和阶段提取，检查范围和 SHA-256。X2-85 只执行由 air2ir3 生成、经 Snapintosh 校验的固定程序。多输出顶点函数可匹配一个实际使用的插值量。
- [implementation] [渲染适配器][layer23]支持 R8、RG8、RGBA8、BGRA8 的 UNORM 和 RGBA16Float。浮点目标按 960 行分段，保留扩展色域和写掩码，整次绘制成功后才发布。单张浮点输入纹理上限为 2,764,800 像素。超限、活动深度测试、多个有效颜色输出和无法证明等价的 AIR 继续由 XCM 处理。休眠和唤醒仍待实现。
- [measured，主机] 两种架构共 68 组绘制对照通过。52 组按 8 位通道比较，最大误差 1。14 组格式测试逐字节一致，覆盖跨段、掩码及第二段失败回退。另 2 组用 T5 的 QuartzCore 顶点函数和 SkyLight 片元函数组合，每组 4096 像素完全一致。该组合用于验证提取和绘制。
- [measured，r23 实机] 19 个运行采样点覆盖约 137 秒。GPU 送屏 787 帧，异步翻页 785 次，硬件光标更新 1844 次。2550 条命令未出现错误。首次送屏 48.505 ms，峰值 55.460 ms。去掉首帧，r22 与 r23 的平均送屏耗时分别为 8.369 ms 和 7.978 ms。两次负载不同，送屏计时不含应用和窗口合成耗时，无法推算帧率。日志结束于运行阶段，未验证停机恢复。
- [measured，r23 实机] WindowServer 成功提取 125 次顶点和 16 次片元字节码，提取失败为零。142 条管线中，109 条受阻于函数常量，15 条受阻于颜色写入掩码，13 条片元解析失败，2 条混合模式不兼容。剩余 3 条通过转换，实际绘制时记录了 3 次顶点数据读取失败。应用的 22 条管线中，12 条顶点解析失败，7 条因格式或掩码被拒，3 条缺少片元函数。两类客户端均未提交或发布实际着色器绘制，浮点目标回传为零。
- [inferred] 优先核对混合类型函数常量、顶点缓冲区绑定和混合命令顺序。QuartzCore 含同时使用布尔和无符号字节常量的函数，当前插件只接受布尔值。日志没有逐函数名称，无法将全部 109 次失败归为同一原因。
- [复测] 查看同次启动的 `routews/routeapp` 中的 `thin/fat/wrapped`、`vs/fs` 和拒绝原因。分别核对内核返回的 `wsok/appok` 和插件发布的 `wcommit/acommit`。`halfok` 统计已回传的浮点目标分段。清屏、自测和最终送屏不计入应用着色器。

## r22 · 持续绘制和首帧验证

- [measured，r21 实机] 约 21.1 秒触发定时停机。此前完成 70 次索引送屏、69 次异步翻页和 502 次硬件光标更新。CX 请求为 0、应答为 3，资源恢复失败。首帧 81.723 ms，其中回读核对 70.779 ms。WindowServer 77 条、应用 14 条管线均未进入 GPU 着色器路径。
- [implementation] **系统睡眠、GPU 空闲断电和自动唤醒待实现**，后续单独立项。移除首轮定时停机、空闲停机和自动唤醒自测。服务只在挂起、退出、故障或接近 60,000 次提交上限时停止。最多记录 60 个运行中快照，后期降低频率并为退出日志预留空间。
- [upstream] 参照国光 [X1E 正常停机][x1e21]、[Snapintosh][si] 的 X2-85 故障恢复以及 Linux 的 [GMU 顺序][stop]和 [A8xx 总线行为][bus]。正常路径在命令完成后撤销 OOB，等待 GMU 空闲，再处理 CX。`order=1` 核对新的 CX 应答和释放，`2` 为故障时的 GX 拦截。若无外部请求、应答始终为 3 且已确认命令完成，`3` 走 GMU 停机路径，不发送 CX 请求。必须独立验证 HFI 33、GX 从上电到连续两次断电采样、AO 空闲、请求读回和 CM3 复位。证据不全时保留 DMA 资源。
- [implementation] 沿用 [SnapMetal][snap] 区分管线声明和实际输出的做法，复用 [air2ir3][air] 生成的固定 GPU 程序。允许无副作用的辅助附件、禁用的深度与模板状态、部分通道写入及同一命令缓冲区内最多 8 个连续渲染通道。部分写入在私有图像中保留未选中的字节。真实深度测试、多目标写入、未支持的格式或指令仍走 XCM。失败时按顺序回放未发布的部分。
- [measured，主机] 使用目标 SkyLight 库和应用样例，arm64 与 arm64e 共 44 组对照，单通道最大误差 1。整屏仍核对全部 22,118,400 字节，省去临时副本。Mac 普通内存交替测试各 31 次，中位耗时从 741 µs 降至 391 µs。Surface 的首帧、持续帧率和真实着色器覆盖率待实测。
- [验收] 检查 `M7 service` 的 `ticks/quiet/firstus` 和 `M7 source` 的 `verifyus`。`pipews/pipeapp` 区分管线声明、附件、排队和回放。分别核对 `wsok/appok` 与 `wcommit/acommit`，排除桌面送屏、清屏和自测。只有运行中快照时查看 `live_checkpoint`，停机与恢复保持未验证。

## r21 · 停机、资源恢复与着色器提交

- [upstream] 对照国光 `eaa3489` 的 [X1E 停机流程][x1e21]、[Snapintosh][si] `940eeb9` 的恢复时序和 [Linux A8xx 总线规范参考][bus21]。保留 [SnapMetal][snap] `8fe64cb` 与 [air2ir3][air] `55865cc` 构建并核验的三套 GPU 程序。X2-85 的 GX 请求和应答使用字偏移 `0xa/0xb`，X1E 的偏移为 `0x16/0x17`。
- [implementation] [停机流程][trial]保持 GMU 图形请求，先确认 GX 应答，再处理 CX。若 CX 请求为零而应答仍置位，最多做一次预清理。确认清零后重新验证客户端和仲裁器的请求、应答与释放。旧应答不会计入验收。GX 释放超时、寄存器读错或已有外部请求时保留映射和锁定页。
- [implementation] [AIR 转换器][air21]按名称或索引解析显式布尔函数常量，折叠已确定的分支，支持从四分量插值中取出纹理坐标。较长的三角形列表分批绘制，整批成功后才发布。未解析的常量、不支持的状态、设备忙或任一批失败时，保留 CPU 回退。仍由 CPU 解析管线、整理数据并提交绘制。任意 Metal 程序和计算着色器尚未覆盖。
- [measured，主机] 用 26C60 的 SkyLight 库及应用测试程序对照 Apple GPU。arm64 和 arm64e 共 28 组通过，最大通道误差为 1，覆盖基础合成、淡入淡出、应用常量开关、长索引列表和中途回退。32 项前端计数打包为 16 个标量，发送失败保留待报值。主机已验证接口上限和故障重试。
- [待实机] 同一次开机核对 `airws`、`airapp` 的 `eligible/special/packed` 和拒绝原因。分别要求 `wsok/appok` 与 `wcommit/acommit` 有对应的 GPU 回执和插件写回。检查 `gxack` 位 0 置位、`gxreq=0 gxclear=0 latch=3`、`halt=1 released=1 restore=1`，再确认第二轮唤醒、拷贝和送屏。r20 的卡顿与停机故障保留在下方作基线。

## r20 · 实机验收记录

[measured] 对应源码 `f2a2739627`。Surface Pro 13 英寸第 12 版，X2 Elite、Adreno X2-85、16 GB，内屏 2880 × 1920。T5 启动 26C60 桌面。第 28 条 EFI 记录与内核日志匹配，WindowServer 日志确认同一版插件。只记录到一轮 GPU 会话。**M7.8 部分通过，桌面仍有卡顿。**

| 项目 | 实测结果 | 验收范围 |
| --- | --- | --- |
| Metal 连接与自测 | 通过 | 上传读回、填充、拷贝、固定三角形均通过。另完成 10 次 GPU 清屏。 |
| 最终画面与显示 | 通过 | GPU 处理 26 帧，26 次源映射均已解除。对已合成画面做了 24 次索引绘制，其中 23 次直接翻页。全部路径共提交 24 次异步翻页，24 次生效，无遗留请求。 |
| 硬件鼠标 | 本轮通过 | 硬件光标更新 79 次，丢失 0 次。长时间连续性仍待验证。 |
| 应用与 WindowServer 着色器 | 未通过 | 应用 13/13 次、WindowServer 65/65 次管线检查均被前置条件拒绝。两类 GPU 绘制和结果写回均为 0。 |
| GPU 停机和资源恢复 | 未通过 | 约 21.12 秒时按计划触发异常读回测试。总线握手失败，`halt=0`、`released=0`、`restore=0`。驱动保留 GPU 映射并停止再次启动，桌面保留 CPU 路径。 |
| 唤醒后恢复绘制 | 未执行 | 没有第二轮 GPU 会话，首次拷贝自测不能用来验收唤醒后的拷贝。 |

### 卡顿与测量范围

[measured] r19 和 r20 各测一次。[显示驱动](../../tools/surface-m5/SurfaceDisplay.cpp)的前 33 帧快照包含启动阶段。平均送屏耗时从 133.67 毫秒变为 110.88 毫秒，耗时至少 16.67 毫秒的帧从 33 帧变为 28 帧。GPU 路径首帧从 79.56 毫秒变为 80.64 毫秒，r20 首帧源数据校验占 70.62 毫秒。首次索引绘制另有 62.79 毫秒的整帧校验。

[measured] r20 GPU 会话的 26 帧平均送屏耗时 14.14 毫秒，首个检查点之后的 20 帧平均 8.65 毫秒。两个样本都只计送屏。操作负载不同，不能据此计算桌面帧率、CPU 占比或稳定提速幅度。

### 未解决问题与复测条件

1. **停机**　[measured] 释放 GMU 图形请求前已出现 `req=0 initialack=3`，重写零后仍为 `redrive=1 clear=3 beforedrop=0`，报告为 `bus-in-use`。[inference] 提前读取应答未解决故障。下一步对照 r17、r18 成功记录，分阶段采集 GX 和 CX 的请求、应答和时钟状态。需确认资源释放和恢复均成功，再验证第二轮唤醒、拷贝与送屏。
2. **着色器**　[measured] `wps=wstate=65`、`aps=astate=13`、`issued=0`。[管线检查](../../tools/surface-m7/metal-plugin/SurfaceLayer.h)把多种拒绝原因合并统计，具体条件尚未确定。下一步拆分 AIR 读取器、函数常量、像素格式、混合及深度模板检查。分别核对应用的 `appok/acommit` 和 WindowServer 的 `wsok/wcommit`，要求有 GPU 完成和插件写回两份证据。
3. **流畅度**　[PENDING_USER] 以上两项通过后，按下方复测步骤和[基准方法][bench]在相同负载下重复测量拖窗、滚动和 1% low。停机失败时从 `pre_shutdown` 提取此前已确认的绘制，整轮仍记作 `stopped`。

r20 只有一个启动项。[历史 r8 补丁](../../patches/efi/surface-m7/0001-r8-recovery.patch)未启用。若无法进入桌面，先确认目标外置盘和备份匹配，再从更新前的完整 EFI 备份恢复对应的启动文件，保留原有 CPU 插件、Data 和其他启动项。

### r20 实现与主机测试

- [上游与实现] 先对照国光 `eaa3489` 的 `X1EAdrenoCp.cpp`、`stage4-native-metal` 和[显示代码][original15]。沿用 xnulinux `4dd4027` 的资源与命令队列，在独立插件内解析 Metal AIR。复用 [SnapMetal][snap] `8fe64cb`、[air2ir3][air] `55865cc` 及 [Snapintosh][si] `940eeb9` 的命令校验器。按 X2-85 的地址空间和着色器布局生成固定程序，内核只接受经检查的数据。
- [实现范围] 插件实现了适用于普通应用和 WindowServer 的部分顶点及片段程序。支持单次渲染通道、BGRA8/RGBA8、三角形和矩形的矩阵变换、颜色插值、纹理采样、逐通道乘加与预乘透明度合成。可直接导入线性 BGRA 的 IOSurface 第 0 平面。暂存和读回仍用 CPU。复杂控制流、多通道、计算和不兼容状态继续走 CPU。整批绘制成功后才写回，否则按原顺序回放。
- [实测，Mac] 两种架构合计 16 组[对照测试](../../tools/surface-m7/tests/layer_host.py)。颜色和失败回放完全一致，纹理最大偏差为 1 个色阶。21 组 r19/r20 兼容路径像素对照无差异，5 种写入中断回滚通过。Mac GPU 验证了等价程序，Adreno 命令只做了生成、校验与模拟提交。

## r19 · WindowServer 写回与异步翻页

- [measured] Surface 第 26 次 EFI 记录中，r18 确认 CB2、CB107 的两级地址转换均未启用。两轮 GPU 会话共导入 190 帧，直接翻页 188 次，硬件光标更新 2,288 次，GPU 清屏 591 次。索引绘制请求 1 次，实际完成 0 次。两轮绘制自测都通过，第二轮填充和拷贝自测未通过，日志结束时 GPU 仍在运行。
- [measured] 各轮剔除首帧，r18 平均送屏耗时 16.69 毫秒，r17 为 9.22 毫秒。r18 每次翻页平均等待 9.60 毫秒。两次操作负载不同。[推断] r18 只查整张 IOSurface 的属性，可能漏掉使用独立平面的画面。旧日志无法确认具体哪项不匹配。
- [实现] 复用[国光][original15]对 `&BGA` 第 0 平面线性行宽和 16 行打包格式的处理，结合 [SnapMetal][snap] 逐平面查询。将已完成的 WindowServer 写回与实际送屏配对，内核独立验证 2880 × 1920 BGRA 布局并只读映射。GPU 用 [air2ir3][air] 编译的索引程序绘制已合成的画面。`backing` 记录源命令类型，`final.draws` 和 `window.wsdraw` 分别统计最终画面绘制和应用绘制。通用应用着色器和计算仍走 CPU。
- [实现] 最多挂起一次翻页。等待前一次光标更新生效后再写入 VIG，显示定时器核对刷新完成、帧计数推进和左右地址回读。确认前禁止复用任一缓冲区。查看 `flip.posted`、`latched`、`pending`、`abandoned`、`waitus`。私有拷贝自测等待完成回调，只接受本轮回执。暂时性失败时换新队列重试，像素不符时停止重试。
- [measured，主机] 149 项测试、144 份模拟日志、r18/r19 插件的 21 组像素对照和 5 项中断回滚通过。QEMU 到达 EL2。[待实机] 分别核对两轮 GPU 会话的 `windowserver_final_pass_verified`、`indexed_scanout_flips`、`asynchronous_flip_verified`、`blit` 和 `panel.cmdack`，比较送屏耗时、光标连续性和画面异常。

## r18 · CB2 地址转换、DPU 12.2 和 WindowServer 最终画面绘制

- [measured] Surface 上的 r17 在第 25 次 EFI 记录对应的两轮 GPU 会话中，分别匹配并释放 65 和 61 帧。首帧校验分别耗时 70.226 和 68.325 毫秒。WindowServer 完成 306 次 GPU 清屏，应用着色器绘制、翻页和硬件光标移动均为 0。第一轮停机后恢复了送屏，第二份日志结束时 GPU 仍在运行。
- [上游] 保留[国光][original15]只读核查 APPS 的方式和分屏光标坐标处理。[measured] 两条显示流都指向 CB2，`CBAR=0x36b03`。[推断] 按 [Arm SMMUv2 规范][arm18]，类型 3 的第二阶段指向 CB107，VMID 为 3。CB107 的实际状态还需实机读取。[地址检查][domain18]逐级验证映射，包含一级页表地址的二级转换。支持未启用的转换阶段、一级 4 KiB 页表和二级 4/16 KiB 页表。GOP 和预留显示内存的全部地址都匹配预期物理地址后，才允许直接扫描输出。驱动不改共享 SMMU。
- [上游] [Glymur][catalog15] 的 DPU 12.2 由[图层混合器][lm18]选择来源，[控制器][ctl18]分别管理管线和取数使能。[实现] 核对 LM0/1、两路 VIG 和空闲图层后才启用硬件光标，支持共享和左右独立两种布局，退出时恢复两个掩码和混合状态。只翻到 GPU 已绘制完成的后台缓冲区，并核对帧计数推进、刷新完成和地址回读。
- [实现] 用 [SnapMetal][snap]、[air2ir3][air] 和 [Snapintosh][si] 为 X2-85 生成三套固定命令，每套校验 16 个重定位项。[插件][render15]把 WindowServer 写回和当前锁定、只读的 2880 × 1920 BGRA8 IOSurface 配对。GPU 用全屏索引绘制读取已合成的画面。第一帧先在私有内存中逐字节校验 22,118,400 字节，再允许 GPU 直接绘制到待显示的缓冲区。通用应用着色器和计算仍走 CPU 兼容路径。
- [measured，主机] 145 项测试、144 份日志回放和 r17/r18 插件的 21 组像素对照通过。模拟覆盖三次索引绘制和两次直接翻页，首帧损坏时禁止翻页。QEMU 到达 EL2 交接点。[待实机] 将 `M7 nested`、`mixer`、`final` 与 `zero_copy_flip_verified`、`hardware_cursor_verified` 交叉核对。最终画面绘制 `windowserver_final_pass_verified`、应用绘制 `windowserver_draw_verified` 和完整 Metal 加速 `full_metal_rendering_verified` 分开验收。

## r17 · 首帧、显示路由与 GPU 自动唤醒

- [measured] r16 在 Surface 上导入并解除映射 171 帧。首帧校验耗时 3,424.657 毫秒，去掉最慢一帧后其余 170 帧平均送屏 9.36 毫秒。DPU 计数器未推进，翻页和硬件光标移动均为 0。WindowServer 发起 41 次测试，没有成功回执。日志只记录到第一轮运行中。
- [上游] 复用[国光][original15] `eaa3489` 的显示地址检查、计数器启用和跨屏光标逻辑，结合 [SnapAdreno][beam17] `a2d43d0` 的扫描线采样、[Snapintosh][intf15] 的 INTF5 布局和 Surface M5 的流匹配规则。[推断] 同型号公开 IORT 样本的校验和为 `0x72`，仅用来提出候选路由。启动时必须以本机校验有效的 IORT 为准。
- [实现] `proof=31` 要求三项内存检查和两条显示路由同时通过。只读检查 APPS MMU-500 的 186 个槽和实际地址映射。确认面板与管线匹配后，必要时启用帧与行计数，核对扫描线回绕、翻页生效和光标位置，退出时恢复原状态。查看 `M7 apps`、`beam` 和 `dpu`。直接翻页省去 CPU 整帧拷贝，GPU 仍需传输。
- [实现] 首帧批量读取一次，在缓存中逐字节核对 22,118,400 字节。对照 `service.firstus`、`service.checked` 与 `source.verifyus`。复用 [SnapMetal][fill17] 填充命令，扩展混合绘制中的清屏。空闲时重试 Metal 自测，每轮独立核对回执。用 `wsclear` 和 `wsdraw` 区分实际工作与自测。通用着色器、索引绘制和计算仍走 CPU。
- [实现] 首轮运行约 20 秒后尝试停机（`service.end=2`）。只有完整回收资源后才自动重启 GPU。结合相邻两份日志检查 `automatic_resume_presented` 和 `gpu_wake_verified`。整机睡眠另测。
- [measured，主机] 142 项测试、144 份模拟日志回放、r16 与 r17 插件的 21 组像素对照均通过。模拟覆盖两次直接翻页、光标跨中线、休眠后再次送屏和失败回退。[待实机] 核实画面与光标可见性、首帧耗时、加速覆盖率和唤醒后送屏。

## r16 · WindowServer 上屏与 GPU 唤醒

- [measured] Surface 上的 r15 完成 522 次提交。22 帧有变化，3 帧未变，平均每次送屏 67.84 毫秒，其中读取源画面占 61.60 毫秒。没有确认 DPU 翻页或硬件光标移动。唯一一次 Metal 绘制来自自测。第二轮 GPU 启动时，固件结果为 0x100，HFI 状态为 1，驱动在所有权检查处停止。
- [上游] 复用[国光][original15] `eaa3489` 的 `ioSurfaceID`、双管线布局和 `X1EAdrenoGmu.cpp` 启动顺序。保留 [Snapintosh INTF5][intf15] `940eeb9`、[SnapMetal][snap15] `8fe64cb` 和 air2ir3 `55865cc`。26C60 在 X2-85 上只接受限定操作，基于 xnulinux `4dd4027` 的插件单独构建并保留原许可。
- [实现] SAM 在无线驱动复用内存前保存 EFI 快照。显示驱动重新核对启动批次、映射、活动管线和递增的帧计数器。每次只把一幅固定在内存中的 2880 × 1920 线性画面临时只读映射到 CB0。每轮第一幅导入画面逐字节比对。后续直接翻页由 GPU 写入非活动缓冲区，省去 CPU 搬帧和同步备份。收到 GPU 完成信号、解除映射并同步 ASID 后才释放页面。退出时从最后生效的缓冲区恢复。光标可裁掉全透明黑边以适配两侧 128 × 128 图层。
- [实现] 第一轮正常空闲停机后自动尝试唤醒一次，此后由真实活动触发。仅同次启动且上轮完整恢复时签发一次性凭据。重新检查复位保持、GX 断电和总线空闲，重新等待应答。验收范围限于 GPU 空闲休眠，整机睡眠另测。
- [验收] 对照 `wake`、`gpu_wake_verified`、`handoff`、`source.direct`、`dpu.flips` 和 `dpu.moves`。直接翻页省去 CPU 拷贝，仍有 GPU 传输。`window.matched` 表示 WindowServer 的 Metal 写回与实际送屏匹配。`wsclear` 统计 GPU 填充，`wsdraw` 排除自测。混合渲染可使用 GPU 填充的条带清屏。通用绘制着色器和计算仍走 CPU 兼容路径，`full_metal_rendering_verified` 保持为假。
- [measured，主机] 模拟唤醒后导入并解除 3 幅画面的映射，直接翻页 2 次。注入首帧错误后，驱动停止传输，等资源回收时才释放页面。解析器拒绝了 8 组互相矛盾的记录。[待实机] 测量送屏耗时并确认光标持续可见。

## r15 · 原生绘制、翻页与硬件光标

- [measured] r14 末次完整采样记录了 3,513 次 GPU 提交，包含 32 次主画面更新和 1 次画面未变。33 次处理共用 91.001 秒，其中准备画面用了 90.772 秒。WindowServer 报告兼容路径处理了 524 次渲染、25 次计算和 3 次拷贝。日志在停机前结束，不能据这些计数推算 CPU 占用或帧率。
- [upstream] 复用[国光显示驱动][original15] `eaa3489` 的缓存比较、双 VIG 送屏、左右 DMA 光标裁剪和回退逻辑。[Snapintosh][intf15] `940eeb9` 提供 INTF5 时钟及帧计数器定义。[Glymur 硬件目录][catalog15]和[设备树][soc15]只作规格参考。X2 在 [DisplayBoard][board15] 独立核验 SMMUv3，保留固件配置，未沿用 X1 的流表或上下文写入。
- [实现] 回退路径先顺序读取每行，再在缓存内比较 16 行一组的画面。准备期间保留旧光标。[SplitDisplay][engine15] 异步更新光标，合并连续移动。面板布局、内存归属、两条显示流或翻页生效检查失败时保留原 GOP 路径。
- [实现] EFI 尝试预留两个独立的显示缓冲区和两张 128 × 128 光标图。内存不足时可仅保留光标或全部回退。GPU 写入后台显示缓冲区，DPU 直接切换到该页，省去最后一次写屏复制。仍需读取源 IOSurface 并保留 CPU 恢复副本，端到端零拷贝和通用 WindowServer GPU 合成待实现。
- [实现] [SurfaceRender][render15] 支持独立的共享 BGRA8/RGBA8 清屏，以及由 [SnapMetal][snap15] `8fe64cb` 和 air2ir3 `55865cc` 生成的指定 64 × 64 BGRA8 管线。4,096 像素自测和应用绘制分别统计。混合编码器、其他着色器和计算仍由兼容路径处理。
- [measured] 主机通过 140 项测试、290 次连续提交和 3 次命令环回绕、21 组参考像素对比，以及显示确认延迟和缺失测试。[待实机] 核对 `M7 dpu`、`M7 native`。按 `route` 的 0、1、2 区分 GOP、仅硬件光标和双缓冲翻页。比较 `targets` 与 `flips`，检查 `moves`、`reason`、`lost` 和 `drawack`。用 `fetchus`、`diffus`、`packus` 分解耗时，与 r14 对照。应用绘制数扣除 `drawtest`。只有 `live_checkpoint` 时不能确认停机恢复。

[measured] r13 实机通过了 WindowServer 连接、16 KiB Metal 测试上传和 67 帧主画面传输。变更块共 68,408,832 字节，占这些整帧的 4.62%。GPU 复制平均约 1.20 毫秒，包含预热的前 65 帧送屏平均 108.095 毫秒。两者来自不同采样范围。普通上传为 0，指针仍由 CPU 混合。

## M7.8 · GPU 送屏和 Metal 命令

- [实现] [桌面传输][broker]把变化区域按每 16 行一组打包。连续区域最多分 8 次送屏，超过时合并为一个范围。首次和回退后重绘全屏。相同帧只记入 `unchanged`。GPU 在专用缓冲区混合预乘透明度指针，再覆盖裁剪后的可见区域。移动前用干净底图恢复旧位置。
- [实现] 只有显示驱动确认内屏为 2880 × 1920、行宽 11,520 字节且物理范围连续、对齐并与专用内存无重叠，才把这 5,400 页映射为 GPU 的固定屏幕目标。禁止执行，前后留空页。应用不能提供目的地址、页表或命令流。GPU 不读取屏幕。映射不可用时由 CPU 写屏，初始化、争用或异常时可回退。
- [实现] [Metal 插件][plugin]沿用 xnulinux 的资源和队列。共享缓冲区的普通上传、复制和填充支持 16 KiB 至 4 MiB，尾部在内核专用区补齐。独立复制和填充在提交时按序执行。涉及其他编码器、事件、未完成依赖及不支持的资源时沿用兼容路径。普通着色器、计算和 WindowServer 内部窗口合成仍在 CPU 上。SnapMetal 和 air2ir3 已验证的是固定三角形。
- [实现] 每轮最长 10 分钟或约 8,192 条命令，从第二轮起，运行至少 28 秒且空闲 10 秒后可退出。确认停机、解除映射和资源恢复后，桌面重新活跃可再启动。每轮独占新日志 `surface-m7-r20.log` 或带四位数字后缀的文件，共 2,048 个位置。写入失败或恢复不确定时停止使用 GPU。
- [验收] 核对 `M7 panel` 和 `M7 work`。屏幕完成标记、鼠标混合、Metal 命令自测、实际应用复制和填充分别对应 `gpu_panel_fence_verified`、`gpu_cursor_composition_verified`、`metal_command_probe_verified` 和 `application_blits`。屏幕完成标记只能确认命令结束，画面正确性需目测。插件上报的 `legacyrender`、`legacycompute` 和 `legacyblit` 仅用于诊断。整套 Metal 硬件渲染仍未通过验收。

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

## M7.4 · Gen8 二维渲染和桌面鼠标图层

- [upstream] [Surface Linux 设备树][board]提供板级信息，[原项目的图像拷贝测试][blitprobe]验证缓存同步顺序。Gen8 命令字段参考 [Mesa X2-85 配置][dev7]、[缓存布局][cache7]、[寄存器定义][reg7]和 [Turnip 二维渲染流程][tu7]。原有 A740 Metal 组件需要另行适配。
- 完成 r6 写入测试后，[二维渲染器][raster7]绘制四个重叠矩形，将结果拷贝到第二张纹理，再混合预乘透明度图层。每轮核对两次完成事件、4,096 个像素、源图和保护页。GPU 只映射专用内存。显示驱动继续使用 CPU 送屏。
- [鼠标图层交接][layer7]只复制小块前景和背景。工作线程最多提交 48 次，成功送屏 8 次后结束。画面过期、指针隐藏、画面旋转或可见指针超出范围时由 CPU 合成。显示线程不等待 GPU。成功送屏 8 次且停机检查通过后，相同的前景和背景可复用最后一块合成结果。日志不记录桌面像素和指针位置。
- [measured] r7 实机通过 256 个像素的命令处理器写入测试。首次二维绘制在 77 微秒后收到完成标记，读写指针均为 373。4,096 个像素全部不匹配，首像素预期 `0xff1b2345`，实测为零。鼠标图层未提交。恢复时 SQE 控制值保持为 1，DMA 内存未释放。
- [upstream] Linux 的 [X2-85 缓存配置][cache8]、[渲染管线选择][pipe8]和[片上显存配置][gmem8]描述了硬件接口。[inferred] 缓存初始化缺失或颜色写回异常都可能导致 r7 校验失败，尚待实机确认。
- r8（`0x2707235f`）核对 UCHE、CCHE 和渲染管线的 15.75 MiB 片上显存边界，分别检查[绘制完成和缓存写回][events8]。仅实色矩形的像素比较失败时，再次核对空闲队列、完成标记、映射、保护区和源图，然后以四个单纹素色块重绘一次。重新初始化的目标必须逐像素通过相同检查。`rectangle_path` 记录成功的路径。
- 鼠标图层去除透明边距，按屏幕边界裁剪，送屏前重新核对指针和背景。`cache8.rejected` 的位值 1、2、4 分别表示不可用、空白、过大。只记录预设图案的像素样本。恢复路径 3、4 分别用于像素错误和首次绘制前配置失败，两者都须确认引擎空闲。`pixel_error_recovered` 和 `setup_error_recovered` 单独报告资源恢复结果。
- [measured] r8 实机的实色矩形、纹理复制和透明度混合分别耗时 93、115、85 微秒，12,290 次像素比较全部一致。队列读写指针均为 574，收到 6 条 HFI 应答，正常停机后已释放内存。鼠标图层等待超时，`attempts=0 skipped=2`。本次没有触发像素错误恢复。

## r9 · 独立鼠标图层与异常恢复

- [upstream] [X1E GOP 驱动][plane9]说明，缺少 `CursorPlane` 时 WindowServer 会把指针合入主画面。[inferred] 这能解释 r8 有桌面却收不到独立鼠标图层的现象。仅凭 r8 日志还无法确认原因。
- r9（`0x2708235f`）在帧缓冲驱动启动前先预留 CPU 缓冲区，再声明独立图层。显示线程将有符号的移动坐标与图层原点相加，处理隐藏和重新显示，图像变化时由 CPU 绘制。`pointer` 记录图层提交、映射、清空、失败、移动、采集、送屏和 CPU 绘制次数，`waited` 记录额外等待的毫秒数。`cache8.rejected` 新增的位值 8、16、32、64、128 依次表示隐藏、无图像、已旋转、在屏外、几何参数无效。
- 鼠标测试结束后，GPU 在独立缓冲区复制一张故意改动一个源像素的测试图。只有 `op=6` 允许第 0 个像素出现唯一差异，预期值为 `0xff1b2345`，读回值为 `0xff13c8b2`。两个完成标记、源图和保护区必须正确。`controlled_recovery_verified` 还要求 `path=3`、五个停机检查点、六条应答、映射和时钟恢复及内存释放全部通过。这项测试覆盖绘制完成后的像素错误恢复，不会刻意让 GPU 卡死。
- [measured] 主机解析了 134 份模拟日志，另测了纹理重试和 5 种 CPU 回退场景。131 个截断位置都判定为未完成，r1–r8 实机报告保持一致。同一台 Mac 上两次像素测试的 21 项结果全部一致。
- [measured] r9 实机停在苹果进度条。EFI 有两条 r9 记录，最新一条与内核日志匹配。主画面至少完成两帧，矩形、复制和混合分别耗时 131、102、124 微秒，12,290 次像素比较全部一致。最后一条记录是第 3 项绘制完成，后面没有鼠标提交、异常恢复或停机记录。[inferred] 启动时协商独立鼠标图层是疑点，现有日志无法确定根因。

## r10 · 恢复桌面启动

- 显示驱动恢复[单图层 GOP 模式][plane9]，由 WindowServer 将指针合入主画面。后台线程从看到首帧起最多等待 75 秒。主画面至少完成 12 帧且前 15 秒后有两次不同的每秒采样观察到进展，才允许二维绘制和受控像素错误恢复。超时记录 `gate.enabled=0` 和 `cpu-only`，跳过 GPU 试验。独立鼠标图层送屏暂缓。
- r10–r12 曾提供可选的 r8 回退入口。 [measured] 省去全零页后，内核从 89,292,800 字节缩至 65,156,392 字节。[EFI 解码器][pack10]在主机测试中逐字节还原了原版内核。QEMU 两项均到达 EL2 交接点，并分别拒绝了损坏的回退内核和设备树。回退标记以 `0x27f8` 开头，不会启用 r8 的 GPU 试验。
- [measured] r10 实机启动后，桌面进度检查在第 42 秒记录到 29 帧。矩形、复制和混合分别耗时 132、133、134 微秒，12,290 次像素比对全部一致。主动制造一个像素的偏差后，走第 3 条恢复路径，7,795 微秒内完成五步停机检查。此结果覆盖 GPU 空闲但输出错误的情形。GPU 完全卡死后的恢复仍待验证。

## r11 · Gen8 着色器与 SnapMetal 离屏绘制

- [upstream] [SnapMetal][snap] 面向 X2-90，通过 IOGPU 调用 [SnapAdreno][sa]。[air2ir3][air] 通过 Mesa NIR 和 ir3 编译 AIR。
- [measured] Mac 上的[采集程序][mh]通过 air2ir3 为 X2-85 编译一对 Metal 顶点和片元着色器，使用 ABI 6 和 `0x44070031`。实机资源检查仍用 `0x44060030`。SnapMetal 按 6 个 CCU 和 15.75 MiB 片上显存生成命令。Mac 参考图的 4,096 个像素与独立的整数边缘判定全部一致。[校验程序][mv]复用 Snapintosh 的[重定位和命令白名单][sib]以及[双线程提交序列][sring]。采集时模拟 IB 接口可用，截取提交包。Surface 只接收这份固定哈希的绘制任务。
- [measured] Surface r11 的[离屏绘制][sm]耗时 173 µs，4,096 个像素全部匹配，其中前景 1,152 个、背景 2,944 个。受控故障恢复和资源释放均通过。本轮 WindowServer 使用 CPU。

## r12 · 系统 Metal 和 WindowServer 帧传输

- [实现] 沿用 IOAccelerator，为 r12 单独加载 [xnulinux Metal 插件][plugin]，复用原 CPU 运行库。使用默认缓存的共享缓冲区调用 `newBufferWithBytes:length:options:` 时，16 KiB 至 4 MiB 且长度为 4 KiB 整数倍的上传可走[固定拷贝接口][client]。普通应用的着色器、计算和窗口合成仍由 CPU 处理。SnapMetal 的固定三角形单独验收。
- [实现] 三角形验证通过后，先逐字节校验 2880 × 1920 的完整测试帧。[传输模块][broker]独占两块专用缓冲区，仅允许内核生成命令。应用内存和 GOP 显存均不映射给 GPU。WindowServer 已合成的未旋转画面可交给 GPU 拷贝。CPU 校验整帧，按 256 字节分块将变化区域写入 GOP。忙碌或出错时走 CPU，切回 GPU 后首帧全量写入。
- [实现] WindowServer 通过 Metal 上传 16 KiB 已知数据并回读。一次性日志记录校准、定期采样、最终计数和停机恢复。前 28 秒用于观察，此后连续约 10 秒缺少交互即停机。运行上限为 8,192 次传输或约 10 分钟，结束后由 CPU 接管。已有 r12 日志时再次启动会跳过硬件试验。

- [measured] r12 实机完成 2880 × 1920 整帧 GPU 校准，耗时 1,201 µs。内核在授权前记录了 69 次 WindowServer 客户端创建，系统日志有 54 条明确拒绝打开 `SurfaceMetalClient` 的记录。Metal 探测、实际上传和桌面 GPU 送帧均为 0。33 帧桌面画面全部由 CPU 拷贝，平均耗时 134,069 µs。鼠标图层提供了 228 次图像和 1 次清空，原有条件会排除带鼠标图像的画面。

## r13 · 加速器连接与鼠标图层兼容

- [实现] [IOAccelerator][accel13] 创建、挂接并启动自己的客户端，显示驱动只提供内核内部的传输接口。系统按加速器归属检查连接。此版本不申请全局沙盒豁免。遇到权限拒绝即停止重试。状态调用、GPU 完成、数据送回和 Metal 回读分别记录。
- [实现] [显示驱动][gop] 保存不含鼠标的桌面底图。局部更新前还原旧鼠标区域，送出新画面，再由 CPU 叠加当前指针。只有鼠标变化时不提交整帧。旋转、资源忙或回读失败时继续使用 CPU。
- [measured] r13 实机已确认测试上传回执和带指针主画面传输。停机与资源恢复通过。

## r29 在一次开机中验证什么

1. **M7.1 资源和基线**。EFI 将 DSDT、GPU0 窗口、中断、IORT 路由和命令数据库保留区的核对结果放到 `SURFLOG/M66.BIN` 的 board 高 32 位。内核记录主画面复制次数、平均和峰值耗时、超过 16.67 ms 的次数。计时范围是送屏复制，不含应用渲染。
2. **M7.2 上电与固件**。[独立线程][driver]最多等首帧 120 秒，再按上述条件检查画面更新。仅在本机资源匹配且首条日志同步写入后，才读取电源档位、检查时钟和占用状态、建立 GPU 与 GMU 各自的[页表][mem]，加载 GMU 并等待 HFI 应答。遇到已有流映射或活动上下文即停止，不改 Wi-Fi 的 SMMUv3。
3. **M7.3 离屏写入**。[命令处理器测试][trial]使用 SQE 和 AQE，在独立的 16 × 16 缓冲区写入固定颜色。逐个检查 256 个像素、页内保护区、队列读写指针、独立完成标记和故障状态。只有停机和恢复也通过才记为成功。无法确认 DMA 已停止或页表已恢复时，保留相关内存至重启。
4. **M7.4–M7.6** 先检查二维绘制，再画 64 × 64 三角形。两条 `M7 triangle` 记录覆盖提交前和回读后。BV、BR 的完成标记都要匹配，前景 1,152 像素、背景 2,944 像素，保护区和程序内容要保持不变。
5. **M7.7** 分别核对 GPU 完成标记、Metal 回读和桌面送帧，传输结束后执行受控错像素测试并恢复资源。
6. **M7.8** 对照 20 秒前后及 1 分钟后的送屏、光标和真实着色器提交。休眠与唤醒留待后续独立验证。

## 构建和验收

- [upstream] 本地准备 [linux-firmware][fw] 的 `gen80100_gmu.bin`、`gen80100_sqe.fw`、`gen80100_aqe.fw`。将 `SURFACE_M7_FIRMWARE` 指向这三个文件的目录，在 26C60 双 USB + SAM 桌面的内核集合、EFI 和打包步骤保持一致。[构建检查][pin]核对长度和 SHA-256。固件和生成物仅限本地。省略该变量可构建原 CPU 桌面。
- 使用指定版本的 [Snapintosh][si]、[SnapMetal][snap]、[air2ir3][air] 和 Mesa 本地源码。[主机构建脚本][mh]需要 arm64 Mac、Xcode Metal 工具、LLVM 22.1.8 静态库、zstd、pkg-config、Meson、Ninja 及 Mesa 的 Python 依赖。它在三份固件旁生成 `snap-x285-v1.bin`、`snap-window-v1.bin` 和 `snap-layer-v2.bin`，六份文件都仅留在本地。若复用含 `build/libAdrenoCompiler.dylib` 的 Mac 版 air2ir3 构建目录，省略 `--mesa` 和 `--llvm`。

```sh
python3 -B tools/surface-m7/metal_host.py \
  --snapintosh refs/Snapintosh_Snapintosh --snapmetal refs/Snapintosh_SnapMetal \
  --air refs/Snapintosh_air2ir3 --mesa "$MESA_SRC" --llvm "$LLVM_PREFIX" \
  --firmware "$SURFACE_M7_FIRMWARE"
```

- 在 arm64 Mac 上用 27 SDK、指定版本的 xnulinux 和目标 Data 卷对应的 CPU 插件构建。校验签名后，把新插件放在目标 Data 卷 `/Library/GPUBundles` 下，与 `XnuCpuMetal.bundle` 并存，再切换 EFI 文件。保留原 CPU 插件，二进制文件只在本地使用。

```sh
python3 -B tools/surface-m7/metal-plugin/build.py refs/AFK-surf_xnulinux \
  "$CPU_BUNDLE" "$OUT/SurfaceMetalR29.bundle"
codesign --verify --strict --all-architectures "$OUT/SurfaceMetalR29.bundle"
```

- [measured] `python3 -B -m unittest discover -s tools/surface-m7/tests` 覆盖 ARM64 编译、ACPI、7 个原有 GPU 测试、[模拟设备][sim]与日志。ASan 和 UBSan 下通过 164 种故障场景、32 种资源条件不匹配测试。提供上述环境变量可用真实固件重复模拟。M5–M7 共 163 项通过。QEMU 验证了 USB 启动、拒绝旧内核和 EFI 日志写回，未模拟 X2-85 执行。
- [measured] 主机通过 6 种 Metal 上传和 5 次 CPU 回退拷贝，参考图像 21/21 通过。回放 155 份模拟日志，另测 294 次连续传输和 3 次命令环回绕。用模拟内存描述符测试客户端，覆盖两次带鼠标送帧、位置变化和清空。QEMU 只有一个 r29 入口并到达 EL2 交接点。主机测试无法验证实机沙盒授权。
- **复测步骤** 启动 r29，在桌面停留至少两分钟。打开几个应用、拖窗、滚动，让鼠标穿过屏幕中线并移到四角。一分钟后重复一次，最后正常关机。
- 用[解析器][report]匹配同次启动的 EFI 记录。比较每轮的 `round`、`active_cpu_frames`、`active_cpu_cursors`、`gpu_frame_mean_us` 和 `present_mean_us`。`hybrid-transfer-verified` 只说明测试上传和主画面传输通过，停机恢复另查 `controlled_recovery_verified`。
- [待实机] 按[基准方法][bench]比较拖窗帧率、1% low 和送屏耗时，桌面流畅度提升仍待测量。

```sh
python3 -B tools/surface-m7/gpu_report.py surface-m7-r29.log --efi SURFLOG/M66.BIN
python3 -B tools/surface-m7/gpu_report.py --latest-desktop . --efi SURFLOG/M66.BIN
```

[accel13]: ../../tools/stage1-kc/native-display/X1ECpuMetal.cpp
[plugin]: ../../tools/surface-m7/metal-plugin/build.py
[client]: ../../tools/surface-m7/MetalClient.h
[broker]: ../../tools/surface-m7/MetalBridge.h
[driver]: ../../tools/surface-m7/GpuDriver.h
[mem]: ../../tools/surface-m7/GpuMemory.h
[trial]: ../../tools/surface-m7/GpuTrial.h
[sim]: ../../tools/surface-m7/tests/trial.cpp
[pin]: ../../tools/surface-m7/firmware.py
[report]: ../../tools/surface-m7/gpu_report.py
[fw]: https://kernel.googlesource.com/pub/scm/linux/kernel/git/firmware/linux-firmware/+/0364daaa28a266252de482995109d7baff1959e8/
[gop]: ../../tools/surface-m5/SurfaceScanout.h#L136-L197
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
[blitprobe]: ../../tools/stage4-native-metal/probes/native-metal/blit.cpp
[raster7]: ../../tools/surface-m7/GpuBlit.h
[plane9]: ../../tools/stage1-kc/native-display/X1EGopDisplay.cpp#L5256-L5260
[layer7]: ../../tools/surface-m7/CursorLayer.h
[dev7]: https://github.com/chaotic-cx/mesa-mirror/blob/main/src/freedreno/common/freedreno_devices.py
[cache7]: https://github.com/chaotic-cx/mesa-mirror/blob/main/src/freedreno/common/fd6_gmem_cache.h
[reg7]: https://github.com/chaotic-cx/mesa-mirror/blob/main/src/freedreno/registers/adreno/a6xx.xml
[tu7]: https://github.com/chaotic-cx/mesa-mirror/blob/main/src/freedreno/vulkan/tu_clear_blit.cc
[cache8]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a8xx_catalog.c#L264-L305
[pipe8]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a8xx_gpu.c#L17-L65
[gmem8]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a8xx_gpu.c#L780-L786
[events8]: https://github.com/chaotic-cx/mesa-mirror/blob/main/src/freedreno/common/freedreno_gpu_event.h
[pack10]: ../../tools/surface-m7/CompactKernel.h
[snap]: https://github.com/Snapintosh/SnapMetal/tree/8fe64cb8599dcb37e6d922eb9204477d60a7c719
[sa]: https://github.com/Snapintosh/SnapAdreno/tree/a2d43d0c9d9d6b0035d3da9f361d7ccfa5bfd37e
[air]: https://github.com/Snapintosh/air2ir3/tree/55865cc84c1523d48fa469fff693c2164bf9c1b9
[si]: https://github.com/Snapintosh/Snapintosh/tree/940eeb95ba637528dc45ba098e6b8091163dd489
[sib]: https://github.com/Snapintosh/Snapintosh/blob/940eeb95ba637528dc45ba098e6b8091163dd489/compat/adreno-ib-command.c
[sring]: https://github.com/Snapintosh/Snapintosh/blob/940eeb95ba637528dc45ba098e6b8091163dd489/compat/adreno-ib.c#L61-L90
[sm]: ../../tools/surface-m7/GpuMetal.h
[mh]: ../../tools/surface-m7/metal_host.py
[mv]: ../../tools/surface-m7/metal_validate.c

[original15]: https://github.com/sqlsec/Snapdragon-Hackintosh/blob/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a/tools/stage1-kc/native-display/X1EGopDisplay.cpp
[intf15]: https://github.com/Snapintosh/Snapintosh/blob/940eeb95ba637528dc45ba098e6b8091163dd489/compat/dpu-intf.h
[snap15]: https://github.com/Snapintosh/SnapMetal/blob/8fe64cb8599dcb37e6d922eb9204477d60a7c719/harness/native-texture.m
[catalog15]: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/msm/disp/dpu1/catalog/dpu_12_2_glymur.h
[soc15]: https://raw.githubusercontent.com/torvalds/linux/master/arch/arm64/boot/dts/qcom/glymur.dtsi
[board15]: ../../tools/surface-m7/DisplayBoard.h
[engine15]: ../../tools/surface-m7/DisplayEngine.h
[render15]: ../../tools/surface-m7/metal-plugin/SurfaceRender.h
[beam17]: https://github.com/Snapintosh/SnapAdreno/blob/a2d43d0c9d9d6b0035d3da9f361d7ccfa5bfd37e/src/AdrenoDisplayBeam.h
[fill17]: https://github.com/Snapintosh/SnapMetal/blob/8fe64cb8599dcb37e6d922eb9204477d60a7c719/AdrenoMetal/AdrenoFillCommands.m

[arm18]: https://documentation-service.arm.com/static/5f900d34f86e16515cdc08fb#page=247
[domain18]: ../../tools/surface-m7/DisplayDomain.h
[lm18]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/disp/dpu1/dpu_hw_lm.c
[ctl18]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/disp/dpu1/dpu_hw_ctl.c

[x1e21]: ../../tools/stage1-kc/native-gpu/X1EAdrenoCp.cpp
[air21]: ../../tools/surface-m7/metal-plugin/SurfaceAIR.h
[bus21]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a8xx_gpu.c#L1243-L1264

[library23]: ../../tools/surface-m7/metal-plugin/SurfaceLibrary.h
[layer23]: ../../tools/surface-m7/metal-plugin/SurfaceLayer.h
[host24]: ../../tools/surface-m7/tests/layer_host.py
