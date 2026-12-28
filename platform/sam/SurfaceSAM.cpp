// SPDX-License-Identifier: MIT
// Surface 2076 only. IOPMPowerSource publication adapted from the MIT
// X1EBattery.h in native-display. No GLINK, charge limits or fan control.
#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#include <IOKit/pwr_mgt/IOPM.h>
#include <IOKit/pwr_mgt/IOPMPowerSource.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSSymbol.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include "Sam.h"
#include "UartKernel.h"
#include "../Evidence.h"
#include "../Timeline.h"

#if M5_PORT != 3
#error "M6.1 requires the physical URS0 desktop"
#endif

namespace {
using Port = sam::Uart<sam::Registers<>>;
using Transport = sam::Link<Port>;

void logSerial(const surface6::PlatformClient &log, unsigned acpi, const M61Serial &v)
{
    log.line("Surface M61 uart raw=%u subr=%u effective=%u source=%u proof=%x reject=%x "
                 "flags=%x parity=%u lines=%x rxsize=%u txsize=%u rev=%u type=%u general=%x index=%u\n",
                 v.raw, v.subr, M61_ALLOWED(acpi) ? M61_RATE : 0, M61Source(&v), v.proof, v.reject,
                 v.format & 65535, (v.format >> 16) & 255, v.format >> 24, v.fifo & 65535, v.fifo >> 16,
                 v.meta & 255, v.meta >> 24, (v.meta >> 16) & 255, (v.meta >> 8) & 255);
}

void diagnostic(const surface6::PlatformClient &log, unsigned acpi, const M61Serial &serial,
                const Transport &link, unsigned error, unsigned version)
{
    logSerial(log, acpi, serial);
    const auto &s = link.port.s;
    const auto &c = link.counts;
    log.line("Surface M61 probe acpi=%x stage=%u wrap=%x fw=%x busy=%x pins=%x txfifo=%u rxfifo=%u div=%u cfg=%x dfs=%x\n",
          acpi, unsigned(s.stage), s.wrapper, s.revision, s.before, s.mux, s.tx, s.rx,
          s.divider, s.cfg, s.dfs);
    log.line("Surface M61 link version=%x error=%u cid=%u len=%u tx=%u rx=%u ack=%u nak=%u hcrc=%u pcrc=%u other=%u mismatch=%u timeout=%u retry=%u size=%u txerr=%x rxerr=%x\n",
          version, error, link.lastQuery, link.lastSize, c.tx, c.rx, c.ack, c.nak,
          c.badHeader, c.badPayload, c.other, c.mismatch, c.timeout, c.retries,
          c.shortReply, s.txErrors, s.rxErrors);
}
} // namespace

class AppleSmartBattery : public IOPMPowerSource {
    OSDeclareDefaultStructors(AppleSmartBattery)
public:
    IOReturn setProperties(OSObject *) override { return kIOReturnUnsupported; }

    void flag(const char *name, bool value)
    {
        const OSSymbol *key = OSSymbol::withCString(name);
        if (key) setPSProperty(key, value ? kOSBooleanTrue : kOSBooleanFalse);
        OSSafeReleaseNULL(key);
    }

    void forget(const char *name)
    {
        if (properties && properties->getObject(name)) {
            properties->removeObject(name);
            settingsChangedSinceUpdate = true;
        }
        removeProperty(name);
    }

    void unavailable()
    {
        // Never substitute zero capacity for a stale sample.
        setBatteryInstalled(false);
        setIsCharging(false);
        setTimeRemaining(65535);
        setAtCriticalLevel(false);
        setAtWarnLevel(false);
        const char *keys[] = {"ExternalConnected", "ExternalChargeCapable", "AppleRawExternalConnected",
                              "CurrentCapacity", "MaxCapacity", "FullyCharged", "Voltage",
                              "Amperage", "CycleCount"};
        for (auto *key : keys) forget(key);
        updateStatus();
    }

    void publish(const sam::Pack &pack, const sam::Sample &v, const x1e_batt_policy::Estimate &t)
    {
        setBatteryInstalled(true);
        setExternalConnected(v.external);
        setExternalChargeCapable(v.external);
        setIsCharging((v.state & 2) != 0);
        setAtCriticalLevel(v.state & 4);
        setAtWarnLevel((v.state & 4) || (!v.external && v.percent <= 10));
        setMaxCapacity(100);
        setCurrentCapacity(v.percent);
        if (v.mv && v.mv != UINT32_MAX) setVoltage(v.mv);
        else forget("Voltage");
        if (v.current.valid) setAmperage(v.current.milliamps);
        else forget("Amperage");
        if (pack.cycles != UINT32_MAX) setCycleCount(pack.cycles);
        else forget("CycleCount");
        flag("FullyCharged", v.external && !(v.state & 3) && v.remaining == pack.full);
        flag("AppleRawExternalConnected", v.external);
        setTimeRemaining(x1e_batt_policy::secondsToMinutes(v.external ? t.ttfSec : t.tteSec));
        updateStatus();
    }
};
OSDefineMetaClassAndStructors(AppleSmartBattery, IOPMPowerSource)

class SurfaceSAM : public IOService {
    OSDeclareDefaultStructors(SurfaceSAM)
public:
    bool start(IOService *provider) override;
    void monitor();
private:
    surface6::PlatformClient platform{};
    surface6::Evidence evidence{};
    AppleSmartBattery *battery;
};
OSDefineMetaClassAndStructors(SurfaceSAM, IOService)


bool SurfaceSAM::start(IOService *provider)
{
    if (!surface6::Evidence::wanted() || !IOService::start(provider)) return false;
    evidence.read();
    setProperty("SurfaceACPIFlags", evidence.acpi, 32);
    if (!surface6::launch<SurfaceSAM, &SurfaceSAM::monitor>(this)) return false;
    registerService();
    return true;
}

void SurfaceSAM::monitor()
{
    // rc31: the battery and the temperatures alone. Bluetooth, touch, Wi-Fi's survey
    // and the journal have drivers of their own, and none waits for this one.
    surface6::milestone("SurfaceAtSAM");
    // Without the platform's driver there is no clock for the engine.
    if (!platform.find(5)) evidence.acpi = 0;
    auto &log = platform;
    const unsigned acpi = evidence.acpi;
    const auto &serial = evidence.serial;
    logSerial(log, acpi, serial);
    sam::Registers<> regs{};
    regs.platform = &platform;
    Port port(regs);
    Transport link(port);
    sam::Pack pack{};
    x1e_batt_policy::TimeState times{};
    unsigned version = 0, samples = 0, changes = 0, failures = 0, history = 0;
    bool lastAC = false;
    unsigned lastState = 0, lastPercent = 0;
    sam::Error error = sam::Ok;
    const bool opened = port.open(acpi);
    sam::Thermal thermal{};
    if (opened) {
        for (unsigned round = 0; ; ++round) {
            if (!version) {
                sam::Reply response{};
                error = link.query(sam::Version, response);
                if (!error) {
                    version = sam::le32(response.bytes);
                    if (!version || version == UINT32_MAX) { version = 0; error = sam::BadVersion; }
                }
            }
            sam::Sample v{};
            if (version) error = sam::sample(link, pack, v, round % 20 == 0);
            if (error) {
                ++failures;
                pack.valid = false;
                times = {};
                if (failures == 3) {
                    if (battery) battery->unavailable();
                    for (unsigned i = 1; i <= 16; ++i) {
                        char key[32];
                        snprintf(key, sizeof(key), "SAMTemperature%uDeciC", i);
                        removeProperty(key);
                    }
                    thermal.cursor = thermal.mask = thermal.valid = 0;
                }
                if (failures <= 3 || failures % 10 == 0) diagnostic(log, acpi, serial, link, error, version);
                if (!samples && failures >= 6) break;
                IOSleep(failures < 3 ? 2000 : 10000);
                continue;
            }
            const bool edge = samples && lastAC != v.external;
            const bool tell = samples < 3 || failures || edge || v.state != lastState ||
                             v.percent != lastPercent || samples % 5 == 0;
            // For the clocks (Shared.h). The sign of the current says which way it flows.
            if (auto *s = log.shared()) {
                const int ma = v.current.valid ? v.current.milliamps : 0;
                s->power(v.external, v.percent, ma < 0 ? unsigned(uint64_t(-int64_t(ma)) * v.mv / 1000) : 0, surface6::uptimeMs());
            }
            if (edge) ++changes;
            if (!samples || edge) history = ((history << 1) | unsigned(v.external)) & 7;
            ++samples;
            const uint64_t now = regs.us();
            times.observe(v.current.valid ? v.current.milliamps : 0, now, now + 10000000, edge);
            auto estimate = x1e_batt_policy::computeEstimate(
                {v.external, bool(v.state & 2), v.remaining == pack.full && !(v.state & 3),
                 v.remaining, pack.full, pack.unit, v.mv}, times);
            if (!battery) {
                auto *b = OSTypeAlloc(AppleSmartBattery);
                if (b && b->init() && b->attach(this)) {
                    battery = b;
                    b->registerService();
                    IOLog("Surface battery ready at %u ms\n", surface6::uptimeMs());
                } else if (b) b->release();
            }
            if (battery) {
                battery->publish(pack, v, estimate);
                surface6::milestone("SurfaceAtBattery");
            }
            if (samples <= 2 || edge || failures || samples % 10 == 0)
                diagnostic(log, acpi, serial, link, 0, version);
            if (tell) {
                log.line("Surface M61 power n=%u ac=%u state=%u pct=%u rem=%u full=%u unit=%u rate=%u mv=%u validma=%u ma=%d changes=%u history=%u published=%u\n",
                      samples, unsigned(v.external), v.state, v.percent, v.remaining,
                      pack.full, pack.unit, v.rate, v.mv, unsigned(v.current.valid),
                      v.current.milliamps, changes, history, unsigned(battery != nullptr));
            }
            // Serialize optional requests on the same wire, outside the
            // two adapter reads and after the battery sample is durable.
            if (thermal.cursor || failures >= 3 || samples == 1 || !(samples % (thermal.errors ? 20 : 10))) {
                thermal.poll(link, [&](unsigned id, unsigned raw, int dc, unsigned err) {
                    log.line("Surface M61 temp scan=%u mask=%x channel=%u raw=%u decic=%d error=%u\n",
                                 thermal.scans, thermal.mask, id, raw, dc, err);
                    if (!id) {
                        for (unsigned i = 1; i <= 16; ++i) {
                            if (raw & (1u << (i - 1))) continue;
                            char key[32];
                            snprintf(key, sizeof(key), "SAMTemperature%uDeciC", i);
                            removeProperty(key);
                        }
                    } else {
                        char key[32];
                        snprintf(key, sizeof(key), "SAMTemperature%uDeciC", id);
                        if (err) removeProperty(key);
                        else setProperty(key, uint32_t(dc), 32);
                    }
                });
            }
            lastAC = v.external; lastState = v.state; lastPercent = v.percent;
            failures = 0;
            IOSleep(3000);
        }
    }
    port.release();
    regs.unmap();
    for (unsigned replay = 0; replay < 8; ++replay) {
        diagnostic(log, acpi, serial, link, error, version);
        IOSleep(30000);
    }
}

extern "C" kern_return_t surface_sam_start(kmod_info_t *, void *)
{
    IOLog("Surface M61 loaded\n");
    return KERN_SUCCESS;
}
extern "C" kern_return_t surface_sam_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
