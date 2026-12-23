// SPDX-License-Identifier: BSD-2-Clause-Patent
// Only the QEMU fixture builds this observer. Leave both USB and HID
// interfaces open to the OS. Sample the synthetic F12 and relative X
// elements at the request of the RAM disk diagnostic, without a listener.
#include <IOKit/hid/IOHIDInterface.h>
#include <IOKit/hid/IOHIDElement.h>
#include <IOKit/hid/IOHIDUsageTables.h>

static void sampleElement(IOHIDInterface *hid, bool keyboard, M5InputSample &sample)
{
    auto *elements = hid->createMatchingElements();
    if (!elements) return;
    const unsigned page = keyboard ? kHIDPage_KeyboardOrKeypad : kHIDPage_GenericDesktop;
    const unsigned usage = keyboard ? (unsigned)kHIDUsage_KeyboardF12 : (unsigned)kHIDUsage_GD_X;
    for (unsigned i = 0; i < elements->getCount(); ++i) {
        auto *obj = elements->getObject(i);
        if (!obj || !obj->metaCast("IOHIDElement")) continue;
        auto *el = static_cast<IOHIDElement *>(obj);
        if (el->getUsagePage() != page || el->getUsage() != usage) continue;
        if (keyboard) {
            if (el->getType() != kIOHIDElementTypeInput_Button) continue;
        } else if (el->getType() != kIOHIDElementTypeInput_Misc ||
                   !(el->getFlags() & kIOHIDElementFlagsRelativeMask) ||
                   el->getReportSize() != 8) continue;
        const auto stamp = el->getTimeStamp();
        const unsigned value = el->getValue();
        if (!stamp || stamp != el->getTimeStamp()) break;
        sample.stamp = stamp;
        if (keyboard) {
            if (value == 1) sample.action = M5_FIRST;
            if (value == 0) sample.action = M5_SECOND;
        } else {
            // QEMU's mouse uses a signed 8-bit relative axis.
            if ((uint8_t)value == 7) sample.action = M5_FIRST;
            if ((uint8_t)value == (uint8_t)-5) sample.action = M5_SECOND;
        }
        break;
    }
    elements->release();
}

static void scanInput(IORegistryEntry *item, M5Report &s)
{
    if (!item->metaCast("IOHIDEventDriver") || !item->inPlane(gIOServicePlane)) return;
    auto *parent = item->copyParentEntry(gIOServicePlane);
    if (!parent) return;
    if (parent->metaCast("IOHIDInterface")) {
        auto *device = parent->copyParentEntry(gIOServicePlane);
        const unsigned usage = property(parent, "PrimaryUsage", 0);
        const bool keyboard = usage == kHIDUsage_GD_Keyboard;
        if (device && device->metaCast("IOUSBHostHIDDevice") &&
            property(parent, "PrimaryUsagePage", 0) == kHIDPage_GenericDesktop &&
            (keyboard || usage == kHIDUsage_GD_Mouse) &&
            property(device, "bInterfaceProtocol", 0) == (keyboard ? 1u : 2u)) {
            auto &count = keyboard ? s.keyboards : s.pointers;
            auto &sample = keyboard ? s.key : s.motion;
            if (++count == 1) {
                sample.driver = item->getRegistryEntryID();
                sampleElement(static_cast<IOHIDInterface *>(parent), keyboard, sample);
            }
        }
        if (device) device->release();
    }
    parent->release();
}
