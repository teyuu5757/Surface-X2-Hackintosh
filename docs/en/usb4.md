# USB4: feasibility, state and plan

**State: a Thunderbolt 3 disk works when it is plugged in, at 2.5 GB/s reading and 2.6 GB/s writing (27.3-0.9.52, measured on 2027-01-01 with a Ugreen case, in both ports). A USB4 case takes the same code, but none was tried yet. Docks and displays do not work.**

Marks: [measured] on this Surface; [documented] from upstream, Linux or the ACPI tables; [inferred] no evidence yet.

## Conclusion

- **It can be done.** Upstream (Guoguang, eaa3489) has USB4 drives and Thunderbolt networking working on a Yoga with the Snapdragon X1E [documented]. Linux runs a Thunderbolt 4 dock with two lanes of 20 Gb/s on a Surface Laptop 8, which has a chip of our family [documented]. I found no record of USB4 running on a Surface Pro 12.
- **Displays are the hardest part.** We only drive the internal panel, so external displays need a driver first. USB on a dock comes next; upstream does not have it either.
- **The first step** starts a router, reads its configuration, and gives the USB-C port back to USB 3 as it was. It needs no USB4 device.

## What the two USB-C ports do today

| Item | State |
| --- | --- |
| Port 0 (USB controller 0x0a600000, the lower port) | USB 3 works; the T5 boot disk is on this port [measured]. When the system starts from the internal disk, a keyboard and an adapter work since 27.3-0.9.44 [measured] |
| Port 1 (0x0a800000, the upper port) | the USB controller works, with a mouse and a keyboard on a hub [measured]; a disk case reads 585 MB/s by USB 3, and 1020 MB/s with four readers [measured, 27.3-0.9.48] |
| External display | works with an ordinary USB-C dock in both ports [measured, 27.3-0.10.39]; not through Thunderbolt or USB4 |
| Charging and power negotiation | done by the firmware and the SAM; we have no code for it and do not change it |
| What is plugged in, and which way round | can be read: the SOCCP processor reports two connectors (UCSI 2.1) and has accepted that it tells of plugs by itself [measured]. With an adapter plugged in, both ports report it, and that it offers USB and a display output [measured, 27.3-0.9.42] |
| PCIe for tunnels (PCI0 and PCI1 in ACPI) | both have carried the Thunderbolt disk [measured, 27.3-0.9.52]. The internal disk and Wi-Fi are on two other PCIe ports |
| Access to memory (SMMU) | the one for ordinary devices is in use for sound, cameras and video [measured], and the routers belong to it [documented]. The one for PCIe has a second stage from the firmware that stalls unmapped accesses, so it needs tables of our own [measured, internal disk] |

## Who drives it in macOS

Only our own code can.

- The 26C60 kernel used on the Surface contains none of Apple's Thunderbolt drivers [measured, in the kernel file].
- On Apple silicon Macs, Apple's Thunderbolt driver only matches Apple's own hardware (a device called `acio`), not a standard USB4 host controller [measured, in the driver descriptions of macOS 27.2.1].
- Upstream also has its own connection manager, and uses classes with Apple's names so that System Information can show it. We follow that.

## The three tunnels, and networking

| Use | Difficulty | Needs | Upstream |
| --- | --- | --- | --- |
| Thunderbolt networking (to another Mac) | low | only the link; can be tested with a Mac and a Thunderbolt cable | yes, can be ported |
| PCIe (USB4 drives) | medium | the link, one more PCIe port and SMMU tables of our own; the register addresses are the X1E's [documented] | yes, for certain drive enclosures |
| USB 3 (the USB ports of a dock) | medium to high | the link; it uses the existing USB controller but has to change where its lanes come from | no; Linux has it |
| DisplayPort (monitors) | high | a driver for external displays first | no tunnel, only monitors connected directly |

Suggested order: router start, plug events, link, Thunderbolt networking, PCIe, USB 3, displays.

## What differs from upstream (X1E)

| Item | X1E | This Surface (X2) | Source |
| --- | --- | --- | --- |
| Routers | three ports, three routers | two ports, with routers 0 and 1; router 2 has no connector, and the code leaves it alone | [documented] ACPI tables (UBF0, UCSI) |
| Addresses | 0x15600000, 0x15700000, 0x15500000 | 0x15600000, 0x15800000 | [documented] ACPI tables |
| Clocks, resets, power | the X1E's table | all different, one table for each port | [documented] Linux `gcc-glymur.c`; 70 numbers compared by a script |
| PHY | v6 | v8, with other blocks and values | [documented] omarchy-pkgs 2400 and 2906; the order of the writes compared one by one |
| Microcontroller | one kind | port 0 has the X1E's; port 1 has a newer kind with 17 more registers before the start | [documented] omarchy-pkgs 2851 |
| Power of the tunnel | not switched separately | has to be on first, or touching some registers of router 1 restarts the whole machine | [documented] measured on a Surface Laptop 8 |

## Running it

The driver is `drivers/usb4/SurfaceUSB4.cpp`. Since 27.3-0.9.46 it makes USB 3 follow the direction of the plugs in both ports by itself after the start (`follow`, see the changelog). Nothing that has to do with USB4 runs by itself; only root can make it work:

```bash
sudo sysctl debug.surface_usb4=look
```

`look` only reads and needs no firmware. `sysctl debug.surface_usb4` shows the result, which also goes to the journal.

What is in both ports:

```bash
sudo sysctl debug.surface_usb4=plug
```

Written again, `plug` shows what is known now. `pan` has the SOCCP tell by itself what a plug is used for: USB 3, a display or USB4. **After that a dock may go from USB 3 to USB4, which carries no data yet**; a restart brings it back.

`0` or `1` starts the router of that USB-C port:

```bash
sudo sysctl debug.surface_usb4=0
```

- **With `0` or `1`, nothing may be plugged into the port**, or the driver refuses.
- **It needs two firmware files**, which are Qualcomm's and must not be committed. They are inside the Surface's own Windows driver `QcUsb4Filter8480.sys`. `python3 drivers/usb4/firmware.py DRIVER FOLDER` takes them out; they go to `/private/var/db/surface-2076` and belong to root. The driver checks their length and SHA-256.
- **Each step is on the disk before it is taken.** If the machine stopped in one, the next request says where and is refused, and only the one after that tries again. Nothing is ever tried when the system starts.
- It uses no interrupt, and changes no charging, no power setting and no chip's firmware.

When something does not come up (since 27.3-0.9.52), `open` does the same as `tunnel` below, but stays where it failed for 15 minutes. Registers can be read and written with `get` and `put`, and `go` tries it again. The start of `drivers/usb4/SurfaceUSB4.cpp` says how.

To bring up the link to a USB4 or Thunderbolt 3 device (since 27.3-0.9.47):

```bash
sudo sysctl debug.surface_usb4=link
```

Write `link` first and plug the device in afterwards. The driver waits five minutes, for either port. It starts that port's router, brings up both lanes, reads what the device is, watches the link for 20 seconds, then disconnects and gives the port back to USB 3. **It makes no tunnel, so a disk behind the device is neither read nor written.**

One step further, to the NVMe disk behind the device (since 27.3-0.9.48):

```bash
sudo sysctl debug.surface_usb4=tunnel
```

It is used like `link`. With the link up it reads the disk's model and the types of its partitions, measures how fast it reads, and compares the same part read twice. **The disk is only read, and the system does not see it.** Do not pull the cable while it runs.

## Disks that work when plugged in

Since 27.3-0.9.50, when the system starts from the internal disk, a USB4 or Thunderbolt 3 disk comes up by itself and is there like any external one, for reading and writing. 27.3-0.9.52 is the first version that did it with a real one.

- **Plug the disk in first, and the rest after it.** The firmware gives both USB-C ports together 22.5 W for what is plugged in: the first can have 15 W, and 7.5 W are left for the second [measured]. Without 15 W the Ugreen case does not say that it knows Thunderbolt, and works by USB 3 only. `plug` shows it: a port with `short=1` got too little.
- **Eject it before you unplug it**, like any other external disk.
- **Disks only.** If there is no NVMe disk behind the device, or three tries fail, the driver leaves it alone until it is unplugged. The firmware hears only once after a start whether the system takes tunnels [measured], so one device cannot be sent back to USB 3. A dock that knows USB4 or Thunderbolt therefore does not work for now. `surface-cable=0` in the boot arguments turns all of this off, and the dock should work by USB 3 as before [inferred].
- `ro` makes the Thunderbolt disk read only, `rw` ends that. After a restart it can always be written.

## Measured on the Surface

[measured, 27.3-0.9.52, a KLEVV C910 4 TB in a Ugreen Thunderbolt 3 case (Intel JHL7440), with its own cable]

- Two lanes of 20 Gb/s each, joined into one. 1000 questions to the device were all answered right.
- Upper port: one reader gets 2553 MB/s, four together 3041 MB/s, and 4 GiB are written to the file system at 2576 MB/s. Lower port: 2491, 3042 and 2376 MB/s.
- In both ports, 144 files had the sums that they have on the Mac, and 4 GiB and 2000 small files that were written came back the same after the disk was taken anew. There was no error and no access to memory that was not its own.
- It comes up by itself when it was plugged in before the start, and also when it is moved from the upper port to the lower one while the system runs (nothing was being read or written then, and nothing was mounted).

[measured, 27.3-0.9.28 to 0.9.30]

- The router of port 0 is up after 65 to 69 ms, that of port 1 after 70. Both report 7 adapters: two lanes, the host interface, PCIe, USB 3 and two DisplayPort.
- 2010 questions after each start were all answered right, with none late. Port 0 was started 5 times, port 1 once.
- After the stop the port is USB 3's again, and both USB controllers go on running.
- The firmware had left no rule for the routers' access to memory, and the supply is high enough.
- Port 1 was refused at first, by the driver itself: the newer microcontroller has a bit set in its state from the moment it has power, and the check wanted every word to be 0. Now it asks only whether it runs.

## Not known

- Whether a real USB4 case works, one with an ASM2464 for instance.
- Whether the disk always keeps its 15 W when it is plugged in first and the adapter second.
- What a real cable that is pulled during a transfer does. In the model it ends well.
- Whether the power for both ports is the same on the charger and on the battery.
