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
    using Chips = surface6::PmicRead<surface6::PmicBus, 3>;
    bool publish();
    unsigned sample(Chips &chips, unsigned (&state)[3]);
    void survey(Chips &chips);
    void watch(Chips &chips, unsigned now);
    surface6::PlatformClient platform{};
    surface6::PmicBus bus{};
    surface6::ButtonPages pages{};
    surface6::Buttons buttons{};
    surface6::PinWatch others{};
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

// The state of the power button's block, and of the left and the right pin.
unsigned SurfaceButtons::sample(Chips &chips, unsigned (&state)[3])
{
    using P = surface6::ButtonPages;
    const bool wanted[3] = {pages.usable, pages.pins[0].usable, pages.pins[1].usable};
    for (unsigned i = 0; i < 3; ++i) {
        uint32_t w[2] = {};
        if (const unsigned why = wanted[i] ? chips.read(chips.pages[i], P::state, w) : 0) return why;
        state[i] = w[0] & 0xff;
    }
    return 0;
}

// Every pin of every chip once: for the journal a line for each chip, a byte for each pin (bit 7 on, 6 and 5 its way, 0 an input, 4 its level, 2 to
// 0 its pull, ff no answer).
__attribute__((noinline)) void SurfaceButtons::survey(Chips &chips)
{
    using P = surface6::ButtonPages;
    unsigned chip = ~0u, first = 0, n = 0;
    char text[2 * 18 + 1];
    auto tell = [&] {
        if (n) platform.line("Surface M61 buttonpins pinpage=%x n=%u states=%s\n", first, n, text);
        n = 0;
    };
    chips.each([&](unsigned page, unsigned channel) {
        if (!surface6::PinWatch::place(page)) return;
        uint32_t kind[2] = {}, how[2] = {}, state[2] = {};
        if (chips.readChannel(channel, P::kind, kind) || (kind[1] & 0xff) != 0x10) return;
        const bool bad = chips.readChannel(channel, P::mode, how) || chips.readChannel(channel, P::state, state);
        const unsigned mode = P::modeOf(how), is = kind[1] & 0xffff, way = (is >> 8) >= 0x10 ? mode & 3 : mode >> 4 & 3;
        if (page >> 8 != chip || n == 18) { tell(); chip = page >> 8; first = page; }
        const unsigned byte = bad ? 0xffu : (mode >> 8 & 0x80) | way << 5 | (state[0] & 1) << 4 | (how[0] >> 16 & 7);
        snprintf(text + 2 * n, 3, "%02x", byte);
        ++n;
        if (!bad && page != P::left && P::input(is, mode)) others.add(page, channel, state[0] & 1);
    });
    tell();
    platform.line("Surface M61 buttonsearch inputs=%u leftover=%u pull=%u\n", others.count, others.left, pages.pins[0].pull);
}

// Until the right button has worked once, and for ten minutes at most: which inputs move, for the journal alone.
__attribute__((noinline)) void SurfaceButtons::watch(Chips &chips, unsigned now)
{
    for (unsigned i = 0; i < others.count; ++i) {
        uint32_t w[2] = {};
        auto &p = others.pins[i];
        if (chips.readChannel(p.channel, surface6::ButtonPages::state, w) || !others.look(i, w[0] & 1)) continue;
        platform.line("Surface M61 buttonmoves pinpage=%x level=%u at=%u changes=%u\n", p.page, unsigned(p.now), now, p.changes);
    }
}

void SurfaceButtons::run()
{
    using P = surface6::ButtonPages;
    platform.find(5);
    Chips chips(bus);
    chips.pages[0] = P::power;
    chips.pages[1] = P::left;
    chips.pages[2] = P::right;
    // Behind the reasons of PmicRead::Why: no mapping, no block as expected, no device for the system.
    unsigned why = bus.open() ? chips.survey() : 16u;
    if (!why) {
        uint32_t block[2] = {}, how[2] = {};
        unsigned one = chips.read(P::power, P::kind, block);
        pages.examine(block);
        for (unsigned side = 0; side < 2; ++side) {
            unsigned two = chips.read(chips.pages[1 + side], P::kind, block);
            if (!two) two = chips.read(chips.pages[1 + side], P::mode, how);
            if (two) block[0] = block[1] = how[0] = how[1] = 0;
            pages.examine(side, block, how);
            if (!one) one = two;
        }
        if (!pages.usable && !pages.pins[0].usable && !pages.pins[1].usable) why = one ? one : 17u;
    }
    if (!why) survey(chips);
    if (!why && !publish()) why = 18;
    unsigned state[3] = {}, sent = 0, refused = 0, missed = 0, inRow = 0, told = 0, toldAt = 0;
    uint8_t shown = 0;
    bool first = true;
    auto tell = [&] {
        platform.line("Surface M61 buttons why=%u powerkind=%x leftkind=%x leftmode=%x rightkind=%x rightmode=%x powerbits=%x leftbits=%x rightbits=%x left=%u right=%u power=%u "
                      "given=%u sent=%u refused=%u missed=%u\n",
                      why, pages.powerKind, pages.pins[0].kind, pages.pins[0].mode, pages.pins[1].kind, pages.pins[1].mode, state[0], state[1], state[2],
                      buttons.presses[0], buttons.presses[1], buttons.presses[2], unsigned(surface6::powerButtonGiven), sent, refused, missed);
    };
    while (!why) {
        const unsigned bad = sample(chips, state);
        const unsigned now = surface6::uptimeMs();
        inRow = bad ? inRow + 1 : 0;
        missed += bad != 0;
        const uint8_t report = surface6::buttonsReport(buttons.look(pages.pressed(state[0], state[1], state[2]), !bad, now), surface6::powerButtonGiven);
        if (report != shown) {
            ++sent;
            if (device->show(report) != kIOReturnSuccess) ++refused;
            shown = report;
        }
        if (first) {
            IOLog("Surface buttons ready at %u ms, left %u, right %u, power %u\n", now, unsigned(pages.pins[0].usable), unsigned(pages.pins[1].usable), unsigned(pages.usable));
            tell();
            toldAt = now;
        }
        first = false;
        if (!buttons.presses[1] && now < 600000) watch(chips, now);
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
