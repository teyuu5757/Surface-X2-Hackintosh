// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.1.9. What the drivers of the sound, the sensors and the cameras have under them in the kernel: the places of the hardware, memory for a
// device, the secure world and the always-on processor. The parts above (AdspStart.h, SoundEngine.h, CameraTake.h) know only the names, and ran
// on the machine from a program with the same names before they came here (diagnostics/lab).
//
// The addresses are the X2's own: Linux's glymur.dtsi (which mahua.dtsi, this chip, leaves as it is here) and, for the cameras, the nodes
// proposed for it. None of these places is memory that macOS uses: that begins at 0x8c0004000 on this machine.
#pragma once
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include "Aoss.h"
#include "Platform.h"
#include "SecureCall.h"
#include "Timeline.h"

namespace surface8 {
struct HardBoard {
    enum Place : unsigned { Smem, Mutex, Ipcc, Rsc, CmdDb, Adsp, AdspDtb, Smmu, Lpass, Tlmm, Camera, Gcc, I2c5, Cache, CacheAll, Video, VideoCc, VideoRam,
                            Cdsp, CdspDtb, Router0, Router1, UsbPhy, UsbAux, Tcsr, Usb0, Usb1, DispCc, Screens, Places };
    enum Kind : unsigned { Look, Registers, Ram };              // RAM: reserved for another processor, written past the caches
    struct Window { uint64_t at; uint32_t bytes; Kind kind; };
    static constexpr Window windows[Places] = {
        {0xffe00000, 0x200000, Registers},      // what the processors tell each other
        {0x01f43000, 0x1000, Registers},        // the lock of its directory
        {0x03e04000, 0x1000, Registers},        // their doorbells
        {0x18920000, 0x10000, Registers},       // votes for power and clocks
        {0x81c60000, 0x20000, Look},            // and their names
        {0x89e00000, 0x3a00000, Ram},
        {0x8d800000, 0x80000, Ram},
        {0x15000000, 0x100000, Registers},      // what the audio processor and the cameras may reach
        {0x06800000, 0x1000000, Registers},     // the audio subsystem
        {0x0f100000, 0xf00000, Registers},      // the pins
        {0x0ac00000, 0x200000, Registers},
        {0x00100000, 0x1f9000, Registers},      // the clocks that the cameras get from outside
        {0x00b94000, 0x4000, Registers},        // the cameras' power chip
        {0x21800000, 0x100000, Look},           // the system cache's first bank
        {0x20400000, 0x100000, Registers},      // and all of its banks at once
        {0x0aa00000, 0xf0000, Registers},       // the video unit, its clocks, and what is reserved for its firmware
        {0x0aaf0000, 0x10000, Registers},
        {0x92900000, 0xc00000, Ram},
        {0x8d900000, 0x4000000, Ram},           // the NPU's processor and its device tree
        {0x91900000, 0x80000, Ram},
        {0x15600000, 0x100000, Registers},      // USB4 (drivers/usb4/Usb4Ports.h): the routers of both USB-C ports,
        {0x15800000, 0x100000, Registers},
        {0x00fd4000, 0x14000, Registers},       // the PHYs of both with the block that they share, and the second one's own block,
        {0x088f0000, 0x4000, Registers},
        {0x01fd5000, 0xc000, Registers},        // a reference clock and the route,
        {0x0a600000, 0x10000, Look},            // and the USB 3 controllers, to see whether something is plugged in
        {0x0a800000, 0x10000, Look},
        {0x0af00000, 0x20000, Registers},       // the display's clocks, and the DisplayPort controllers of both USB-C ports (drivers/usb4/Screen.h)
        {0x0af54000, 0x1c000, Registers},                      // four DisplayPort controllers; the last is the panel's, which is only read
    };
    struct Memory { volatile uint8_t *data = nullptr; uint64_t at = 0; uint32_t bytes = 0; };
    struct Answer { int64_t x0; uint64_t x1, x2, x3; bool fine() const { return !x0 && !x1; } };

    IOMemoryMap *map[Places]{};
    volatile uint8_t *base[Places]{};
    IOBufferMemoryDescriptor *arena = nullptr;
    volatile uint8_t *room = nullptr;
    uint64_t roomAt = 0;
    uint32_t roomBytes = 0, used = 0;
    unsigned outside = 0;                       // wrong offsets, which touch nothing
    surface6::PlatformClient platform{};
    surface6::Shared *shared = nullptr;
    bool talks = false;                         // SAY goes to the journal

    // WHICH: bits of the places. BYTES of memory for devices, in one piece, past the caches, which stays for good.
    bool open(unsigned which, uint32_t bytes)
    {
        if (!platform.find(5) || !(shared = platform.shared())) return false;
        for (unsigned i = 0; i < Places; ++i) if (which >> i & 1 && !show(Place(i))) return false;
        arena = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
            IOOptionBits(kIODirectionInOut) | IOOptionBits(kIOMemoryPhysicallyContiguous) | IOOptionBits(kIOMapWriteCombineCache), bytes, 0xfffffff000ULL & ~uint64_t(16383));
        IOByteCount run = 0;
        if (!arena || arena->prepare() != kIOReturnSuccess || !(roomAt = arena->getPhysicalSegment(0, &run, kIOMemoryMapperNone)) || run < bytes) return false;
        room = static_cast<volatile uint8_t *>(arena->getBytesNoCopy());
        roomBytes = bytes;
        return true;
    }
    // One place, and away with it again. What belongs to the secure world while a firmware runs in it may have no place here meanwhile: the processor
    // reads ahead wherever it may, and there it may not (iris_firmware.c: memremap only while the firmware is brought). And the NPU's 64 MiB are too
    // much of the kernel's addresses for something that is written once (27.3-0.3.5).
    bool show(Place p)
    {
        const Window &w = windows[p];
        if (map[p]) return true;
        auto *d = IOMemoryDescriptor::withPhysicalAddress(w.at, w.bytes, w.kind == Look ? kIODirectionIn : kIODirectionInOut);
        if (!d) return false;
        map[p] = d->createMappingInTask(kernel_task, 0, kIOMapAnywhere | (w.kind == Ram ? kIOMapWriteCombineCache : kIOMapInhibitCache) | (w.kind == Look ? kIOMapReadOnly : 0));
        d->release();
        if (map[p] && map[p]->getLength() < w.bytes) OSSafeReleaseNULL(map[p]);
        if (map[p]) base[p] = reinterpret_cast<volatile uint8_t *>(map[p]->getVirtualAddress());
        return map[p];
    }
    void hide(Place p)
    {
        __asm__ volatile("dsb sy" ::: "memory");
        base[p] = nullptr;
        OSSafeReleaseNULL(map[p]);
    }
    bool within(Place p, uint32_t at) { if (base[p] && !(at % 4) && at <= windows[p].bytes - 4) return true; ++outside; return false; }
    volatile uint8_t *at(Place p) { return base[p]; }
    uint32_t get(Place p, uint32_t o) { return within(p, o) ? *reinterpret_cast<volatile uint32_t *>(base[p] + o) : 0; }
    void set(Place p, uint32_t o, uint32_t v)
    {
        if (within(p, o)) *reinterpret_cast<volatile uint32_t *>(base[p] + o) = v;
        __asm__ volatile("dsb sy" ::: "memory");
    }
    static constexpr uint64_t address(Place p) { return windows[p].at; }
    static constexpr uint64_t bytes(Place p) { return windows[p].bytes; }
    // Zeros. Without room it says so once and for all: DATA null and FULL.
    bool full = false;
    Memory memory(uint32_t n)
    {
        Memory m;
        n = (n + 16383) & ~16383u;
        if (n > roomBytes - used) { full = true; return m; }
        m = {room + used, roomAt + used, n};
        used += n;
        for (uint32_t i = 0; i < n; i += 8) *reinterpret_cast<volatile uint64_t *>(m.data + i) = 0;
        __asm__ volatile("dsb sy" ::: "memory");
        return m;
    }
    // Short waits by the clock, longer ones asleep.
    void pause(unsigned us)
    {
        if (us < 40) { IODelay(us); return; }
        uint64_t due;
        clock_interval_to_deadline(us, kMicrosecondScale, &due);
        assert_wait_deadline(reinterpret_cast<event_t>(&used), THREAD_UNINT, due);
        (void)thread_block(THREAD_CONTINUE_NULL);
    }
    static uint64_t now() { return surface6::uptimeUs(); }
    static uint64_t clock() { return now(); }
    // One driver at a time at what they share: the box for power votes, and the free entries of the SMMU.
    surface6::RailWishes &rails() { return shared->rails; }
    void alone(bool on)
    {
        if (!on) { __atomic_store_n(&shared->alone, 0u, __ATOMIC_RELEASE); return; }
        for (;;) {
            unsigned none = 0;
            if (__atomic_compare_exchange_n(&shared->alone, &none, 1u, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return;
            IOSleep(1);
        }
    }
    // Only for loading the audio processor (1), its device tree (36), the video unit (9), the NPU's processor (18) and its device tree (37), and for the three parts of the video unit's addresses
    // (iris_glymur_tz_cp_config: its firmware, the protected ones, which nobody here uses, and all others). x0 = 1: to be called again, its session in x6 (Linux's qcom_scm-smc.c).
    Answer call(uint32_t what, uint32_t kinds, uint64_t a = 0, uint64_t b = 0, uint64_t c = 0, uint64_t d = 0)
    {
        const bool image = what >> 8 == 2 && (a == 1 || a == 36 || a == 9 || a == 18 || a == 37);
        const bool parts = what == 0xc08 && !b && ((a == 0 && !c && d == 0x1000000) || (a == 1 && c == 0x1000000 && d == 0x24800000) ||
                                                   (a == 5 && c == 0x25800000 && d == 0xda600000));
        if (!image && !parts) return {-1, 0, 0, 0};
        const auto r = surface6::SecureCall::make(shared->secure, [](uint64_t fn, uint32_t k, uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t session) {
            register uint64_t x0 __asm__("x0") = fn;
            register uint64_t x1 __asm__("x1") = k;
            register uint64_t x2 __asm__("x2") = a;
            register uint64_t x3 __asm__("x3") = b;
            register uint64_t x4 __asm__("x4") = c;
            register uint64_t x5 __asm__("x5") = d;
            register uint64_t x6 __asm__("x6") = session;
            register uint64_t x7 __asm__("x7") = 0;
            __asm__ volatile("smc #0" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4), "+r"(x5), "+r"(x6), "+r"(x7) :
                             : "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "cc", "memory");
            return surface6::SecureCall::Answer{int64_t(x0), x1, x2, x3, x6};
        }, [](unsigned ms) { IOSleep(ms); }, 0x42000000u | what, kinds, a, b, c, d);
        return {r.x0, r.x1, r.x2, r.x3};
    }
    unsigned tell(const char *text)
    {
        auto *a = IONew(surface6::Aoss, 1);
        if (!a) return 99;
        *a = {};
        const unsigned rc = a->send(text, shared->always);
        IODelete(a, surface6::Aoss, 1);
        return rc;
    }
    // Only errors and the few steps of the start; one line each.
    void say(const char *format, ...) __attribute__((noinline, format(printf, 2, 3)))
    {
        char text[400];
        va_list v;
        va_start(v, format);
        (void)vsnprintf(text, sizeof(text), format, v);
        va_end(v);
        if (talks) platform.line("Surface M64 %s", text);
    }
};

// Whether a driver may begin: its word of eight letters on the volume. "step": the last start or use has not come to its end, so the machine
// stopped in it, and this one start goes without; the next may try again.
struct Trail {
    const char *name;
    bool may()
    {
        char word[surface6::DataNote::size + 1];
        const int err = surface6::DataNote::read(name, word);
        if (err) return err == ENOENT;
        if (strncmp(word, "step", 4)) return true;
        (void)surface6::DataNote::write(name, "skipped");
        return false;
    }
    void step(const char *what) { char w[9] = "step"; strlcpy(w + 4, what, 5); (void)surface6::DataNote::write(name, w); }
    void good() { (void)surface6::DataNote::write(name, "ok"); }
    // The volume is there, or not within ten minutes.
    static bool wait()
    {
        for (unsigned i = 0; !surface6::DataVolume::mounted(true); ++i) {
            if (i == 3000 + 540) return false;
            IOSleep(i < 3000 ? 20 : 1000);
        }
        return true;
    }
};
} // namespace surface8
