<h1 align="center">Surface X2 Hackintosh</h1>

<p align="center">
  Bringing native macOS to Snapdragon X2-powered Microsoft Surface devices.
</p>

<p align="center">
  <code>ARM64</code> <code>Snapdragon X2</code> <code>macOS 27</code> <a href="LICENSE"><code>MIT License</code></a>
</p>

<p align="center">
  <a href="README.md">简体中文</a> · <b>English</b>
</p>

<p align="center">
  <a href="docs/en/changelog.md">Changelog</a> · <a href="docs/en/source-layout.md">Source layout</a> · <a href="CONTRIBUTING.en.md">Contributing</a>
</p>

---

There is no virtual machine. The Surface starts Apple's open-source XNU kernel from its own UEFI, and our drivers run the hardware directly. It boots to the macOS desktop from the internal SSD, beside Windows, or from an external one. The GPU draws the picture, and dragging a window at 120 Hz averages 119.7 frames a second. Sound, the cameras, touch, automatic brightness, the battery and Wi-Fi work.

This is a development project on one test machine, not something to install on a computer you need: it cannot sleep yet.

| | |
| --- | --- |
| **Test machine** | Surface Pro 13″, 12th Edition (SKU 2076) · Snapdragon X2 Elite, Adreno X2-85, 16 GB |
| **macOS** | 27.3 (26C60) |
| **Current version** | `27.3-0.2.3`: the volume buttons work, a picture that stands is shown at 30 Hz, and the fan and the time at the start are right. Confirmed on the Surface on 2026-12-31 |

> [!CAUTION]
> `27.3-0.0.21` to `27.3-0.1.1` can suddenly restart when the GPU is kept busy for more than a second. Do not run SurfaceTurnip, games or anything else that keeps the GPU fully busy with them.

## Device Roadmap

| Device | Status |
| --- | --- |
| Surface Pro 13″ (12th Edition), X2 Elite | **In development** |
| Surface Pro, X2 Plus | Planned |
| Other Snapdragon X2 Surface devices | Under consideration |

The code is written for the first one and has only been tested on it. Do not try it on another model.

## What works

Everything here was seen on the Surface itself. "Not tested" means just that.

| Feature | State | Details |
| --- | --- | --- |
| Starting up | Works | The display is lit about 28 s after the kernel starts from the internal SSD, 33–38 s from an external Samsung T5. The menu at the start also has Windows (that choice is not tried on the Surface yet): see [macOS and Windows on the internal disk](docs/en/internal-disk.md) |
| Processor and memory | Works | All 12 cores. macOS gets 12 of the 16 GB. The clock follows load and temperature, up to 3.42 and 4.03 GHz for the two groups of cores |
| Graphics | Works | The desktop and apps use the GPU, whose clock follows load and temperature between 310 and 1350 MHz. See [Graphics performance](#graphics-performance) |
| Internal display | Works | 2880 × 1920 at 120 or 60 Hz, chosen in System Settings. After a second without changes it goes down to 30 Hz, and back at once when something changes. Whether dark pictures flicker has not been looked at by itself |
| Touch | Works | To macOS it is the touch screen of the built-in display, for several fingers. Gestures with two fingers and touches after turning the picture were not tested by themselves, nor was the pen |
| Safari | Works | The GPU draws the pages. How pages look has not been checked one by one since the change to the present GPU driver |
| Speakers | Works | Left and right are correct. A limiter in the sound plug-in makes them loud enough without distortion. The loudness has not been compared with Windows |
| Microphones | Works | Recordings are raised by 16 dB since 27.3-0.1.13; that level has not been tested by itself |
| Cameras | Works | The front camera works in Photo Booth, and its light is on while it is in use. The rear camera has taken test pictures but has not been tried in an app. The CPU processes the picture |
| Brightness | Works | Follows the light in the room and can be adjusted by hand, up to 600 nits |
| Volume buttons | Works | The left one makes it quieter, the right one louder. The power button does nothing for now; holding it still switches the machine off |
| Fan | Works | The machine turns it by temperature. With all 12 cores loaded it starts after about 75 s, at about 3000 turns a minute, and stops once it has cooled down |
| Battery and temperatures | Works | Charge level, charger connected or not. Battery life is not tested |
| Wi-Fi | Works | Finds and joins networks, and connects by itself after the start. Long transfers are not tested |
| Bluetooth | Partly | Receives the advertisements of nearby devices, and a search gets replies. Pairing is not tested |
| Internal SSD | Works | The driver writes only to our own three partitions; the Windows partition is read-only. About 1–1.2 GB/s in sequence, random 4K reads about 26 MB/s. The disk itself can do more: the driver sends one command at a time |
| USB | Partly | The startup disk, and a mouse on a hub at the other port. A keyboard is recognised but not tested further |

**Not working yet:** sleep and wake, the keyboard cover and its trackpad, automatic rotation, external displays, USB4, video decoding in hardware and the NPU.

Sound, the cameras and automatic brightness are installed only in the macOS on the internal disk so far, not on the external one.

### Known problems

- **It does not come back from sleep.** Too many parts are involved, so this waits until the other hardware works. The system is set not to sleep by itself; please do not put it to sleep by hand.
- **The GPU can use only one command ring: the cause is found, and the fix has not run on the Surface yet.** Switching between rings sets 41 registers to 0, and everything drawn afterwards is empty, so all programs wait in one line: a very heavy job holds up the desktop, and a hung GPU cannot be recovered by itself. The cause is in the command processor's microcode: when the ring has no privilege, it passes over the packet that sets it up, and does not know which registers to put back after a switch (confirmed by running that microcode on a Mac). The source now gives the ring this one privilege. If the start's own checks fail, the GPU does not start, or two starts do not end properly, it goes back to one ring by itself.
- **One start stood still at the text screen.** In the first start of 27.3-0.1.4 the logging service of macOS stopped and the desktop did not come up. The next start was normal. The cause is not known.
- **The audio processor cannot be started again by itself once it has stopped.** Sound and automatic brightness then stop together until the next restart. 27.3-0.1.12 cured the one known case, and it has not happened since.
- **Short pauses now and then.** Most come while another program is using the GPU; the cause of one is not known.

## Graphics performance

[`SurfaceDrag`](diagnostics/drag.m) moves a window by itself for 15 seconds and records when each frame reaches the display. This is one run of 27.3-0.1.2 at 120 Hz, with the GPU at up to 1350 MHz.

| | Measured | Basic goal | Ideal goal |
| --- | ---: | ---: | ---: |
| Average | 119.7 FPS | ≥ 109.3 ✓ | ≥ 118 ✓ |
| 95% of frames within | 8.7 ms | ≤ 10.5 ✓ | ≤ 8.75 ✓ |
| 99% of frames within | 9.3 ms | ≤ 17.5 ✓ | ≤ 13.1 ✓ |
| Slowest 1% of frames | 106.2 FPS | ≥ 85.3 ✓ | ≥ 100 ✓ |
| Refreshes missed | 0% | — | ≤ 0.5% ✓ |

Both goals are the standard of Guoguang's project, scaled to 120 Hz. This is the second of two runs in one start; the first averaged 119.5 FPS with 87.7 FPS for the slowest 1%, and met the basic goal only. In that start all 360 of TurnipMetal's own GPU test cases passed too, 26 of them skipped as not supported.

### The GPU routes we went through

We tried four ways to have macOS use this GPU. The fourth one is in use.

| Route | Versions | Dragging, average | Slowest 1% | Outcome |
| --- | --- | ---: | ---: | --- |
| **1. Drawing on the CPU**<br>Mesa's renderer for the CPU | before the GPU worked | not measured | not measured | A desktop, but very slow. Later only a fallback, not used any more |
| **2. GPU commands of our own**<br>layers drawn from fixed templates | r1–rc5 | 1.1–1.9 FPS | — | Supported too few kinds of drawing: about nine tenths stayed with the CPU. Dropped |
| **3. Metal translated to Vulkan**<br>then to Mesa's Turnip | rc6–27.3-0.0.15 | 59.6 FPS (60 Hz)<br>119.5 FPS (120 Hz) | 38.5 FPS<br>93.2 FPS | Smooth dragging, but browsing copied many pictures and had many pauses, and some icons were drawn wrong. Dropped |
| **4. TurnipMetal**<br>a native Metal driver | since 27.3-0.0.16 | 119.7 FPS (120 Hz) | 106.2 FPS | No Vulkan in between. **In use** |

- For the third route, 60 Hz is 27.3-0.0.1 and 120 Hz the better of two runs of 27.3-0.0.7 in one start; the other had more going on in the background and gave 109.8 and 47.3 FPS.
- The fourth route has the figures of 27.3-0.1.2 above. On average the third and fourth drag almost equally fast, because both reach the limit of the 120 Hz display. The difference is in browsing and everyday use, which have not been compared with one and the same test.
- The fourth began at only about 7 frames a second (27.3-0.0.20) and became smooth when the GPU copied the pictures (27.3-0.0.21).

The code of the earlier routes, all their figures and why they were dropped are in [`deprecated/gpu/`](deprecated/gpu/README.en.md).

## How it works

```
Surface UEFI
  └─ UniXNU, DarwinBoot     the boot menu, then the loader: it hands the kernel what the firmware knows
       └─ XNU               runs at EL2, on all 12 cores
                 ├─ our drivers     one for each device, none waits for another
                 └─ macOS 27.3      WindowServer and apps
                      └─ Metal → TurnipMetal → GPU
```

- **The kernel** is Apple's open-source XNU with patches for this chip. macOS itself is Apple's.
- **Devices** have drivers of their own for the display, GPU, sound, cameras, battery, Bluetooth, touch, Wi-Fi and USB. They start side by side, so that one that fails does not hold up the rest.
- **Graphics**: [TurnipMetal](https://github.com/yzddmr6/TurnipMetal) turns Apple's Metal directly into GPU commands. We ported it from the Adreno 830 to the X2-85. The GPU's power, clocks and firmware are handled by our own driver.

## Versions

A version names the macOS it is for, then our port:

```
27.3-0.1.0
└┬─┘ └─┬─┘
macOS  our port
```

Earlier work was counted in milestones (M0–M8) and release candidates (rc1–rc32); `27.3-0.0.1` continues from rc32. The [changelog](docs/en/changelog.md) has every version.

## Working on it

| Folder | What is in it |
| --- | --- |
| [`boot/`](boot/) | The loader and its patches |
| [`kernel/`](kernel/) | XNU patches, and building the kernel with its drivers |
| [`platform/`](platform/) | What this machine needs before its devices: firmware tables, processors, memory, the serial hub behind the battery |
| [`drivers/`](drivers/) | One folder for each kind of device |
| [`installer/`](installer/) | Preparing and checking the startup disk |
| [`diagnostics/`](diagnostics/) | Reading the logs, and the window test |
| [`scripts/`](scripts/) | Building and checking a version |
| [`tests/`](tests/) | Tests that run on a Mac or in QEMU |
| [`userspace/`](userspace/) | Small programs for starting without macOS |
| [`deprecated/`](deprecated/gpu/README.en.md) | GPU routes we no longer use, for reference only |
| [`third_party/`](third_party/) | Upstream code that the Surface does not use yet |

The tests need Python 3.9 or later and Xcode's command line tools:

```sh
zsh scripts/release/tests.sh
```

Building a version also needs a Linux container and files that are not in this repository: macOS from Apple, and the firmware from your own Surface. [Source layout](docs/en/source-layout.md) has the steps.

> [!WARNING]
> Try this only on a machine you can afford to lose, first from an external disk, with a way back to Windows. Back up the files in Windows before installing on the internal disk. Never write to the firmware's partitions or change the boot order. The upstream project's partitioning and deployment scripts are for another laptop: do not run them on a Surface.

### Records

What was tried and measured, step by step: [starting and hardware checks](docs/en/surface-probe.md) · [kernel](docs/en/surface-m2.md) · [first programs](docs/en/surface-m3.md) · [processors and memory](docs/en/surface-m4.md) · [USB and the startup disk](docs/en/surface-m5.md) · [battery, touch, Wi-Fi and Bluetooth](docs/en/surface-m6.md) · [GPU, display and startup time](docs/en/surface-m7.md)

These pages come from the upstream project and describe a Lenovo Yoga Slim 7x, not the Surface: [architecture](docs/en/architecture.md) · [install guide](docs/en/install.md) · [benchmarks](docs/en/benchmarks.md) · [bring-up pitfalls](docs/en/bringup-pitfalls.md) · [NPU](docs/en/npu.md) · [USB 3 orientation](docs/en/usb3-orientation.md) and [throughput](docs/en/usb3-throughput.md)

## Thanks and license

This project builds on [Snapdragon Hackintosh](https://github.com/sqlsec/Snapdragon-Hackintosh) by sqlsec (Guoguang): many drivers here started from that project. The GPU driver comes from TurnipMetal and onepluspad-2pro-macos by [yzddmr6](https://github.com/yzddmr6). It also uses the work of [UniXNU](https://github.com/UniXNU), [macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM), [Snapintosh](https://github.com/Snapintosh), [xnulinux](https://github.com/AFK-surf/xnulinux), [Mesa](https://gitlab.freedesktop.org/mesa/mesa), [metal2vulkan](https://github.com/steelbrain/metal2vulkan), [Apple XNU](https://github.com/apple-oss-distributions/xnu), [lenzhang](https://github.com/lenzhang/UniXNU-xiaomipad8pro), [CyberK1911](https://github.com/CyberK1911) and [mccding](https://github.com/mccding). [`scripts/fetch-refs.sh`](scripts/fetch-refs.sh) lists the sources.

Our own code is under the [MIT License](LICENSE). Code from others keeps its license, see [NOTICE](NOTICE). The repository contains no Apple system files and no vendor firmware. The project is not affiliated with Apple, Microsoft or Qualcomm.
