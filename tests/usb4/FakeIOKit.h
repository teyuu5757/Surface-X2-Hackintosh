// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// As much of IOKit as drivers/usb4/CableDisk.h uses, on this Mac's threads: objects that count who holds them, locks that sleep, and memory that knows
// whether it was made ready and given back.
#pragma once
#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <new>
using IOReturn = int; using UInt32 = uint32_t; using UInt64 = uint64_t; using IOByteCount = uint64_t; using IODirection = unsigned; using AbsoluteTime = uint64_t;
enum : int { kIOReturnSuccess, kIOReturnNoDevice, kIOReturnUnsupported, kIOReturnNotWritable, kIOReturnNoMemory, kIOReturnBadArgument, kIOReturnVMError, kIOReturnIOError };
enum : unsigned { kIODirectionNone, kIODirectionIn, kIODirectionOut, kIOStorageOptionForceUnitAccess = 1, kIOServiceRequired = 1, THREAD_UNINT = 0, kMillisecondScale = 1000000 };
#define kIOPropertyProtocolCharacteristicsKey "p"
#define kIOPropertyPhysicalInterconnectTypeKey "t"
#define kIOPropertyPhysicalInterconnectTypePCIExpress "pcie"
#define kIOPropertyPhysicalInterconnectLocationKey "l"
#define kIOPropertyExternalKey "External"
#define kIOPropertyDeviceCharacteristicsKey "d"
#define kIOPropertyProductNameKey "n"
#define kIOPropertyMediumTypeKey "m"
#define kIOPropertyMediumTypeSolidStateKey "ssd"
#define OSDeclareDefaultStructors(name)
#define OSTypeAlloc(type) (new type)
#define OSSafeReleaseNULL(x) do { if (x) (x)->release(); (x) = nullptr; } while (0)
#define IONewZero(type, n) (static_cast<type *>(calloc(n, sizeof(type))))
#define IODelete(p, type, n) free(static_cast<void *>(p))
struct OSObject { std::atomic<int> held{1}; void retain() { ++held; } void release() { if (!--held) delete this; } virtual ~OSObject() {} };
struct OSString : OSObject { static OSString *withCString(const char *) { return new OSString; } };
struct OSDictionary : OSObject { static OSDictionary *withCapacity(unsigned) { return new OSDictionary; } bool setObject(const char *, OSObject *) { return true; } };
struct IOService : OSObject {
    static inline std::atomic<int> living{0};
    std::atomic<int> gone{0}, shown{0};
    IOService() { ++living; }
    ~IOService() override { --living; }
    bool init(void *) { return true; }
    bool attach(IOService *) { return true; }
    void detach(IOService *) {}
    bool start(IOService *) { return true; }
    void registerService() { ++shown; }
    bool terminate(unsigned) { ++gone; return true; }
    bool setProperty(const char *, OSObject *) { return true; }
};
struct IOStorageAttributes { unsigned options; };
struct IOStorageCompletion { void *target; void (*action)(void *target, void *parameter, IOReturn status, UInt64 bytes); void *parameter; };
struct IOStorage { static void complete(IOStorageCompletion *c, IOReturn status, UInt64 bytes) { c->action(c->target, c->parameter, status, bytes); } };
struct IOBlockStorageDeviceExtent { UInt64 blockStart, blockCount; };
using IOStorageUnmapOptions = UInt32; using IOStorageSynchronizeOptions = UInt32;
struct IOMemoryDescriptor : OSObject {
    uint8_t *data; uint64_t bytes; unsigned direction; std::atomic<int> ready{0};
    IOMemoryDescriptor(uint8_t *d, uint64_t n, unsigned way) : data(d), bytes(n), direction(way) {}
    ~IOMemoryDescriptor() override { assert(!ready); }
    unsigned getDirection() const { return direction; }
    IOReturn prepare() { ++ready; return 0; }
    IOReturn complete() { assert(ready-- == 1); return 0; }
    uint64_t readBytes(uint64_t at, void *to, uint64_t n) { assert(ready == 1 && direction == kIODirectionOut && at + n <= bytes); memcpy(to, data + at, n); return n; }
    uint64_t writeBytes(uint64_t at, const void *from, uint64_t n) { assert(ready == 1 && direction == kIODirectionIn && at + n <= bytes); memcpy(data + at, from, n); return n; }
};
struct IOBlockStorageDevice : IOService {
    virtual IOReturn doEjectMedia() = 0;
    virtual IOReturn doFormatMedia(UInt64) = 0;
    virtual UInt32 doGetFormatCapacities(UInt64 *, UInt32) const = 0;
    virtual char *getVendorString() = 0;
    virtual char *getProductString() = 0;
    virtual char *getRevisionString() = 0;
    virtual char *getAdditionalDeviceInfoString() = 0;
    virtual IOReturn reportBlockSize(UInt64 *) = 0;
    virtual IOReturn reportEjectability(bool *) = 0;
    virtual IOReturn reportMaxValidBlock(UInt64 *) = 0;
    virtual IOReturn reportMediaState(bool *, bool *) = 0;
    virtual IOReturn reportRemovability(bool *) = 0;
    virtual IOReturn reportWriteProtection(bool *) = 0;
    virtual IOReturn getWriteCacheState(bool *) = 0;
    virtual IOReturn setWriteCacheState(bool) = 0;
    virtual IOReturn doUnmap(IOBlockStorageDeviceExtent *, UInt32, IOStorageUnmapOptions) = 0;
    virtual IOReturn doSynchronize(UInt64, UInt64, IOStorageSynchronizeOptions) = 0;
    virtual IOReturn doAsyncReadWrite(IOMemoryDescriptor *, UInt64, UInt64, IOStorageAttributes *, IOStorageCompletion *) = 0;
};
struct IOLock { std::mutex m; std::condition_variable_any c; };
static inline IOLock *IOLockAlloc() { return new IOLock; }
static inline void IOLockLock(IOLock *l) { l->m.lock(); }
static inline void IOLockUnlock(IOLock *l) { l->m.unlock(); }
static inline void IOLockWakeup(IOLock *l, const void *, bool) { l->c.notify_all(); }
static inline void IOLockSleep(IOLock *l, const void *, int) { l->c.wait(l->m); }
static inline void IOLockSleepDeadline(IOLock *l, const void *, AbsoluteTime until, int) { l->c.wait_for(l->m, std::chrono::nanoseconds(until)); }
static inline void clock_interval_to_deadline(uint32_t n, uint32_t scale, AbsoluteTime *to) { *to = uint64_t(n) * scale; }
static inline void IOSleep(unsigned ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
namespace surface6 { static inline uint64_t uptimeUs() { return uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); } }
