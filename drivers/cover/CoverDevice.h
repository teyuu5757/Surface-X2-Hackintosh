// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.9.0. The keyboard and the touchpad of the cover as the system sees them: two HID devices with the descriptors that the cover gives of itself,
// as a USB keyboard's are. What is done with their reports is the system's own keyboard and mouse driver's part. For SurfaceSAM.cpp, whose thread is
// the only one that makes, feeds and removes them (platform/sam/Cover.h).
#pragma once
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <IOKit/hid/IOHIDDevice.h>
#include <IOKit/hid/IOHIDDeviceKeys.h>
#include <kern/clock.h>
#include "../../platform/sam/Cover.h"
#include "CoverMail.h"

class SurfaceCoverDevice : public IOHIDDevice {
    OSDeclareDefaultStructors(SurfaceCoverDevice)
public:
    static SurfaceCoverDevice *make(IOService *above, unsigned which, const sam::Cover::Facts &f, surface6::CoverMail &box, IOLock *key)
    {
        auto *d = OSTypeAlloc(SurfaceCoverDevice);
        if (!d) return nullptr;
        d->part = which;
        d->facts = f;
        d->facts.descriptor = nullptr;
        d->mail = &box;
        d->lock = key;
        d->words = IOBufferMemoryDescriptor::withBytes(f.descriptor, f.bytes, kIODirectionOutIn);
        if (d->words && d->init(nullptr) && d->attach(above)) {
            if (d->start(above)) {
                d->registerService();
                return d;
            }
            d->detach(above);
        }
        d->release();
        return nullptr;
    }
    void free() override
    {
        OSSafeReleaseNULL(words);
        IOHIDDevice::free();
    }
    OSString *newProductString() const override { return OSString::withCString(part ? "Surface Keyboard Cover Touchpad" : "Surface Keyboard Cover"); }
    OSString *newManufacturerString() const override { return OSString::withCString("Microsoft"); }
    OSString *newTransportString() const override { return OSString::withCString("SAM"); }
    OSNumber *newVendorIDNumber() const override { return OSNumber::withNumber(facts.vendor, 32); }
    OSNumber *newProductIDNumber() const override { return OSNumber::withNumber(facts.product, 32); }
    OSNumber *newVersionNumber() const override { return OSNumber::withNumber(facts.version, 32); }
    OSNumber *newCountryCodeNumber() const override { return OSNumber::withNumber(facts.country, 32); }
    IOReturn newReportDescriptor(IOMemoryDescriptor **out) const override
    {
        words->retain();
        *out = words;
        return kIOReturnSuccess;
    }
    // The light in the caps lock key. The SAM's thread sends it within a few milliseconds; nobody waits for that.
    IOReturn setReport(IOMemoryDescriptor *report, IOHIDReportType type, IOOptionBits) override
    {
        uint8_t bytes[surface6::CoverMail::longest];
        const IOByteCount n = report ? report->getLength() : 0;
        if ((type != kIOHIDReportTypeOutput && type != kIOHIDReportTypeFeature) || !n || n > sizeof(bytes) || report->readBytes(0, bytes, n) != n) return kIOReturnUnsupported;
        IOLockLock(lock);
        const bool taken = mail->post(part, type == kIOHIDReportTypeFeature, bytes, unsigned(n));
        IOLockUnlock(lock);
        return taken ? kIOReturnSuccess : kIOReturnUnsupported;
    }
    using IOHIDDevice::setReport;

    IOReturn show(const uint8_t *bytes, unsigned size)
    {
        auto *md = IOBufferMemoryDescriptor::withBytes(bytes, size, kIODirectionOutIn);
        if (!md) return kIOReturnNoMemory;
        uint64_t ticks;
        clock_get_uptime(&ticks);
        const IOReturn r = handleReportWithTime(ticks, md, kIOHIDReportTypeInput, 0);
        md->release();
        return r;
    }

private:
    IOBufferMemoryDescriptor *words;
    sam::Cover::Facts facts;
    surface6::CoverMail *mail;
    IOLock *lock;
    unsigned part;
};
OSDefineMetaClassAndStructors(SurfaceCoverDevice, IOHIDDevice)

// What sam::Cover wants of the system.
struct CoverHost {
    IOService *above = nullptr;
    IOLock *lock = nullptr;
    surface6::CoverMail mail{};
    SurfaceCoverDevice *devices[sam::Cover::Parts]{};
    sam::Cover::Facts seen[sam::Cover::Parts]{};
    unsigned refused = 0;

    __attribute__((noinline)) bool add(unsigned part, const sam::Cover::Facts &f)
    {
        seen[part] = f;
        seen[part].descriptor = nullptr;
        devices[part] = SurfaceCoverDevice::make(above, part, f, mail, lock);
        return devices[part] != nullptr;
    }
    // Its keys are released by the system. The object goes when the last who uses it has let go.
    __attribute__((noinline)) void remove(unsigned part)
    {
        if (!devices[part]) return;
        (void)devices[part]->terminate();
        OSSafeReleaseNULL(devices[part]);
    }
    void report(unsigned part, const uint8_t *bytes, unsigned size)
    {
        if (devices[part] && devices[part]->show(bytes, size)) ++refused;
    }
};
