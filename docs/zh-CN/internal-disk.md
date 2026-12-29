# 内置硬盘双系统

**简体中文** · [English](../en/internal-disk.md)

从 27.3-0.1.6 开始，可以把 T5 上的 macOS 装到 Surface 的内置硬盘上，和 Windows 并存。装好以后不需要接 T5。

**[实测] 2026-12-30 在 Surface 上装成功，不接 T5 也能启动。** 从菜单进 Windows、Windows 更新时的自动重启，还没在 Surface 上试过。

## 会动到什么

| 部分 | 会怎样 |
| --- | --- |
| Windows 的 C 盘 | 由 Windows 自己缩小约 152 GB，里面的文件不动 |
| Windows 的启动分区、恢复分区 | 不动 |
| 分区表 | 由 Windows 自己加三个分区 |
| 固件的启动顺序（BootOrder） | 不动 |
| 固件的启动项 | 多一个“Surface X2 Hackintosh” |
| T5 上原来的系统 | 不动，留作备用 |

三个新分区：启动（1 GB）、iSC（500 MB）、macOS 系统（150 GiB）。

## 准备

1. 备份 Windows 里的重要文件。
2. 看 Windows 设置里的“设备加密”。如果开着，先把恢复密钥存到别的设备。脚本遇到加密的 C 盘会停下。

## 步骤

1. **在 Mac 上准备 T5。** 更新 T5，读出它的系统，做成镜像，再把镜像、安装程序和 Windows 小工具放进 T5 的空闲区。
2. **在 Windows 里建分区。** 接上 T5，打开新出现的 `X2TOOLS` 盘，双击 `partitions.cmd`。核对显示的内容，输入大写 `YES`。
3. **从 T5 启动 macOS**，和平时一样。
4. **复制系统**，约 15 分钟。先看计划，再写入：

   ```bash
   cd /Library/SurfaceInstall && sudo ./install sums
   ```

   ```bash
   cd /Library/SurfaceInstall && sudo ./install sums --write
   ```

   最后出现 `PASS` 才算完成。中途停下不会影响 Windows 和 T5，重新执行即可。
5. **重启，还是从 T5 启动**，在菜单里按 `2`（internal disk）。第一次从内置硬盘进桌面后，就可以拔掉 T5。

## 平时怎么用

- 开机先出菜单。不按键，10 秒后进 macOS；按 `2` 进 Windows。
- Windows 自动更新重启时也会经过这个菜单。需要连续更新时，请在菜单里选 Windows。
- 如果哪次开机没有菜单、直接进了 Windows，在 Windows 里打开 `next-start-menu.cmd`，下一次就会回到菜单。建议把这个文件和同名的 `.ps1` 一起存到 Windows 桌面。

## 出问题时

- macOS 进不了桌面：重启，在菜单里选 Windows，或者接 T5 从 T5 启动。
- 菜单也出不来：关机再开，固件会按原来的顺序进 Windows。
- 想撤销：在 Windows 的磁盘管理里删掉三个新分区，再扩展 C 盘。

## 驱动怎样保证不碰 Windows

- 规则在 `drivers/storage/NvmeDisk.h` 的 `owned()` 和 `ask()`。能发给硬盘的命令只有六种，写命令只放行三个自己分区里的扇区。
- `tests/storage/nvme.cpp` 用独立记录的范围检查每一条写命令，越界就失败。`tests/storage/run_nvme.py` 在 QEMU 上确认其他区域一个字节都没变。
- `tests/system/run_internal.py` 让真正的 macOS 在虚拟机里执行安装，再单独从虚拟的内置硬盘启动。
