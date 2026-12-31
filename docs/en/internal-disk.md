# macOS and Windows on the internal disk

[简体中文](../zh-CN/internal-disk.md) · **English**

Since 27.3-0.1.6 the macOS from the T5 can be installed on the Surface's internal SSD, beside Windows. After that the T5 is not needed.

**[measured] Installed on the Surface on 2026-12-30, and it starts without the T5.** Going to Windows from the menu, and the restarts of a Windows update, have not been tried on the Surface yet.

## What is touched

| Part | What happens to it |
| --- | --- |
| Windows' C: | Windows itself makes it about 152 GB smaller; the files on it stay |
| Windows' start and recovery partitions | Nothing |
| The table of partitions | Windows itself adds three |
| The firmware's order (BootOrder) | Nothing |
| The firmware's entries | One more, "Surface X2 Hackintosh" |
| The system on the T5 | Nothing; it stays as a spare |

The three new partitions: start (1 GB), iSC (500 MB), macOS' system (150 GiB).

## Before

1. Back up the important files in Windows.
2. Look at "Device encryption" in Windows' settings. If it is on, save the recovery key on another device first. The script stops when C: is encrypted.

## Steps

1. **Prepare the T5 on a Mac.** Update it, read its system into an image, and put the image, the installer and two small tools for Windows into its free space.
2. **Make the partitions in Windows.** Connect the T5, open the new drive `X2TOOLS` and double-click `partitions.cmd`. Check what it shows and type `YES` in capitals.
3. **Start macOS from the T5**, as usual.
4. **Copy the system**, about 15 minutes. First the plan, then the writing:

   ```bash
   cd /Library/SurfaceInstall && sudo ./install sums
   ```

   ```bash
   cd /Library/SurfaceInstall && sudo ./install sums --write
   ```

   It is done only when it ends with `PASS`. If it stops on the way, Windows and the T5 are as before; just run it again.
5. **Restart, once more from the T5**, and press `2` (internal disk) in the menu. When the desktop has come up from the internal disk, the T5 can go.

## Every day

- A start begins with the menu. Without a key it goes on to macOS after three seconds; `2` starts Windows.
- When Windows restarts by itself for an update, it passes this menu too. Choose Windows there while it is updating.
- If a start had no menu and went straight to Windows, open `next-start-menu.cmd` in Windows; the next start is the menu again. Keep that file and the `.ps1` of the same name on Windows' desktop.

## If something goes wrong

- macOS does not get to the desktop: restart and choose Windows in the menu, or start from the T5.
- There is no menu either: switch off and on again; the firmware goes on to Windows in its old order.
- To undo it all: delete the three new partitions in Windows' Disk Management and extend C:.

## How the driver keeps away from Windows

- The rules are `owned()` and `ask()` in `drivers/storage/NvmeDisk.h`. Only six commands can reach the disk, and the one that writes passes only for sectors of our own three partitions.
- `tests/storage/nvme.cpp` checks every write against a record of its own and fails at the first one outside. `tests/storage/run_nvme.py` makes sure in QEMU that not a byte elsewhere has changed.
- `tests/system/run_internal.py` lets a real macOS run the installation in an emulator and then start from the emulated internal disk alone.
