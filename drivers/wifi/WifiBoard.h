// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Included only by the Surface build of the BSD native-wifi board adapter.
// Require the exact measured ECAM, a verified EFI BAR and a private low
// allocation. Keep the global SMMU policy and the interrupt controller intact.
#pragma once
#include "WifiMhi.h"
#include "WifiTrace.h"
struct SurfaceRadio {
    unsigned window = 0, proof = 0, status = 0, files = 0, gate = 0, mhi = 0;
    unsigned mmu = 0, idbits = 0, cap = 0;
    unsigned running = 0, server = 0;
    Map iommu{};
    M6Smmu domain{};
    M6Mhi boot{};
    unsigned initialSync=0, initialBlocks=0, initialCopy=0;
    unsigned pendingCerror=0, pendingGerror=0;
    unsigned dmaMode=0, pciBefore=0, pciRaised=0, evtState=0, evtStart=0;
    // Sticky status only. Never clear PCIe errors or consume firmware events.
    unsigned pciErrors() const {
        return ((gDbi.r32(0x78)>>16)&15) | (((gCfg.r32(kPcieCap+8)>>16)&15)<<4);
    }
    M6Trace trace{};
    unsigned rootMsi=0,rootSubmit=0,cardSubmit=0;
    Map pageOne{};
    IOMemoryMap *eventsView=nullptr;
    unsigned l1Saved=0,linkSaved=0,boardEvents=0,selection=0,failPoint=0,boardError=0;
    uint32_t targetChip=0,targetBoard=0;
    void publishPath(IOService *r) const {
        const auto &t=trace;
        const auto &q=t.events;
        const auto &f=t.forward;
        const unsigned raw=unsigned(ranges.probe.v[M66_bridge_read]);
        r->setProperty("SurfaceWifiForward",uint64_t((raw&16) ? (raw>>1)&7 : 8) |
                       (uint64_t(f.prior&7)<<8) | (uint64_t(f.current&7)<<16) |
                       (uint64_t(f.action)<<24) | (uint64_t(f.undo)<<32) |
                       (uint64_t(rootMsi)<<40) | (uint64_t(rootSubmit)<<48) |
                       (uint64_t(cardSubmit)<<56),64);
        r->setProperty("SurfaceWifiStages",uint64_t(t.seen) | (uint64_t(t.phase)<<12) |
                       (uint64_t(t.ur)<<16) | (uint64_t(t.first)<<24) | (uint64_t(t.before)<<32) |
                       (uint64_t(t.after)<<40) | (uint64_t(t.msiSeen)<<48) | (uint64_t(t.msiCheck)<<56),64);
        r->setProperty("SurfaceWifiAer",uint64_t(t.root.unc) | (uint64_t(t.ep.unc)<<32),64);
        r->setProperty("SurfaceWifiCorrected",uint64_t(t.root.cor) | (uint64_t(t.ep.cor)<<32),64);
        const unsigned have=!!t.root.caps.aer | (!!t.ep.caps.aer<<1) |
                            (!!t.root.caps.ras<<2) | (!!t.ep.caps.ras<<3);
        r->setProperty("SurfaceWifiHeader",uint64_t(t.root.at) | (uint64_t(t.ep.at)<<8) |
                       (uint64_t(t.root.header)<<16) | (uint64_t(t.ep.header)<<24) |
                       (uint64_t(have)<<32) | (uint64_t(t.root.traffic.valid)<<40) |
                       (uint64_t(t.ep.traffic.valid)<<48) | (uint64_t(t.aspm)<<56),64);
        const auto *a=t.root.traffic.delta,*b=t.ep.traffic.delta;
        r->setProperty("SurfaceWifiReads",uint64_t(a[0]) | (uint64_t(b[0])<<32),64);
        r->setProperty("SurfaceWifiData",uint64_t(a[1]) | (uint64_t(b[1])<<32),64);
        r->setProperty("SurfaceWifiEmpty",uint64_t(a[2]) | (uint64_t(b[2])<<32),64);
        r->setProperty("SurfaceWifiEvents",uint64_t(q.state) | (uint64_t(q.log)<<8) |
                       (uint64_t(q.point)<<16) | (uint64_t(q.kind)<<24) | (uint64_t(q.flags)<<32) |
                       (uint64_t(q.where)<<40) | (uint64_t(q.matched)<<48),64);
        r->setProperty("SurfaceWifiChanges",uint64_t(q.changes) | (uint64_t(t.sub)<<32),64);
    }
    void boardEvent(unsigned event,unsigned chip,unsigned board,int rc) {
        if (event<1 || event>M6BoardLegacy) return;
        boardEvents|=1u<<(event-1);
        // The QMI transaction may report a positive decoded byte count.
        // Keep the target IDs and record only negative errno as a failure.
        if (event==M6Target && rc>=0) { targetChip=chip; targetBoard=board; }
        if ((event>=M6BoardExact && event<=M6BoardMissing) || event==M6BoardLegacy) selection=event;
        if (rc<0 && !failPoint) { failPoint=event; boardError=unsigned(rc); }
        auto *r=IOService::getResourceService();
        if (!r) return;
        r->setProperty("SurfaceWifiTarget",uint64_t(targetChip) | (uint64_t(targetBoard)<<32),64);
        r->setProperty("SurfaceWifiBoardState",uint64_t(boardEvents) | (uint64_t(selection)<<16) |
                       (uint64_t(failPoint)<<24) | (uint64_t(boardError)<<32),64);
    }
    // The firmware validated this separate, identity-mapped device page.
    // When normal RAM cannot be proven readable, keep just the cursors.
    void prepareEvents() {
        auto &q=trace.events;
        const auto &e=ranges.probe;
        if (!M66Valid(&e,1) || e.v[M66_mmio_checked]!=3 || !e.v[M66_stable] ||
            e.v[M66_smmu]!=M66_MMIO || e.v[M66_sid]!=domain.sid || e.v[M66_idr0]!=r32(0) ||
            r32(0x20)!=13 || r32(0x24)!=13 || !q.layout(r64(0xa0)) ||
            !pageOne.open(M66_MMIO+0x10000,4096)) return;
        q.state=M6Trace::Events::Proven;
        const uint64_t addr=q.config&0x000fffffffffffe0ULL;
        const uint64_t low=addr&~16383ULL,bytes=((addr+(32u<<q.log)+16383)&~16383ULL)-low;
        M6Access a=M6CheckRam(&ranges,low,bytes,ramBase,ramSize,0);
        if (a.reason || a.nc || a.kind!=M6BootData) return;
        auto *desc=IOMemoryDescriptor::withPhysicalAddress(low,bytes,kIODirectionOut);
        if (!desc) return;
        eventsView=desc->createMappingInTask(kernel_task,0,kIOMapAnywhere|kIOMapCopybackCache|kIOMapReadOnly);
        desc->release();
        if (!eventsView || !eventsView->getVirtualAddress() || eventsView->getLength()<bytes) return;
        q.ring=reinterpret_cast<volatile const uint64_t *>(eventsView->getVirtualAddress()+addr-low);
    }
    void samplePath(unsigned point) {
        if (!owned || !domain.live || !link() || !point || point>M6Shutdown ||
            (trace.seen&(1u<<(point-1)))) return;
        auto &t=trace;
        if (point==M6Armed) {
            t.status(point,pciErrors());
            t.root.prepare(gDbi); t.ep.prepare(gCfg);
            t.sub=gCfg.r32(0x2c);
            linkSaved=gCfg.r32(kPcieCap+16)&3;
            // On this dedicated endpoint only. PCI-PM L1 bits are preserved.
            if (t.ep.caps.l1) {
                const unsigned off=t.ep.caps.l1+8,original=gCfg.r32(off);
                if (original!=~0u) {
                    t.aspm|=1;
                    l1Saved=original&12;
                    if (l1Saved) gCfg.w32(off,original&~12u);
                    if (!(gCfg.r32(off)&12)) t.aspm|=2;
                }
            }
        }
        if (point==M6MsiOn) {
            rootMsi=gDbi.r32(4)&7;
            if (!(gCfg.r32(kPcieCap+16)&3)) t.aspm|=4;
            const unsigned ctl=gCfg.r32(kMsiCap)>>16;
            t.msiCheck=(ctl&1) | ((gCfg.r32(kMsiCap+4)==gMsiAddr)<<1) |
                        ((!(gCfg.r32(kMsiCap+8)&65535))<<2) | (((ctl&128)==0)<<3);
        }
        if (point==M6Doorbell) {
            rootSubmit=gDbi.r32(4)&7;
            cardSubmit=gCfg.r32(4)&7;
            t.root.traffic.begin(gDbi,t.root.caps.ras,true);
            t.ep.traffic.begin(gCfg,t.ep.caps.ras,false);
        }
        const unsigned now=pciErrors();
        if (point!=M6Armed) t.status(point,now);
        t.root.sample(gDbi,point,boot.firstBus,gMsiAddr);
        t.ep.sample(gCfg,point,boot.firstBus,gMsiAddr);
        if (point==M6Response || point==M6Shutdown) {
            t.ep.traffic.end(gCfg,false,point==M6Response);
            t.root.traffic.end(gDbi,true,point==M6Response);
        }
        if (t.events.state && t.events.state<M6Trace::Events::Lost) {
            if (r64(0xa0)!=t.events.config || r32(0x24)!=13)
                t.events.state=M6Trace::Events::Unstable;
            else t.events.observe(pageOne,point,boot.firstBus,gMsiAddr);
        }
        // Observe only the dedicated MSI destination. Never interpret an
        // untouched sentinel as a delivered vector (vector 0 is valid).
        if (!t.msiSeen && gMsiAddr && mapped(gMsiAddr,4096)) {
            auto *p=reinterpret_cast<volatile uint32_t *>(address(gMsiAddr));
            __asm__ volatile("dc ivac, %0\n dsb sy" :: "r"(p) : "memory");
            if (*p<32) t.msiSeen=point;
        }
    }
    void publishBoot()
    {
        auto *r=IOService::getResourceService();
        if (!r) return;
        const auto &b=boot;
        r->setProperty("SurfaceMhiStatus",uint64_t(b.bhi) | (uint64_t(b.bhie)<<8) |
            (uint64_t(b.ee)<<16) | (uint64_t(b.state)<<24) | (uint64_t(b.pm)<<32) |
            (uint64_t(b.rejected)<<48) | (uint64_t(b.repaired)<<56),64);
        r->setProperty("SurfaceMhiLoad",uint64_t(b.first) | (uint64_t(b.image)<<16) |
            (uint64_t(b.polls)<<24) | (uint64_t(b.bootError)<<32),64);
        r->setProperty("SurfaceMhiRom",uint64_t(b.initial) | (uint64_t(b.final)<<32),64);
        r->setProperty("SurfaceMhiClock",uint64_t(b.elapsed) | (uint64_t(b.resets)<<32) |
            (uint64_t(initialSync)<<40) | (uint64_t(initialBlocks)<<48) | (uint64_t(initialCopy)<<56),64);
        r->setProperty("SurfaceMhiQueue",uint64_t(pendingCerror) | (uint64_t(pendingGerror)<<16),64);
        r->setProperty("SurfaceMhiDelivery",uint64_t(dmaMode) | (uint64_t(b.contexts)<<8) |
            (uint64_t(b.readback)<<16) | (uint64_t(b.tx)<<24) | (uint64_t(b.debug)<<32) |
            (uint64_t(pciBefore)<<40) | (uint64_t(pciRaised)<<48) | (uint64_t(evtState)<<56),64);
        r->setProperty("SurfaceMhiDetail",uint64_t(b.detail),64);
        publishPath(r);
        r->setProperty("SurfaceMhiTrace",uint64_t(b.seen) | (uint64_t(b.failed)<<16) |
            (uint64_t(b.error)<<32),64);
    }
    void recordBoot(unsigned event,int ret,unsigned ee,unsigned state,unsigned pm,unsigned status,unsigned code)
    {
        if (event==M6BootRom && !ret) samplePath(M6RomStable);
        if (event==M6BhiSubmit && !ret) samplePath(M6Submitted);
        if (event==M6BhiReply) samplePath(M6Response);
        if (iommu.va && domain.live) {
            pendingCerror|=(r32(0x9c)>>24)&127;
            pendingGerror|=(r32(0x60)^r32(0x64))&511;
            if (link()) pciRaised|=pciErrors()&~pciBefore;
            // PAGE_0 alias is optional. All-zero samples are inconclusive.
            const unsigned cursor=r32(0xa8);
            if (cursor!=evtStart) evtState=2;
            else if (cursor && !evtState) evtState=1;
        }
        boot.mark(event,ret,ee,state,pm,status,code,pNowMs());
        // No IOKit allocations between the doorbell and its response.
        if (event!=M6BhiSubmit || ret) publishBoot();
    }
    uint64_t base() const { return gPoolPa; }
    uint64_t size() const { return gPoolLen; }
    unsigned span() const { return kBarLen; }
    void delay() const { IOSleep(5); }
    unsigned reg(unsigned off) const { return gBar.r32(off); }
    uint8_t *address(uint64_t bus) const { return gPoolVa+(bus-gPoolPa); }
    bool online() const {
        return owned && domain.live && domain.checked && gBar.va && link() &&
               (gDbi.r32(4)&6)==6 && (gCfg.r32(4)&7)==6 && !(gCfg.r32(cap+4)&3) && domain.fixed(*this);
    }
    bool mapped(uint64_t bus,uint64_t len) const {
        if (!domain.live || !domain.checked || base()!=domain.dmaBase() ||
            !M6WifiPayload(bus,len,base(),size())) return false;
        if (dmaMode!=2) return true;
        const auto &m=domain.managed;
        return m.state==M6Private::Published && m.phase==3 && m.base==ranges.pool &&
               m.size==size() && domain.parent && domain.entry &&
               *domain.parent==(m.redirected ? domain.replacement : domain.origin) &&
               domain.same(domain.next) && domain.next[3]==m.base && m.covers(bus,len);
    }
    bool matches(uint64_t bus,unsigned offset,unsigned length) const {
        const uint8_t *data=nullptr;
        size_t count=0;
        return !pFwGet("amss.bin",&data,&count) && count==M6Mhi::bytes &&
               offset<=count && length<=count-offset && !memcmp(address(bus),data+offset,length);
    }
    void cleanData(uint64_t bus,unsigned n) const {
        // Host-owned, cache-line aligned buddy allocations. Drop the old
        // cache lines before readback and again before handing ownership off.
        const auto va=reinterpret_cast<uintptr_t>(address(bus));
        for (uintptr_t i=va;i<va+n;i+=64)
            __asm__ volatile("dc civac, %0" ::"r"(i) : "memory");
        __builtin_arm_dsb(0xf);
    }
    int limits(unsigned long long *low,unsigned long long *high)
    {
        if (!low || !high || !M6Mhi::window(base(),size())) return boot.reject(M6Mhi::Bounds);
        if (!owned || !link() || !gBar.va || !iommu.va || !domain.live ||
            (gCfg.r32(cap+4)&3) || M6WifiSlot(gCfg.r32(0x10),gCfg.r32(0x14))!=(window&511))
            return boot.reject(M6Mhi::Offline);
        // A controller reset can drop the endpoint command bits. Recheck
        // the installed domain while the requester is idle before rearming.
        if ((gCfg.r32(4)&7)!=6) {
            if ((gCfg.r32(4)&5) || !quiet() || !route()) return boot.reject(M6Mhi::Command);
            command(previous|6);
            boot.repaired=1;
        }
        if (!online() || !M6Mhi::validOffset(reg(0x28),span()) ||
            !M6Mhi::validOffset(reg(0x2c),span())) return boot.reject(M6Mhi::Command);
        *low=base()+M6_WIFI_CONTROL_BYTES;
        *high=base()+size()-1;
        return 0;
    }
    M6Ram ranges{};
    uint64_t ramBase=0, ramSize=0;
    IOMemoryMap *persistent[5]{},*views[4]{};
    unsigned privateGate=0, privateAccess=0;
    unsigned mappings=0, handoff=0, turnWait=0;
    unsigned refused=0, requestedWrite=0, requestedRole=0, rootCheck=0, queueCheck=0;
    M6Access policy{}, rootPolicy{}, queuePolicy{};
    unsigned r32(unsigned off) const { return iommu.r32(off); }
    uint64_t r64(unsigned off) const
    {
        uint64_t v=*reinterpret_cast<volatile uint64_t *>(iommu.va+off);
        __builtin_arm_dsb(0xf);
        return v;
    }
    bool quiet() const { return link() && !(gCfg.r32(4)&4) && !(gCfg.r32(kPcieCap+8)&(1u<<21)); }
    void pause() const { IODelay(10); }
    void submit(unsigned index) const { iommu.w32(0x98,index); }
    bool access(uint64_t pa,unsigned size,bool write,M6Access *out=nullptr)
    {
        const M6Access a=M6CheckRam(&ranges,pa,size,ramBase,ramSize,write);
        if (out) *out=a;
        if (domain.role==1) { rootCheck=a.reason; rootPolicy=a; }
        if (domain.role==2) { queueCheck=a.reason; queuePolicy=a; }
        if (domain.managed.state && a.reason && !privateAccess) privateAccess=domain.role|(a.reason<<8);
        if (!refused) {
            policy=a;
            requestedWrite=write;
            requestedRole=domain.role;
            refused=a.reason;
        }
        return !a.reason;
    }
    bool readable(uint64_t pa,unsigned size) { return access(pa,size,false); }
    bool allowed(uint64_t pa,unsigned size) { return access(pa,size,true); }
    volatile uint64_t *memory(uint64_t pa,unsigned size,IOMemoryMap *&slot,bool write)
    {
        M6Access a{};
        if (!access(pa,size,write,&a)) return nullptr;
        OSSafeReleaseNULL(slot);
        auto *d=IOMemoryDescriptor::withPhysicalAddress(pa,size,write?kIODirectionInOut:kIODirectionOut);
        if (!d) { refused=5; return nullptr; }
        const IOOptionBits cache=a.nc ? kIOMapWriteCombineCache : kIOMapCopybackCache;
        slot=d->createMappingInTask(kernel_task,0,kIOMapAnywhere | cache | (write?0:kIOMapReadOnly));
        d->release();
        if (!slot || !slot->getVirtualAddress() || slot->getLength()<size) { refused=6; return nullptr; }
        return reinterpret_cast<volatile uint64_t *>(slot->getVirtualAddress());
    }
    volatile uint64_t *map(uint64_t pa,unsigned size,bool write=true)
    {
        if (mappings>=5) return nullptr;
        return memory(pa,size,persistent[mappings++],write);
    }
    volatile uint64_t *view(uint64_t pa,unsigned size,unsigned slot)
    {
        return slot<4 ? memory(pa,size,views[slot],false) : nullptr;
    }
    void clean(volatile uint64_t *a,unsigned size) const
    {
        uintptr_t base=reinterpret_cast<uintptr_t>(a);
        for (uintptr_t i=base&~uintptr_t(63);i<base+size;i+=64)
            __asm__ volatile("dc cvac, %0" ::"r"(i) : "memory");
        __builtin_arm_dsb(0xf);
    }
    void recordDomain(IOService *r)
    {
        const auto &d=domain;
        const auto &s=d.existing;
        const auto &p=d.managed;
        r->setProperty("SurfaceWifiPrivate",uint64_t(privateGate) | (uint64_t(p.state)<<8) |
            (uint64_t(p.flags)<<16) | (uint64_t(p.passes)<<24) | (uint64_t(p.links)<<32) |
            (uint64_t(p.reason)<<48) | (uint64_t(p.phase)<<56),64);
        r->setProperty("SurfaceWifiPrivateAccess",uint64_t(privateAccess) |
            (uint64_t(d.dirty)<<16) | (uint64_t(p.tag!=0)<<17),64);
        // Numeric indices, offsets and counts only. Never publish a peer
        // descriptor, a VMID or a physical address.
        r->setProperty("SurfaceWifiConflict",uint64_t(p.detail) | (uint64_t(p.index)<<8) |
            (uint64_t(p.slot)<<20) | (uint64_t(p.spanAt)<<29) | (uint64_t(p.offset)<<34) |
            (uint64_t(p.copy!=nullptr)<<48) | (uint64_t(p.redirected)<<49),64);
        r->setProperty("SurfaceWifiBranches",uint64_t(p.rounded) | (uint64_t(p.shared)<<12) |
            (uint64_t(p.unique)<<24) | (uint64_t(p.duplicates)<<36) | (uint64_t(p.firstShared)<<48),64);
        r->setProperty("SurfaceWifiAlignment",uint64_t(p.firstRounded) |
            (uint64_t(p.firstOffset)<<12) | (uint64_t(p.firstSpan)<<26),64);
        if (iommu.va && d.qmask) {
            const unsigned prod=r32(0x98),cons=r32(0x9c);
            r->setProperty("SurfaceWifiCommand",uint64_t(prod&d.qmask) |
                (uint64_t(cons&d.qmask)<<20) | (uint64_t((cons>>24)&127)<<40) |
                (uint64_t((r32(0x60)^r32(0x64))&511)<<47) | (1ULL<<56),64);
        }
        r->setProperty("SurfaceWifiStage2",uint64_t(s.mode) | (uint64_t(s.error)<<8) |
            (uint64_t(s.direct)<<16) | (uint64_t(s.tg)<<24) | (uint64_t(s.sl)<<32) |
            (uint64_t(s.t0)<<40) | (uint64_t(s.ps)<<48) | (uint64_t(s.features)<<56),64);
        r->setProperty("SurfaceWifiLeaf",uint64_t(s.level) | (uint64_t(s.permissions)<<8) |
            (uint64_t(s.af)<<16) | (uint64_t(s.attribute)<<24) | (uint64_t(s.checks)<<32) |
            (uint64_t(s.verified>>20)<<40) | (uint64_t(s.output)<<48) | (uint64_t(s.first)<<56),64);
        r->setProperty("SurfaceWifiWalk",uint64_t(s.tables) | (uint64_t(s.scanned)<<16) |
            (uint64_t(s.candidates)<<32) | (uint64_t(s.best>>12)<<48),64);
        r->setProperty("SurfaceWifiMiss",uint64_t(s.gaps) | (uint64_t(s.denied)<<32),64);
        r->setProperty("SurfaceWifiPolicy",uint64_t(requestedRole) | (uint64_t(requestedWrite)<<8) |
            (uint64_t(policy.kind)<<16) | (uint64_t(policy.access)<<24) | (uint64_t(policy.pieces)<<32) |
            (uint64_t(rootCheck)<<48) | (uint64_t(queueCheck)<<56),64);
        r->setProperty("SurfaceWifiLayout",uint64_t(rootPolicy.kind) | (uint64_t(rootPolicy.access)<<8) |
            (uint64_t(queuePolicy.kind)<<16) | (uint64_t(queuePolicy.access)<<24),64);
        r->setProperty("SurfaceWifiMap",uint64_t(ranges.sealed) | (uint64_t(ranges.count)<<8) |
            (uint64_t(ranges.finalCount)<<24) | (uint64_t(ranges.divided)<<40),64);
        r->setProperty("SurfaceWifiPages",uint64_t(ranges.pages) | (uint64_t(ranges.ncPages)<<32),64);
        r->setProperty("SurfaceWifiProtection",uint64_t(ranges.readPages) |
            (uint64_t(ranges.deniedPages)<<32),64);
        r->setProperty("SurfaceWifiCheck",uint64_t(handoff) | (uint64_t(refused)<<8) |
            (uint64_t(d.visited)<<16) | (uint64_t(d.contexts)<<32) | (uint64_t(d.reassigned)<<48) |
            (uint64_t(d.checked)<<49),64);
        r->setProperty("SurfaceWifiDomain",uint64_t(d.step) | uint64_t(d.fmt)<<8 |
            uint64_t(d.width)<<16 | uint64_t(d.split)<<24 | uint64_t(d.span)<<32 |
            uint64_t(d.qlog)<<40 | uint64_t(d.previous)<<48 | uint64_t(d.flags)<<56,64);
        r->setProperty("SurfaceWifiSync",uint64_t(d.synced) | uint64_t(d.undo)<<8 |
            uint64_t(d.blocks)<<16 | uint64_t(d.cause)<<24 | uint64_t(d.fresh)<<32 |
            uint64_t(d.live)<<33 | uint64_t(d.model)<<34,64);
    }
    // Require the live boot's handoff, no pending transactions, and no
    // active extended addressing capabilities before changing an existing STE.
    bool privateReady()
    {
        privateGate=1;
        unsigned token=0,crc=0;
        if (!PE_parse_boot_argn("m66-id",&token,sizeof(token)) ||
            !PE_parse_boot_argn("m66-crc",&crc,sizeof(crc)) ||
            token!=ranges.probe.v[M66_session] || crc!=ranges.probe.v[127] ||
            ranges.probe.v[M66_window]!=window) return false;
        privateGate=2;
        if (!quiet() || (gCfg.r32(4)&7) || gCfg.r32(0x10)!=ranges.probe.v[M66_bar_lo] ||
            gCfg.r32(0x14)!=ranges.probe.v[M66_bar_hi] || (gCfg.r32(cap+4)&3)) return false;
        privateGate=3;
        unsigned pos=0x100;
        for (unsigned count=0;pos;++count) {
            if (count>=128 || (pos&3) || pos<0x100 || pos>0xffc) return false;
            const unsigned h=gCfg.r32(pos),kind=h&65535;
            if (h==0xffffffffu) return false;
            if (!h) break;
            if (kind==0xf || kind==0x13 || kind==0x1b) {
                if (pos>0xff8) return false;
                const unsigned mask=kind==0xf ? 1u<<31 : kind==0x13 ? 1u : 1u<<16;
                if (gCfg.r32(pos+4)&mask) return false;
            }
            pos=h>>20;
        }
        privateGate=4;
        return true;
    }
    bool prepareDomain(uint64_t pa,unsigned bytes)
    {
        if (ranges.magic!=M6_RAM_MAGIC || ranges.pool!=pa || ranges.bytes!=bytes ||
            !ranges.count || ranges.count>M6_RAM_RUNS) { progress(8,4); return false; }
        uint64_t control=0;
        auto *tables=static_cast<uint64_t *>(pDmaAlloc(M6Smmu::block,&control));
        if (!tables || tables!=reinterpret_cast<uint64_t *>(gPoolVa) || control!=pa) {
            progress(9,5); return false;
        }
        // The internal disk comes first where there is one, and one of the two is at the SMMU's queue at a time. Neither wait is for ever.
        surface6::PlatformClient platform{};
        surface6::Shared *shared=platform.find(0) ? platform.shared() : nullptr;
        surface6::SmmuTurn *turn=shared ? &shared->smmu : nullptr;
        for (; turn && turnWait<3000 && __atomic_load_n(&turn->expected,__ATOMIC_ACQUIRE); ++turnWait) IOSleep(1);
        for (unsigned i=0;turn && !turn->take();++i) {
            if (i==2000) { platform.close(); progress(8,6); return false; }
            IOSleep(1);
        }
        if (turn && turn->left) {
            domain.left=turn->left&~surface6::SmmuTurn::known;
            domain.other=turn->branch[surface6::SmmuTurn::Disk];
        }
        bool installed=domain.install(*this,tables,pa,bytes,privateReady() ? &ranges : nullptr);
        for (auto &v : views) { OSSafeReleaseNULL(v); }
        if (!installed) stop(8,0x100|domain.step);
        if (turn) turn->give(surface6::SmmuTurn::Card,installed && domain.managed.redirected ? pa+M6Private::copyAt : 0,
                             domain.qmask ? r32(0x98)&domain.qmask : r32(0x98));
        platform.close();
        if (!installed) return false;
        // pDmaAlloc, pDmaMap, MHI vectors and the MSI sink share this bus base.
        gPoolPa=domain.dmaBase();
        dmaMode=domain.existing.mode ? 1 : domain.managed.state==M6Private::Published ? 2 : 3;
        if (domain.existing.mode && domain.existing.attribute!=15) gDmaFlush=1;
        return true;
    }
    void progress(unsigned step, unsigned err = 0)
    {
        auto *r = IOService::getResourceService();
        if (!r) return;
        status = step;
        recordDomain(r);
        r->setProperty("SurfaceWlanSetup",uint64_t(step) | uint64_t(err)<<32,64);
        r->setProperty("SurfaceWlanDetails",uint64_t(files) | uint64_t(gate)<<8 |
                       uint64_t(idbits)<<16 | uint64_t(mmu)<<24 | uint64_t(mhi)<<32,64);
    }
    bool load(unsigned index,const char *name,unsigned size,const char *hash)
    {
        char path[128];
        snprintf(path,sizeof(path),"/System/Volumes/Data/usr/local/share/surface-wifi/%s",name);
        vfs_context_t ctx=vfs_context_kernel();
        vnode_t vp=nullptr;
        int err=vnode_open(path,FREAD,0,VNODE_LOOKUP_NOFOLLOW_ANY,&vp,ctx);
        if (err) { progress(3,err); return false; }
        struct vnode_attr va;
        VATTR_INIT(&va);
        VATTR_WANTED(&va,va_uid);
        VATTR_WANTED(&va,va_mode);
        VATTR_WANTED(&va,va_data_size);
        VATTR_WANTED(&va,va_nlink);
        err=vnode_getattr(vp,&va,ctx);
        if (!err && (!vnode_isreg(vp) || !VATTR_IS_SUPPORTED(&va,va_uid) || va.va_uid ||
            !VATTR_IS_SUPPORTED(&va,va_mode) || (va.va_mode & 022) ||
            !VATTR_IS_SUPPORTED(&va,va_data_size) || va.va_data_size!=size ||
            !VATTR_IS_SUPPORTED(&va,va_nlink) || va.va_nlink!=1)) err=EINVAL;
        uint8_t *data = const_cast<uint8_t *>(gAddon)+gAddonLen;
        if (!err) {
            int residual = 0;
            err=vn_rdwr(UIO_READ,vp,(char *)data,int(size),0,UIO_SYSSPACE,0,
                        vfs_context_ucred(ctx),&residual,vfs_context_proc(ctx));
            if (!err && residual) err=EIO;
        }
        vnode_close(vp,FREAD,ctx);
        if (err) { progress(3,err); return false; }
        SHA256_CTX sha;
        uint8_t digest[32];
        SHA256_Init(&sha);
        SHA256_Update(&sha,data,size);
        SHA256_Final(digest,&sha);
        const char *hex="0123456789abcdef";
        for (unsigned i=0;i<32;++i) {
            if (hex[digest[i]>>4]!=hash[2*i] || hex[digest[i]&15]!=hash[2*i+1]) {
                progress(4,index+1); return false;
            }
        }
        AddonEntry e{};
        strlcpy(e.name,name,sizeof(e.name));
        e.off=gAddonLen;
        e.size=size;
        memcpy(const_cast<uint8_t *>(gAddon)+24+index*sizeof(e),&e,sizeof(e));
        gAddonLen+=size;
        gAddonCount++;
        files|=1u<<index;
        return true;
    }
    bool firmware()
    {
        constexpr unsigned allocation=256+6090816+3055432+299660;
        gAddon=static_cast<uint8_t *>(IOMallocData(allocation));
        if (!gAddon) { progress(3,ENOMEM); return false; }
        gAddonLen=256;
        if (load(0,"amss.bin",6090816,"43aadfd3df887f27de74020273aee484bac6a31dd53068f91baf2a9b094d6a68") &&
            load(1,"board-2.bin",3055432,"1480382c72a15c07bfd49881e50260150418f40459955662921e42198ec0d3ee") &&
            load(2,"m3.bin",299660,"0e72f44df7defc269fe92dcea25d4d409046c04b77d41c510c52879b3dfc1055")) return true;
        IOFreeData(const_cast<uint8_t *>(gAddon),allocation);
        gAddon=nullptr;
        gAddonCount=0;
        return false;
    }
    // rc28. The files are on the Data volume. Until rc27 the SAM's ten seconds
    // of sleep had always seen to it that it was mounted before this driver
    // started. The driver's own thread waits for it now, two minutes at most, and
    // gives a volume that has just been mounted five tries.
    bool files_ready()
    {
        for (unsigned i=0,tries=0;i<1200 && tries<5;++i) {
            if (surface6::DataVolume::mounted()) {
                files=0;
                if (firmware()) { surface6::milestone("SurfaceAtFirmware"); return true; }
                ++tries;
                IOSleep(400);
            }
            IOSleep(100);
        }
        return false;
    }
    static unsigned capability(const Map &dev,unsigned id)
    {
        if (!(dev.r32(4)&(1u<<20))) return 0;
        unsigned pos=dev.r32(0x34)&255;
        uint64_t seen=0;
        while (pos>=64 && pos<=252 && !(pos&3)) {
            const auto bit=1ULL<<(pos/4);
            if (seen & bit) return 0;
            seen|=bit;
            const auto h=dev.r32(pos);
            if ((h&255)==id) return pos;
            pos=(h>>8)&255;
        }
        return 0;
    }
    // Whether the link to the card may rest while nothing goes over it (ASPM L1, with the deeper kinds of it that the firmware has set up at both ends
    // and samplePath(M6Armed) takes away at the card). The driver starts without (x1e_wifi_link_look). The port first,
    // and the other way round on the way back. The upper half of the port's word has bits that are cleared by a 1, so it is written as 0.
    unsigned linkRests=0;
    bool linkRest(bool on)
    {
        if (!owned || !link()) return false;
        const unsigned port=gDbi.r32(0x80), card=gCfg.r32(kPcieCap+16), l1=trace.ep.caps.l1;
        if (port==~0u || card==~0u || !(gDbi.r32(0x7c)>>11&1) || !(gCfg.r32(kPcieCap+12)>>11&1)) return false;
        if (on) {
            if (l1 && l1Saved) gCfg.w32(l1+8,gCfg.r32(l1+8)|l1Saved);
            gDbi.w32(0x80,(port&0xfffc)|2);
            bCfgWrite(kPcieCap+16,2,(card&0xfffc)|2);
        } else {
            bCfgWrite(kPcieCap+16,2,card&0xfffc);
            gDbi.w32(0x80,port&0xfffc);
            if (l1 && l1Saved) gCfg.w32(l1+8,gCfg.r32(l1+8)&~12u);
        }
        const bool good=(gDbi.r32(0x80)&3)==(on ? 2u : 0u) && (gCfg.r32(kPcieCap+16)&3)==(on ? 2u : 0u);
        linkRests=good && on;
        return good;
    }
    bool link() const
    {
        const unsigned l=gDbi.r32(0x80)>>16;
        return (l&0x2800)==0x2000 && (l&0x3f0) && (l&15) &&
               (gDbi.r32(0x18)&0xffffff)==0x10100 && gCfg.r32(0)==0x110717cb;
    }
    bool route()
    {
        const auto cr=iommu.r32(0x20), ack=iommu.r32(0x24), gbpa=iommu.r32(0x44);
        idbits=iommu.r32(4)&63;
        mmu=(cr&31) | ((gbpa>>15)&32) | ((gbpa>>25)&64);
        gate=M6DmaGate(idbits,cr,ack,gbpa);
        // Rewalk the entire selected window, including before bus mastering.
        bool ok=gate==2 && (!domain.step || domain.valid(*this));
        for (auto &v : views) { OSSafeReleaseNULL(v); }
        return ok;
    }
    bool dma()
    {
        const unsigned bytes=M6PoolSize(window);
        const uint64_t pa=uint64_t((window>>16)&255)<<24;
        auto *chosen=IORegistryEntry::fromPath("/chosen",gIODTPlane);
        OSData *prop=chosen ? OSDynamicCast(OSData,chosen->getProperty("dram-base")) : nullptr;
        uint64_t base=0;
        if (prop && prop->getLength()==8) memcpy(&base,prop->getBytesNoCopy(),8);
        ramBase=base;
        prop=chosen ? OSDynamicCast(OSData,chosen->getProperty("dram-size")) : nullptr;
        if (prop && prop->getLength()==8) memcpy(&ramSize,prop->getBytesNoCopy(),8);
        OSSafeReleaseNULL(chosen);
        if (!bytes || base<0x100000000ULL || !ramSize || base>=(1ULL<<40) || ramSize>(1ULL<<40)-base) { progress(7,bytes ? 2 : 1); return false; }
        if (!iommu.open(0x15480000,4096) || !route()) { progress(8,gate); return false; }
        auto *md=IOMemoryDescriptor::withPhysicalAddress(pa,bytes,kIODirectionInOut);
        if (!md) { progress(9,1); return false; }
        gPoolMap=md->createMappingInTask(kernel_task,0,kIOMapAnywhere|kIOMapCopybackCache);
        md->release();
        if (!gPoolMap || !gPoolMap->getVirtualAddress() || gPoolMap->getLength()<bytes) {
            progress(9,2); return false;
        }
        gPoolVa=reinterpret_cast<uint8_t *>(gPoolMap->getVirtualAddress());
        gPoolLen=bytes; gPoolPa=pa;
        memcpy(&ranges,gPoolVa,sizeof(ranges));
        handoff=1;
        if (!M6RamValid(&ranges,pa,bytes,ramBase,ramSize)) { progress(7,3); return false; }
        handoff=2;
        if (!poolTail("Surface dedicated DMA32")) { progress(9,3); return false; }
        if (!prepareDomain(pa,bytes)) return false;
        // A private page absorbs MSI writes in software polling mode.
        uint64_t bus=0;
        if (!pDmaAlloc(4096,&bus) || bus<gPoolPa+M6Smmu::block || bus+4096>gPoolPa+bytes || (bus&4095)) {
            stop(9,4); return false;
        }
        gMsiAddr=uint32_t(bus);
        *reinterpret_cast<uint32_t *>(address(bus))=~0u;
        cleanData(bus,64);
        prepareEvents();
        return true;
    }
    void command(uint16_t bits)
    {
        *reinterpret_cast<volatile uint16_t *>(gCfg.va+4)=bits;
        __asm__ volatile("dsb sy" ::: "memory");
    }
    uint16_t previous=0;
    bool owned=false;
    void stop(unsigned step,unsigned error)
    {
        if (owned && gCfg.va && gCfg.r32(0)==0x110717cb) {
            if (trace.seen && link()) {
                if (linkRests) (void)linkRest(false);
                samplePath(M6Shutdown);
                pciRaised|=trace.raised;
                publishBoot();
                if (l1Saved && trace.ep.caps.l1) {
                    const unsigned off=trace.ep.caps.l1+8,v=gCfg.r32(off);
                    if (v!=~0u) gCfg.w32(off,(v&~12u)|l1Saved);
                }
                unsigned l=gCfg.r32(kPcieCap+16);
                if (l!=~0u && (l&3)!=linkSaved)
                    bCfgWrite(kPcieCap+16,2,(l&~3u)|linkSaved);
            }
            command(previous);
            if (uint16_t(gCfg.r32(4))!=previous) error|=0x80000000;
        }
        owned=false;
        if (!trace.forward.restore(gDbi)) error|=0x20000000;
        if (trace.forward.action) publishBoot();
        trace.events.ring=nullptr;
        OSSafeReleaseNULL(eventsView);
        OSSafeReleaseNULL(pageOne.map);
        pageOne.va=nullptr;
        if ((domain.dirty || domain.existing.mode) && !domain.restore(*this)) error|=0x40000000;
        progress(step,error);
    }
    bool prepare()
    {
        progress(1);
        if (!PE_parse_boot_argn("m6-win",&window,sizeof(window)) ||
            !PE_parse_boot_argn("m6-net",&proof,sizeof(proof)) || !(window&511) ||
            (window&0xc000)!=0xc000 || (proof&0x300040)!=0x100000 || (proof&15)<6) {
            progress(2); return false;
        }
        if (!files_ready()) return false;
        if (!gDbi.open(0x780000000ULL,4096) || gDbi.r32(0)!=0x012017cb ||
            capability(gDbi,16)!=0x70 || !gCfg.open(0x780100000ULL,4096) || !link()) {
            progress(5,1); return false;
        }
        unsigned lo=gCfg.r32(0x10), hi=gCfg.r32(0x14);
        cap=capability(gCfg,1);
        previous=uint16_t(gCfg.r32(4));
        if (M6WifiSlot(lo,hi)!=(window&511) || (previous&7) ||
            !cap || cap>0xf8 || (gCfg.r32(cap+4)&3) ||
            capability(gCfg,5)!=kMsiCap || capability(gCfg,16)!=kPcieCap ||
            ((gCfg.r32(kMsiCap)>>16)&0x8f)!=10) { progress(5,2); return false; }
        gCfgLock=IOSimpleLockAlloc();
        if (!gCfgLock || !gBar.open((uint64_t(hi)<<32)|(lo&~15u),kBarLen)) {
            progress(6,1); return false;
        }
        if (!dma()) return false;
        if (!link() || !route() || uint16_t(gCfg.r32(4))!=previous || gCfg.r32(0x10)!=lo || gCfg.r32(0x14)!=hi) {
            stop(10,gate); return false;
        }
        owned=true;
        command(previous|2);
        if (uint16_t(gCfg.r32(4))!=(previous|2)) { stop(11,1); return false; }
        auto len=gBar.r32(0), ver=gBar.r32(8), sts=gBar.r32(0x48);
        mhi=(sts&0xff05);
        if (len<0x4c || len>kBarLen || !ver || ver==UINT32_MAX || (sts&4) || !route()) {
            stop(11,2); return false;
        }
        M6Trace::Caps functions{};
        const bool dedicated=domain.live && domain.checked && quiet() && (gCfg.r32(4)&7)==2 &&
            ((gCfg.r32(12)>>16)&255)==0 && (gCfg.r32(8)>>24)==2 &&
            functions.discover(gCfg) && !functions.virtualFunctions && privateGate==4;
        if (!trace.forward.enable(gDbi,dedicated) || !link() || !route() || !quiet()) {
            stop(11,4); return false;
        }
        command(previous|6);
        if (uint16_t(gCfg.r32(4))!=(previous|6)) { stop(11,3); return false; }
        pciBefore=pciErrors();
        evtStart=r32(0xa8);
        samplePath(M6Armed);
        initialSync=domain.synced;
        initialBlocks=domain.blocks;
        initialCopy=domain.managed.redirected;
        publishBoot();
        progress(12);
        return true;
    }
    void snapshot(unsigned phase, unsigned code, unsigned scans, unsigned bss,
                  unsigned connection, unsigned connected, unsigned attached)
    {
        auto *r=IOService::getResourceService();
        if (!r) return;
        r->setProperty("SurfaceWifiUsage",uint64_t(gPoolPeak>>10) | (uint64_t(gPoolFails)<<32),64);
        const auto &s=gSurfaceScans;
        r->setProperty("SurfaceWlanOpen",s.pair(s.opened,s.selected),64);
        r->setProperty("SurfaceWlanPath",s.pair(s.dispatched,s.fallback),64);
        r->setProperty("SurfaceWlanReject",s.pair(s.rejected,s.lastError),64);
        r->setProperty("SurfaceWlanList",s.pair(s.records,s.lists),64);
        r->setProperty("SurfaceWlanMax",s.pair(s.longest,s.empty),64);
        r->setProperty("SurfaceWlanSkip",s.pair(s.skipped,s.requests),64);
        r->setProperty("SurfaceWlanFault",s.pair(s.faults,s.lastFault),64);
        r->setProperty("SurfaceWlanNotify",s.pair(s.updates,s.done),64);
        r->setProperty("SurfaceWlanAssoc",s.pair(s.joins,s.accepted),64);
        r->setProperty("SurfaceWlanLink",s.pair(s.linked,s.lost),64);
        r->setProperty("SurfaceWlanResult",s.pair(s.outcome,s.eventError),64);
        const auto &t=gSurfaceTimes;
        r->setProperty("SurfaceWlanUp",s.pair(t.up,t.posts),64);
        r->setProperty("SurfaceWlanWay",s.pair(t.join,t.link),64);
        r->setProperty("SurfaceWlanKnown",s.pair(t.error,t.mac),64);
        r->setProperty("SurfaceWlanAir",s.pair(t.scans,t.channels),64);
        r->setProperty("SurfaceWlanAirTime",s.pair(t.air,t.airMost),64);
        r->setProperty("SurfaceWlanWait",s.pair(t.wait,t.waitMost),64);
        r->setProperty("SurfaceWlanCountry",s.pair(t.country,t.spared),64);
        char nation[3]={};
        nw_wifi_channels_get(nullptr,0,nation);
        gSurfaceTimes.known=surface6::WifiCountry::letter(uint8_t(nation[0]));
        r->setProperty("SurfaceWlanNation",uint64_t(t.known&1) | (uint64_t(t.named&255)<<8) | (uint64_t(t.votes&255)<<16) |
                       (uint64_t(t.networks&255)<<24) | (uint64_t(t.told&65535)<<32) | (uint64_t(t.later&65535)<<48),64);
        r->setProperty("SurfaceWlanRun",uint64_t(phase)|uint64_t(code)<<32,64);
        r->setProperty("SurfaceWlanScan",uint64_t(scans)|uint64_t(bss)<<32,64);
        r->setProperty("SurfaceWlanClient",uint64_t(connection)|(uint64_t(connected)<<32)|
                       (uint64_t(attached)<<33)|(uint64_t(server)<<34),64);
    }
};
static SurfaceRadio surfaceRadio{};
static int surfaceReady(struct sysctl_oid *,void *,int,struct sysctl_req *req)
{
    unsigned ready=__atomic_load_n(&surfaceRadio.running,__ATOMIC_ACQUIRE);
    return SYSCTL_OUT(req,&ready,sizeof(ready));
}
SYSCTL_OID_MANUAL(_debug,OID_AUTO,surface_wifi_ready,CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_LOCKED,
                  nullptr,0,surfaceReady,"I","Surface WLAN control ready");
