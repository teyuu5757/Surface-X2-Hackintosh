// SPDX-License-Identifier: MIT
// Surface 2076 only. IOPMPowerSource publication adapted from the MIT
// X1EBattery.h in native-display. No GLINK and no charge limits. The fan is the
// SAM's: it is told the performance profile and asked how fast the fan turns
// (Fan in Sam.h).
#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOMessage.h>
#include <IOKit/pwr_mgt/IOPM.h>
#include <IOKit/pwr_mgt/IOPMPowerSource.h>
#include <IOKit/pwr_mgt/RootDomain.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSSymbol.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include <sys/errno.h>
#include <sys/sysctl.h>
#include "Sam.h"
#include "UartKernel.h"
#include "../Evidence.h"
#include "../Timeline.h"

// osfmk/kern/clock.c: what settimeofday() ends in. Not in a list of exports, but the kernel is ours.
extern "C" void clock_set_calendar_microtime(clock_sec_t, clock_usec_t);

#if M5_PORT != 3
#error "M6.1 requires the physical URS0 desktop"
#endif

namespace {
using Port = sam::Uart<sam::Registers<>>;
using Transport = sam::Link<Port>;

// debug.surface_fan. Reading gives the fan's speed as it was last asked for, in turns a minute. Root may write: 1 quiet, 2 balanced, 3 better,
// 4 best performance, 5 a test, in which the fan is to turn at 3000 at least for twenty seconds. The SAM's thread does it at its next round.
unsigned fanSpeed, fanWanted;
int fanSwitch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    const int now = int(__atomic_load_n(&fanSpeed, __ATOMIC_RELAXED));
    int wanted = 0, err = SYSCTL_OUT(req, &now, sizeof(now));
    if (err || !req->newptr) return err;
    if ((err = SYSCTL_IN(req, &wanted, sizeof(wanted)))) return err;
    if (wanted < 1 || wanted > 5) return EINVAL;
    __atomic_store_n(&fanWanted, unsigned(wanted), __ATOMIC_RELAXED);
    return 0;
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_fan, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, fanSwitch, "I", "Surface fan speed and profile");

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
    static IOReturn ending(void *self, void *, UInt32 message, IOService *, void *, vm_size_t);
    void run();
    bool rest(unsigned ms);             // true: the machine is about to be switched off
    IOLock *lock;
    bool leaving, over;
    surface6::PlatformClient platform{};
    surface6::Evidence evidence{};
    AppleSmartBattery *battery;
};
OSDefineMetaClassAndStructors(SurfaceSAM, IOService)


bool SurfaceSAM::start(IOService *provider)
{
    if (!surface6::Evidence::wanted() || !IOService::start(provider)) return false;
    lock = IOLockAlloc();
    if (!lock) return false;
    evidence.read();
    setProperty("SurfaceACPIFlags", evidence.acpi, 32);
    if (!surface6::launch<SurfaceSAM, &SurfaceSAM::monitor>(this)) return false;
    sysctl_register_oid(&sysctl__debug_surface_fan);
    if (getPMRootDomain()) (void)registerPrioritySleepWakeInterest(&SurfaceSAM::ending, this, nullptr);
    registerService();
    return true;
}

// 27.3-0.1.7. The SAM keeps the machine's supply on and starts the power management chip again as long as it takes the system for running: after
// each shutdown the chip was off and had a signal to start at once (its own record, journals of 27.3-0.1.4 and 0.1.5). A restart is not told.
IOReturn SurfaceSAM::ending(void *self, void *, UInt32 message, IOService *, void *, vm_size_t)
{
    if (message != kIOMessageSystemWillPowerOff) return kIOReturnSuccess;
    auto *d = static_cast<SurfaceSAM *>(self);
    IOLockLock(d->lock);
    d->leaving = true;
    IOLockWakeup(d->lock, &d->leaving, false);
    IOLockUnlock(d->lock);
    // A round of questions that is under way ends first; without any answers it takes about two seconds.
    for (unsigned i = 0; i < 4000 && !__atomic_load_n(&d->over, __ATOMIC_ACQUIRE); ++i) IOSleep(1);
    return kIOReturnSuccess;
}

bool SurfaceSAM::rest(unsigned ms)
{
    IOLockLock(lock);
    if (!leaving) {
        AbsoluteTime until;
        clock_interval_to_deadline(ms, kMillisecondScale, &until);
        IOLockSleepDeadline(lock, &leaving, until, THREAD_UNINT);
    }
    const bool now = leaving;
    IOLockUnlock(lock);
    return now;
}

void SurfaceSAM::monitor()
{
    run();
    __atomic_store_n(&over, true, __ATOMIC_RELEASE);
}

void SurfaceSAM::run()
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
    bool told = false, leave = false;
    const bool opened = port.open(acpi);
    sam::Thermal thermal{};
    sam::Fan fan{};
    sam::Calendar calendar{};
    auto seconds = [] {
        clock_sec_t s;
        clock_usec_t us;
        clock_get_calendar_microtime(&s, &us);
        return uint64_t(s);
    };
    // Also every five minutes: once the network has given the time, the two numbers show how well the SAM keeps it.
    auto tellTime = [&] {
        log.line("Surface M61 clock state=%u why=%u sam=%u calendar=%u up=%u\n", calendar.state, calendar.error, calendar.sam,
                 unsigned(seconds()), surface6::uptimeMs() / 1000);
    };
    auto tellFan = [&] {
        log.line("Surface M61 fan n=%u at=%u rpm=%u why=%u reported=%u given=%u orders=%x least=%u\n",
                 fan.readings, surface6::uptimeMs(), fan.rpm, fan.error, fan.reported, fan.given, fan.failed, fan.least);
    };
    if (opened) {
        for (unsigned round = 0; !leave; ++round) {
            if (!version) {
                sam::Reply response{};
                error = link.query(sam::Version, response);
                if (!error) {
                    version = sam::le32(response.bytes);
                    if (!version || version == UINT32_MAX) { version = 0; error = sam::BadVersion; }
                }
            }
            if (version && !told) {
                told = true;
                log.line("Surface M61 samstate awake=%x\n", sam::notify(link, sam::Awake, sam::ScreenOn));
            }
            if (version && !calendar.state) {
                if (calendar.start(link, seconds(), surface6::uptimeMs() / 1000)) clock_set_calendar_microtime(calendar.sam, 500000);
                tellTime();
            }
            if (version && !fan.begun) {
                fan.begin(link);
                tellFan();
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
                leave = rest(failures < 3 ? 2000 : 10000);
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
            const unsigned order = __atomic_exchange_n(&fanWanted, 0u, __ATOMIC_RELAXED);
            if (order == 5) fan.test(link, surface6::uptimeMs());
            else if (order && fan.set(link, order)) fan.ask(link);
            const bool was = fan.least != 0, testing = fan.testing(link, surface6::uptimeMs());
            if (fan.read(link) || order || was || samples % 10 == 1) tellFan();
            __atomic_store_n(&fanSpeed, fan.error ? 0 : fan.rpm, __ATOMIC_RELAXED);
            if (fan.error) removeProperty("FanSpeedRPM");
            else setProperty("FanSpeedRPM", fan.rpm, 32);
            setProperty("FanProfile", fan.given ? fan.given : fan.reported, 32);
            if (samples % 100 == 0) {
                (void)calendar.ask(link);
                tellTime();
            }
            leave = rest(testing ? 1000 : 3000);
        }
        fan.end(link);
        // Also when nothing has answered before: this is the last chance.
        if (leave || rest(0)) IOLog("Surface SAM told of the end: %x\n", sam::notify(link, sam::ScreenOff, sam::Asleep));
    }
    port.release();
    regs.unmap();
    for (unsigned replay = 0; replay < 8 && !leave; ++replay) {
        diagnostic(log, acpi, serial, link, error, version);
        leave = rest(30000);
    }
}

extern "C" kern_return_t surface_sam_start(kmod_info_t *, void *)
{
    IOLog("Surface M61 loaded\n");
    return KERN_SUCCESS;
}
extern "C" kern_return_t surface_sam_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
