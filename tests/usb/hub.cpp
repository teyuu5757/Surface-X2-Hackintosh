// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Host model of the port -> hub driver -> USB device -> root port -> controller
// registry chain. Include the same Surface factory and descriptor path as the KC.
#include <cassert>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <map>
#include <string>
#include <vector>

#define OSDynamicCast(t, o) dynamic_cast<t *>(o)
#define OSSafeReleaseNULL(o) do { if (o) (o)->release(); (o) = nullptr; } while (0)
#define OSDeclareDefaultStructors(t)
#define OSDefineMetaClassAndStructors(t, b)
#define OSTypeAlloc(t) new t
#define M5_INPUT_FLOOR 1
template<class... T> void IOLog(T...) {}
using IOReturn = int;
constexpr unsigned gIOServicePlane = 0, kUSBHostConnectionSpeedHigh = 2;
static unsigned waited;
void IOSleep(unsigned ms) { waited += ms; }
struct OSObject {
    unsigned refs = 1;
    virtual ~OSObject() { assert(refs == 1 || !refs); }
    void retain() { ++refs; }
    void release() { if (!--refs) delete this; }
};
struct OSData : OSObject {
    uint32_t port = 0;
    unsigned getLength() { return sizeof(port); }
    void *getBytesNoCopy() { return &port; }
};
struct Iterator : OSObject {
    std::vector<OSObject *> nodes;
    unsigned i = 0;
    OSObject *getNextObject() { return i < nodes.size() ? nodes[i++] : nullptr; }
};
struct IOService : OSObject {
    IOService *up = nullptr;
    OSData number;
    bool gone = false;
    bool isRoot = false, isRoot3 = false;
    bool startOK = true;
    unsigned starts = 0, detaches = 0;
    virtual bool start(IOService *) { ++starts; return startOK; }
    virtual void detach(IOService *s) { assert(up == s); ++detaches; up = nullptr; }
    bool metaCast(const char *type) { return (isRoot && !strcmp(type, "AppleUSB20XHCIPort")) || (isRoot3 && !strcmp(type, "AppleUSB30XHCIPort")); }
    std::vector<OSObject *> children;
    std::map<std::string, unsigned> properties;
    IOService *getProvider() { return up; }
    bool isInactive() { return gone; }
    bool getProperty(const char *k) { return properties.count(k); }
    OSObject *copyProperty(const char *key) {
        assert(!strcmp(key, "usb-port-number"));
        number.retain();
        return &number;
    }
    Iterator *getChildIterator(unsigned) {
        auto *it = new Iterator;
        it->nodes = children;
        return it;
    }
};
static unsigned property(IOService *s, const char *key, unsigned otherwise)
{
    return s->getProperty(key) ? s->properties.at(key) : otherwise;
}
namespace StandardUSB {
struct Descriptor { uint8_t bLength = 18, bDescriptorType = 1; };
struct DeviceDescriptor : Descriptor {
    uint16_t bcdUSB = 0x200;
    uint8_t bDeviceClass = 9, bDeviceSubClass = 0, bDeviceProtocol = 1, bMaxPacketSize0 = 64;
    uint16_t idVendor = 0x05e3, idProduct = 0x0608, bcdDevice = 0x100;
    uint8_t strings[3] = {}, configurations = 1;
};
static_assert(sizeof(DeviceDescriptor) == 18);
struct DeviceRequest { uint8_t bmRequestType, bRequest; uint16_t wValue, wIndex, wLength; };
}
struct AppleUSBHostController : IOService {};
struct IOUSBHostDevice : IOService {
    unsigned descriptors = 0;
    int descriptorRC = 17;
    struct tDescriptorSelectors { unsigned index; };
    virtual int getDescriptorGated(uint8_t, uint16_t &, tDescriptorSelectors &,
                                   const StandardUSB::Descriptor *&) { return descriptorRC; }
    virtual int deviceRequest(IOService *, StandardUSB::DeviceRequest &r, void *, uint32_t &n, uint32_t t) {
        assert(t == 512);
        ++descriptors;
        n = r.wLength;
        return 42; // Native result must reach caller unchanged even on failed wake.
    }
protected:
    bool initWithController(AppleUSBHostController *, unsigned, unsigned short addr) { return addr != 99; }
};
struct AppleUSBXHCI : AppleUSBHostController {
    IOUSBHostDevice native;
    virtual IOUSBHostDevice *opaque299_226219(unsigned, unsigned short, unsigned) { return &native; }
};
struct SurfaceXHCI : AppleUSBXHCI {
    IOUSBHostDevice *opaque299_226219(unsigned, unsigned short, unsigned) override;
};
struct SurfaceController { IOService *active; bool published; };
static SurfaceController inputController, bootController;
static bool fromDisk;       // the system is on the internal disk
static bool startsFromDisk() { return fromDisk; }
static unsigned rootWaits;
static bool settleRoot(SurfaceController &) { ++rootWaits; return true; }
static bool ready = true;
static bool plugRootReady(SurfaceController &, bool) { return ready; }
static unsigned plugRootSC(SurfaceController &, bool) { return 0x0e000e03; }
#include "../../drivers/usb/InputHub.inc"

static unsigned holds, drops, requests;
static int floorError;
IOReturn AppleUSBHostPort::setPowerFloor(unsigned long state)
{
    assert(isRoot || isRoot3);
    if (state == 3) {
        ++requests;
        if (floorError) return floorError;
        ++holds;
    } else {
        assert(!state && drops < holds);
        ++drops;
    }
    return 0;
}

struct Hub : IOUSBHostDevice {
    unsigned status = 0x107, change = 0, index = 0, reads = 0, writes = 0;
    bool detach = false, fail = false;
    int deviceRequest(IOService *from, StandardUSB::DeviceRequest &r, void *out,
                      uint32_t &n, uint32_t t) override {
        assert(from == this && t == 100 && r.wIndex == index);
        if (r.bmRequestType == 0xa3) {
            assert(!r.bRequest && !r.wValue && r.wLength == 4 && out);
            ++reads;
            uint32_t value = status | (change << 16);
            memcpy(out, &value, sizeof(value));
            n = sizeof(value);
            if (detach) up = nullptr;
            return fail ? -1 : 0;
        }
        assert(r.bmRequestType == 0x23 && r.bRequest == 1 && r.wValue == 2 && !r.wLength && !out);
        assert(!change && (status & 0x11f) == 0x107);
        ++writes;
        status &= ~4u;
        return 0;
    }
};

// 27.3-0.9.43. From the internal disk, both sockets and both of their ports: whatever is plugged in, its port is kept on from before its first request
// until it is gone, also when that request fails. The lower socket had nothing of this, and no device worked in it.
static void bothSockets()
{
    IOService lower, upper, elsewhere;
    fromDisk = true;
    bootController = {&lower, true};
    inputController = {&upper, true};
    for (auto *at : {&lower, &upper}) for (const bool usb3 : {false, true}) for (unsigned speed = 0; speed < 5; ++speed) for (unsigned what = 0; what < 8; ++what) {
        AppleUSBHostPort root;
        SurfaceXHCI host;
        host.up = at;
        root.up = &host;
        (usb3 ? root.isRoot3 : root.isRoot) = true;
        root.properties["locationID"] = (at == &lower ? 0x01000000 : 0x02000000) | (usb3 ? 0x200000 : 0x100000);
        if (what == 3) host.up = &elsewhere;                                    // a controller that is not ours
        if (what == 4) root.properties["locationID"] ^= 0x03000000;             // the other socket's place
        auto *device = host.opaque299_226219(speed, 1, 0);
        if (what == 3) { assert(device == &host.native); continue; }
        assert(dynamic_cast<SurfaceHubDevice *>(device));
        device->up = &root;
        ready = what != 5;                                                      // not enabled yet, or not our route any more
        const auto held = holds, dropped = drops, waits = rootWaits;
        const bool ours = what != 4, keeps = ours && ready;
        assert(device->start(&root) && holds == held + keeps && drops == dropped);
        StandardUSB::DeviceDescriptor data;
        data.idVendor = 0x3000 + what;                                          // of any maker
        data.bDeviceClass = uint8_t(what);
        const StandardUSB::Descriptor *descriptor = what == 2 ? nullptr : &data;
        IOUSBHostDevice::tDescriptorSelectors sel{0};
        for (unsigned again = 0; again < 3; ++again) {
            uint16_t length = what == 1 ? 0 : 18;
            device->descriptorRC = what == 6 ? 17 : 0;
            assert(device->getDescriptorGated(1, length, sel, descriptor) == device->descriptorRC);
        }
        assert(drops == dropped && holds == held + keeps && root.refs == 1 + keeps);
        assert(rootWaits == waits + (ours && !usb3 ? 3 : 0));                   // the time after a resume is USB 2's
        device->detach(&root);
        assert(drops == dropped + keeps && root.refs == 1);
        device->release();
        // A device that does not start does not keep its port.
        if (what == 7) {
            auto *bad = host.opaque299_226219(speed, 1, 0);
            bad->up = &root;
            bad->startOK = false;
            assert(!bad->start(&root) && drops == holds && root.refs == 1);
            bad->detach(&root);
            bad->release();
        }
        ready = true;
    }
    // Behind a hub nothing is held.
    AppleUSBHostPort inner;
    SurfaceXHCI host;
    IOService hubDriver;
    host.up = &lower;
    inner.up = &hubDriver;
    inner.properties["locationID"] = 0x01110000;
    auto *device = host.opaque299_226219(1, 3, 0);
    device->up = &inner;
    const auto before = requests;
    assert(device->start(&inner) && requests == before);
    device->detach(&inner);
    device->release();
    assert(host.opaque299_226219(1, 99, 0) == &host.native && host.opaque299_226219(2, 1, 1) == &host.native);
    // With the system on the USB disk the lower socket is the disk's, as before.
    fromDisk = false;
    assert(host.opaque299_226219(2, 1, 0) == &host.native && host.opaque299_226219(3, 1, 0) == &host.native);
    bootController = inputController = {};
}

int main()
{
    IOService storage, input, driver, port;
    AppleUSBHostPort root;
    SurfaceXHCI host;
    Hub hub;
    inputController = {&input, true};
    host.children = {&root};
    root.children = {&hub};
    port.up = &driver;
    driver.up = &hub;
    hub.up = &root;
    root.up = &host;
    hub.properties = {{"idVendor",0x05e3}, {"idProduct",0x0608}, {"bDeviceClass",9},
                      {"bDeviceProtocol",1}, {"bcdUSB",0x200}, {"kUSBCurrentConfiguration",1},
                      {"locationID",0x02100000}};
    host.up = &storage;
    assert(host.opaque299_226219(1, 2, 0) == &host.native);
    assert(host.opaque299_226219(2, 2, 0) == &host.native);
    host.up = &input;
    // No downstream driver can help while the root hub lacks a descriptor.
    root.children.clear();
    root.isRoot = true;
    root.properties["locationID"] = 0x02100000;
    auto *first = host.opaque299_226219(2, 1, 0);
    assert(dynamic_cast<SurfaceHubDevice *>(first));
    first->up = &root;
    assert(first->start(&root) && holds == 1 && !drops && root.refs == 2);
    const StandardUSB::Descriptor *descriptor = nullptr;
    IOUSBHostDevice::tDescriptorSelectors sel{0};
    uint16_t length = 18;
    assert(first->getDescriptorGated(1, length, sel, descriptor) == 17 && rootWaits == 1);
    assert(drops == 1 && root.refs == 1);
    assert(first->getDescriptorGated(2, length, sel, descriptor) == 17 && rootWaits == 1);
    first->properties["idVendor"] = 0x05e3;
    assert(first->getDescriptorGated(1, length, sel, descriptor) == 17 && rootWaits == 1);
    first->detach(&root);
    assert(first->detaches == 1 && drops == 1);
    first->release();
    // Cold attach and replug each require an independent hold. The native
    // API can return success even if the transfer produced no descriptor.
    for (unsigned trial = 0; trial < 14; ++trial) {
        auto *device = host.opaque299_226219(2, 1, 0);
        device->up = &root;
        device->descriptorRC = 0;
        StandardUSB::DeviceDescriptor data;
        descriptor = &data;
        length = 18;
        if (trial == 2) length = 0;
        if (trial == 3) descriptor = nullptr;
        if (trial == 4) data.idProduct = 0;
        if (trial == 5) data.bDeviceProtocol = 2;
        if (trial == 6) data.bLength = 8;
        if (trial == 7) device->startOK = false;
        if (trial == 8) floorError = 1;
        if (trial == 9) ready = false;
        if (trial == 10) root.properties["locationID"] = 0x01100000;
        if (trial == 11) host.up = &storage;
        if (trial == 12) root.gone = true;
        if (trial == 13) root.isRoot = false;
        auto before = requests;
        assert(device->start(&root) == device->startOK && device->starts == 1);
        assert(requests == before + (trial <= 8));
        assert(root.refs == (trial < 7 ? 2u : 1u));
        if (device->startOK) {
            assert(device->getDescriptorGated(1, length, sel, descriptor) == 0);
            assert(root.refs == (trial <= 1 ? 2u : 1u));
        }
        device->detach(&root);
        assert(device->detaches == 1 && holds == drops && root.refs == 1);
        device->release();
        floorError = 0;
        ready = root.isRoot = true;
        root.gone = false;
        root.properties["locationID"] = 0x02100000;
        host.up = &input;
    }
    root.children = {&hub};
    for (const auto *name : {"idVendor","idProduct","bDeviceClass","bDeviceProtocol","bcdUSB"}) {
        auto saved = hub.properties.at(name);
        hub.properties[name] = 0;
        assert(host.opaque299_226219(1, 2, 0) == &host.native);
        hub.properties[name] = saved;
    }
    assert(host.opaque299_226219(3, 2, 0) == &host.native);
    assert(host.opaque299_226219(1, 2, 1) == &host.native);
    assert(host.opaque299_226219(1, 99, 0) == &host.native);
    for (unsigned speed : {0,1,2}) {
        auto *device = host.opaque299_226219(speed, 2, 0);
        assert(dynamic_cast<SurfaceHubDevice *>(device));
        device->up = &port;
        auto before = requests;
        assert(device->start(&port) && requests == before);
        hub.index = port.number.port = speed+2;
        port.properties["locationID"] = 0x02100000 | (hub.index << 16);
        hub.status = 0x107;
        hub.reads = hub.writes = waited = 0;
        auto descriptor = [&](uint16_t len) {
            StandardUSB::DeviceRequest req{0x80,6,0x100,0,len};
            uint8_t bytes[18] = {};
            uint32_t n = 0, previous = device->descriptors;
            assert(device->deviceRequest(device, req, bytes, n, 512) == 42);
            assert(n == len && device->descriptors == previous+1);
        };
        descriptor(7);
        assert(!hub.reads);
        descriptor(8);
        assert(hub.reads == 2 && hub.writes == 1 && waited == 25 && hub.status == 0x103);
        descriptor(18);
        assert(hub.reads == 3 && hub.writes == 1);
        hub.status = 0x107;
        hub.change = 1; descriptor(18); hub.change = 0;
        hub.fail = true; descriptor(18); hub.fail = false;
        hub.detach = true; descriptor(18); hub.detach = false; hub.up = &root;
        assert(hub.reads == 6 && hub.writes == 1);
        port.properties["locationID"]++; descriptor(8); port.properties["locationID"]--;
        host.up = &storage; descriptor(8); host.up = &input;
        device->properties["idVendor"] = 0x1532; descriptor(8);
        assert(hub.reads == 6 && hub.writes == 1);
        device->detach(&port);
        device->release();
    }
    bothSockets();
}
