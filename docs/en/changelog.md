# Changelog

[简体中文](../zh-CN/changelog.md) · **English**

A version is `<macOS version>-<our port's version>`, for example `27.3-0.0.1`.

- The first part is the macOS that the version is built for and tested with. It changes only when we move to another macOS.
- The second part is ours. Every version that goes to the Surface gets a new number, also if it turns out not to work.
- The newest version is on top. Each entry says what changed, what was measured on the Surface, and what is not known. Something checked on a Mac alone is marked as such.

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
