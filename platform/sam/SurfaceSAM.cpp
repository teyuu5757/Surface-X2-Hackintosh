// SPDX-License-Identifier: MIT
// Surface 2076 only. IOPMPowerSource publication adapted from the MIT
// X1EBattery.h in native-display. No GLINK, charge limits or fan control.
#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/pwr_mgt/IOPM.h>
#include <IOKit/pwr_mgt/IOPMPowerSource.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSSymbol.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
extern "C" {
#include <kern/clock.h>
#include <kern/thread.h>
}
#include "Sam.h"
#include "Uart.h"
#include "../../diagnostics/Journal.h"
#define M61_KERNEL
#include "../acpi/TabletAcpi.h"
#undef M61_KERNEL
#include "../../drivers/touch/TouchDriver.h"
#include "../../drivers/wifi/Radio.h"
#include "../handoff/ProbeKernel.h"
#include "../../drivers/bluetooth/BluetoothDriver.h"
#include "../../drivers/sensors/Sensor.h"
#include "../../drivers/sensors/MotionDriver.h"

#if M5_PORT != 3
#error "M6.1 requires the physical URS0 desktop"
#endif

namespace {
template<bool Bluetooth = false>
struct Registers {
    IOMemoryMap *maps[sam::Regions];
    bool map()
    {
        for (unsigned i = 0; i < sam::Regions; ++i) {
            const auto &w = Bluetooth ? sam::btWindows[i] : sam::windows[i];
            auto *md = IOMemoryDescriptor::withPhysicalAddress(w.address, w.bytes, kIODirectionInOut);
            if (!md) return false;
            maps[i] = md->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapInhibitCache);
            md->release();
            if (!maps[i] || !maps[i]->getVirtualAddress()) return false;
        }
        return true;
    }
    void unmap()
    {
        for (auto &m : maps) OSSafeReleaseNULL(m);
    }
    uint32_t get(sam::Region r, unsigned off)
    {
        return *reinterpret_cast<volatile uint32_t *>(maps[r]->getVirtualAddress() + off);
    }
    void set(sam::Region r, unsigned off, uint32_t value)
    {
        *reinterpret_cast<volatile uint32_t *>(maps[r]->getVirtualAddress() + off) = value;
        __asm__ volatile("dsb oshst" ::: "memory");
    }
    uint64_t us()
    {
        uint64_t ticks, ns;
        clock_get_uptime(&ticks);
        absolutetime_to_nanoseconds(ticks, &ns);
        return ns / 1000;
    }
    void delay() { IODelay(1); }
    void wait(uint64_t elapsed)
    {
        if (elapsed < 3000) IODelay(3);
        else IOSleep(1);
    }
};

using Port = sam::Uart<Registers<>>;
using Transport = sam::Link<Port>;

void logSerial(sam::Journal &journal, unsigned acpi, const M61Serial &v)
{
    journal.line("Surface M61 uart raw=%u subr=%u effective=%u source=%u proof=%x reject=%x "
                 "flags=%x parity=%u lines=%x rxsize=%u txsize=%u rev=%u type=%u general=%x index=%u\n",
                 v.raw, v.subr, M61_ALLOWED(acpi) ? M61_RATE : 0, M61Source(&v), v.proof, v.reject,
                 v.format & 65535, (v.format >> 16) & 255, v.format >> 24, v.fifo & 65535, v.fifo >> 16,
                 v.meta & 255, v.meta >> 24, (v.meta >> 16) & 255, (v.meta >> 8) & 255);
}

void diagnostic(sam::Journal &journal, unsigned acpi, const M61Serial &serial,
                const Transport &link, unsigned error, unsigned version)
{
    logSerial(journal, acpi, serial);
    const auto &s = link.port.s;
    const auto &c = link.counts;
    journal.line("Surface M61 probe acpi=%x stage=%u wrap=%x fw=%x busy=%x pins=%x txfifo=%u rxfifo=%u div=%u cfg=%x dfs=%x\n",
          acpi, unsigned(s.stage), s.wrapper, s.revision, s.before, s.mux, s.tx, s.rx,
          s.divider, s.cfg, s.dfs);
    journal.line("Surface M61 link version=%x error=%u cid=%u len=%u tx=%u rx=%u ack=%u nak=%u hcrc=%u pcrc=%u other=%u mismatch=%u timeout=%u retry=%u size=%u txerr=%x rxerr=%x\n",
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
    using IOService::callPlatformFunction;
    IOReturn callPlatformFunction(const OSSymbol *fn,bool wait,void *dst,void *size,void *c,void *d) override {
        if (!fn || !fn->isEqualTo("SurfaceDisplayMapRC27"))
            return IOService::callPlatformFunction(fn,wait,dst,size,c,d);
        if (!dst || !size || c || d || *static_cast<unsigned *>(size)!=sizeof(M6Ram))
            return kIOReturnBadArgument;
        auto *p=__atomic_load_n(&probe.snapshot,__ATOMIC_ACQUIRE);
        if (!p || isInactive()) return kIOReturnNotReady;
        memcpy(dst,p,sizeof(*p));
        return kIOReturnSuccess;
    }
    void free() override {probe.forget();IOService::free();}
private:
    static void worker(void *, wait_result_t);
    static void touchWorker(void *, wait_result_t);
    surface6::BluetoothDriver<Registers<true>> bluetooth{};
    static void bluetoothWorker(void *, wait_result_t);
    void radios(sam::Journal &);
    surface6::Probe probe{};
    static void motionWorker(void *, wait_result_t);
    IOLock *motionLock = nullptr;
    surface6::MotionStatus motion{};
    surface6::Sensor survey{};
    unsigned polls = 0;
    surface6::TouchDriver touch;
    unsigned dmaEvidence=0, memEvidence=0, skipEvidence=0;
    unsigned board = 0, pci = 0, fabric = 0, net = 0, wlanWindow = 0, aperture = 0;
    void tabletLog(sam::Journal &);
    void monitor();
    AppleSmartBattery *battery;
    unsigned evidence;
    M61Serial serial;
};
OSDefineMetaClassAndStructors(SurfaceSAM, IOService)


bool SurfaceSAM::start(IOService *provider)
{
    unsigned enabled = 0, mode = 0;
    if (!IOService::start(provider) ||
        !PE_parse_boot_argn("surface-m61", &enabled, sizeof(enabled)) || enabled != 1 ||
        !PE_parse_boot_argn("surface-m5", &mode, sizeof(mode)) || mode != 6) return false;
    evidence = 0;
    serial = {};
    bool complete = PE_parse_boot_argn("m61-acpi", &evidence, sizeof(evidence));
    // Read every field even if an earlier argument was missing.
    complete &= PE_parse_boot_argn("m61-raw", &serial.raw, sizeof(serial.raw));
    complete &= PE_parse_boot_argn("m61-fmt", &serial.format, sizeof(serial.format));
    complete &= PE_parse_boot_argn("m61-fifo", &serial.fifo, sizeof(serial.fifo));
    complete &= PE_parse_boot_argn("m61-meta", &serial.meta, sizeof(serial.meta));
    complete &= PE_parse_boot_argn("m61-sub", &serial.subr, sizeof(serial.subr));
    complete &= PE_parse_boot_argn("m61-proof", &serial.proof, sizeof(serial.proof));
    complete &= PE_parse_boot_argn("m61-bad", &serial.reject, sizeof(serial.reject));
    evidence = M61Validate(evidence, &serial, complete);
    if (!PE_parse_boot_argn("m6-board", &board, sizeof(board)) ||
        !PE_parse_boot_argn("m6-pci", &pci, sizeof(pci)) || !(evidence & M61_DSDT) || (board & ~0x0101ffffu))
        board = pci = 0;
    if (!PE_parse_boot_argn("m6-map", &fabric, sizeof(fabric)) || fabric > 255) fabric = 0;
    if (!PE_parse_boot_argn("m6-net",&net,sizeof(net)) || !(pci & 2048)) net = 0;
    if (!PE_parse_boot_argn("m6-win",&wlanWindow,sizeof(wlanWindow))) wlanWindow=0;
    if (!PE_parse_boot_argn("m6-dma",&dmaEvidence,sizeof(dmaEvidence))) dmaEvidence=0;
    if (!PE_parse_boot_argn("m6-desc",&memEvidence,sizeof(memEvidence))) memEvidence=0;
    if (!PE_parse_boot_argn("m6-skip",&skipEvidence,sizeof(skipEvidence))) skipEvidence=0;
    surface6::btservice::install();
    battery = nullptr;
    setProperty("SurfaceACPIFlags", evidence, 32);
    thread_t thread;
    retain();
    if (kernel_thread_start(worker, this, &thread) != KERN_SUCCESS) {
        IOLog("Surface M61 worker failed\n");
        release();
        return false;
    }
    thread_deallocate(thread);
    registerService();
    return true;
}

void SurfaceSAM::worker(void *object, wait_result_t)
{
    auto *self = static_cast<SurfaceSAM *>(object);
    self->monitor();
    self->release();
    thread_terminate(current_thread());
}

void SurfaceSAM::touchWorker(void *object, wait_result_t)
{
    auto *self = static_cast<SurfaceSAM *>(object);
    self->touch.run(self, M6Has(self->board, M6_TOUCH_D0));
    self->release();
    thread_terminate(current_thread());
}

void SurfaceSAM::bluetoothWorker(void *object, wait_result_t)
{
    auto *self = static_cast<SurfaceSAM *>(object);
    self->bluetooth.run(self);
    self->bluetooth.close();
    self->release();
    thread_terminate(current_thread());
}

void SurfaceSAM::motionWorker(void *object, wait_result_t)
{
    auto *self = static_cast<SurfaceSAM *>(object);
    surface6::MotionDriver driver{};
    while (!self->isInactive()) {
        if (!driver.source) driver.discover();
        if (driver.source) driver.poll(self->touch.getStats().active);
        IOLockLock(self->motionLock);
        self->motion = driver;
        IOLockUnlock(self->motionLock);
        IOSleep(driver.source ? 180 : 10000);
    }
    OSSafeReleaseNULL(driver.source);
    self->release();
    thread_terminate(current_thread());
}

static uint64_t numberResource(const char *key)
{
    auto *r = IOService::getResourceService();
    OSObject *v = r ? r->copyProperty(key) : nullptr;
    auto *n = OSDynamicCast(OSNumber, v);
    uint64_t value = n ? n->unsigned64BitValue() : 0;
    OSSafeReleaseNULL(v);
    return value;
}

void SurfaceSAM::tabletLog(sam::Journal &journal)
{
    if ((fabric & 32) && M6Has(board,M6_SEN2|M6_SEN3) && !(polls++ % 3)) {
        surface6::Window smem;
        survey.survey(smem);
        smem.close();
    }
    journal.line("Surface M61 sensor stage=%u items=%x\n",survey.stage,survey.items);
    journal.line("Surface M61 directory cache=%u cached=%x\n",survey.cacheState,survey.cached);
    surface6::MotionStatus motionSample{};
    if (motionLock) {
        IOLockLock(motionLock);
        motionSample = motion;
        IOLockUnlock(motionLock);
    }
    const auto &m = motionSample;
    journal.line("Surface M61 motion stage=%u scans=%u found=%u samples=%u flat=%u errors=%u turns=%u direction=%u target=%u rc=%x\n",
                 m.stage,m.scans,m.found,m.samples,m.ambiguous,m.errors,m.turns,m.direction,m.requested,m.status);
    journal.line("Surface M61 sources devices=%u sensors=%u builtin=%u missing=%u invalid=%u kind=%u\n",
                 m.devices,m.sensors,m.builtIn,m.missing,m.invalid,m.kind);
    journal.line("Surface M61 queues valid=%u desc=%u txlen=%u rxlen=%u txpending=%u rxpending=%u\n",
                 survey.valid,survey.length[0],survey.length[1],survey.length[2],survey.pending[0],survey.pending[1]);
    const auto setup=numberResource("SurfaceWlanSetup"), details=numberResource("SurfaceWlanDetails");
    const auto run=numberResource("SurfaceWlanRun"), scan=numberResource("SurfaceWlanScan");
    const auto client=numberResource("SurfaceWlanClient");
    journal.line("Surface M61 wlan window=%x aperture=%u stage=%u fault=%x files=%x gate=%u sidbits=%u mmu=%x mhi=%x\n",
                 wlanWindow,aperture,unsigned(setup),unsigned(setup>>32),unsigned(details&255),unsigned((details>>8)&255),
                 unsigned((details>>16)&255),unsigned((details>>24)&255),unsigned(details>>32));
    journal.line("Surface M61 network driver=%u code=%x scans=%u bss=%u connection=%u auth=%u attached=%u server=%u\n",
                 unsigned(run),unsigned(run>>32),unsigned(scan),unsigned(scan>>32),unsigned(client),
                 unsigned((client>>32)&1),unsigned((client>>33)&1),unsigned((client>>34)&1));
    {
        const auto vOpen=numberResource("SurfaceWlanOpen");
        const auto vPath=numberResource("SurfaceWlanPath");
        const auto vReject=numberResource("SurfaceWlanReject");
        journal.line("Surface M61 wifiuc opened=%u selected=%u dispatched=%u fallback=%u rejected=%u lasterror=%u\n",
                     unsigned(vOpen),unsigned(vOpen>>32),unsigned(vPath),unsigned(vPath>>32),
                     unsigned(vReject),unsigned(vReject>>32));
    }
    {
        const auto vList=numberResource("SurfaceWlanList");
        const auto vMax=numberResource("SurfaceWlanMax");
        const auto vSkip=numberResource("SurfaceWlanSkip");
        const auto vFault=numberResource("SurfaceWlanFault");
        const auto vNotify=numberResource("SurfaceWlanNotify");
        journal.line("Surface M61 wifilist records=%u lists=%u longest=%u empty=%u skipped=%u requests=%u faults=%u lastfault=%u updates=%u done=%u\n",
                     unsigned(vList),unsigned(vList>>32),unsigned(vMax),unsigned(vMax>>32),
                     unsigned(vSkip),unsigned(vSkip>>32),unsigned(vFault),unsigned(vFault>>32),
                     unsigned(vNotify),unsigned(vNotify>>32));
    }
    {
        const auto vAssoc=numberResource("SurfaceWlanAssoc");
        const auto vLink=numberResource("SurfaceWlanLink");
        const auto vResult=numberResource("SurfaceWlanResult");
        journal.line("Surface M61 wifijoin joins=%u accepted=%u linked=%u lost=%u outcome=%u eventerror=%u\n",
                     unsigned(vAssoc),unsigned(vAssoc>>32),unsigned(vLink),unsigned(vLink>>32),
                     unsigned(vResult),unsigned(vResult>>32));
    }
    const auto image=numberResource("SurfaceWifiImage"), usage=numberResource("SurfaceWifiUsage");
    journal.line("Surface M61 transfer segments=%u outside=%u kib=%u vector=%u peak=%u failures=%u\n",
                 unsigned(image&65535),unsigned((image>>16)&65535),unsigned((image>>32)&0x7fffffff),
                 unsigned(image>>63),unsigned(usage),unsigned(usage>>32));
    const auto domain=numberResource("SurfaceWifiDomain"), sync=numberResource("SurfaceWifiSync");
    auto lane=[](uint64_t v,unsigned index) { return unsigned((v>>(8*index))&255); };
    const auto phase=numberResource("SurfaceMhiTrace"), status=numberResource("SurfaceMhiStatus");
    const auto load=numberResource("SurfaceMhiLoad"), rom=numberResource("SurfaceMhiRom");
    const auto clock=numberResource("SurfaceMhiClock"), errors=numberResource("SurfaceMhiQueue");
    journal.line("Surface M61 startup seen=%u failed=%u rc=%x ee=%u dev=%u powerstate=%u elapsed=%u refused=%u repaired=%u\n",
                 unsigned(phase&65535),lane(phase,2),unsigned(phase>>32),lane(status,2),lane(status,3),
                 unsigned((status>>32)&65535),unsigned(clock),lane(status,6),lane(status,7));
    journal.line("Surface M61 download polls=%u resets=%u initial=%u final=%u firstkib=%u chunks=%u bhi=%u bhie=%u booterr=%u\n",
                 lane(load,3),lane(clock,4),unsigned(rom),unsigned(rom>>32),unsigned(load&65535),
                 lane(load,2),lane(status,0),lane(status,1),unsigned(load>>32));
    journal.line("Surface M61 preflight syncs=%u blocks=%u moved=%u cerror=%u gerror=%u\n",
                 lane(clock,5),lane(clock,6),lane(clock,7),unsigned(errors&65535),unsigned(errors>>16));
    const auto delivery=numberResource("SurfaceMhiDelivery");
    journal.line("Surface M61 delivery mode=%x contexts=%u reread=%u txmatch=%u debugmatch=%u detail=%u priorpci=%u newpci=%u evtalias=%u\n",
                 lane(delivery,0),lane(delivery,1),lane(delivery,2),lane(delivery,3),lane(delivery,4),
                 unsigned(numberResource("SurfaceMhiDetail")),lane(delivery,5),lane(delivery,6),lane(delivery,7));
    journal.flush();
    const auto forward=numberResource("SurfaceWifiForward");
    journal.line("Surface M61 forwarding efiroot=%u oldroot=%u newroot=%u action=%u restored=%u msiroot=%u txroot=%u txcard=%u\n",
                 lane(forward,0),lane(forward,1),lane(forward,2),lane(forward,3),lane(forward,4),
                 lane(forward,5),lane(forward,6),lane(forward,7));
    const auto seq=numberResource("SurfaceWifiStages"),hdr=numberResource("SurfaceWifiHeader");
    const auto unc=numberResource("SurfaceWifiAer"),cor=numberResource("SurfaceWifiCorrected");
    const auto req=numberResource("SurfaceWifiReads"),cpl=numberResource("SurfaceWifiData");
    const auto empty=numberResource("SurfaceWifiEmpty"),delta=numberResource("SurfaceWifiChanges");
    const auto evt=numberResource("SurfaceWifiEvents"),target=numberResource("SurfaceWifiTarget");
    const auto qmi=numberResource("SurfaceWifiBoardState");
    journal.line("Surface M61 milestones sampled=%u firstat=%u urat=%u added=%u predb=%u reply=%u msiseen=%u msitest=%u aspm=%u\n",
                 unsigned(seq&1023),unsigned((seq>>12)&15),lane(seq,2),lane(seq,3),lane(seq,4),lane(seq,5),
                 lane(seq,6),lane(seq,7),lane(hdr,7));
    journal.line("Surface M61 aer available=%u rootat=%u cardat=%u rootunc=%u cardunc=%u rootcor=%u cardcor=%u roothead=%u cardhead=%u\n",
                 lane(hdr,4),lane(hdr,0),lane(hdr,1),unsigned(unc),unsigned(unc>>32),unsigned(cor),
                 unsigned(cor>>32),lane(hdr,2),lane(hdr,3));
    journal.line("Surface M61 traffic rootvalid=%u cardvalid=%u rootreads=%u cardreads=%u rootdata=%u carddata=%u rootempty=%u cardempty=%u\n",
                 lane(hdr,5),lane(hdr,6),unsigned(req),unsigned(req>>32),unsigned(cpl),unsigned(cpl>>32),
                 unsigned(empty),unsigned(empty>>32));
    journal.line("Surface M61 eventq quality=%u exponent=%u changed=%u matched=%u foundat=%u evtype=%u detailbits=%u area=%u\n",
                 lane(evt,0),lane(evt,1),unsigned(delta),unsigned(evt>>48),lane(evt,2),lane(evt,3),lane(evt,4),lane(evt,5));
    journal.line("Surface M61 boarddata subsystem=%u chipid=%u boardid=%u events=%u picked=%u failure=%u result=%u\n",
                 unsigned(delta>>32),unsigned(target),unsigned(target>>32),unsigned(qmi&65535),
                 lane(qmi,2),lane(qmi,3),unsigned(qmi>>32));
    journal.flush();
    const auto check=numberResource("SurfaceWifiCheck");
    journal.line("Surface M61 reserve state=%u attempts=%u order=%u error=%u stride=%u descriptors=%u runs=%u attrs=%x candidates=%u protected=%u checked=%u nonwb=%u dropped=%u\n",
                 dmaEvidence&15,(dmaEvidence>>4)&255,(dmaEvidence>>12)&15,lane(dmaEvidence,2),lane(dmaEvidence,3),
                 memEvidence&65535,(memEvidence>>16)&1023,memEvidence>>26,
                 lane(skipEvidence,0),lane(skipEvidence,1),lane(skipEvidence,2),lane(skipEvidence,3)&127,
                 skipEvidence>>31);
    journal.line("Surface M61 domain handoff=%u rejected=%u leaves=%u contexts=%u reassigned=%u verified=%u\n",
                 lane(check,0),lane(check,1),unsigned((check>>16)&65535),unsigned((check>>32)&65535),
                 unsigned((check>>48)&1),unsigned((check>>49)&1));
    const auto ranges=numberResource("SurfaceWifiMap"), pages=numberResource("SurfaceWifiPages");
    const auto protection=numberResource("SurfaceWifiProtection"), policy=numberResource("SurfaceWifiPolicy");
    journal.line("Surface M61 ranges sealed=%u early=%u final=%u divided=%u probes=%u nc=%u readonly=%u blocked=%u\n",
                 lane(ranges,0),unsigned((ranges>>8)&65535),unsigned((ranges>>24)&65535),unsigned(ranges>>40),
                 unsigned(pages),unsigned(pages>>32),unsigned(protection),unsigned(protection>>32));
    const auto memLayout=numberResource("SurfaceWifiLayout");
    journal.line("Surface M61 access role=%u write=%u kind=%u rights=%u pieces=%u rootcheck=%u queuecheck=%u rootkind=%u rootrights=%u queuekind=%u queuerights=%u\n",
                 lane(policy,0),lane(policy,1),lane(policy,2),lane(policy,3),unsigned((policy>>32)&65535),
                 lane(policy,6),lane(policy,7),lane(memLayout,0),lane(memLayout,1),
                 lane(memLayout,2),lane(memLayout,3));
    const auto s2=numberResource("SurfaceWifiStage2"), page=numberResource("SurfaceWifiLeaf");
    const auto walk=numberResource("SurfaceWifiWalk"), missed=numberResource("SurfaceWifiMiss");
    journal.line("Surface M61 stage2 method=%u error=%u direct=%u tg=%u sl=%u t0=%u ps=%u caps=%x oas=%u first=%u\n",
                 lane(s2,0),lane(s2,1),lane(s2,2),lane(s2,3),lane(s2,4),lane(s2,5),
                 lane(s2,6),lane(s2,7),lane(page,6),lane(page,7));
    journal.line("Surface M61 walk level=%u s2ap=%u af=%u attr=%u passes=%u okmib=%u tables=%u tried=%u hits=%u bestpages=%u holes=%u denials=%u\n",
                 lane(page,0),lane(page,1),lane(page,2),lane(page,3),lane(page,4),lane(page,5),
                 unsigned(walk&65535),unsigned((walk>>16)&65535),unsigned((walk>>32)&65535),
                 unsigned(walk>>48),unsigned(missed),unsigned(missed>>32));
    const auto priv=numberResource("SurfaceWifiPrivate"), privAccess=numberResource("SurfaceWifiPrivateAccess");
    const auto conflict=numberResource("SurfaceWifiConflict"), branches=numberResource("SurfaceWifiBranches");
    const auto alignment=numberResource("SurfaceWifiAlignment");
    journal.line("Surface M61 aliases detail=%u l1=%u l2=%u span=%u offset=%u rounded=%u shared=%u unique=%u duplicates=%u peer=%u first=%u low=%u width=%u cloned=%u moved=%u\n",
                 lane(conflict,0),unsigned((conflict>>8)&4095),unsigned((conflict>>20)&511),
                 unsigned((conflict>>29)&31),unsigned((conflict>>34)&16383),unsigned(branches&4095),
                 unsigned((branches>>12)&4095),unsigned((branches>>24)&4095),unsigned((branches>>36)&4095),
                 unsigned(branches>>48),unsigned(alignment&4095),unsigned((alignment>>12)&16383),
                 unsigned(alignment>>26),unsigned((conflict>>48)&1),unsigned((conflict>>49)&1));
    const auto commandQueue=numberResource("SurfaceWifiCommand");
    journal.line("Surface M61 cmdq sampled=%u producer=%u consumer=%u cerror=%u gerror=%u\n",
                 lane(commandQueue,7),unsigned(commandQueue&0xfffff),unsigned((commandQueue>>20)&0xfffff),
                 unsigned((commandQueue>>40)&127),unsigned((commandQueue>>47)&511));
    journal.line("Surface M61 binding gate=%u state=%u guards=%u passes=%u streams=%u reason=%u phase=%u role=%u refusal=%u dirty=%u tagged=%u\n",
                 lane(priv,0),lane(priv,1),lane(priv,2),lane(priv,3),unsigned((priv>>32)&65535),
                 lane(priv,6),lane(priv,7),lane(privAccess,0),lane(privAccess,1),
                 lane(privAccess,2)&1,(lane(privAccess,2)>>1)&1);
    journal.line("Surface M61 smmu step=%u fmt=%u width=%u split=%u span=%u qlog=%u prior=%u flags=%x syncs=%u undo=%u blocks=%u cause=%u fresh=%u live=%u model=%u\n",
                 lane(domain,0),lane(domain,1),lane(domain,2),lane(domain,3),lane(domain,4),lane(domain,5),
                 lane(domain,6),lane(domain,7),lane(sync,0),lane(sync,1),lane(sync,2),lane(sync,3),
                 lane(sync,4)&1,(lane(sync,4)>>1)&1,(lane(sync,4)>>2)&3);
    journal.flush();
    auto &h = bluetooth;
    auto &d=h.discovery;
    const auto get=M6Discovery::get;
    journal.line("Surface M61 btscan inquiries=%u completed=%u classic=%u legacy=%u extended=%u connectable=%u replies=%u names=%u converted=%u bad=%u adjusted=%u masks=%u vendor=%u scanerr=%x\n",
                 get(d.inquiries),get(d.completed),get(d.classic),get(d.legacy),get(d.extended),
                 get(d.connectable),get(d.replies),get(d.names),get(d.converted),get(d.bad),
                 get(d.adjusted),get(d.masks),get(d.vendor),get(d.scanErr));
    journal.line("Surface M61 btpair starts=%u links=%u prompts=%u replies=%u auth=%u ssp=%u secure=%u disconnected=%u failed=%u last=%x reason=%u\n",
                 get(d.starts),get(d.links),get(d.prompts),get(d.responses),get(d.auth),get(d.bonded),
                 get(d.secure),get(d.disconnected),get(d.failures),get(d.last),get(d.reason));
    journal.line("Surface M61 btair general=%x cancel=%u mode=%x filters=%u active=%u policy=%u visible=%u named=%u hid=%u requests=%u completed=%u cmderr=%x\n",
                 get(d.general),get(d.cancelled),get(d.mode),get(d.filters),get(d.active),get(d.policy),
                 get(d.discoverable),get(d.namedLinks),get(d.hid),get(d.nameRequests),get(d.nameReplies),get(d.cmdError));
    journal.line("Surface M61 btsecurity outgoing=%u incoming=%u requests=%u responses=%u rejected=%u security=%u smperr=%u pinreq=%u confirms=%u declined=%u\n",
                 get(d.smpTx),get(d.smpRx),get(d.request),get(d.response),get(d.rejection),get(d.security),
                 get(d.smpError),get(d.pin),get(d.compares),get(d.decline));
    const unsigned state = h.read(h.state);
    namespace service=surface6::btservice;
    auto counterBT = [](unsigned i){ return service::value(service::events[i]); };
    journal.line("Surface M61 btos queries=%u granted=%u listening=%u scripts=%u ok=%u failed=%u restarted=%u refused=%u\n",
                 service::value(service::queries),service::value(service::granted),
                 counterBT(1),counterBT(2),counterBT(3),counterBT(4),counterBT(5),counterBT(6));
    if (state) {
        x1e_bt_tty_stats tty{};
        if (state >= 2) x1e_bt_tty_get_stats(&tty);
        journal.line("Surface M61 transport state=%u node=%u opened=%u opens=%u writes=%u reads=%u outbound=%u inbound=%u events=%u drops=%u errors=%u\n",
                     state,unsigned(tty.node_created),unsigned(tty.is_open),unsigned(tty.opens),
                     unsigned(tty.tx_popped),unsigned(tty.rx_pushed),h.read(h.sent),h.read(h.received),h.read(h.events),
                     h.read(h.drops)+unsigned(tty.rx_dropped),h.read(h.failures));
    }
    journal.flush();
    const uint64_t a = numberResource("SurfacePanelStatus");
    const uint64_t b = numberResource("SurfacePanelInfo");
    const unsigned format = unsigned(numberResource("SurfacePanelFormat"));
    journal.line("Surface M61 dpcd depth=%u bytes=%u\n", format & 31, (format >> 8) & 3);
    journal.line("Surface M61 panel stage=%u clocks=%x caps=%x mode=%x level=%u maximum=%u writes=%u intr=%x\n",
        unsigned(a & 255), unsigned(b & 255), unsigned((b >> 8) & 65535), unsigned((b >> 24) & 255),
        unsigned((a >> 8) & 65535), unsigned((a >> 24) & 65535), unsigned(a >> 40), unsigned(b >> 32));
    auto s = touch.getStats();
    auto *resources = IOService::getResourceService();
    OSObject *diag = resources ? resources->copyProperty("SurfacePanelRequests") : nullptr;
    auto *dictionary = OSDynamicCast(OSDictionary, diag);
    auto counter = [&](const char *name) -> unsigned {
        auto *v = dictionary ? OSDynamicCast(OSNumber, dictionary->getObject(name)) : nullptr;
        return v ? v->unsigned32BitValue() : 0;
    };
    journal.line("Surface M61 backlight ready=%u nits=%u slider=%u iomfb=%u swaps=%u applied=%u unchanged=%u errors=%u edge=%u\n",
                 unsigned(dictionary != nullptr),counter("RequestsNits"),counter("RequestsSlider"),
                 counter("RequestsIOMFB"),counter("RequestsSwap"),counter("Applied"),counter("Unchanged"),
                 counter("Errors"),s.edgeSteps);
    OSSafeReleaseNULL(diag);
    journal.line("Surface M61 finger why=%u item=%u forms=%x parsed=%u tipbits=%u expected=%u lastid=%u length=%u rejected=%u\n",
                 s.why,s.item,s.forms,s.parsed,s.tipBits,s.expected,s.lastId,s.length,s.rejected);
    journal.line("Surface M61 hid countat=%u countbits=%u polls=%u wrong=%u oversized=%u\n",
                 s.contactsAt,s.countBits,s.polls,s.wrong,s.oversized);
    journal.line("Surface M61 layout report=%u tip=%u xpos=%u xbits=%u xmax=%u ypos=%u ybits=%u ymax=%u "
                 "timeouts=%u skips=%u resets=%u unknown=%u ignored=%u\n",
                 s.report, s.tip, s.xpos, s.xbits, s.xmax, s.ypos, s.ybits, s.ymax,
                 s.timeouts, s.skips, s.resets, s.unknown, s.ignored);
    journal.line("Surface M61 touchpower known=%x before=%x raised=%x\n",
                 s.known, s.before, s.raised);
    journal.line("Surface M61 touch stage=%u clocks=%x fw=%x cfg=%x scl=%x pads=%x gpio=%x result=%u state=%u "
                 "failure=%u dlen=%u maxin=%u reports=%u errors=%u nacks=%u\n",
                 s.stage, s.branches, s.fw, s.cfg, s.scl, s.pads, s.gpio, s.result, s.state, s.failure,
                 s.dlen, s.maxInput, s.reports, s.errors, s.nacks);
    journal.line("Surface M61 input contacts=%u lifts=%u sent=%u refused=%u lost=%u zones=%x turns=%u target=%u applied=%u\n",
                 s.contacts, s.lifts, s.sent, s.refused, s.lost, s.zones, s.rotations, s.requested,
                 unsigned(numberResource("SurfaceRotationApplied")));
    journal.flush();
}

// Run before touch takes any QUP1 clock votes. No writes to PCIe,
// regulators or radio-enable pins. Absent/off devices stay off.
void SurfaceSAM::radios(sam::Journal &journal)
{
    using surface6::Window;
    Window pins, reset, gcc, clock, root, atu, endpoint, parf;
    surface6::Wifi wifi{};
    unsigned levels = 0, known = 0;
    const bool wlan = M6Has(board, M6_PCI), bt = M6Has(board, M6_RADIO);
    if ((wlan || bt) && pins.open(0xf174000, 8192)) {
        for (unsigned i = 0; i < 2; ++i) {
            if (i ? !wlan : !bt) continue;
            const unsigned config = pins.get(i * 4096), value = pins.get(i * 4096 + 4);
            if (config == UINT32_MAX || value == UINT32_MAX || (config & 0x3c)) continue;
            known |= 1u << i;
            if (value & (config & 0x200 ? 2u : 1u)) levels |= 1u << i;
        }
    }
    if (wlan && reset.open(0xf192000,4096)) {
        unsigned config = reset.get(0), value = reset.get(4);
        if (config != UINT32_MAX && value != UINT32_MAX && !(config & 0x3c)) {
            known |= 4;
            if (value & (config & 0x200 ? 2u : 1u)) levels |= 4;
        }
    }
    reset.close(); pins.close();
    journal.line("Surface M61 radio known=%x levels=%x\n",known,levels);
    journal.flush();
    if (wlan && (levels & 6) == 6) wifi.read(gcc,clock,root,atu,endpoint,&parf,pci,fabric);
    probe.capture(board,fabric,pci,wlanWindow,net,wifi,root,endpoint);
    journal.line("Surface M61 display snapshot=%u\n",unsigned(!!__atomic_load_n(&probe.snapshot,__ATOMIC_ACQUIRE)));
    endpoint.close(); atu.close(); root.close(); parf.close(); clock.close(); gcc.close();
    const auto *v=probe.pair[1].v;
    journal.line("Surface M61 handover policy=%u attempts=%u mask=%x usec=%u\n",
                 unsigned(v[M66_iort_policy]),unsigned(v[M66_final_attempt]),
                 unsigned(v[M66_exit_info]&63),unsigned(v[M66_exit_info]>>32));
    const auto start=probe.us(nullptr);
    int saved=v[M66_session] ? journal.append(probe.pair,sizeof(probe.pair)) : EINVAL;
    const unsigned elapsed=unsigned(probe.us(nullptr)-start);
    journal.line("Surface M61 capture token=%x efi=%u fat=%u fatus=%u mirror=%u kernel=%u usec=%u saved=%u writeus=%u atos=%u\n",
                 unsigned(v[M66_session]),unsigned(v[M66_efi_result]),unsigned(v[M66_file_result]),
                 unsigned(v[M66_file_us]),unsigned(M66Valid(&probe.pair[0],1)),unsigned(v[M66_result]),
                 unsigned(v[M66_elapsed_us]),unsigned(saved),elapsed,
                 v[M66_mmio_checked] ? unsigned((v[M66_idr0]>>15)&1) : 2u);
    journal.line("Surface M61 wcn boot=%x current=%u\n",net,wifi.barSlot);
    journal.line("Surface M61 bridge route=%u bases=%x id=%x klass=%x header=%u buses=%x cap=%x ltssm=%u reason=%u slot=%u\n",
                 wifi.route,wifi.bases,wifi.identity,wifi.klass,wifi.header,wifi.buses,wifi.cap,
                 wifi.ltssm,wifi.reject,wifi.slot);
    journal.line("Surface M61 pcie cfgstatus=%x confirm=%x enabled=%x config=%x msi=%x vectors=%u bar=%x\n",
                 wifi.cfg,wifi.confirm,wifi.enabled,wifi.config,wifi.msi,wifi.vectors,wifi.bar);
    journal.line("Surface M61 wifi stage=%u gdsc=%x clocks=%x lnk=%x mapped=%u match=%u cmd=%x pm=%u\n",
        wifi.stage,wifi.gdsc,wifi.clocks,wifi.lnk,wifi.mapped,wifi.match,wifi.command,wifi.pm);
    journal.flush();
    aperture = wifi.aperture;
    if (wifi.match && wifi.route==2 && wifi.pm==0 && !wifi.command && wifi.vectors==32 &&
        wifi.msi==1 && wifi.bar==7 && (fabric&31)==31)
        publishResource("SurfaceWifiReady");
    auto &port = bluetooth.port;
    surface6::LocalVersion version{};
    surface6::QcaVersion qca{};
    if (bt && (levels & 1) && port.open(board) && qca.probe(port)) {
        version.probe(port);
        version.capabilities(port);
    }
    const auto &s = port.s;
    journal.line("Surface M61 qca ver=%u bidresult=%u rom=%x patch=%x bid=%x\n",
                 qca.ver,qca.id,qca.rom,qca.patch,qca.bid);
    journal.line("Surface M61 edl event=%x length=%u code=%x subcode=%x why=%u credit=%u frames=%u ibs=%u\n",
                 qca.event,qca.len,qca.code,qca.subcode,qca.why,unsigned(qca.credit),qca.frames,qca.ibs);
    journal.line("Surface M61 hci features=%u le=%u buffers=%u mtu=%u packets=%u\n",
                 version.features,version.le,version.buffers,version.mtu,version.packets);
    journal.line("Surface M61 bt stage=%u wrap=%x fw=%x busy=%x pins=%x div=%u cfg=%x dfs=%x "
                 "tx=%u rx=%u result=%u hci=%u status=%u txerr=%x rxerr=%x\n",
                 unsigned(s.stage),s.wrapper,s.revision,s.before,s.mux,s.divider,s.cfg,s.dfs,
                 version.tx,version.rx,version.result,version.version,version.status,s.txErrors,s.rxErrors);
    journal.flush();
    auto &scan = bluetooth.check;
    bool ready = surface6::Bluetooth::eligible(qca,version) && scan.prepare(port);
    journal.line("Surface M61 receive identity=%u step=%u result=%u adverts=%u stopped=%u reset=%u\n",
                 scan.address,scan.step,scan.result,scan.advertisements,scan.stopped,scan.reset);
    journal.flush();
    if (ready) {
        surface6::btservice::set(surface6::btservice::revision,qca.patch);
        thread_t t;
        retain();
        if (kernel_thread_start(bluetoothWorker,this,&t) == KERN_SUCCESS) {
            thread_deallocate(t);
            return;
        }
        release();
        bluetooth.stage(1);
    }
    bluetooth.close();
}

void SurfaceSAM::monitor()
{
    // No delays in service matching or USB startup. Repeat early diagnostics
    // after logd starts so failed probes can also be recovered from Data.
    IOSleep(10000);
    sam::Journal journal{};
    journal.line("Surface M61 loaded\n");
    journal.line("Surface M61 revision build=15\n");
    logSerial(journal, evidence, serial);
    journal.flush();
    journal.line("Surface M61 tablet board=%x pci=%x fabric=%x\n", board, pci, fabric);
    tabletLog(journal);
    Registers<> regs{};
    Port port(regs);
    Transport link(port);
    sam::Pack pack{};
    x1e_batt_policy::TimeState times{};
    unsigned version = 0, samples = 0, changes = 0, failures = 0, history = 0;
    bool lastAC = false;
    unsigned lastState = 0, lastPercent = 0;
    sam::Error error = sam::Ok;
    const bool opened = port.open(evidence);
    radios(journal);
    if (M6Has(board, M6_TOUCH) && (touch.lock = IOLockAlloc())) {
        thread_t t;
        retain();
        if (kernel_thread_start(touchWorker, this, &t) == KERN_SUCCESS) thread_deallocate(t);
        else { release(); IOLockFree(touch.lock); touch.lock = nullptr; }
    }
    // Automatic rotation is deferred. Preserve touch-based manual rotation.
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
            if (round < 6 || !(round % 5)) tabletLog(journal);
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
                if (failures <= 3 || failures % 10 == 0) diagnostic(journal, evidence, serial, link, error, version);
                journal.flush();
                if (!samples && failures >= 6) break;
                IOSleep(failures < 3 ? 2000 : 10000);
                continue;
            }
            const bool edge = samples && lastAC != v.external;
            const bool log = samples < 3 || failures || edge || v.state != lastState ||
                             v.percent != lastPercent || samples % 5 == 0;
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
                } else if (b) b->release();
            }
            if (battery) battery->publish(pack, v, estimate);
            if (samples <= 2 || edge || failures || samples % 10 == 0)
                diagnostic(journal, evidence, serial, link, 0, version);
            if (log) {
                journal.line("Surface M61 power n=%u ac=%u state=%u pct=%u rem=%u full=%u unit=%u rate=%u mv=%u validma=%u ma=%d changes=%u history=%u published=%u\n",
                      samples, unsigned(v.external), v.state, v.percent, v.remaining,
                      pack.full, pack.unit, v.rate, v.mv, unsigned(v.current.valid),
                      v.current.milliamps, changes, history, unsigned(battery != nullptr));
            }
            journal.flush();
            // Serialize optional requests on the same wire, outside the
            // two adapter reads and after the battery sample is durable.
            if (thermal.cursor || failures >= 3 || samples == 1 || !(samples % (thermal.errors ? 20 : 10))) {
                thermal.poll(link, [&](unsigned id, unsigned raw, int dc, unsigned err) {
                    journal.line("Surface M61 temp scan=%u mask=%x channel=%u raw=%u decic=%d error=%u\n",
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
                journal.flush();
            }
            lastAC = v.external; lastState = v.state; lastPercent = v.percent;
            failures = 0;
            IOSleep(3000);
        }
    }
    port.release();
    regs.unmap();
    for (unsigned replay = 0; replay < 8; ++replay) {
        diagnostic(journal, evidence, serial, link, error, version);
        tabletLog(journal);
        IOSleep(30000);
    }
}

extern "C" kern_return_t surface_sam_start(kmod_info_t *, void *)
{
    IOLog("Surface M61 loaded\n");
    return KERN_SUCCESS;
}
extern "C" kern_return_t surface_sam_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
