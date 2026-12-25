# M3 · 从只读内存盘启动 PID 1

**开发约定**　每项新功能动手前，先查[国光原项目](https://github.com/sqlsec/Snapdragon-Hackintosh)的对应实现。按功能需要，对照实机日志核对硬件版本、内存映射和接口要求，区分实测与推断。适配初期优先直接复用已确认兼容的代码，保留许可声明。记录上游版本、复用位置和因硬件差异需要改写的部分。

**[measured] 2026-12-24 · M3 实机功能和 QEMU 验证均通过。** [M2](surface-m2.md) 在 Surface 上停在查找根设备之前。M3 继续启动至 EL0，验证真实的 `fork`、`execve`、进程间通信和 `wait4`。范围为 Surface 2076、原生 EL2、单核、4 KiB 页和 4 GiB 内存窗口。没有内置 NVMe 驱动、APFS 系统卷或桌面。

[measured] 已记录一次实机终屏，显示 `SURFACE M3 PASS`、只读根盘、PID 1 回收 PID 2、退出码 42、信号 0。机主确认随后正常进入 Windows。连续三次实机冷启动尚未验证。下文三次 QEMU 启动单独计数。

## 终屏和实机验收

[measured] 三次独立 QEMU 启动均得到以下结果。子进程号由内核分配，验收只要求各处一致。

```text
init pid=1  hw.ncpu=1  hw.pagesize=4096
statfs64 /  type=mockfs  root=1  readonly=1
Surface M3: PID 1 reaped pid=2 status=0x2a00
fork pid=2  /probe.bin pid=2  ppid=1
wait4 pid=2  exit_code=42  sig=0
SURFACE M3 PASS
```

[inference] 使用经过校验的外置测试介质，在有人值守时一次性启动。保留 Windows、恢复入口和原介质备份。10 秒超时进入 M1 v1.3，按 `2` 进入 M2，按 `3` 才进入 M3。程序打印结论后休眠，屏幕保持显示。拍下完整结果，关机拔盘，确认 Windows 正常启动。如需另测稳定性，可单独记录连续三次冷启动。出现 `FAIL`、异常重启或停在早期日志时，记录最后画面并停止连续测试。不要更改 BootOrder 或写入内置盘。

| 最后看到的内容 | 排查方向 [inference] |
| --- | --- |
| `firmware retained` | 核对整个目录的校验和、菜单、ADT、驱动、KC 及内存盘版本。 |
| `BSD root: md0` 后没有 PID 1 | 记录加载 `/sbin/launchd` 前后的输出、AMFI 日志和任何 panic。 |
| `statfs64` 失败 | `1` 表示根挂载或只读标志不符，`2` 表示文件系统类型不符，负值表示系统调用错误。 |
| `wait4` 或探针报错 | `120` 为跨页样本错误，`121` 为父子关系错误，`122` 为管道写入错误，`126` 为复制描述符失败，`127` 为执行失败。信号非零也判失败。 |

## 启动链和边界

- [measured] 独立构建的 k27 DEVELOPMENT 内核与 14 个扩展组成 KC。沿用 [M2 的固定输入和链接检查](../../tools/surface-m2/kc.py)，逐字节核对扩展 `__TEXT_EXEC`。新增的 [wait4 观测点](../../patches/xnu-surface-m3/)在回收后记录 PID 和状态，不修改系统调用结果。
- [measured] 只读 N4KROOT 包含两个自行编译的静态程序。[测试 PID 1](../../tools/surface-m3/userspace/init.c) 占用 `/sbin/launchd` 路径，不依赖 Apple 的 launchd、dyld 或共享缓存。它用 `statfs64` 检查根挂载，通过管道接收 [探针](../../tools/surface-m3/userspace/probe.c) 回报的 PID、PPID、核数和页大小。内核通过 VFS 从偏移 4092 跨页读取 8 字节，探针也会检查其映射的两段数据。
- [measured] 两个程序均使用本地 ad hoc 签名和 4 KiB SHA-256 CodeDirectory。专用的 80 字节静态信任模块只含本次的两个 CDHash。[EFI](../../patches/efi/surface-m3/) 逐字节核对内存盘和模块。该开发环境报告开发者模式已启用，AMFI 和 Sandbox 已加载，宽松启动标志为零。这些检查不代表 Apple 签名或生产环境安全认证。
- [measured] [设备树](../../tools/surface-m3/surface_tree.py) 沿用 Surface 的 GICD `0x17000000`、启动核 GICR `0x17080000`，省去虚拟机身份字段。构建记录的 SHA-384 摘要用于标识本地构建。只有 QEMU 临时副本改用 virt 的 GIC 布局。测试不模拟 Surface 固件或 GICv4。

## 本地复现

[upstream] 先按 [M2 指南](surface-m2.md) 准备锁定的源码、Linux 工具链、基础内核、M2 屏幕诊断、M1 v1.3 和对应许可。所有命令均在仓库根目录执行。使用本机合法取得的依赖，仅供内部验证。禁止提交、分发生成的二进制文件，或将 M2 的虚拟机测试载荷写入实机介质。

1. 在装有 Xcode 的 Mac 上准备 KC 输入并构建测试程序。此路径不读取宿主机系统信任缓存。

```sh
python3 tools/surface-m2/kc.py fetch
python3 tools/surface-m3/build.py
```

2. 保持相对路径，将 `build/surface-m2/kc-test/kc27.bin` 和 `build/surface-m3/SurfacePid1.h` 复制到 Linux。首次构建使用全新的 `build/surface-m3/kernel-el2`。更新已有构建时先另存旧目录。

```sh
bash tools/surface-m2/prepare-kernel.sh --m3 build/surface-m2/k27
JOBS=8 python3 tools/surface-m2/kc.py build --m3
bash tools/build-unixnu-efi.sh --surface-m3
```

3. 将 Linux 上 `build/surface-m3/` 下的 `kernel-surface-m3.macho`、`kc/` 和 `efi/` 按相同路径放回 Mac。`M0`、`M1_V13`、`GTDT` 指向本机采集的三个 JSON 文件，`EDK2_CODE` 指向 AArch64 EDK2 固件。需要 QEMU 11.2，可用 `--qemu` 指定可执行文件。

```sh
python3 -m unittest discover -s tools/surface-m3/tests
python3 tools/surface-m2/kc.py verify --m3
python3 tools/surface-m3/media.py --m0 "$M0" --m1 "$M1_V13" --gtdt "$GTDT"
(cd build/surface-m3/diagnostic && shasum -a 256 -c SHA256SUMS)
python3 tools/surface-m3/tests/qemu.py "$EDK2_CODE" --repeat 3 --hold 68
```

[measured] [打包工具](../../tools/surface-m3/media.py) 仅生成 `build/surface-m3/diagnostic/`，拒绝覆盖已有目录。已有包可为同一打包命令添加 `--verify` 复核。修改测试程序后需重新构建 EFI 和诊断包。测试在临时只读 FAT 上运行，记录保存在 `build/surface-m3/logs/`。

[measured] [测试套件](../../tools/surface-m3/tests/) 通过 13 项主机测试及 14 次 QEMU 启动。三次 M3 启动通过执行断点读出 EL0 结果并与内核回收记录交叉验证。另一次不用调试器，在第 1、34、68 秒核对终屏和定时器。两次检查 M1 和 M2 入口。其余八次分别测试内存盘损坏、模块错误或缺失、地址槽缺失或非零、参数错误、未指定内存盘和内核类型不匹配，均在退出固件服务前被拒绝。
