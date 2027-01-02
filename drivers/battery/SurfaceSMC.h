// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026 yzddMr6 and contributors. All rights reserved.
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The AppleSMC that powerd looks for when somebody sets a charge limit (SmcKeys.h). Who may open it and how it ends is onepluspad-2pro-macos', drivers/soc/power/AppleSMCBridge.cpp
// (58fbb28). There the classes AppleSMC and AppleSMCClient are made anew, for its collection has none; ours has Apple's own driver, which finds no such chip and makes no service. So this is
// a class of its own below Apple's, by which the system finds it, and nothing of Apple's code runs for it: each function that Apple has added or changed is answered here, with "no".
// Included by SurfaceSAM.cpp.
#pragma once
#include <IOKit/IOUserClient.h>
#include <kern/task.h>
#include "AppleSmcABI.h"
#include "SmcKeys.h"

extern "C" int task_get_platform_binary(task_t);

namespace charge {
// WISH: what macOS wants (Wish), for the SAM's thread. MAY: something may be sent to the SAM, which root decides (debug.surface_charge). READY: the SAM has said how it charges. HOLDS: the
// limit that holds, by its last answer. ASKED: how often macOS has wanted something; ANSWERED: twice the number of the one that has been seen to, and 1 more if it is so now.
inline unsigned wish = 0, may = 0, ready = 0, holds = 0, asked = 0, answered = 0, calls = 0;
// By the program that calls: whether it is so. The SAM's thread looks four times a second and needs three questions at the most.
inline bool want(unsigned percent, unsigned flags)
{
    __atomic_store_n(&wish, Wish::pack(percent, flags), __ATOMIC_RELEASE);
    const unsigned mine = __atomic_add_fetch(&asked, 1, __ATOMIC_ACQ_REL);
    for (unsigned i = 0; i < 150 && __atomic_load_n(&ready, __ATOMIC_ACQUIRE); ++i) {
        const unsigned a = __atomic_load_n(&answered, __ATOMIC_ACQUIRE);
        if (int(a / 2 - mine) >= 0) return a & 1;
        IOSleep(20);
    }
    return false;
}
}
extern "C" void proc_selfname(char *, int);

class SurfaceSMC : public AppleSMC {
    OSDeclareDefaultStructors(SurfaceSMC)
    static constexpr IOReturn no = kIOReturnUnsupported;
public:
    // As any service, and not as Apple's.
    bool init(OSDictionary *d = nullptr) override { return IOService::init(d); }
    bool start(IOService *p) override { return IOService::start(p); }
    void stop(IOService *p) override { IOService::stop(p); }
    IOReturn setProperties(OSObject *) override { return no; }
    bool handleOpen(IOService *c, IOOptionBits o, void *a) override { return IOService::handleOpen(c, o, a); }
    void handleClose(IOService *c, IOOptionBits o) override { IOService::handleClose(c, o); }
    bool handleIsOpen(const IOService *c) const override { return IOService::handleIsOpen(c); }
    IOWorkLoop *getWorkLoop() const override { return IOService::getWorkLoop(); }
    IOReturn callPlatformFunction(const OSSymbol *f, bool w, void *a, void *b, void *c, void *d) override { return IOService::callPlatformFunction(f, w, a, b, c, d); }
    IOReturn setPowerState(unsigned long s, IOService *d) override { return IOService::setPowerState(s, d); }
    IOReturn newUserClient(task_t task, void *token, UInt32 type, OSDictionary *properties, IOUserClient **out) override;
    IOReturn newUserClient(task_t task, void *token, UInt32 type, IOUserClient **out) override { return newUserClient(task, token, type, nullptr, out); }

    IOReturn smcReadKey(unsigned, unsigned long long, void *) override { return no; }
    IOReturn smcReadPKey(unsigned, unsigned long long, void *, unsigned long long, void *) override { return no; }
    IOReturn smcReadKeyHostEndian(unsigned, unsigned long long, void *) override { return no; }
    IOReturn smcWriteKey(unsigned, unsigned long long, void *) override { return no; }
    IOReturn smcWriteKeyHostEndian(unsigned, unsigned long long, void *) override { return no; }
    IOReturn smcReadKeyWithSMC(unsigned, unsigned char, unsigned long long, void *) override { return no; }
    IOReturn smcReadPKeyWithSMC(unsigned, unsigned char, unsigned long long, void *, unsigned long long, void *) override { return no; }
    IOReturn smcWriteKeyWithSMC(unsigned, unsigned char, unsigned long long, void *) override { return no; }
    IOReturn smcGetKeyCount(unsigned *) override { return no; }
    IOReturn smcGetKeyFromIndex(unsigned, unsigned *) override { return no; }
    IOReturn smcGetKeyInfo(unsigned, SMCKeyInfoData *) override { return no; }
    IOReturn smcRegisterNotificationController(const OSSymbol *, int (*)(OSObject *, const OSSymbol *, OSObject *, unsigned long), OSObject *, unsigned long, OSObject **) override { return no; }
    IOReturn smcUnregisterNotificationController(OSObject *) override { return no; }
    IOReturn smcGetVers(SMCVersion *) override { return no; }
    IOReturn smcGetVersWithSMC(unsigned char, SMCVersion *) override { return no; }
    IOReturn smcHandleYPCEvent(SMCParamStruct *, SMCParamStruct *, unsigned, unsigned long long *) override { return no; }
    OSObject *copyProperty(const char *name) override { return IORegistryEntry::copyProperty(name); }
    using IOService::copyProperty;
    IOReturn changePowerState(unsigned long, void *) override { return no; }
    void _RESERVEDAppleSMCFamily10() override {}
    IOReturn sensorHubDirectWriteSensorExchKey(unsigned, void *) override { return no; }
    IOReturn smcPublishVersion() override { return no; }
    IOReturn smcHandleYPCEventAction(OSObject *, SMCParamStruct *, SMCParamStruct *, void *) override { return no; }
    IOReturn smcTryReadKeyWithSMC(unsigned, unsigned char, unsigned long long, void *) override { return no; }
    IOReturn smcTryReadPKeyWithSMC(unsigned, unsigned char, unsigned long long, void *, unsigned long long, void *) override { return no; }
    IOReturn smcTryWriteKeyWithSMC(unsigned, unsigned char, unsigned long long, void *) override { return no; }
    IOReturn smcTryGetKeyInfo(unsigned, SMCKeyInfoData *) override { return no; }
    void _RESERVEDAppleSMCFamily4() override {}
    void _RESERVEDAppleSMCFamily5() override {}
    void _RESERVEDAppleSMCFamily6() override {}
    void _RESERVEDAppleSMCFamily7() override {}
    void _RESERVEDAppleSMCFamily8() override {}
    void _RESERVEDAppleSMCFamily9() override {}
    IOReturn smcReadKeyWithSMCAfterPanic(unsigned, unsigned char, unsigned long long, void *) override { return no; }
    IOReturn smcWriteKeyWithSMCAfterPanic(unsigned, unsigned char, unsigned long long, void *) override { return no; }
    IOReturn smcGetKeyInfoAfterPanic(unsigned, SMCKeyInfoData *) override { return no; }
    IOReturn _sendNotify(unsigned char, unsigned char, unsigned char, unsigned char) override { return no; }
    IOReturn _sendNotifyDirect(unsigned char, unsigned char, unsigned char, unsigned char) override { return no; }
    IOReturn _initKeyEndpoint() override { return no; }
    IOReturn smcInitKeyInterface() override { return no; }

    // Who has opened it, who was refused, and for which keys it was asked: each name once, for ioreg -c SurfaceSMC.
    void note(const char *property, const char *name)
    {
        char all[200];
        IOLockLock(names);
        OSObject *had = IORegistryEntry::copyProperty(property);
        auto *text = OSDynamicCast(OSString, had);
        const int n = snprintf(all, sizeof(all), "%s%s ", text ? text->getCStringNoCopy() : "", name);
        if (n > 0 && unsigned(n) < sizeof(all) && !(text && strnstr(text->getCStringNoCopy(), name, text->getLength()))) setProperty(property, all);
        OSSafeReleaseNULL(had);
        IOLockUnlock(names);
    }
    static void publish(IOService *above)
    {
        if (!names && !(names = IOLockAlloc())) return;
        auto *s = OSTypeAlloc(SurfaceSMC);
        if (!s) return;
        if (s->init() && s->attach(above)) s->registerService();
        s->release();
    }
private:
    static inline IOLock *names = nullptr;
};
OSDefineMetaClassAndStructors(SurfaceSMC, AppleSMC)

class SurfaceSMCClient : public IOUserClient {
    OSDeclareDefaultStructors(SurfaceSMCClient)
public:
    bool start(IOService *provider) override { return OSDynamicCast(SurfaceSMC, provider) && IOUserClient::start(provider); }
    IOReturn clientClose() override { if (!isInactive()) terminate(); return kIOReturnSuccess; }
    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *a, IOExternalMethodDispatch *, OSObject *, void *) override
    {
        if (!a || isInactive()) return kIOReturnBadArgument;
        (void)__atomic_fetch_add(&charge::calls, 1, __ATOMIC_RELAXED);
        // What holds, and not what is wanted.
        auto now = charge::Wish::of(__atomic_load_n(&charge::wish, __ATOMIC_ACQUIRE));
        now.percent = __atomic_load_n(&charge::holds, __ATOMIC_ACQUIRE);
        const auto r = charge::smcCall({selector, a->structureInput, a->structureInputSize, a->structureOutput, a->structureOutputSize,
                                        !a->scalarInputCount && !a->scalarOutputCount && !a->structureInputDescriptor && !a->structureOutputDescriptor}, now);
        if (r.status == charge::SmcSays::BadArgument) return kIOReturnBadArgument;
        if (r.status == charge::SmcSays::Unsupported) return kIOReturnUnsupported;
        if (r.missing) {
            char key[5]{};
            for (unsigned i = 0; i < 4; ++i) { const uint8_t c = uint8_t(r.missing >> (24 - 8 * i)); key[i] = c > 32 && c < 127 ? char(c) : '_'; }
            if (auto *smc = OSDynamicCast(SurfaceSMC, getProvider())) smc->note("Asked", key);
        }
        // Kept in any case, for the moment when it may be sent. But nobody is told that a limit holds, or is gone, when the SAM has not said so.
        if (r.apply && !charge::want(r.percent, r.flags)) return kIOReturnNotReady;
        a->structureOutputSize = r.size;
        return kIOReturnSuccess;
    }
};
OSDefineMetaClassAndStructors(SurfaceSMCClient, IOUserClient)

IOReturn SurfaceSMC::newUserClient(task_t task, void *token, UInt32 type, OSDictionary *properties, IOUserClient **out)
{
    if (!out) return kIOReturnBadArgument;
    *out = nullptr;
    const auto has = [task](const char *right) {
        OSObject *v = task ? IOUserClient::copyClientEntitlement(task, right) : nullptr;
        const bool yes = v == kOSBooleanTrue;
        OSSafeReleaseNULL(v);
        return yes;
    };
    char who[24]{};
    proc_selfname(who, sizeof(who));
    const bool may = charge::smcOpens(type, has("com.apple.private.iokit.soc-limit"), has("com.apple.private.applesmc.user-access"), task && task_get_platform_binary(task));
    note(may ? "Opened" : "Refused", who);
    if (!may) return kIOReturnNotPrivileged;
    auto *c = OSTypeAlloc(SurfaceSMCClient);
    if (!c) return kIOReturnNoMemory;
    if (!c->initWithTask(task, token, type, properties) || !c->attach(this)) { c->release(); return kIOReturnError; }
    if (!c->start(this)) { c->detach(this); c->release(); return kIOReturnError; }
    *out = c;
    return kIOReturnSuccess;
}
