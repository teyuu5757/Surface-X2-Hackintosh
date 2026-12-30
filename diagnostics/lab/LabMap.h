// SPDX-License-Identifier: MIT
// What diagnostics/SurfaceLab.cpp opens to a program, for the kernel and for the program. Development only.
//
// The addresses are the X2's own: Linux's glymur.dtsi (which mahua.dtsi, this chip, leaves as it is here) and, for the cameras, the CAMSS
// nodes proposed for it. None of these places is memory that macOS uses: that begins at 0x8c0004000 on this machine.
#pragma once
#include <stdint.h>

enum LabKind : unsigned { LabRead, LabRegisters, LabMemory };       // LabMemory: RAM reserved for another processor, written through a buffer
struct LabPlace { const char *name; uint64_t at; uint32_t bytes; LabKind kind; };
enum LabWhich : unsigned { LabSmem, LabMutex, LabIpcc, LabRsc, LabCmdDb, LabAdsp, LabAdspDtb, LabSmmu, LabLpass, LabTlmm, LabCamera, LabGcc,
                           LabI2c5, LabRouter0, LabRouter1, LabUsbPhy, LabUsbAux, LabTcsr, LabUsb0, LabUsb1, LabPlaces };
static constexpr LabPlace labPlaces[LabPlaces] = {
    {"smem", 0xffe00000, 0x200000, LabRegisters},       // what the processors tell each other
    {"mutex", 0x01f43000, 0x1000, LabRegisters},        // the lock of its directory
    {"ipcc", 0x03e04000, 0x1000, LabRegisters},         // their doorbells
    {"rsc", 0x18920000, 0x10000, LabRegisters},         // votes for power and clocks
    {"cmddb", 0x81c60000, 0x20000, LabRead},            // and their names
    {"adsp", 0x89e00000, 0x3a00000, LabMemory},
    {"adspdtb", 0x8d800000, 0x80000, LabMemory},
    {"smmu", 0x15000000, 0x100000, LabRegisters},       // what the audio processor and the cameras may reach
    {"lpass", 0x06800000, 0x1000000, LabRegisters},     // the audio subsystem
    {"tlmm", 0x0f100000, 0xf00000, LabRegisters},       // the pins
    {"camera", 0x0ac00000, 0x200000, LabRegisters},
    {"gcc", 0x00100000, 0x1f9000, LabRegisters},        // the clocks that the cameras get from outside
    {"i2c5", 0x00b94000, 0x4000, LabRegisters},         // the cameras' power chip
    {"router0", 0x15600000, 0x100000, LabRegisters},    // USB4 (drivers/usb4/Usb4Ports.h): the two routers,
    {"router1", 0x15800000, 0x100000, LabRegisters},
    {"usbphy", 0x00fd4000, 0x14000, LabRegisters},      // the PHYs of both USB-C ports and the block that they share,
    {"usbaux", 0x088f0000, 0x4000, LabRegisters},       // the second port's own one,
    {"tcsr", 0x01fd5000, 0xc000, LabRegisters},         // the reference clock and the route,
    {"usb0", 0x0a600000, 0x10000, LabRead},             // and the two USB 3 controllers, to see whether something is plugged in
    {"usb1", 0x0a800000, 0x10000, LabRead},
};
enum : unsigned { LabBuffers = 0x100, LabPage = 16384, LabMost = 32u << 20 };
enum LabSelector : unsigned { LabHello, LabCall, LabBuffer, LabTell };

// The secure world's calls: which are there (service 6, command 1), and of the service that loads other processors (2) those for the audio
// processor (1) and its device tree (36, as for all chips since the SM8550): is it supported, the header, the place, start, stop, its table.
static constexpr bool labAllows(uint64_t fn, uint64_t first)
{
    const uint64_t what = fn & 0xffff;
    if ((fn & ~0xffffULL) != 0x42000000 && (fn & ~0xffffULL) != 0xc2000000) return false;
    if (what == 0x0601) return true;
    const bool load = what == 0x0201 || what == 0x0202 || what == 0x0205 || what == 0x0206 || what == 0x0207 || what == 0x0221;
    return load && (first == 1 || first == 36);
}
static_assert(labAllows(0x42000205, 1) && labAllows(0x42000206, 36) && !labAllows(0x42000206, 13) && !labAllows(0x42000c1c, 1) && !labAllows(0x84000008, 1));
