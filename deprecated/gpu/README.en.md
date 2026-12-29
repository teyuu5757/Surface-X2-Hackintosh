# GPU routes we no longer use

[简体中文](README.md) · **English**

We went through four ways to have macOS use the Surface's Adreno X2-85. The fourth one is in use now (TurnipMetal, in [`drivers/gpu/turnip/`](../../drivers/gpu/turnip/)). The code of the ones before it is kept here for reference.

- **Nothing here is built or tested any more.** The paths in its scripts and tests are those from before it was moved.
- **The last commit that builds it is `7eb78fe` (27.3-0.0.23).** What the kernel had for these routes is gone from today's files and can be read there: `git show 7eb78fe:drivers/gpu/GpuTrial.h`, and `GpuDriver.h`, `GpuNative.h` and `MetalBridge.h` of the same folder.
- The records of each version are in the [changelog](../../docs/en/changelog.md) and in [GPU, display and startup time](../../docs/en/surface-m7.md).

## The four routes

The figures for dragging come from [`SurfaceDrag`](../../diagnostics/drag.m) on the Surface, which moves a window by itself for 15 seconds; the moments at which its path has the window stand still do not count. "1% low" is the frame rate of the slowest 1% of frames. All of it is measured unless it says otherwise.

| Route | Versions | Dragging, average | 1% low | Display | Outcome |
| --- | --- | ---: | ---: | ---: | --- |
| 1. Drawing on the CPU | before the GPU worked | not measured | not measured | 60 Hz | A desktop, but very slow |
| 2. GPU commands of our own | r1–rc5 | 1.1–1.9 FPS | — | 60 Hz | Dropped |
| 3. Metal translated to Vulkan | rc6–27.3-0.0.15 | 59.6 FPS (27.3-0.0.1)<br>119.5 FPS (27.3-0.0.7) | 38.5 FPS<br>93.2 FPS | 60 Hz<br>120 Hz | Smooth dragging, many pauses while browsing. Dropped |
| 4. TurnipMetal | since 27.3-0.0.16 | 119.7 FPS (27.3-0.1.2) | 106.2 FPS | 120 Hz | In use |

### 1. Drawing on the CPU

xnulinux's Metal front end over Mesa's renderer for the CPU (lavapipe). It does not touch the GPU, so it worked first, and later it was what the desktop fell back to when the GPU did not start. Its code is not in this repository. Since 27.3-0.0.20 nothing falls back to it any more.

### 2. GPU commands of our own: [`replay/`](replay/)

A Metal plug-in of our own turned Apple's shaders into a few fixed GPU programs. The kernel made the commands from templates checked beforehand and copied the results back.

- [measured] It drew correct layers on the GPU, but supported too few kinds of drawing. From rc3 to rc5, 87–97% of the passes were still replayed by the CPU, with a whole picture copied before and after each of them.
- [measured] Dragging averaged 1.13 FPS in rc1, 1.40 in rc3, 1.87 in rc4 and 1.33 in rc5. The GPU was fixed at 310 MHz then, but the replays and copies were what took the time.
- **Why it was dropped**: to become usable it would have needed a complete shader compiler and Metal driver written from scratch.

### 3. Metal translated to Vulkan: [`vulkan/`](vulkan/)

xnulinux's Metal front end turned Metal's commands into Vulkan, Mesa's open-source Adreno driver Turnip carried them out, and our kernel offered the same interface for submissions as upstream's. It began with the library as published; from 27.3-0.0.12 on it used the version rewritten by the library's author (GPL-2.0, a component of its own in [`vulkan/translator/`](vulkan/translator/)).

- [measured] In rc18 the GPU drew the whole desktop for the first time, since rc20 the Dock was right, and since rc23 ordinary apps used the GPU too.
- [measured] At 60 Hz, dragging was close to the display's rate from rc24 on (59.6 FPS). At 120 Hz it rose from 87.2 FPS (27.3-0.0.2, 572 MHz) to 116.4 (27.3-0.0.6) and 119.5 (27.3-0.0.7, 1350 MHz).
- [measured] While browsing, the GPU needed 9.4–12.9 ms a frame, against 4.9 ms while dragging. WindowServer copied many whole pictures for every frame and used up the 3–4 GiB of GPU addresses it had.
- [measured] The new library raised the usual rate while browsing from 60 to 89 frames a second (27.3-0.0.13). 27.3-0.0.14 removed the copies of videos, windows and images but was slower again; 27.3-0.0.15 brought the speed back, with icons in the menu bar still slightly wrong.
- **Why it was dropped**: the differences between Metal and Vulkan had to be patched one by one, and each repair tended to bring up the next. The fourth route makes commands by Metal's own rules and has no such layer.

[`diagnostics/`](diagnostics/) has the scripts that read the logs of these two routes.

### 4. TurnipMetal: in use

[TurnipMetal](https://github.com/yzddmr6/TurnipMetal) is a native Metal driver. It uses Turnip's command generation and shader compiler, but not the Vulkan interface, and it has its own code for memory and scheduling in the kernel. We ported it from the Adreno 830 to the X2-85.

- [measured] 27.3-0.0.20 drew the desktop with it for the first time, at only about 7 frames a second, because the CPU copied each picture from uncached memory. Since 27.3-0.0.21 the GPU copies them, and the desktop is smooth.
- [measured] 27.3-0.0.23: dragging at 119.5 FPS, 95% of frames within 8.7 ms and 99% within 9.4 ms. All 360 of upstream's test cases pass, 26 of them skipped as not supported.
- Dragging is no faster than with the third route, since both reach the limit of the 120 Hz display. The difference is in browsing and everyday use, which have not been compared with one and the same test.
- **To be solved: only one command ring can be used.** When the GPU switches between rings, 41 registers become 0 and everything drawn afterwards is empty; why is not known. So all programs wait in one line: a very heavy job holds up the desktop, and a GPU that hangs cannot be recovered by itself.
