// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Shows what the motion sensors say, as any program can read them: motion [SECONDS]. Build: clang -O2 -o motion diagnostics/motion.c -framework IOKit
// -framework CoreFoundation. While it runs the kernel's driver has all of them on (drivers/sensors/MotionSensors.h), and afterwards only the slow
// accelerometer again. X to the right of the panel in landscape, Y to its top, Z out of the glass (MotionReport.h).
#include <IOKit/hid/IOHIDManager.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct { const char *name, *unit; int32_t v[3]; unsigned count; } all[] = {
    {"accelerometer", "g", {0}, 0}, {"gyroscope", "deg/s", {0}, 0}, {"compass", "uT", {0}, 0}, {"gravity", "g", {0}, 0}, {"orientation", "", {0}, 0}};

static void report(void *context, IOReturn result, void *sender, IOHIDReportType type, uint32_t id, uint8_t *bytes, CFIndex size)
{
    (void)context; (void)result; (void)sender; (void)type;
    if (id < 1 || id > 5 || size < (id == 5 ? 2 : 13)) return;
    ++all[id - 1].count;
    if (id == 5) all[4].v[0] = bytes[1]; else memcpy(all[id - 1].v, bytes + 1, 12);
}

static void show(CFRunLoopTimerRef timer, void *context)
{
    static const char *const held[] = {"unknown", "upright", "turned 90 counterclockwise", "upside down", "turned 90 clockwise", "face up", "face down"};
    (void)timer; (void)context;
    for (unsigned i = 0; i < 4; ++i) {
        const double by = i == 2 ? 1e6 : 1e5;       // the compass reports milligauss
        printf("%-14s %9.3f %9.3f %9.3f %-6s %5u readings\n", all[i].name, all[i].v[0] / by, all[i].v[1] / by, all[i].v[2] / by, all[i].unit, all[i].count);
    }
    printf("%-14s %s\n\n", all[4].name, held[all[4].v[0] < 7 ? all[4].v[0] : 0]);
}

int main(int argc, char **argv)
{
    const double seconds = argc > 1 ? atof(argv[1]) : 10;
    static uint8_t room[64];
    const int page = 0x20, usage = 0x01;
    const void *keys[] = {CFSTR(kIOHIDPrimaryUsagePageKey), CFSTR(kIOHIDPrimaryUsageKey), CFSTR(kIOHIDProductKey)};
    const void *values[] = {CFNumberCreate(NULL, kCFNumberIntType, &page), CFNumberCreate(NULL, kCFNumberIntType, &usage), CFSTR("Surface Motion Sensors")};
    IOHIDManagerRef manager = IOHIDManagerCreate(NULL, kIOHIDOptionsTypeNone);
    IOHIDManagerSetDeviceMatching(manager, CFDictionaryCreate(NULL, keys, values, 3, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
    IOHIDManagerScheduleWithRunLoop(manager, CFRunLoopGetCurrent(), kCFRunLoopDefaultMode);
    const IOReturn rc = IOHIDManagerOpen(manager, kIOHIDOptionsTypeNone);
    CFSetRef found = IOHIDManagerCopyDevices(manager);
    if (rc || !found || !CFSetGetCount(found)) { printf("no motion sensors (%#x)\n", rc); return 1; }
    IOHIDManagerRegisterInputReportCallback(manager, report, room);
    CFRunLoopAddTimer(CFRunLoopGetCurrent(), CFRunLoopTimerCreate(NULL, CFAbsoluteTimeGetCurrent() + 1, 1, 0, 0, show, NULL), kCFRunLoopDefaultMode);
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, seconds + 0.5, false);
    IOHIDManagerClose(manager, kIOHIDOptionsTypeNone);
    return !all[0].count;
}
