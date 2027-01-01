// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// As much of the kernel as the NPU's doors use (NpuDoor.h, AneDoor.h), with pictures that programs share and events that they wait for.
#pragma once
#include "Machine.h"
#include <cerrno>
#include <mach/mach.h>
#include <memory>
#include <shared_mutex>

typedef int IOReturn;
typedef uint32_t UInt32;
typedef uint64_t user_addr_t;
enum : int { kIOReturnSuccess = 0, kIOReturnError = 0x2bc, kIOReturnNoMemory, kIOReturnNoResources, kIOReturnNotPrivileged, kIOReturnBadArgument, kIOReturnUnsupported, kIOReturnBusy, kIOReturnTimeout,
             kIOReturnNotReady, kIOReturnNotPermitted, kIOReturnAborted, kIOReturnVMError, kIOReturnNotOpen, kIOReturnNotFound };
#define kIOClientPrivilegeAdministrator "root"
#define OSDeclareDefaultStructors(c)
#define OSDefineMetaClassAndStructors(c, s)
#define OSTypeAlloc(c) new c
#define OSDynamicCast(c, o) dynamic_cast<c *>(o)
#define OSSafeReleaseNULL(o) do { if (o) (o)->release(); (o) = nullptr; } while (0)
struct OSObject { void *operator new(size_t n) { return calloc(1, n); } void operator delete(void *p) { ::free(p); } int count = 1; virtual ~OSObject() {} virtual void free() {} void release() { if (!--count) { free(); delete this; } } };
struct OSBoolean : OSObject { bool v = true; bool isTrue() const { return v; } };
static OSBoolean no, *const kOSBooleanFalse = &no;
struct OSNumber : OSObject { uint64_t v = 0; static OSNumber *withNumber(uint64_t v, unsigned) { auto *n = new OSNumber; n->v = v; return n; } };
struct OSDictionary : OSObject {
    OSBoolean value; std::string key;
    std::map<std::string, uint64_t> *numbers = nullptr;
    ~OSDictionary() { delete numbers; }
    static OSDictionary *withCapacity(unsigned) { auto *d = new OSDictionary; d->numbers = new std::map<std::string, uint64_t>; return d; }
    bool setObject(const char *k, OSNumber *n) { (*numbers)[k] = n->v; return true; }
    OSObject *getObject(const char *k) { return key == k ? &value : nullptr; }
};
struct IOMemoryDescriptor { std::vector<uint8_t> data; uint64_t readBytes(uint64_t at, void *to, uint64_t n) { if (at + n > data.size()) return 0; memcpy(to, &data[at], n); return n; }
                            uint64_t writeBytes(uint64_t at, const void *from, uint64_t n) { if (at + n > data.size()) return 0; memcpy(&data[at], from, n); return n; } };
struct IOUserClient;
struct IOService : OSObject {
    bool setProperty(const char *, const char *) { return true; } bool setProperty(const char *, uint64_t, unsigned) { return true; }
    std::map<std::string, uint64_t> *engine = nullptr;          // what it says about itself
    bool setProperty(const char *k, OSDictionary *d) { assert(!strcmp(k, "DeviceProperties")); engine = new std::map<std::string, uint64_t>(*d->numbers); return true; }
    ~IOService() { delete engine; }
    virtual bool start(IOService *) { return true; } virtual void stop(IOService *) {} bool attach(IOService *) { return true; } void detach(IOService *) {}
    virtual IOReturn newUserClient(task_t, void *, UInt32, OSDictionary *, IOUserClient **) { return 0; }
};
typedef uint64_t io_user_reference_t;
typedef io_user_reference_t OSAsyncReference64[8];
enum { kIOAsyncCalloutFuncIndex = 1, kIOAsyncCalloutRefconIndex = 2 };
struct IOExternalMethodArguments {
    const void *structureInput; uint32_t structureInputSize; void *structureOutput; uint32_t structureOutputSize;
    mach_port_t asyncWakePort = MACH_PORT_NULL; io_user_reference_t *asyncReference = nullptr;
    const uint64_t *scalarInput = nullptr; uint32_t scalarInputCount = 0; uint64_t *scalarOutput = nullptr; uint32_t scalarOutputCount = 0;
    IOMemoryDescriptor *structureInputDescriptor = nullptr, *structureOutputDescriptor = nullptr;
};
static thread_local task_t nowTask;             // whose thread it is
#undef current_task
#define current_task() nowTask
static int proc_selfpid() { return 4711; }
struct IOExternalMethodDispatch;
struct IOUserClient : IOService {
    static inline bool root = true;
    bool gone = false;
    // The system's own lock, if a driver does not say that it wants none (IOUserClient.cpp): calls share it, and to close and to set properties one has to
    // be alone. Whoever has a call that stays open can never be closed then (measured, 27.3-0.4.2).
    bool locks = true;
    std::shared_mutex lock;
    bool setProperty(const char *key, OSObject *v) { if (!strcmp(key, "IOUserClientDefaultLocking")) locks = v != kOSBooleanFalse; return true; }
    static IOReturn clientHasPrivilege(void *, const char *) { return root ? kIOReturnSuccess : kIOReturnNotPrivileged; }
    virtual bool initWithTask(task_t, void *, UInt32, OSDictionary *) { return true; }
    virtual IOReturn clientClose() { return 0; }
    virtual IOReturn setProperties(OSObject *) { return 0; }
    virtual IOReturn externalMethod(uint32_t, IOExternalMethodArguments *, IOExternalMethodDispatch *, OSObject *, void *) { return 0; }
    struct Told { uint64_t function, context; int status; std::vector<uint64_t> values; };
    std::vector<Told> *told = nullptr;          // of calls that end later
    IOReturn sendAsyncResult64(OSAsyncReference64 to, int status, io_user_reference_t *v, uint32_t n) { if (told) told->push_back({to[1], to[2], status, std::vector<uint64_t>(v, v + n)}); return 0; }
    bool isInactive() const { return gone; }
    void terminate() { gone = true; stop(nullptr); }
};
static std::atomic<int> pieces{0};
static void *IOMallocZero(size_t n) { ++pieces; return calloc(1, n); }
static void IOFree(void *p, size_t) { --pieces; ::free(p); }
static bool lies;                               // a program that gives addresses of nothing
static int copyin(user_addr_t from, void *to, size_t n) { if (lies) return EFAULT; memcpy(to, reinterpret_cast<const void *>(from), n); return 0; }
static int copyout(const void *from, user_addr_t to, size_t n) { memcpy(reinterpret_cast<void *>(to), from, n); return 0; }
namespace surface12 {
using NpuBoard = Machine;
// A shared picture: number, whose it is (0: everybody's), what is in it. It lives as long as somebody holds it.
struct AneSurfaces {
    struct Picture { uint32_t number; task_t owner; size_t bytes; uint8_t *data; std::atomic<int> held{1}; ~Picture() { ::free(data); } };
    static inline std::map<uint32_t, Picture *> all;
    static inline std::mutex table;
    static Picture *make(uint32_t number, task_t owner, size_t bytes)
    {
        auto *p = new Picture{number, owner, bytes, static_cast<uint8_t *>(aligned_alloc(16384, bytes))};
        memset(p->data, 0, bytes);
        std::lock_guard<std::mutex> l(table);
        assert(!all.count(number));
        return all[number] = p;
    }
    static void keep(Picture *p) { ++p->held; }
    static void give(Picture *p) { std::lock_guard<std::mutex> l(table); const int left = --p->held; assert(left >= 0); if (!left) { all.erase(p->number); delete p; } }
    static Picture *of(uint32_t number, task_t task)
    {
        std::lock_guard<std::mutex> l(table);
        const auto i = all.find(number);
        if (i == all.end() || (i->second->owner && i->second->owner != task)) return nullptr;
        keep(i->second);
        return i->second;
    }
    static uint64_t room(const Picture *p) { return p->bytes; }
    static Machine::Pages pages(Picture *p, uint64_t bytes)
    {
        bytes = ((bytes ? bytes : p->bytes) + 4095) & ~4095ull;
        if (bytes > p->bytes) return {};
        return Machine::Pages::of(0, reinterpret_cast<uint64_t>(p->data), bytes);
    }
    static bool copy(Picture *p, uint64_t offset, uint64_t n, user_addr_t with, bool into)
    {
        return !(into ? copyin(with, p->data + offset, n) : copyout(p->data + offset, with, n));
    }
};
struct AneEvents {
    static inline std::atomic<unsigned> taken{0}, given{0};
    static inline IOReturn refuse = 0;
    unsigned count = 0;
    IOReturn take(uint64_t at, task_t, unsigned) { if (!at) return 0; if (refuse) return refuse; ++taken; count = 1; return 0; }
    void set() { given += count; }
};
} // namespace surface12
