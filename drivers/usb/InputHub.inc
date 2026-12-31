// SPDX-License-Identifier: BSD-2-Clause-Patent
// Adapted from X1EUsbXhci (Leo Zhang, BSD-2-Clause-Patent).
// A running root port says nothing about PORT_SUSPEND on the external USB2 hub.
// Use the synchronous enumeration path, never the IRQ poller.
//
// With the system on the USB disk this is for URS1 alone, and URS0 is the disk's.
// With the system on the internal disk (startsFromDisk) both are for whatever is
// plugged in, and are treated alike since 27.3-0.9.43. Before that URS0 was left
// as it was: right after a device had got its address macOS suspended the port,
// without Apple's own parts for USB-C nothing resumed it, and every request to
// the device timed out [measured, 27.3-0.9.42: PORTSC 0e000e63 on URS0, 0e000e03
// on URS1]. Upstream resumes such a port again and again (X1EUsbXhci.cpp). On this
// machine that was not enough: 24 requests failed after three resumes that had
// worked (docs/<lang>/surface-m5.md). So the port is kept from being suspended,
// for as long as the device is there.
static uint32_t usbProperty(IOService *s, const char *key)
{
    return property(s, key, 0);
}
#include "X1EHubResume.hpp"

// Which of our two controllers this is, if it is for whatever is plugged in.
static SurfaceController *plugController(IOService *host)
{
    if (!host || host->isInactive()) return nullptr;
    SurfaceController *const both[] = {&inputController, &bootController};
    for (auto *c : both)
        if ((c == &inputController || startsFromDisk()) && __atomic_load_n(&c->published, __ATOMIC_ACQUIRE) &&
            c->active && host->getProvider() == c->active) return c;
    return nullptr;
}

// The controller of a root port, and whether it is the one for USB 3.
static SurfaceController *plugRoot(IOService *port, bool &usb3)
{
    usb3 = false;
    auto *c = port && !port->isInactive() ? plugController(port->getProvider()) : nullptr;
    if (!c) return nullptr;
    const unsigned bus = c == &inputController ? 0x02000000u : 0x01000000u, at = usbProperty(port, "locationID");
    if (at == (bus | 0x100000u)) return port->metaCast("AppleUSB20XHCIPort") ? c : nullptr;
    usb3 = at == (bus | 0x200000u) && startsFromDisk() && port->metaCast("AppleUSB30XHCIPort");
    return usb3 ? c : nullptr;
}

#ifdef M5_INPUT_FLOOR
// On 26C60 the port writes PORTSC directly, bypassing regWrite32 on the
// controller. Use the port's reference-counted power floor instead. The
// pinned desktop collection must resolve this method at link time.
class AppleUSBHostPort : public IOService {
public:
    IOReturn setPowerFloor(unsigned long);
};

static bool inputHubDescriptor(const StandardUSB::Descriptor *result)
{
    if (!result || result->bLength != sizeof(StandardUSB::DeviceDescriptor) ||
        result->bDescriptorType != 1) return false;
    const auto *d = static_cast<const StandardUSB::DeviceDescriptor *>(result);
    return d->idVendor == 0x05e3 && d->idProduct == 0x0608 && d->bDeviceClass == 9 &&
        d->bDeviceProtocol == 1 && d->bcdUSB >= 0x200 && d->bcdUSB < 0x300;
}
#endif

static bool inputHub(IOService *hub)
{
    auto *port = hub->getProvider();
    auto *host = port ? port->getProvider() : nullptr;
    const unsigned usb = usbProperty(hub, "bcdUSB");
    return host && plugController(host) && !port->isInactive() && !hub->isInactive() &&
        usbProperty(hub, "idVendor") == 0x05e3 && usbProperty(hub, "idProduct") == 0x0608 &&
        usbProperty(hub, "bDeviceClass") == 9 && usbProperty(hub, "bDeviceProtocol") == 1 &&
        usb >= 0x200 && usb < 0x300;
}

static bool hasInputHub(IOService *host)
{
    auto *ports = host->getChildIterator(gIOServicePlane);
    if (!ports) return false;
    bool found = false;
    while (auto *child = ports->getNextObject()) {
        auto *port = OSDynamicCast(IOService, child);
        if (!port) continue;
        auto *devices = port->getChildIterator(gIOServicePlane);
        if (!devices) continue;
        while (auto *node = devices->getNextObject()) {
            auto *hub = OSDynamicCast(IOUSBHostDevice, node);
            if (hub && inputHub(hub)) { found = true; break; }
        }
        devices->release();
        if (found) break;
    }
    ports->release();
    return found;
}

class SurfaceHubDevice : public IOUSBHostDevice {
    OSDeclareDefaultStructors(SurfaceHubDevice)
#ifdef M5_INPUT_FLOOR
private:
    AppleUSBHostPort *heldPort = nullptr;

    void releaseFloor()
    {
        auto *port = __atomic_exchange_n(&heldPort, nullptr, __ATOMIC_ACQ_REL);
        if (!port) return;
        const auto rc = port->setPowerFloor(0);
        port->release();
        IOLog("Surface USB root floor release rc=%x\n", unsigned(rc));
    }
#endif
public:
    static IOUSBHostDevice *create(AppleUSBXHCI *host, unsigned speed, unsigned short address)
    {
        auto *dev = OSTypeAlloc(SurfaceHubDevice);
        if (dev && !dev->initWithController(reinterpret_cast<AppleUSBHostController *>(host), speed, address))
            OSSafeReleaseNULL(dev);
        return dev;
    }
#ifdef M5_INPUT_FLOOR
    bool start(IOService *provider) override
    {
        // Only a device directly on a root port is eligible. The VID/PID are
        // unknown until the first EP0 request completes.
        bool usb3 = false;
        auto *c = provider == getProvider() && !isInactive() ? plugRoot(provider, usb3) : nullptr;
        if (c && plugRootReady(*c, usb3) && !__atomic_load_n(&heldPort, __ATOMIC_ACQUIRE)) {
            auto *port = static_cast<AppleUSBHostPort *>(provider);
            const auto rc = port->setPowerFloor(3); // port on
            if (!rc) {
                port->retain();
                __atomic_store_n(&heldPort, port, __ATOMIC_RELEASE);
            }
            IOLog("Surface USB%u port=%u root floor request rc=%x\n", usb3 ? 3 : 2, unsigned(c == &inputController), unsigned(rc));
        }
        const bool ok = IOUSBHostDevice::start(provider);
        if (!ok) releaseFloor();
        return ok;
    }
    void detach(IOService *provider) override
    {
        releaseFloor();
        IOUSBHostDevice::detach(provider);
    }
#endif
    IOReturn getDescriptorGated(uint8_t type, uint16_t &length, tDescriptorSelectors &selectors,
                                const StandardUSB::Descriptor *&result) override
    {
        // The hub itself is the first device on port 1. It has no VID/PID
        // at this point. Its parent is the root port, not a hub driver.
        bool usb3 = false;
        auto *c = type != 1 || selectors.index || isInactive() || getProperty("idVendor") ? nullptr : plugRoot(getProvider(), usb3);
        if (!c) return IOUSBHostDevice::getDescriptorGated(type, length, selectors, result);
        const bool settled = usb3 || settleRoot(*c);
#ifdef M5_INPUT_FLOOR
        const bool held = __atomic_load_n(&heldPort, __ATOMIC_ACQUIRE) != nullptr;
        const unsigned before = plugRootSC(*c, usb3);
#endif
#ifdef M5_INPUT_EP0
        const uint64_t started = ControllerPort{inputController}.now();
        const unsigned trace = c == &inputController && inputMapper ? inputMapper->beginEP0() : 0;
#endif
        const auto rc = IOUSBHostDevice::getDescriptorGated(type, length, selectors, result);
#ifdef M5_INPUT_FLOOR
        const unsigned after = plugRootSC(*c, usb3);
#ifdef M5_INPUT_EP0
        finishInputEP0(trace, before, after, started, length, held);
#endif
        // Beside the USB disk: keep the floor while the measured hub is attached. A
        // zero-length result can have rc == 0, so success requires a whole descriptor.
        // Otherwise it stays for every device, also for its next try. detach() ends it.
        const bool matched = !rc && length == sizeof(StandardUSB::DeviceDescriptor) &&
            inputHubDescriptor(result);
        if (!matched && !startsFromDisk()) releaseFloor();
#endif
        static unsigned reports;
        if (__atomic_fetch_add(&reports, 1u, __ATOMIC_RELAXED) < 32) {
#ifdef M5_INPUT_FLOOR
            IOLog("Surface USB%u port=%u root descriptor stable=%u size=%u rc=%x held=%u sc=%x->%x hub=%u\n",
                  usb3 ? 3 : 2, unsigned(c == &inputController), unsigned(settled), unsigned(length), unsigned(rc), unsigned(held), before, after,
                  unsigned(matched));
#else
            IOLog("Surface USB root descriptor stable=%u size=%u rc=%x\n",
                  unsigned(settled), unsigned(length), unsigned(rc));
#endif
        }
        return rc;
    }
    using IOUSBHostDevice::deviceRequest;
    IOReturn deviceRequest(IOService *client, StandardUSB::DeviceRequest &r, void *buffer,
                           uint32_t &transferred, uint32_t timeout) override
    {
        // Check only the first descriptor transactions from the child itself.
        // Always let the native driver issue the original request and return its result.
        if (client == this && buffer && r.bmRequestType == 0x80 && r.bRequest == 6 &&
            r.wValue == 0x100 && !r.wIndex && (r.wLength == 8 || r.wLength == 18) &&
            !isInactive() && !getProperty("idVendor"))
            X1EHubResume::wake(getProvider(), inputHub);
        return IOUSBHostDevice::deviceRequest(client, r, buffer, transferred, timeout);
    }
};
OSDefineMetaClassAndStructors(SurfaceHubDevice, IOUSBHostDevice)
#ifdef M5_INPUT_FLOOR
static_assert(sizeof(SurfaceHubDevice) == sizeof(IOUSBHostDevice) + sizeof(void *), "unexpected floor layout");
#else
static_assert(sizeof(SurfaceHubDevice) == sizeof(IOUSBHostDevice), "unexpected USB host device layout");
#endif

IOUSBHostDevice *SurfaceXHCI::opaque299_226219(unsigned speed, unsigned short address, unsigned flags)
{
    // Slot 299 takes the internal speed enum, where Low is zero.
    if (!flags && plugController(this) &&
        (startsFromDisk() || speed == kUSBHostConnectionSpeedHigh ||
         (speed < kUSBHostConnectionSpeedHigh && hasInputHub(this)))) {
        if (auto *dev = SurfaceHubDevice::create(this, speed, address)) return dev;
    }
    return AppleUSBXHCI::opaque299_226219(speed, address, flags);
}
