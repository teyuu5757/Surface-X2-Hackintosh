# Source layout

The sources are in folders by what they do in the system: Wi-Fi is in `drivers/wifi/`, the GPU in `drivers/gpu/`, and their tests are in the folder of the same name below `tests/`. The [README](../../README.en.md) says what each folder is for.

M numbers are kept for the roadmap, milestones, Git history and tags, test records and earlier documents. They also remain in boot arguments, bundle identifiers, names of log files and folders below `build/`: changing those would affect booting or the decoding of earlier logs.

## From an earlier folder to its place now

`git log --follow <file>` shows the history before the move.

| Earlier folder | Now in |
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

## Files with more than one function

- `platform/SurfacePlatform.cpp` keeps the loader's memory map and the shared clocks and passes on the lines of their journal, for the other drivers, which reach it through `platform/Platform.h`.
- `platform/SurfaceOff.cpp` calls the machine's own firmware as the last step of a shutdown. The loader's half is `boot/OffStart.h`; both share `platform/handoff/PowerOff.h`. `boot/StartClock.h` puts into the kernel's arguments how long the firmware, the menu and the loader took.
- `diagnostics/SurfaceJournal.cpp` writes the tablet's journal for SAM, Bluetooth, touch and the radio check, each of which is a driver of its own.
- `drivers/usb/SurfaceHost.cpp` handles both USB and the storage mapping of the boot disk.
- The GPU has two parts. `drivers/gpu/` is the Surface's own driver, and `drivers/gpu/turnip/` is TurnipMetal, ported to it:
  - `SurfaceGPU.cpp` is the GPU's service. It starts the worker thread, and programs open the GPU through it. It is linked into the display's extension, because the two share the structure in `Broker.h`.
  - `GpuTrial.h` does the power-up, clocks, SMMU, GMU firmware, the recovery from a hang (`turnipRevive`) and shutdown, with the page tables, messages and register tables of `GpuMemory.h`, `GpuProtocol.h` and `GpuRegisters.h`. `GpuDriver.h` connects it to the real hardware, writes the journal, and sets the clock by load and temperature (rules in `GpuScale.h`; `GpuLadder.h` decides which rows may be used).
  - `Broker.h` takes each frame of the desktop from the display's driver to the GPU and on to the panel. `FrameClient.h` lets SurfaceDrag read when each frame reached it.
  - `X1ECpuMetal.cpp` registers the graphics device with the system and names the driver that draws.
- `drivers/gpu/turnip/` builds [TurnipMetal](https://github.com/yzddmr6/TurnipMetal) (commit 9800a18; BSD-2-Clause-Patent, its kernel part and Mesa patches MIT) for the Adreno X2-85:
  - `pin.toml` names two upstream commits: TurnipMetal, and the hardware driver its kernel core was written with, [onepluspad-2pro-macos](https://github.com/yzddmr6/onepluspad-2pro-macos) (commit c19de4b, MIT, for the Adreno 830).
  - `patches/` change the chip from the Adreno 830 to the X2-85 and let upstream's tests run on a Mac. `hardware/` has the command rings and address layout of the Surface's GPU.
  - `SurfaceTurnip.cpp` (with `SurfaceTurnip.h`, `X285Lists.h` and the checks at the start, `RingChecks.h`) takes over once the GPU has power: the core's page tables, the microcode, the command rings and the core. When the GPU hangs, `halt` stops the core and `revive` has it go on.
  - `build.py` builds the driver bundle, upstream's test programs and `SurfaceTurnip.app` (`tool.m`) on a Mac, and `build.py rings` runs the tests of the rings. `kernel_objects.py` compiles the kernel part to objects, which `kernel/collection.py` links into the display's extension.
  - `microcode.c` and `build.py microcode` run the command processor's own microcode on a Mac, in Mesa's emulator, and check what it does with our setup packet and list of registers. The microcode and its listing stay out of the repository.
  - Whether rings may be switched is kept on the disk from start to start by `drivers/gpu/RingTrial.h` (`/private/var/log/surface-rings-<version>.txt`): it counts as working after a minute with the desktop and 200 switches. If the GPU does not start with it, the next start goes back to one ring; if something goes wrong later, the second time does.
  - The GPU raises an interrupt at the end of each job. The driver used to look every 1 to 4 milliseconds instead, and a program whose picture depends on another program's drawing waited that long for nothing. `drivers/gpu/LineTrial.h` has the steps now:
    - It begins 5 seconds after the desktop has come. At first only the time of each interrupt is noted, and how late the looks were; after 10 seconds it is relied on.
    - If it does not come, too many are missing, it is raised without end for no reason, or the machine stops unexpectedly while it is being tried, the driver goes back to looking. The result is kept in `/private/var/log/surface-gpuline-<version>.txt`.
    - `sysctl debug.surface_gpu_interrupt` shows the state, and an administrator can write 0 or 1 to compare the two ways. The boot argument `surface-gpuline=0` leaves it out altogether.
    - The code that handles the interrupt is in `SurfaceTurnip.cpp`; its steps follow upstream's `A830Irq.cpp`.
  - `driver.sums` has the sums of the driver bundle's files. The driver has a number of its own (`SURFACE_DRIVER_ID` in `platform/Version.h`), which changes only when the files do, and these sums with it.
- `diagnostics/turnip_report.py` reads the GPU's journal and the output of `SurfaceTurnip.app`, and `diagnostics/drag_report.py` reads SurfaceDrag's results. `diagnostics/diskspeed.c` measures how fast a disk is, `diagnostics/fill.c` takes all memory, `diagnostics/smallwork.c` and `smallwork_best.c` time small work such as system calls and new threads, `diagnostics/forget.c` checks that every core really forgets an address, and `diagnostics/gpuhang.m` hangs the GPU on purpose.
- `diagnostics/pages.c` checks the contents of memory and write protection with many threads. Run it after a change to the kernel's page faults or address tables.
- `kernel/build-xnu-x1e.sh` merges small functions when it links the kernel (`KERNEL_LTO=0` switches that off, only for a quick try), and then takes out code that nobody uses. The names that have to stay are in `kernel/keep-symbols.exp`, written by `kernel/keep-symbols.py`. When a driver needs a new name, the build says "unresolved symbol"; add it there.
- `platform/QuietPace.h` says how often a loop looks that no interrupt can wake: as usual while there is something to do, seldom once it is quiet.
- `platform/Aoss.h` sends a message to the always-on processor. `platform/PowerLog.h` reads, and only reads, why the power management chip saw the machine reset; `diagnostics/SurfaceJournal.cpp` puts that into the journal. How the power management chips are read is in `platform/PmicRead.h`, which can read and not write.
- `drivers/buttons/` has the three buttons on the edge. `Buttons.h` says which bit of which chip each button is, and what counts as one press; `SurfaceButtons.cpp` gives volume up and down to the system. The power button reaches the system only while sleep is switched on (`debug.x1e_sleep_enable`, off by itself); asleep, it is what wakes the machine: `WakeKey.h`.
- The battery is read from the SAM. `platform/sam/Sam.h` has the protocol, `drivers/battery/Charge.h` the rules, and `platform/sam/SurfaceSAM.cpp` gives the result to the system:
  - The charger alone is asked for every half second, everything else every three seconds. When a charger comes or goes, all is read at once, and then every second for 15 seconds.
  - The system hears at once of what can be seen, and of the voltage and the current every 30 seconds. It also gets the data of the battery pack that its power service looks for, all of it from the SAM. The serial number is not passed on, only an identifier made from it that does not show the original.
  - The SAM says what its sensors are called. The one with "bat" in its name counts as the battery's temperature; without one there is none.
  - With 2 % left and no charger, `platform/EndNow.h` has the kernel shut down in good order: programs are ended, data is written, disks are unmounted. This does not happen in the first two minutes after a start. `sysctl debug.surface_lowest` shows or changes the percentage; 0 switches it off, and a restart brings back 2.
- The keyboard cover is behind the SAM, too. `platform/sam/Cover.h` finds out whether one is there, reads how the keyboard and the touchpad describe themselves and takes their reports, `drivers/cover/CoverDevice.h` gives both to the system as HID devices, and `drivers/cover/CoverMail.h` passes on the light of the caps lock key. All of it runs on the thread of `SurfaceSAM.cpp`, the only one that speaks to the SAM.
- The fan is run by the SAM, by the temperature of the body: it begins to turn at about 40 °C and stops at about 39. `Fan` in `platform/sam/Sam.h` asks how fast it turns, and gives the SAM the profile "balanced" at every start. With `sysctl debug.surface_fan` an administrator can see the speed or choose a profile. We never ask for a least speed, so the fan may stand still while there is little to do.
- The time at the start comes from the SAM too. The kernel begins every start at one fixed date; about five seconds in, `Calendar` in `Sam.h` reads the SAM's clock (UTC, it also runs while the machine is off) and sets the system's. It is only read, and a time that the network or the user has set already stays.
- `diagnostics/power_report.py` puts the power chip's record into words.
- `drivers/audio/` is the sound: `SurfaceAudio.cpp` is the kernel driver, `AdspStart.h` and `AdspLink.h` start the audio processor and talk to it, `SoundEngine.h` plays and records, `Codec.cpp` has the amplifiers and microphones, and `hal/` is the system's sound plug-in.
- `drivers/sensors/` reads the sensors through the audio processor. `SensorHost.h` and `SensorFiles.h` give it the settings files it asks for, `pack.py` packs them, and `SensorStream.h` finds one sensor and asks it for readings:
  - `LightSensor.h` is the ambient light and its colour.
  - `MotionSensors.h` is the accelerometer, the gyroscope, the compass, gravity and orientation. The accelerometer always runs, slowly. The others are tried once after the start, with the result in the journal, and are then only on while a program reads them.
  - `MotionReport.h` and `MotionDevice.h` give them to the system as one standard HID sensor device. macOS has no interface of its own for apps to read such sensors on a Mac; programs that can read HID sensors can use them. `diagnostics/motion.c` shows the values live.
- Automatic rotation has three steps. `drivers/sensors/Posture.h` decides which edge of the panel is up, the background program in `userspace/rotation/` asks WindowServer to turn the picture, and then tells the drivers the angle that is shown.
  - WindowServer takes care of the turned picture and of where touches land, so the touch driver always reports the panel's own coordinates.
  - Upside down, the left and right speakers change places. In landscape the left volume button is always the louder one, in portrait the upper one.
  - A picture turned by hand stays until the machine is held another way. `surface-rotation lock` keeps it as it is, `unlock` lets it turn again, `status` shows the state and `turn 90` turns it by hand.
- `drivers/camera/` has the cameras: `SurfaceCamera.cpp` is the kernel driver, `CameraBoard.h` has the power, the lights and the control bus, `CameraPath.h` receives pictures, `CameraTake.h` takes one after the other and sets the exposure, `SurfaceISP.c` processes them, and `cmio/` is the extension for apps. `module.py` reads the camera settings from the owner's Microsoft driver package.
- `platform/HardBoard.h` is the hardware layer both drivers share, and `platform/DataFile.h` reads the firmware files. The protocols and the order follow Guoguang's eaa3489; each file says at its top where it comes from and what differs on the X2.
- `diagnostics/SurfaceLab.cpp` and `diagnostics/lab/` are for development only: a program tries the hardware step by step over the network. Only the kernel of 27.3-0.1.9 has it; no later one does, and a test checks that.
- `drivers/storage/` has two parts. `StorageMapper.inc` and `Media.h` belong to the startup disk, the T5. The others belong to the internal SSD: `DiskBoot.h` asks the firmware for its place, in the loader; `NvmeStream.h` makes its own table for what it may reach in the memory, with the steps of `drivers/wifi/WifiSmmu.h`; `NvmeDisk.h` talks to it and finds out which partitions are ours (the rules and the list of commands are there, and only these partitions can be written); `DiskRequest.h` decides which requests of the system are served; `DiskLanes.h` divides them into commands that are under way at once, and keeps the order where it matters, while helper threads share the copying and the answers; `DiskBoard.h` has the registers and the memory of this machine; `SurfaceNVMe.cpp` is the driver, which gives the disk to the system, also to start from. `SmmuTurn` in `platform/Shared.h` looks after the command queue that it shares with Wi-Fi. `tests/storage/run_nvme.py` lets the same code read and write an emulated disk in QEMU.
- Installing on the internal SSD: `installer/disk_layout.py` defines the three partitions; `installer/internal_image.py` and `apfs_ids.py` make an image with new identities from the T5's system; `installer/external_parts.py` puts it into the free space of the T5; `installer/internal/` has the program that installs on the Surface, and two small tools for Windows. With `boot/OwnPartition.h` and `OwnStart.h` the menu knows its own partition and keeps an entry of the firmware. `tests/system/run_internal.py` goes the whole way in an emulator. To update an installed system, `installer/start_update.py` packs a new start partition, and `installer/internal/start.sh` looks for the graphics driver on the Surface and then writes it. See [macOS and Windows on the internal disk](internal-disk.md).
  - A version on trial: `boot/TrialStart.h` decides in the loader between `\EFI\UniXNU` and `\EFI\Trial`, and starts each new version once; `installer/start_update.py --trial` packs the two versions; the watchdog in `platform/SurfaceOff.cpp` restarts a version that nobody confirms. `tests/system/run_internal.py trial` checks the image that is to be written in the emulator.
  - The kernel's last words: the start partition has a file whose place is taken in advance, `LASTWORD.LOG`. When the kernel crashes, `drivers/storage/LastWords.h` writes the end of its log there directly, without the file system and nowhere else. `installer/last_words.py` makes the file and reads the record; `diagnostics/crash.c` makes the system crash on purpose, to check it.
- `deprecated/gpu/` has the GPU routes we no longer use. They are neither built nor tested, see [the notes there](../../deprecated/gpu/README.en.md). `vulkan/translator/` in it is GPL-2.0.
- `drivers/video/` is the video unit (27.3-0.3.1): `VideoPower.h` has power and clocks, `VideoStart.h` the memory it may reach and the firmware's start, `VideoRoom.h` the addresses for each of the films that are decoded at once, `PictureCopy.h` the threads that copy a large picture together, `HeldSurfaces.h` the surfaces that are kept while a film runs, `VideoEngine.h` the sessions that decode and encode (upstream's, without the parts about its chip), and `SurfaceVideo.cpp` is the driver. `helper/` builds upstream's helper program. `installer/video.py` packs the firmware with it, and `installer/internal/video.sh` installs or removes both. `tests/video/Machine.h` is a model of the chip that fails a test at any register without power or clock. When a film begins or ends, several threads make its memory or give it back without the unit's lock (`DmaMemory` in `VideoEngine.h`, patch 0004), so the films that run go on; in the helper program each film is opened by its own thread.
- `drivers/npu/` is the NPU. In the kernel: `NpuStart.h` has its numbers and rails (the start itself is shared with the audio processor, `drivers/audio/AdspStart.h`), `NpuLink.h` the link, `NpuCalls.h` several calls at a time, `NpuSession.h` a program's space of addresses, the memory that it lends and its calls, `NpuListener.h` the files that the NPU itself asks for, `Wishes.c` upstream's answers to what it asks, with one number put right, `NpuDoor.h` the way in for programs (upstream's interface, only for root), `AneDoor.h` the neural engine that the system sees and the door of the service that answers for it (27.3-0.5.0), `AneQueue.h` the requests on their way between them, `AneBoard.h` shared pictures and events, and `SurfaceNpu.cpp` is the driver, which begins as soon as the Data volume is there; `surface-npu=0` switches it off. `user/build.sh` builds upstream's library, the module that calculates on the NPU and his test, and our `npu-check`, which goes step by step. The module has two changes for the X2: `user/floats.h` keeps the vector units' inner format out of memory (`floats.py` checks the compiled code), and `user/patches/0001` takes the matrix unit in another way. It also builds upstream's two services: `x1e-npud` has the NPU, and `x1e-aned` is there in place of Apple's service for the neural engine; what is changed in them is in `user/patches/0002`, and their jobs are in `user/services/`. `installer/ane.py` packs the two, and `installer/internal/ane.sh` installs them or takes them away. `installer/npu.py` packs it all, and `installer/internal/npu.sh` installs it or takes it away. `tests/npu/` has a model of the hardware, `Machine.h`, and of the NPU in it, `Programs.h`; `Kernel.h` stands in for the kernel's interface.
- `drivers/usb4/` has the USB4 and Thunderbolt disks, and turns USB 3 with the plug: `Usb4Ports.h` has the hardware of the two USB-C ports, `Usb4Phy.h` the values and the order of the PHY, `Usb4Router.h` starts and stops a router, `Usb4Trial.h` looks and tries, `Usb4Link.h` brings up the link and reads what the device is, `Usb4Pcie.h` starts the tunnel's PCIe port and finds the disk, `Usb4Disk.h` and `TunnelBoard.h` join it to the NVMe driver, `Cable.h` decides what happens by itself with a plug, `CableDisk.h` is the disk that the system sees, `PlugLink.h` asks the SOCCP processor what is plugged in, and `SurfaceUSB4.cpp` is the kernel driver, which works by itself when the system starts from the internal disk; looking and trying by hand are for root only. `firmware.py` takes the two programs out of the Surface's own Windows driver. Feasibility and the next steps are in [usb4.md](usb4.md).
- `drivers/cpu/` is the CPU's clock: the driver and its self-test (`SurfaceCPU.cpp`), the choice of a level by load (`CpuScale.h`) and the protocol to the power processor (`Scmi.h`). `CorePick.h` lets the system take the faster group of cores first; `MemoryVote.h` and `MemoryClock.h` ask for faster memory while the processors work. `UnusedParts.h` switches off at the start what the firmware leaves on and the tablet does not use.
- `platform/SecureCall.h` is the only way to ask the secure world, one driver at a time (27.3-0.3.2).
- `platform/Shared.h` has what the clocks need to know from other drivers: frames, requests to the disk, and power; and `platform/Tsens.h` reads the chip's temperature sensors.
- The serial line of Bluetooth: `drivers/bluetooth/BluetoothSpeed.h` raises it from 115200 to 3.2 Mbaud, goes back if that fails, and lowers it again before the system ends; `BluetoothLine.h` reads while it sends, and wakes a sleeping controller before a command. `air` in `platform/Shared.h` tells Bluetooth who else is on 2.4 GHz.
- Touch: `drivers/touch/Touch.h` takes the fingers out of the panel's report, and `TouchDriver.h` gives them to the system. `Gestures.h` knows one gesture: a finger that slides up or down along the right edge sets the brightness. Of a tap there, or a finger that comes in from the edge, the system hears afterwards when and where it came down. `TouchPace.h` says how often the panel is looked at (every 2 ms with a finger on it, else 8) and how often it may be started anew after errors.
- `platform/LineTrust.h` lets the Wi-Fi, the Bluetooth controller and the touch panel tell the driver by an interrupt, and checks whether that can be relied on; if not, the driver keeps looking by the clock.
- `drivers/wifi/WifiCountry.h` takes the country's code from what the access points around announce, and `surface_mhi.py` hands it to the Wi-Fi component. `WifiScanCacheNotify.h` is from Guoguang's project: it tells the system once more, after it has fetched the results of a scan. The start argument `x1e-awdl=1` (`installer/desktop.py`) switches on `awdl0`, the interface of AirDrop.
- `drivers/display/SurfacePanel.cpp` handles the panel's brightness and the touch driver's requests, apart from the display's driver in the same extension.
- Refresh rate: `drivers/display/PanelRate.h` changes between 60 and 120 Hz, and `PanelStill.h` shows a picture that stands at 30 Hz, after proving at every start that it works; `RateDriver.h` decides when.
  - Brightness: `Panel.h` writes to the panel and reads back. `X1EBacklight.h` is the service that the system sees; it also puts the panel out and lights it again, and goes on trying until it is lit.
    - `PanelLight.h` is the light the panel gives at each level, as measured on the Surface. The two used to be taken as proportional, and every level but the highest was darker than the system had asked for: with the slider in the middle about a third of it.
    - The slider's 17 steps are `kSliderNits` in `X1EBacklight.h`: from 2 to 600 nits with 140 in the middle, each step a little larger than the one before, so that they look alike. The curve the system makes by itself has a bend in the middle.
    - The service says that this display does not take part in saving energy (`energy-saving` is 0). Otherwise the system ends the slider at half of the light (on battery) or two thirds (on mains) while automatic brightness is on and the room is not bright.
  - Display off: `SurfaceScanout.h` makes the picture black and keeps the desktop, then the level goes to 0. Coming back, the picture is there before the light.
  - Colours: `SurfaceDisplay.cpp` tells the system the panel's own range of colours. `PanelColor.h` takes Night Shift's matrix, `X1EDpuPcc.h` (upstream's) converts it, and `tint` in `DisplayEngine.h` writes it to the display's hardware, which is not touched as long as Night Shift is off.

## Upstream code

`third_party/snapdragon-hackintosh/` holds the parts of Guoguang's project (eaa3489) that the Surface does not use yet. The folders it does use have moved to `drivers/`, `kernel/` and others with their license notices; `drivers/wifi/patches/` and `deprecated/gpu/vulkan/translator/` are GPL-2.0 and kept apart. When upstream is merged, Git finds the new places by renames.

## Building and checking a candidate

From the root of the repository, with the candidate's folder, which has the firmware in `firmware/`:

```sh
D=build/surface-m7/$(python3 platform/version.py)
bash scripts/release/kernel.sh "$D"
python3 drivers/gpu/turnip/build.py all
python3 drivers/gpu/turnip/build.py programs
zsh scripts/release/tests.sh "$D"
python3 drivers/gpu/turnip/build.py rings
bash scripts/release/usb.sh "$D"
```

The scripts that write the boot disk contain its identifiers and stay out of the repository.
