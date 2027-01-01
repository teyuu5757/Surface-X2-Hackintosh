// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// rc31, Surface 2076 only. The Bluetooth controller behind QUP1's SE6, a driver
// of its own: until rc30 it was a part of the SAM's, and started after Wi-Fi's
// survey and before touch. It shares nothing with touch but clock votes, and
// those are the platform's (platform/ClockVotes.h).
#include <IOKit/IOLib.h>
#include <IOKit/IOMessage.h>
#include <IOKit/IOService.h>
#include <IOKit/pwr_mgt/RootDomain.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include "../../platform/Evidence.h"
#include "../../platform/Timeline.h"
#include "../../platform/Window.h"
#include "../../platform/sam/UartKernel.h"
#include "BluetoothDriver.h"

#if M5_PORT != 3
#error "The tablet's drivers require the physical URS0 desktop"
#endif

class SurfaceBluetooth : public IOService {
    OSDeclareDefaultStructors(SurfaceBluetooth)
public:
    bool start(IOService *provider) override;
    void run();
private:
    bool identify();
    static IOReturn ending(void *self, void *, UInt32 message, IOService *, void *, vm_size_t);
    surface6::PlatformClient platform{};
    surface6::Evidence evidence{};
    surface6::BluetoothDriver<sam::Registers<true>> bluetooth{};
};
OSDefineMetaClassAndStructors(SurfaceBluetooth, IOService)

bool SurfaceBluetooth::start(IOService *provider)
{
    if (!surface6::Evidence::wanted() || !IOService::start(provider)) return false;
    surface6::btservice::install();
    if (!surface6::launch<SurfaceBluetooth, &SurfaceBluetooth::run>(this)) return false;
    registerService();
    return true;
}

// The controller has to be on already, and to answer as the one this driver is
// for. No writes to its enable pin or to regulators: one that is off stays off.
__attribute__((noinline)) bool SurfaceBluetooth::identify()
{
    auto &log = platform;
    surface6::Window pins;
    const bool on = M6Has(evidence.board, M6_RADIO) && pins.open(0xf174000, 4096) && surface6::pinLevel(pins, 0) == 1;
    pins.close();
    auto &port = bluetooth.port;
    surface6::LocalVersion version{};
    surface6::QcaVersion qca{};
    auto &speed = bluetooth.speed;
    if (on && port.open(evidence.board)) {
        // No answer at 115200: a start before this one may have left it at the high speed.
        bool seen = qca.probe(port);
        if (seen) speed.now = speed.found = speed.slow;
        else if (speed.search(port)) seen = qca.probe(port);
        if (seen) {
            version.probe(port);
            version.capabilities(port);
        }
    }
    const auto &s = port.s;
    log.line("Surface M61 qca ver=%u bidresult=%u rom=%x patch=%x bid=%x\n",
                 qca.ver,qca.id,qca.rom,qca.patch,qca.bid);
    log.line("Surface M61 edl event=%x length=%u code=%x subcode=%x why=%u credit=%u frames=%u ibs=%u\n",
                 qca.event,qca.len,qca.code,qca.subcode,qca.why,unsigned(qca.credit),qca.frames,qca.ibs);
    log.line("Surface M61 hci features=%u le=%u buffers=%u mtu=%u packets=%u\n",
                 version.features,version.le,version.buffers,version.mtu,version.packets);
    log.line("Surface M61 bt stage=%u wrap=%x fw=%x busy=%x pins=%x div=%u cfg=%x dfs=%x "
                 "tx=%u rx=%u result=%u hci=%u status=%u txerr=%x rxerr=%x\n",
                 unsigned(s.stage),s.wrapper,s.revision,s.before,s.mux,s.divider,s.cfg,s.dfs,
                 version.tx,version.rx,version.result,version.version,version.status,s.txErrors,s.rxErrors);
    auto &scan = bluetooth.check;
    bool ready = surface6::Bluetooth::eligible(qca,version) && scan.prepare(port);
    log.line("Surface M61 receive identity=%u step=%u result=%u adverts=%u stopped=%u reset=%u\n",
                 scan.address,scan.step,scan.result,scan.advertisements,scan.stopped,scan.reset);
    // Last, for a reset is part of it. A controller that stays at 115200 is as good as before.
    if (ready) { (void)speed.raise(port); ready = speed.settle(port); }
    if (ready) surface6::btservice::set(surface6::btservice::revision, qca.patch);
    return ready;
}

// The system ends, and the controller stays powered. What starts next, Windows or this driver, expects it at 115200.
IOReturn SurfaceBluetooth::ending(void *self, void *, UInt32 message, IOService *, void *, vm_size_t)
{
    if (message != kIOMessageSystemWillPowerOff && message != kIOMessageSystemWillRestart) return kIOReturnSuccess;
    auto &b = static_cast<SurfaceBluetooth *>(self)->bluetooth;
    __atomic_store_n(&b.leaving, 1u, __ATOMIC_RELEASE);
    b.wake.kick();
    for (unsigned i = 0; i < 1500 && !b.read(b.left); ++i) IOSleep(1);
    return kIOReturnSuccess;
}

void SurfaceBluetooth::run()
{
    // Without the platform's driver there is no clock for the engine.
    if (platform.find(5)) evidence.read();
    bluetooth.regs.platform = bluetooth.log = &platform;
    bluetooth.shared = platform.shared();
    if (identify()) {
        if (getPMRootDomain()) (void)registerPrioritySleepWakeInterest(&SurfaceBluetooth::ending, this, nullptr);
        bluetooth.run(this);
    }
    bluetooth.close();
    bluetooth.report();
}

extern "C" kern_return_t surface_bluetooth_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
extern "C" kern_return_t surface_bluetooth_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
