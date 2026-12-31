// SPDX-License-Identifier: BSD-2-Clause-Patent
// The neural engine that the system sees: services with the names that Apple's framework looks for, which hand every call to the service x1e-aned
// (AneQueue.h), and the door through which that service takes the calls.
//
// Upstream's (Guoguang, eb4b443, X1ECdspService.cpp: H11ANEIn, ANEDriver, their clients, handleAneDequeue, handleAneComplete, handleSurfaceRW;
// BSD-2-Clause-Patent). Not as there:
// - The service has a door of its own, X1EAneTunnel, which is there before the NPU is, so that models are calculated by the processor meanwhile:
//   a program asks only once whether there is a neural engine, and the NPU comes 90 seconds after the system.
// - Through it the service also reads and writes the pictures of the requests it is working on, without the NPU.
//
// Whoever includes it has included IOKit, NpuBoard.h and the types Surfaces and Events (AneBoard.h) before; the test (tests/npu/engine.cpp) has
// others in their place.
#pragma once
#include "AneQueue.h"

namespace surface12 {
using Ane = AneQueue<NpuBoard, AneSurfaces>;
// What the doors need of the driver.
struct AneHost {
    Ane *queue;
    unsigned strange;               // pictures that the program which named them does not have
};
extern AneHost aneHost;
} // namespace surface12

// Both names for one thing.
class SurfaceAne : public IOService {
    OSDeclareDefaultStructors(SurfaceAne)
public:
    bool start(IOService *provider) override;
    IOReturn newUserClient(task_t task, void *token, UInt32 type, OSDictionary *properties, IOUserClient **out) override;
};
class H11ANEIn : public SurfaceAne { OSDeclareDefaultStructors(H11ANEIn) };
class ANEDriver : public SurfaceAne { OSDeclareDefaultStructors(ANEDriver) };
// The names of the clients are those that programs in a sandbox may open: the second one directly, type 1.
class H11ANEInUserClient : public IOUserClient {
    OSDeclareDefaultStructors(H11ANEInUserClient)
public:
    bool initWithTask(task_t owner, void *token, UInt32 type, OSDictionary *properties) override;
    IOReturn clientClose() override { if (!isInactive()) terminate(); return kIOReturnSuccess; }
    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *a, IOExternalMethodDispatch *, OSObject *, void *) override;
private:
    static constexpr uint32_t inputsAt = 0x20, numbersAt = 0x24, outputsAt = 0x81c, eventsAt = 0xc30;      // of a request to calculate (26C60)
    IOReturn fill(surface12::Ane::Slot &s, uint32_t selector, IOExternalMethodArguments *a, surface12::AneEvents &events);
    void tell(const IOExternalMethodArguments *a, const X1ECdspAneResp &r);
    task_t task;
    UInt32 kind;
    uint64_t callback, context;
};
class H11ANEInDirectPathClient : public H11ANEInUserClient { OSDeclareDefaultStructors(H11ANEInDirectPathClient) };

class X1EAneTunnel : public IOService {
    OSDeclareDefaultStructors(X1EAneTunnel)
public:
    IOReturn newUserClient(task_t task, void *token, UInt32 type, OSDictionary *properties, IOUserClient **out) override;
};
class X1EAneTunnelClient : public IOUserClient {
    OSDeclareDefaultStructors(X1EAneTunnelClient)
public:
    void stop(IOService *provider) override { surface12::aneHost.queue->gone(this); IOUserClient::stop(provider); }
    IOReturn clientClose() override { surface12::aneHost.queue->gone(this); if (!isInactive()) terminate(); return kIOReturnSuccess; }
    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *a, IOExternalMethodDispatch *, OSObject *, void *) override;
};
OSDefineMetaClassAndStructors(SurfaceAne, IOService)
OSDefineMetaClassAndStructors(H11ANEIn, SurfaceAne)
OSDefineMetaClassAndStructors(ANEDriver, SurfaceAne)
OSDefineMetaClassAndStructors(H11ANEInUserClient, IOUserClient)
OSDefineMetaClassAndStructors(H11ANEInDirectPathClient, H11ANEInUserClient)
OSDefineMetaClassAndStructors(X1EAneTunnel, IOService)
OSDefineMetaClassAndStructors(X1EAneTunnelClient, IOUserClient)

template<class Client> static IOReturn aneOpen(IOService *self, task_t task, void *token, UInt32 type, OSDictionary *properties, IOUserClient **out)
{
    auto *c = OSTypeAlloc(Client);
    if (!c || !c->initWithTask(task, token, type, properties)) { OSSafeReleaseNULL(c); return kIOReturnNoMemory; }
    if (!c->attach(self)) { c->release(); return kIOReturnError; }
    if (!c->start(self)) { c->detach(self); c->release(); return kIOReturnError; }
    *out = c;
    return kIOReturnSuccess;
}

bool SurfaceAne::start(IOService *provider)
{
    if (!IOService::start(provider)) return false;
    setProperty("IOUserClientClass", "H11ANEInUserClient");
    setProperty("ANEDeviceID", 0ull, 32);
    if (auto *d = OSDictionary::withCapacity(2)) {
        auto *one = OSNumber::withNumber(1ull, 32), *cores = OSNumber::withNumber(16ull, 32);
        if (one) d->setObject("ANEDeviceCount", one);
        if (cores) d->setObject("ANECoreCount", cores);
        OSSafeReleaseNULL(one);
        OSSafeReleaseNULL(cores);
        setProperty("DeviceProperties", d);
        d->release();
    }
    return true;
}
IOReturn SurfaceAne::newUserClient(task_t task, void *token, UInt32 type, OSDictionary *properties, IOUserClient **out)
{
    return type == 1 ? aneOpen<H11ANEInDirectPathClient>(this, task, token, type, properties, out) : aneOpen<H11ANEInUserClient>(this, task, token, type, properties, out);
}

bool H11ANEInUserClient::initWithTask(task_t owner, void *token, UInt32 type, OSDictionary *properties)
{
    task = owner;
    kind = type;
    return IOUserClient::initWithTask(owner, token, type, properties);
}
IOReturn H11ANEInUserClient::fill(surface12::Ane::Slot &s, uint32_t selector, IOExternalMethodArguments *a, surface12::AneEvents &events)
{
    auto &h = surface12::aneHost;
    auto &r = s.ask;
    r.pid = uint32_t(proc_selfpid());
    r.ucType = kind;
    r.selector = selector;
    r.isAsync = a->asyncWakePort != MACH_PORT_NULL;
    r.scalarInCnt = a->scalarInputCount;
    r.structInSz = a->structureInputSize;
    r.structOutCap = a->structureOutputSize;
    for (uint32_t i = 0; i < r.scalarInCnt; ++i) r.scalarIn[i] = a->scalarInput[i];
    if (r.structInSz && a->structureInput) __builtin_memcpy(r.structIn, a->structureInput, r.structInSz);
    else if (r.structInSz && (!a->structureInputDescriptor || a->structureInputDescriptor->readBytes(0, r.structIn, r.structInSz) != r.structInSz)) return kIOReturnVMError;
    // Only to calculate needs more than the numbers themselves.
    if (selector != 2 || r.structInSz < outputsAt + 4) return kIOReturnSuccess;
    uint32_t in, out, number;
    __builtin_memcpy(&in, r.structIn + inputsAt, 4);
    __builtin_memcpy(&out, r.structIn + outputsAt, 4);
    if (in > surface12::Ane::most || out > surface12::Ane::most - in) return kIOReturnBadArgument;
    for (uint32_t i = 0; i < in + out; ++i) {
        __builtin_memcpy(&number, r.structIn + numbersAt + 4 * i, 4);
        if (!number) continue;
        auto *p = surface12::AneSurfaces::of(number, task);
        if (!p) { __atomic_fetch_add(&h.strange, 1, __ATOMIC_RELAXED); return kIOReturnNotFound; }
        (void)h.queue->name(s, number, p);
    }
    uint64_t at = 0;
    if (r.structInSz >= eventsAt + 8) __builtin_memcpy(&at, r.structIn + eventsAt, 8);
    // The list is in the caller's own memory.
    if (at && current_task() != task) return kIOReturnNotPrivileged;
    return events.take(at, task, surface12::Ane::limit);
}
// Apart from externalMethod, whose frame already holds the events (1 KB; diagnostics/stack_check.py).
__attribute__((noinline)) void H11ANEInUserClient::tell(const IOExternalMethodArguments *a, const X1ECdspAneResp &r)
{
    OSAsyncReference64 to{};
    if (a->asyncReference) __builtin_memcpy(to, a->asyncReference, sizeof(to));
    if (callback) { to[kIOAsyncCalloutFuncIndex] = callback; to[kIOAsyncCalloutRefconIndex] = context; }
    uint64_t values[16];
    const uint32_t n = r.asyncRefCnt <= 16 ? r.asyncRefCnt : 16;
    for (uint32_t i = 0; i < n; ++i) values[i] = r.asyncRefs[i];
    (void)sendAsyncResult64(to, r.asyncStatus, reinterpret_cast<io_user_reference_t *>(values), n);
}
IOReturn H11ANEInUserClient::externalMethod(uint32_t selector, IOExternalMethodArguments *a, IOExternalMethodDispatch *, OSObject *, void *)
{
    auto &q = *surface12::aneHost.queue;
    if (!a || a->structureInputSize > X1E_ANE_MAX_STRUCT || a->scalarInputCount > 16 || (a->scalarInputCount && !a->scalarInput)) return kIOReturnBadArgument;
    surface12::Ane::Slot *s;
    if (const int rc = q.take(s)) return rc == surface12::Full ? kIOReturnNoResources : kIOReturnUnsupported;
    surface12::AneEvents events;
    if (const IOReturn rc = fill(*s, selector, a, events)) { q.give(*s); return rc; }
    if (selector == 0 && s->ask.structInSz >= 24) { __builtin_memcpy(&callback, s->ask.structIn + 8, 8); __builtin_memcpy(&context, s->ask.structIn + 16, 8); }
    const bool later = s->ask.isAsync;
    if (const int rc = q.wait(*s)) return rc == surface12::TooLate ? kIOReturnTimeout : kIOReturnAborted;

    const auto &r = s->answer;
    IOReturn result = r.kr;
    const uint32_t scalars = r.scalarOutCnt <= a->scalarOutputCount && r.scalarOutCnt <= 16 ? r.scalarOutCnt : a->scalarOutputCount <= 16 ? a->scalarOutputCount : 16;
    for (uint32_t i = 0; i < scalars; ++i) a->scalarOutput[i] = r.scalarOut[i];
    a->scalarOutputCount = scalars;
    if (const uint32_t n = r.structOutSz <= a->structureOutputSize && r.structOutSz <= X1E_ANE_MAX_STRUCT ? r.structOutSz : 0) {
        if (a->structureOutput) __builtin_memcpy(a->structureOutput, r.structOut, n);
        else if (!a->structureOutputDescriptor || a->structureOutputDescriptor->writeBytes(0, r.structOut, n) != n) { q.give(*s); return kIOReturnVMError; }
        a->structureOutputSize = n;
    }
    if (result == kIOReturnSuccess) events.set();
    if (later && r.sendAsync) tell(a, r);
    q.give(*s);
    return result;
}

IOReturn X1EAneTunnel::newUserClient(task_t task, void *token, UInt32 type, OSDictionary *properties, IOUserClient **out)
{
    if (IOUserClient::clientHasPrivilege(token, kIOClientPrivilegeAdministrator) != kIOReturnSuccess) return kIOReturnNotPrivileged;
    return aneOpen<X1EAneTunnelClient>(this, task, token, type, properties, out);
}
IOReturn X1EAneTunnelClient::externalMethod(uint32_t selector, IOExternalMethodArguments *a, IOExternalMethodDispatch *, OSObject *, void *)
{
    using namespace surface12;
    auto &q = *aneHost.queue;
    const auto fits = [&](size_t in, size_t out) {
        if (!a || a->structureInputSize != in || !a->structureInput || a->structureOutputSize < out || (out && !a->structureOutput)) return false;
        a->structureOutputSize = uint32_t(out);
        return true;
    };
    switch (selector) {
    case X1ECdspMethodAneDequeue: {
        if (!fits(sizeof(X1ECdspAneDequeueIn), sizeof(X1ECdspAneReq))) return kIOReturnBadArgument;
        const unsigned ms = static_cast<const X1ECdspAneDequeueIn *>(a->structureInput)->timeoutMs;
        const int rc = q.ask(this, ms > 5000 ? 5000 : ms, *static_cast<X1ECdspAneReq *>(a->structureOutput));
        return rc == Fine ? kIOReturnSuccess : rc == TooLate ? kIOReturnTimeout : rc == Full ? kIOReturnNoResources : kIOReturnAborted;
    }
    case X1ECdspMethodAneComplete:
        if (!fits(sizeof(X1ECdspAneResp), 0)) return kIOReturnBadArgument;
        return q.done(this, *static_cast<const X1ECdspAneResp *>(a->structureInput)) ? kIOReturnNotFound : kIOReturnSuccess;
    case X1ECdspMethodSurfaceRW: {
        if (!fits(sizeof(X1ECdspSurfaceRWIn), sizeof(X1ECdspSurfaceRWOut))) return kIOReturnBadArgument;
        const auto in = *static_cast<const X1ECdspSurfaceRWIn *>(a->structureInput);
        if (in.op > 1 || (in.len && !in.userVa)) return kIOReturnBadArgument;
        auto *p = q.find(in.surfaceId);
        if (!p) return kIOReturnNotFound;
        const uint64_t room = AneSurfaces::room(p);
        IOReturn rc = in.offset > room || in.len > room - in.offset ? kIOReturnBadArgument : kIOReturnSuccess;
        if (!rc && in.len && !AneSurfaces::copy(p, in.offset, in.len, in.userVa, in.op == 1)) rc = kIOReturnVMError;
        AneSurfaces::give(p);
        *static_cast<X1ECdspSurfaceRWOut *>(a->structureOutput) = {rc ? 0 : in.len, room};
        return rc;
    }
    }
    return kIOReturnUnsupported;
}
