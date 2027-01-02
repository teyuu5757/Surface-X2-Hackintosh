// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// rc31, Surface 2076 only. The one writer of the tablet's journal
// (surface-devices-*.log; until rc32 surface-m61-*.log). The drivers of the battery, Bluetooth, touch and Wi-Fi's
// survey hand it their lines through the platform's driver, and none of them
// waits for the disk or for another device. It adds what drivers leave as numbers
// at the resource service. No device depends on it.
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include "Beat.h"
#include "Journal.h"
#include "../platform/DataNote.h"
#include "../platform/Evidence.h"
#include "../platform/PmicBus.h"
#include "../platform/PowerLog.h"
#include "../platform/Timeline.h"
#include "../platform/Window.h"
#include "../drivers/sensors/Sensor.h"

#if M5_PORT != 3
#error "The tablet's drivers require the physical URS0 desktop"
#endif

class SurfaceJournal : public IOService {
    OSDeclareDefaultStructors(SurfaceJournal)
public:
    bool start(IOService *provider) override;
    void run();
private:
    void collect();
    void status();
    void timeline();
    void resets();
    sam::Journal *file;
    sam::Thin *thin;
    char *lines;
    unsigned lost, polls;
    surface6::PlatformClient platform{};
    surface6::Evidence evidence{};
    surface6::Sensor survey{};
    static constexpr unsigned chunk = 1536;     // less than the journal's small buffer
};
OSDefineMetaClassAndStructors(SurfaceJournal, IOService)

bool SurfaceJournal::start(IOService *provider)
{
    if (!surface6::Evidence::wanted() || !IOService::start(provider)) return false;
    file = IONewZero(sam::Journal, 1);
    thin = IONewZero(sam::Thin, 1);                         // without it every line goes in, as before
    lines = static_cast<char *>(IOMallocData(chunk + 1));
    if (!file || !lines || !surface6::launch<SurfaceJournal, &SurfaceJournal::run>(this)) return false;
    registerService();
    return true;
}

void SurfaceJournal::collect()
{
    while (const unsigned n = platform.drain(lines, chunk, lost)) file->add(lines, n);
}

void SurfaceJournal::status()
{
    auto &journal = *file;
    const unsigned board = evidence.board, fabric = evidence.fabric;
    const unsigned dmaEvidence = evidence.dma, memEvidence = evidence.memory, skipEvidence = evidence.skip;
    if ((fabric & 32) && M6Has(board,M6_SEN2|M6_SEN3) && !(polls++ % 3)) {
        surface6::Window smem;
        survey.survey(smem);
        smem.close();
    }
    journal.line("Surface M61 sensor stage=%u items=%x\n",survey.stage,survey.items);
    journal.line("Surface M61 directory cache=%u cached=%x\n",survey.cacheState,survey.cached);
    journal.line("Surface M61 queues valid=%u desc=%u txlen=%u rxlen=%u txpending=%u rxpending=%u\n",
                 survey.valid,survey.length[0],survey.length[1],survey.length[2],survey.pending[0],survey.pending[1]);
    const auto setup=surface6::numberResource("SurfaceWlanSetup"), details=surface6::numberResource("SurfaceWlanDetails");
    const auto run=surface6::numberResource("SurfaceWlanRun"), scan=surface6::numberResource("SurfaceWlanScan");
    const auto client=surface6::numberResource("SurfaceWlanClient");
    journal.line("Surface M61 wlan window=%x aperture=%u stage=%u fault=%x files=%x gate=%u sidbits=%u mmu=%x mhi=%x\n",
                 evidence.window,unsigned(surface6::numberResource("SurfaceWlanAperture")),unsigned(setup),unsigned(setup>>32),unsigned(details&255),unsigned((details>>8)&255),
                 unsigned((details>>16)&255),unsigned((details>>24)&255),unsigned(details>>32));
    journal.line("Surface M61 network driver=%u code=%x scans=%u bss=%u connection=%u auth=%u attached=%u server=%u\n",
                 unsigned(run),unsigned(run>>32),unsigned(scan),unsigned(scan>>32),unsigned(client),
                 unsigned((client>>32)&1),unsigned((client>>33)&1),unsigned((client>>34)&1));
    {
        const auto vOpen=surface6::numberResource("SurfaceWlanOpen");
        const auto vPath=surface6::numberResource("SurfaceWlanPath");
        const auto vReject=surface6::numberResource("SurfaceWlanReject");
        journal.line("Surface M61 wifiuc opened=%u selected=%u dispatched=%u fallback=%u rejected=%u lasterror=%u\n",
                     unsigned(vOpen),unsigned(vOpen>>32),unsigned(vPath),unsigned(vPath>>32),
                     unsigned(vReject),unsigned(vReject>>32));
    }
    {
        const auto vList=surface6::numberResource("SurfaceWlanList");
        const auto vMax=surface6::numberResource("SurfaceWlanMax");
        const auto vSkip=surface6::numberResource("SurfaceWlanSkip");
        const auto vFault=surface6::numberResource("SurfaceWlanFault");
        const auto vNotify=surface6::numberResource("SurfaceWlanNotify");
        journal.line("Surface M61 wifilist records=%u lists=%u longest=%u empty=%u skipped=%u requests=%u faults=%u lastfault=%u updates=%u done=%u\n",
                     unsigned(vList),unsigned(vList>>32),unsigned(vMax),unsigned(vMax>>32),
                     unsigned(vSkip),unsigned(vSkip>>32),unsigned(vFault),unsigned(vFault>>32),
                     unsigned(vNotify),unsigned(vNotify>>32));
    }
    {
        const auto vAssoc=surface6::numberResource("SurfaceWlanAssoc");
        const auto vLink=surface6::numberResource("SurfaceWlanLink");
        const auto vResult=surface6::numberResource("SurfaceWlanResult");
        journal.line("Surface M61 wifijoin joins=%u accepted=%u linked=%u lost=%u outcome=%u eventerror=%u\n",
                     unsigned(vAssoc),unsigned(vAssoc>>32),unsigned(vLink),unsigned(vLink>>32),
                     unsigned(vResult),unsigned(vResult>>32));
    }
    {
        // 27.3-1.2.3. STUCK: for how many seconds its thread has not come by, which it does four times a second; less than five is nothing.
        const auto *const shared=platform.shared();
        const unsigned beat=shared ? surface6::Shared::read(shared->radioBeat):0,quiet=beat ? (surface6::uptimeMs()-beat)/1000:0;
        journal.line("Surface M61 radiobeat stuck=%u\n",quiet<5 || quiet>1000000 ? 0:quiet);
    }
    {
        const auto up=surface6::numberResource("SurfaceWlanUp"),way=surface6::numberResource("SurfaceWlanWay");
        const auto known=surface6::numberResource("SurfaceWlanKnown"),air=surface6::numberResource("SurfaceWlanAir");
        const auto took=surface6::numberResource("SurfaceWlanAirTime"),wait=surface6::numberResource("SurfaceWlanWait");
        const auto country=surface6::numberResource("SurfaceWlanCountry");
        // Milliseconds, see drivers/wifi/WifiNotice.h.
        journal.line("Surface M61 wifiway up=%u posts=%u error=%u join=%u link=%u mac=%u\n",
                     unsigned(up),unsigned(up>>32),unsigned(known),unsigned(way),unsigned(way>>32),unsigned(known>>32));
        journal.line("Surface M61 wifiair scans=%u channels=%u air=%u longest=%u wait=%u waitmost=%u country=%u spared=%u\n",
                     unsigned(air),unsigned(air>>32),unsigned(took),unsigned(took>>32),unsigned(wait),unsigned(wait>>32),
                     unsigned(country),unsigned(country>>32));
        const auto nation=surface6::numberResource("SurfaceWlanNation");
        journal.line("Surface M61 wificountry learnt=%u told=%u agree=%u networks=%u error=%u later=%u\n",
                     unsigned(nation&255),unsigned((nation>>8)&255),unsigned((nation>>16)&255),unsigned((nation>>24)&255),
                     unsigned((nation>>32)&65535),unsigned(nation>>48));
    }
    const auto image=surface6::numberResource("SurfaceWifiImage"), usage=surface6::numberResource("SurfaceWifiUsage");
    journal.line("Surface M61 transfer segments=%u outside=%u kib=%u vector=%u peak=%u failures=%u\n",
                 unsigned(image&65535),unsigned((image>>16)&65535),unsigned((image>>32)&0x7fffffff),
                 unsigned(image>>63),unsigned(usage),unsigned(usage>>32));
    const auto domain=surface6::numberResource("SurfaceWifiDomain"), sync=surface6::numberResource("SurfaceWifiSync");
    auto lane=[](uint64_t v,unsigned index) { return unsigned((v>>(8*index))&255); };
    const auto phase=surface6::numberResource("SurfaceMhiTrace"), status=surface6::numberResource("SurfaceMhiStatus");
    const auto load=surface6::numberResource("SurfaceMhiLoad"), rom=surface6::numberResource("SurfaceMhiRom");
    const auto clock=surface6::numberResource("SurfaceMhiClock"), errors=surface6::numberResource("SurfaceMhiQueue");
    journal.line("Surface M61 startup seen=%u failed=%u rc=%x ee=%u dev=%u powerstate=%u elapsed=%u refused=%u repaired=%u\n",
                 unsigned(phase&65535),lane(phase,2),unsigned(phase>>32),lane(status,2),lane(status,3),
                 unsigned((status>>32)&65535),unsigned(clock),lane(status,6),lane(status,7));
    journal.line("Surface M61 download polls=%u resets=%u initial=%u final=%u firstkib=%u chunks=%u bhi=%u bhie=%u booterr=%u\n",
                 lane(load,3),lane(clock,4),unsigned(rom),unsigned(rom>>32),unsigned(load&65535),
                 lane(load,2),lane(status,0),lane(status,1),unsigned(load>>32));
    journal.line("Surface M61 preflight syncs=%u blocks=%u moved=%u cerror=%u gerror=%u\n",
                 lane(clock,5),lane(clock,6),lane(clock,7),unsigned(errors&65535),unsigned(errors>>16));
    const auto delivery=surface6::numberResource("SurfaceMhiDelivery");
    journal.line("Surface M61 delivery mode=%x contexts=%u reread=%u txmatch=%u debugmatch=%u detail=%u priorpci=%u newpci=%u evtalias=%u\n",
                 lane(delivery,0),lane(delivery,1),lane(delivery,2),lane(delivery,3),lane(delivery,4),
                 unsigned(surface6::numberResource("SurfaceMhiDetail")),lane(delivery,5),lane(delivery,6),lane(delivery,7));
    journal.flush();
    const auto forward=surface6::numberResource("SurfaceWifiForward");
    journal.line("Surface M61 forwarding efiroot=%u oldroot=%u newroot=%u action=%u restored=%u msiroot=%u txroot=%u txcard=%u\n",
                 lane(forward,0),lane(forward,1),lane(forward,2),lane(forward,3),lane(forward,4),
                 lane(forward,5),lane(forward,6),lane(forward,7));
    const auto seq=surface6::numberResource("SurfaceWifiStages"),hdr=surface6::numberResource("SurfaceWifiHeader");
    const auto unc=surface6::numberResource("SurfaceWifiAer"),cor=surface6::numberResource("SurfaceWifiCorrected");
    const auto req=surface6::numberResource("SurfaceWifiReads"),cpl=surface6::numberResource("SurfaceWifiData");
    const auto empty=surface6::numberResource("SurfaceWifiEmpty"),delta=surface6::numberResource("SurfaceWifiChanges");
    const auto evt=surface6::numberResource("SurfaceWifiEvents"),target=surface6::numberResource("SurfaceWifiTarget");
    const auto qmi=surface6::numberResource("SurfaceWifiBoardState");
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
    const auto check=surface6::numberResource("SurfaceWifiCheck");
    journal.line("Surface M61 reserve state=%u attempts=%u order=%u error=%u stride=%u descriptors=%u runs=%u attrs=%x candidates=%u protected=%u checked=%u nonwb=%u dropped=%u\n",
                 dmaEvidence&15,(dmaEvidence>>4)&255,(dmaEvidence>>12)&15,lane(dmaEvidence,2),lane(dmaEvidence,3),
                 memEvidence&65535,(memEvidence>>16)&1023,memEvidence>>26,
                 lane(skipEvidence,0),lane(skipEvidence,1),lane(skipEvidence,2),lane(skipEvidence,3)&127,
                 skipEvidence>>31);
    journal.line("Surface M61 domain handoff=%u rejected=%u leaves=%u contexts=%u reassigned=%u verified=%u\n",
                 lane(check,0),lane(check,1),unsigned((check>>16)&65535),unsigned((check>>32)&65535),
                 unsigned((check>>48)&1),unsigned((check>>49)&1));
    const auto ranges=surface6::numberResource("SurfaceWifiMap"), pages=surface6::numberResource("SurfaceWifiPages");
    const auto protection=surface6::numberResource("SurfaceWifiProtection"), policy=surface6::numberResource("SurfaceWifiPolicy");
    journal.line("Surface M61 ranges sealed=%u early=%u final=%u divided=%u probes=%u nc=%u readonly=%u blocked=%u\n",
                 lane(ranges,0),unsigned((ranges>>8)&65535),unsigned((ranges>>24)&65535),unsigned(ranges>>40),
                 unsigned(pages),unsigned(pages>>32),unsigned(protection),unsigned(protection>>32));
    const auto memLayout=surface6::numberResource("SurfaceWifiLayout");
    journal.line("Surface M61 access role=%u write=%u kind=%u rights=%u pieces=%u rootcheck=%u queuecheck=%u rootkind=%u rootrights=%u queuekind=%u queuerights=%u\n",
                 lane(policy,0),lane(policy,1),lane(policy,2),lane(policy,3),unsigned((policy>>32)&65535),
                 lane(policy,6),lane(policy,7),lane(memLayout,0),lane(memLayout,1),
                 lane(memLayout,2),lane(memLayout,3));
    const auto s2=surface6::numberResource("SurfaceWifiStage2"), page=surface6::numberResource("SurfaceWifiLeaf");
    const auto walk=surface6::numberResource("SurfaceWifiWalk"), missed=surface6::numberResource("SurfaceWifiMiss");
    journal.line("Surface M61 stage2 method=%u error=%u direct=%u tg=%u sl=%u t0=%u ps=%u caps=%x oas=%u first=%u\n",
                 lane(s2,0),lane(s2,1),lane(s2,2),lane(s2,3),lane(s2,4),lane(s2,5),
                 lane(s2,6),lane(s2,7),lane(page,6),lane(page,7));
    journal.line("Surface M61 walk level=%u s2ap=%u af=%u attr=%u passes=%u okmib=%u tables=%u tried=%u hits=%u bestpages=%u holes=%u denials=%u\n",
                 lane(page,0),lane(page,1),lane(page,2),lane(page,3),lane(page,4),lane(page,5),
                 unsigned(walk&65535),unsigned((walk>>16)&65535),unsigned((walk>>32)&65535),
                 unsigned(walk>>48),unsigned(missed),unsigned(missed>>32));
    const auto priv=surface6::numberResource("SurfaceWifiPrivate"), privAccess=surface6::numberResource("SurfaceWifiPrivateAccess");
    const auto conflict=surface6::numberResource("SurfaceWifiConflict"), branches=surface6::numberResource("SurfaceWifiBranches");
    const auto alignment=surface6::numberResource("SurfaceWifiAlignment");
    journal.line("Surface M61 aliases detail=%u l1=%u l2=%u span=%u offset=%u rounded=%u shared=%u unique=%u duplicates=%u peer=%u first=%u low=%u width=%u cloned=%u moved=%u\n",
                 lane(conflict,0),unsigned((conflict>>8)&4095),unsigned((conflict>>20)&511),
                 unsigned((conflict>>29)&31),unsigned((conflict>>34)&16383),unsigned(branches&4095),
                 unsigned((branches>>12)&4095),unsigned((branches>>24)&4095),unsigned((branches>>36)&4095),
                 unsigned(branches>>48),unsigned(alignment&4095),unsigned((alignment>>12)&16383),
                 unsigned(alignment>>26),unsigned((conflict>>48)&1),unsigned((conflict>>49)&1));
    const auto commandQueue=surface6::numberResource("SurfaceWifiCommand");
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
    const uint64_t a = surface6::numberResource("SurfacePanelStatus");
    const uint64_t b = surface6::numberResource("SurfacePanelInfo");
    const unsigned format = unsigned(surface6::numberResource("SurfacePanelFormat"));
    journal.line("Surface M61 dpcd depth=%u bytes=%u\n", format & 31, (format >> 8) & 3);
    journal.line("Surface M61 panel stage=%u clocks=%x caps=%x mode=%x level=%u maximum=%u writes=%u intr=%x\n",
        unsigned(a & 255), unsigned(b & 255), unsigned((b >> 8) & 65535), unsigned((b >> 24) & 255),
        unsigned((a >> 8) & 65535), unsigned((a >> 24) & 65535), unsigned(a >> 40), unsigned(b >> 32));
    const uint64_t s = surface6::numberResource("SurfacePanelScreen");
    journal.line("Surface M61 screen given=%u shown=%u refused=%u outs=%u faults=%u strange=%u\n", unsigned(s & 4095), unsigned(s >> 12 & 4095),
                 unsigned(s >> 24 & 1), unsigned(s >> 28 & 4095), unsigned(s >> 40 & 4095), unsigned(s >> 52 & 4095));
    // rc32: from the backlight itself. The display's driver copied it once in a second.
    auto *match = serviceMatching("X1EBacklight");
    auto *backlight = match ? copyMatchingService(match) : nullptr;
    OSSafeReleaseNULL(match);
    OSObject *diag = backlight ? backlight->copyProperty("X1EBacklightDiag") : nullptr;
    OSSafeReleaseNULL(backlight);
    auto *dictionary = OSDynamicCast(OSDictionary, diag);
    auto counter = [&](const char *name) -> unsigned {
        auto *v = dictionary ? OSDynamicCast(OSNumber, dictionary->getObject(name)) : nullptr;
        return v ? v->unsigned32BitValue() : 0;
    };
    journal.line("Surface M61 backlight ready=%u nits=%u slider=%u iomfb=%u swaps=%u applied=%u unchanged=%u errors=%u edge=%u\n",
                 unsigned(dictionary != nullptr),counter("RequestsNits"),counter("RequestsSlider"),
                 counter("RequestsIOMFB"),counter("RequestsSwap"),counter("Applied"),counter("Unchanged"),
                 counter("Errors"),unsigned(surface6::numberResource("SurfaceEdgeSteps")));
    OSSafeReleaseNULL(diag);
    {
        // 27.3-0.0.2, drivers/display/RateDriver.h.
        const auto state=surface6::numberResource("SurfaceRateState"),time=surface6::numberResource("SurfaceRateTime");
        const auto tries=surface6::numberResource("SurfaceRateTries"),link=surface6::numberResource("SurfaceRateLink");
        const auto route=surface6::numberResource("SurfaceRateRoute"),latch=surface6::numberResource("SurfaceRateLatch");
        const unsigned now=unsigned(state>>16)&65535;
        journal.line("Surface M61 rate state=%u why=%u hz=%u start=%u milli=%u back=%u underrun=%u tries=%u at=%u\n",
                     unsigned(state&255),unsigned((state>>8)&255),now ? now:60u,unsigned((state>>32)&65535),
                     unsigned(time),unsigned(time>>32),unsigned(state>>48),unsigned(tries),unsigned(tries>>32));
        // Read once, before the first change; ASKED: 1 the panel, 2 the interface.
        const uint64_t p=surface6::numberResource("SurfacePanelVary"),v0=surface6::numberResource("SurfaceRateVary0");
        const uint64_t v1=surface6::numberResource("SurfaceRateVary1"),v2=surface6::numberResource("SurfaceRateVary2");
        journal.line("Surface M61 vary asked=%u unread=%x dprev=%x ports=%x spread=%x psr=%x psrcaps=%x psron=%x replay=%x avrcontrol=%x avrmode=%x avrtrigger=%x avrtotal=%x takeover=%x\n",
                     unsigned(p>>63)|unsigned(v2>>32&1)<<1,unsigned(p>>56&127),unsigned(p&255),unsigned(p>>8&255),unsigned(p>>16&255),unsigned(p>>24&255),
                     unsigned(p>>32&255),unsigned(p>>40&255),unsigned(p>>48&255),unsigned(v0),unsigned(v0>>32),unsigned(v1),unsigned(v1>>32),unsigned(v2));
        // 27.3-0.2.1, drivers/display/PanelStill.h.
        const uint64_t s=surface6::numberResource("SurfaceStillState"),cut=surface6::numberResource("SurfaceStillCut");
        const uint64_t sink=surface6::numberResource("SurfaceStillSink"),use=surface6::numberResource("SurfaceStillUse");
        if (s>>31&1) journal.line("Surface M61 still result=%u ready=%u off=%u milli=%u cut=%u back=%u sinkbefore=%x sinklong=%x times=%u ms=%u\n",
                     unsigned(s&255),unsigned(s>>8&1),unsigned(s>>9&1),unsigned(s>>32),unsigned(cut),unsigned(cut>>32),unsigned(sink),unsigned(sink>>32),
                     unsigned(use),unsigned(use>>32));
        // 27.3-1.1.7, drivers/display/PanelRestDriver.h: only once somebody has turned it on.
        const uint64_t r=surface6::numberResource("SurfacePanelRestState"),rt=surface6::numberResource("SurfacePanelRestTime");
        const uint64_t rl=surface6::numberResource("SurfacePanelRestLink"),rr=surface6::numberResource("SurfacePanelRestRate");
        if (r>>31&1) journal.line("Surface M61 panelrest wanted=%u now=%u fine=%u broken=%u failed=%u why=%u step=%u times=%u ms=%u slowest=%u trained=%u sink=%x asks=%x rate=%u lanes=%u pattern=%u rounds=%u forgot=%x\n",
                     unsigned(r&15),unsigned(r>>4&15),unsigned(r>>10&3),unsigned(r>>8&1),unsigned(r>>9&1),unsigned(r>>16&255),unsigned(r>>24&127),
                     unsigned(r>>32),unsigned(rt),unsigned(rt>>32),unsigned(rl),unsigned(rl>>32),unsigned(rr>>32&65535),unsigned(rr&65535),unsigned(rr>>16&255),
                     unsigned(rr>>24&7),unsigned(rr>>48),unsigned(rr>>27&31));
        // 27.3-1.1.8, drivers/display/RateDriver.h: 90 Hz, the most in the saver mode.
        const uint64_t ninety=surface6::numberResource("SurfaceNinetyState"),used=surface6::numberResource("SurfaceNinetyUse");
        if (ninety>>31&1) journal.line("Surface M61 ninety why=%u offered=%u fine=%u limit=%u milli=%u times=%u seconds=%u\n",
                     unsigned(ninety&255),unsigned(ninety>>8&1),unsigned(ninety>>9&1),unsigned(ninety>>16&255),unsigned(ninety>>32),unsigned(used),unsigned(used>>32));
        // drivers/display/PanelFollow.h, FollowProof.h: only after somebody has switched it on.
        const auto follow=[](const char *name) {return surface6::numberResource(name);};
        if (const uint64_t f=follow("SurfaceFollowState"); f>>31&1) {
            const uint64_t a=follow("SurfaceFollowProof0"),b=follow("SurfaceFollowProof1"),c=follow("SurfaceFollowProof2"),e=follow("SurfaceFollowProof3");
            journal.line("Surface M61 follow result=%u ready=%u on=%u line=%u two=%u half=%u three=%u atonce=%u plain=%u cut=%u back=%u sink=%x\n",
                         unsigned(f&255),unsigned(f>>8&1),unsigned(f>>9&1),unsigned(f>>32),unsigned(a),unsigned(a>>32),unsigned(b),unsigned(b>>32),
                         unsigned(c),unsigned(c>>32),unsigned(e),unsigned(e>>32));
            const uint64_t u[]={follow("SurfaceFollowUse0"),follow("SurfaceFollowUse1"),follow("SurfaceFollowUse2"),follow("SurfaceFollowUse3"),
                                follow("SurfaceFollowUse4"),follow("SurfaceFollowUse5"),follow("SurfaceFollowUse6"),follow("SurfaceFollowUse7"),follow("SurfaceFollowUse8")};
            journal.line("Surface M61 followuse one=%u two=%u half=%u three=%u four=%u slowms=%u cuts=%u cutmost=%u odd=%u late=%u halves=%u rebased=%u changes=%u lead=%u inone=%u intwo=%u inthree=%u infour=%u\n",
                         unsigned(u[0]),unsigned(u[0]>>32),unsigned(u[1]),unsigned(u[1]>>32),unsigned(u[2]),unsigned(u[2]>>32),unsigned(u[3]),unsigned(u[3]>>32),
                         unsigned(u[4]),unsigned(u[4]>>32),unsigned(u[5]),unsigned(u[5]>>32),unsigned(u[6]),unsigned(u[6]>>32),
                         unsigned(u[7]),unsigned(u[7]>>32),unsigned(u[8]),unsigned(u[8]>>32));
        }
        journal.line("Surface M61 ratelink total=%u begin=%u active=%u route=%u latch=%u atline=%u\n",
                     unsigned(link),unsigned(link>>32),unsigned(route),unsigned(route>>32),unsigned(latch),unsigned(latch>>32));
    }
    timeline();
    journal.flush();
}

// Milliseconds of uptime, 0: not yet. See platform/Timeline.h.
void SurfaceJournal::timeline()
{
    auto &journal = *file;
    auto at=[](const char *name) { return unsigned(surface6::numberResource(name)); };
    journal.line("Surface M61 timeline now=%u platform=%u display=%u usb=%u sam=%u battery=%u radio=%u bluetooth=%u touch=%u data=%u "
                 "wifi=%u firmware=%u network=%u lit=%u gpu=%u gpuready=%u scanout=%u metal=%u\n",
                 surface6::uptimeMs(),at("SurfaceAtPlatform"),at("SurfaceAtDisplay"),at("SurfaceAtUSB"),at("SurfaceAtSAM"),
                 at("SurfaceAtBattery"),at("SurfaceAtRadio"),at("SurfaceAtBluetooth"),at("SurfaceAtTouch"),at("SurfaceAtData"),
                 at("SurfaceAtWifi"),at("SurfaceAtFirmware"),at("SurfaceAtNetwork"),at("SurfaceAtLit"),at("SurfaceAtGPU"),
                 at("SurfaceAtGPUReady"),at("SurfaceAtScanout"),at("SurfaceAtMetal"));
    // rc29: what this journal has cost so far, in milliseconds: the system's log and
    // with it the text console, and the volume.
    journal.line("Surface M61 logcost console=%u disk=%u\n",journal.said/1000,journal.written/1000);
}

// Once in a start: what the power management chip knows of the last resets (platform/PowerLog.h). Nobody here has used this bus
// before, so a word on the disk says that it is about to be; a start that finds it, because the last one ended there, leaves it alone.
void SurfaceJournal::resets()
{
    static constexpr const char *note = "surface-power-" SURFACE_VERSION ".txt";
    auto &journal = *file;
    char word[surface6::DataNote::size + 1];
    const int err = surface6::DataNote::read(note, word);
    // Behind the reasons of PowerLog::Why: the last start ended here, no note can be written, no mapping.
    unsigned why = !err && strncmp(word, "ok", 2) ? 16u : err && (err != ENOENT || surface6::DataNote::write(note, "reading")) ? 17u : 0u;
    const bool begun = err && !why;
    using Bus = surface6::PmicBus;
    Bus bus{};
    surface6::PowerLog<Bus> chip(bus);
    using P = decltype(chip);
    const uint64_t begin = surface6::uptimeUs();
    if (!why) why = bus.open() ? chip.survey() : 18u;
    unsigned pages = 0;
    for (unsigned page = P::first; !why && page <= P::last; ++page) {
        uint32_t w[8];
        unsigned bad = 0, answer = 0;
        for (unsigned at = 0; at < P::pageBytes && !bad; at += 32) {
            for (unsigned i = 0; i < 4 && !bad; ++i) {
                uint32_t pair[2];
                bad = chip.read(page, at + 8 * i, pair);
                w[2 * i] = pair[0];
                w[2 * i + 1] = pair[1];
            }
            answer = chip.status;
            if (!bad) journal.line("Surface M61 powerdata page=%u at=%u w0=%u w1=%u w2=%u w3=%u w4=%u w5=%u w6=%u w7=%u\n",
                                   page, at, w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7]);
        }
        if (bad && bad != P::Absent) journal.line("Surface M61 powerpage page=%u why=%u status=%u\n", page, bad, answer);
        pages += !bad;
    }
    if (!why) {
        uint32_t kind[2], state[2], mode[2];
        unsigned bad = chip.read(P::pin, 0, kind);
        if (!bad) bad = chip.read(P::pin, 0x10, state);
        if (!bad) bad = chip.read(P::pin, 0x40, mode);
        journal.line("Surface M61 powerpin why=%u kind=%u state=%u mode0=%u mode1=%u\n", bad, bad ? 0 : kind[1], bad ? 0 : state[0], bad ? 0 : mode[0], bad ? 0 : mode[1]);
    }
    journal.line("Surface M61 powerbus why=%u arbiter=%u count=%u pages=%u us=%u\n", why, chip.version, chip.count, pages,
                 unsigned(surface6::uptimeUs() - begin));
    bus.close();
    journal.flush();
    if (begun) (void)surface6::DataNote::write(note, "ok");
}

void SurfaceJournal::run()
{
    auto &journal = *file;
    // Until the Data volume is there the text stays in memory.
    const bool held = journal.hold(96 * 1024);
    journal.clock = [] { return unsigned(surface6::uptimeUs()); };
    journal.loud = surface6::Evidence::arg("surface-echo") == 1;
    journal.rolls = true;
    const bool wide = journal.widen(16 * 1024);
    sam::Beat beat{};
    if (auto *s = wide ? platform.shared() : nullptr) { s->lines = journal.wide; journal.told = &s->lineBytes; }
    if (thin) { thin->now = surface6::uptimeMs; journal.thin = thin; }
    journal.line("Surface M61 loaded\n");
    journal.line("Surface M61 revision build=22\n");
    const bool found = platform.find(5);
    if (found) evidence.read();
    journal.line("Surface M61 platform found=%u held=%u\n", unsigned(found), unsigned(held));
    journal.line("Surface M61 tablet board=%x pci=%x fabric=%x\n", evidence.board, evidence.pci, evidence.fabric);
    surface6::LogPace pace{};
    bool stored = false, spaced = false, calm = true;
    for (unsigned i = 0; !isInactive(); ++i) {
        const unsigned had = journal.used, moves = journal.moves, now = surface6::uptimeMs();
        collect();
        if (pace.due(surface6::uptimeUs())) status();
        // Four looks in a second for new lines; one for a volume while there is none. What may wait is written with the others at the next beat (Beat.h).
        // A write that fails is tried again at each look, as before.
        const unsigned from = moves == journal.moves ? had : 0;
        calm = calm && sam::Beat::calm(journal.text() + from, journal.used - from);
        if (journal.used && (journal.offset ? beat.due(now, calm && !journal.previousError) : !(i % 4))) journal.write();
        if (!journal.used) calm = true;
        journal.waits = wide && journal.offset && now >= sam::Beat::start;
        if (journal.offset && !stored) {
            stored = true;
            surface6::milestone("SurfaceAtData");
            journal.line("Surface M61 held dropped=%u\n", journal.dropped + lost);
            resets();
        }
        // From the second file on: what counts since its last line has to come less often by itself (Thin.h).
        if (journal.turn && !spaced) {
            spaced = true;
            if (auto *s = platform.shared()) surface6::Shared::store(s->seldom, 1);
        }
        IOSleep(250);
    }
}

extern "C" kern_return_t surface_journal_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
extern "C" kern_return_t surface_journal_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
