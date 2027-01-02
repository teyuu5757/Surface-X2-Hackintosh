// SPDX-License-Identifier: MIT
// Surface 2076 only. IOPMPowerSource publication adapted from the MIT
// X1EBattery.h in native-display. No GLINK. The charge limit: drivers/battery/ChargeLimit.h. The fan is the
// SAM's: it is told the performance profile and asked how fast the fan turns
// (Fan in Sam.h). How often is asked and what the system is told: drivers/battery/Charge.h.
#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOMessage.h>
#include <IOKit/IOUserClient.h>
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
#include "Cover.h"
#include "UartKernel.h"
#include "../../drivers/battery/Charge.h"
#include "../../drivers/battery/SleepLook.h"
#include "../../drivers/battery/SurfaceSMC.h"
#include "../../drivers/cover/CoverDevice.h"
#include "../DataNote.h"
#include "../EndNow.h"
#include "../PaceSwitch.h"
#include "../SleepHold.h"
#include "../Evidence.h"
#include "../Timeline.h"
#include "../Version.h"

// osfmk/kern/clock.c: what settimeofday() ends in. Not in a list of exports, but the kernel is ours.
extern "C" void clock_set_calendar_microtime(clock_sec_t, clock_usec_t);
// Of the kernel's sleep (osfmk/arm64/x1e_s2idle.c): set by the buttons' driver. Without it nothing could wake the machine.
extern "C" int (*volatile x1e_sleep_woken_fn)(void);

#if M5_PORT != 3
#error "M6.1 requires the physical URS0 desktop"
#endif

namespace {
using Port = sam::Uart<sam::Registers<>>;
using Transport = sam::Link<Port>;

// debug.surface_fan. Reading gives the fan's speed as it was last asked for, in turns a minute. Root may write: 1 quiet, 2 balanced, 3 better,
// 4 best performance. The SAM's thread passes it on at its next round. When and how fast the fan turns stays the SAM's to decide.
unsigned fanSpeed, fanWanted;
int fanSwitch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    const int now = int(__atomic_load_n(&fanSpeed, __ATOMIC_RELAXED));
    int wanted = 0, err = SYSCTL_OUT(req, &now, sizeof(now));
    if (err || !req->newptr) return err;
    if ((err = SYSCTL_IN(req, &wanted, sizeof(wanted)))) return err;
    if (wanted < 1 || wanted > 4) return EINVAL;
    __atomic_store_n(&fanWanted, unsigned(wanted), __ATOMIC_RELAXED);
    return 0;
}

// debug.surface_lowest. At how many percent on the battery the machine is switched off, 0: never. Root may write, for this start.
unsigned lowest = charge::Last::percent;
int lowestSwitch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    const int now = int(__atomic_load_n(&lowest, __ATOMIC_RELAXED));
    int wanted = 0, err = SYSCTL_OUT(req, &now, sizeof(now));
    if (err || !req->newptr) return err;
    if ((err = SYSCTL_IN(req, &wanted, sizeof(wanted)))) return err;
    if (wanted < 0 || wanted > 100) return EINVAL;
    __atomic_store_n(&lowest, unsigned(wanted), __ATOMIC_RELAXED);
    return 0;
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_lowest, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, lowestSwitch, "I", "Percent at which the Surface switches itself off");
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_fan, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, fanSwitch, "I", "Surface fan speed and profile");

// For trials of the battery's look in a sleep (drivers/battery/SleepLook.h), for this start. debug.surface_nap_every: the seconds between two looks, 5 to 3600. debug.surface_nap_limit: at how many percent, without
// a charger, the machine is woken and switched off, 0: never. debug.surface_nap says what the looks have found.
unsigned napEvery = charge::SleepLook::every, napLimit = charge::SleepLook::percent;
int napSwitch(struct sysctl_oid *, void *arg, int most, struct sysctl_req *req)
{
    auto *const which = static_cast<unsigned *>(arg);
    const int now = int(__atomic_load_n(which, __ATOMIC_RELAXED)), least = which == &napEvery ? 5 : 0;
    int wanted = 0, err = SYSCTL_OUT(req, &now, sizeof(now));
    if (err || !req->newptr) return err;
    if ((err = SYSCTL_IN(req, &wanted, sizeof(wanted)))) return err;
    if (wanted < least || wanted > most) return EINVAL;
    __atomic_store_n(which, unsigned(wanted), __ATOMIC_RELAXED);
    return 0;
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_nap_every, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, &napEvery, 3600, napSwitch, "I", "Surface: seconds between two looks at the battery in a sleep");
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_nap_limit, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, &napLimit, 100, napSwitch, "I", "Surface: percent at which a sleeping machine is woken and switched off");

// debug.surface_charge. 1, as after every start since 27.3-1.1.13: the limit that is set in macOS is passed on to the SAM, which may keep it over a restart. Root may write 0: it is only
// looked at. What reading gives: what macOS wants, and what the SAM says (ChargeLimit.h). Switching it off takes nothing back; that is done where the limit was set.
charge::Limit chargeLimit{};
unsigned chargeKept;                // what the SAM said first on this machine is on the disk
int chargeSwitch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    if (req->newptr) {
        char word[4]{};
        if (!req->newlen || req->newlen >= sizeof(word)) return EINVAL;
        if (const int err = SYSCTL_IN(req, word, req->newlen)) return err;
        if ((word[0] != '0' && word[0] != '1') || word[1]) return EINVAL;
        __atomic_store_n(&charge::may, unsigned(word[0] - '0'), __ATOMIC_RELEASE);
    }
    const auto w = charge::desk.question().wish;
    const auto &c = chargeLimit;
    char text[224];
    const int n = snprintf(text, sizeof(text), "v=1 may=%u kept=%u asked=%u wish=%u flags=%x state=%u ways=%x way=%u before=%u percent=%u limit=%u sent=%u off=%u error=%u status=%u calls=%u",
                           __atomic_load_n(&charge::may, __ATOMIC_RELAXED), __atomic_load_n(&chargeKept, __ATOMIC_RELAXED), unsigned(w.any), w.percent, w.flags, c.state, c.ways, c.way, c.before,
                           c.percent, c.now(), c.sent, unsigned(c.off), c.error, c.status, __atomic_load_n(&charge::desk.calls, __ATOMIC_RELAXED));
    return SYSCTL_OUT(req, text, size_t(n) + 1);
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_charge, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, chargeSwitch, "A", "Surface: the charge limit, and whether the SAM is told of it (0, 1)");

// What the SAM said first is written once and for all starts, before anything is ever sent to it: /private/var/log/surface-charge-found.txt, the ways, the way, the one before and the
// percent, in six hexadecimal digits. A thread of its own, for the SAM's has not the stack for it.
char chargeFound[surface6::DataNote::size + 1];
void keepCharge(void *, wait_result_t)
{
    static constexpr char file[] = "surface-charge-found.txt";
    // powerd asks some seven seconds after the start, and nothing is sent before this is done.
    for (unsigned ms; (ms = surface6::uptimeMs()) < 600000; IOSleep(ms < 60000 ? 250 : 5000)) {
        char word[surface6::DataNote::size + 1];
        int err = surface6::DataNote::read(file, word);
        if (err == ENOENT && !(err = surface6::DataNote::write(file, chargeFound))) err = surface6::DataNote::read(file, word);
        if (err) continue;
        __atomic_store_n(&chargeKept, 1, __ATOMIC_RELEASE);
        break;
    }
    (void)thread_terminate(current_thread());
}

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

// What the system's programs read of a battery, apart from the state of charge: the names and the units are those of a Mac of today (its
// registry, macOS 27.2), and the two objects below it are found by their class. Only what the SAM says is in here. Its serial number is not:
// powerd wants one to keep the history of a battery, so it gets the number that was made of it (Link::mark).
struct PackFacts {
    unsigned design, full, remaining;   // mAh; 0: not known
    unsigned mark;
    int temperature;                    // hundredths of a degree, 0: not known

    static void number(OSDictionary *d, const char *key, long long value)
    {
        OSNumber *n = OSNumber::withNumber((unsigned long long)value, 32);
        if (n) d->setObject(key, n);
        OSSafeReleaseNULL(n);
    }
    __attribute__((noinline)) OSDictionary *data(const sam::Pack &pack, const sam::Sample &v, bool charged) const
    {
        OSDictionary *d = OSDictionary::withCapacity(16);
        if (!d) return nullptr;
        char text[20];
        snprintf(text, sizeof(text), "SURFACEX2E%08X", mark);       // 18 characters, as on a Mac
        OSString *serial = OSString::withCString(text);
        if (serial) d->setObject("Serial", serial);
        OSSafeReleaseNULL(serial);
        number(d, "CurrentCapacity", v.percent);
        number(d, "MaxCapacity", 100);
        number(d, "FullyCharged", charged);
        if (design) number(d, "DesignCapacity", design);
        if (full) {
            number(d, "AppleRawMaxCapacity", full);
            number(d, "NominalChargeCapacity", full);
            number(d, "FullChargeCapacity", full);
            number(d, "AppleRawCurrentCapacity", remaining);
            number(d, "RemainingCapacity", remaining);
        }
        if (pack.cycles != UINT32_MAX) number(d, "CycleCount", pack.cycles);
        if (v.mv && v.mv != UINT32_MAX) number(d, "Voltage", v.mv);
        if (v.current.valid) {
            number(d, "Amperage", v.current.milliamps);
            number(d, "InstantAmperage", v.current.milliamps);
        }
        if (temperature) number(d, "Temperature", temperature);
        return d;
    }
};

class AppleSmartBatteryPack : public IOService {
    OSDeclareDefaultStructors(AppleSmartBatteryPack)
};
OSDefineMetaClassAndStructors(AppleSmartBatteryPack, IOService)

class AppleSmartBatteryBank : public IOService {
    OSDeclareDefaultStructors(AppleSmartBatteryBank)
};
OSDefineMetaClassAndStructors(AppleSmartBatteryBank, IOService)

class AppleSmartBattery : public IOPMPowerSource {
    OSDeclareDefaultStructors(AppleSmartBattery)
public:
    IOReturn setProperties(OSObject *) override { return kIOReturnUnsupported; }

    void put(const char *name, const OSObject *value)
    {
        const OSSymbol *key = OSSymbol::withCString(name);
        if (key && value) setPSProperty(key, const_cast<OSObject *>(value));
        OSSafeReleaseNULL(key);
    }
    void flag(const char *name, bool value) { put(name, value ? kOSBooleanTrue : kOSBooleanFalse); }
    void number(const char *name, long long value)
    {
        OSNumber *n = OSNumber::withNumber((unsigned long long)value, 32);
        put(name, n);
        OSSafeReleaseNULL(n);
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
                              "Amperage", "InstantAmperage", "CycleCount", "AvgTimeToEmpty", "AvgTimeToFull", "Temperature",
                              "DesignCapacity", "AppleRawMaxCapacity", "NominalChargeCapacity", "AppleRawCurrentCapacity",
                              "BatteryData", "ChargerData", "FullEnergyMilliwattHours"};
        for (auto *key : keys) forget(key);
        if (part) part->removeProperty("BatteryData");
        if (bank) bank->removeProperty("BatteryData");
        updateStatus();
    }

    // The part of upstream's X1EBattery.h (MIT) that a pack of number 0 and a bank below it are looked for.
    template<class Part> static void below(Part *&part, IOService *above)
    {
        if (part) return;
        auto *p = OSTypeAlloc(Part);
        if (!p) return;
        if (!p->init()) { p->release(); return; }
        p->setProperty("ID", 0ULL, 32);
        p->setProperty("FeatureFlags", 1024ULL, 32);
        if (!p->attach(above)) { p->release(); return; }
        part = p;
    }

    __attribute__((noinline)) void publishPack(const sam::Pack &pack, const sam::Sample &v, const PackFacts &facts, bool charging, bool charged, bool held)
    {
        const bool first = !part;
        below(part, this);
        if (part) below(bank, part);
        OSDictionary *data = facts.data(pack, v, charged);
        if (data) {
            put("BatteryData", data);
            if (part) part->setProperty("BatteryData", data);
            if (bank) bank->setProperty("BatteryData", data);
            data->release();
        }
        if (first && part) part->registerService();
        if (first && bank) bank->registerService();
        if (facts.design) number("DesignCapacity", facts.design);
        if (facts.full) {
            number("AppleRawMaxCapacity", facts.full);
            number("NominalChargeCapacity", facts.full);
            number("AppleRawCurrentCapacity", facts.remaining);
        }
        if (facts.temperature) number("Temperature", facts.temperature);
        else forget("Temperature");
        // Why it is not charged: because of the limit (bit 24, by which powerd knows that; seen by onepluspad-2pro-macos on a MacBook Pro), or 0, no reason known. What a
        // Mac has for ChargerInhibitReason then is not known here.
        OSDictionary *charger = OSDictionary::withCapacity(4);
        if (charger) {
            PackFacts::number(charger, "NotChargingReason", held ? 1u << 24 : 0);
            PackFacts::number(charger, "ChargerInhibitReason", 0);
            PackFacts::number(charger, "IsCharging", charging);
            PackFacts::number(charger, "ChargingCurrent", charging && v.current.valid && v.current.milliamps > 0 ? v.current.milliamps : 0);
            put("ChargerData", charger);
            charger->release();
        }
    }

    __attribute__((noinline)) void publish(const sam::Pack &pack, const sam::Sample &v, const x1e_batt_policy::Estimate &t, const charge::View &view, const PackFacts &facts, bool held)
    {
        const unsigned toEmpty = x1e_batt_policy::secondsToMinutes(v.external ? x1e_batt_policy::kUnknownTime : t.tteSec);
        const unsigned toFull = x1e_batt_policy::secondsToMinutes(v.external ? t.ttfSec : x1e_batt_policy::kUnknownTime);
        setBatteryInstalled(true);
        setExternalConnected(v.external);
        setExternalChargeCapable(v.external);
        setIsCharging(view.charging);
        setAtCriticalLevel(v.state & 4);
        setAtWarnLevel((v.state & 4) || (!v.external && v.percent <= 10));
        setMaxCapacity(100);
        setCurrentCapacity(v.percent);
        if (v.mv && v.mv != UINT32_MAX) setVoltage(v.mv);
        else forget("Voltage");
        if (v.current.valid) {
            setAmperage(v.current.milliamps);
            number("InstantAmperage", v.current.milliamps);
        } else {
            forget("Amperage");
            forget("InstantAmperage");
        }
        if (pack.cycles != UINT32_MAX) setCycleCount(pack.cycles);
        else forget("CycleCount");
        // 27.3-1.0.12, not a Mac's: what the full pack holds, for those who want watts out of percents. Only from a pack that counts in energy.
        if (!pack.unit) number("FullEnergyMilliwattHours", pack.full);
        else forget("FullEnergyMilliwattHours");
        flag("FullyCharged", view.full);
        flag("AppleRawExternalConnected", v.external);
        setTimeRemaining(v.external ? toFull : toEmpty);
        number("AvgTimeToEmpty", toEmpty);
        number("AvgTimeToFull", toFull);
        publishPack(pack, v, facts, view.charging, view.full, held);
        updateStatus();
    }
private:
    AppleSmartBatteryPack *part;
    AppleSmartBatteryBank *bank;
};
OSDefineMetaClassAndStructors(AppleSmartBattery, IOPMPowerSource)

// Everything that the driver's thread keeps from one round to the next. It is part of the driver and not of the thread's stack, which is small.
struct Rounds {
    sam::Pack pack{};
    sam::Thermal thermal{};
    sam::SensorNames names{};
    sam::Fan fan{};
    sam::Calendar calendar{};
    x1e_batt_policy::TimeState times{};
    charge::Pace pace{};
    charge::View view{};
    charge::Notice notice{};
    charge::Last last{};
    PackFacts facts{};
    sam::Cover cover{};
    CoverHost host{};
    unsigned version = 0, samples = 0, changes = 0, failures = 0, history = 0;
    bool lastAC = false;
    unsigned lastState = 0, lastPercent = 0;
};

class SurfaceSAM : public IOService {
    OSDeclareDefaultStructors(SurfaceSAM)
public:
    bool start(IOService *provider) override;
    IOReturn setProperties(OSObject *) override;
    void monitor();
private:
    static IOReturn ending(void *self, void *, UInt32 message, IOService *, void *, vm_size_t);
    void run();
    bool sleep(unsigned ms);            // true: the machine is about to be switched off
    bool speaks() const { return kept.cover.given || kept.cover.state == sam::Cover::Settling; }        // a cover, without being asked
    bool rest(unsigned ms);             // the same, and meanwhile the cover is looked after
    static void rang(void *self) { static_cast<SurfaceSAM *>(self)->engine.wake.ring(); }
    static void heard(void *self, const sam::Event &event);
    void tellCover();
    bool watch(Transport &link, unsigned ms);
    void tellSystem(const sam::Sample &v, uint64_t us, bool edge);
    void tellCharger(const sam::Sample &v, bool edge);
    void askName(Transport &link);
    void end(const sam::Sample &v);
    void limitCharge(Transport &link);
    charge::SleepLook::Reading ask(bool whole);
    static int nap();
    void watchSleep(const sam::Sample *v);
    void fall(bool on);
    void hold();
    IOLock *lock;
    bool leaving, over;
    bool talks, asleep, held;           // the thread is in the middle of something with the SAM, or may be; the system is going to sleep; the thread stands still for it
    bool ready;                         // the battery is looked after in a sleep
    bool closing, sooner;               // the battery is empty, and the system has been asked to shut down; it cannot
    uint64_t diskHold;                  // SleepHold.h
    uint64_t seenTicks, seenUs;         // both clocks and the looks at the last round; UNWATCHED: the system has slept, and nobody has looked at the battery
    unsigned seenLooks;
    bool unwatched;
    bool diskUsed;
    unsigned proofs, naps;              // tries of the look while awake; how many sleeps have been told of
    charge::SleepLook sleeper;          // of the processor that asks while all the others stand still
    Transport *line;                    // while the SAM can be asked, and of its thread alone
    surface6::PlatformClient platform{};
    surface6::Evidence evidence{};
    AppleSmartBattery *battery;
    Rounds kept{};
public:
    int napText(char *to, size_t room) const;
    sam::SamPace engine{};              // how the serial engine is waited for
};
OSDefineMetaClassAndStructors(SurfaceSAM, IOService)

// sysctl debug.surface_sam_pace (PaceSwitch.h): 2 with the serial engine's interrupt.
static SurfaceSAM *paced;
static uint64_t counter() { uint64_t v; __asm__ volatile("isb\n mrs %0, cntpct_el0" : "=r"(v)); return v; }          // goes on in a sleep, unlike the system's time
static uint64_t frequency() { uint64_t v; __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(v)); return v; }

// The battery with two questions at the most, and without a thread's sleep (StillRegisters). WHOLE: also with a charger, for which its being there says enough otherwise. Only when the driver's thread has nothing
// under way with the SAM.
__attribute__((noinline)) charge::SleepLook::Reading SurfaceSAM::ask(bool whole)
{
    using Still = sam::Uart<sam::StillRegisters>;
    auto &main = *line;
    sam::StillRegisters regs{main.port.bus};
    Still port(regs);
    port.s = main.port.s;
    port.started = true;
    sam::Link<Still> link(port);
    link.sequence = main.sequence;              // the SAM knows each question by these, and the thread goes on behind them
    link.request = main.request;
    charge::SleepLook::Reading out{};
    out.read = !sam::glance(link, kept.pack, whole, out.external, out.percent);
    main.sequence = link.sequence;
    main.request = link.request;
    return out;
}

// Of the kernel's loop in a sleep, through the buttons' driver: 0, or why to wake.
int SurfaceSAM::nap()
{
    auto *d = paced;
    const auto answer = d->sleeper.look(counter, frequency(), __atomic_load_n(&napEvery, __ATOMIC_RELAXED), __atomic_load_n(&lowest, __ATOMIC_RELAXED) ? __atomic_load_n(&napLimit, __ATOMIC_RELAXED) : 0, [d] {
        return __atomic_load_n(&d->talks, __ATOMIC_ACQUIRE) ? charge::SleepLook::Reading{} : d->ask(false);
    });
    return answer == charge::SleepLook::Stay ? 0 : 5;           // X1E_WAKE_TIMER
}

static int napSeen(struct sysctl_oid *, void *, int, struct sysctl_req *req);
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_nap, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED, nullptr, 0, napSeen, "A", "Surface: what the looks at the battery in a sleep have found");
static int samPace(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    auto *d = __atomic_load_n(&paced, __ATOMIC_ACQUIRE);
    if (!d) return ENXIO;
    auto &p = d->engine;
    static surface6::PaceSwitch<surface6::PaceOs> keeper{{"surface-samline-" SURFACE_VERSION ".txt"}};
    return surface6::servePace(req, keeper, p.level, p.line, 2, [&](char *to, size_t room) {
        const auto get = [](const uint32_t &v) { return unsigned(__atomic_load_n(&v, __ATOMIC_RELAXED)); };
        return snprintf(to, room, "naps=%u dozes=%u spun=%u rests=%u phase=%u rang=%u rounds=%u empty=%u missed=%u code=%x", get(p.naps), get(p.dozes), get(p.spun), get(p.rests),
                        p.wake.trust.phase, get(p.wake.rang), p.wake.rounds, p.wake.empty, p.wake.trust.missed, p.wake.io.code);
    });
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_sam_pace, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, samPace, "A", "Surface: how the embedded controller's answers are waited for (0, 1, 2)");


bool SurfaceSAM::start(IOService *provider)
{
    if (!surface6::Evidence::wanted() || !IOService::start(provider)) return false;
    lock = IOLockAlloc();
    if (!lock) return false;
    talks = true;
    evidence.read();
    setProperty("SurfaceACPIFlags", evidence.acpi, 32);
    if (!surface6::launch<SurfaceSAM, &SurfaceSAM::monitor>(this)) return false;
    sysctl_register_oid(&sysctl__debug_surface_fan);
    sysctl_register_oid(&sysctl__debug_surface_lowest);
    sysctl_register_oid(&sysctl__debug_surface_charge);
    sysctl_register_oid(&sysctl__debug_surface_nap_every);
    sysctl_register_oid(&sysctl__debug_surface_nap_limit);
    __atomic_store_n(&paced, this, __ATOMIC_RELEASE);
    sysctl_register_oid(&sysctl__debug_surface_sam_pace);
    sysctl_register_oid(&sysctl__debug_surface_nap);
    SurfaceSMC::publish(this);
    if (getPMRootDomain()) (void)registerPrioritySleepWakeInterest(&SurfaceSAM::ending, this, nullptr);
    registerService();
    return true;
}

// 27.3-0.1.7. The SAM keeps the machine's supply on and starts the power management chip again as long as it takes the system for running: after
// each shutdown the chip was off and had a signal to start at once (its own record, journals of 27.3-0.1.4 and 0.1.5). A restart is not told.
IOReturn SurfaceSAM::ending(void *self, void *, UInt32 message, IOService *, void *, vm_size_t)
{
    auto *d = static_cast<SurfaceSAM *>(self);
    if (message == kIOMessageSystemWillSleep) d->fall(true);
    if (message == kIOMessageSystemWillPowerOn || message == kIOMessageSystemHasPoweredOn || message == kIOMessageSystemWillNotSleep) d->fall(false);
    if (message != kIOMessageSystemWillPowerOff) return kIOReturnSuccess;
    IOLockLock(d->lock);
    __atomic_store_n(&d->leaving, true, __ATOMIC_RELEASE);
    IOLockWakeup(d->lock, &d->leaving, false);
    IOLockUnlock(d->lock);
    d->engine.wake.kick();
    // A round of questions that is under way ends first; without any answers it takes about two seconds.
    for (unsigned i = 0; i < 4000 && !__atomic_load_n(&d->over, __ATOMIC_ACQUIRE); ++i) IOSleep(1);
    return kIOReturnSuccess;
}

// 27.3-1.1.21. Before a sleep the driver's thread finishes what it has under way with the SAM, and begins nothing until the system is awake again or does not sleep after all.
void SurfaceSAM::fall(bool on)
{
    IOLockLock(lock);
    __atomic_store_n(&asleep, on, __ATOMIC_RELEASE);
    IOLockWakeup(lock, on ? &leaving : &asleep, false);
    IOLockUnlock(lock);
    if (!on) return;
    engine.wake.kick();
    for (unsigned i = 0; i < 1000 && __atomic_load_n(&kept.version, __ATOMIC_RELAXED) && !__atomic_load_n(&held, __ATOMIC_ACQUIRE); ++i) IOSleep(1);
}

void SurfaceSAM::heard(void *self, const sam::Event &event)
{
    auto &k = static_cast<SurfaceSAM *>(self)->kept;
    k.cover.hear(event, surface6::uptimeMs(), k.host);
}

// Never what was typed: how many reports there were, and the length of the longest.
__attribute__((noinline)) void SurfaceSAM::tellCover()
{
    const auto &c = kept.cover;
    const auto &h = kept.host;
    platform.line("Surface M61 cover state=%u there=%u given=%u arrivals=%u error=%u why=%u at=%u keyid=%x keybytes=%u country=%u padid=%x padbytes=%u "
                  "keyreports=%u keylong=%u padreports=%u padlong=%u refused=%u events=%u other=%u rxerr=%x\n",
                  c.state, unsigned(c.wanted), c.given, c.arrivals, c.error, c.why, surface6::uptimeMs(), h.seen[0].product, h.seen[0].bytes,
                  h.seen[0].country, h.seen[1].product, h.seen[1].bytes, c.reports[0], c.sizes[0], c.reports[1], c.sizes[1], h.refused, line ? line->counts.events : 0,
                  line ? line->counts.other : 0, line ? line->port.s.rxErrors : 0);
}

// Without a cover the SAM is listened to at every step of the battery's rounds, about four times a second. With one, every four milliseconds: the
// serial engine keeps no more than 64 bytes in between. With the engine's interrupt (SerialPace.h) the sleep ends as soon as something comes.
bool SurfaceSAM::rest(unsigned ms)
{
    if (!line || !kept.version) return sleep(ms);
    auto &cover = kept.cover;
    const unsigned begun = surface6::uptimeMs();
    for (;;) {
        hold();
        (void)line->listen();
        const unsigned now = surface6::uptimeMs();
        if (cover.step(*line, kept.host, now)) tellCover();
        // Somebody waits for an answer (SurfaceSMC.h).
        if (chargeLimit.state != charge::Limit::Unasked && charge::desk.open()) limitCharge(*line);
        for (surface6::CoverMail::Letter letter;;) {
            IOLockLock(lock);
            const bool any = kept.host.mail.take(letter);
            IOLockUnlock(lock);
            if (!any) break;
            (void)cover.tell(*line, letter.part, letter.feature, letter.bytes, letter.size);
        }
        const unsigned gone = now - begun, step = speaks() ? sam::SamPace::coverMs : 250;
        if (gone >= ms) return sleep(0);
        const unsigned left = ms - gone;
        engine.turn(line->port, rang, this);
        if (engine.listens() && !__atomic_load_n(&leaving, __ATOMIC_ACQUIRE)) {
            __atomic_store_n(&talks, false, __ATOMIC_RELEASE);
            engine.sleep(left < 250 ? left : 250, speaks(), [this] { return line->port.bus.there(); });
            __atomic_store_n(&talks, true, __ATOMIC_RELEASE);
        } else if (sleep(left < step ? left : step)) return true;
    }
}

// Until the system is awake again. If nobody says so, for twenty seconds of the system's time, which stands still in a sleep; the next sleep is another one.
void SurfaceSAM::hold()
{
    if (!__atomic_load_n(&asleep, __ATOMIC_ACQUIRE)) return;
    const unsigned from = surface6::uptimeMs();
    IOLockLock(lock);
    __atomic_store_n(&talks, false, __ATOMIC_RELEASE);
    while (asleep && !leaving && surface6::uptimeMs() - from < 20000) {
        __atomic_store_n(&held, true, __ATOMIC_RELEASE);
        AbsoluteTime until;
        clock_interval_to_deadline(1000, kMillisecondScale, &until);
        IOLockSleepDeadline(lock, &asleep, until, THREAD_UNINT);
    }
    asleep = false;
    __atomic_store_n(&talks, true, __ATOMIC_RELEASE);
    __atomic_store_n(&held, false, __ATOMIC_RELEASE);
    IOLockUnlock(lock);
}

// Once in each round. V: what the battery has just said, or null, the SAM does not answer any more. The machine may sleep as long as there is a button to wake it and the look at the battery has been tried in
// this start, awake, with the same result as the driver's own.
__attribute__((noinline)) void SurfaceSAM::watchSleep(const sam::Sample *v)
{
    auto *shared = platform.shared();
    if (!shared) return;
    bool proven = __atomic_load_n(&shared->nap, __ATOMIC_RELAXED) != nullptr;
    if (v && !proven) {
        // The clock of the look has to go, too. In 27.3-1.1.21 and 1.1.22 it stood still, and no look was ever due.
        const uint64_t from = counter();
        const auto r = ask(true);
        const uint64_t us = (counter() - from) * 1000000 / frequency();
        proven = r.read && r.external == v->external && r.percent <= v->percent + 1 && v->percent <= r.percent + 1 && us >= 100 && us < 1000000;
        if (++proofs <= 3) platform.line("Surface M64 napproof n=%u read=%u external=%u pct=%u was=%u us=%u at=%u\n", proofs, unsigned(r.read), unsigned(r.external), r.percent, v->percent, unsigned(us), surface6::uptimeMs());
        if (proven) __atomic_store_n(&shared->nap, &SurfaceSAM::nap, __ATOMIC_RELEASE);
    }
    if (const bool used = surface6::SleepHold::diskInUse(); used != diskUsed) {
        if (!diskHold) diskHold = surface6::SleepHold::make(this, false, "Surface: an external disk is in use");
        if (surface6::SleepHold::set(diskHold, used)) {
            diskUsed = used;
            platform.line("Surface M64 napdisk used=%u at=%u\n", unsigned(used), surface6::uptimeMs());
        }
    }
    // And a sleep in which nobody has looked was the last one of this start. How long it was: the processors' clock goes on in it, the system's does not.
    const uint64_t ticks = counter(), us = surface6::uptimeUs();
    const int64_t slept = seenTicks ? int64_t((ticks - seenTicks) / frequency()) - int64_t((us - seenUs) / 1000000) : 0;
    if (slept > 3 * int(charge::SleepLook::firstS) + 4 && sleeper.looks == seenLooks && !unwatched) {
        unwatched = true;
        platform.line("Surface M64 napunwatched seconds=%u sleeps=%u looks=%u at=%u\n", unsigned(slept), sleeper.sleeps, sleeper.looks, surface6::uptimeMs());
    }
    seenTicks = ticks;
    seenUs = us;
    seenLooks = sleeper.looks;
    const bool may = v && proven && !unwatched && !closing && __atomic_load_n(&x1e_sleep_woken_fn, __ATOMIC_RELAXED);
    if (may != ready && surface6::SleepHold::set(__atomic_load_n(&shared->batteryHold, __ATOMIC_ACQUIRE), !may)) {
        __atomic_store_n(&ready, may, __ATOMIC_RELAXED);
        platform.line("Surface M64 napready ready=%u answers=%u at=%u\n", unsigned(may), unsigned(v != nullptr), surface6::uptimeMs());
    }
    if (const auto &s = sleeper; s.sleeps != naps) {
        naps = s.sleeps;
        platform.line("Surface M64 nap sleeps=%u looks=%u missed=%u said=%u external=%u pct=%u at=%u\n", s.sleeps, s.looks, s.misses, s.said, unsigned(s.found.external), s.found.percent, surface6::uptimeMs());
    }
}

static int napSeen(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    const auto *d = __atomic_load_n(&paced, __ATOMIC_ACQUIRE);
    if (!d) return ENXIO;
    char text[192];
    const int n = d->napText(text, sizeof(text));
    return SYSCTL_OUT(req, text, size_t(n) + 1);
}
// SAID: what ended the last sleep, 1 the battery was nearly empty, 2 nobody could say how it was, 0 something else. EXTERNAL, PCT: of the last look.
int SurfaceSAM::napText(char *to, size_t room) const
{
    const auto &s = sleeper;
    return snprintf(to, room, "v=1 ready=%u disk=%u proofs=%u every=%u limit=%u sleeps=%u looks=%u missed=%u said=%u external=%u pct=%u", unsigned(__atomic_load_n(&ready, __ATOMIC_RELAXED)), unsigned(diskUsed), proofs,
                    __atomic_load_n(&napEvery, __ATOMIC_RELAXED), __atomic_load_n(&napLimit, __ATOMIC_RELAXED), s.sleeps, s.looks, s.misses, s.said, unsigned(s.found.external), s.found.percent);
}

bool SurfaceSAM::sleep(unsigned ms)
{
    IOLockLock(lock);
    __atomic_store_n(&talks, false, __ATOMIC_RELEASE);
    if (!leaving) {
        AbsoluteTime until;
        clock_interval_to_deadline(ms, kMillisecondScale, &until);
        IOLockSleepDeadline(lock, &leaving, until, THREAD_UNINT);
    }
    const bool now = leaving;
    __atomic_store_n(&talks, true, __ATOMIC_RELEASE);
    IOLockUnlock(lock);
    return now;
}

// Between two rounds only the adapter is asked for, and the next one begins at once when it has come or gone.
__attribute__((noinline)) bool SurfaceSAM::watch(Transport &link, unsigned ms)
{
    return charge::watch(ms, kept.lastAC, [&](unsigned n) { return rest(n); }, [&](bool &on) { return !sam::adapter(link, on); });
}

// What the system is told of the battery, and when.
__attribute__((noinline)) void SurfaceSAM::tellSystem(const sam::Sample &v, uint64_t us, bool edge)
{
    auto &r = kept;
    const unsigned ms = surface6::uptimeMs();
    // At the limit there is nothing to wait for, as with the SAM's own word for it (bit 3).
    const bool reached = chargeLimit.holds(v.external, v.state & 2, v.percent);
    r.view.look(v.external, v.state | (reached ? 8 : 0), v.percent, ms);
    const bool held = reached && !r.view.charging && !r.view.full;
    // While a short pause in charging is not shown (charge::View), the time to the end is not lost either.
    int32_t ma = v.current.valid ? v.current.milliamps : 0;
    if (r.view.charging && ma <= 0 && r.times.current.avgMa > 0) ma = r.times.current.avgMa;
    r.times.observe(ma, us, us + 10000000, edge);
    const auto estimate = x1e_batt_policy::computeEstimate({v.external, r.view.charging, r.view.full, v.remaining, r.pack.full, r.pack.unit, v.mv}, r.times);
    r.facts.design = charge::milliampHours(r.pack.design, r.pack.unit, r.pack.nominalMv);
    r.facts.full = charge::milliampHours(r.pack.full, r.pack.unit, r.pack.nominalMv);
    r.facts.remaining = charge::milliampHours(v.remaining, r.pack.unit, r.pack.nominalMv);
    if (r.names.battery) {
        // Each scan begins with none. Until it comes to the battery, the reading of the last one stays.
        const unsigned i = r.names.battery - 1;
        if (r.thermal.valid & 1u << i) r.facts.temperature = r.thermal.deciC[i] * 10;
        else if (r.thermal.failed & 1u << i) r.facts.temperature = 0;
    }
    if (!battery) {
        auto *b = OSTypeAlloc(AppleSmartBattery);
        if (b && b->init() && b->attach(this)) {
            battery = b;
            b->registerService();
            IOLog("Surface battery ready at %u ms\n", ms);
        } else if (b) b->release();
    }
    const bool timed = (v.external ? estimate.ttfSec : estimate.tteSec) != x1e_batt_policy::kUnknownTime;
    const unsigned seen = v.percent | unsigned(v.external) << 8 | unsigned(r.view.charging) << 9 | unsigned(r.view.full) << 10 | (v.state & 4) << 9 | unsigned(timed) << 12 | unsigned(held) << 13;
    if (battery && r.notice.due(seen, ms)) {
        battery->publish(r.pack, v, estimate, r.view, r.facts, held);
        surface6::milestone("SurfaceAtBattery");
    }
}

// When a charger was seen, and when the battery began to be charged: how much of a wait is ours and how much is the SAM's.
__attribute__((noinline)) void SurfaceSAM::tellCharger(const sam::Sample &v, bool edge)
{
    const unsigned ms = surface6::uptimeMs();
    const auto step = kept.pace.look(edge, v.external, v.state, ms);
    if (step == charge::Pace::None) return;
    platform.line("Surface M61 charger n=%u at=%u ac=%u adapter=%u step=%u after=%u state=%u pct=%u ma=%d\n",
                  kept.changes, ms, unsigned(v.external), v.adapter, unsigned(step), ms - kept.pace.since, v.state, v.percent, v.current.milliamps);
}

__attribute__((noinline)) void SurfaceSAM::askName(Transport &link)
{
    sam::Error error = sam::Ok;
    const unsigned channel = kept.names.next(link, kept.thermal.mask, error);
    if (!channel) return;
    uint32_t w[5]{};
    static_assert(sizeof(w) > sam::SensorNames::length, "a name fits, with its end");
    __builtin_memcpy(w, kept.names.name, sam::SensorNames::length);
    platform.line("Surface M61 tempname channel=%u error=%u n0=%x n1=%x n2=%x n3=%x n4=%x\n", channel, unsigned(error), w[0], w[1], w[2], w[3], w[4]);
    char key[32];
    snprintf(key, sizeof(key), "SAMTemperature%uName", channel);
    if (kept.names.name[0]) setProperty(key, kept.names.name);
}

// What macOS wants of the charge limit, and what the SAM says of it: once at the start, every five minutes, and when it has changed.
__attribute__((noinline)) void SurfaceSAM::limitCharge(Transport &link)
{
    struct Io {
        Transport &link;
        unsigned ask(uint8_t *out, unsigned room, unsigned &got) { return link.chargeWay(out, room, got); }
        unsigned set(unsigned percent, unsigned &status) { return link.setChargeWay(percent, status); }
        static void pause(unsigned ms) { IOSleep(ms); }
    } io{link};
    const auto q = charge::desk.question();
    const auto &w = q.wish;
    const bool may = __atomic_load_n(&charge::may, __ATOMIC_ACQUIRE), kept = __atomic_load_n(&chargeKept, __ATOMIC_ACQUIRE);
    auto &c = chargeLimit;
    const unsigned was = c.state;
    const bool news = c.step(io, w, may, kept, surface6::uptimeMs());
    charge::desk.answer(q, c, may, kept);
    if (!news) return;
    uint32_t raw[4];
    __builtin_memcpy(raw, c.raw, sizeof(raw));
    platform.line("Surface M61 chargeraw size=%u rawone=%x rawtwo=%x rawthree=%x rawfour=%x at=%u\n", c.size, raw[0], raw[1], raw[2], raw[3], surface6::uptimeMs());
    if (was == charge::Limit::Unasked && c.state == charge::Limit::Known) {
        snprintf(chargeFound, sizeof(chargeFound), "%02x%x%x%02x", c.ways, c.way, c.before, c.percent);
        thread_t t;
        if (kernel_thread_start(keepCharge, nullptr, &t) == KERN_SUCCESS) thread_deallocate(t);
    }
    platform.line("Surface M61 chargelimit state=%u ways=%u way=%u former=%u percent=%u asked=%u wish=%u wishflags=%u may=%u kept=%u sent=%u off=%u error=%u status=%u at=%u\n", c.state, c.ways, c.way,
                  c.before, c.percent, unsigned(w.any), w.percent, w.flags, unsigned(may), unsigned(kept), c.sent, unsigned(c.off), c.error, c.status, surface6::uptimeMs());
}

// The battery is nearly empty. 27.3-1.1.21: the system shuts down by itself first, as if the user had chosen it, so that every program can save and ends in its own way. Only a program in the user's session can ask
// it for that, and only if the user has allowed it once (../../userspace/rotation/SurfaceRotation.m): it hears of SurfaceEnding, the seconds that are left. If it cannot, or if the system is not done in that
// time, because a program waits for an answer, the kernel ends everything in good order as before (EndNow.h).
__attribute__((noinline)) void SurfaceSAM::end(const sam::Sample &v)
{
    // Woken for it: then the limit of the sleep counts, until there is a charger or the next sleep.
    if (v.external) sleeper.said = charge::SleepLook::Stay;
    const unsigned usual = __atomic_load_n(&lowest, __ATOMIC_RELAXED), higher = __atomic_load_n(&napLimit, __ATOMIC_RELAXED);
    const bool woken = usual && sleeper.said == charge::SleepLook::Low && higher > usual;
    const unsigned limit = woken ? higher : usual;
    if (!kept.last.look(v.external, v.percent, limit, surface6::uptimeMs())) return;
    const unsigned seconds = woken ? charge::SleepLook::ends : charge::SleepLook::endsAwake;
    __atomic_store_n(&closing, true, __ATOMIC_RELEASE);
    setProperty("SurfaceEnding", seconds, 32);
    messageClients(kIOMessageServicePropertyChange);
    const bool begun = surface6::endNow(RB_HALT, seconds, &sooner);
    platform.line("Surface M61 empty at=%u pct=%u limit=%u begun=%u\n", surface6::uptimeMs(), v.percent, limit, unsigned(begun));
    if (begun) IOLog("Surface: %u percent left, the machine is switched off\n", v.percent);
}

// The program's answer, SurfaceEndAnswer: 0, the system shuts down now; anything else is why it does not (an OSStatus). Nobody has a say before the battery is empty.
IOReturn SurfaceSAM::setProperties(OSObject *given)
{
    auto *all = OSDynamicCast(OSDictionary, given);
    auto *answer = all && all->getCount() == 1 ? OSDynamicCast(OSNumber, all->getObject("SurfaceEndAnswer")) : nullptr;
    if (!answer) return kIOReturnUnsupported;
    if (IOUserClient::clientHasPrivilege(current_task(), kIOClientPrivilegeAdministrator) != kIOReturnSuccess &&
        IOUserClient::clientHasPrivilege(current_task(), kIOClientPrivilegeLocalUser) != kIOReturnSuccess) return kIOReturnNotPrivileged;
    if (!__atomic_load_n(&closing, __ATOMIC_ACQUIRE)) return kIOReturnNotReady;
    const int code = int(answer->unsigned32BitValue());
    if (code) __atomic_store_n(&sooner, true, __ATOMIC_RELEASE);
    platform.line("Surface M64 endanswer code=%d at=%u\n", code, surface6::uptimeMs());
    return kIOReturnSuccess;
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
    regs.pace = &engine;
    Port port(regs);
    Transport link(port);
    auto &[pack, thermal, names, fan, calendar, times, pace, view, notice, last, facts, cover, host, version, samples, changes, failures, history, lastAC, lastState, lastPercent] = kept;
    sam::Error error = sam::Ok;
    bool told = false, leave = false;
    const bool opened = port.open(acpi);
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
        log.line("Surface M61 fan n=%u at=%u rpm=%u why=%u reported=%u given=%u orders=%x\n",
                 fan.readings, surface6::uptimeMs(), fan.rpm, fan.error, fan.reported, fan.given, fan.failed);
    };
    if (opened) {
        kept.host.above = this;
        kept.host.lock = lock;
        link.whom = this;
        link.heard = &SurfaceSAM::heard;
        line = &link;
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
                last.seen = 0;
                if (failures == 3) {
                    if (battery) battery->unavailable();
                    notice = {};
                    view = {};
                    facts.temperature = 0;
                    for (unsigned i = 1; i <= 16; ++i) {
                        char key[32];
                        snprintf(key, sizeof(key), "SAMTemperature%uDeciC", i);
                        removeProperty(key);
                    }
                    thermal.cursor = thermal.mask = thermal.valid = 0;
                }
                if (failures >= 3) watchSleep(nullptr);
                if (failures <= 3 || failures % 10 == 0) diagnostic(log, acpi, serial, link, error, version);
                if (!samples && failures >= 6) break;
                // Unstable: the adapter changed between two questions. The next answer is the one that is waited for.
                leave = rest(error == sam::Unstable && failures < 3 ? 200 : failures < 3 ? 2000 : 10000);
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
            facts.mark = link.mark;
            tellSystem(v, regs.us(), edge);
            tellCharger(v, edge);
            end(v);
            watchSleep(&v);
            if (samples <= 2 || edge || failures || samples % 10 == 0)
                diagnostic(log, acpi, serial, link, 0, version);
            if (kept.cover.given && samples % 10 == 0) tellCover();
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
            else askName(link);
            limitCharge(link);
            lastAC = v.external; lastState = v.state; lastPercent = v.percent;
            failures = 0;
            const unsigned order = __atomic_exchange_n(&fanWanted, 0u, __ATOMIC_RELAXED);
            if (order && fan.set(link, order)) fan.ask(link);
            const bool followed = fan.follow(link, surface6::Shared::mode(log.shared()) == surface6::Shared::Performance);
            if (followed) fan.ask(link);
            if (fan.read(link) || order || followed || samples % 10 == 1) tellFan();
            __atomic_store_n(&fanSpeed, fan.error ? 0 : fan.rpm, __ATOMIC_RELAXED);
            if (fan.error) removeProperty("FanSpeedRPM");
            else setProperty("FanSpeedRPM", fan.rpm, 32);
            setProperty("FanProfile", fan.given ? fan.given : fan.reported, 32);
            if (samples % 100 == 0) {
                (void)calendar.ask(link);
                tellTime();
            }
            leave = watch(link, pace.pause());
        }
        if (auto *shared = log.shared()) __atomic_store_n(&shared->nap, nullptr, __ATOMIC_RELEASE);
        // Also when nothing has answered before: this is the last chance.
        if (leave || rest(0)) IOLog("Surface SAM told of the end: %x\n", sam::notify(link, sam::ScreenOff, sam::Asleep));
    }
    line = nullptr;
    kept.cover.leave(kept.host);
    engine.stop(port);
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
