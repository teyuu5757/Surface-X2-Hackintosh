# USB4: feasibility, state and plan

**State: the USB4 routers of both USB-C ports start and answer on the Surface, and what is plugged in can be read (27.3-0.9.30, measured on 2026-12-31). No USB4 device was ever connected, so no data goes through it yet. It does nothing by default.**

Marks: [measured] on this Surface; [documented] from upstream, Linux or the ACPI tables; [inferred] no evidence yet.

## Conclusion

- **It can be done.** Upstream (Guoguang, eaa3489) has USB4 drives and Thunderbolt networking working on a Yoga with the Snapdragon X1E [documented]. Linux runs a Thunderbolt 4 dock with two lanes of 20 Gb/s on a Surface Laptop 8, which has a chip of our family [documented]. I found no record of USB4 running on a Surface Pro 12.
- **Displays are the hardest part.** We only drive the internal panel, so external displays need a driver first. USB on a dock comes next; upstream does not have it either.
- **The first step** starts a router, reads its configuration, and gives the USB-C port back to USB 3 as it was. It needs no USB4 device.

## What the two USB-C ports do today

| Item | State |
| --- | --- |
| Port 0 (USB controller 0x0a600000, the lower port) | USB 3 works; the T5 boot disk is on this port [measured]. When the system starts from the internal disk, a keyboard and an adapter work since 27.3-0.9.44 [measured] |
| Port 1 (0x0a800000, the upper port) | the USB controller works, with a mouse and a keyboard on a hub [measured]; USB 3 speed was never tested |
| External display | none; the display driver only handles the internal panel |
| Charging and power negotiation | done by the firmware and the SAM; we have no code for it and do not change it |
| What is plugged in, and which way round | can be read: the SOCCP processor reports two connectors (UCSI 2.1) and has accepted that it tells of plugs by itself [measured]. With an adapter plugged in, both ports report it, and that it offers USB and a display output [measured, 27.3-0.9.42] |
| PCIe for tunnels (PCI0 and PCI1 in ACPI) | never used; the internal disk and Wi-Fi are on two other PCIe ports and work [measured] |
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

- **Nothing may be plugged into the port**, or the driver refuses.
- **It needs two firmware files**, which are Qualcomm's and must not be committed. They are inside the Surface's own Windows driver `QcUsb4Filter8480.sys`. `python3 drivers/usb4/firmware.py DRIVER FOLDER` takes them out; they go to `/private/var/db/surface-2076` and belong to root. The driver checks their length and SHA-256.
- **Each step is on the disk before it is taken.** If the machine stopped in one, the next request says where and is refused, and only the one after that tries again. Nothing is ever tried when the system starts.
- It uses no interrupt, and changes no charging, no power setting and no chip's firmware.

## Measured on the Surface

[measured, 27.3-0.9.28 to 0.9.30]

- The router of port 0 is up after 65 to 69 ms, that of port 1 after 70. Both report 7 adapters: two lanes, the host interface, PCIe, USB 3 and two DisplayPort.
- 2010 questions after each start were all answered right, with none late. Port 0 was started 5 times, port 1 once.
- After the stop the port is USB 3's again, and both USB controllers go on running.
- The firmware had left no rule for the routers' access to memory, and the supply is high enough.
- Port 1 was refused at first, by the driver itself: the newer microcontroller has a bit set in its state from the moment it has power, and the check wanted every word to be 0. Now it asks only whether it runs.

## Not known

- Whether a link comes up with a USB4 device or another computer at the other end.
- Whether a USB 3 device works in the port after the stop. All of the port's registers are written back, but nothing was plugged in.
- Whether the port's USB 3 controller is disturbed while USB4 has the PHY.
