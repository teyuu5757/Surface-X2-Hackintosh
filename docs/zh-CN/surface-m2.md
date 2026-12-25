# Surface Pro 13 英寸第 12 版 X2 Elite · M2 原生 EL2

**开发约定**　每项新功能动手前，先查[国光原项目](https://github.com/sqlsec/Snapdragon-Hackintosh)的对应实现。按功能需要，对照实机日志核对硬件版本、内存映射和接口要求，区分实测与推断。适配初期优先直接复用已确认兼容的代码，保留许可声明。记录上游版本、复用位置和因硬件差异需要改写的部分。

**内部开发验证。** [measured] [M0 和三轮 M1](surface-probe.md) 已在目标机运行。QEMU 中完整 k27 内核通过原生 EL2 单核、控制台和定时器验收，独立的内核集合测试已注册 AMFI 并运行 PID 1 的用户态 `dyld`。M2 已在 Surface 实机通过冷启动验收。保留 Windows、Linux 和 M1 的恢复入口，虚拟机载荷严禁写入实机启动盘。

## 硬件证据和启动条件

- [measured] 三次固件入口均为 EL2，亲和性为 0。GOP 为 BGRX8，2880 × 1920，行距 11520 字节。最大常规内存段为 13 GiB。设备树只发布启动核及其 GICR 的 RD 和 SGI 两帧。保留其余 11 核的测量值，不启动副核。
- [measured] Windows 报告虚拟机监控程序存在。[处理器注册表映射](https://github.com/Dr-Noob/cpufetch/blob/master/src/arm/midr.c)中的 `CP 4039` 在 12 核上都给出 VH=0，`CP 4038` 与固件的 MMFR0 不同。v1.2 没有读取 MMFR1。v1.3 实机读数为 EL2、`VH=1`、`GIC=3`、`HCR_EL2=0x88000010`，即 E2H=0、TGE=1、VM=0。可用 `--require-vhe` 核对 `--m0`、`--m1` 输入中的原始字段与解码。加载器仍会现场检查入口状态。
- [measured] Windows 读取并校验的 [GTDT](https://uefi.org/specs/ACPI/6.6/05_ACPI_Software_Programming_Model.html) 给出非安全物理、虚拟、非安全 EL2、虚拟 EL2 定时器中断号 30、27、26、0。EL2 使用 CNTHP 和 PPI 26。EL1 对照使用 CNTV 和 PPI 27。实机已收到 13 次 IRQ 26。

## 交接和观察点

[upstream] [Arm HCR_EL2](https://support.arm.com/documentation/111107/2026-06/AArch64-Registers/HCR-EL2--Hypervisor-Configuration-Register?lang=en) 定义 E2H 和 TGE。[inference] Surface 目标用 `-v cpus=1 sheng-smp=0 surface-m2=2` 显式选择原生 EL2，要求入口已是 EL2、VH=1、VM=0。在 EL1 才能选择 `surface-m2=1`。加载器不会自动降级。无参数构建仍保留国光的 X1E EL1 代码和输出目录。

1. [measured] Surface 版 DarwinBoot 只接受控制台 GOP，从单个高地址常规内存描述符申请 4 GiB 和首个 2 MiB 块的前缀。前缀由加载器持有。实际物理基址和 4 GiB 长度写入 `boot_args` 和 `/chosen/dram-*`。最后一次内存图必须确认整个分配属于加载器。禁止复用 Yoga 的显存地址。
2. [measured] 退出启动服务后，绿色条表示加载器开始交接。加载器关闭缓存和 MMU，设置并回读 E2H/TGE，直接跳到 EL2h。洋红色方块表示通过 `start_first_cpu` 入口检查。两者都不能证明 C 初始化成功。内核沿用 VHE 的寄存器别名，切至 SP0，异常返回使用 EL2 状态。
3. [measured] QEMU 11.2 通过 EL1 和 EL2 交接、缺少参数、级别不符、无 VHE、旧 DRAM 地址和内存不足七项测试。另一个测试由 Xcode 汇编真实 k27 的 `__start`、`start_first_cpu`、页表代码和 `set_mmu_ttb`。在替代 `arm_init` 的测试桩里检查高虚拟地址、4 KiB 页、TTBR1、SP0 和启动参数，并通过测试向量接收 IRQ 26、执行 ERET。QEMU 固件已设 E2H=1。下文分别验证完整内核的虚拟内存、驱动中断和只读挂载。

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

## 完整内核和虚拟内存测试

[measured] 在 ARM64 Ubuntu 24.04 中使用 Python 3.12 和 [LLVM 21](https://apt.llvm.org/) 构建。使用不含空格的 Linux 路径，先完成上面的源码和 ADT 准备。配置 LLVM 软件源后在专用环境安装所列软件包。默认工具链保存在 `build/surface-m2/linux-dvm`。也可以指定准备好的 `DVM_DIR` 并跳过准备脚本。

[upstream] 这套 k27 工具链使用锁定的第三方镜像中的 `iPhoneOS26.5.sdk` 提供头文件和 arm64e 目标配置，编译时指定 `XNU_TARGET_OS_OSX`。脚本仅检出该版 SDK，按锁文件核对提交和 SDKSettings。它从 CLTools 包提取内核运行库，从 KDK 提取头文件，并生成 bin26、fakeroot 和 libfirehose_kernel.a。无需 IPSW、Darling 或手机驱动。所有下载和内核产物留在本地。

```sh
xargs -a tools/surface-m2/linux-packages.txt sudo apt-get install --no-install-recommends
python3 tools/surface-m2/prepare-linux.py --jobs 8
JOBS=8 bash tools/stage1-kernel/build-xnu-x1e.sh --surface-m2
python3 tools/stage1-kernel/verify_stage1.py --board surface-pro-x2e
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case full
```

[measured] 完整链接产物为 22.85 MiB 的 arm64e Mach-O，未定义符号为 0。检查器会拒绝第八项测试的替代内核。第九项测试加载同一份内核，仅在临时 ADT 中替换 QEMU virt 的 GIC 地址和步长，计数器设为 19.2 MHz。通过私有 QMP 套接字读取实际装载地址对应的 `surface_m2_stage`，确认值为 3、PC 在高地址且状态为 EL2t 后结束测试。日志为 `build/surface-m2/qemu-full.log`。

## 在 QEMU 验证 corecrypto 注册和 BSD 初始化

[measured] 原基线延长运行时，VM 映射代码在 GIC 就绪前调用了空的 `g_crypto_funcs`，在 `crypto_random_kmem_ctx_size` 发生数据中止，FAR 为 `0x150`。默认基线仍只验证早期内存初始化。Surface 补丁现在会在调用前明确报告缺少提供方。

[upstream] 可选测试使用单独放在 `refs/apple-corecrypto` 的 [Apple corecrypto 源码](https://github.com/apple/corecrypto/tree/9612a959abb6eac0aac3ee6a7245c46365c9d81b)。按[内部使用许可](https://github.com/apple/corecrypto/blob/9612a959abb6eac0aac3ee6a7245c46365c9d81b/License.txt)，仅限下载后 90 天内在自有或受控设备上进行内部安全和功能验证。保留许可声明，不分发源码、静态库或含该组件的测试内核。BSD 测试另需将 [libpthread-539.100.4](https://github.com/apple-oss-distributions/libpthread/tree/1f4f5265b319111142f1bf3a27d4484ef5a98314) 放在 `refs/apple-libpthread`。脚本不会自动下载这两个组件。

若已有旧的 `kernel-el2`，先另存，再按上文准备更新后的源码和 DEVELOPMENT 基线。两次测试构建分别在 `build/surface-m2` 下生成 `kernel-surface-crypto.macho` 和 `kernel-surface-pthread.macho`。请同时保留各自的 `.crypto-hmac.json` 构建记录及 `License-corecrypto.txt`。静态检查通过后仍需运行 QEMU。

```sh
python3 tools/surface-m2/tests/test_provider.py
JOBS=8 bash tools/stage1-kernel/build-xnu-x1e.sh --surface-m2 --verify-corecrypto refs/apple-corecrypto
python3 tools/stage1-kernel/verify_stage1.py --board surface-pro-x2e --require-corecrypto
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case crypto
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case timer

JOBS=8 bash tools/stage1-kernel/build-xnu-x1e.sh --surface-m2 \
  --verify-corecrypto refs/apple-corecrypto --with-pthread refs/apple-libpthread
python3 tools/stage1-kernel/verify_stage1.py --board surface-pro-x2e --require-pthread
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case pthread
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case root-search
```

[measured] 每次验证使用新生成的临时设备树随机种子和私有 QMP 套接字。观察器仅记录状态和计数，不记录随机数发生器的内容。下表每行包含上一行的检查。

| 用例 | 观察到的进度 |
| --- | --- |
| `crypto` | 在 `InitIOKit` 与 `ConfigureIOKit` 之间启动提供方。默认启动自检、XNU 注册、PRNG、摘要和 HMAC 校验通过。VM 映射代码完成每 CPU 随机上下文初始化，达到 `crypto_stage=4`。 |
| `timer` | 启动核在中断控制器尚未就绪时先安装处理函数，再启用 GIC。ArmCpu 收到 CNTHP 中断 26，派发完成后 `irq_phase=0`。 |
| `pthread` | 仅含 corecrypto 的版本会在后续 BSD 初始化时因缺少 pthread 表而 panic。第二个版本完成双向回调注册，创建全局哈希表和清理回调。 |
| `root-search` | `IOFindBSDRoot` 已开始查找设备，实测 `root_searches=1`、`root_vnode=0`。测试环境尚未挂载根文件系统，也未进入用户态。 |

这些结果只覆盖单个模拟 CPU 的功能验证。它们不代表安全认证、操作系统启动成功或 Surface 实机通过。

## 只读内存盘挂载与 VHE 切换

[measured] 默认加载器拒绝内存盘，`root-search` 保留原来没有根设备的对照。单独的 `--root-test` 构建沿用 0009、0044 和 k27 的 `mockfs`。它只接受一个 16 KiB 的 N4KROOT v1 数据盘、空的 16 字节 `/chosen/memory-map/RAMDisk` 槽和固定 EL2 启动参数，额外指定 `rd=md0`。原版 EFI、设备树及 EL1 输出保持独立。测试版不会引入 USB 或 NVMe 驱动。

先完成上文的基线及可选构建，遵守相同的内部验证许可。用新的 `kernel-el2-root` 目录准备源码。EFI 输出到 `efi-root`，内核为 `kernel-surface-root.macho`，保留构建记录及许可。以下前四步在 Linux 上执行，完整回归使用上文的 Mac 环境。单独的 VHE 测试只需要 Clang、LLD、QEMU 和已锁定的 DarwinBoot 源码。

```sh
bash tools/surface-m2/prepare-kernel.sh --root-test build/surface-m2/k27
CLANG_BIN=/usr/lib/llvm-21/bin/ bash tools/build-unixnu-efi.sh --surface-m2 --root-test
JOBS=8 bash tools/stage1-kernel/build-xnu-x1e.sh --surface-m2 \
  --verify-corecrypto refs/apple-corecrypto --with-pthread refs/apple-libpthread --root-test
python3 tools/stage1-kernel/verify_stage1.py --board surface-pro-x2e --require-root
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case root-mount
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --with-k27 --with-root
python3 tools/surface-m2/tests/vhe_switch.py --cpu max --cpu max-v8 --cpu cortex-a76 --cpu neoverse-v1
```

[measured] `root-mount` 使用 BSD 内存设备。在没有父设备、没有注册 IOMedia 类且使用内存盘根设备的情况下，IOKit 没有待发布的介质。该处理只在测试构建中启用。阶段 1 确认设备名，2 表示 `vfs_mountroot` 成功，3 确认根节点、只读标志和文件系统类型，4 表示通过 VFS 从 `/probe.bin` 偏移 4092 读完 8 字节。宿主机将其与本次生成的随机值比对。QEMU 通过私有 Unix 套接字设置执行断点，在 `bsd_utaskbootstrap` 入口核对 PC、EL2t 及无 panic。三个反例分别验证损坏的镜像、残留的 RAMDisk 地址和使用默认加载器时均在退出固件服务前拒绝。

[measured] 数据盘不含可执行的用户空间。单独的延长运行中，首个进程初始化时 `amfi` 为空，在 `IOCurrentTaskHasEntitlement` 发生数据中止。挂载验收不包括 APFS、系统卷或用户态启动。另一项独立测试从 MMU 已关闭、`HCR_EL2=0x88000010` 开始，运行加载器原有的 `DarwinEnter` 汇编。四种 QEMU CPU 均切至 E2H=1、TGE=1、VM=0，保持 EL2h 和 x0。实机诊断确认交接后运行在原生 EL2。

## M2 独立屏幕诊断

[measured] `--checkpoint-test` 单独链接内部验证版 corecrypto 和 pthread，在 `setconf` 调用 `IOFindBSDRoot` 前同步打印结果并停机等待人工关机。它不装载根盘、KC 或用户态文件。使用原生 EL2 EFI，菜单默认进入 v1.3 探针，倒计时 10 秒。按 `2` 选择 M2。QEMU 中分别验证了超时回退和显式选择，保存屏幕到 `build/surface-m2/checkpoint.ppm`。观察器检查 EL2t、无 panic、根查找次数为零和控制台结论。

先构建上面的默认 EFI 和内部验证依赖。将 Linux 的 `kernel-surface-checkpoint.macho`、同名 `.crypto-hmac.json`、`License-corecrypto.txt` 和 `efi/` 按原目录放入 Mac 的 `build/surface-m2/`。使用实测 v1.3 版本的 M1。将 `M0`、`M1_V13`、`GTDT` 指向本机的三份 JSON。打包程序只在本地新建 `build/surface-m2/checkpoint/`，不覆盖旧目录，不部署到磁盘。前述内部使用许可同样适用。

```sh
# Linux
bash tools/surface-m2/prepare-kernel.sh --checkpoint-test build/surface-m2/k27
JOBS=8 bash tools/stage1-kernel/build-xnu-x1e.sh --surface-m2 \
  --verify-corecrypto refs/apple-corecrypto --with-pthread refs/apple-libpthread --checkpoint-test

# macOS
python3 tools/surface-probe/build.py --vhe
python3 tools/stage1-kernel/verify_stage1.py --board surface-pro-x2e --require-checkpoint
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case fallback
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case checkpoint
python3 tools/surface-m2/checkpoint.py --m0 "$M0" --m1 "$M1_V13" --gtdt "$GTDT"
(cd build/surface-m2/checkpoint && shasum -a 256 -c SHA256SUMS)
```

**实机冷启动 [measured]**　Surface 2076 的终屏显示 `SURFACE M2 PASS`、`CurrentEL=2 E2H=1 TGE=1 CPU=1 page=4096`、`arm_vm_init stage=3 crypto=4 GIC=1` 和 `CNTHP IRQ 26 count=13 CNTFRQ=19200000 Hz`。内核按设计停在查找根设备之前。关机拔掉外置盘后，机主确认 Windows 正常启动。实机 M2 至此通过，后续的挂载和 EL0 结果仍属独立的 QEMU 测试。

## 原生 AMFI 和 PID 1 的 EL0 验证

[measured] 数据盘对照缺少 AMFI。独立的 `--kc-test` 使用 k27 自身的扩展启动流程和静态信任缓存初始化，未链接前述验证库。保留 AMFI 依赖以及 Sandbox、Quarantine、EndpointSecurity、AppleSystemPolicy 等安全扩展后，内核注册了 AMFI 和 CoreEntitlements。观察器核对回调表地址所属的扩展、策略加载日志、corecrypto 启动自检和只读 md0 跨页读取。`amfi` 在 `load_init_program` 入口暂停，无外部信任缓存。

[upstream] `kc.py` 从上文锁定的 DroidVM 提交读取脚本，用分段请求获取 macOS 27.2 26B123 的清单及未加密 vma2 内核缓存。核对成员和解压摘要，最多链接两次并检查实际段地址。集合包含自编 XNU 和 14 个扩展，每个扩展的 `__TEXT_EXEC` 与来源逐字节一致。仅在临时 QEMU 设备树加入虚拟机身份和本地构建记录的摘要。

[measured] PID 1 测试额外要求 Mac 本机 26B131 的 `launchd`、`dyld` 和对应系统静态信任缓存。核对两个 arm64e 切片的 Apple 签名、标识符、摘要、清单和缓存成员关系，原样使用一个缓存模块。EFI 比较完整镜像与缓存，拒绝镜像损坏、缓存被改动及缓存缺失。未添加信任条目，未开启宽松启动。生成的头文件、两种 PID 1 EFI、内核集合、镜像和缓存仅供本地虚拟机测试，禁止提交、分发或写入 T5。

沿用上文基线及 `--root-test` 构建。将 Mac 的 `kc-test/kc27.bin` 和 `kc-test/SurfacePid1.h` 同步到 Linux 的 `build/surface-m2/` 下对应路径。再将 Linux 的 `kernel-surface-kc.macho`、`kc-test/{surface.kc,record.json}`、`efi-pid1/` 和 `efi-pid1-hcr/` 同步回 Mac。仅运行 `amfi` 时可省略 26B131 输入和两种 PID 1 EFI。

```sh
# macOS
python3 tools/surface-m2/kc.py fetch
python3 tools/surface-m2/tests/pid1.py

# Linux
bash tools/surface-m2/prepare-kernel.sh --kc-test build/surface-m2/k27
JOBS=8 python3 tools/surface-m2/kc.py build
bash tools/build-unixnu-efi.sh --surface-m2 --pid1-test
bash tools/build-unixnu-efi.sh --surface-m2 --pid1-hcr-test

# macOS
python3 tools/surface-m2/kc.py verify
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case amfi
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case pid1
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case pid1-hcr
python3 -m unittest discover -s tools/surface-m2/tests
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --with-k27 --with-root --with-kc --with-checkpoint
```

[measured] QEMU 11.2 三次独立启动均记录了 PID 1、104 次签名页检查，以及 18 至 19 个不同位置的 51 至 52 次系统调用往返。观察器用首个 EL0 返回地址和 `dyld` 入口确定加载基址，匹配 `svc #0x80` 指令、EL0 到 EL2 的异常和返回同一 ELR 的 ERET。`pid1-hcr` 另在退出 UEFI、关闭 MMU 和缓存后设置并回读 `0x88000010`，再执行正常的 VHE 切换并达到相同验收点。该测试只重现 HCR 初值，未模拟 Surface 固件或 GICv4。

[measured] 观测终点是签名的 `dyld` 在 EL0 运行。内核报告 `vm_shared_region_start_address() returned 0x1`。这张只读盘没有 dyld 共享缓存和完整系统卷，尚未证实进入 `launchd` 主函数或完成子进程回收，不能据此宣称 M3、桌面或实机通过。

此结论仅适用于 M2 的 Apple dyld 测试盘。[M3](surface-m3.md) 使用两个独立的静态测试程序，单独验证子进程的回收状态。
