# Surface Pro 13 英寸第 12 版 X2 Elite · M2 原生 EL2

**仅限开发和 QEMU。** [measured] [M0 和两轮 M1](surface-probe.md) 已在目标机运行。M2 在 QEMU 执行了 k27 的冷启动汇编。完整内核尚未链接，尚未在 Surface 上退出 UEFI 启动服务。不要把测试载荷或 M2 复制到启动盘。保留 Windows、Linux 和 M1 的恢复入口。

## 硬件证据和启动条件

- [measured] 两次固件入口均为 EL2，亲和性为 0。GOP 为 BGRX8，2880 × 1920，行距 11520 字节。最大常规内存段为 13 GiB。设备树只发布启动核及其 GICR 的 RD 和 SGI 两帧。保留其余 11 核的测量值，不启动副核。
- [measured] Windows 报告虚拟机监控程序存在。[处理器注册表映射](https://github.com/Dr-Noob/cpufetch/blob/master/src/arm/midr.c)中的 `CP 4039` 在 12 核上都给出 VH=0，`CP 4038` 与固件的 MMFR0 不同。v1.2 没有读取 MMFR1。[inference] 下次用只读 v1.3 第 1 页确认裸机的 VH。若为 0，停止这条 VHE 路径。不要强行写 HCR。
- [measured] Windows 读取并校验的 [GTDT](https://uefi.org/specs/ACPI/6.6/05_ACPI_Software_Programming_Model.html) 给出非安全物理、虚拟、非安全 EL2、虚拟 EL2 定时器中断号 30、27、26、0。EL2 使用 CNTHP 和 PPI 26。EL1 对照使用 CNTV 和 PPI 27。实际 GIC 访问和中断递送仍需实机验证。

## 交接和观察点

[upstream] [Arm HCR_EL2](https://support.arm.com/documentation/111107/2026-06/AArch64-Registers/HCR-EL2--Hypervisor-Configuration-Register?lang=en) 定义 E2H 和 TGE。[inference] Surface 目标用 `-v cpus=1 sheng-smp=0 surface-m2=2` 显式选择原生 EL2，要求入口已是 EL2、VH=1、VM=0。在 EL1 才能选择 `surface-m2=1`。加载器不会自动降级。无参数构建仍保留国光的 X1E EL1 代码和输出目录。

1. [measured] Surface 版 DarwinBoot 只接受控制台 GOP，从单个高地址常规内存描述符申请 4 GiB 和首个 2 MiB 块的前缀。前缀由加载器持有。实际物理基址和 4 GiB 长度写入 `boot_args` 和 `/chosen/dram-*`。最后一次内存图必须确认整个分配属于加载器。禁止复用 Yoga 的显存地址。
2. [measured] 退出启动服务后，绿色条表示加载器开始交接。加载器关闭缓存和 MMU，设置并回读 E2H/TGE，直接跳到 EL2h。洋红色方块表示通过 `start_first_cpu` 入口检查。两者都不能证明 C 初始化成功。内核沿用 VHE 的寄存器别名，切至 SP0，异常返回使用 EL2 状态。
3. [measured] QEMU 11.2 通过 EL1 和 EL2 交接、缺少参数、级别不符、无 VHE、旧 DRAM 地址和内存不足七项测试。另一个测试由 Xcode 汇编真实 k27 的 `__start`、`start_first_cpu`、页表代码和 `set_mmu_ttb`。在替代 `arm_init` 的测试桩里检查高虚拟地址、4 KiB 页、TTBR1、SP0 和启动参数，并通过测试向量接收 IRQ 26、执行 ERET。QEMU 固件已设 E2H=1。真实 C 初始化、完整 locore、ArmCpu 驱动和系统启动仍未验证。

[measured] 第八项测试还运行了从内核补丁编译的 C 函数 `surface_m2_host_ready`，用 k27 的 `boot_args` 定义验证交接。[inference] 完整内核调试时可读取 `surface_m2_stage`。1 表示 C 入口检查通过，2 表示 DRAM 与启动参数一致，即将进入 `arm_vm_init`，3 表示该函数返回后仍在 EL2。测试桩不会设置这些阶段值。

## 复现

使用 Bash、Git、Python 3.9+ 和 C 编译器。脚本核对 [DroidVM 锁定版本](https://github.com/Droid-VM/macOS-DroidVM/blob/68afa90f8a39b41d1dfbfc30572a0a3b71986007/configs/env.lock.json) 的 k27 源码树，只应用国光的 0001、0002、0005、0031 和 Surface 补丁。已有构建目录需要另外保留。重新生成 ADT 时可用 `--m0` 和 `--m1` 指定本地清单与照片转录 JSON，另可用 `--gtdt` 指定解码后的定时器摘要。

```sh
bash tools/surface-m2/fetch-sources.sh
bash tools/surface-m2/prepare-kernel.sh build/surface-m2/k27
python3 tools/stage1-kernel/surface_m2.py
python3 tools/stage1-kernel/verify_stage1.py --board surface-pro-x2e --adt-only
python3 tools/surface-m2/tests/test_adt.py
cc -std=c11 -Wall -Wextra -Werror tools/surface-m2/tests/window.c -o build/surface-m2/test-window
build/surface-m2/test-window
```

在装有 EDK2 构建依赖、Clang、LLVM、LLD 的 Linux 上构建 EFI。让 QEMU 读取 `build/surface-m2/efi/`，将 `EDK2_CODE` 指向 QEMU 的 `edk2-aarch64-code.fd`，按需设置 `CLANG` 和 `LD_LLD`。测试用 TCG、临时只读 FAT 和 8 GiB 客体内存。

```sh
bash tools/build-unixnu-efi.sh --surface-m2
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE"
```

在装有 Xcode 的 Mac 上使用相同的 EFI 目录和已准备的源码运行第八项测试。该测试只链接冷启动部分，使用测试版 assym 常量、栈和异常向量。可用 `--with-k27` 一起运行八项。日志保存在 `build/surface-m2/qemu-*.log`。

```sh
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case k27
```

完整链接需要 Linux 上已准备好的 `DVM_DIR`，包括 bin26 的 target-clang、target-clang++、gunyah-linux.mk、fakeroot、KDK 头文件、libfirehose_kernel.a 和 IIG 输出。此入口仍在开发，依赖齐备后才能检验链接。完整检查要求实际 VM 和平台符号，会拒绝上述测试桩。

```sh
bash tools/stage1-kernel/build-xnu-x1e.sh --surface-m2
python3 tools/stage1-kernel/verify_stage1.py --board surface-pro-x2e
```
