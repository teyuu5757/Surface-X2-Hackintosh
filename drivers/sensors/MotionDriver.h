// SPDX-License-Identifier: MIT
// Read only built-in sensor-page HID collections. No pen, pointer,
// keyboard, external USB or Bluetooth reports are requested by this service.
#pragma once
#include "Motion.h"
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSIterator.h>

namespace surface6 {
struct MotionStatus {
    unsigned stage = 0, found = 0, samples = 0, ambiguous = 0, errors = 0, turns = 0;
    unsigned devices = 0, sensors = 0, builtIn = 0, kind = 0, missing = 0, invalid = 0;
    unsigned direction = 4, status = 0, failures = 0, scans = 0, requested = 4;
};
struct MotionDriver : MotionStatus {
    IOHIDDevice *source = nullptr;
    Acceleration layout{};
    Attitude attitude{};

    static unsigned number(IOHIDDevice *device, const char *key)
    {
        OSObject *v = device->copyProperty(key);
        auto *num = OSDynamicCast(OSNumber,v);
        unsigned out = num ? num->unsigned32BitValue() : unsigned(v == kOSBooleanTrue);
        auto *data = OSDynamicCast(OSData,v);
        if (data && data->getLength()==1) out = *static_cast<const uint8_t *>(data->getBytesNoCopy());
        if (data && data->getLength()==4) memcpy(&out,data->getBytesNoCopy(),4);
        OSSafeReleaseNULL(v);
        return out;
    }
    static bool sensor(IOHIDDevice *hid)
    {
        if (number(hid,"PrimaryUsagePage")==0x20) return true;
        OSObject *obj = hid->copyProperty("DeviceUsagePairs");
        auto *pairs = OSDynamicCast(OSArray,obj);
        bool found = false;
        for (unsigned i=0; pairs && i<pairs->getCount() && i<64; ++i) {
            auto *pair=OSDynamicCast(OSDictionary,pairs->getObject(i));
            auto *page=pair ? OSDynamicCast(OSNumber,pair->getObject("DeviceUsagePage")) : nullptr;
            if (page && page->unsigned32BitValue()==0x20) { found=true; break; }
        }
        OSSafeReleaseNULL(obj);
        return found;
    }
    void discover()
    {
        ++scans;
        found = devices = sensors = builtIn = kind = missing = invalid = 0;
        stage = 1;
        OSDictionary *match = IOService::serviceMatching("IOHIDDevice");
        if (!match) return;
        OSIterator *it = IOService::getMatchingServices(match);
        match->release();
        if (!it) return;
        stage = 2;
        while (auto *obj=it->getNextObject()) {
            auto *hid=OSDynamicCast(IOHIDDevice,obj);
            if (!hid || hid->isInactive()) continue;
            ++devices;
            if (!sensor(hid)) continue;
            ++sensors;
            if (number(hid,"Built-In")!=1) continue;
            ++builtIn;
            ++found;
            stage = 3;
            OSObject *raw=hid->copyProperty("ReportDescriptor");
            auto *desc=OSDynamicCast(OSData,raw);
            bool good=desc && layout.parse(static_cast<const uint8_t *>(desc->getBytesNoCopy()),
                                           desc->getLength());
            if (!desc) ++missing;
            else if (!good) ++invalid;
            OSSafeReleaseNULL(raw);
            if (!good) continue;
            kind = layout.kind;
            source=hid;
            source->retain();
            stage=4;
            failures=0;
            attitude={};
            break;
        }
        it->release();
    }
    void poll(bool pressed)
    {
        if (!source) return;
        if (source->isInactive()) { OSSafeReleaseNULL(source); stage=2; return; }
        uint8_t data[512]{};
        data[0]=uint8_t(layout.id);
        auto *md=IOBufferMemoryDescriptor::withBytes(data,layout.bytes,kIODirectionOutIn);
        if (!md) { stage=4; return; }
        status=unsigned(source->getReport(md,kIOHIDReportTypeInput,layout.id));
        const bool ok=!status && md->getLength()==layout.bytes &&
                      md->readBytes(0,data,layout.bytes)==layout.bytes;
        md->release();
        if (!ok) {
            stage=5;
            ++errors;
            if (++failures>=3) OSSafeReleaseNULL(source);
            attitude.observe(4);
            return;
        }
        stage=6;
        ++samples;
        failures=0;
        direction=layout.orientation(data,layout.bytes);
        if (direction==4) ++ambiguous;
        if (!attitude.observe(pressed ? 4 : direction)) return;
        auto *r=IOService::getResourceService();
        OSObject *obj = r ? r->copyProperty("SurfaceRotationApplied") : nullptr;
        auto *current = OSDynamicCast(OSNumber, obj);
        const unsigned applied = current ? current->unsigned32BitValue() : 0;
        OSSafeReleaseNULL(obj);
        if (applied == direction) return;
        if (!r || !r->setProperty("SurfaceRotationRequest",direction,32)) {
            attitude.previous=4;
            ++errors;
        } else { ++turns; requested = direction; }
    }
};
} // namespace surface6
