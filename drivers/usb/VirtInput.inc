// SPDX-License-Identifier: BSD-2-Clause-Patent
// Sample F12 and relative X through the native HID driver on demand.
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
                   !(el->getFlags() & kIOHIDElementFlagsRelativeMask)) continue;
        const unsigned width = el->getReportSize();
#if M5_PORT == 2
        if (!keyboard && width != 8) continue;
#else
        if (!keyboard && (!width || width > 32)) continue;
#endif
        const auto stamp = el->getTimeStamp();
        const unsigned value = el->getValue();
        if (!stamp || stamp != el->getTimeStamp()) break;
        sample.stamp = stamp;
        if (keyboard) {
            if (value == 1) sample.action = M5_FIRST;
            if (value == 0) sample.action = M5_SECOND;
        } else {
#if M5_PORT == 2
            // QEMU's mouse uses a signed 8-bit relative axis.
            if ((uint8_t)value == 7) sample.action = M5_FIRST;
            if ((uint8_t)value == (uint8_t)-5) sample.action = M5_SECOND;
#else
            const unsigned sign = 1u << (width - 1);
            const unsigned axis = value & (sign | (sign - 1));
            if (axis) sample.action = (axis & sign) ? M5_SECOND : M5_FIRST;
#endif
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
            const auto id = item->getRegistryEntryID();
#if M5_PORT == 2
            if (++count == 1) {
                sample.driver = id;
                sampleElement(static_cast<IOHIDInterface *>(parent), keyboard, sample);
            }
#else
            ++count;
            M5InputSample current{id, 0, M5_IDLE};
            sampleElement(static_cast<IOHIDInterface *>(parent), keyboard, current);
            if (!sample.driver || (current.action && (!sample.action || current.stamp > sample.stamp))) {
                sample = current;
            }
#endif
        }
        if (device) device->release();
    }
    parent->release();
}
