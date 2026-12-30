/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Surface Pro 2076 CMIO bridge. Frame pull follows Guoguang eaa3489's
 * X1ECameraExtension.m, but an authorized IOUserClient owns each session. */
#include "CameraClient.h"
#include "SurfaceISP.h"
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <mach/mach.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

struct ScClient {
    io_connect_t port;
    mach_vm_address_t addr;
    mach_vm_size_t length;
    uint32_t lens, seq;
    uint64_t timestamp;
    bool started;
};

uint32_t sc_available(void) {
    io_service_t service = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching(SC_CLASS));
    if (!service) return 0;
    CFTypeRef value = IORegistryEntryCreateCFProperty(service, CFSTR(SC_LENSES), kCFAllocatorDefault, 0);
    IOObjectRelease(service);
    int32_t mask = 0;
    if (!value) return 0;
    bool ok = CFGetTypeID(value) == CFNumberGetTypeID() &&
              CFNumberGetValue((CFNumberRef)value, kCFNumberSInt32Type, &mask);
    CFRelease(value);
    return ok && mask > 0 && mask <= 3 ? (uint32_t)mask : 0;
}

static kern_return_t call(ScClient *c, uint32_t op) {
    return IOConnectCallScalarMethod(c->port, op, NULL, 0, NULL, NULL);
}

static void shutdownClient(ScClient *c) {
    if (!c->port) return;
    if (c->started) (void)call(c, SC_STOP);
    c->started = false;
    if (c->addr) IOConnectUnmapMemory64(c->port, SC_IMAGE, mach_task_self(), c->addr);
    c->addr = 0;
    IOServiceClose(c->port);
    c->port = IO_OBJECT_NULL;
}

void sc_close(ScClient **out) {
    if (!out || !*out) return;
    shutdownClient(*out);
    free(*out);
    *out = NULL;
}

int sc_open(uint32_t lens, ScClient **out) {
    if (!out || *out || lens > SC_REAR) return EINVAL;
    if (!(sc_available() & (1u << lens))) return ENODEV;
    ScClient *c = calloc(1, sizeof(*c));
    if (!c) return ENOMEM;
    io_service_t device = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching(SC_CLASS));
    if (!device) { free(c); return ENODEV; }
    c->lens = lens;
    kern_return_t r = IOServiceOpen(device, mach_task_self(), lens, &c->port);
    IOObjectRelease(device);
    if (r != KERN_SUCCESS) {
        free(c);
        return r == kIOReturnExclusiveAccess ? EBUSY : EACCES;
    }
    r = IOConnectMapMemory64(c->port, SC_IMAGE, mach_task_self(), &c->addr, &c->length,
                             kIOMapAnywhere | kIOMapReadOnly);
    if (r != KERN_SUCCESS || !c->addr || c->length <= SC_PAGE ||
        c->length > SC_PAGE + SC_SLOTS * (uint64_t)SC_MAP_BYTES(SC_MAX_BYTES) || call(c, SC_START) != KERN_SUCCESS) {
        sc_close(&c);
        return EIO;
    }
    c->started = true;
    *out = c;
    return 0;
}

int sc_next(ScClient *c, uint8_t *bgra, size_t pitch, size_t bytes, uint64_t *stamp) {
    if (stamp) *stamp = 0;
    if (!bgra || pitch < SC_OUTPUT_WIDTH * 4u || pitch > bytes / SC_OUTPUT_HEIGHT ||
        !stamp || !c || !c->started) return EINVAL;
    int err = EIO;
    kern_return_t r = call(c, SC_NEXT);
    if (r == kIOReturnTimeout) err = EAGAIN;
    if (r == KERN_SUCCESS) {
        // Copy metadata once. The kernel writes the header anew only in SC_NEXT, and leaves this slot alone until SC_ACK.
        ScFrame f;
        const uint8_t *base = (const uint8_t *)(uintptr_t)c->addr;
        memcpy(&f, base, sizeof(f));
        const size_t room = ((size_t)c->length - SC_PAGE) / SC_SLOTS;
        bool ok = sc_valid_frame(&f, room) && f.lens == c->lens &&
                  SC_MAP_BYTES(f.bytes) == room &&
                  f.sequence > c->seq && f.timestampNs > c->timestamp &&
                  sc_render(&f, base + SC_PAGE + f.slot * room, room, bgra, pitch, bytes, false);
        if (call(c, SC_ACK) == KERN_SUCCESS && ok) {
            c->seq = f.sequence;
            c->timestamp = *stamp = f.timestampNs;
            return 0;
        }
    }
    memset(bgra, 0, pitch * SC_OUTPUT_HEIGHT);
    if (err != EAGAIN) shutdownClient(c);
    return err;
}
