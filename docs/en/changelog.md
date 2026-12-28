# Changelog

[简体中文](../zh-CN/changelog.md) · **English**

A version is `<macOS version>-<our port's version>`, for example `27.3-0.0.1`.

- The first part is the macOS that the version is built for and tested with. It changes only when we move to another macOS.
- The second part is ours. Every version that goes to the Surface gets a new number, also if it turns out not to work.
- The newest version is on top. Each entry says what changed, what was measured on the Surface, and what is not known. Something checked on a Mac alone is marked as such.

## 27.3-0.0.6 (2026-12-28)

It has run on the Surface once. **For the first time the CPU's clock follows the load**, and dragging a window is smoother again.

**CPU: the second group of cores follows too**

- With 27.3-0.0.5 cores 0 to 5 changed their clock exactly as told, while cores 6 to 11 answered "done" and did not move. Another controller is in charge of them, by a fast channel that the chip's firmware names. Linux prefers that way as well. The second group now uses it.
- Each group has its own self-test. If the second one still does not follow, the clock of the first follows the load alone, and they are no longer both switched off.
- If the machine resets at the second group's step, the next start governs the first group only.

**Checked on a Mac**

- The simulated machine answers as the Surface did with 27.3-0.0.5: the second group ignores ordinary commands and follows the fast channel only. A channel without effect, one at another address and a reset in the middle are tested too.
- The other unit tests, the replay of the logs, and a rehearsal of the update of the startup disk and of going back to 27.3-0.0.5.

**Measured on the Surface** (one start, about two and a half minutes, on external power)

- **The clocks of both groups follow the load**: set to 2208, 4032 and 3436 MHz, the second group ran at 2206, 4028 and 3432. The level changed 788 times without a failure, up to the highest with work and down to 0.9 GHz without.
- The CPU reached 58.5 °C at most. The GPU was at work at 1350 MHz for 90 s and reached 48.0 °C. Neither was slowed down for heat.
- **Dragging a window**: 115.7 FPS on average (108.8 with 27.3-0.0.5). 95 % of the frames came within 8.8 ms (16.7 before), 99 % within 16.9 ms, and the slowest 1 % ran at 44.8 FPS (38.8 before). All four of our goals for 60 Hz are met for the first time. The longest pause is still about 50 ms.
- The display was lit after 36.8 s. 27.3-0.0.5, where the CPU's clock did not follow the load, was slower than 27.3-0.0.4 too, so this is not the reason. The cause is not known.

**Not known yet**

- How much power it saves when nothing is done for a while, and how it behaves on the battery.

## 27.3-0.0.5 (2026-12-28)

It has run on the Surface once. The GPU is stable at 1350 MHz and dragging a window is clearly smoother. The CPU's clock does not follow the load yet.

**No less speed on the battery**

- The battery limits of 27.3-0.0.4 are all off, also those for a low charge and for much power out of the battery. The CPU and the GPU may go as high as on external power, and the battery may last less long. The limits by temperature stay.

**The CPU's clock really follows the load**

- 27.3-0.0.4 did not read the whole table of levels, so its self-test did not let it start. The power processor gives one level with each answer, and the driver asked eight times at most. Now it asks until none is left, about 18 for each group, once during the start.
- While frames are moving, the cores never run below the clock that the firmware gave them. So it cannot be slower than before.
- The self-test is more patient: it waits up to 75 ms for a level before it judges the clock. If it does not pass, the raw data needed to find out why are all in the log.

**GPU**

- 1070 MHz has passed, so this version no longer goes step by step: up to 1350 MHz from the start. If the machine freezes there, the next start stays at 1185 MHz. The limits by temperature stay.

**Checked on a Mac**

- The simulated machine now answers as the Surface does: one level at a time, with its real levels and limits. A clock that changes slowly is new.
- The other unit tests, the replay of the logs, and a rehearsal of the update of the startup disk and of going back to 27.3-0.0.4.

**Measured on the Surface** (one start, about 4 minutes, on external power)

- **The GPU passed at 1350 MHz**: 103 s of work without a hang, 45.3 °C at most.
- **Dragging a window**: 108.8 FPS on average, 86.6 with 27.3-0.0.2. 95 % of the frames came within 16.7 ms (25.1 before), 99 % within 17.2 ms (34.1 before), and the slowest 1 % ran at 38.8 FPS (21.1 before).
- **The CPU's clock did not follow the load**: set to 2073, 3417 and 3072 MHz, the first group ran at 2072, 3413 and 3072. The second accepted the commands and did not change, so the self-test switched it all off.
- The display was lit after 38 s, 4.5 s later than with the version before. The cause is not known.

**Not known yet**

- How it behaves on the battery.

## 27.3-0.0.4 (2026-12-28)

It has run on the Surface once. The start is normal again and the GPU went up to 1070 MHz. The CPU's clock did not follow the load yet.

**The slow start of 27.3-0.0.3 is repaired**

- The number of the command that asks for the CPU's levels is right now. If a limit is still found lowered, it is set back to the highest first.

**The CPU's clock follows the load**

- Each of the two groups of cores by itself. It goes up at once when there is work and down only after a while. While frames are moving it stays at 3 GHz or more on external power.
- The chip's firmware chooses the voltage for each level. We do not set it.
- Above 92 °C it goes down step by step, faster above 100 °C, and comes back only below 85 °C. Without a temperature it stays at 3 GHz or less.
- On the battery at most 3 GHz, and 2 GHz below 20 %. When more than 30 W flow out of the battery, it goes down further.
- It tests itself before it is used: the table has to make sense, and on each group three levels are set, read back and measured. If one does not fit, the level of the start is put back and the clock is left alone.
- Before the first use of each step its name is on the disk. If the machine resets there, the next start does not touch the CPU's clock. The boot argument `surface-cpu=0` turns all of this off.

**The GPU goes up to 1350 MHz**

- Three more steps, 1070, 1185 and 1350 MHz, with their settings from Linux too.
- It goes on from the 820 MHz that passed with 27.3-0.0.3. Each step still has to be at work for a minute before the next one opens.
- By temperature: 1350 MHz only up to 66 °C, 1185 MHz up to 69 °C, 1070 MHz up to 72 °C.
- On the battery at most 915 MHz, and 760 MHz below 20 %.

**Not included**

- The memory's clock. Linux has not published what this chip needs for it.

**Checked on a Mac**

- The whole CPU driver on a simulated machine: a normal start, an empty table, a clock that does not follow, a processor that stops answering, a lowered limit, a core that does not answer, a wrong account of the load. It went back or stopped as intended. The numbers of the commands are written into the test one by one, from Linux.
- 161 steady loads all get enough clock, and none makes it jump up and down.
- The other unit tests, the replay of the logs, and a rehearsal of the update of the startup disk and of going back to 27.3-0.0.3.

**Measured on the Surface** (one start, about 5 minutes)

- **The start is normal again**: the display was lit after 33.5 s, with 27.3-0.0.3 after 157 s. Frames, Wi-Fi and 120 Hz are fine too.
- **The CPU's clock did not follow the load**: only the first 8 levels were read, the self-test found the table incomplete, and no level was changed.
- The clock that the firmware gives the CPU: 3.07 GHz for cores 0 to 5, 3.43 GHz for cores 6 to 11.
- **GPU**: 915 and 1070 MHz each passed their minute. 1185 MHz was at work for 33 s without a hang and has not passed yet. 44.2 °C at most.

**Not known yet**

- What a clock that follows the load does for smoothness, heat and battery life.
- How it behaves on the battery. All tests on the Surface so far were on external power.

## 27.3-0.0.3 (2026-12-28)

It has run on the Surface once. **It starts very slowly and must not be used**: a command with a wrong number holds half of the cores at the lowest clock.

**The GPU's clock goes from 572 MHz up to 915 MHz, one step after the other**

- Each step comes with the setting of the adaptive clock that Qualcomm has published (ACD, mainline Linux `b6ff8cec8aaa`). It slows the clock for a moment when the voltage dips. These settings were not sent before. rc22 hung once at 915 MHz, but it also had another mistake that was repaired later, so it is not certain which of the two was the cause.
- They are sent in the order of Linux: first a notice to the chip's always-on processor, then the settings to the GPU's firmware. If the firmware refuses them, the GPU still works, at up to 572 MHz as in 27.3-0.0.2.
- 760, 820 and 915 MHz are not opened all at once. The next step opens when the one below has been at work for a minute and has finished 300 submissions. The progress is written to the disk first.
- After a hang, this version no longer uses that step or any above it. A normal shutdown does not touch the progress. Holding the power button counts as a hang.
- The limits by temperature stay: no 915 MHz above 75 °C, no 820 MHz above 80 °C, no 760 MHz above 85 °C.
- To read the progress first, the GPU starts only after the data volume is mounted. This should take 2 to 3 seconds longer, while the display is still dark.

**CPU: meant to be read only** (it did change a limit, see the measurements below)

- A new driver of its own, `SurfaceCPU`, asks the power processor which levels the two clusters have and which one is set, and measures the real clock of the 12 cores, every 10 seconds for at most 10 minutes.
- It also reads the GPU's speed grade from the fuses once, in preparation for 1350 MHz.
- The name of each of these places is on the disk before it is touched for the first time. If the machine resets there, the next start leaves out all of the CPU's readings.

**Other**

- The changed identifier of the display from 27.3-0.0.2 is gone. It had no effect on the Surface.

**Checked on a Mac**

- GPU firmware that accepts, refuses or does not answer, simulated, and the exchange with a simulated always-on processor.
- The questions about the CPU, against a simulated power processor. This test did not find the mistake, since it had the same wrong number as the driver.
- The way the clock is measured gives 4.51 GHz on an M4 Pro, which runs at 4.5 GHz. Whether it is as exact on this Qualcomm chip is not known.
- The other unit tests, the replay of the logs, and a rehearsal of the update of the startup disk and of going back to 27.3-0.0.2.

**Measured on the Surface** (one start, about 10 minutes)

- **A slow start**: the display was lit after 157 s, with 27.3-0.0.2 after 33 s. Cores 0 to 5 stayed at 354 MHz, cores 6 to 11 ran at 3.43 GHz. The cause is a wrong command where the table of levels was meant: number 5 sets the limits of the clock, and the table is number 4. The wrong number comes from the reference code, and we had not checked it against the protocol. Up to it both versions start at almost the same pace, and after it this one is several times slower.
- **Slow frames too**: the first frame did not reach the panel in time, and from then on the CPU copied each one, in 19.6 ms on average instead of 0.5 ms with 27.3-0.0.2. [inferred] This also comes from the slow CPU.
- **The GPU's steps work**: the firmware accepted the ACD settings. 572, 760 and 820 MHz each passed their minute. 915 MHz was at work for 53 s without a hang, 7 s short of passing. 41.5 °C at most.
- The highest clocks of the two groups of cores are 3.42 GHz and 4.03 GHz.
- The panel is at 120 Hz right from the start, Wi-Fi connected by itself, and a Bluetooth search received 15 replies.

**Not known yet**

- What clock the CPU ran at before the command.
- The full table of the CPU's levels. With the wrong command there was none.
- How much faster dragging a window gets. It was not measured this time.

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
- **Dragging a window**: 86.6 FPS on average (59.5 at 60 Hz), but less even. 95 % of the frames came within 25.1 ms (17.1 at 60 Hz), and the slowest 1 % ran at 21.1 FPS (33.4 at 60 Hz). The GPU needs 9.5 ms for a frame, more than the 8.35 ms of 120 Hz.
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
- Dragging a window: 59.5 FPS on average, 33.4 FPS in the slowest 1 % (rc32: 27.9). Nothing in graphics changed, so this shows how much a run varies. The goal of 42.7 is not reached.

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
