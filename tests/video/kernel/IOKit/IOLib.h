// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// As much of IOKit as drivers/video/VideoEngine.h uses, for a test in a program.
#pragma once
#include <cassert>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <new>
#include <time.h>
#include <unistd.h>
typedef uint32_t IOOptionBits;
typedef uint64_t IOByteCount;
typedef uint64_t IOPhysicalAddress;
typedef uint64_t mach_vm_address_t;
typedef int IOReturn;
typedef uint32_t IODirection;
enum : int { kIOReturnSuccess = 0 };
enum : uint32_t { kIODirectionIn = 1, kIODirectionOut = 2, kIODirectionInOut = 3, kIOMemoryPhysicallyContiguous = 0x10, kIOMemoryPageable = 0x400, kIOMemoryMapperNone = 0x800 };
struct task;
struct task { int x; };
inline task theKernel{}, *kernel_task = &theKernel;
extern unsigned outstanding;            // pieces of IOMalloc that nobody has given back
extern void (*logged)(const char *);
extern void (*passing)(unsigned us);    // time goes by: the unit's side does something
inline void *IOMalloc(size_t n) { ++outstanding; void *p = malloc(n); memset(p, 0xa5, n); return p; }
inline void IOFree(void *p, size_t) { --outstanding; free(p); }
inline void IODelay(unsigned us) { if (passing) passing(us); }
inline void IOSleep(unsigned ms) { if (passing) passing(ms * 1000); }
inline void IOLog(const char *f, ...) { char t[1024]; va_list v; va_start(v, f); vsnprintf(t, sizeof t, f, v); va_end(v); if (logged) logged(t); }
