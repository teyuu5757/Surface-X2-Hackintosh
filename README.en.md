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

## Device Roadmap

| Device | Status |
| --- | --- |
| Surface Pro 13″ (12th Edition), X2 Elite | **In development** |
| Surface Pro, X2 Plus | Planned |
| Other Snapdragon X2 Surface devices | Under consideration |

Everything below is about the first one. The code is written for that machine and has only been tested on it. Do not try it on another model.

## Where it stands

There is no virtual machine: XNU starts from the Surface's own UEFI and drives the hardware itself. It boots to the macOS desktop from an external SSD. Finder, the Dock and ordinary apps draw on the Adreno GPU, and touch, brightness, the battery and Wi-Fi work. It is a development project on one test machine, not something to install on a computer you need: there is no sleep, no sound and no camera yet.

| | |
| --- | --- |
| **Test machine** | Surface Pro 13″, 12th Edition (SKU 2076) · Snapdragon X2 Elite, Adreno X2-85, 16 GB |
| **macOS** | 27.3 (26C60) |
| **Latest version** | `27.3-0.0.2`, run on the Surface on 2026-12-28 |

## What works

Everything here was seen on the Surface itself. "Not tested" means just that.

| Feature | State | Details |
| --- | --- | --- |
| Starting up | Works | From an external Samsung T5. The display is lit 33–36 s after the kernel starts |
| Processor and memory | Works | All 12 cores. macOS gets 12 of the 16 GB. No frequency scaling |
| Graphics | Works, with pauses | WindowServer and apps use the GPU, at up to 572 MHz. See [Dragging a window](#dragging-a-window) |
| Internal display | Works | 2880 × 1920 at 120 or 60 Hz, chosen in System Settings |
| Touch | Works | One finger, as a pointer. The pen is not tested |
| Brightness | Works | Adjusting it by hand has not been checked again since the driver changed in rc32 |
| Battery and temperatures | Works | Charge level, charger connected or not. Battery life is not tested |
| Wi-Fi | Works | Finds and joins networks. `27.3-0.0.2` fixes that it often did not connect by itself after the start, measured in one start. Long transfers are not tested |
| Bluetooth | Partly | Receives the advertisements of nearby devices. Searching in System Settings and pairing have not succeeded yet |
| USB | Partly | The startup disk, and a mouse on a hub at the other port. A keyboard is not tested |

**Not working yet:** sleep and wake, speakers and microphones, cameras, the internal SSD, the keyboard cover and its trackpad, automatic rotation, external displays, USB4, video decoding in hardware and the NPU. Early work on sound and the cameras is on a branch of its own and not merged.

### Dragging a window

Measured with [`SurfaceDrag`](diagnostics/drag.m), which moves a window by itself for 15 seconds.

| | 60 Hz (27.3-0.0.1) | 120 Hz (27.3-0.0.2) | Goal at 60 Hz |
| --- | ---: | ---: | ---: |
| Average | 59.5 FPS | 86.6 FPS | ≥ 55 |
| 95 % of frames within | 17.1 ms | 25.1 ms | ≤ 21 |
| 99 % of frames within | 17.9 ms | 34.1 ms | ≤ 35 |
| Slowest 1 % of frames | 35.9 FPS | 26.7 FPS | ≥ 42.7 |

At 120 Hz there are more frames, but they come less evenly: the GPU needs 9.5 ms for one, more than the 8.35 ms of 120 Hz. At 60 Hz a few pauses of up to 50 ms remain, and the slowest 1 % was between 29 and 36 FPS in the last versions. In half of them WindowServer hands over its frame late, and in the others the test itself moves the window late.

## How it works

```
Surface UEFI
  └─ UniXNU, DarwinBoot     the boot menu, then the loader: it hands the kernel what the firmware knows
       └─ XNU               runs at EL2, on all 12 cores
                 ├─ our drivers     one for each device, none waits for another
                 └─ macOS 27.3      WindowServer and apps
                      └─ Metal → Vulkan (Mesa Turnip) → our GPU driver
```

- **The kernel** is Apple's open-source XNU with patches for this chip. macOS itself is Apple's.
- **Devices** have drivers of their own for the display, GPU, battery, Bluetooth, touch, Wi-Fi and USB. They start side by side, so that one that fails does not hold up the rest.
- **Graphics** go from Apple's Metal through a translation to Vulkan, then through Mesa's open-source Adreno driver to our own kernel driver.

## Versions

A version names the macOS it is for, then our port:

```
27.3-0.0.1
└┬─┘ └─┬─┘
macOS  our port
```

Earlier work was counted in milestones (M0–M8) and release candidates (rc1–rc32). That count ends with rc32, and `27.3-0.0.1` continues from it. The [changelog](docs/en/changelog.md) has both.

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
| [`third_party/`](third_party/) | Upstream code that the Surface does not use yet |

The tests need Python 3.9 or later and Xcode's command line tools:

```sh
zsh scripts/release/tests.sh
```

Building a version also needs a Linux container and files that are not in this repository: macOS from Apple, and the firmware from your own Surface. [Source layout](docs/en/source-layout.md) has the steps.

> [!WARNING]
> Try this only on a machine you can afford to lose, from an external disk, with a way back to Windows. Never write to the firmware's partitions or change the boot order. The upstream project's partitioning and deployment scripts are for another laptop: do not run them on a Surface.

### Records

What was tried and measured, step by step: [starting and hardware checks](docs/en/surface-probe.md) · [kernel](docs/en/surface-m2.md) · [first programs](docs/en/surface-m3.md) · [processors and memory](docs/en/surface-m4.md) · [USB and the startup disk](docs/en/surface-m5.md) · [battery, touch, Wi-Fi and Bluetooth](docs/en/surface-m6.md) · [GPU, display and startup time](docs/en/surface-m7.md)

These pages come from the upstream project and describe a Lenovo Yoga Slim 7x, not the Surface: [architecture](docs/en/architecture.md) · [install guide](docs/en/install.md) · [benchmarks](docs/en/benchmarks.md) · [bring-up pitfalls](docs/en/bringup-pitfalls.md) · [NPU](docs/en/npu.md) · [USB 3 orientation](docs/en/usb3-orientation.md) and [throughput](docs/en/usb3-throughput.md)

## Thanks and license

This project builds on [Snapdragon Hackintosh](https://github.com/sqlsec/Snapdragon-Hackintosh) by sqlsec (Guoguang): many drivers here started from that project. It also uses the work of [UniXNU](https://github.com/UniXNU), [macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM), [Snapintosh](https://github.com/Snapintosh), [xnulinux](https://github.com/AFK-surf/xnulinux), [Mesa](https://gitlab.freedesktop.org/mesa/mesa), [Apple XNU](https://github.com/apple-oss-distributions/xnu), [lenzhang](https://github.com/lenzhang/UniXNU-xiaomipad8pro), [yzddmr6](https://github.com/yzddmr6), [CyberK1911](https://github.com/CyberK1911) and [mccding](https://github.com/mccding). [`scripts/fetch-refs.sh`](scripts/fetch-refs.sh) lists the sources.

Our own code is under the [MIT License](LICENSE). Code from others keeps its license, see [NOTICE](NOTICE). The repository contains no Apple system files and no vendor firmware. The project is not affiliated with Apple, Microsoft or Qualcomm.
