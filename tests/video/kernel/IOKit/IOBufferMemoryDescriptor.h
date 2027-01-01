// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Memory for the unit: its "physical" places are given by the test, and no page lies behind the one before it. Nobody can ask for a piece in one run
// here: on the machine that can take half a second (27.3-0.3.4).
#pragma once
#include "IOLib.h"
extern uint64_t (*placeOf)(const void *);       // where a byte of a piece lies for a device
extern uint8_t *(*takeBytes)(size_t);
extern void (*giveBytes)(uint8_t *, size_t);
struct IOBufferMemoryDescriptor {
    uint8_t *bytes = nullptr;
    size_t length = 0;
    int references = 1, wired = 0;
    size_t *counted = nullptr;                  // what it takes of the kernel's addresses
    bool seen = true;
    static inline size_t heap = 0, mapped = 0;  // the kernel's own, and the 1.5 GB for large pieces
    static IOBufferMemoryDescriptor *make(size_t n)
    {
        uint8_t *b = takeBytes(n);
        if (!b) return nullptr;
        auto *d = new IOBufferMemoryDescriptor;
        d->bytes = b; d->length = n;
        return d;
    }
    static IOBufferMemoryDescriptor *inTaskWithOptions(task *t, IOOptionBits o, size_t n, size_t = 1)
    {
        assert((o & ~IOOptionBits(kIOMemoryPageable)) == IOOptionBits(kIODirectionInOut) && (t || o & kIOMemoryPageable));
        size_t *from = !t ? nullptr : o & kIOMemoryPageable ? &mapped : &heap;
        if (from && *from + n > (from == &heap ? 16u << 20 : 1536u << 20)) return nullptr;
        if (t && o & kIOMemoryPageable && n > 96u << 20) return nullptr;       // kIOPageableMaxAllocSize, of what is mapped
        auto *d = make(n);
        if (!d) return nullptr;
        if (o & kIOMemoryPageable) memset(d->bytes, 0, n);
        if (from) *from += n;
        d->counted = from; d->seen = t;
        return d;
    }
    int prepare(IODirection = kIODirectionInOut) { ++wired; return 0; }
    int complete(IODirection = kIODirectionInOut) { assert(wired > 0); --wired; return 0; }
    void *getBytesNoCopy() { return seen ? bytes : nullptr; }
    size_t getLength() const { return length; }
    uint64_t getPhysicalSegment(IOByteCount at, IOByteCount *run, IOOptionBits = 0)
    {
        if (at >= length) return 0;
        const uint64_t left = length - at, piece = 4096 - at % 4096;
        *run = left < piece ? left : piece;
        return placeOf(bytes + at);
    }
    uint64_t getPhysicalAddress() { return placeOf(bytes); }
    void retain() { ++references; }
    void release() { if (!--references) { assert(!wired); if (counted) *counted -= length; giveBytes(bytes, length); delete this; } }
};
