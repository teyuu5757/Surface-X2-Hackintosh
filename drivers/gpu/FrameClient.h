// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// When frames reached the panel, for SurfaceDrag (diagnostics/drag.m): read only, no pixels, no names, no addresses. Opened through
// the accelerator with the type 0x4d37, as since M7, when this was the whole interface of the first GPU route (deprecated/gpu/replay).
//
//   selector 0   out: 1 while the GPU copies the frames, 2 once it has ended, 0 before
//   selector 33  in: a number or 0; out: the last number, and of the one asked for its number, submitted << 32 | on the panel (both
//                in microseconds), the GPU's jobs until then << 32 | the way (PresentationLog::copied), 0. A number that is not
//                there any more is answered with 0.
#pragma once
#ifndef M7_HOST_CLIENT
#include <IOKit/IOUserClient.h>
#endif
#include "Broker.h"

class SurfaceFrameClient : public IOUserClient {
    OSDeclareDefaultStructors(SurfaceFrameClient)
    m7::Broker *frames=nullptr;
public:
    // The Broker stays for as long as the system runs (SurfaceGPU.h).
    void connect(m7::Broker &b) {frames=&b;}
    IOReturn clientClose() override {
        if (!isInactive()) terminate();
        return kIOReturnSuccess;
    }
    IOReturn externalMethod(uint32_t selector,IOExternalMethodArguments *a,IOExternalMethodDispatch *,OSObject *,void *) override {
        using m7::Broker;
        if (selector && selector!=33) return kIOReturnUnsupported;
        if (!frames || !a || a->asyncWakePort || a->structureVariableOutputData || a->structureInputDescriptor || a->structureOutputDescriptor ||
            a->structureInputSize || a->structureOutputSize || !a->scalarOutput) return kIOReturnBadArgument;
        if (!selector) {
            if (a->scalarInputCount || a->scalarOutputCount!=1) return kIOReturnBadArgument;
            const unsigned state=Broker::read(frames->state);
            a->scalarOutput[0]=(state==Broker::Open || state==Broker::Leased) && !Broker::read(frames->closing) ? 1:state==Broker::Cold ? 0:2;
            return kIOReturnSuccess;
        }
        if (a->scalarInputCount!=1 || !a->scalarInput || a->scalarInput[0]>0xffffffffull || a->scalarOutputCount!=5) return kIOReturnBadArgument;
        if (!frames->trace.data) return kIOReturnNotReady;
        frames->trace.sample(unsigned(a->scalarInput[0]),a->scalarOutput);
        return kIOReturnSuccess;
    }
};
OSDefineMetaClassAndStructors(SurfaceFrameClient, IOUserClient)
