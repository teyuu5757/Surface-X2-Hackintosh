# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
KERNEL = r"""
#pragma once
#include <cstdint>
#include <cstddef>
#include <map>
#include <string>
#include <vector>
inline uint64_t kernelNow;
using IOReturn = int;
enum { kIOReturnSuccess = 0, kIOReturnBadArgument = 1, kIOReturnUnsupported = 2, kIOReturnNotReady = 3, kMillisecondScale = 1000000 };
inline uint64_t mach_absolute_time() { return kernelNow; }
inline void clock_interval_to_absolutetime_interval(uint32_t n, uint32_t scale, uint64_t *out) { *out = uint64_t(n) * scale; }
inline void IOLog(const char *, ...) {}
struct IOLock { bool held = false; };
inline IOLock *IOLockAlloc() { return new IOLock; }
inline void IOLockFree(IOLock *) {}
inline void IOLockLock(IOLock *l) { if (l->held) __builtin_trap(); l->held = true; }
inline void IOLockUnlock(IOLock *l) { if (!l->held) __builtin_trap(); l->held = false; }
struct OSObject { virtual ~OSObject() = default; void release() {} void retain() {} };
struct OSNumber : OSObject {
    static OSNumber *withNumber(uint64_t, unsigned) { static OSNumber n; return &n; }
    unsigned numberOfBits() { return 64; } uint64_t unsigned64BitValue() { return 0; } uint32_t unsigned32BitValue() { return 0; } };
struct OSDictionary : OSObject {
    static OSDictionary *withCapacity(unsigned) { static OSDictionary d; return &d; }
    bool setObject(const char *, OSObject *) { return true; } OSObject *getObject(const char *) { return nullptr; } };
inline OSObject *kOSBooleanTrue = nullptr;
struct IOService : OSObject {
    virtual bool init(OSDictionary *) { return true; } bool attach(IOService *) { return true; } void detach(IOService *) {}
    virtual bool start(IOService *) { return true; } virtual void stop(IOService *) {} virtual void free() {} void registerService() {}
    virtual IOReturn setProperties(OSObject *) { return 0; }
    static inline std::map<std::string, std::vector<uint8_t>> bytes;      // what was published as bytes
    bool setProperty(const char *name, void *from, unsigned n) { auto *b = static_cast<uint8_t *>(from); bytes[name] = {b, b + n}; return true; }
    template<class T> bool setProperty(const char *, T, unsigned = 0) { return true; } };
struct IOEventSource : OSObject {};
struct IOTimerEventSource : IOEventSource {
    using Action = void (*)(OSObject *, IOTimerEventSource *);
    static inline IOTimerEventSource *one;
    uint64_t due = 0; OSObject *owner; Action action;
    static IOTimerEventSource *timerEventSource(OSObject *o, Action a) { one = new IOTimerEventSource; one->owner = o; one->action = a; return one; }
    void wakeAtTime(uint64_t t) { due = t ? t : 1; } void cancelTimeout() { due = 0; } void fire() { action(owner, this); } };
struct IOWorkLoop : OSObject { static IOWorkLoop *workLoop() { return new IOWorkLoop; }
    int addEventSource(IOEventSource *) { return 0; } void removeEventSource(IOEventSource *) {} };
template<class T> struct Member;
template<class T> struct Member<void (T::*)(IOTimerEventSource *)> { using Class = T; static inline void (T::*at)(IOTimerEventSource *);
    static void call(OSObject *o, IOTimerEventSource *t) { (static_cast<T *>(o)->*at)(t); } };
template<class M> auto memberCast(M m) { Member<M>::at = m; return &Member<M>::call; }
#define OSMemberFunctionCast(type, self, member) memberCast(member)
#define OSDynamicCast(type, x) dynamic_cast<type *>(x)
#define OSDeclareDefaultStructors(x)
#define OSDefineMetaClassAndStructors(x, y)
#define OSTypeAlloc(x) new x
#define OSSafeReleaseNULL(x) do { if (x) (x)->release(); (x) = nullptr; } while (0)
"""
HEADERS = ("IOKit/IOService.h", "IOKit/IOLocks.h", "IOKit/IOWorkLoop.h", "IOKit/IOTimerEventSource.h", "IOKit/IOLib.h", "kern/clock.h",
           "libkern/c++/OSDictionary.h", "libkern/c++/OSNumber.h")


class Backlight(unittest.TestCase):
    def test_levels(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            (work / "kernel.h").write_text(KERNEL)
            for name in HEADERS:
                (work / name).parent.mkdir(parents=True, exist_ok=True)
                (work / name).write_text('#pragma once\n#include "kernel.h"\n')
            subprocess.run(["clang++", "-std=c++17", "-O1", "-g", "-I", directory, "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            str(ROOT / "tests/display/backlight.cpp"), "-o", str(work / "backlight")], check=True)
            print(subprocess.run([str(work / "backlight")], check=True, capture_output=True, text=True, timeout=30).stdout, end="")

    def test_connected(self):
        """The driver puts the panel out and on with the picture, in the order in which nothing old is seen, and tells the panel's real colours."""
        text = (ROOT / "drivers/display/SurfaceDisplay.cpp").read_text()
        change = text[text.index("IOReturn SurfaceDisplay::do_power_state_change_gated()"):]
        change = change[:change.index("\n}\n")]
        self.assertLess(change.index("enabled ? scan.comeBack() : scan.goOut();"), change.index("SurfacePanel::power(enabled);"))
        # The screen is mapped past the caches: memset() stopped the kernel there (27.3-0.9.38).
        scanout = (ROOT / "drivers/display/SurfaceScanout.h").read_text()
        self.assertIn("if (ready && output) blacken(output, row * height);", scanout)
        self.assertNotRegex(scanout + text, r"(memset|bzero)\(\s*(scan\.)?output")
        stop = text[text.index("IOReturn SurfaceDisplay::stop_hardware_gated()"):]
        self.assertIn("SurfacePanel::power(true);", stop[:stop.index("\n}\n")])
        x = lambda v: round(v * 65536 / 64) * 64 // 64 * 64
        for name, a, b in (("Red", 0.6836, 0.3164), ("Green", 0.2402, 0.7139), ("Blue", 0.1396, 0.0439)):
            self.assertIn(f'"{name}", wide ? point({x(a)}, {x(b)})', text)
        self.assertIn("wide = panelVerified;", text)


if __name__ == "__main__":
    unittest.main()
