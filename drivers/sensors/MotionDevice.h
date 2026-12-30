// SPDX-License-Identifier: MIT
// The motion sensors as the system sees them (MotionReport.h), and what the program that turns the picture goes by (userspace/rotation):
//
//   SurfaceEdge       which edge of the panel is up: 0 top, 1 left, 2 bottom, 3 right. Not there before the first is known
//   SurfaceTurns      how often a finger held in the corner has asked for a quarter turn (drivers/touch)
//   SurfaceRotation   from that program: the degrees that are shown. The other drivers find it at the resource service: which speaker is left, which
//                     volume button is up, where the corners of the picture are
//
// Whoever is interested is told of every change. Only root and whoever sits at the machine can set the last one.
#pragma once
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOMessage.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/hid/IOHIDDevice.h>
#include <IOKit/hid/IOHIDDeviceKeys.h>
#include "MotionReport.h"

class SurfaceMotionDevice : public IOHIDDevice {
    OSDeclareDefaultStructors(SurfaceMotionDevice)
public:
    using Report = surface8::MotionReport;
    bool init(OSDictionary *) override { return IOHIDDevice::init(nullptr) && setProperty(kIOHIDBuiltInKey, kOSBooleanTrue); }
    OSString *newProductString() const override { return OSString::withCString("Surface Motion Sensors"); }
    OSString *newManufacturerString() const override { return OSString::withCString("Surface"); }
    OSString *newTransportString() const override { return OSString::withCString("ADSP"); }
    OSNumber *newReportIntervalNumber() const override { return OSNumber::withNumber(20000, 32); }
    IOReturn newReportDescriptor(IOMemoryDescriptor **out) const override
    {
        *out = IOBufferMemoryDescriptor::withBytes(surface8::motionDescriptor.bytes, surface8::motionDescriptor.size, kIODirectionOutIn);
        return *out ? kIOReturnSuccess : kIOReturnNoMemory;
    }
    // Programs come as user clients; a driver of the system's that holds the device would not count.
    bool handleOpen(IOService *client, IOOptionBits options, void *argument) override
    {
        const bool had = IOHIDDevice::handleIsOpen(client);
        if (!IOHIDDevice::handleOpen(client, options, argument)) return false;
        if (!had && OSDynamicCast(IOUserClient, client)) __atomic_add_fetch(&programs, 1, __ATOMIC_RELAXED);
        return true;
    }
    void handleClose(IOService *client, IOOptionBits options) override
    {
        const bool had = IOHIDDevice::handleIsOpen(client);
        IOHIDDevice::handleClose(client, options);
        if (had && !IOHIDDevice::handleIsOpen(client) && OSDynamicCast(IOUserClient, client)) __atomic_sub_fetch(&programs, 1, __ATOMIC_RELAXED);
    }
    bool wanted() const { return __atomic_load_n(&programs, __ATOMIC_RELAXED) > 0; }

    IOReturn show(const Report &r)
    {
        auto *md = IOBufferMemoryDescriptor::withBytes(r.bytes, r.size, kIODirectionOutIn);
        if (!md) return kIOReturnNoMemory;
        uint64_t ticks;
        clock_get_uptime(&ticks);
        const IOReturn rc = handleReportWithTime(ticks, md, kIOHIDReportTypeInput, 0);
        md->release();
        return rc;
    }
    void say(const char *what, unsigned value)
    {
        if (setProperty(what, value, 32)) (void)messageClients(kIOMessageServicePropertyChange);
    }
    IOReturn setProperties(OSObject *properties) override
    {
        auto *all = OSDynamicCast(OSDictionary, properties);
        auto *degrees = all ? OSDynamicCast(OSNumber, all->getObject("SurfaceRotation")) : nullptr;
        if (!degrees) return IOHIDDevice::setProperties(properties);
        if (IOUserClient::clientHasPrivilege(current_task(), kIOClientPrivilegeAdministrator) != kIOReturnSuccess &&
            IOUserClient::clientHasPrivilege(current_task(), kIOClientPrivilegeLocalUser) != kIOReturnSuccess) return kIOReturnNotPrivileged;
        const uint64_t to = degrees->unsigned64BitValue();
        if (all->getCount() != 1 || to > 270 || to % 90) return kIOReturnBadArgument;
        auto *r = getResourceService();
        return setProperty("SurfaceRotation", to, 32) && r && r->setProperty("SurfaceRotation", to, 32) ? kIOReturnSuccess : kIOReturnNoMemory;
    }
private:
    int programs;       // zero: IOKit clears what it allocates
};
OSDefineMetaClassAndStructors(SurfaceMotionDevice, IOHIDDevice)
