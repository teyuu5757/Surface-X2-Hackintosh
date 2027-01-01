// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.1.9, for development only: the way to the registers of sound, sensors and cameras for a program on the Surface (diagnostics/lab/),
// so that the code of the later drivers can be tried over the network, step by step, without a new kernel and a restart for each step.
// Guoguang's drivers have sysctls for single steps of the same kind (X1EAdspPas.h, runIsolatedStep). It leaves the collection again
// before anybody but the developer gets a version with it.
//
// What it gives away, and to whom:
//   - only to root and to members of the admin group, who may become root anyway;
//   - the places of LabMap.h, never an address from the caller, and none of them is memory of macOS;
//   - memory of its own for a device, which is never given back: a device that still writes there after the program has ended hurts nobody;
//   - the secure world's calls that load the audio processor, and no others;
//   - one kind of message to the always-on processor.
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <mach/kmod.h>
#include <sys/kauth.h>
#include "../platform/Aoss.h"
#include "../platform/Version.h"
#include "lab/LabMap.h"

class SurfaceLab : public IOService {
    OSDeclareDefaultStructors(SurfaceLab)
public:
    bool start(IOService *provider) override
    {
        if (!IOService::start(provider) || !(lock = IOLockAlloc())) return false;
        setProperty("IOUserClientClass", "SurfaceLabClient");
        registerService();
        return true;
    }
    IOReturn call(const uint64_t *in, uint64_t *out);
    IOReturn buffer(uint64_t bytes, uint64_t *out);
    IOReturn tell(const char *text, uint64_t *out);
    IOMemoryDescriptor *shared(unsigned i) { return i < taken ? buffers[i] : nullptr; }

private:
    static constexpr unsigned most = 32;
    IOLock *lock;
    IOBufferMemoryDescriptor *buffers[most];
    unsigned taken;
    uint64_t total;
};

class SurfaceLabClient : public IOUserClient {
    OSDeclareDefaultStructors(SurfaceLabClient)
public:
    bool initWithTask(task_t owner, void *token, UInt32 type, OSDictionary *properties) override
    {
        kauth_cred_t who = kauth_cred_get();
        int member = 0;
        if (kauth_cred_getuid(who) && (kauth_cred_ismember_gid(who, 80, &member) || !member)) return false;
        return IOUserClient::initWithTask(owner, token, type, properties);
    }
    bool start(IOService *provider) override
    {
        return (lab = OSDynamicCast(SurfaceLab, provider)) && IOUserClient::start(provider);
    }
    IOReturn clientClose() override
    {
        if (!isInactive()) terminate();
        return kIOReturnSuccess;
    }
    IOReturn clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory) override
    {
        if (type >= LabBuffers) {
            auto *m = lab->shared(type - LabBuffers);
            if (!m) return kIOReturnBadArgument;
            m->retain();
            *options = kIOMapWriteCombineCache;
            *memory = m;
            return kIOReturnSuccess;
        }
        if (type >= LabPlaces) return kIOReturnBadArgument;
        const LabPlace &p = labPlaces[type];
        auto *m = IOMemoryDescriptor::withPhysicalAddress(p.at, p.bytes, p.kind == LabRead ? kIODirectionIn : kIODirectionInOut);
        if (!m) return kIOReturnNoMemory;
        *options = p.kind == LabMemory ? IOOptionBits(kIOMapWriteCombineCache) : p.kind == LabRead ? IOOptionBits(kIOMapInhibitCache) | IOOptionBits(kIOMapReadOnly) : IOOptionBits(kIOMapInhibitCache);
        *memory = m;
        return kIOReturnSuccess;
    }
    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *a, IOExternalMethodDispatch *, OSObject *, void *) override
    {
        if (!a || a->asyncWakePort || a->structureVariableOutputData || a->structureInputDescriptor || a->structureOutputDescriptor || a->structureOutputSize)
            return kIOReturnBadArgument;
        const unsigned in = a->scalarInputCount, out = a->scalarOutputCount;
        switch (selector) {
        case LabHello:
            if (in || out != 1 || a->structureInputSize) return kIOReturnBadArgument;
            a->scalarOutput[0] = SURFACE_REVISION;
            return kIOReturnSuccess;
        case LabCall:
            return in == 8 && out == 5 && !a->structureInputSize ? lab->call(a->scalarInput, a->scalarOutput) : kIOReturnBadArgument;
        case LabBuffer:
            return in == 1 && out == 2 && !a->structureInputSize ? lab->buffer(a->scalarInput[0], a->scalarOutput) : kIOReturnBadArgument;
        case LabTell: {
            char text[64];
            if (in || out != 1 || !a->structureInput || !a->structureInputSize || a->structureInputSize > sizeof(text)) return kIOReturnBadArgument;
            memcpy(text, a->structureInput, a->structureInputSize);
            return text[a->structureInputSize - 1] ? kIOReturnBadArgument : lab->tell(text, a->scalarOutput);
        }
        }
        return kIOReturnUnsupported;
    }

private:
    SurfaceLab *lab;
};

OSDefineMetaClassAndStructors(SurfaceLab, IOService)
OSDefineMetaClassAndStructors(SurfaceLabClient, IOUserClient)

// IN: x0 to x7. OUT: x0 to x3, and how often the secure world wanted to be called again (x0 = 1, its session in x6; Linux's qcom_scm-smc.c).
IOReturn SurfaceLab::call(const uint64_t *in, uint64_t *out)
{
    if (!labAllows(in[0], in[2])) return kIOReturnNotPermitted;
    uint64_t fn = in[0], session = 0, again = 0;
    IOLockLock(lock);
    for (;;) {
        register uint64_t x0 __asm__("x0") = fn;
        register uint64_t x1 __asm__("x1") = in[1];
        register uint64_t x2 __asm__("x2") = in[2];
        register uint64_t x3 __asm__("x3") = in[3];
        register uint64_t x4 __asm__("x4") = in[4];
        register uint64_t x5 __asm__("x5") = in[5];
        register uint64_t x6 __asm__("x6") = session;
        register uint64_t x7 __asm__("x7") = in[7];
        __asm__ volatile("smc #0" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4), "+r"(x5), "+r"(x6), "+r"(x7) :
                         : "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "cc", "memory");
        out[0] = x0; out[1] = x1; out[2] = x2; out[3] = x3;
        if (x0 != 1 || ++again > 100000) break;
        fn = 1;
        session = x6;
    }
    IOLockUnlock(lock);
    out[4] = again;
    return kIOReturnSuccess;
}

IOReturn SurfaceLab::buffer(uint64_t bytes, uint64_t *out)
{
    if (!bytes || bytes % LabPage || bytes > LabMost) return kIOReturnBadArgument;
    IOReturn why = kIOReturnNoResources;
    IOLockLock(lock);
    if (taken < most && total + bytes <= LabMost) {
        auto *m = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
            IOOptionBits(kIODirectionInOut) | IOOptionBits(kIOMemoryPhysicallyContiguous) | IOOptionBits(kIOMapWriteCombineCache), bytes, 0xfffffff000ULL & ~uint64_t(LabPage - 1));
        IOByteCount run = 0;
        why = kIOReturnNoMemory;
        if (m && m->prepare() == kIOReturnSuccess) {
            const uint64_t at = m->getPhysicalSegment(0, &run, kIOMemoryMapperNone);
            if (at && run >= bytes) {
                bzero(m->getBytesNoCopy(), bytes);
                __asm__ volatile("dsb sy" ::: "memory");
                buffers[taken] = m;
                out[0] = LabBuffers + taken++;
                out[1] = at;
                total += bytes;
                m = nullptr;
                why = kIOReturnSuccess;
            } else m->complete();
        }
        OSSafeReleaseNULL(m);
    }
    IOLockUnlock(lock);
    return why;
}

IOReturn SurfaceLab::tell(const char *text, uint64_t *out)
{
    static constexpr const char *known[] = {"{class: image, res: load_state, name: adsp, val: on}",
                                            "{class: image, res: load_state, name: adsp, val: off}"};
    for (const char *k : known) if (!strcmp(k, text)) {
        auto *a = IONew(surface6::Aoss, 1);
        if (!a) return kIOReturnNoMemory;
        *a = {};
        IOLockLock(lock);
        out[0] = a->send(text);
        IOLockUnlock(lock);
        IODelete(a, surface6::Aoss, 1);
        return kIOReturnSuccess;
    }
    return kIOReturnNotPermitted;
}

extern "C" {
kern_return_t surface_lab_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
kern_return_t surface_lab_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
}
