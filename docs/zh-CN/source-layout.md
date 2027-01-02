# 源码布局

源码按操作系统的功能分目录：修 Wi-Fi 去 `drivers/wifi/`，修 GPU 去 `drivers/gpu/`，对应的测试在 `tests/` 下的同名目录。目录用途见 [README](../../README.md)。

M 编号只用于路线图、里程碑、Git 历史与标签，以及测试记录和历史文档。以下名字里的 M 编号没有改，因为改了会影响启动或旧日志的解码：启动参数、驱动标识、日志文件名，以及 `build/` 里的目录名。

## 从旧目录找到新位置

`git log --follow <文件>` 能看到搬迁前的历史。

| 旧目录 | 现在的位置 |
| --- | --- |
| `tools/surface-probe` | `diagnostics/surface-probe/` |
| `tools/surface-m2` | `kernel/`, `boot/` |
| `tools/surface-m3` | `userspace/`, `installer/`, `kernel/` |
| `tools/surface-m4` | `platform/smp/`, `userspace/`, `installer/`, `boot/` |
| `tools/surface-m5` | `drivers/usb/`, `drivers/storage/`, `drivers/display/`, `installer/`, `kernel/` |
| `tools/surface-m6` | `platform/`, `drivers/wifi/`, `drivers/bluetooth/`, `drivers/touch/`, `drivers/sensors/`, `drivers/display/`, `installer/`, `diagnostics/` |
| `tools/surface-m7` | `drivers/gpu/`, `drivers/display/`, `diagnostics/` |
| `tools/surface-m*/tests` | `tests/` |
| `tools/stage1-kernel` | `kernel/` |
| `tools/stage1-kc` | `kernel/`, `drivers/`, `third_party/snapdragon-hackintosh/stage1-kc/` |
| `tools/stage5-wifi` | `drivers/wifi/` |
| `tools/stage5-bt` | `drivers/bluetooth/bluetool/` |
| `tools/frame-pacing` | `diagnostics/frame-pacing/` |
| `tools/stage4-*`, `stage5-camera`, `macos`, `perf-suite`, `cdsp-npu`, `usb4` | `third_party/snapdragon-hackintosh/` |
| `patches/efi` | `boot/patches/` |
| `patches/xnu-*`, `patches/drivers/Arm*` | `kernel/patches/` |
| `patches/drivers/Ath12kWifi-*` | `drivers/wifi/patches/` |

## 跨功能的文件

- `platform/SurfacePlatform.cpp` 保管引导程序交接的内存表和共用时钟，并转交各驱动的日志行，别的驱动通过 `platform/Platform.h` 取用。
- `platform/SurfaceOff.cpp` 在关机的最后一步调用机器自带的固件。引导程序那一半是 `boot/OffStart.h`，两边共用 `platform/handoff/PowerOff.h`。`boot/StartClock.h` 把固件、菜单和引导程序各用了多久写进内核参数。
- `diagnostics/SurfaceJournal.cpp` 替 SAM、蓝牙、触控和无线检查写日志；这几项各是独立的驱动。第一份 `surface-devices-….log` 写到 512 KB 为止，每一行都在。写满以后轮流写 `surface-later-…-a.log` 和 `-b.log`，反复出现的固定行少得多：每份开头写一遍，出错的计数或状态变了马上写，其余有变化的最多 5 分钟一次（`diagnostics/Thin.h`）。事件总会写。从上一行开始数的量要由驱动自己拉长间隔，所以新的固定行要先看清它怎么数，再加进那张表。显卡驱动有自己的日志 `surface-gpu-….log`，从 27.3-1.1.19 起写满后同样轮流写 `surface-gpuon-…-a.log` 和 `-b.log`。日志只负责记录：已经在工作的驱动，绝不能因为一行写不进去就停下。
- `drivers/usb/SurfaceHost.cpp` 同时处理 USB 和启动盘的存储映射。
- GPU 分成两部分。`drivers/gpu/` 是 Surface 自己的驱动，`drivers/gpu/turnip/` 是移植过来的 TurnipMetal：
  - `SurfaceGPU.cpp` 是 GPU 的服务，启动它的工作线程；程序打开 GPU 也经过它。它链接在显示扩展里，因为两者共用 `Broker.h` 里的结构。
  - `GpuTrial.h` 负责上电、时钟、SMMU、GMU 固件、卡死后的恢复（`turnipRevive`）和关闭，`GpuMemory.h`、`GpuProtocol.h` 和 `GpuRegisters.h` 是它用到的页表、消息和寄存器表。`GpuDriver.h` 把它接到真实硬件上，写日志，并按负载和温度调频（规则在 `GpuScale.h`，可用的档位由 `GpuLadder.h` 决定）。
    - `GpuEase.h` 是均衡模式下 GPU 按需升降频的规则，开关 `debug.surface_gpu_ease`：0 关，50 到 150 开，数值是画面最多可以用掉可用时间的百分之几；27.3-1.1.12 起开机就是 100。不管画面来自哪个程序，只要一直有画面，就用能保持原来节奏的最低一档，最低 572 MHz：小画面要和最高频率时落在面板的同一拍，大画面最多晚一拍，而且要晚就都晚一拍，GPU 忙的时间不超过 60%。有画面比最近的都费时、有活一直不停、或者程序隔了一阵又交来第一个任务，立刻升到最高，保持 50 ms；很快又来，就每次加倍。没有画面的计算照旧用最高频率，做完 0.2 秒后降下来。`debug.surface_gpu_pictures` 和日志记下画面占用了刷新周期的多少、比面板的下一拍早多少结束、频率变了多少次、每次要多久。
    - `GpuOff.h` 让 GPU 没事做时自己断电（Linux 叫 IFPC），开关 `debug.surface_gpu_off`：0 是从不；100 到 20000 是空闲多少微秒后断电；1 是演习，不断电，只按放行的理由数谁来碰寄存器；2 是屏幕暗着、两秒没有任务时，把整个 GPU 按 Linux 的顺序停下来（放开 GX 等它断电，停住总线，再让固件睡；不去碰命令处理器），再像挂起恢复那样起来，这期间来的任务大约要等 30 到 40 ms（推断）。从 27.3-1.1.20 起它也并入两帧之间的断电：亮屏时每个空隙断 GX；黑屏时整个停下，起来后照旧在两帧之间断电（`debug.surface_gpu_off_dark`，每次启动都是 1）。取 100 到 20000 时，断电由 GPU 的固件来做，只在它启动时用一条消息告诉它，所以换成别的时间会在空闲时把它重启一次；关上再打开不用重启，只是用一张票让它保持供电。从 27.3-1.1.19 起默认是 300：桌面出来约 15 秒后（一个版本第一次开机时要等中断试用完，约 4 分钟），驱动自己演习一次：寄存器至少比对五次都一样，没有人没拿票就来，三道关口都放过人。演习时 GPU 一直有电，所以变了又变回来的寄存器是自己在变，那几位以后不再算数（最多四个寄存器，而且丢了还得看得出来）；中间有任务、连比二十次都没变回来的，算不干净。0x9e0d 的第 0 位从不比较：它是上一张画面的分块掩码，0 和 1 意思相同（Mesa 的说明）。这才在 GPU 空闲时把固件重启一次（约 80 ms）并告诉它：第一次启动时就说，它会答应，却几乎不做（27.3-1.1.19 实测）。之后看的是效果：任务之间的时间里 GPU 断电不到五分之一，日志就写 `NO EFFECT`，`debug.surface_gpu_offstate` 里是 `effect=2`（1 是有效），并再重启固件，最多三次。演习不干净，或者 GPU 挂起过一次，这次开机就一直供电，除非有人手动先写 0 再写一个数：那样会重新演习。性能模式下保持供电。有人手动写了开关就立刻照办，不再演习；启动参数 `surface_gpu_off=0` 则完全不告诉固件。画面每一步都来、又几乎占满一步的时间时，GPU 保持供电（`debug.surface_gpu_off_steady`）。处理器去读一个已断电部分的寄存器，可能让整台机器停住，所以所有访问都经过同一道闸，拿到固件确认过的保持供电票才放行。没有票的访问不会执行，只记数，并且本次启动内不再断电；GPU 挂起、固件拒绝或不回答、寄存器和原来不一样，也都这样处理。打开期间盘上留一个字，（`/var/log/surface-gpuoff-<版本>.txt`）。如果一次开机没收回它就结束了，下次开机会查原因：内核崩溃时有处理器正在碰可能断了电的 GPU 寄存器，这个版本就一直供电；是别的崩溃，不算；没有留下崩溃记录，也可能是用户按了电源键，连续三次才算。任务来时 GPU 若断着电，会丢掉第一次写入，约 0.25 ms 后才醒来；`debug.surface_gpu_off_nap`（每次启动都是 150）让处理器在其中这么多微秒里不去问。使用期间，趁没有任务时比对驱动设过的寄存器，起初每秒一次，以后每分钟两次；一分钟里一次都没比成，也会停用。结果看 `debug.surface_gpu_offstate`，日志里列出每个不同的寄存器。
  - `Broker.h` 把桌面的每一帧从显示驱动交给 GPU，再交给屏幕。`FrameClient.h` 让 SurfaceDrag 读取每一帧到达屏幕的时间。
  - `X1ECpuMetal.cpp` 向系统登记显卡，写明由哪个驱动绘制。
- `drivers/gpu/turnip/` 把 [TurnipMetal](https://github.com/yzddmr6/TurnipMetal)（1.2.0，提交 13d1782；BSD-2-Clause-Patent，内核部分和 Mesa 补丁为 MIT）编给 Adreno X2-85：
  - `pin.toml` 记录三个上游提交：驱动和着色器编译器所用的 TurnipMetal，内核部分所用的 TurnipMetal（目前是同一个提交），以及内核核心所配的硬件驱动 [onepluspad-2pro-macos](https://github.com/yzddmr6/onepluspad-2pro-macos)（提交 c19de4b，MIT，为 Adreno 830 写的）。
  - `patches/` 把芯片从 Adreno 830 换成 X2-85，并让上游的测试能在 Mac 上运行。`hardware/` 换成 Surface 这颗 GPU 的命令环和地址布局。
    - `patches/0013` 让计算核函数通过纹理单元读取只读缓冲区，最快约两倍。补丁开头写明什么时候可以这样读，不满足就照旧按地址读。给某个程序设置环境变量 `TURNIPMETAL_BUFFER_VIEWS=0`，就只对它关闭。`diagnostics/gpubuffers/` 用随机核函数比较两种读法。
    - `patches/0014` 把编译器的标识放进每个着色器的键里。Metal 存在硬盘上的缓存自己分不清两个编译器，换了编译器后会拿到旧编译器的代码，反过来也一样。`diagnostics/gpucache/` 用两个驱动互相检查，也检查二进制归档。编译器有改动的驱动，安装前要先运行它。
    - `patches/0020` 让上游的测试程序可以使用系统还没有启用的驱动：`TURNIPMETAL_DRIVER=/Library/GPUBundles/NAME.bundle`，同时在 `/System/Library/Caches` 放一份同名的。
    - `patches/0021` 在存下来的着色器代码不能用时写明原因。以前这类失败一律报成“内存不足”。
    - `patches/0022` 把程序交来的每个任务告诉 Surface 的驱动。隔了 150 ms 以上才来的第一个任务会立刻把 GPU 时钟升到最高，50 ms 后再由负载决定（`GpuScale.h` 的 `lifts`）。桌面自己的任务不会。
    - `patches/0034` 同时告诉驱动这个程序自己有多久没交任务。在此之前，150 ms 是把所有程序合起来算的；影片一直在交任务，所以旁边别的程序的第一个任务从来不会升频。
    - `diagnostics/gpusurfaces.mm` 检查表面的内容是否完好：内核会在停顿之后、内存紧张时、主人放手时收回表面的内存页，再交还给 GPU。
  - `SurfaceTurnip.cpp`（以及 `SurfaceTurnip.h`、`X285Lists.h`、启动自测 `RingChecks.h`）在 GPU 上电之后接手：换到核心的页表、装微码、启动命令环和核心。GPU 卡死时由 `halt` 和 `revive` 让核心停下、再接着跑。
    - `Doze.h` 管谁能用 GPU、暗屏时什么时候能把它停下来：有任务的程序先登记、再看 GPU 是否睡着，服务线程的先后正好相反。`tests/gpu/doze.cpp` 用同一份代码，把最多五个线程的步骤按所有可能的先后顺序都走一遍；`test_doze.py` 还会故意改错它，每个错误都必须被发现。
  - `build.py` 在 Mac 上编译驱动包、上游的测试程序和 `SurfaceTurnip.app`（`tool.m`），`build.py rings` 运行命令环的测试。`kernel_objects.py` 把内核部分编成目标文件，由 `kernel/collection.py` 链接进显示扩展。
  - `microcode.c` 和 `build.py microcode` 在 Mac 上用 Mesa 的模拟器执行命令处理器自己的微码，检查它怎样处理我们的初始化包和寄存器清单。微码和它的反汇编不进仓库。
  - 命令环能不能切换由 `drivers/gpu/RingTrial.h` 逐次启动记在磁盘上（`/private/var/log/surface-rings-<版本>.txt`）：和桌面一起运行一分钟并切换 200 次才算可用。GPU 启动时失败，下次开机就改回一个命令环；启动成功以后出事，第二次才改回。
  - GPU 每画完一个任务会发一次中断。以前驱动不接中断，每 1 到 4 毫秒看一次；一个程序的画面要等另一个程序画完时，这段时间就白等了。现在的步骤在 `drivers/gpu/LineTrial.h`：
    - 桌面出现 5 秒后开始接收，但先只记录中断来的时间，以及原来的查看晚了多少；10 秒后才依靠它。
    - 中断不来、漏掉太多、无故不停地响，或者机器在试用时意外停机，就退回定时查看。结果记在 `/private/var/log/surface-gpuline-<版本>.txt`。
    - `sysctl debug.surface_gpu_interrupt` 可以看状态，管理员写 0 或 1 可以在两种方式之间切换来比较。启动参数 `surface-gpuline=0` 完全不用它。
  - `drivers/gpu/GpuNote.h` 是 `sysctl debug.surface_gpu_now`：驱动设定的频率、最高允许的频率、GPU 累计工作的微秒数和温度，任何程序都可以读，读它不碰硬件。
    - 处理中断的代码在 `SurfaceTurnip.cpp`，步骤参照上游的 `A830Irq.cpp`。
  - `drivers/gpu/FarMemory.h` 给 GPU 分一份系统缓存，并让它的 SMMU 提前读页表，做法与 Linux 对这颗芯片的设置相同。两项每次开机都是关的，管理员不开就完全不碰相关寄存器。在 27.3-1.0.8 上头两次尝试都让 Surface 重启，所以现在一次只碰一个寄存器：
    - 向 `debug.surface_gpu_far` 写 1 到 8 的数字，只读取对应的那一个寄存器或系统缓存的那一个份额（从 27.3-1.0.15 起，一个份额只占一个数字，结果里有大小和状态）；读取它可以看到上一次的结果。碰寄存器之前，这一步已经写进日志并落盘，所以重启之后，日志里最后一行 `M7 far next` 就是出问题的那一个。这一行没能落盘时，这一步就不做。
    - `sysctl debug.surface_gpu_prefetch=1` 打开提前读页表，要先做第 1 步。`debug.surface_gpu_cache=1` 打开 GPU 的份额，`=2` 连页表读取的份额也打开；还没有看过这两个份额时，它会先自己看一遍（第 2、3 步）。从 27.3-1.0.15 起，日志落盘之后它会自己变成 2，启动参数 `surface_gpu_cache=0` 可以让它保持关闭。份额的表由平台驱动写（`platform/SystemCache.h`），它在写每个寄存器之前都会先问一声。写 0 关闭。读取可以看现状；-1 表示被拒绝，原因以数字写在 `surface_gpu_far` 那一行里（含义见文件里的 `Why`）。
    - `sysctl debug.surface_gpu_price=1` 开始统计把一个任务交给 GPU 要花处理器多少时间，`=0` 停止，读取可以看到结果：途中每把锁等了多久、拿了多久，每个寄存器花了多久，提交和中断各在哪个核上（`turnip/patches/0025`）。启动时是关的。
    - `sysctl debug.surface_gpu_most=N` 把 GPU 的时钟限制在九档中的某一档以内（1 是 310 MHz，4 是 760，9 是 1350，即不限制），用来量每一档的代价。启动时是 9。
    - `drivers/display/PanelShift.h` 每三分钟把整个画面移动一点，最多三个像素，减少 OLED 的损耗。这是 GPU 在为面板复制每一帧时做的，不为它写任何显示引擎的寄存器，鼠标指针跟着一起走。`sysctl debug.surface_shift=1` 打开，0 关闭，启动时是关的。
    - 与面板尺寸不同的画面：`drivers/display/FramePlace.h` 决定它放在哪里。较小的逐像素放在正中；如果系统给它在面板上的尺寸不同，GPU 在拷贝时缩放（`RingChecks.h`），没有 GPU 时由处理器缩放（`Stretch.h`）；指针所在的图层没有缩放器，由处理器缩放。其余为黑。`sysctl debug.surface_sizes=1`（只有 root 能改，每次开机都是关的）告诉系统显示器能缩放，系统才会提供更大的文字或更多空间；画面能否显示与它无关。日志会计数（`M7 turnip other`）。
  - `driver.sums` 是驱动包各文件的校验值。驱动有自己的编号（`platform/Version.h` 的 `SURFACE_DRIVER_ID`），只有文件变了才换编号，并同时更新这份校验值。
- `diagnostics/turnip_report.py` 读 GPU 的日志和 `SurfaceTurnip.app` 的输出，`diagnostics/drag_report.py` 读 SurfaceDrag 的结果，`diagnostics/diskspeed.c` 测硬盘速度，`diagnostics/fill.c` 占满内存，`diagnostics/smallwork.c` 和 `smallwork_best.c` 测系统调用、新建线程这类小操作，`diagnostics/forget.c` 检查各核心有没有真的忘掉作废的地址，`diagnostics/gpuhang.m` 故意把 GPU 卡死，`diagnostics/deepfilm.m` 编码一段 10 位 HDR 视频并检查结果。`diagnostics/energy.sh` 在空闲、全部处理器和 GPU 有负载时读芯片的电量计数，也可以和电池的计量对比，`diagnostics/gpuwork.m` 是其中的 GPU 负载。
- `diagnostics/pages.c` 用很多线程核对内存的内容和写保护，改过内核的缺页或页表代码后要跑。
- `kernel/build-xnu-x1e.sh` 编译内核时在链接阶段合并小函数（`KERNEL_LTO=0` 关掉，只用来快速试编），再去掉没人使用的代码。必须保留的名字在 `kernel/keep-symbols.exp`，由 `kernel/keep-symbols.py` 生成；驱动用到新名字时，编译会报 “unresolved symbol”，把它加进去就行。
- `platform/QuietPace.h` 规定不能用中断的循环多久看一次：有事时照常，安静后放慢。
- `drivers/usb/UsbPace.h` 对插着设备的 USB 口做同样的事；macOS 一向设备要东西，就马上把循环叫醒。
- `platform/PaceSwitch.h` 是另外三个驱动怎样等待的开关，也能读出计数：`debug.surface_sam_pace`（`platform/sam/SerialPace.h`）、`debug.surface_buttons_pace` 和 `debug.surface_audio_pace`（`drivers/audio/SoundPace.h`）。0 是老办法，1 是默认，不用中断，2 用中断。
- `platform/Aoss.h` 向常开处理器发送消息。`platform/PowerLog.h` 只读取出供电芯片记录的复位原因，由 `diagnostics/SurfaceJournal.cpp` 写进日志。读供电芯片的步骤在 `platform/PmicRead.h`，它只能读，不能写。
- `drivers/buttons/` 是机身边上的三个按钮。`Buttons.h` 说明每个按钮在哪颗芯片的哪一位，以及怎样算按下一次；`SurfaceButtons.cpp` 把音量加减交给系统。电源键只有在打开休眠时才交给系统（`debug.x1e_sleep_enable`；从 27.3-1.1.21 起由启动参数 `x1e-sleep=1` 默认打开）；睡着后由它唤醒，见 `WakeKey.h`。
- 睡眠中的电池：`drivers/battery/SleepLook.h`。睡着以后系统什么都不运行，所以由查看电源键的那个核心顺便问 SAM 电量：入睡两秒后问一次，以后每五分钟一次，问的时候中断关着，不叫醒任何东西。没接充电器而且只剩 5%，或者七分钟没有回答，就叫醒系统；前一种情况走 macOS 自己的关机，和用户自己选“关机”一样，应用可以先保存；90 秒后还没关完的，由内核按顺序结束。这需要用户会话里的 `surface-rotation` 得到一次允许：`surface-rotation ending ask` 会弹出询问，`ending` 显示现在的状态；没有允许时只做内核那一半。`platform/SleepHold.h` 让机器先不睡、只关屏幕：这次开机还没试过这条路时、试用中的新版本还没有人确认时，以及 USB 或雷电的外接硬盘正在使用时（先推出再睡）。`pmset -g assertions` 里能看到原因，这时按电源键也不会睡。`debug.surface_nap` 显示查看的结果；`debug.surface_nap_every`（秒）和 `debug.surface_nap_limit`（百分比，0 表示不叫醒）供测试用，重启后恢复。
- 电池由 SAM 读取。`platform/sam/Sam.h` 是协议，`drivers/battery/Charge.h` 是规则，`platform/sam/SurfaceSAM.cpp` 把结果交给系统：
  - 每 0.5 秒只问一次充电器，每 3 秒读一次全部数据；充电器插拔后立即重读，之后 15 秒内每秒读一次。
  - 看得见的变化立刻告诉系统，电压和电流每 30 秒更新一次。系统的电源服务需要的电池包数据也由它提供，都来自 SAM；序列号不外传，只换成一个无法直接读出原号的标识。
  - SAM 会把传感器的名称告诉我们，名称里带“bat”的那个当作电池温度，没有就不提供。
  - 不接电源且只剩 2% 时，`platform/EndNow.h` 让内核正常关机：结束程序、写完数据、卸载磁盘。开机头两分钟不会触发。`sysctl debug.surface_lowest` 可以看或改这个百分比，0 表示关闭，重启后恢复为 2。
  - 电池的属性里有一项不是 Mac 上的：`FullEnergyMilliwattHours`，充满时的能量，用来把百分比换算成瓦。
  - 在 macOS 设置里选的充电上限：系统的电源服务会找一个 `AppleSMC`，把百分比写给它。`drivers/battery/SurfaceSMC.h` 就是这个服务，键在 `SmcKeys.h`（参照 onepluspad-2pro-macos，BSD-2-Clause-Patent），Apple 那个类的布局在 `AppleSmcABI.h`；`ChargeLimit.h` 是告诉 SAM 的规则，`ChargeDesk.h` 让系统的那次询问等到 SAM 有了结果再回答（最多 3 秒），因为系统被拒绝一次后，这次开机就不再问。SAM 只接受 50 到 80，所以 macOS 里的 85、90、95 会被拒绝。`debug.surface_charge`：1 会告诉 SAM，27.3-1.1.13 起每次开机都是 1；root 写 0 就只问 SAM 现在怎么充电。第一次的回答先存到硬盘才会发送任何东西；发送后再读一遍，没有生效就把原来的状态发回去。
- 键盘盖也在 SAM 后面。`platform/sam/Cover.h` 判断盖子在不在、读取键盘和触控板的描述并接收它们的报告，`drivers/cover/CoverDevice.h` 把两者作为 HID 设备交给系统，`drivers/cover/CoverMail.h` 传递大写锁定灯的状态。都由 `SurfaceSAM.cpp` 的线程执行，因为只有它和 SAM 通话。
- 风扇由 SAM 自己按机身温度控制，约 40 °C 开始转，约 39 °C 停。`platform/sam/Sam.h` 里的 `Fan` 读取转速，并在每次开机时把性能档位设成“平衡”。管理员可以用 `sysctl debug.surface_fan` 看转速或换档位。我们从不要求最低转速，低负载时风扇可以停转。
- 开机时间也来自 SAM。内核每次都从一个固定日期开始计时，`Sam.h` 里的 `Calendar` 在开机约五秒时读一次 SAM 的时钟（UTC，关机时也走）并设好系统时间。只读不写；已经由网络或用户设过的时间不会改。
- `diagnostics/power_report.py` 翻译供电芯片的日志。
- `drivers/audio/` 是声音：`SurfaceAudio.cpp` 是内核驱动，`AdspStart.h`、`AdspLink.h` 启动音频处理器并与它通信，`SoundEngine.h` 是播放和录音，`Codec.cpp` 是功放和麦克风，`hal/` 是系统的音频插件：`Loudness.h` 提升音量并限幅，`Voice.h` 有均衡器、三个频段各自的限幅器，以及带抖动的舍入。有了数值它才工作：由 root 给出（`debug.surface_voice_values`，格式和限制见 `SoundVoice.h`），或者开机时从 `/private/var/db/surface-2076/voice.txt` 读取。`debug.surface_voice=0` 随时回到原来的声音。`userspace/soundcheck/` 负责得出这些数值：`SoundCheck.m` 用机内麦克风测量扬声器，`fit.py` 在 Mac 上算出均衡并核对，`sound.sh` 让人在新旧两种声音之间挑选，`voice.sh` 负责设置、保留和取消。
  - 原厂音效：`hal/FactorySound.h` 按厂家给内置扬声器调好的参数播放，处理由我们自己写。每次开机都从原来的声音开始；`debug.surface_sound_factory=1` 打开，0 关闭，任何用户都能改，不用密码；控制中心负责切换，也由它记住选择。参数放在 `/private/var/db/surface-2076/factory.dat`，没有参数就是原来的声音。`factory/install.sh` 把参数放进去：`factory/FactoryReader.m` 在本机上从它自己的 Windows 里读出参数，型号由 Windows 自己的安装日志确定。读出一次以后就不再需要 Windows：留好 `factory.dat`，重装系统后把它放在 `install.sh` 旁边，或者运行 `install.sh 文件`。仓库里没有厂家的任何数值。root 可以用 `debug.surface_voice_factory` 在运行时换参数，并看到有多少帧经过了原厂的滤波器；`sound.sh compare` 让人在原厂音效和现在的声音之间选，两边一样响。`hal/Loudness.h` 的低频切除、12 dB 提升和上限不管参数怎么写都有效，低音也不会比不开它时更响。
- `drivers/sensors/` 通过音频处理器读传感器。`SensorHost.h` 和 `SensorFiles.h` 提供它要的配置文件，`pack.py` 打包这些文件，`SensorStream.h` 负责找到一个传感器并要数据：
  - `LightSensor.h` 是环境光和颜色。
  - `MotionSensors.h` 是加速度计、陀螺仪、磁力计、重力和朝向。加速度计一直低速运行；其他几个开机时各试一次并把结果写进日志，之后只在有程序读取时才打开。
  - `MotionReport.h` 和 `MotionDevice.h` 把它们作为一个标准的 HID 传感器设备交给系统。macOS 没有给 Mac 应用读取这些传感器的专用接口，能读 HID 传感器的程序可以用。`diagnostics/motion.c` 显示实时数值。
- 自动旋转分三步。`drivers/sensors/Posture.h` 判断屏幕哪条边朝上，`userspace/rotation/` 里的后台程序请 WindowServer 旋转画面，再把当前角度告诉驱动。
- `userspace/quit/` 是一个很小的服务：关机时结束两个不理会退出信号的系统小程序，省下 5 秒（27.3-0.10.30）。之后再看 `milod`、`mlhostd` 和 `akd`：收到信号一秒半后仍然在、最后一秒里什么都没做、也没有在等硬盘的，就提前结束，不等 launchd 的 5 秒。
- `userspace/tidy/` 是一个很小的任务：每天一次，删除 `/private/var/log` 里驱动的旧日志。最近 60 次开机的和 30 天以内的都会保留（27.3-1.1.3）。
  - 旋转后的画面和触摸位置由 WindowServer 处理，所以触摸驱动始终报告面板自己的坐标。
  - 画面倒过来时左右声道对调；横着拿时始终是左边的音量键加大音量，竖着拿时是上面的那个。
  - 手动旋转过的画面会保持，直到换一个方向拿。`surface-rotation lock` 锁定，`unlock` 解锁，`status` 查看状态，`turn 90` 手动旋转。
- `drivers/camera/` 是摄像头：`SurfaceCamera.cpp` 是内核驱动，`CameraBoard.h` 管供电、指示灯和控制总线，`CameraPath.h` 接收图像，`CameraTake.h` 连续取帧和曝光，`SurfaceISP.c` 处理图像，`cmio/` 是给 App 用的扩展。`module.py` 从机主的微软驱动包里读出摄像头设置。
- `platform/HardBoard.h` 是这两个驱动共用的硬件接口，`platform/DataFile.h` 读取固件文件。它们沿用国光 eaa3489 的协议和顺序，各文件开头写明出处和 X2 的不同。
- `diagnostics/SurfaceLab.cpp` 和 `diagnostics/lab/` 只供开发：让程序通过网络逐步试硬件。只有 27.3-0.1.9 的内核里有它，之后的内核都没有，有测试检查。
- `drivers/storage/` 有两部分。`StorageMapper.inc` 和 `Media.h` 属于启动盘 T5。其余属于内置硬盘：`DiskBoot.h` 在引导程序里向固件问出它的位置，`NvmeStream.h` 给它建单独的内存权限表（用 `drivers/wifi/WifiSmmu.h` 的步骤），`NvmeDisk.h` 负责和它通信，并找出哪些分区是我们自己的（规则和命令清单都在这里，只有这些分区能写），`DiskRequest.h` 判断系统的请求能不能受理，`DiskLanes.h` 把请求分成同时进行的多条命令并保证先后顺序，复制数据和答复系统的活由帮手线程分担，`DiskBoard.h` 是这台机器上的寄存器和内存，`SurfaceNVMe.cpp` 是驱动，把硬盘交给系统，也负责从它启动。它和 Wi-Fi 共用的命令队列由 `platform/Shared.h` 里的 `SmmuTurn` 管理。`tests/storage/run_nvme.py` 让同一份代码在 QEMU 里读写一块虚拟硬盘。
- 安装到内置硬盘：`installer/disk_layout.py` 定义三个分区，`installer/internal_image.py` 和 `apfs_ids.py` 从 T5 的系统做出带新标识的镜像，`installer/external_parts.py` 把它放进 T5 的空闲区，`installer/internal/` 是在 Surface 上运行的安装程序和两个 Windows 小工具。`boot/OwnPartition.h` 和 `OwnStart.h` 让菜单认出自己的分区并登记启动项。`tests/system/run_internal.py` 在虚拟机里走完整个流程。更新已装好的系统时，`installer/start_update.py` 打包新的启动分区，`installer/internal/start.sh` 在 Surface 上核对显卡驱动后写入。说明见[内置硬盘双系统](internal-disk.md)。
  - 试用新版本：`boot/TrialStart.h` 在引导程序里决定用 `\EFI\UniXNU` 还是 `\EFI\Trial`，每个新版本只启动一次；`installer/start_update.py --trial` 打包两个版本；`platform/SurfaceOff.cpp` 里的看门狗让没人确认的版本重启。`tests/system/run_internal.py trial` 在模拟器里检查将要写入的镜像。
  - 内核崩溃的记录：启动分区里有一个预先占好位置的文件 `LASTWORD.LOG`。内核崩溃时，`drivers/storage/LastWords.h` 直接把最后的日志写进去，不经过文件系统，也不会写到别处。`installer/last_words.py` 制作这个文件并读出记录；`diagnostics/crash.c` 让系统故意崩溃一次，用来检查。
  - 硬盘的健康状态：`sysctl debug.surface_disk_health`（`HealthNote.h`、`DiskHealth.h`），有温度、已用寿命、备用块、错误、通电时间和写入总量，没有序列号，任何程序都可以读。有人读过，驱动才在没有别的命令时问一次硬盘，至少隔 10 秒，而且不等回答，读写照常进行。硬盘拒绝、不回答或答得不对，这次开机就不再问，也不影响读写。
- `deprecated/gpu/` 是已弃用的 GPU 路线，不编译也不测试，见[那里的说明](../../deprecated/gpu/README.md)。其中 `vulkan/translator/` 是 GPL-2.0。
- `drivers/video/` 是视频单元（27.3-0.3.1）：`VideoPower.h` 是供电和时钟，`VideoStart.h` 是它能访问的内存和固件的启动，`VideoRoom.h` 给同时解码的每段视频分配地址，`PictureCopy.h` 让几个线程一起复制大画面，`HeldSurfaces.h` 在播放期间留住目标画面，`VideoEngine.h` 是编解码会话（来自上游，换掉了和芯片有关的部分），`DeepEncoder.h` 是 10 位画面的排列和颜色（27.3-0.10.25），`SurfaceVideo.cpp` 是驱动。`helper/` 编译上游的用户态服务。固件由 `installer/video.py` 打包，`installer/internal/video.sh` 安装或撤掉。`tests/video/Machine.h` 是芯片模型，碰到没有供电或时钟的寄存器就判失败。打开和关闭动画时，内存在锁外面由几个线程准备和归还（`VideoEngine.h` 的 `DmaMemory`，补丁 0004），正在播放的不受影响；用户态服务里每段动画由自己的线程打开。
- `drivers/npu/` 是 NPU。内核部分：`NpuStart.h` 是编号和供电（启动流程与音频处理器共用 `drivers/audio/AdspStart.h`），`NpuLink.h` 是通信，`NpuCalls.h` 让多个调用同时进行，`NpuSession.h` 是一个程序的地址空间、借出的内存和调用，`NpuListener.h` 给 NPU 自己提供文件，`Wishes.c` 是上游对这些请求的回答，改正了一个数，`NpuDoor.h` 是程序的入口（沿用上游的接口，只允许 root），`AneDoor.h` 是系统看到的神经引擎和替它回答的服务的入口（27.3-0.5.0），`AneQueue.h` 在两者之间传递请求，`AneBoard.h` 是共享图片和事件，`SurfaceNpu.cpp` 是驱动，数据卷就绪后马上开始，`surface-npu=0` 关闭。`user/build.sh` 编译上游的库、NPU 上的运算模块和测试程序，以及我们自己逐步检查用的 `npu-check`。运算模块为 X2 改了两处：`user/floats.h` 不让向量单元的内部格式进内存（`floats.py` 检查编译结果），`user/patches/0001` 换了占用矩阵单元的方式。它还编译上游的两个服务：`x1e-npud` 占用 NPU，`x1e-aned` 代替 Apple 的神经引擎服务，改动在 `user/patches/0002`，启动项在 `user/services/`。`installer/ane.py` 打包这两个服务，`installer/internal/ane.sh` 安装或撤掉。`installer/npu.py` 打包，`installer/internal/npu.sh` 安装或撤掉。`tests/npu/` 有硬件模型 `Machine.h` 和模型里的 NPU `Programs.h`，`Kernel.h` 代替内核的接口。
- `drivers/usb4/` 是 USB4 和雷电硬盘，以及 USB 3 跟随插头方向：`Usb4Ports.h` 是两个 C 口的硬件表，`Usb4Phy.h` 是 PHY 的参数和顺序，`Usb4Router.h` 启动和停止路由器，`Usb4Trial.h` 是查看和试跑，`Usb4Link.h` 接通线路并读出对端设备，`Usb4Pcie.h` 启动隧道的 PCIe 端口并找出硬盘，`Usb4Disk.h` 和 `TunnelBoard.h` 把它接到 NVMe 驱动上，`Cable.h` 决定插上后自动做什么，`CableDisk.h` 是系统里看到的硬盘，`PlugLink.h` 向 SOCCP 处理器询问插着什么，`SurfaceUSB4.cpp` 是内核驱动，从内置硬盘启动时自动工作，查看和试跑只给 root 用。`firmware.py` 从 Surface 自己的 Windows 驱动里取出两个固件。可行性和后面的步骤见 [usb4.md](usb4.md)。
- `drivers/cpu/` 是 CPU 调频：驱动和自检（`SurfaceCPU.cpp`）、按负载选档位（`CpuScale.h`）、与电源处理器通信的协议（`Scmi.h`）。`CorePick.h` 让系统先用快的那组核心，并带有开关 `debug.surface_floor`：有画面时每组核心保持的最低频率，单位 MHz，每次开机都是 0，即照旧。设了它以后，一阵短活要再看一次才会升频（`debug.surface_floor_patience`，单位毫秒）；内核会告知有程序启动（`kernel/patches/surface-desktop/0044`），快的那组核心立刻升到最高；没设最低频率时也想这样，用 `debug.surface_clock_start`；`MemoryVote.h` 和 `MemoryClock.h` 在处理器忙时申请更高的内存频率。`ProcessorCache.h` 在开机时打开处理器的那份系统缓存。`HeatNote.h` 是 `sysctl debug.surface_heat`：处理器里最热的传感器，单位 0.1 度，任何程序都可以读，还不知道时为 −1。`ClockNote.h` 是 `sysctl debug.surface_cpu_clocks`：驱动给每组六个核心设定的频率，和温度、供电此刻允许的最高频率。`IdleClock.h` 是开关 `debug.surface_idle_clock`：一组核心都没有工作时立刻降到最低频率，由调度器告诉它；从 27.3-1.1.20 起开机约一分钟后自动打开，写 0 关掉。`UnusedParts.h` 在开机时关掉固件留着、平板却用不到的部件。
- `platform/SecureCall.h` 是请求安全世界的唯一方式，一次一个驱动（27.3-0.3.2）。
- `platform/Shared.h` 存放供调频使用的画面计数、磁盘请求计数和供电状态，`platform/Tsens.h` 读取芯片的温度探头。
- 蓝牙串口：`drivers/bluetooth/BluetoothSpeed.h` 把速度从 115200 提到 320 万波特，不行就退回，关机前调回原速；`BluetoothLine.h` 让发送和接收同时进行，并在芯片休眠时先唤醒再发。谁在用 2.4 GHz 由 `platform/Shared.h` 的 `air` 告诉蓝牙。
- 芯片电量计数：`platform/EnergyMeter.h` 读芯片自己的能量计数器，两次读数之差除以时间就是功率，接着电源也能读；`EnergySwitch.h` 是它的开关 `debug.surface_power`，每次开机都是关的。第一次由 root 打开，全部读取都通过后在磁盘上留下记号，以后普通用户也能打开，例如控制中心；只读这个名字不会打开它。只读，不碰旁边存放功率上限的那一块。第一次读每个位置之前，先把地址写进磁盘上的文件。
- 链路休息的比例：`platform/LinkSleep.h` 在大约二十秒内、以不均匀的间隔看 4000 次内置硬盘或 Wi-Fi 卡所在 PCI Express 端口的状态，给出每种状态出现的次数。`LinkSwitch.h` 是提问的入口：`sysctl debug.surface_links=disk` 或 `=radio`，只有 root 能用。提问之前不映射也不读任何寄存器；只读这个名字，得到的是上一次的结果。只读不写，每次看之前先确认端口的时钟在运行，第一次看每一页之前先在磁盘上的文件里写一个字。
- 试用字条：`platform/TrialNote.h`。驱动在做可能让机器停住的一步之前，先在磁盘上写一个字；下次启动看到这个字，就不再做这一步。核对通过以后，驱动还会说明：如果系统正常关机，字条应改成什么；内核宣布关机时写入，那时还没有卸载任何卷。这样，新版第一次启动后很快重启，不会被当成死机。处理器频率和内置硬盘用它，因为这两处原来会永久放弃。真的死机以后，处理器频率的驱动会再试一次，再失败则这一版不再尝试。
- 触控：`drivers/touch/Touch.h` 从面板的报告里取出每根手指，`TouchDriver.h` 交给系统。`Gestures.h` 只认一个手势：单指沿右边缘上下滑动调亮度；边缘上的点击和向里滑会把按下的时间和位置补给系统。`TouchPace.h` 决定多久看一次面板（有手指时 2 毫秒，否则 8 毫秒），以及出错后可以重新启动几次。
  - 驱动在 `SurfaceTouchScreen` 上公开一个数 `SurfaceTaps`：开机后一共放下过几次手指，没有位置，也不进日志。订阅它的程序会收到通知，屏幕键盘用它知道“刚刚有手指碰了屏幕”。
- `platform/LineTrust.h` 让 Wi-Fi、蓝牙和触屏用中断通知驱动，并核对中断是否可靠；不可靠时照旧定时查看。
- `drivers/wifi/WifiCountry.h` 从附近路由器的广播里得出国家码，再由 `surface_mhi.py` 交给无线组件。`WifiLink.h` 从网络的广播里看出它是第几代 Wi-Fi、频道多宽，只用于显示。`WifiScanCacheNotify.h` 来自国光的项目，在系统取走扫描结果后再通知一次。隔空投送的接口 `awdl0` 由启动参数 `x1e-awdl=1` 打开（`installer/desktop.py`）。
- 无线电在数据包之间是否打盹：`debug.surface_wifi_rest`，2 收发不多时就打盹（每次开机都是这样），3 只在黑屏时这样，0 从不，1 总是，-1 听 macOS 的。ath12k 收不到这个变化，在 Linux 里也一样；`surface_mhi.py`（`SLEEP`）把它转告固件，并让无线电在接入点的每个 DTIM 醒来，与 2026 年 7 月以后的 Linux 相同。`debug.x1e_wifi_stats` 的 `rest:` 一行写着固件被告知了什么。2 和 3 由 `RadioRest.h` 决定：连接已经稳定半分钟，并且连续三秒（黑屏时十秒）每秒收发不到 20 个包，无线电就可以打盹；收发多起来，或者屏幕开始点亮，就停止。`debug.surface_wifi_dark=0` 把两者都关掉。`RadioWatch.h` 在睡醒后的十分钟里看“已连接”的网络是不是真的通：一直有包发出去，却连续八秒什么都没收到，就先不让无线电打盹；再过十二秒还不行，就放弃这个连接，让 macOS 重新加入；45 秒内没有新连接，就把无线电关掉再打开，最多两次（`debug.surface_wifi_watch`，0 是不看，2 是当作什么都没收到，试一次，3 是任何时候都管）。别的时候只把这种静默记进日志。整机睡眠时无线电先关掉，醒来再打开（`debug.surface_wifi_sleep`，0 是不管它），`debug.surface_wifi_wake` 说明各用了多久。日志里记下这些事（`radiowatch`、`radiosleep`）、每次断线的原因（`radiolost`）、无线组件报告的错误（`radioword`，不含名字和地址），以及驱动的线程有没有停住（`radiostall`、`radiobeat`）。
- `drivers/display/SurfacePanel.cpp` 处理面板亮度和触控驱动的请求，与同一扩展里的显示驱动分开。
- 内屏的颜色：`userspace/color/SurfacePro13OLED.icc`，由 `installer/panel_profile.py` 从一张测量表生成。`surface-rotation` 在每个用户的会话里只选用它一次；之后用户自己换成别的，就保持用户选的。`surface-rotation color before` 退回原来的配置（Display P3），`color ours` 重新用这一份，只写 `color` 会说出现在用的是哪一份。
  - 数值从哪来：是微软给这个型号的典型值，包括三原色、黑和十级灰，不属于任何一台机器。实测（微软测的）：这些数值本身。由它们算出：从第 15 级起所有灰阶用同一个 2.229 次幂，误差在 2.1 % 以内；第 7 级时屏幕比它更暗。推断：它们描述的是未经校正的屏幕本身，依据是三原色与屏幕自报的数值（EDID）吻合。我们没有测过自己的屏幕。
  - 为什么不放微软自己的配置文件：那是微软的文件，不能转发；而且它们描述的是 Windows 校正以后的屏幕，用在这里也不对。
- 刷新率：`drivers/display/PanelRate.h` 在 60、90 和 120 Hz 之间切换。节能模式最多 90 Hz：驱动报出上限，`userspace/rotation/` 里的后台程序（`Capper.h`）请系统换模式，离开节能模式时换回。`PanelStill.h` 让静止的画面降到 30 Hz，并在每次开机时先验证；`PanelFollow.h` 让刷新率跟着内容变（开机时打开，`debug.surface_follow=0` 关闭），`FollowProof.h` 在每个版本第一次开机时验证一次，`FollowNote.h` 把结果记在盘上；`RateDriver.h` 决定什么时候做这些事。
  - 亮度：`Panel.h` 写面板并读回核对，`X1EBacklight.h` 是交给系统的亮度服务，也负责熄屏和重新点亮。点亮失败会一直重试。
    - `PanelLight.h` 是在 Surface 上量出的“档位 → 亮度”曲线。以前按正比换算，除了最高档都比系统要的暗，滑块一半时只有应有亮度的三分之一左右。
    - 滑块的 17 档由 `X1EBacklight.h` 的 `kSliderNits` 给出：从 2 到 600 尼特，正中间是 140，每一档的涨幅比前一档略大，看起来均匀。系统自己算的曲线在中间有一个拐点。
    - 亮度服务声明这块屏不参与省电（`energy-saving` 为 0）。否则自动亮度开着、环境又不亮时，系统会把滑块上限压到一半（电池）或三分之二（插电）。
  - 熄屏：`SurfaceScanout.h` 先把画面变黑并保留桌面，再把亮度降到 0；唤醒时先还原画面再点亮。
  - 颜色：`SurfaceDisplay.cpp` 报告面板自己的色域。`PanelColor.h` 接收夜览的调色矩阵，`X1EDpuPcc.h`（上游）换算，`DisplayEngine.h` 的 `tint` 写进显示硬件。没有开夜览就不碰这部分硬件。

## 上游代码

`third_party/snapdragon-hackintosh/` 是国光项目（eaa3489）中 Surface 尚未使用的部分。用到的目录已移进 `drivers/`、`kernel/` 等处，保留原来的许可声明；`drivers/wifi/patches/` 和 `deprecated/gpu/vulkan/translator/` 是 GPL-2.0，单独存放。合并上游时，Git 会按重命名找到新位置。

## 构建和检查一个候选版本

在仓库根目录运行，参数是候选目录，固件放在其中的 `firmware/`：

```sh
D=build/surface-m7/$(python3 platform/version.py)
bash scripts/release/kernel.sh "$D"
python3 drivers/gpu/turnip/build.py all
python3 drivers/gpu/turnip/build.py programs
zsh scripts/release/tests.sh "$D"
python3 drivers/gpu/turnip/build.py rings
bash scripts/release/usb.sh "$D"
```

写入启动盘的脚本含有磁盘标识，不进仓库。
