// SPDX-License-Identifier: MIT
// Memory for the unit: its "physical" places are given by the test, large pieces not in one run.
#pragma once
#include "IOLib.h"
extern uint64_t (*placeOf)(const void *);       // where a byte of a piece lies for a device
extern uint8_t *(*takeBytes)(size_t);
extern void (*giveBytes)(uint8_t *, size_t);
struct IOBufferMemoryDescriptor {
    uint8_t *bytes = nullptr;
    size_t length = 0;
    int references = 1, wired = 0;
    static IOBufferMemoryDescriptor *make(size_t n)
    {
        uint8_t *b = takeBytes(n);
        if (!b) return nullptr;
        auto *d = new IOBufferMemoryDescriptor;
        d->bytes = b; d->length = n;
        return d;
    }
    static IOBufferMemoryDescriptor *inTaskWithPhysicalMask(task *, IOOptionBits, size_t n, uint64_t) { return make(n); }
    static IOBufferMemoryDescriptor *inTaskWithOptions(task *, IOOptionBits, size_t n, size_t = 1) { return make(n); }
    int prepare(IODirection = kIODirectionInOut) { ++wired; return 0; }
    int complete(IODirection = kIODirectionInOut) { assert(wired > 0); --wired; return 0; }
    void *getBytesNoCopy() { return bytes; }
    size_t getLength() const { return length; }
    uint64_t getPhysicalSegment(IOByteCount at, IOByteCount *run, IOOptionBits = 0)
    {
        if (at >= length) return 0;
        const uint64_t left = length - at, piece = 65536 - at % 65536;
        *run = left < piece ? left : piece;
        return placeOf(bytes + at);
    }
    uint64_t getPhysicalAddress() { return placeOf(bytes); }
    void retain() { ++references; }
    void release() { if (!--references) { assert(!wired); giveBytes(bytes, length); delete this; } }
};
