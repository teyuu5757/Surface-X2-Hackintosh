<p align="center">
  <img src="docs/assets/snapdragon-x2-elite.webp" alt="A Snapdragon X2 Elite chip on its board, with lit traces on all sides" width="100%">
</p>

<h1 align="center">Surface X2 Hackintosh</h1>

<p align="center">
  Bringing native macOS to Snapdragon X2-powered Microsoft Surface devices.<br>
  <b>Native EL2: XNU itself runs at EL2, with no hypervisor below.</b>
</p>

<p align="center">
  <code>ARM64</code> <code>Snapdragon X2</code> <code>macOS 27</code> <a href="LICENSE"><code>BSD-2-Clause-Patent</code></a>
</p>

<p align="center">
  <a href="README.md">简体中文</a> · <b>English</b>
</p>

<p align="center">
  <a href="#at-a-glance">At a glance</a> · <a href="#native-el2">Native EL2</a> · <a href="#what-works">What works</a> · <a href="#performance">Performance</a> · <a href="#known-problems">Known problems</a> · <a href="#how-it-works">How it works</a> · <a href="#working-on-it">Working on it</a> · <a href="docs/en/changelog.md">Changelog</a>
</p>

---

macOS runs directly on the Surface, not in a virtual machine. The Surface starts Apple's open-source XNU kernel from its own UEFI, our drivers run the hardware, and the GPU draws the picture.

It now starts from the internal SSD to the desktop, beside Windows. The display, touch, automatic rotation, sound, cameras, Wi-Fi, Bluetooth, USB, Thunderbolt disks, the NPU, video in hardware, battery and fan work, and an ordinary USB-C dock can drive one external display. Sleep is allowed by default since 27.3-1.1.21 but still on trial, the keyboard cover has not been tried, and Thunderbolt docks do not work yet.

| | |
| --- | --- |
| **Test machine** | Surface Pro 13″, 12th Edition (SKU 2076) · Snapdragon X2 Elite, Adreno X2-85, 16 GB |
| **macOS** | 27.3 (26C60) |
| **Current version** | `27.3-1.1.22`, confirmed on the Surface |

> [!WARNING]
> This is still in development and has only run on one test machine. Do not install it on a computer you need, and do not try it on another model.

## At a glance

These are the results of 27.3-1.0.17, measured on this Surface on 2 January 2027; how, and compared with what, is under [Performance](#performance). What was not measured again names its version. Each is the best of several runs. The Geekbench scores are as the command line gives them; its website does not show the results of this machine.

| | Result |
| --- | --- |
| Start | the desktop **2.6 s** after the kernel starts |
| Dragging a window | **119.7 FPS** on average, **110 FPS** in the slowest 1% (120 Hz display) |
| Kernel | copies a process (`fork`) in **0.21 ms**, an M4 Pro in 0.43 |
| Internal SSD | reads **7.0 GB/s**, writes **5.6 GB/s** |
| Thunderbolt disk (27.3-0.9.52) | reads **3.0 GB/s**, writes **2.6 GB/s** |
| Video in hardware | decodes **210 frames** a second in 4K and **138** in 8K (H.264) |
| NPU | ready **0.9 s** after the kernel starts, reads the text in a picture in about **0.28 s** |
| Geekbench 7, processor | **2715** single-core, **16271** multi-core |
| Geekbench 7, graphics | **22281** in Metal |
| Power when idle (27.3-0.9.36) | **4.7 W** for the whole machine, with the display on |

## Native EL2

On an ARM64 processor an ordinary operating system runs at EL1, and a hypervisor one level above it, at EL2. Many ways to run macOS on ARM computers put it in a virtual machine, or run it on top of the vendor's hypervisor. This one does not:

- **XNU itself holds EL2.** The Surface's firmware hands the machine to the loader at EL2. The loader switches VHE on (E2H and TGE of `HCR_EL2`) and jumps straight into the kernel, never going down to EL1. All 12 cores start that way.
- **There is no hypervisor below and no other system beside it.** XNU and our drivers manage memory, interrupts, timers and devices directly, with nobody in between.
- **Otherwise it does not start.** If the firmware does not hand over at EL2, or the processor has no VHE, the loader refuses to load the kernel and goes back to the firmware.

What stays with the firmware is the secure world (EL3 and TrustZone): it is asked to start the other cores and to check the firmware of some units, as Windows and Linux ask it too.

The code is in [`boot/patches/surface-handoff/`](boot/patches/surface-handoff/) and [`kernel/patches/surface-el2/`](kernel/patches/surface-el2/); how it came about is in [Kernel](docs/en/surface-m2.md).

## What works

Everything here was seen on the Surface itself. "Not tested" means just that.

### Basics

| Feature | State | Details |
| --- | :---: | --- |
| Starting up | 🟢 | Works. From the internal SSD the desktop is there 2.7 s after the kernel has started, not counting the firmware and the loader. The menu at the start also has Windows; that choice is not tried on the Surface yet. See [macOS and Windows on the internal disk](docs/en/internal-disk.md) |
| Processor | 🟢 | Works. All 12 cores. The clock follows load and temperature, up to 3.42 and 4.03 GHz for the two groups of cores, and the faster group is taken first |
| Memory | 🟢 | Works. macOS gets 15.2 of the 16 GB: 13 when the desktop comes, and all of it about 3 seconds later. The rest belongs to the firmware and to other processors. "About This Mac" shows the 16 that are installed, and it swaps to the disk when that is not enough, up to about 32 GB |
| Graphics | 🟢 | Works. The GPU draws the desktop, apps and Safari's pages, and runs at 310–1350 MHz as needed. How pages look has not been checked one by one |
| NPU | 🟢 | Works. The system's Core ML calculates with it, and so does the model that reads text for searching photos. Recognising text takes about 0.4 s and Live Text about 0.5 s, with nearly the same results as an M4 Mac; very large letters are missed now and then. It is ready about 2 seconds after the start |
| Internal SSD | 🟢 | Works. Only our own three partitions can be written; the Windows partition is read-only |
| Fan | 🟢 | Works. The machine turns it by temperature, and it stops after a while without work |
| Battery and temperatures | 🟢 | Works. Charge level, capacity and cycles; a charger that comes or goes is seen within about half a second. With 2% left and no charger it shuts down, which was tried in the emulator only. The whole machine draws about 4.7 W idle with the display on, which would be about 11 hours; about 15 W with a film in 4K60, measured before the savings. It has not been run until empty |

### Display, sound and cameras

| Feature | State | Details |
| --- | :---: | --- |
| Internal display | 🟢 | Works. 2880 × 1920 at 120 or 60 Hz, at most 90 Hz in the saving mode. After a second without changes it goes down to 30 Hz, and back at once when something changes. Whether dark pictures flicker has not been looked at by itself |
| Brightness | 🟢 | Works. Follows the light in the room and can be adjusted by hand, from 2 to 600 nits |
| Touch | 🟢 | Works. Several fingers, up to 122 reports a second. One finger that slides up or down along the right edge sets the brightness, and a swipe up from the lower edge brings a hidden Dock. Gestures with two fingers and the pen are not tested |
| Automatic rotation | 🟢 | Works. The picture turns in all four directions, and the touches and the volume buttons with it. Upside down the left and right speakers change places, which has not been listened to |
| Motion sensors | 🟢 | Works. Accelerometer, gyroscope, compass, gravity and orientation, for programs that can read HID sensors |
| Location | 🟢 | Works. The position comes from Wi-Fi, and the time zone follows it. Nobody has looked in Maps yet whether it is accurate. There is no GPS |
| Speakers | 🟢 | Works. Left and right are correct. The loudness has not been compared with Windows |
| Microphones | 🟢 | Works. Recordings are raised by 16 dB; that level is not tested by itself |
| Cameras | 🟢 | Works. The front camera works in Photo Booth, and its light is on while it is in use. The rear camera has taken test pictures but has not been tried in an app |
| Video | 🟢 | Works. The chip's video unit does it, for QuickTime and Safari alike. It decodes H.264, HEVC, VP9 and AV1 up to 8K, up to 16 films at once; the CPU decodes the rest. It encodes H.264, HEVC and HEVC with 10 bits (HDR), the latter up to 4096 × 2160; the CPU encodes larger ones |
| Volume buttons | 🟢 | Works. The left one makes it louder, the right one quieter. The power button puts the machine to sleep and wakes it, and lights a dark display; holding it still switches the machine off |
| Sleep and wake | 🟡 | Works in part. With 27.3-0.9.42 it slept and woke ten times in a row. Allowed by default since 27.3-1.1.21 and still on trial, see [Known problems](#known-problems) |

### Connections

| Feature | State | Details |
| --- | :---: | --- |
| Wi-Fi | 🟢 | Works. Finds and joins networks, connects by itself after the start, and learns its country. A speed test gave about 836 Mbit/s down and 91 up, which the network limits as well. 8 GB sent from the Surface in one go arrived without an error. AirDrop is not tested |
| Bluetooth | 🟢 | Works. Tested on the machine by its user. The line to the Bluetooth chip runs at 3.2 Mbaud |
| USB | 🟢 | Works. Both USB-C ports work with the plug either way round. USB 3 runs at 10 Gb/s, and a T5 reads at 565 MB/s. A startup disk, a mouse, a keyboard and a USB-C adapter have been tried, other devices have not |
| Thunderbolt and USB4 disks | 🟢 | Works. In both USB-C ports a Thunderbolt 3 case works when plugged in, like any external disk: 2.5–3.0 GB/s reading and 2.6 GB/s writing. **Plug the disk in first and the rest after it**, for the reason under [Known problems](#known-problems). A USB4 case takes the same code, but none was tried yet |
| Network volumes and discs | 🟡 | Works in part. APFS, HFS+, FAT32, exFAT, UDF, ISO and all kinds of dmg images were tried, and reading and writing are right. NFS was tried on the machine itself, as server and client, and is right too. SMB has not been tried with a real shared folder yet |
| External displays | 🟡 | Partly works. With an ordinary USB-C dock or adapter in either USB-C port the display comes on with the start, extends the desktop and can change its resolution. It also comes back by itself when it is pulled and plugged while the system runs. The HDMI dock used for the tests has 4K at 30 Hz or 1080p at 120 Hz at most. Only this dock and one display have been tried, two displays at once do not work, and there is no sound through them yet |

### Not working yet

| Feature | State | Details |
| --- | :---: | --- |
| Keyboard cover and its trackpad | 🔴 | Does not work. The driver is written (27.3-0.9.0), but has not been tried on the Surface |
| Thunderbolt and USB4 docks | 🔴 | Does not work. Only devices with a disk in them are supported so far, see [Known problems](#known-problems) |

Sound, the cameras, automatic brightness, video in hardware and the NPU are installed only in the macOS on the internal SSD so far, not on the external one.

## Performance

These are the results of 27.3-1.0.17, measured anew on this Surface on 2 January 2027, with the charger plugged in. What could not be measured again this time names the version it is from. The figures of the M4 Pro come from a Mac and were taken earlier.

### Processor and kernel

| Test | 27.3-0.9.3 | Now | Change | M4 Pro |
| --- | ---: | ---: | ---: | ---: |
| Make a thread and wait for its end | 57.1 µs | **10.7 µs** | 5.4 × faster | 10.4 µs |
| Wake another thread and wait for its answer | 9.9 µs | **1.7 µs** | 5.7 × faster | 4.3 µs |
| Two programs, through a pipe and back | 11.4 µs | **3.65 µs** | 3.1 × faster | 4.6 µs |
| Open and close a file | not measured | **2.65 µs** | — | 2.8 µs |
| Start a small program and wait for its end | 1.04 ms (27.3-0.10.27) | **0.83 ms** | 20% less | 0.64 ms |
| Copy the running process (`fork`) | 1.87 ms (27.3-0.10.27) | **0.21 ms** | 9.1 × faster | 0.43 ms |
| One system call | 154 ns | **108 ns** | 30% less | 67 ns |
| Use new memory and give it back, for each 16 KB | 2.46 µs (27.3-1.0.15) | **0.77 µs** | 69% less | 0.6 µs |

Waking a thread, pipes, opening files and `fork` are faster than on the M4 Pro, and making a thread takes about as long. Starting a program and new memory take nearly 30% longer, a system call 60%. Of a system call the processor's own way into the kernel and back is only about an eighth; the rest is saving registers, signing and checking the thread's state, booking the time that has passed, and the kernel's own code.

Since 27.3-1.0.17 a page of memory has 16 KB, as on a Mac, instead of 4. The system keeps account of a quarter of the pages, which is why new memory and starting programs are faster. `fork` went from 0.38 to 0.21 ms, most likely for the same reason [inferred]. Making a thread has not become faster: the best is still 10.7 µs, but mostly it takes about 12, where it was between 11 and 12 before, most likely because each new thread has two pages of stack to clear, and a page now has 16 KB instead of 4 [inferred].

The best of the runs for both computers, here five minutes after the start. The tool is [`smallwork`](diagnostics/smallwork.c); making and waking a thread and starting a program are by [`smallwork_best`](diagnostics/smallwork_best.c), and `fork` by another small program.

What helped most:

- **Pages of 16 KB (27.3-1.0.17).** New memory takes a third of the time, and programs start 10 to 13% sooner.
- **Waiting no longer goes through the firmware (27.3-0.9.9).** Whenever a processor had nothing to do, the kernel asked the firmware to let it rest, and it took about 8 µs until it was back. Now it waits with an ordinary instruction.
- **Compiled the way XNU is written (27.3-0.10.9).** To save time, the upstream build script did not let the linker merge small functions. With that, everyday work of the kernel takes 11 to 20% less time.
- **SSBS is on (27.3-0.9.27).** Everyday work of the kernel takes 6 to 28% less time.
- **`fork` no longer waits for itself (27.3-0.10.29).** Parent and child write to the same pages of memory at once, and the one that came second used to go to sleep. Shell scripts take about a third less time.

### Starting and shutting down

| From | Before | Now |
| --- | ---: | ---: |
| the processor's reset to the kernel | 22.0 s | **15.9 s** |
| the kernel's start to the desktop | 22.2 s | **2.6 s** |
| the kernel's start to the NPU being ready | 90 s | **0.9 s** |
| choosing to shut down or restart to the system's end | 7.4 s | **2.9 s** (27.3-0.10.31) |

Starting was measured twice. In the first row the firmware itself takes 10 to 11 seconds, which differs from start to start, and the boot menu 3, so there is little left for us to change.

### Power and heat

With the display on and nothing going on. This needs the charger unplugged and was not measured again.

| Test | Before | 27.3-0.9.36 | Change |
| --- | ---: | ---: | ---: |
| The whole machine | about 6.9 W | **4.7 W** | 32% less |
| Fan | 3000 turns a minute, never stops | **stops after about 8 minutes** | — |
| Wakeups of the processors each second | about 6500 | **about 1060** | 84% less |

About 1.8 W of it comes from the PCI Express link to the internal SSD, which rests now when it has nothing to carry.

### Internal SSD

A Samsung PM9C1b with 512 GB. The first driver gave it one command at a time; now it works on up to 42 at once. It has no memory of its own, so it borrows 64 MB from the computer for its table of addresses, which made random reads more than twice as fast.

| Test | 27.3-0.2.4 | Now | Gain |
| --- | ---: | ---: | ---: |
| Read in order, 4 programs | 1035 MB/s | **6990 MB/s** | 6.8× |
| Read in order, 1 program | 991 MB/s | **5893 MB/s** | 5.9× |
| Written in order, 4 programs | not measured | **5620 MB/s** | — |
| Written in order, 1 program | 965 MB/s | **4917 MB/s** | 5.1× |
| Random reads of 4 KB, 32 programs | 30 MB/s | **1202 MB/s** | 40× |
| Random reads of 4 KB, 16 programs | 33 MB/s | **1000 MB/s** | 30× |
| Random reads of 4 KB, 1 program | 31 MB/s | **91 MB/s** | 2.9× |
| Random writes of 4 KB, 16 programs | 38 MB/s | **283 MB/s** | 7.4× |

The best of three runs one after the other, with two exceptions: random reads by one program are the middle one, and the line with four programs that write in order is from before. Reading in order is fastest in the first run and falls to 4.9 to 6.0 GB/s right after it. The test goes past the system's cache and uses a file of 2 GB; the tool is [`diskspeed`](diagnostics/diskspeed.c). It has not been compared with Windows.

### Thunderbolt disk

These are of 27.3-0.9.52 and were not measured again. A Ugreen Thunderbolt 3 case with a KLEVV C910 of 4 TB in it, on a link of 40 Gb/s.

| Test | Upper port | Lower port | The same case by USB 3 |
| --- | ---: | ---: | ---: |
| Read, 1 program | **2553 MB/s** | **2491 MB/s** | 585 MB/s |
| Read, 4 programs | **3041 MB/s** | **3042 MB/s** | 1020 MB/s |
| Written to a file, 1 program | **2576 MB/s** | **2376 MB/s** | not measured |

144 files had the sums that they have on the Mac. 4 GB in large files and 2000 small ones were written and came back the same after the disk had been connected anew.

### Graphics

[`SurfaceDrag`](diagnostics/drag.m) moves a window by itself for 15 seconds and records when each frame reaches the display. This is the best of three runs at 120 Hz. Both goals are the standard of Guoguang's project, scaled to 120 Hz.

| | Measured | Basic goal | Ideal goal |
| --- | ---: | ---: | ---: |
| Average | **119.7 FPS** | ≥ 109.3 ✓ | ≥ 118 ✓ |
| Slowest 1% of frames | **110.5 FPS** | ≥ 85.3 ✓ | ≥ 100 ✓ |
| 95% of frames within | **8.4 ms** | ≤ 10.5 ✓ | ≤ 8.75 ✓ |
| 99% of frames within | **8.5 ms** | ≤ 17.5 ✓ | ≤ 13.1 ✓ |
| Refreshes missed | **0.06%** | — | ≤ 0.5% ✓ |

In the other two the slowest 1% were at 82 and 110 FPS; the first run after a rest is often lower.

The desktop also gets ahead of a program that keeps the GPU busy. Before 27.3-0.3.0 all programs had to wait in one line:

| While another program keeps the GPU busy | 27.3-0.2.8 | Now |
| --- | ---: | ---: |
| Average | 12.9 FPS | **119.7 FPS** |
| Slowest 1% of frames | 10.9 FPS | **113.6 FPS** |
| From handing in a frame to seeing it | 232 ms | **13 ms** (27.3-0.10.31) |

What an interrupted program draws and computes is right in every byte. Of TurnipMetal's own 372 GPU tests only one fails, which is known.

The GPU itself has become faster, too:

| Test | Before | Now | Change |
| --- | ---: | ---: | ---: |
| Drawing one frame of a scene with 4.3 million triangles | 6.91 ms (27.3-1.0.13) | **5.59 ms** | 19% less |
| Filling 256 MB of memory with one value | 32.3 GB/s (27.3-1.0.12) | **72.4 GB/s** | 2.2 × faster |
| Handing it very small jobs in a row, each | 41.3 µs (27.3-1.0.15) | **9.7 µs** | 4.3 × faster |

### NPU

| Test | Processor only | With the NPU |
| --- | ---: | ---: |
| Reading the text in a picture | 1–1.5 s (27.3-0.5.2) | **0.28 s** |
| The text model for searching photos, once | 161 ms | **134 ms** |

It multiplies two matrices of 1024 × 1024 in 1.46 ms, reaches about 1.6 TFLOPS in a row and about 2.1 TFLOPS in a graph of eight layers, and the results are those of the processor (27.3-0.10.31). A Mac's neural engine is still far ahead: the text model above takes an M4 Pro 16.1 ms.

### Video

A film is played at its own pace: whether it runs smoothly, and how much CPU time the whole machine takes for it.

| Film | Frame rate, decoded by the CPU | Frame rate, in hardware | CPU time, decoded by the CPU | CPU time, in hardware |
| --- | ---: | ---: | ---: | ---: |
| 4K60 H.264, 3 s | 46 FPS | **60 FPS** | 4.1 s | **0.9 s** |
| 4K60 HEVC, 3 s | 60 FPS | **60 FPS** | 3.8 s | **0.9 s** |
| 4K60 HEVC with 10 bits, 3 s | 60 FPS | **60 FPS** | 5.3 s | **1.2 s** |
| 1080p60 H.264, 4 s | 60 FPS | **60 FPS** | 1.7 s | **0.6 s** |

How many frames a second it decodes at most when nothing holds it back:

| | H.264 | HEVC | HEVC, 10 bits | AV1 | VP9 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1080p | 695 | 746 | not measured | 626 | 921 |
| 4K | 210 | 224 | 222 | 240 | 345 |
| 8K | 138 | 135 | 104 | 87 | 102 |

In this section each field is the best result with the same film, from 27.3-0.10.31 to 27.3-1.0.17. Every picture of 20 test films is the same as when ffmpeg decodes them.

Encoding in hardware, frames a second at most: in 4K 114 as H.264, 140 as HEVC and 108 as HEVC with the 10 bits of HDR, and 504 in 1080p.

## Known problems

- **A Thunderbolt disk has to be plugged in first.** The firmware gives both USB-C ports together only 22.5 W for what is plugged in: the first can have 15 W, and 7.5 W are left for the second. Some cases stay at USB 3 without their 15 W, which is much slower but works.
- **A dock that knows Thunderbolt or USB4 does not work for now.** Once plugged in it stays in Thunderbolt mode and does not go back to USB 3 by itself. `surface-cable=0` in the boot arguments turns Thunderbolt and USB4 off, and the dock should then work by USB 3; that was not tried with a real one.
- **Sleep is on trial.** With 27.3-0.9.42 the Surface sleeps and wakes. Since 27.3-1.1.21 it is allowed by default; asleep, the machine looks at the battery every 5 minutes, and wakes and shuts down when it is nearly empty. These new parts have not been tried on the Surface yet, and what it draws asleep has not been measured. Waking asks for the password, and only the power button wakes it. It does not sleep while a USB or Thunderbolt disk is in use; eject the disk first. `sudo sysctl debug.x1e_sleep_enable=0` switches sleep off until the next start.
- **Intel programs do not run.** Only programs built for Apple silicon do; Rosetta is not connected yet.
- **Do not update macOS.** The kernel and the drivers are made for 27.3 (26C60). Another version has not been tried and will most likely not start. Please turn automatic updates off.

## Device roadmap

| Device | Status |
| --- | --- |
| Surface Pro 13″ (12th Edition), X2 Elite | **In development** |
| Surface Pro, X2 Plus | Planned |
| Other Snapdragon X2 Surface devices | Under consideration |

## How it works

```
Surface UEFI
  └─ UniXNU, DarwinBoot     the boot menu, then the loader: it hands the kernel what the firmware knows
       └─ XNU               runs natively at EL2, on all 12 cores
                 ├─ our drivers     one for each device, none waits for another
                 └─ macOS 27.3      WindowServer and apps
                      └─ Metal → TurnipMetal → GPU
```

- **The kernel** is Apple's open-source XNU with patches for this chip. macOS itself is Apple's.
- **Devices** have drivers of their own, which start side by side, so that one that fails does not hold up the rest.
- **Graphics**: [TurnipMetal](https://github.com/yzddmr6/TurnipMetal) turns Apple's Metal directly into GPU commands. We ported it from the Adreno 830 to the X2-85. The GPU's power, clocks and firmware are handled by our own driver.

### The GPU routes we went through

We tried four ways to have macOS use this GPU. The fourth one is in use.

| Route | Versions | Dragging, average | Slowest 1% | Outcome |
| --- | --- | ---: | ---: | --- |
| **1. Drawing on the CPU**<br>Mesa's renderer for the CPU | before the GPU worked | not measured | not measured | A desktop, but very slow. Dropped |
| **2. GPU commands of our own**<br>layers drawn from fixed templates | r1–rc5 | 1.1–1.9 FPS | — | Supported too few kinds of drawing: about nine tenths stayed with the CPU. Dropped |
| **3. Metal translated to Vulkan**<br>then to Mesa's Turnip | rc6–27.3-0.0.15 | 59.6 FPS (60 Hz)<br>119.5 FPS (120 Hz) | 38.5 FPS<br>93.2 FPS | Smooth dragging, but many pauses while browsing, and some icons were drawn wrong. Dropped |
| **4. TurnipMetal**<br>a native Metal driver | since 27.3-0.0.16 | 119.7 FPS (120 Hz) | 101.1 FPS | No Vulkan in between. **In use** |

On average the third and fourth drag almost equally fast, because both reach the limit of the 120 Hz display. The difference is in browsing and everyday use, which have not been compared with one and the same test. The code of the first three routes, all their figures and why they were dropped are in [`deprecated/gpu/`](deprecated/gpu/README.en.md).

## Working on it

Start with [Contributing](CONTRIBUTING.en.md) and [Source layout](docs/en/source-layout.md).

| Folder | What is in it |
| --- | --- |
| [`boot/`](boot/) | The loader and its patches |
| [`kernel/`](kernel/) | XNU patches, and building the kernel with its drivers |
| [`platform/`](platform/) | What this machine needs before its devices: firmware tables, processors, memory, the serial hub behind the battery |
| [`drivers/`](drivers/) | One folder for each kind of device |
| [`installer/`](installer/) | Preparing and checking the startup disk |
| [`diagnostics/`](diagnostics/) | Reading the logs, and the window and disk tests |
| [`scripts/`](scripts/) | Building and checking a version |
| [`tests/`](tests/) | Tests that run on a Mac or in QEMU |
| [`userspace/`](userspace/) | Small programs for starting without macOS |
| [`deprecated/`](deprecated/gpu/README.en.md) | GPU routes we no longer use, for reference only |
| [`third_party/`](third_party/) | Upstream code that the Surface does not use yet |

The tests need Python 3.9 or later and Xcode's command line tools:

```sh
zsh scripts/release/tests.sh
```

Building a version also needs a Linux container and files that are not in this repository: macOS from Apple, the firmware from your own Surface, and the video unit's firmware from Qualcomm's graphics driver for Windows.

> [!CAUTION]
> Try this only on a machine you can afford to lose, first from an external disk, with a way back to Windows. Back up the files in Windows before installing on the internal SSD. Never write to the firmware's partitions or change the boot order. The upstream project's partitioning and deployment scripts are for another laptop: do not run them on a Surface.

### Versions

A version names the macOS it is for, then our port, for example `27.3-0.2.8`. Earlier work was counted in milestones (M0–M8) and release candidates (rc1–rc32); `27.3-0.0.1` continues from rc32.

Please use the latest one. Three faults in older versions matter most: `27.3-0.0.21` to `27.3-0.1.1` can suddenly restart when the GPU is kept fully busy, `27.3-0.2.2` turns the volume up by itself, and `27.3-0.3.1` to `27.3-0.3.8` can suddenly restart when a film is played or show broken pictures in Safari.

### Records

What was tried and measured, step by step: [starting and hardware checks](docs/en/surface-probe.md) · [kernel](docs/en/surface-m2.md) · [first programs](docs/en/surface-m3.md) · [processors and memory](docs/en/surface-m4.md) · [USB and the startup disk](docs/en/surface-m5.md) · [battery, touch, Wi-Fi and Bluetooth](docs/en/surface-m6.md) · [GPU, display and startup time](docs/en/surface-m7.md)

These pages come from the upstream project and describe a Lenovo Yoga Slim 7x, not the Surface: [architecture](docs/en/architecture.md) · [install guide](docs/en/install.md) · [benchmarks](docs/en/benchmarks.md) · [bring-up pitfalls](docs/en/bringup-pitfalls.md) · [NPU](docs/en/npu.md) · [USB 3 orientation](docs/en/usb3-orientation.md) and [throughput](docs/en/usb3-throughput.md)

## Thanks and license

Special thanks to [Snapdragon Hackintosh](https://github.com/sqlsec/Snapdragon-Hackintosh) by sqlsec (Guoguang). This project started from it: many drivers were first modelled on its code or adapted from it, and parts such as hardware video and the NPU still use it. The GPU driver comes from TurnipMetal and onepluspad-2pro-macos by [yzddmr6](https://github.com/yzddmr6).

It also uses the work of [UniXNU](https://github.com/UniXNU), [macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM), [Snapintosh](https://github.com/Snapintosh), [xnulinux](https://github.com/AFK-surf/xnulinux), [Mesa](https://gitlab.freedesktop.org/mesa/mesa), [metal2vulkan](https://github.com/steelbrain/metal2vulkan), [Apple XNU](https://github.com/apple-oss-distributions/xnu), [lenzhang](https://github.com/lenzhang/UniXNU-xiaomipad8pro), [CyberK1911](https://github.com/CyberK1911) and [mccding](https://github.com/mccding). [`scripts/fetch-refs.sh`](scripts/fetch-refs.sh) lists the sources.

Our own code is under the [BSD-2-Clause-Patent license](LICENSE). Code from sqlsec's project and from others keeps its license, see [NOTICE](NOTICE). The repository contains no Apple system files and no vendor firmware. The project is not affiliated with Apple, Microsoft or Qualcomm. The name Snapdragon and the flame on the cover are trademarks of Qualcomm; they only say which chip this is about.

### Attribution

If you use, change or build on the source code of this project, keep all copyright and license notices, as the license that applies requires.

We also ask you to name this project and its original contributors, with a link to the [original repository](https://github.com/teyuu5757/Surface-X2-Hackintosh). We respect working together in the open, and hope that the work of the original developers is respected in turn.
