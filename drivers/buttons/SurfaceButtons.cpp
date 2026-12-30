// SPDX-License-Identifier: MIT
// Surface 2076 only. The buttons on the edge, a driver of its own: it asks the power management chips (platform/PmicRead.h) and gives the
// volume buttons to the system as a small HID device. What they mean is in Buttons.h. The power button is only counted for now.
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/hid/IOHIDDevice.h>
#include <IOKit/hid/IOHIDDeviceKeys.h>
#include <kern/clock.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include "../../platform/Evidence.h"
#include "../../platform/PmicBus.h"
#include "../../platform/Timeline.h"
#include "Buttons.h"

#if M5_PORT != 3
#error "The tablet's drivers require the physical URS0 desktop"
#endif

class SurfaceButtonsDevice : public IOHIDDevice {
    OSDeclareDefaultStructors(SurfaceButtonsDevice)
public:
    bool init(OSDictionary *) override { return IOHIDDevice::init(nullptr) && setProperty(kIOHIDBuiltInKey, kOSBooleanTrue); }
    OSString *newProductString() const override { return OSString::withCString("Surface Buttons"); }
    OSString *newManufacturerString() const override { return OSString::withCString("Surface"); }
    OSString *newTransportString() const override { return OSString::withCString("SPMI"); }
    IOReturn newReportDescriptor(IOMemoryDescriptor **out) const override
    {
        *out = surface6::powerButtonGiven
            ? IOBufferMemoryDescriptor::withBytes(surface6::buttonsDescriptorWithPower, sizeof(surface6::buttonsDescriptorWithPower), kIODirectionOutIn)
            : IOBufferMemoryDescriptor::withBytes(surface6::buttonsDescriptor, sizeof(surface6::buttonsDescriptor), kIODirectionOutIn);
        return *out ? kIOReturnSuccess : kIOReturnNoMemory;
    }
    IOReturn show(uint8_t report)
    {
        auto *md = IOBufferMemoryDescriptor::withBytes(&report, 1, kIODirectionOutIn);
        if (!md) return kIOReturnNoMemory;
        uint64_t ticks;
        clock_get_uptime(&ticks);
        const IOReturn r = handleReportWithTime(ticks, md, kIOHIDReportTypeInput, 0);
        md->release();
        return r;
    }
};
OSDefineMetaClassAndStructors(SurfaceButtonsDevice, IOHIDDevice)

class SurfaceButtons : public IOService {
    OSDeclareDefaultStructors(SurfaceButtons)
public:
    bool start(IOService *provider) override;
    void run();
private:
    using Chips = surface6::PmicRead<surface6::PmicBus, 2>;
    bool publish();
    unsigned sample(Chips &chips, unsigned &power, unsigned &pin);
    surface6::PlatformClient platform{};
    surface6::PmicBus bus{};
    surface6::ButtonPages pages{};
    surface6::Buttons buttons{};
    SurfaceButtonsDevice *device;
};
OSDefineMetaClassAndStructors(SurfaceButtons, IOService)

bool SurfaceButtons::start(IOService *provider)
{
    if (!surface6::Evidence::wanted() || !IOService::start(provider)) return false;
    if (!surface6::launch<SurfaceButtons, &SurfaceButtons::run>(this)) return false;
    registerService();
    return true;
}

bool SurfaceButtons::publish()
{
    device = OSTypeAlloc(SurfaceButtonsDevice);
    if (!device || !device->init(nullptr) || !device->attach(this)) {
        OSSafeReleaseNULL(device);
        return false;
    }
    if (!device->start(this)) {
        device->detach(this);
        OSSafeReleaseNULL(device);
        return false;
    }
    device->registerService();
    return true;
}

unsigned SurfaceButtons::sample(Chips &chips, unsigned &power, unsigned &pin)
{
    using P = surface6::ButtonPages;
    uint32_t a[2] = {}, b[2] = {};
    unsigned why = pages.usable ? chips.read(P::power, P::state, a) : 0;
    if (!why && pages.upUsable) why = chips.read(P::up, P::state, b);
    power = a[0] & 0xff;
    pin = b[0] & 0xff;
    return why;
}

void SurfaceButtons::run()
{
    using P = surface6::ButtonPages;
    platform.find(5);
    Chips chips(bus);
    chips.pages[0] = P::power;
    chips.pages[1] = P::up;
    // Behind the reasons of PmicRead::Why: no mapping, neither block as expected, no device for the system.
    unsigned why = bus.open() ? chips.survey() : 16u;
    if (!why) {
        uint32_t block[2] = {}, pin[2] = {}, how[2] = {};
        const unsigned one = chips.read(P::power, P::kind, block);
        unsigned two = chips.read(P::up, P::kind, pin);
        if (!two) two = chips.read(P::up, P::mode, how);
        if (two) how[0] = how[1] = 0;
        pages.examine(block, pin, how);
        if (!pages.usable && !pages.upUsable) why = one ? one : two ? two : 17u;
    }
    if (!why && !publish()) why = 18;
    unsigned power = 0, pin = 0, sent = 0, refused = 0, missed = 0, inRow = 0, told = 0, toldAt = 0;
    uint8_t shown = 0;
    bool first = true;
    auto tell = [&] {
        platform.line("Surface M61 buttons why=%u powerkind=%x upkind=%x upmode=%x powerbits=%x upbits=%x up=%u down=%u power=%u given=%u sent=%u refused=%u missed=%u\n",
                      why, pages.powerKind, pages.upKind, pages.upMode, power, pin, buttons.presses[0], buttons.presses[1], buttons.presses[2],
                      unsigned(surface6::powerButtonGiven), sent, refused, missed);
    };
    while (!why) {
        const unsigned bad = sample(chips, power, pin);
        const unsigned now = surface6::uptimeMs();
        inRow = bad ? inRow + 1 : 0;
        missed += bad != 0;
        const uint8_t report = surface6::buttonsReport(buttons.look(pages.pressed(power, pin), !bad, now), surface6::powerButtonGiven);
        if (report != shown) {
            ++sent;
            if (device->show(report) != kIOReturnSuccess) ++refused;
            shown = report;
        }
        if (first) {
            IOLog("Surface buttons ready at %u ms, volume up %u, volume down %u\n", now, unsigned(pages.upUsable), unsigned(pages.usable));
            tell();
            toldAt = now;
        }
        first = false;
        const unsigned total = buttons.presses[0] + buttons.presses[1] + buttons.presses[2];
        // At most every five seconds, and only after a press.
        if (total != told && !buttons.held && now - toldAt >= 5000) {
            tell();
            told = total;
            toldAt = now;
        }
        // A bus that has not answered for ten seconds is left alone.
        if (inRow >= 250) { why = bad; break; }
        IOSleep(bad ? unsigned(surface6::Buttons::idleMs) : buttons.rest(now));
    }
    tell();
    bus.close();
}

extern "C" kern_return_t surface_buttons_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
extern "C" kern_return_t surface_buttons_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
