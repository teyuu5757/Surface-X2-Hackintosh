# Changelog

[简体中文](../zh-CN/changelog.md) · **English**

A version is `<macOS version>-<our port's version>`, for example `27.3-0.0.1`.

- The first part is the macOS that the version is built for and tested with. It changes only when we move to another macOS.
- The second part is ours. Every version that goes to the Surface gets a new number, also if it turns out not to work.
- The newest version is on top. Each entry says what changed, what was measured on the Surface, and what is not known. Something checked on a Mac alone is marked as such.

## 27.3-0.0.2 (2026-12-28)

**Wi-Fi: no connection after the start, or a slow one**

[measured] The system logs of 59 starts were read from the T5. In 33 of them the system's Wi-Fi service came before the interface, and none of these connected by itself. In the other 25, 24 did. Where it connected, every scan took more than 7 s, even one of a single channel.

- The driver told the system only once that the card is available, and too early. Now it repeats that after the interface is switched on.
- The card had another address at every start. The system did not know it again and waited 2 to 6 s longer, and the router saw a new computer each time. The address is fixed now. **So at the first start of this version the router sees a new device once more.**
- [inferred] Each scan also began one of all channels, to find the code of the country. Now a scan of a few channels goes without it, and it is not repeated within 10 minutes.

**Bluetooth: no devices found**

- [measured] Reception works: hundreds of advertisements arrive at every start. The search itself ran a dozen times in earlier builds and always ended in order, with no result. No device was in pairing mode then, so this does not show that it is broken.
- A command that the Bluetooth chip refused at every start is corrected. It tells other devices that this computer supports Bluetooth LE too.
- The log now has the length of each search, the number of results and the strongest signal.

**120 Hz**

- The panel is switched to 120 Hz during the start, and the real rate is measured. If it is wrong, the panel goes back to 60 Hz. The method is Guoguang's for 60 and 90 Hz. The values follow from what was measured on this panel: the pixel clock and the time of a line stay, only the blank lines are halved.
- System Settings offers 120 Hz and 60 Hz for the display.
- If the screen stays black or the machine resets, the next start stays at 60 Hz by itself. The change counts as good once the desktop has been shown for a minute. The boot argument `surface-hz=60` turns all of this off.

**Checked on a Mac**

- The change, the way back and panels that do not match, against a simulated panel. Not one register is written for a panel that does not match.
- The pace of frames and pointer, in a simulated desktop at 120 Hz.
- The other unit tests, the replay of the logs, and a rehearsal of the update of the startup disk and of going back to 27.3-0.0.1.

**Measured on the Surface** (one start, about 3 minutes)

- **Wi-Fi connected by itself**, 36 s after the start, and stayed connected. The soonest before was 52 s. The system's Wi-Fi service again came before the interface, which until now had never led to a connection. The scan before joining takes 0.17 s instead of 7.2 s.
- **The panel runs at 120 Hz**, measured as 119.73 Hz. Changing to 60 Hz and back in System Settings works. At login the system first went back to the 60 Hz it had saved, so 120 Hz has to be chosen once.
- **Dragging a window**: 86.6 FPS on average (59.5 at 60 Hz), but less even. 95 % of the frames came within 25.1 ms (17.1 at 60 Hz), and the slowest 1 % ran at 26.7 FPS (35.9 at 60 Hz). The GPU needs 9.5 ms for a frame, more than the 8.35 ms of 120 Hz.
- The Bluetooth chip no longer refuses the command.

**Not known yet**

- Whether the next start is at 120 Hz at once, and whether Wi-Fi connects by itself every time.
- The Bluetooth search. None was run this time.

## 27.3-0.0.1 (2026-12-28)

The first version under the new name and number. It continues from rc32.

**Changed**

- The boot menu shows `Surface X2 Hackintosh 27.3-0.0.1`.
- Logs, graphics plug-ins and test programs carry the version: `surface-gpu-27.3-0.0.1.log`, `surface-devices-27.3-0.0.1.log`, `SurfaceNative_27_3_0_0_1.bundle`. A further start of the same version gets a number at the end.
- The version is written in one file, [`platform/Version.h`](../../platform/Version.h).

Drivers and graphics are those of rc32.

**Checked on a Mac**

- Starting in QEMU, also from a USB disk, up to the point where the kernel takes over.
- Unit tests, the replay of the logs, and a rehearsal of the update of the startup disk and of going back to rc32.

**Measured on the Surface** (one start, about 2 minutes)

- It works as rc32 did, and all logs have their new names. The display was lit after 35.5 s. The GPU finished all 2,522 jobs, at 41.5 °C at most.
- WindowServer began using the GPU 1.3 s after the display was lit, as before rc32. The 3.6 s of rc32 did not come back.
- Dragging a window: 59.5 FPS on average, 35.9 FPS in the slowest 1 % (rc32: 29.7). Nothing in graphics changed, so this shows how much a run varies. The goal of 42.7 is not reached.

**Not known yet**

- Brightness by hand, sliding along the edge of the screen and the rotation gesture left nothing in the log. It cannot tell whether nobody tried or they do not work.

## Before 27.3-0.0.1

The project was called Snapdragon SurfaceDarwin until then. Earlier work was counted in milestones and release candidates. The names stay in the Git history, in the logs and in these records.

| Name | What it reached on the Surface | Record |
| --- | --- | --- |
| M0, M1 | Hardware inventory. A test program started from UEFI and found the processor at EL2 | [Starting and hardware checks](surface-probe.md) |
| M2 | The kernel's first output, with one processor core | [Kernel](surface-m2.md) |
| M3 | The first program ran from a RAM disk | [First programs](surface-m3.md) |
| M4 | All 12 cores, 12 GB of memory | [Processors and memory](surface-m4.md) |
| M5 | The macOS desktop from an external SSD, and a USB mouse | [USB and the startup disk](surface-m5.md) |
| M6 | Battery, touch, brightness, Wi-Fi; Bluetooth finds devices | [Battery, touch, Wi-Fi and Bluetooth](surface-m6.md) |
| M7, r1–rc5 | A first way to use the GPU, with commands of our own. Dragging reached 1.1–2.0 FPS, and it was given up | [GPU, display and startup time](surface-m7.md) |
| rc6–rc14 | The second way, through Mesa's Turnip: pictures drawn off-screen are exact | the same |
| rc15–rc21 | WindowServer on the GPU since rc18, the Dock right since rc20 | the same |
| rc22–rc27 | Dragging at 59.3 FPS on average, apps on the GPU, no more freezes | the same |
| rc28–rc32 | A driver of its own for each device. The display is lit after 33–36 s instead of 41 | the same |
| M8 | Sound and cameras: started on a branch, not merged and not in the table of what works | none yet |
