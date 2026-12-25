# M4 · 多核与可用内存

**开发约定**　每项新功能动手前，先查[国光原项目](https://github.com/sqlsec/Snapdragon-Hackintosh)的对应实现。按功能需要，对照实机日志核对硬件版本、内存映射和接口要求，区分实测与推断。适配初期优先直接复用已确认兼容的代码，保留许可声明。记录上游版本、复用位置和因硬件差异需要改写的部分。

**[measured] 2026-12-24 · Surface 2076 的 4、5、9 档实机通过，六档均在 QEMU 中通过。** [M3](surface-m3.md) 已记录一次单核实机启动和正常回到 Windows。M4 继续使用原生 EL2、4 KiB 页和只读 RAM 盘。未启用调频、内置 NVMe、APFS 系统卷或桌面。

## 实机验收

[measured] 按终屏照片各记录一次。4、5 档使用 4 GiB，第二核的亲和编号分别为 `000100`、`010000`，内核和用户态均通过 2/2。9 档显示 `registered=12 available=12`，两簇的亲和编号与设备树逐项一致。用户确认测试后正常回到 Windows。6、7、8 档仅有模拟结果。

[measured] 三档均显示 `SURFACE M4 PASS`。12 核均收到定时器中断和跨核回调，完成绑定任务。PID 1 读到 12,288 MiB，全部 12 个子进程退出码为 42、信号为 0。

## 外置介质上的测试顺序

[inference] 使用校验过的外置诊断盘，保留原介质备份和 Windows 恢复入口。通过一次性 USB 启动进入菜单，保留现有 BootOrder。默认等待 10 秒进入 M1 v1.3，按 `2` 进入 M2，按 `3` 进入单核 M3。先按 `4`。每次冷启动只选一档，上一档成功后再逐步增加核数或内存。保留每档终屏，结束后关机、拔盘，确认 Windows 正常启动。

| 按键 | 档位 | Surface 物理核序号 | 预期 CPU 数 | 内存窗口 | 用户态 MiB |
| --- | --- | --- | --- | --- | --- |
| 4 | A | 0、1 同簇 | 2 | 4 GiB | 4096 |
| 5 | B | 0、6 跨簇 | 2 | 4 GiB | 4096 |
| 6 | C | 0–3、6–9 | 8 | 4 GiB | 4096 |
| 7 | D | 0–11 | 12 | 4 GiB | 4096 |
| 8 | E | 0–11 | 12 | 8 GiB | 8192 |
| 9 | F | 0–11 | 12 | 12 GiB | 12288 |

[measured] 以 F 档为例，模拟终屏的最后几行如下。每个核的 `aff` 应唯一，`timer+` 至少为 2，`sgi+` 至少为 1，`ipi=1 work=1`。计数会随负载变化。PID 1 打印结果后休眠，保留画面。

```text
======== SURFACE M4   SMP + memory ========
PID=1 cpus=12 page=4096 RAM MiB=12288 check=3145740
EL0 probe + wait4 exit 42, signal 0: 12/12
SURFACE M4 PASS
```

[inference] 遇到 `firmware retained`，先核对整包校验和。大内存档可能找不到足够大的连续普通内存，记录拒绝信息并保留上一次成功档位的结果。若停在 `PSCI CPU_ON`、异常重启或显示 `FAIL`，拍下包含核号、亲和编号、返回码及最后日志的整屏，停止升档。下次可选单核 M3 作对照。缺少终屏、只见到启动条或核数不符都不能判为通过。

## 实现和证据

- [measured] [配置表](../../tools/surface-m4/profiles.py)使用 M0、M1 和 GTDT 的测量值。两组各六颗核，Aff2 分组，Aff1 区分组内核，Aff0 为 0。GICD 在 `0x17000000`，首个 GICR 在 `0x17080000`，步长 `0x40000`。B 档会跨过未启动核的重分发器帧。两组共用 SMP 调度策略，未假设性能等级。
- [upstream] k27 在 `ml_processor_register` 内启动处理器。[从核入口](../../tools/surface-m4/secondary.inc)经 PSCI SMC64 CPU_ON 进入，确认 EL2 和 VHE 后设置 E2H、TGE，保持 VM=0。[驱动补丁](../../patches/xnu-surface-m4/)为每核配置本地 GIC、物理定时器 IRQ 26 和 SGI 0。[内核检查](../../tools/surface-m4/surface_m4.inc)等待所有核注册、进入调度器并收到初始 SGI，随后逐核绑定任务，环形发送跨核调用，检查实际接收核、Aff2 到 Aff0、定时器增量和只读根挂载。
- [measured] [EFI](../../patches/efi/surface-m4/)在分配前和退出固件服务前分别检查[半开区间](../../tools/surface-m4/SurfaceRanges.h)。整段窗口连同首个 2 MiB 块的前缀，必须先由一个普通内存描述符覆盖，再由一个非运行时加载器代码描述符覆盖。拒绝保留区、重复映射、GOP 重叠、地址溢出或窗口不足。内核只接管窗口，不拼接碎片。CRC 用于检测内核和设备树混装。RAM 盘和仅含两个自建程序标识的模块逐字节核对。
- [measured] 4 KiB 小地址空间布局下，12 GiB 档的默认压缩池会耗尽内核虚拟地址空间。M4 通过 `vm_compression_limit=1048576` 将该池限制为 4 GiB。D、E、F 在最终版本在 QEMU 中首次通过时，XNU 管理页数依次为 1,010,659、2,043,137、3,074,348。页数包含空闲页，随启动变化。12 GiB 是验证窗口上限，其余内存没有验收。
- [measured] 成功后只读 `kern.surface_m4` 的值为 `(MiB << 8) | CPU数`，失败为零。[测试 PID 1](../../tools/surface-m4/init.c)核对页大小、核数、内存、只读挂载和内核结果。每颗核对应一个子进程，每个子进程写读 512 个私有页，执行 M3 探针并通过管道回报。父进程检查所有 PID、退出码 42、信号 0 和写时复制隔离。逐核执行由绑定的内核任务验证，用户进程由调度器分配。

## 本地复现

[upstream] 先完成 [M2](surface-m2.md) 与 [M3](surface-m3.md) 的工具链、固定输入和本地诊断包。保留 M3 的内核、KC、EFI、头文件、测试程序及 `diagnostic/`。在仓库根目录执行命令。使用获授权的本地输入，生成物仅供内部测试，禁止提交或分发。

1. Linux 上从全新目录构建独立的 k27 DEVELOPMENT 内核和 KC。保留 Linux 侧 M3 头文件、构建环境和内核布局参考。

```sh
bash tools/surface-m2/prepare-kernel.sh --m4 build/surface-m2/k27
JOBS=8 python3 tools/surface-m2/kc.py build --m4
```

2. 将 `build/surface-m4/` 的 `kernel-surface-m4.macho`、`kc/` 按相对路径放回 Mac。用 Xcode 构建测试程序、六棵设备树及匹配的头文件。

```sh
python3 tools/surface-m2/kc.py verify --m4
python3 tools/surface-m4/ramdisk.py
```

3. 将 `build/surface-m4/SurfaceM4.h` 按相同路径放到 Linux 后构建 EFI。

```sh
bash tools/build-unixnu-efi.sh --surface-m4
```

4. 将 `build/surface-m4/efi/` 放回 Mac。沿用 M3 的采集文件和 AArch64 EDK2 固件变量。QEMU 11.2 的可执行文件可用 `--qemu` 指定。

```sh
python3 -m unittest discover -s tools/surface-m4/tests
python3 tools/surface-m4/diagnostic.py --m0 "$M0" --m1 "$M1_V13" --gtdt "$GTDT"
(cd build/surface-m4/diagnostic && shasum -a 256 -c SHA256SUMS)
python3 tools/surface-m4/tests/run_qemu.py "$EDK2_CODE" --repeat 2 --hold 68
```

[measured] [打包工具](../../tools/surface-m4/diagnostic.py)拒绝覆盖已有目录。已有包可用同一命令加 `--verify` 检查。重建内核、用户态或设备树后须重新生成头文件、EFI 和诊断包。每次都保留 M1、M2、M3 原文件，仅替换共享加载器及菜单，并添加 M4 文件。

[measured] [测试](../../tools/surface-m4/tests/)覆盖 14 项主机测试。模拟器从临时只读副本启动，检查内核原生服务、只读根盘、每核数据和 EL0 返回寄存器。日志及终屏位于 `build/surface-m4/logs/`。QEMU 使用 virt GICv4、连续的 Aff0 和逻辑分组。只有实机能确认 Surface 的稀疏 MPIDR 路由、固件从核启动与连续内存分配。

[measured] 上述命令共启动 25 次。六档各两次，另有一次无调试器的 68 秒观察、三个旧入口及九个异常用例。损坏的内核、RAM 盘或模块，错误的启动参数，缺少 RAM 盘或设备树，互换同容量或不同容量设备树，以及内存不足，均在退出固件服务前被拒绝。另对 F 档执行六次专项复测。八次带寄存器检查的 F 档启动均通过，其中五次等到了较晚上线的核心。
