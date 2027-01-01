// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// rc31, Surface 2076 only. The touch panel behind QUP1's SE0, a driver of its
// own: until rc30 it was a part of the SAM's and waited for Bluetooth's and
// Wi-Fi's checks.
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <kern/clock.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include "../../platform/Evidence.h"
#include "../../platform/Timeline.h"
#include "TouchDriver.h"

#if M5_PORT != 3
#error "The tablet's drivers require the physical URS0 desktop"
#endif

class SurfaceTouch : public IOService {
    OSDeclareDefaultStructors(SurfaceTouch)
public:
    bool start(IOService *provider) override;
    void run();
private:
    surface6::PlatformClient platform{};
    surface6::Evidence evidence{};
    surface6::TouchDriver touch{};
};
OSDefineMetaClassAndStructors(SurfaceTouch, IOService)

bool SurfaceTouch::start(IOService *provider)
{
    if (!surface6::Evidence::wanted() || !IOService::start(provider)) return false;
    if (!surface6::launch<SurfaceTouch, &SurfaceTouch::run>(this)) return false;
    registerService();
    return true;
}

void SurfaceTouch::run()
{
    if (platform.find(5)) evidence.read();
    touch.log = &platform;
    if (M6Has(evidence.board, M6_TOUCH)) touch.run(this, M6Has(evidence.board, M6_TOUCH_D0));
    touch.report();
}

extern "C" kern_return_t surface_touch_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
extern "C" kern_return_t surface_touch_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
