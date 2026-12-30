// SPDX-License-Identifier: BSD-2-Clause-Patent
// The way in for programs: Guoguang's service X1ECdspNpu with his numbers and structures (X1ECdspAbi.h, eb4b443; BSD-2-Clause-Patent), so that his
// library, his tests and what stands on them run unchanged. What is behind it is NpuSession.h.
//
// Only root may come in. Pictures (IOSurface) can be lent to the NPU only while a program's request to the neural engine names them (AneDoor.h).
// What the neural engine's service needs otherwise is not here but at a door of its own.
//
// Whoever includes it has included IOKit, NpuBoard.h and AneDoor.h before; the test (tests/npu/user.cpp) has others in their place.
#pragma once
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-cdsp/X1ECdspAbi.h"
#include "NpuSession.h"

namespace surface12 {
using Session = NpuSession<NpuBoard>;
// What the door needs of the driver.
struct NpuHost {
    NpuCalls<NpuBoard> *calls;
    unsigned numbers;               // of the sessions that are taken
    uint32_t next;                  // the next program's
    unsigned open;                  // programs in here
    unsigned hungry;                // of them those that want speed
    void *self;
    void (*speed)(void *self, bool on);
    bool ready;
};
extern NpuHost npuHost;
} // namespace surface12

class X1ECdspNpu : public IOService {
    OSDeclareDefaultStructors(X1ECdspNpu)
public:
    IOReturn newUserClient(task_t task, void *token, UInt32 type, OSDictionary *properties, IOUserClient **out) override;
};
class X1ECdspUserClient : public IOUserClient {
    OSDeclareDefaultStructors(X1ECdspUserClient)
public:
    bool initWithTask(task_t owner, void *token, UInt32 type, OSDictionary *properties) override;
    bool start(IOService *provider) override;
    void stop(IOService *provider) override { finish(); IOUserClient::stop(provider); }
    IOReturn clientClose() override { finish(); if (!isInactive()) terminate(); return kIOReturnSuccess; }
    void free() override;
    IOReturn setProperties(OSObject *properties) override;
    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *a, IOExternalMethodDispatch *, OSObject *, void *) override;
private:
    static IOReturn said(int rc);
    void finish();
    IOReturn begin(const X1ECdspCreateArgs &in, X1ECdspCreateArgs &out);
    IOReturn lend(const X1ECdspBufImportIn &in, X1ECdspBufImportOut &out);
    IOReturn call(const X1ECdspInvokeIn &in, X1ECdspInvokeOut &out);
    IOReturn speed(bool on);
    surface12::Session *session;
    task_t task;
    unsigned number;
    bool counted, fast;
};
OSDefineMetaClassAndStructors(X1ECdspNpu, IOService)
OSDefineMetaClassAndStructors(X1ECdspUserClient, IOUserClient)

IOReturn X1ECdspNpu::newUserClient(task_t task, void *token, UInt32 type, OSDictionary *properties, IOUserClient **out)
{
    if (!surface12::npuHost.ready) return kIOReturnNotReady;
    if (IOUserClient::clientHasPrivilege(token, kIOClientPrivilegeAdministrator) != kIOReturnSuccess) return kIOReturnNotPrivileged;
    auto *c = OSTypeAlloc(X1ECdspUserClient);
    if (!c || !c->initWithTask(task, token, type, properties)) { OSSafeReleaseNULL(c); return kIOReturnNoMemory; }
    if (!c->attach(this)) { c->release(); return kIOReturnError; }
    if (!c->start(this)) { c->detach(this); c->release(); return kIOReturnNoResources; }
    *out = c;
    return kIOReturnSuccess;
}

bool X1ECdspUserClient::initWithTask(task_t owner, void *token, UInt32 type, OSDictionary *properties)
{
    task = owner;
    // Not the system's lock around every call (IOUserClient.cpp): the question for the next wish stays open as long as the program runs, and to close
    // one would have to wait for it, for ever. enter(), leave() and end() of the session see to it that nobody is inside when it goes.
    return IOUserClient::initWithTask(owner, token, type, properties) && setProperty("IOUserClientDefaultLocking", kOSBooleanFalse);
}
bool X1ECdspUserClient::start(IOService *provider)
{
    auto &h = surface12::npuHost;
    if (!IOUserClient::start(provider)) return false;
    void *p = IOMallocZero(sizeof(surface12::Session));
    if (!p) return false;
    session = new (p) surface12::Session(*h.calls);
    __atomic_fetch_add(&h.open, 1, __ATOMIC_ACQ_REL);
    counted = true;
    // The first one is the processor's own.
    for (unsigned n = 2; n < 15; ++n) {
        if (!surface12::NpuSpace<surface12::NpuBoard>::there(n) || (__atomic_fetch_or(&h.numbers, 1u << n, __ATOMIC_ACQ_REL) >> n & 1)) continue;
        number = n;
        if (session->gate.l && !session->open(n, __atomic_add_fetch(&h.next, 1, __ATOMIC_ACQ_REL))) return true;
        break;
    }
    finish();
    return false;
}
// Once or more; the session is gone from the NPU afterwards.
void X1ECdspUserClient::finish()
{
    auto &h = surface12::npuHost;
    if (session) session->end();
    (void)speed(false);
    if (const unsigned n = __atomic_exchange_n(&number, 0, __ATOMIC_ACQ_REL)) __atomic_fetch_and(&h.numbers, ~(1u << n), __ATOMIC_ACQ_REL);
    if (__atomic_exchange_n(&counted, false, __ATOMIC_ACQ_REL)) __atomic_fetch_sub(&h.open, 1, __ATOMIC_ACQ_REL);
}
void X1ECdspUserClient::free()
{
    if (session) { session->gate.free(); IOFree(session, sizeof(*session)); session = nullptr; }
    IOUserClient::free();
}
IOReturn X1ECdspUserClient::said(int rc)
{
    using namespace surface12;
    switch (rc) {
    case Fine: return kIOReturnSuccess;
    case TooLate: return kIOReturnTimeout;
    case Closed: return kIOReturnAborted;
    case Bad: return kIOReturnBadArgument;
    case NoMemory: case Full: return kIOReturnNoMemory;
    case InUse: return kIOReturnBusy;
    case NotAllowed: return kIOReturnNotPermitted;
    case Stopped: case Broken: case NoWay: return kIOReturnNotReady;
    }
    return kIOReturnError;
}
// The number of those who want speed; the first one and the last one change something.
IOReturn X1ECdspUserClient::speed(bool on)
{
    auto &h = surface12::npuHost;
    if (__atomic_exchange_n(&fast, on, __ATOMIC_ACQ_REL) == on) return kIOReturnSuccess;
    const unsigned now = on ? __atomic_add_fetch(&h.hungry, 1, __ATOMIC_ACQ_REL) : __atomic_sub_fetch(&h.hungry, 1, __ATOMIC_ACQ_REL);
    if (now == unsigned(on)) h.speed(h.self, on);
    return kIOReturnSuccess;
}
// "Coherent": the caches are left alone, for the NPU sees them (glymur.dtsi says so: dma-coherent). That is how it is from the start; npu-check
// tries both.
IOReturn X1ECdspUserClient::setProperties(OSObject *properties)
{
    auto *d = OSDynamicCast(OSDictionary, properties);
    auto *v = d ? OSDynamicCast(OSBoolean, d->getObject("Coherent")) : nullptr;
    if (!v || !session) return kIOReturnUnsupported;
    session->coherent = v->isTrue();
    return kIOReturnSuccess;
}

IOReturn X1ECdspUserClient::begin(const X1ECdspCreateArgs &in, X1ECdspCreateArgs &out)
{
    out = in;
    out.clientId = 0;
    out.dspRet = -1;
    if (!in.shellUserVa || !in.shellLen || in.shellLen > 8u << 20) return kIOReturnBadArgument;
    auto shell = surface12::NpuBoard::Pages::of(task, in.shellUserVa, (uint64_t(in.shellLen) + 4095) & ~4095ull);
    if (!shell.valid()) return kIOReturnVMError;
    char name[32];
    for (unsigned i = 0; i < sizeof(name); ++i) name[i] = i + 1 < sizeof(name) ? in.comm[i] : 0;
    int32_t result = -1;
    const int rc = session->begin(shell, in.shellLen, in.attrs, in.sigLen, in.initMemBytes, name, result);
    session->b.say("npu program=%u session=%u rc=%d result=%x\n", session->client, session->space.number, rc, unsigned(result));
    if (rc) return said(rc);
    out.dspRet = result;
    out.clientId = result ? 0 : int32_t(session->client);
    return kIOReturnSuccess;
}
IOReturn X1ECdspUserClient::lend(const X1ECdspBufImportIn &in, X1ECdspBufImportOut &out)
{
    out = {};
    if (in.flags & X1E_CDSP_IMPORT_IOSURFACE) {
        auto *q = surface12::aneHost.queue;
        auto *picture = q ? q->find(uint32_t(in.userVaOrSurfaceId)) : nullptr;
        if (!picture) return kIOReturnNotFound;
        auto pages = surface12::AneSurfaces::pages(picture, in.size);
        surface12::AneSurfaces::give(picture);          // its memory stays as long as it is lent
        if (!pages.valid()) return kIOReturnVMError;
        const uint64_t bytes = pages.bytes;
        const int rc = session->lend(pages, bytes, surface12::Session::Foreign, out.bufId, out.dspIova);
        if (!rc) out.alignedSize = bytes;
        return said(rc);
    }
    if (!in.userVaOrSurfaceId || in.userVaOrSurfaceId & 4095 || !in.size || in.size > 1u << 30) return kIOReturnBadArgument;
    const uint64_t bytes = (in.size + 4095) & ~4095ull;
    auto pages = surface12::NpuBoard::Pages::of(task, in.userVaOrSurfaceId, bytes);
    if (!pages.valid()) return kIOReturnVMError;
    const int rc = session->lend(pages, bytes, in.flags & (X1E_CDSP_MEM_FLAG_STATIC_RO | X1E_CDSP_MEM_FLAG_DSP_ONLY), out.bufId, out.dspIova);
    if (!rc) out.alignedSize = bytes;
    return said(rc);
}
IOReturn X1ECdspUserClient::call(const X1ECdspInvokeIn &in, X1ECdspInvokeOut &out)
{
    using surface12::Session;
    const unsigned from = x1e_cdsp_sc_inbufs(in.sc), pieces = from + x1e_cdsp_sc_outbufs(in.sc), all = x1e_cdsp_sc_total(in.sc);
    out = {-1, 0};
    if (all > Session::arguments) return kIOReturnBadArgument;
    uint64_t need = 0;
    for (unsigned i = 0; i < all; ++i) if (!in.args[i].bufId) {
        if (in.args[i].length > Session::inside) return kIOReturnBadArgument;
        need += (in.args[i].length + 7) & ~7ull;
    }
    if (need > Session::inside) return kIOReturnBadArgument;
    // The small pieces pass through the kernel's memory, and with them the list of all, for the stack is short.
    struct Copy { Session::Argument a[Session::arguments]; };
    const size_t bytes = sizeof(Copy) + need;
    auto *c = static_cast<Copy *>(IOMallocZero(bytes));
    if (!c) return kIOReturnNoMemory;
    uint8_t *next = reinterpret_cast<uint8_t *>(c + 1);
    IOReturn answer = kIOReturnSuccess;
    for (unsigned i = 0; i < all && !answer; ++i) {
        const auto &g = in.args[i];
        c->a[i] = {g.bufId, g.bufId ? g.ptr : 0, g.length, nullptr};
        if (g.bufId || !g.length) continue;
        c->a[i].data = next;
        next += (g.length + 7) & ~7ull;
        if (i < from && copyin(user_addr_t(g.ptr), c->a[i].data, size_t(g.length))) answer = kIOReturnVMError;
    }
    if (!answer) answer = said(session->call(in.handle, in.sc, c->a, in.timeoutMs ? in.timeoutMs : 15000, out.dspRet));
    for (unsigned i = from; i < pieces && !answer; ++i)
        if (c->a[i].data && copyout(c->a[i].data, user_addr_t(in.args[i].ptr), size_t(in.args[i].length))) answer = kIOReturnVMError;
    IOFree(c, bytes);
    return answer;
}

IOReturn X1ECdspUserClient::externalMethod(uint32_t selector, IOExternalMethodArguments *a, IOExternalMethodDispatch *, OSObject *, void *)
{
    const auto fits = [&](size_t in, size_t out) {
        if (a->structureInputSize != in || (in && !a->structureInput) || a->structureOutputSize < out || (out && !a->structureOutput)) return false;
        a->structureOutputSize = uint32_t(out);
        return true;
    };
    if (!session || !session->enter()) return kIOReturnNotOpen;
    IOReturn rc = kIOReturnUnsupported;
    switch (selector) {
    case X1ECdspMethodGetInfo:
        if (!fits(0, sizeof(X1ECdspInfo))) { rc = kIOReturnBadArgument; break; }
        *static_cast<X1ECdspInfo *>(a->structureOutput) = {X1E_CDSP_ABI_VERSION, !session->calls.broken, !session->calls.broken, session->space.number, session->space.way.bank,
            0x2400 | session->space.number, session->program ? uint32_t(X1ECdspPdUser) : 0, session->program ? int32_t(session->client) : 0, session->calls.made, session->mapped};
        rc = kIOReturnSuccess;
        break;
    case X1ECdspMethodInitCreate:
        rc = fits(sizeof(X1ECdspCreateArgs), sizeof(X1ECdspCreateArgs)) ? begin(*static_cast<const X1ECdspCreateArgs *>(a->structureInput), *static_cast<X1ECdspCreateArgs *>(a->structureOutput))
                                                                        : kIOReturnBadArgument;
        break;
    case X1ECdspMethodBufImport:
        rc = fits(sizeof(X1ECdspBufImportIn), sizeof(X1ECdspBufImportOut)) ? lend(*static_cast<const X1ECdspBufImportIn *>(a->structureInput), *static_cast<X1ECdspBufImportOut *>(a->structureOutput))
                                                                          : kIOReturnBadArgument;
        break;
    case X1ECdspMethodBufFree:
        rc = fits(sizeof(X1ECdspBufFreeIn), 0) ? said(session->drop(static_cast<const X1ECdspBufFreeIn *>(a->structureInput)->bufId)) : kIOReturnBadArgument;
        break;
    case X1ECdspMethodInvoke:
        rc = fits(sizeof(X1ECdspInvokeIn), sizeof(X1ECdspInvokeOut)) ? call(*static_cast<const X1ECdspInvokeIn *>(a->structureInput), *static_cast<X1ECdspInvokeOut *>(a->structureOutput))
                                                                     : kIOReturnBadArgument;
        break;
    case X1ECdspMethodPerfVote:
        rc = fits(sizeof(X1ECdspPerfVoteIn), 0) ? speed(static_cast<const X1ECdspPerfVoteIn *>(a->structureInput)->enable) : kIOReturnBadArgument;
        break;
    }
    session->leave();
    return rc;
}
