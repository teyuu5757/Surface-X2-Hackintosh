# USB4: state and plan

**State: the code of the first step is written and tested on a Mac only. It has never run on the Surface and is not in the kernel.** The system in daily use is not affected.

Marks: [measured] read on this Surface; [documented] from upstream, Linux or the ACPI tables; [inferred] no evidence yet.

## What the first step does

It starts the USB4 router of one USB-C port, reads its configuration, and gives the port back to USB 3 as it was. No USB4 device is needed for this, and nothing may be plugged into the port.

- `drivers/usb4/` starts and stops the router. It comes from Guoguang's `native-usb4` (eaa3489), which was written for the Snapdragon X1E.
- `diagnostics/lab/usb4.cpp` is the program for trying it. Each step is written to the disk before it is taken, so if the machine restarts, the last line names the step that went wrong.

## What differs from upstream (X1E)

| Item | X1E | This Surface (X2) | Source |
| --- | --- | --- | --- |
| USB-C ports and routers | three ports, three routers | two ports, with routers 0 and 1; router 2 has no connector, and the code leaves it alone | [documented] this machine's ACPI tables (UBF0, UCSI) |
| Router addresses | 0x15600000, 0x15700000, 0x15500000 | 0x15600000, 0x15800000 | [documented] this machine's ACPI tables |
| Clocks, resets, power | the X1E's table | all different, and spaced differently in the two ports, so each port has its own table | [documented] Linux `gcc-glymur.c`; 70 numbers compared by a script |
| PHY | v6 on N4 | v8 on N3, with other blocks and values | [documented] omarchy-pkgs 2400 and 2906; the order of the writes compared one by one |
| Microcontroller | one kind | port 0 has the X1E's; port 1 has a newer kind with another memory layout and 17 more registers before the start | [documented] omarchy-pkgs 2851 |
| Power of the tunnel | not switched separately | has to be on first, or touching some registers of router 1 restarts the whole machine | [documented] measured on a Surface Laptop 8, omarchy-pkgs 2851 |
| Receiver equalisation | 0x6f | 0x6f for both ports | [documented] this machine's ACPI tables (RXEQ) |
| Plug events | the audio processor (ADSP) | another processor (SOCCP) | [documented] Linux's device tree; we have no code yet that talks to it |

USB4 does work on this family of chips: Linux runs a Thunderbolt 4 dock on a Surface Laptop 8, with two lanes of 20 Gb/s [documented]. Somebody has written the description for the Surface Pro 12, but I found no record of USB4 running on this model.

## Trying it on the Surface

It needs a development kernel with `SurfaceLab` (which lowers the security of the machine, see 27.3-0.1.9).

1. Take the two programs out of the Surface's own Windows. The driver is in `Windows/System32/DriverStore/FileRepository/qcusb4filter8480.inf_arm64_*/`. The programs are Qualcomm's and must not be committed.

   ```bash
   python3 drivers/usb4/firmware.py QcUsb4Filter8480.sys build/usb4
   ```

2. Build the program on a Mac and copy it to the Surface.

   ```bash
   sh diagnostics/lab/build.sh build/usb4/usb4 usb4
   ```

3. Run `usb4 look` first. It only reads. Go on only when its result is as expected.
4. Start from the internal disk, unplug everything from both USB-C ports, the T5 too, and run `usb4 try 0 usb4-port0.bin`.
5. After port 0 has worked, try port 1: `usb4 try 1 usb4-port1.bin`.

What success looks like: the last step is `ready`, the router gives its version and a list of adapters, 10000 reads have no error, and a USB 3 stick still works after the stop.

## Not known

- Whether the host interface reports 3 paths. Upstream's ring accepts only 3; with another number, one check has to change.
- Whether macOS's USB 3 controller is disturbed while USB4 has the PHY. That is why nothing may be plugged in.
- Whether USB 3 comes back after the stop. It is done as upstream does it, but the register ranges of this chip are inferred from Linux's blocks. At worst the machine has to be restarted once.
- Whether the supply CX is high enough. USB 3 needs the same level and works, so it is inferred to be enough.

## Next steps

1. Do the first step on the machine.
2. Talk to the SOCCP: hear that a USB4 device was plugged in, how the plug sits and how fast the cable is, and ask it to allow USB4. Linux found that without asking, USB4 is never entered.
3. Bring up the link and read the device at the other end.
4. Add tunnels by use. Upstream has PCIe (USB4 drives) and Thunderbolt networking, which can be ported; it has no tunnels for USB 3 or displays, so docks will take longer.
