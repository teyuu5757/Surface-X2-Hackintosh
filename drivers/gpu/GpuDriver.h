// SPDX-License-Identifier: MIT
// 26C60, Surface 2076. This worker is independent of display matching and
// the SAM polling loop. A journal that keeps every line gates each step; since
// rc29 it may still be in memory when the GPU starts.
#pragma once
#include <IOKit/IOBufferMemoryDescriptor.h>
#include "GpuImages.h"
#include "GpuTrial.h"
#include "GpuScale.h"
#include "GpuLadder.h"
#include "../../platform/Aoss.h"
#include "../../platform/DataNote.h"
#include "../../platform/Shared.h"
#include "../../platform/Timeline.h"
#include "ScanStore.h"
#include "../display/DisplayStats.h"

namespace m7 {
struct Wired {
    IOBufferMemoryDescriptor *md=nullptr;
    uint8_t *data=nullptr;
    bool prepared=false;
    bool allocate(unsigned size) {
        md=IOBufferMemoryDescriptor::withOptions(
            static_cast<IOOptionBits>(kIOMemoryKernelUserShared)|kIODirectionInOut,size,page);
        if (!md || md->getLength()!=size) return false;
        prepared=md->prepare(kIODirectionInOut)==kIOReturnSuccess;
        if (!prepared) return false;
        data=static_cast<uint8_t *>(md->getBytesNoCopy());
        return data && !(reinterpret_cast<uintptr_t>(data)&4095);
    }
    void *ptr(unsigned off) {return data+off;}
    uint64_t phys(unsigned off) {
        IOByteCount length=0;
        auto addr=md->getPhysicalSegment(off,&length,kIOMemoryMapperNone);
        return length>=page ? uint64_t(addr):0;
    }
    bool release() {
        if (prepared && md->complete(kIODirectionInOut)!=kIOReturnSuccess) return false;
        OSSafeReleaseNULL(md);
        data=nullptr; prepared=false;
        return true;
    }
};

// rc29. The GPU now starts while the SAM's UART, Bluetooth and touch take their
// clocks: its own vote is in the same page, and has to be another word.
static_assert(surface6::ClockVotes::offset[0]!=0x38 && surface6::ClockVotes::offset[1]!=0x38 &&
              surface6::ClockVotes::offset[2]!=0x38 && surface6::ClockVotes::words==3);
struct Device {
    surface6::Window regs, iommu, gate, vote, cc, db, heat, heatRom;
    sam::Journal journal{};
    unsigned facts=0,session=0,scm=0,first=0,step=0;
    unsigned scmStatus=0,available=0,fuses=0;
    bool display=false, cleanStop=false;
    CursorLayer *layer=nullptr;
    Broker *broker=nullptr;
    Broker *liveBroker() {return broker;}
    unsigned initialMoves=0,initialHides=0;
    // rc29. ALONE: the GPU started without a lit display and without a volume
    // for its journal. ATTACHED: the display's own scanout, looked at once the
    // display is lit; a try that fails is repeated after a second, four times.
    bool alone=false;
    unsigned began=0;           // rc30: when the GPU's service started, in milliseconds of uptime
    void *owner=nullptr;        // 27.3-0.0.16: the IOService whose worker this is (SurfaceGPU.cpp)
    unsigned attached=0,tries=0,tryAt=0;
    FirstLight light={};
    unsigned firstTransfer=0;
    // Of the worker thread. Its deepest calls are the synchronous journal writes.
    StackGauge gauge{};
    bool streamSample(const Broker &b,const Progress &p,unsigned event,unsigned tail) {
        const auto &d=b.dpu;
        static const unsigned none[10]{};
        const auto *w=b.trace.data ? b.trace.data->wsStats:none;
        const auto &u=d.paths[0], &v=d.paths[1];
        const auto *fw=b.frontWS,*fa=b.frontApp;
        journal.line("M7 shader event=%u issued=%u wsok=%u appok=%u textured=%u over=%u gpuus=%u targetbytes=%llu "
                     "wps=%u wvs=%u wfs=%u wstate=%u wbound=%u wbusy=%u wcommit=%u wskip=%u "
                     "aps=%u avs=%u afs=%u astate=%u abound=%u abusy=%u acommit=%u askip=%u program=%u batch=%u yield=%u copykib=%u\n",
            event,p.layerIssued,p.layerWS,p.layerApp,p.layerTextured,p.layerOver,p.layerTime,
            (unsigned long long)p.layerBytes,
            Broker::read(fw[0]),Broker::read(fw[1]),Broker::read(fw[2]),Broker::read(fw[3]),
            Broker::read(fw[4]),Broker::read(fw[5]),Broker::read(fw[6]),Broker::read(fw[7]),
            Broker::read(fa[0]),Broker::read(fa[1]),Broker::read(fa[2]),Broker::read(fa[3]),
            Broker::read(fa[4]),Broker::read(fa[5]),Broker::read(fa[6]),Broker::read(fa[7]),p.programs,
            p.batches,p.yields,p.batchKiB);
        journal.line("M7 direct event=%u passes=%u loads=%u fills=%u images=%u stores=%u movedbytes=%llu keptkib=%u gpuus=%u checked=%u bad=%u off=%u rescued=%u denied=%u reasons=%u chains=%u chained=%u same=%u single=%u\n",
            event,p.directs,p.loads,p.fillsLayer,p.images,p.layerStores,(unsigned long long)p.directBytes,p.directKiB,p.directUs,p.directChecked,
            p.directBad,p.directOff,p.rescued,p.directDenied,p.directWhy,
            p.chains,p.chained,p.chainChecked,p.chainOff);
        journal.line("M7 airws event=%u reader=%u function=%u constants=%u raster=%u depth=%u format=%u blend=%u multi=%u vdata=%u vparse=%u vlower=%u fdata=%u fparse=%u flower=%u setup=%u publish=%u eligible=%u special=%u packed=%u passreject=%u deferred=%u opreject=%u drawreject=%u retry=%u\n",
            event,Broker::read(fw[8]),Broker::read(fw[9]),Broker::read(fw[10]),Broker::read(fw[11]),
            Broker::read(fw[12]),Broker::read(fw[13]),Broker::read(fw[14]),Broker::read(fw[15]),
            Broker::read(fw[16]),Broker::read(fw[17]),Broker::read(fw[18]),Broker::read(fw[19]),
            Broker::read(fw[20]),Broker::read(fw[21]),Broker::read(fw[22]),Broker::read(fw[23]),
            Broker::read(fw[24]),Broker::read(fw[25]),Broker::read(fw[26]),Broker::read(fw[27]),
            Broker::read(fw[28]),Broker::read(fw[29]),Broker::read(fw[30]),Broker::read(fw[31]));
        journal.line("M7 airapp event=%u reader=%u function=%u constants=%u raster=%u depth=%u format=%u blend=%u multi=%u vdata=%u vparse=%u vlower=%u fdata=%u fparse=%u flower=%u setup=%u publish=%u eligible=%u special=%u packed=%u passreject=%u deferred=%u opreject=%u drawreject=%u retry=%u\n",
            event,Broker::read(fa[8]),Broker::read(fa[9]),Broker::read(fa[10]),Broker::read(fa[11]),
            Broker::read(fa[12]),Broker::read(fa[13]),Broker::read(fa[14]),Broker::read(fa[15]),
            Broker::read(fa[16]),Broker::read(fa[17]),Broker::read(fa[18]),Broker::read(fa[19]),
            Broker::read(fa[20]),Broker::read(fa[21]),Broker::read(fa[22]),Broker::read(fa[23]),
            Broker::read(fa[24]),Broker::read(fa[25]),Broker::read(fa[26]),Broker::read(fa[27]),
            Broker::read(fa[28]),Broker::read(fa[29]),Broker::read(fa[30]),Broker::read(fa[31]));
        journal.line("M7 pipews event=%u nofs=%u dsdecl=%u mrtdecl=%u masked=%u srgb=%u floatfmt=%u otherfmt=%u dsactive=%u rtactive=%u attachment=%u loaded=%u replayed=%u queued=%u queueok=%u busy=%u partial=%u\n",
            event,Broker::read(b.stagesWS[0]),Broker::read(b.stagesWS[1]),Broker::read(b.stagesWS[2]),Broker::read(b.stagesWS[3]),
            Broker::read(b.stagesWS[4]),Broker::read(b.stagesWS[5]),Broker::read(b.stagesWS[6]),Broker::read(b.stagesWS[7]),
            Broker::read(b.stagesWS[8]),Broker::read(b.stagesWS[9]),Broker::read(b.stagesWS[10]),Broker::read(b.stagesWS[11]),
            Broker::read(b.stagesWS[12]),Broker::read(b.stagesWS[13]),Broker::read(b.stagesWS[14]),Broker::read(b.stagesWS[15]));
        journal.line("M7 pipeapp event=%u nofs=%u dsdecl=%u mrtdecl=%u masked=%u srgb=%u floatfmt=%u otherfmt=%u dsactive=%u rtactive=%u attachment=%u loaded=%u replayed=%u queued=%u queueok=%u busy=%u partial=%u\n",
            event,Broker::read(b.stagesApp[0]),Broker::read(b.stagesApp[1]),Broker::read(b.stagesApp[2]),Broker::read(b.stagesApp[3]),
            Broker::read(b.stagesApp[4]),Broker::read(b.stagesApp[5]),Broker::read(b.stagesApp[6]),Broker::read(b.stagesApp[7]),
            Broker::read(b.stagesApp[8]),Broker::read(b.stagesApp[9]),Broker::read(b.stagesApp[10]),Broker::read(b.stagesApp[11]),
            Broker::read(b.stagesApp[12]),Broker::read(b.stagesApp[13]),Broker::read(b.stagesApp[14]),Broker::read(b.stagesApp[15]));
        journal.line("M7 routews event=%u thin=%u fat=%u wrapped=%u nodata=%u noair=%u badlib=%u noentry=%u wrongstage=%u duplicate=%u badrange=%u badhash=%u badbc=%u vs=%u fs=%u halfps=%u narrowps=%u badtarget=%u badshape=%u badview=%u texture=%u sampler=%u matrix=%u indices=%u vertex=%u fragment=%u readback=%u mixed=%u instance=%u badattr=%u source=%u packed8=%u halfok=%u\n",
            event,Broker::read(b.routeWS[0]),Broker::read(b.routeWS[1]),Broker::read(b.routeWS[2]),Broker::read(b.routeWS[3]),
            Broker::read(b.routeWS[4]),Broker::read(b.routeWS[5]),Broker::read(b.routeWS[6]),Broker::read(b.routeWS[7]),
            Broker::read(b.routeWS[8]),Broker::read(b.routeWS[9]),Broker::read(b.routeWS[10]),Broker::read(b.routeWS[11]),
            Broker::read(b.routeWS[12]),Broker::read(b.routeWS[13]),Broker::read(b.routeWS[14]),Broker::read(b.routeWS[15]),
            Broker::read(b.routeWS[16]),Broker::read(b.routeWS[17]),Broker::read(b.routeWS[18]),Broker::read(b.routeWS[19]),
            Broker::read(b.routeWS[20]),Broker::read(b.routeWS[21]),Broker::read(b.routeWS[22]),Broker::read(b.routeWS[23]),
            Broker::read(b.routeWS[24]),Broker::read(b.routeWS[25]),Broker::read(b.routeWS[26]),Broker::read(b.routeWS[27]),
            Broker::read(b.routeWS[28]),Broker::read(b.routeWS[29]),Broker::read(b.routeWS[30]),p.halfWS);
        journal.line("M7 routeapp event=%u thin=%u fat=%u wrapped=%u nodata=%u noair=%u badlib=%u noentry=%u wrongstage=%u duplicate=%u badrange=%u badhash=%u badbc=%u vs=%u fs=%u halfps=%u narrowps=%u badtarget=%u badshape=%u badview=%u texture=%u sampler=%u matrix=%u indices=%u vertex=%u fragment=%u readback=%u mixed=%u instance=%u badattr=%u source=%u packed8=%u halfok=%u\n",
            event,Broker::read(b.routeApp[0]),Broker::read(b.routeApp[1]),Broker::read(b.routeApp[2]),Broker::read(b.routeApp[3]),
            Broker::read(b.routeApp[4]),Broker::read(b.routeApp[5]),Broker::read(b.routeApp[6]),Broker::read(b.routeApp[7]),
            Broker::read(b.routeApp[8]),Broker::read(b.routeApp[9]),Broker::read(b.routeApp[10]),Broker::read(b.routeApp[11]),
            Broker::read(b.routeApp[12]),Broker::read(b.routeApp[13]),Broker::read(b.routeApp[14]),Broker::read(b.routeApp[15]),
            Broker::read(b.routeApp[16]),Broker::read(b.routeApp[17]),Broker::read(b.routeApp[18]),Broker::read(b.routeApp[19]),
            Broker::read(b.routeApp[20]),Broker::read(b.routeApp[21]),Broker::read(b.routeApp[22]),Broker::read(b.routeApp[23]),
            Broker::read(b.routeApp[24]),Broker::read(b.routeApp[25]),Broker::read(b.routeApp[26]),Broker::read(b.routeApp[27]),
            Broker::read(b.routeApp[28]),Broker::read(b.routeApp[29]),Broker::read(b.routeApp[30]),p.halfApp);
        journal.line("M7 detailws event=%u typed=%u vector=%u unset=%u badtype=%u ctor=%u flow=%u op=%u args=%u inline=%u shared=%u mirror=%u direct=%u private=%u unbound=%u bounds=%u nomap=%u stride=%u fetch=%u blit=%u run=%u replay=%u barrier=%u limit=%u halfrg=%u gamma=%u rgb10=%u zeromask=%u otherrt=%u unsupported=%u inactive=%u indexed=%u vertexid=%u\n",
            event,Broker::read(b.diagWS[0]),Broker::read(b.diagWS[1]),Broker::read(b.diagWS[2]),Broker::read(b.diagWS[3]),
            Broker::read(b.diagWS[4]),Broker::read(b.diagWS[5]),Broker::read(b.diagWS[6]),Broker::read(b.diagWS[7]),
            Broker::read(b.diagWS[8]),Broker::read(b.diagWS[9]),Broker::read(b.diagWS[10]),Broker::read(b.diagWS[11]),
            Broker::read(b.diagWS[12]),Broker::read(b.diagWS[13]),Broker::read(b.diagWS[14]),Broker::read(b.diagWS[15]),
            Broker::read(b.diagWS[16]),Broker::read(b.diagWS[17]),Broker::read(b.diagWS[18]),Broker::read(b.diagWS[19]),
            Broker::read(b.diagWS[20]),Broker::read(b.diagWS[21]),Broker::read(b.diagWS[22]),Broker::read(b.diagWS[23]),
            Broker::read(b.diagWS[24]),Broker::read(b.diagWS[25]),Broker::read(b.diagWS[26]),Broker::read(b.diagWS[27]),
            Broker::read(b.diagWS[28]),Broker::read(b.diagWS[29]),Broker::read(b.diagWS[30]),Broker::read(b.diagWS[31]));
        journal.line("M7 detailapp event=%u typed=%u vector=%u unset=%u badtype=%u ctor=%u flow=%u op=%u args=%u inline=%u shared=%u mirror=%u direct=%u private=%u unbound=%u bounds=%u nomap=%u stride=%u fetch=%u blit=%u run=%u replay=%u barrier=%u limit=%u halfrg=%u gamma=%u rgb10=%u zeromask=%u otherrt=%u unsupported=%u inactive=%u indexed=%u vertexid=%u\n",
            event,Broker::read(b.diagApp[0]),Broker::read(b.diagApp[1]),Broker::read(b.diagApp[2]),Broker::read(b.diagApp[3]),
            Broker::read(b.diagApp[4]),Broker::read(b.diagApp[5]),Broker::read(b.diagApp[6]),Broker::read(b.diagApp[7]),
            Broker::read(b.diagApp[8]),Broker::read(b.diagApp[9]),Broker::read(b.diagApp[10]),Broker::read(b.diagApp[11]),
            Broker::read(b.diagApp[12]),Broker::read(b.diagApp[13]),Broker::read(b.diagApp[14]),Broker::read(b.diagApp[15]),
            Broker::read(b.diagApp[16]),Broker::read(b.diagApp[17]),Broker::read(b.diagApp[18]),Broker::read(b.diagApp[19]),
            Broker::read(b.diagApp[20]),Broker::read(b.diagApp[21]),Broker::read(b.diagApp[22]),Broker::read(b.diagApp[23]),
            Broker::read(b.diagApp[24]),Broker::read(b.diagApp[25]),Broker::read(b.diagApp[26]),Broker::read(b.diagApp[27]),
            Broker::read(b.diagApp[28]),Broker::read(b.diagApp[29]),Broker::read(b.diagApp[30]),Broker::read(b.diagApp[31]));
        journal.line("M7 masksws event=%u rt0=%u rt1=%u rt2=%u rt3=%u rt4=%u rt5=%u rt6=%u rt7=%u fc0=%u fc1=%u fc2=%u fc3=%u vslot=%u fslot=%u barrier=%u rejects=%u\n",
            event,Broker::read(b.masksWS[0]),Broker::read(b.masksWS[1]),Broker::read(b.masksWS[2]),Broker::read(b.masksWS[3]),
            Broker::read(b.masksWS[4]),Broker::read(b.masksWS[5]),Broker::read(b.masksWS[6]),Broker::read(b.masksWS[7]),
            Broker::read(b.masksWS[8]),Broker::read(b.masksWS[9]),Broker::read(b.masksWS[10]),Broker::read(b.masksWS[11]),
            Broker::read(b.masksWS[12]),Broker::read(b.masksWS[13]),Broker::read(b.masksWS[14]),Broker::read(b.masksWS[15]));
        journal.line("M7 masksapp event=%u rt0=%u rt1=%u rt2=%u rt3=%u rt4=%u rt5=%u rt6=%u rt7=%u fc0=%u fc1=%u fc2=%u fc3=%u vslot=%u fslot=%u barrier=%u rejects=%u\n",
            event,Broker::read(b.masksApp[0]),Broker::read(b.masksApp[1]),Broker::read(b.masksApp[2]),Broker::read(b.masksApp[3]),
            Broker::read(b.masksApp[4]),Broker::read(b.masksApp[5]),Broker::read(b.masksApp[6]),Broker::read(b.masksApp[7]),
            Broker::read(b.masksApp[8]),Broker::read(b.masksApp[9]),Broker::read(b.masksApp[10]),Broker::read(b.masksApp[11]),
            Broker::read(b.masksApp[12]),Broker::read(b.masksApp[13]),Broker::read(b.masksApp[14]),Broker::read(b.masksApp[15]));
        journal.line("M7 pathws event=%u src=%u priv=%u ios=%u directok=%u directfail=%u rows=%u stage=%u stageok=%u timeout=%u layout=%u lock=%u unsupportedread=%u pitch=%u otherread=%u simplified=%u phi=%u uniform=%u branch=%u select=%u half=%u vflow=%u fflow=%u vop=%u fop=%u ready=%u mixedok=%u hazard=%u pending=%u split=%u replay=%u blits=%u appblits=%u\n",
            event,Broker::read(b.pathWS[0]),Broker::read(b.pathWS[1]),Broker::read(b.pathWS[2]),Broker::read(b.pathWS[3]),
            Broker::read(b.pathWS[4]),Broker::read(b.pathWS[5]),Broker::read(b.pathWS[6]),Broker::read(b.pathWS[7]),
            Broker::read(b.pathWS[8]),Broker::read(b.pathWS[9]),Broker::read(b.pathWS[10]),Broker::read(b.pathWS[11]),
            Broker::read(b.pathWS[12]),Broker::read(b.pathWS[13]),Broker::read(b.pathWS[14]),Broker::read(b.pathWS[15]),
            Broker::read(b.pathWS[16]),Broker::read(b.pathWS[17]),Broker::read(b.pathWS[18]),Broker::read(b.pathWS[19]),
            Broker::read(b.pathWS[20]),Broker::read(b.pathWS[21]),Broker::read(b.pathWS[22]),Broker::read(b.pathWS[23]),
            Broker::read(b.pathWS[24]),Broker::read(b.pathWS[25]),Broker::read(b.pathWS[26]),Broker::read(b.pathWS[27]),
            Broker::read(b.pathWS[28]),Broker::read(b.pathWS[29]),Broker::read(b.pathWS[30]),Broker::read(b.pathWS[31]));
        journal.line("M7 pathapp event=%u src=%u priv=%u ios=%u directok=%u directfail=%u rows=%u stage=%u stageok=%u timeout=%u layout=%u lock=%u unsupportedread=%u pitch=%u otherread=%u simplified=%u phi=%u uniform=%u branch=%u select=%u half=%u vflow=%u fflow=%u vop=%u fop=%u ready=%u mixedok=%u hazard=%u pending=%u split=%u replay=%u blits=%u appblits=%u\n",
            event,Broker::read(b.pathApp[0]),Broker::read(b.pathApp[1]),Broker::read(b.pathApp[2]),Broker::read(b.pathApp[3]),
            Broker::read(b.pathApp[4]),Broker::read(b.pathApp[5]),Broker::read(b.pathApp[6]),Broker::read(b.pathApp[7]),
            Broker::read(b.pathApp[8]),Broker::read(b.pathApp[9]),Broker::read(b.pathApp[10]),Broker::read(b.pathApp[11]),
            Broker::read(b.pathApp[12]),Broker::read(b.pathApp[13]),Broker::read(b.pathApp[14]),Broker::read(b.pathApp[15]),
            Broker::read(b.pathApp[16]),Broker::read(b.pathApp[17]),Broker::read(b.pathApp[18]),Broker::read(b.pathApp[19]),
            Broker::read(b.pathApp[20]),Broker::read(b.pathApp[21]),Broker::read(b.pathApp[22]),Broker::read(b.pathApp[23]),
            Broker::read(b.pathApp[24]),Broker::read(b.pathApp[25]),Broker::read(b.pathApp[26]),Broker::read(b.pathApp[27]),
            Broker::read(b.pathApp[28]),Broker::read(b.pathApp[29]),Broker::read(b.pathApp[30]),Broker::read(b.pathApp[31]));
        journal.line("M7 outws event=%u dest=%u private=%u shared=%u surface=%u direct=%u directfail=%u denied=%u queued=%u retired=%u cmderr=%u alloc=%u encode=%u end=%u cap=%u forward=%u load=%u chain=%u block=%u late=%u fence=%u alias=%u discard=%u switch=%u multi=%u fold=%u flag=%u cmp=%u varying=%u opaque=%u limit=%u intrinsic=%u arith=%u\n",
            event,Broker::read(b.outWS[0]),Broker::read(b.outWS[1]),Broker::read(b.outWS[2]),Broker::read(b.outWS[3]),
            Broker::read(b.outWS[4]),Broker::read(b.outWS[5]),Broker::read(b.outWS[6]),Broker::read(b.outWS[7]),
            Broker::read(b.outWS[8]),Broker::read(b.outWS[9]),Broker::read(b.outWS[10]),Broker::read(b.outWS[11]),
            Broker::read(b.outWS[12]),Broker::read(b.outWS[13]),Broker::read(b.outWS[14]),Broker::read(b.outWS[15]),
            Broker::read(b.outWS[16]),Broker::read(b.outWS[17]),Broker::read(b.outWS[18]),Broker::read(b.outWS[19]),
            Broker::read(b.outWS[20]),Broker::read(b.outWS[21]),Broker::read(b.outWS[22]),Broker::read(b.outWS[23]),
            Broker::read(b.outWS[24]),Broker::read(b.outWS[25]),Broker::read(b.outWS[26]),Broker::read(b.outWS[27]),
            Broker::read(b.outWS[28]),Broker::read(b.outWS[29]),Broker::read(b.outWS[30]),Broker::read(b.outWS[31]));
        journal.line("M7 outapp event=%u dest=%u private=%u shared=%u surface=%u direct=%u directfail=%u denied=%u queued=%u retired=%u cmderr=%u alloc=%u encode=%u end=%u cap=%u forward=%u load=%u chain=%u block=%u late=%u fence=%u alias=%u discard=%u switch=%u multi=%u fold=%u flag=%u cmp=%u varying=%u opaque=%u limit=%u intrinsic=%u arith=%u\n",
            event,Broker::read(b.outApp[0]),Broker::read(b.outApp[1]),Broker::read(b.outApp[2]),Broker::read(b.outApp[3]),
            Broker::read(b.outApp[4]),Broker::read(b.outApp[5]),Broker::read(b.outApp[6]),Broker::read(b.outApp[7]),
            Broker::read(b.outApp[8]),Broker::read(b.outApp[9]),Broker::read(b.outApp[10]),Broker::read(b.outApp[11]),
            Broker::read(b.outApp[12]),Broker::read(b.outApp[13]),Broker::read(b.outApp[14]),Broker::read(b.outApp[15]),
            Broker::read(b.outApp[16]),Broker::read(b.outApp[17]),Broker::read(b.outApp[18]),Broker::read(b.outApp[19]),
            Broker::read(b.outApp[20]),Broker::read(b.outApp[21]),Broker::read(b.outApp[22]),Broker::read(b.outApp[23]),
            Broker::read(b.outApp[24]),Broker::read(b.outApp[25]),Broker::read(b.outApp[26]),Broker::read(b.outApp[27]),
            Broker::read(b.outApp[28]),Broker::read(b.outApp[29]),Broker::read(b.outApp[30]),Broker::read(b.outApp[31]));
        journal.line("M7 execws event=%u stack=%u promote=%u inline=%u prune=%u table=%u vid=%u arm=%u missing=%u mip=%u array=%u multi=%u volume=%u depth=%u level=%u slice=%u stored=%u split=%u order=%u wait=%u ready=%u frozen=%u hazard=%u load=%u sample=%u local=%u call=%u math=%u mem=%u cast=%u phi=%u complex=%u other=%u\n",
            event,Broker::read(b.execWS[0]),Broker::read(b.execWS[1]),Broker::read(b.execWS[2]),Broker::read(b.execWS[3]),
            Broker::read(b.execWS[4]),Broker::read(b.execWS[5]),Broker::read(b.execWS[6]),Broker::read(b.execWS[7]),
            Broker::read(b.execWS[8]),Broker::read(b.execWS[9]),Broker::read(b.execWS[10]),Broker::read(b.execWS[11]),
            Broker::read(b.execWS[12]),Broker::read(b.execWS[13]),Broker::read(b.execWS[14]),Broker::read(b.execWS[15]),
            Broker::read(b.execWS[16]),Broker::read(b.execWS[17]),Broker::read(b.execWS[18]),Broker::read(b.execWS[19]),
            Broker::read(b.execWS[20]),Broker::read(b.execWS[21]),Broker::read(b.execWS[22]),Broker::read(b.execWS[23]),
            Broker::read(b.execWS[24]),Broker::read(b.execWS[25]),Broker::read(b.execWS[26]),Broker::read(b.execWS[27]),
            Broker::read(b.execWS[28]),Broker::read(b.execWS[29]),Broker::read(b.execWS[30]),Broker::read(b.execWS[31]));
        journal.line("M7 execapp event=%u stack=%u promote=%u inline=%u prune=%u table=%u vid=%u arm=%u missing=%u mip=%u array=%u multi=%u volume=%u depth=%u level=%u slice=%u stored=%u split=%u order=%u wait=%u ready=%u frozen=%u hazard=%u load=%u sample=%u local=%u call=%u math=%u mem=%u cast=%u phi=%u complex=%u other=%u\n",
            event,Broker::read(b.execApp[0]),Broker::read(b.execApp[1]),Broker::read(b.execApp[2]),Broker::read(b.execApp[3]),
            Broker::read(b.execApp[4]),Broker::read(b.execApp[5]),Broker::read(b.execApp[6]),Broker::read(b.execApp[7]),
            Broker::read(b.execApp[8]),Broker::read(b.execApp[9]),Broker::read(b.execApp[10]),Broker::read(b.execApp[11]),
            Broker::read(b.execApp[12]),Broker::read(b.execApp[13]),Broker::read(b.execApp[14]),Broker::read(b.execApp[15]),
            Broker::read(b.execApp[16]),Broker::read(b.execApp[17]),Broker::read(b.execApp[18]),Broker::read(b.execApp[19]),
            Broker::read(b.execApp[20]),Broker::read(b.execApp[21]),Broker::read(b.execApp[22]),Broker::read(b.execApp[23]),
            Broker::read(b.execApp[24]),Broker::read(b.execApp[25]),Broker::read(b.execApp[26]),Broker::read(b.execApp[27]),
            Broker::read(b.execApp[28]),Broker::read(b.execApp[29]),Broker::read(b.execApp[30]),Broker::read(b.execApp[31]));
        journal.line("M7 whyws event=%u fcinit=%u fcmeta=%u fctype=%u fcstore=%u fcguard=%u fclimit=%u fcok=%u fcbad=%u read=%u gather=%u sample=%u math=%u cast=%u clamp=%u half=%u other=%u extra=%u ignored=%u mip=%u plane=%u size=%u store=%u alias=%u load=%u snapshot=%u untracked=%u buffer=%u ordered=%u deferred=%u busy=%u storeok=%u replay=%u\n",
            event,Broker::read(b.whyWS[0]),Broker::read(b.whyWS[1]),Broker::read(b.whyWS[2]),Broker::read(b.whyWS[3]),
            Broker::read(b.whyWS[4]),Broker::read(b.whyWS[5]),Broker::read(b.whyWS[6]),Broker::read(b.whyWS[7]),
            Broker::read(b.whyWS[8]),Broker::read(b.whyWS[9]),Broker::read(b.whyWS[10]),Broker::read(b.whyWS[11]),
            Broker::read(b.whyWS[12]),Broker::read(b.whyWS[13]),Broker::read(b.whyWS[14]),Broker::read(b.whyWS[15]),
            Broker::read(b.whyWS[16]),Broker::read(b.whyWS[17]),Broker::read(b.whyWS[18]),Broker::read(b.whyWS[19]),
            Broker::read(b.whyWS[20]),Broker::read(b.whyWS[21]),Broker::read(b.whyWS[22]),Broker::read(b.whyWS[23]),
            Broker::read(b.whyWS[24]),Broker::read(b.whyWS[25]),Broker::read(b.whyWS[26]),Broker::read(b.whyWS[27]),
            Broker::read(b.whyWS[28]),Broker::read(b.whyWS[29]),Broker::read(b.whyWS[30]),Broker::read(b.whyWS[31]));
        journal.line("M7 whyapp event=%u fcinit=%u fcmeta=%u fctype=%u fcstore=%u fcguard=%u fclimit=%u fcok=%u fcbad=%u read=%u gather=%u sample=%u math=%u cast=%u clamp=%u half=%u other=%u extra=%u ignored=%u mip=%u plane=%u size=%u store=%u alias=%u load=%u snapshot=%u untracked=%u buffer=%u ordered=%u deferred=%u busy=%u storeok=%u replay=%u\n",
            event,Broker::read(b.whyApp[0]),Broker::read(b.whyApp[1]),Broker::read(b.whyApp[2]),Broker::read(b.whyApp[3]),
            Broker::read(b.whyApp[4]),Broker::read(b.whyApp[5]),Broker::read(b.whyApp[6]),Broker::read(b.whyApp[7]),
            Broker::read(b.whyApp[8]),Broker::read(b.whyApp[9]),Broker::read(b.whyApp[10]),Broker::read(b.whyApp[11]),
            Broker::read(b.whyApp[12]),Broker::read(b.whyApp[13]),Broker::read(b.whyApp[14]),Broker::read(b.whyApp[15]),
            Broker::read(b.whyApp[16]),Broker::read(b.whyApp[17]),Broker::read(b.whyApp[18]),Broker::read(b.whyApp[19]),
            Broker::read(b.whyApp[20]),Broker::read(b.whyApp[21]),Broker::read(b.whyApp[22]),Broker::read(b.whyApp[23]),
            Broker::read(b.whyApp[24]),Broker::read(b.whyApp[25]),Broker::read(b.whyApp[26]),Broker::read(b.whyApp[27]),
            Broker::read(b.whyApp[28]),Broker::read(b.whyApp[29]),Broker::read(b.whyApp[30]),Broker::read(b.whyApp[31]));
        journal.line("M7 cache event=%u tests=%u control=%u stale=%u other=%u proven=%u trialus=%u cached=%u cleaned=%u checked=%u refused=%u cold0=%u hot0=%u after0=%u cold1=%u hot1=%u after1=%u resident=%u method=%u\n",
            event,p.tests,p.controlStale,p.wbStale,p.unexpected,p.proven,p.trialUs,p.cached,p.cleaned,p.verifiedWB,p.refusedWB,
            p.coldNs[0],p.hotNs[0],p.afterNs[0],p.coldNs[1],p.hotNs[1],p.afterNs[1],p.resident,p.method);
        journal.line("M7 passws event=%u probe=%u wait=%u slow=%u timeout=%u cmderror=%u mismatch=%u ok=%u nodraw=%u mrt=%u slot1=%u slot2=%u splitdraw=%u splitok=%u mask=%u zero=%u declared=%u larger=%u smaller=%u passive=%u depthtest=%u depthpass=%u depthfail=%u stencil=%u dsstore=%u fetched=%u history=%u fresh=%u unknown=%u clear=%u auxoutput=%u translate=%u replay=%u\n",
            event,Broker::read(b.passWS[0]),Broker::read(b.passWS[1]),Broker::read(b.passWS[2]),Broker::read(b.passWS[3]),
            Broker::read(b.passWS[4]),Broker::read(b.passWS[5]),Broker::read(b.passWS[6]),Broker::read(b.passWS[7]),
            Broker::read(b.passWS[8]),Broker::read(b.passWS[9]),Broker::read(b.passWS[10]),Broker::read(b.passWS[11]),
            Broker::read(b.passWS[12]),Broker::read(b.passWS[13]),Broker::read(b.passWS[14]),Broker::read(b.passWS[15]),
            Broker::read(b.passWS[16]),Broker::read(b.passWS[17]),Broker::read(b.passWS[18]),Broker::read(b.passWS[19]),
            Broker::read(b.passWS[20]),Broker::read(b.passWS[21]),Broker::read(b.passWS[22]),Broker::read(b.passWS[23]),
            Broker::read(b.passWS[24]),Broker::read(b.passWS[25]),Broker::read(b.passWS[26]),Broker::read(b.passWS[27]),
            Broker::read(b.passWS[28]),Broker::read(b.passWS[29]),Broker::read(b.passWS[30]),Broker::read(b.passWS[31]));
        journal.line("M7 passapp event=%u probe=%u wait=%u slow=%u timeout=%u cmderror=%u mismatch=%u ok=%u nodraw=%u mrt=%u slot1=%u slot2=%u splitdraw=%u splitok=%u mask=%u zero=%u declared=%u larger=%u smaller=%u passive=%u depthtest=%u depthpass=%u depthfail=%u stencil=%u dsstore=%u fetched=%u history=%u fresh=%u unknown=%u clear=%u auxoutput=%u translate=%u replay=%u\n",
            event,Broker::read(b.passApp[0]),Broker::read(b.passApp[1]),Broker::read(b.passApp[2]),Broker::read(b.passApp[3]),
            Broker::read(b.passApp[4]),Broker::read(b.passApp[5]),Broker::read(b.passApp[6]),Broker::read(b.passApp[7]),
            Broker::read(b.passApp[8]),Broker::read(b.passApp[9]),Broker::read(b.passApp[10]),Broker::read(b.passApp[11]),
            Broker::read(b.passApp[12]),Broker::read(b.passApp[13]),Broker::read(b.passApp[14]),Broker::read(b.passApp[15]),
            Broker::read(b.passApp[16]),Broker::read(b.passApp[17]),Broker::read(b.passApp[18]),Broker::read(b.passApp[19]),
            Broker::read(b.passApp[20]),Broker::read(b.passApp[21]),Broker::read(b.passApp[22]),Broker::read(b.passApp[23]),
            Broker::read(b.passApp[24]),Broker::read(b.passApp[25]),Broker::read(b.passApp[26]),Broker::read(b.passApp[27]),
            Broker::read(b.passApp[28]),Broker::read(b.passApp[29]),Broker::read(b.passApp[30]),Broker::read(b.passApp[31]));
        auto *log=b.trace.data;
        auto count=[&](unsigned i) {return log ? Broker::read(log->auditWS[i]):0u;};
        journal.line("M7 auditws event=%u available=%u render=%u compute=%u blit=%u offered=%u completed=%u failed=%u nopixels=%u compatdraw=%u drawerr=%u cpuread=%u cpuwrite=%u convert=%u bridge=%u loadfail=%u samplefail=%u private=%u external=%u view=%u opaque=%u writer=%u busy=%u other=%u alpha=%u floatsdr=%u shadow=%u blur=%u dispatch=%u dispatcherr=%u copy=%u copyerr=%u mipmap=%u miperr=%u gpublit=%u forwarded=%u skipped=%u\n",
            event,log ? 1u:0u,log ? Broker::read(log->legacyWS[0]):0u,
            log ? Broker::read(log->legacyWS[1]):0u,log ? Broker::read(log->legacyWS[2]):0u,
            count(0),count(1),count(2),count(3),
            count(4),count(5),count(6),count(7),
            count(8),count(9),count(10),count(11),
            count(12),count(13),count(14),count(15),
            count(16),count(17),count(18),count(19),
            count(20),count(21),count(22),
            count(23),count(24),count(25),count(26),count(27),count(28),count(29),count(30),count(31));
        journal.line("M7 pin event=%u samples=%u segments=%u holdus=%u mapus=%u cleanus=%u syncus=%u maxmap=%u maxclean=%u\n",
            event,p.pinSamples,p.pinSegments,p.holdUs,p.mapUs,p.cleanUs,p.syncUs,p.maxMap,p.maxClean);
        journal.line("M7 apps event=%u cr=%u id0=%u id1=%u id2=%u hits0=%u slot0=%u smr0=%u route0=%u cbar0=%u aux0=%u ctl0=%u fsr0=%u leaves0=%u error0=%u hits1=%u slot1=%u smr1=%u route1=%u cbar1=%u aux1=%u ctl1=%u fsr1=%u leaves1=%u error1=%u\n",
            event,d.control,d.id0,d.id1,d.id2,u.hits,u.slot,u.smr,u.route,u.cbar,u.cba2r,u.ctl,u.fsr,u.leaves,u.error,
            v.hits,v.slot,v.smr,v.route,v.cbar,v.cba2r,v.ctl,v.fsr,v.leaves,v.error);
        journal.line("M7 nested event=%u cb0=%u attr0=%u aux0=%u ctl0=%u fault0=%u tcr0=%u s10=%u walk0=%u bytes0=%u why0=%u denied0=%u level0=%u cb1=%u attr1=%u aux1=%u ctl1=%u fault1=%u tcr1=%u s11=%u walk1=%u bytes1=%u why1=%u denied1=%u level1=%u\n",
            event,u.second,u.attr,u.fmt,u.ctrl,u.fault,u.config,u.upstream,u.walked,u.bytes,u.why,u.denied,u.depth,
            v.second,v.attr,v.fmt,v.ctrl,v.fault,v.config,v.upstream,v.walked,v.bytes,v.why,v.denied,v.depth);
        const auto &mux=d.mux;
        journal.line("M7 mixer event=%u active=%u bg0=%u bg1=%u used0=%u used1=%u src0=%u src1=%u mode=%u stage=%u pipes=%u\n",
            event,mux.active,mux.bg[0],mux.bg[1],mux.used[0],mux.used[1],mux.src[0],mux.src[1],mux.mode,mux.stage,mux.pipes);
        journal.line("M7 final event=%u asked=%u draws=%u flips=%u checked=%u checkus=%u drawus=%u\n",
            event,p.indexAsked,p.indexed,p.indexFlips,p.indexChecked,p.indexCheckUs,p.indexUs);
        journal.line("M7 backing event=%u bgra=%u linear=%u tiled=%u other=%u small=%u pitch=%u unknown=%u plain=%u plane=%u tile=%u eligible=%u nomatch=%u nomap=%u replaced=%u expired=%u promoted=%u render=%u indices=%u six=%u\n",
            event,p.stores[0],p.stores[1],p.stores[2],p.stores[3],p.stores[4],p.stores[5],p.stores[6],
            p.formats[0],p.formats[1],p.formats[2],p.matchedLayout,p.noTicket,p.noMap,p.replaced,p.expired,p.reclassified,
            p.renderStores,p.indexStores,p.sixStores);
        journal.line("M7 flip event=%u posted=%u latched=%u abandoned=%u pending=%u waitus=%u postus=%u\n",
            event,p.submitted,p.confirmed,p.cancelled,unsigned(!!p.waiting),p.waitUs,p.postUs);
        journal.line("M7 blit event=%u attempt=%u mask=%u status=%u mismatch=%u waitms=%u\n",
            event,p.probeAttempt,p.probeMask,p.probeStatus,p.probeMismatch,p.probeWait);
        const auto &m=d.beam;
        journal.line("M7 beam event=%u prior=%u after=%u attempt=%u status=%u total=%u lines=%u wraps=%u frames=%u stride=%u unpack=%u left=%u right=%u mixer=%u mixerr=%u offset=%u\n",
            event,m.prior,m.after,m.attempt,m.status,m.total,m.lines,m.wraps,m.frames,
            m.stride,m.unpack,m.left,m.right,m.mixer,m.mixerR,m.offset);
        const auto *r=b.trace.data ? b.trace.data->wsDetail:none;
        journal.line("M7 service event=%u ticks=%u end=%u checked=%u firstus=%u inactive=%u shape=%u backing=%u store=%u multi=%u resource=%u busy=%u encoded=%u retries=%u completed=%u quiet=%u stack=%u caller=%u\n",
            event,b.serviceTicks,b.endReason,p.verifyBytes,p.firstUs,
            Broker::read(r[0]),Broker::read(r[1]),Broker::read(r[2]),Broker::read(r[3]),Broker::read(r[4]),
            Broker::read(r[5]),Broker::read(r[6]),Broker::read(r[7]),Broker::read(r[8]),Broker::read(r[9]),b.quietTicks,
            gauge.low(),b.trace.data ? Broker::read(b.trace.data->callerStack):0);
        {
            // The native route (GpuNative.h). Completions are read before
            // submissions: a client may be between the two.
            static const NativeStats none{};
            const auto &k=(b.trace.data ? b.trace.data->native:none).v;
            const unsigned done=Broker::read(k[NativeStats::Completed]);
            journal.line("M7 kmd event=%u state=%u writes=%u miss=%u maps=%u unmaps=%u pages=%u submits=%u done=%u calls=%u us=%u peak=%u fail=%u rp=%u wp=%u status=%u irq=%u global=%u pipehw=%u pipeirq=%u ib1=%u ib1left=%u ib2=%u ib2left=%u protect=%u seq=%u stamp=%u bv=%u end=%u stages=%u parts=%u grasbv=%u grasbr=%u ccunc=%u cmpnc=%u spnc=%u tplnc=%u ccu=%u rgrasbv=%u rgrasbr=%u rccunc=%u rcmpnc=%u rspnc=%u rtplnc=%u rccu=%u borrow=%u borrowed=%u syncs=%u snooped=%u route=%u desktop=%u opens=%u most=%u asks=%u refused=%u why=%u live=%u own=%u lent=%u ask=%u\n",
                event,k[NativeStats::State],k[NativeStats::Writes],k[NativeStats::Mismatch],k[NativeStats::Maps],
                k[NativeStats::Unmaps],k[NativeStats::Pages],Broker::read(k[NativeStats::Submits]),done,
                k[NativeStats::Calls],k[NativeStats::GpuUs],k[NativeStats::PeakUs],k[NativeStats::Fail],
                k[NativeStats::Rptr],k[NativeStats::Wptr],k[NativeStats::Status],k[NativeStats::Irq],
                k[NativeStats::Global],k[NativeStats::PipeHw],k[NativeStats::PipeIrq],k[NativeStats::Ib1],
                k[NativeStats::Ib1Left],k[NativeStats::Ib2],k[NativeStats::Ib2Left],k[NativeStats::Protect],
                k[NativeStats::Sequence],k[NativeStats::Stamp],k[NativeStats::BvStamp],k[NativeStats::Done],
                k[NativeStats::Stages],k[NativeStats::Parts],
                k[NativeStats::Before],k[NativeStats::Before+1],k[NativeStats::Before+2],k[NativeStats::Before+3],
                k[NativeStats::Before+4],k[NativeStats::Before+5],k[NativeStats::Before+6],
                k[NativeStats::After],k[NativeStats::After+1],k[NativeStats::After+2],k[NativeStats::After+3],
                k[NativeStats::After+4],k[NativeStats::After+5],k[NativeStats::After+6],
                Broker::read(b.trace.data ? b.trace.data->nativeBorrow:0u),k[NativeStats::Borrowed],k[NativeStats::Syncs],k[NativeStats::Snooped],
                Broker::read(b.trace.data ? b.trace.data->nativeRoute:0u),Broker::read(b.trace.data ? b.trace.data->nativeDesktop:0u),
                k[NativeStats::Opens],k[NativeStats::MostPages],Broker::read(k[NativeStats::Asks]),
                k[NativeStats::Refused],k[NativeStats::RefusedWhy],k[NativeStats::Live],k[NativeStats::OwnMiB],
                k[NativeStats::LentMiB],k[NativeStats::MostAsk]);
            // rc22: the client ahead of the GPU, frames behind their rendering, and the row of the frequency table.
            journal.line("M7 async event=%u flying=%u submitus=%u gapus=%u waits=%u waitus=%u noroom=%u queued=%u deferred=%u held=%u swapus=%u scanus=%u lagged=%u late=%u busyus=%u snoopoff=%u level=%u votes=%u votefails=%u heat=%u mostheat=%u heatbad=%u ms1=%u ms2=%u ms3=%u ms4=%u ms5=%u ms6=%u ms7=%u ms8=%u ms9=%u power=%u steps=%u\n",
                event,k[NativeStats::Flying],Broker::read(k[NativeStats::SubmitUs]),Broker::read(k[NativeStats::GapUs]),
                Broker::read(k[NativeStats::Waits]),Broker::read(k[NativeStats::WaitUs]),k[NativeStats::NoRoom],
                Broker::read(k[NativeStats::Queued]),Broker::read(k[NativeStats::Deferred]),Broker::read(k[NativeStats::Held]),
                Broker::read(k[NativeStats::SwapUs]),k[NativeStats::ScanUs],Broker::read(k[NativeStats::Lagged]),
                Broker::read(k[NativeStats::LateFrames]),b.trace.data ? Broker::read(b.trace.data->view.busyUs):0u,
                b.trace.data ? b.trace.data->view.snoopOff:0u,k[NativeStats::Level],k[NativeStats::Votes],k[NativeStats::VoteFails],
                k[NativeStats::Heat],k[NativeStats::MostHeat],k[NativeStats::HeatBad],
                k[NativeStats::LevelMs],k[NativeStats::LevelMs+1],k[NativeStats::LevelMs+2],k[NativeStats::LevelMs+3],
                k[NativeStats::LevelMs+4],k[NativeStats::LevelMs+5],
                upperMs[0],upperMs[1],upperMs[2],power.supply,power.steps);
            // rc25: who waited for whom, and what took 20 ms or more since the last record.
            journal.line("M7 wait event=%u ordered=%u orderus=%u ordermost=%u overdue=%u held=%u heldus=%u heldmost=%u queueus=%u queuemost=%u rode=%u\n",
                event,Broker::read(k[NativeStats::LateFrames]),Broker::read(k[NativeStats::OrderUs]),Broker::read(k[NativeStats::OrderMost]),
                Broker::read(k[NativeStats::Overdue]),Broker::read(k[NativeStats::Held]),Broker::read(k[NativeStats::HeldUs]),
                Broker::read(k[NativeStats::HeldMost]),Broker::read(k[NativeStats::QueueUs]),Broker::read(k[NativeStats::QueueMost]),
                Broker::read(k[NativeStats::Rode]));
            if (b.trace.data && b.trace.data->pointer.pace) paced(*b.trace.data->pointer.pace,event);
            screen(event);
            if (b.trace.data && b.trace.data->stalls) stalled(*b.trace.data->stalls);
            if (b.trace.data) applications(b.trace.data->apps,event);
            if (b.trace.data && b.trace.data->stalls) strayed(*b.trace.data->stalls,event);
            if (k[NativeStats::Fail]) hung(k,event);
        }
        journal.line("M7 window event=%u stores=%u matched=%u zerocopy=%u wsclear=%u wsdraw=%u passes=%u surfaces=%u screens=%u loads=%u clears=%u mixed=%u deferred=%u shaders=%u indexed=%u otherfmt=%u\n",
            event,Broker::read(b.wsStores),p.wsMatch,p.wsDirect,p.wsClear,p.wsDraw,
            Broker::read(w[0]),Broker::read(w[1]),Broker::read(w[2]),Broker::read(w[3]),Broker::read(w[4]),
            Broker::read(w[5]),Broker::read(w[6]),Broker::read(w[7]),Broker::read(w[8]),Broker::read(w[9]));
        journal.line("M7 source event=%u imported=%u check=%u direct=%u staged=%u reject=%u pinus=%u unpinus=%u verifyus=%u unmapped=%u\n",
            event,p.imports,p.verifiedSource,p.direct,p.stageFallback,p.pinReject,p.pinUs,p.unpinUs,p.verifyUs,p.unmaps);
        journal.line("M7 handoff event=%u snapshot=%u low=%u cover=%u clockmask=%u counter=%u checks=%u attempts=%u enabled=%u\n",
            event,d.copy,d.low,d.cover,d.clockMask,d.counter,d.checks,d.tries,Broker::read(d.enabled));
        journal.line("M7 dpu event=%u revision=%u proof=%u room=%u sids=%u walk=%u layout=%u fmt=%u route=%u reason=%u moves=%u hidden=%u restored=%u lost=%u targets=%u flips=%u latchus=%u\n",
            event,d.tag,d.proof,d.room,d.sids,d.walk,d.layout,d.fmt,d.mode,Broker::read(d.fail),
            Broker::read(d.moves)-initialMoves,Broker::read(d.hidden)-initialHides,Broker::read(d.restored),Broker::read(d.lost),
            p.targets,p.flips,p.latchUs);
        journal.line("M7 native event=%u draws=%u clears=%u drawtest=%u drawack=%u nativeus=%u fetchus=%u diffus=%u packus=%u\n",
            event,p.draw,p.clear,p.probeDraw,Broker::read(b.drawAck),p.nativeUs,p.readUs,p.diffUs,p.packUs);
        journal.line("M7 panel event=%u mapped=%u published=%u erases=%u traffic=%llu panelus=%u checkfill=%u checkcopy=%u cmdack=%u\n",
            event,unsigned(!!b.console),p.published,p.erases,(unsigned long long)p.panelTraffic,p.panelUs,p.testFills,p.testCopies,
            event==3 ? p.probeAck:Broker::read(b.commandAck));
        journal.line("M7 work event=%u round=%u partial=%u unchanged=%u framebytes=%llu blends=%u blendbytes=%llu softcursor=%u copies=%u fills=%u blitus=%u legacyrender=%u legacycompute=%u legacyblit=%u stageus=%u frameus=%u blendus=%u publishus=%u wallus=%u peakus=%u\n",
            event,b.round,p.partial,p.unchanged,(unsigned long long)p.frameBytes,p.blends,
            (unsigned long long)p.blendBytes,Broker::read(b.cursorFallback),p.copies,p.fills,
            p.blitUs,Broker::read(b.legacyRender),Broker::read(b.legacyCompute),Broker::read(b.legacyBlit),
            p.stageUs,p.frameUs,
            p.blendUs,p.publishUs,p.wallUs,p.wallPeak);
        journal.line("M7 access event=%u hello=%u wshello=%u polls=%u live=%u closes=%u requests=%u replies=%u checks=%u errors=%u rc=%x cursor=%u cold=%u conflict=%u invalid=%u rotated=%u failed=%u\n",
            event,Broker::read(b.handshakes),Broker::read(b.wsHello),Broker::read(b.polls),
            Broker::read(b.livePolls),Broker::read(b.closeCount),Broker::read(b.received),
            Broker::read(b.delivered),Broker::read(b.wsDelivered),Broker::read(b.errors),
            Broker::read(b.lastRC),p.cursorFrames,Broker::read(b.inactive),Broker::read(b.contention),
            Broker::read(b.badSurface),Broker::read(b.rotated),Broker::read(b.failed));
        journal.line("M7 stream event=%u begin=%u tail=%u count=%u ready=%u opened=%u ws=%u probe=%u returned=%u uploads=%u frames=%u busy=%u bytes=%llu dirty=%llu us=%u peak=%u job=%u err=%u bad=%u rp=%u wp=%u marker=%x rb=%x seen=%x wraps=%u cpu=%u\n",
            event,firstTransfer,tail,p.count,p.calibrated,Broker::read(b.clients),Broker::read(b.ws),
            p.probes,Broker::read(b.returned),p.uploads,p.frames,Broker::read(b.missed),
            (unsigned long long)p.bytes,(unsigned long long)p.dirty,p.gpuUs,p.peakUs,
            p.last,p.error,p.bad,p.rp,p.wp,p.token,p.rb,p.stamp,p.wraps,Broker::read(b.cpuFrames));
        journal.flush();
        return journal.kept();
    }
    // rc23. The applications beside WindowServer: all of them, and a line for
    // each that has drawn. The name is five words of characters. They come, draw
    // and go meanwhile: what does not belong together is evened out here, since
    // the decoder refuses a journal that contradicts itself.
    __attribute__((noinline)) void applications(const NativeApps &apps,unsigned event) {
        unsigned submits=Broker::read(apps.pastSubmits),us=Broker::read(apps.pastUs),done=submits,own=0,borrowed=0,refused=0;
        for (const auto &a:apps.app) {
            if (!Broker::read(a.taken)) continue;
            // The ended ones first: a submission may come in between.
            done+=Broker::read(a.done);submits+=Broker::read(a.submits);us+=Broker::read(a.gpuUs);
            own+=Broker::read(a.ownMiB);borrowed+=Broker::read(a.lentMiB);refused+=Broker::read(a.refused);
        }
        const unsigned now=Broker::read(apps.now);
        unsigned peak=Broker::read(apps.peak),opens=Broker::read(apps.opens);
        if (peak<now) peak=now;
        if (opens<peak) opens=peak;
        if (done>submits) done=submits;
        journal.line("M7 tasks event=%u opens=%u now=%u peak=%u full=%u early=%u turns=%u submits=%u done=%u us=%u own=%u lent=%u refused=%u\n",
            event,opens,now,peak,Broker::read(apps.full),
            Broker::read(apps.early),Broker::read(apps.turns),submits,done,us,own,borrowed,refused);
        for (unsigned i=0;i<NativeApps::most;i++) {
            const auto &a=apps.app[i];
            if (!Broker::read(a.taken) || !Broker::read(a.submits)) continue;
            unsigned n[5];
            memcpy(n,a.name,sizeof(n));
            // Each before what is counted before it.
            const unsigned ended=Broker::read(a.done),longest=Broker::read(a.peakUs),took=Broker::read(a.gpuUs),given=Broker::read(a.submits);
            if (!Broker::read(a.taken) || !given || ended>given || longest>took || (ended && !longest)) continue;    // another has its place already
            journal.line("M7 task event=%u place=%u pid=%u n0=%u n1=%u n2=%u n3=%u n4=%u submits=%u done=%u us=%u peak=%u own=%u lent=%u refused=%u\n",
                event,i+1,a.pid,n[0],n[1],n[2],n[3],n[4],given,ended,took,longest,
                Broker::read(a.ownMiB),Broker::read(a.lentMiB),Broker::read(a.refused));
        }
    }
    // What nativeLost() kept of the submission that did not end.
    // The place of each in the count, so that lost ones show. The newest may
    // still be written: it is left for the next record.
    // rc32: what the display's driver counts of itself (DisplayStats.h). LAYERS: a bit
    // for each combination of layers swapped. EMPTY: swaps without a picture.
    __attribute__((noinline)) void screen(unsigned event) {
        using S=surface6::DisplayStats;
        const auto &s=surface6::displayStats;
        // The frames first: what is counted meanwhile makes the others larger, not smaller.
        const unsigned frames=S::read(s.frames);
        journal.line("M7 screen event=%u frames=%u mean=%u peak=%u slow=%u ticks=%u layers=%u compressed=%u empty=%u reused=%u lit=%u unlit=%u\n",
            event,frames,s.mean(),S::read(s.peak),S::read(s.slow),S::read(s.ticks),S::read(s.layers),S::read(s.compressed),
            S::read(s.empty),S::read(s.reused),S::read(s.on),S::read(s.off));
    }
    // rc26: the tick, the pointer from the move to the panel, and once the
    // timing of the panel. The display's thread goes on meanwhile, so what was
    // counted later is read first, and the decoder allows for the rest.
    __attribute__((noinline)) void paced(PointerPace &p,unsigned event) {
        auto *a=cursor();
        const auto &c=p.clock;
        const unsigned slow=Broker::read(p.slow),longest=Broker::read(p.ageMost),age=Broker::read(p.ageUs),aged=Broker::read(p.aged);
        journal.line("M7 pace event=%u locked=%u rebased=%u period=%u total=%u start=%u motions=%u gap2=%u gap6=%u gap12=%u gap20=%u gap50=%u alone=%u joined=%u aged=%u ageus=%u agemost=%u slow=%u early=%u earlyline=%u taken=%u takenline=%u ticklate=%u tickmost=%u turnlate=%u turnmost=%u\n",
            event,Broker::read(c.locked),c.rebased,c.period,c.total,c.start,a ? CursorLayer::read(a->motions):0u,
            a ? CursorLayer::read(a->gaps[0]):0u,a ? CursorLayer::read(a->gaps[1]):0u,a ? CursorLayer::read(a->gaps[2]):0u,
            a ? CursorLayer::read(a->gaps[3]):0u,a ? CursorLayer::read(a->gaps[4]):0u,
            Broker::read(p.alone),Broker::read(p.joined),aged,age,longest,slow,
            Broker::read(p.early),Broker::read(p.earlyLine),Broker::read(p.taken),Broker::read(p.takenLine),
            Broker::read(p.tickLate),Broker::read(p.tickMost),Broker::read(p.turnLate),Broker::read(p.turnMost));
        if (p.told || !p.intf[1]) return;
        p.told=1;
        const unsigned *n=p.intf;
        journal.line("M7 timing cfg=%u hsync=%u vperiod=%u vpulse=%u vstart=%u vend=%u avstart=%u avend=%u hctl=%u ahctl=%u cfg2=%u dhctl=%u format=%u fetch=%u\n",
            n[0],n[1],n[2],n[3],n[4],n[5],n[6],n[7],n[8],n[9],n[10],n[11],n[12],n[13]);
    }
    __attribute__((noinline)) void stalled(Stalls &s) {
        const unsigned count=Broker::read(s.count),end=count ? count-1:0;
        if (end-s.told>Stalls::capacity-8) s.told=end-(Stalls::capacity-8);
        for (;s.told!=end;++s.told) {
            const auto &e=s.entry[s.told%Stalls::capacity];
            journal.line("M7 stall n=%u at=%u kind=%u who=%u us=%u submits=%u\n",
                s.told,Broker::read(e.at),Broker::read(e.kind)&15,Broker::read(e.kind)>>4,Broker::read(e.us),Broker::read(e.submits));
        }
    }
    __attribute__((noinline)) void strayed(const Stalls &s,unsigned event) {
        if (!Broker::read(s.strays)) return;
        journal.line("M7 pagefault event=%u count=%u many=%u who=%u high=%u low=%u syn=%u latewho=%u latehigh=%u latelow=%u latesyn=%u\n",
            event,s.strays,s.crowds,s.first.who,s.first.high,s.first.low,s.first.syndrome,s.late.who,s.late.high,s.late.low,s.late.syndrome);
    }
    __attribute__((noinline)) void hung(const unsigned *k,unsigned event) {
        const unsigned *v=k+NativeStats::LostWho;
        journal.line("M7 lost event=%u who=%u taken=%u of=%u high=%u low=%u words=%u us=%u flying=%u level=%u status1=%u gfx=%u br=%u bv=%u misc=%u\n",
            event,v[0],v[1],v[2],v[3],v[4],v[5],v[6],v[7],v[8],v[9],v[10],v[11],v[12],v[13]);
        v=k+NativeStats::BrIb1High;
        journal.line("M7 pipes event=%u br1h=%u br1=%u br1left=%u br2h=%u br2=%u br2left=%u bv1h=%u bv1=%u bv1left=%u bv2h=%u bv2=%u bv2left=%u\n",
            event,v[0],v[1],v[2],v[3],v[4],v[5],v[6],v[7],v[8],v[9],v[10],v[11]);
    }
    template<class T> bool recordStream(const T &t,const Broker &b,unsigned event) {
        if (!event) firstTransfer=t.render.end;
        if (event==1) startup(t.at);
        return streamSample(b,b.p,event,t.tail);
    }
    // rc24. rc23 froze on the Surface and left nothing about it: the last
    // record was up to ten seconds old, records are put off while a frame is
    // on its way, and what the pipes were reading was asked of the hardware
    // before anything of the hang was on the disk. So on the native route a
    // short line every two seconds, one as soon as a submission runs for half
    // a second (a normal one takes 20 ms, 4 s are the limit), one that says
    // why a record is late, and one for a service that is lost, before the
    // registers behind the pipe select are read (Trial::nativePipes). Only
    // memory is read here, no register, and no lease is taken.
    enum : unsigned { Alive, Slow, FrameHeld, LeaseHeld, Lost };
    struct Pulse {unsigned at,slow,due,lines;bool late,lost;unsigned busy;} pulse{};
    __attribute__((noinline)) void beat(Broker &b,unsigned why,unsigned ms) {
        auto *d=b.trace.data;
        if (pulse.lines>=(why ? 1000u:900u) || journal.offset>=journal.limit-65536) return;
        ++pulse.lines;
        const unsigned *k=d->native.v;
        // What is counted later is read first (gpu_report.py).
        const unsigned done=Broker::read(k[NativeStats::Completed]),flips=Broker::read(b.p.flips);
        const bool lost=why==Lost;
        journal.line("M7 beat why=%u at=%u ms=%u done=%u submits=%u flips=%u apps=%u scan=%u next=%u level=%u fail=%u who=%u taken=%u of=%u rp=%u wp=%u seq=%u stamp=%u end=%u\n",
            why,(ticks()-first)/1000,ms,done,Broker::read(k[NativeStats::Submits]),flips,Broker::read(d->apps.now),
            Broker::read(d->view.scan),unsigned(__atomic_load_n(&d->view.next.memory,__ATOMIC_ACQUIRE)!=nullptr),k[NativeStats::Level],
            lost ? Broker::read(k[NativeStats::Fail]):0u,lost ? k[NativeStats::LostWho]:0u,lost ? k[NativeStats::LostTaken]:0u,
            lost ? k[NativeStats::LostOf]:0u,lost ? k[NativeStats::Rptr]:0u,lost ? k[NativeStats::Wptr]:0u,
            lost ? k[NativeStats::Sequence]:0u,lost ? k[NativeStats::Stamp]:0u,lost ? k[NativeStats::Done]:0u);
        journal.flush();
    }
    // 27.3-0.0.3. The rows of the frequency table that this start may use
    // (GpuLadder.h), and the note of them on the volume. GUARDED: the note can be
    // read and written, and the adaptive clock is on.
    static_assert(Ladder::base==Governor::safe && Ladder::rows==Governor::rows && Votes::mostLevels==Ladder::rows &&
                  Votes::startLevel==Ladder::base);
    static constexpr const char *note="surface-clock-" SURFACE_VERSION ".txt";
    // The version before, and whether its rows were proven by the GPU's work, as since 27.3-0.0.23 (GpuLadder.h).
    static constexpr const char *before="surface-clock-27.3-0.0.22.txt";
    static constexpr bool loadedBefore=false;
    enum : unsigned { Began, Climbed, Rested, Hung, NoVote, NoAnswer, Unproven };
    Governor governor{};
    unsigned upperMs[Governor::rows-6]{};   // at the rows above 915 MHz: the counters of the display's record are full
    Ladder ladder{};
    bool guarded=false,seated=false;    // SEATED: WindowServer is the GPU's client
    const unsigned *acd=nullptr,*acdAcks=nullptr,*levels=nullptr;   // of the trial that runs
    unsigned counted=0;
    // 27.3-0.0.4: on the battery at most 915 MHz, 760 MHz when it is nearly empty,
    // and a row less for each step of the budget. Off since 27.3-0.0.5 (platform/Shared.h).
    surface6::PowerLimit power{};
    static unsigned powered(const surface6::PowerLimit &p) {
        if (p.mode==p.Mains) return Governor::rows;
        const unsigned most=p.mode==p.Low ? 4:6;
        return most-p.steps/2>Governor::safe ? most-p.steps/2:Governor::safe;
    }
    unsigned top() const {
        const unsigned most=guarded ? ladder.most():Governor::trusted,may=powered(power);
        return most<may ? most:may;
    }
    __attribute__((noinline)) int save(const Ladder &to,unsigned why) {
        char word[surface6::DataNote::size+1];
        to.print(word);
        const int err=surface6::DataNote::write(note,word);
        journal.line("M7 ladder why=%u adaptive=%u proven=%u trying=%u ceiling=%u level=%u error=%u at=%u\n",why,unsigned(to.adaptive),
            to.proven,to.trying,to.ceiling,governor.level,unsigned(err),surface6::uptimeMs());
        journal.flush();
        return err;
    }
    // Before the GPU starts. The note says that the adaptive clock is being
    // tried before the always-on processor or the GPU's firmware hears of it; a start
    // without a volume for the note does without, as until 27.3-0.0.2.
    __attribute__((noinline)) bool prepareClock() {
        unsigned waited=0;
        for (;!surface6::DataVolume::mounted(true) && waited<200;waited++) IOSleep(100);
        char word[surface6::DataNote::size+1];
        const int err=surface6::DataNote::read(note,word);
        bool use=ladder.begin(err==ENOENT ? nullptr:err ? "":word);
        if (err==ENOENT && !surface6::DataNote::read(before,word) && ladder.inherit(word,loadedBefore)) use=true;
        if (save(ladder,Began)) use=false;
        unsigned why=0;
        surface6::Aoss aoss;
        const unsigned begin=ticks();
        if (use) {
            why=aoss.send("{class: gpu, res: acd, val: 1}");
            if (why) {use=false;ladder.plain();save(ladder,NoAnswer);}
        }
        journal.line("M7 acd use=%u why=%u reached=%u steps=%u waited=%u read=%u us=%u\n",unsigned(use),why,
            unsigned(aoss.reached)&15,aoss.steps,waited*100,unsigned(err),ticks()-begin);
        journal.flush();
        return guarded=use;
    }
    // What the GPU's firmware said to it, once the GPU runs.
    __attribute__((noinline)) void answered() {
        if (!acd) return;
        journal.line("M7 adaptive state=%u acks=%u levels=%u\n",*acd,*acdAcks,*levels);
        journal.flush();
        if (guarded && *acd!=AcdOn) {
            guarded=false;ladder.plain();save(ladder,NoAnswer);
            surface6::Aoss aoss;
            (void)aoss.send("{class: gpu, res: acd, val: 0}");
        }
        ladder.limit(*levels);
    }
    // Called by the service's worker, never with the lease held.
    void climb(Broker &b,unsigned ms,unsigned busy) {
        auto *d=b.trace.data;
        const unsigned done=Broker::read(d->native.v[NativeStats::Completed]),count=done-counted;
        counted=done;
        if (!guarded || !seated || !ladder.used(governor.level,ms,busy,count)) return;
        const Ladder next=ladder.next();
        if (save(next,Climbed)) ladder.busyMs=0;
        else ladder=next;
    }
    // WindowServer has left, as it does when the machine is switched off; the volume is still there.
    void rest(Broker &b) {
        auto *d=b.trace.data;
        if (!d) return;
        const bool now=Broker::read(d->nativeDesktop);
        if (guarded && seated && !now && !Broker::read(d->native.v[NativeStats::Fail]) && ladder.rest()) save(ladder,Rested);
        seated=now;
    }
    // 30 and 32 to 35: the GPU itself did not go on (GpuTrial.h, nativeLost).
    void blame(unsigned why) {
        if (!guarded || !(why==30 || (why>=32 && why<=35))) return;
        ladder.lock(governor.level);
        save(ladder,Hung);
    }
    void heartbeat(Broker &b) {
        auto *d=b.trace.data;
        if (!d || !d->gate || !Broker::read(d->nativeRoute)) return;
        const unsigned now=ticks();
        if (Broker::read(d->native.v[NativeStats::Fail])) {
            if (!pulse.lost) {pulse.lost=true;blame(d->native.v[NativeStats::Fail]);beat(b,Lost,d->native.v[NativeStats::LostUs]/1000);}
            return;
        }
        if (!Broker::read(d->nativeDesktop)) return;
        const unsigned since=Broker::read(d->view.since);
        if (since && since!=pulse.slow && int(now-since)>500000) {
            pulse.slow=since;
            beat(b,Slow,(now-since)/1000);
        } else if (!pulse.at || now-pulse.at>=2000000) {
            pulse.at=now ? now:1;
            beat(b,Alive,since && int(now-since)>0 ? (now-since)/1000:0);
        }
    }
    // A record is due and cannot be made: say so once for each.
    void late(Broker &b,unsigned why) {
        const unsigned now=ticks();
        if (!pulse.due) {pulse.due=now ? now:1;return;}
        if (pulse.late || now-pulse.due<500000) return;
        pulse.late=true;
        beat(b,why,(now-pulse.due)/1000);
    }
    // rc29. Where the time goes between the ring's first fence and the service: on
    // the Surface 5 to 11 seconds, the hardware's own steps 2 (rc28). AT:
    // GpuTrial.h, enum Point. The last two are of the whole start.
    __attribute__((noinline)) void startup(const unsigned *at) {
        journal.line("M7 startup steps=%u draw=%u prepare=%u fill=%u copy=%u read=%u console=%u disk=%u\n",
            at[0]-first,at[1]-at[0],at[2]-at[1],at[3]-at[2],at[4]-at[3],at[5]-at[4],journal.said,journal.written);
    }
    // The GPU runs, and now the display is lit: look at the display's hardware and
    // let it show frames by itself. Until then they go through the GPU's copy to
    // the console. Without the lease: the look takes some frames of the panel, and
    // a submission waits 16 ms for the lease at most. It reads and maps, and
    // changes nothing that a frame uses until ENABLED is set, as its last step.
    __attribute__((noinline)) void attach(Broker &b) {
        auto &d=b.dpu;
        if (!alone || attached || tries>=5 || !d.prepare || b.dark() || Broker::read(d.lost) || Broker::read(b.suspended)) return;
        // Left on by the round of the service before this one.
        if ((attached=Broker::read(d.enabled))) return;
        const unsigned begin=ticks();
        if (tries && begin-tryAt<1000000) return;
        d.prepare(d.board,session);
        ++tries;tryAt=ticks();
        attached=Broker::read(d.enabled);
        if (attached) surface6::milestone("SurfaceAtScanout");
        journal.line("M7 attach try=%u route=%u reason=%u same=%u us=%u at=%u unsettled=%u\n",tries,attached,Broker::read(d.fail),
            unsigned(attached && d.base==b.slots),tryAt-begin,surface6::uptimeMs(),light.held*20);
        journal.flush();
    }
    // A GPU that starts alone may also end before there is a volume: its record
    // waits for one, two minutes at most.
    void finish() {
        for (unsigned i=0;journal.early && journal.used && i<480;i++) {
            IOSleep(250);
            journal.flush();
        }
        journal.leave();
    }
    void serve(Broker &b) {
        surface6::milestone("SurfaceAtGPUReady");
        journal.show("Surface GPU ready at %u ms\n",surface6::uptimeMs());
        governor={};tuned=tuneFailed=0;pulse={};
        counted=0;seated=false;power={};
        answered();
        // Keep the service open until a real suspension, shutdown, error
        // or exhaustion of the unique command-cookie range. No idle test.
        unsigned last=0,active=0,next=100,samples=0;
        for (unsigned i=0;;i++) {
            b.serviceTicks=i;
            attach(b);
            heartbeat(b);
            rest(b);
            unsigned s=Broker::read(b.state);
            b.endReason=Broker::serviceEnd(s,light.ends(b.dark(),Broker::read(b.suspended)),Broker::read(b.terminating));
            if (b.endReason) break;
            unsigned count=Broker::read(b.completed)+Broker::read(b.dpu.moves);
            if (count!=last || s==Broker::Leased) active=i;
            last=count;
            b.quietTicks=i-active;
            watch(b);
            // Three seconds on, behind the first record of the running desktop.
            if (i>=150) tune(b);
            const bool due=i>=next && samples<60 && journal.offset<journal.limit-32768;
            const bool held=due && b.take(Broker::Open,Broker::Leased);
            if (due && !held && b.trace.data && Broker::read(b.trace.data->nativeDesktop)) late(b,LeaseHeld);
            if (held) {
                // Never issue filesystem I/O while holding the swap lease.
                // rc22: a record is made with the ring empty and no copy of a
                // frame between its start and its flip. A copy waits for its
                // flip on the display's thread, so look again at the next tick.
                if (auto *d=b.trace.data) if (d->gate && Broker::read(d->nativeDesktop)) {
                    if (d->view.scan) {b.release();late(b,FrameHeld);IOSleep(3);continue;}
                    // rc25: nor is a frame kept out while the GPU finishes what it has.
                    // Up to rc24 the lease was held for that, and the display's thread
                    // gave up after 4 ms and took the slow way for its frame.
                    (void)d->gate->poll(b.context);
                    if (Broker::read(d->view.since) && ++pulse.busy<100) {b.release();IOSleep(3);continue;}
                    pulse.busy=0;
                    const unsigned from=ticks();
                    (void)d->gate->drain(b.context);
                    b.waited(Stalls::Record,from,ticks());
                }
                b.harvest();
                Progress sample=b.p;
                sample.probeAck=Broker::read(b.commandAck);
                b.release();
                if (!streamSample(b,sample,3,sample.wp)) {
                    Broker::store(b.closing,1);
                    while (!b.detach()) IOSleep(2);
                    b.p.error=11;
                    return;
                }
                pulse.due=0;pulse.late=false;
                next=i+Broker::sampleInterval(++samples);
            }
            IOSleep(20);
        }
        // The GPU goes to sleep from the row that rc21 went to sleep from.
        if (b.trace.data && Broker::read(b.power)&8) for (unsigned i=0;i<50 && governor.level!=Governor::safe && !tuneFailed;i++) {
            setLevel(b,Governor::safe);
            if (governor.level!=Governor::safe) IOSleep(1);
        }
        if (guarded && !(b.trace.data && Broker::read(b.trace.data->native.v[NativeStats::Fail])) && ladder.rest()) save(ladder,Rested);
        Broker::store(b.closing,1);
    }
    // The hottest of the GPU's sensors, in tenths of a degree (GpuScale.h).
    int temperature() {return Heat::hottest(heat,heatRom,Heat::first,Heat::last);}
    unsigned tuned=0,tunedBusy=0,tuneFailed=0;
    // Off the native route the row stays where the start left it.
    void tune(Broker &b) {
        auto *d=b.trace.data;
        if (!d || !d->gate || !(Broker::read(b.power)&8)) return;
        const unsigned now=ticks(),wall=now-tuned;
        if (tuned && wall<Governor::window) return;
        const unsigned want=weigh(b,Governor::worked(Broker::read(d->view.busyUs),Broker::read(d->view.since),now),now,wall);
        if (want) setLevel(b,want);
    }
    // A window of WALL us is over, and the GPU has worked BUSY us in all. The row it should be at, or 0 at the first call.
    unsigned weigh(Broker &b,unsigned busy,unsigned now,unsigned wall) {
        auto &v=b.trace.data->native.v;
        if (!tuned) {
            // The address is that of the chip's sibling (GpuScale.h) and has
            // not been read on the Surface before rc22. If the machine does
            // not survive it, the journal ends with the first of two lines.
            journal.line("M7 heat step=1 version=0 control=0 now=0 us=%u\n",now-first);
            journal.flush();
            const bool open=heat.open(Heat::tm,page) && heatRom.open(Heat::srot,page);
            const int t=temperature();
            journal.line("M7 heat step=2 version=%u control=%u now=%u us=%u\n",open ? heatRom.get(Heat::version):0u,
                         open ? heatRom.get(Heat::control):0u,unsigned(t<0 ? 0:t),ticks()-first);
            journal.flush();
            tuned=now ? now:1;tunedBusy=busy;
            v[NativeStats::Level]=governor.level;
            return 0;
        }
        const int t=temperature();
        if (t==Heat::none) ++v[NativeStats::HeatBad];
        else {
            v[NativeStats::Heat]=unsigned(t<0 ? 0:t);
            if (v[NativeStats::MostHeat]<v[NativeStats::Heat]) v[NativeStats::MostHeat]=v[NativeStats::Heat];
        }
        (governor.level<=6 ? v[NativeStats::LevelMs+governor.level-1]:upperMs[governor.level-7])+=wall/1000;
        const unsigned worked=int(busy-tunedBusy)>0 ? busy-tunedBusy:0;
        climb(b,wall/1000,worked/1000);
        static constexpr unsigned khz[Governor::rows+1]={0,Votes::points[0].khz,Votes::points[1].khz,Votes::points[2].khz,
            Votes::points[3].khz,Votes::points[4].khz,Votes::points[5].khz,
            Votes::points[6].khz,Votes::points[7].khz,Votes::points[8].khz};
        power.look(__atomic_load_n(&surface6::shared,__ATOMIC_ACQUIRE));
        const unsigned want=governor.next(worked,wall,now,t,top(),khz);
        tuned=now ? now:1;tunedBusy=busy;
        return want;
    }
    void setLevel(Broker &b,unsigned want) {
        auto *d=b.trace.data;
        if (want==governor.level || tuneFailed || !d || !d->gate) return;
        // Somebody holds the lease: the next window will do.
        if (!b.take(Broker::Open,Broker::Leased)) return;
        const unsigned code=d->gate->vote(b.context,want);
        b.release();
        voted(d->native.v,code,want);
    }
    void voted(unsigned *v,unsigned code,unsigned want) {
        if (code) {
            ++v[NativeStats::VoteFails];tuneFailed=1;
            if (guarded && want>Governor::safe) {ladder.lock(want);save(ladder,NoVote);}
            return;
        }
        ++v[NativeStats::Votes];
        v[NativeStats::Level]=governor.level=want;
    }
#ifdef SURFACE_TURNIP
    // 27.3-0.0.22: the same on the other route, whose core says how long the GPU has worked (turnip::load). Its messages to the GPU's
    // firmware are this thread's alone, so no lease is needed.
    template<class T> void turnipTune(T &t) {
        auto *b=broker;
        if (!b || !b->trace.data) return;
        const unsigned now=ticks(),wall=now-tuned;
        if (tuned && wall<Governor::window) return;
        const auto load=turnip::load();
        if (!tuned) {
            governor={};tuneFailed=counted=0;seated=false;power={};
            answered();
        }
        Broker::store(b->trace.data->native.v[NativeStats::Completed],load.jobs);
        // WindowServer goes first at a shutdown, while there is a volume for the note.
        if (guarded && seated && !load.served && ladder.rest()) save(ladder,Rested);
        // One that has come back: the mark first, then the row.
        if (guarded && !seated && load.served && ladder.open() && save(ladder,Climbed)) ladder.trying=0;
        seated=load.served;
        const unsigned want=weigh(*b,load.busyUs,now,wall);
        if (want && want!=governor.level && !tuneFailed) voted(b->trace.data->native.v,t.otherVote(want),want);
    }
    // The route ends; LOST: because the GPU or its firmware did not go on. A row that was still being tried is not used again then. One that has worked
    // before is not blamed: 27.3-0.0.12 locked 1350 MHz for what a shader had done.
    template<class T> void turnipCool(T &t,bool lost) {
        if (guarded && lost && ladder.trying && governor.level==ladder.trying) {ladder.lock(governor.level);save(ladder,Hung);}
        else if (guarded && !lost && ladder.rest()) save(ladder,Rested);
        if (tuned && !lost && !tuneFailed && governor.level!=Governor::safe && !t.otherVote(Governor::safe)) governor.level=Governor::safe;
    }
#endif
    // A submission that never ends is noticed also when nobody waits for it.
    void watch(Broker &b) {
        auto *d=b.trace.data;
        if (!d || !d->gate || !Broker::read(d->nativeClients) || !b.take(Broker::Open,Broker::Leased)) return;
        (void)d->gate->poll(b.context);
        b.release();
    }
    // rc29: the display may start after the GPU.
    CursorLayer *cursor() {
        if (!layer && broker) layer=__atomic_load_n(&broker->layer,__ATOMIC_ACQUIRE);
        return layer;
    }
    static void pauseLayer() {IOSleep(2);}
    static unsigned level() {
        uint64_t el;
        __asm__ volatile("mrs %0, CurrentEL":"=r"(el));
        return unsigned(el>>2);
    }
    static unsigned ticks() {
        uint64_t t,ns;
        clock_get_uptime(&t);
        absolutetime_to_nanoseconds(t,&ns);
        return unsigned(ns/1000);
    }
    static void delay(unsigned us) {IODelay(us);}
    static unsigned witnessTime(unsigned) {
        uint64_t t,ns;
        clock_get_uptime(&t);
        absolutetime_to_nanoseconds(t,&ns);
        return unsigned(ns);
    }
    static bool canWitness() {return true;}
    static void sourceBarrier() {__asm__ volatile("dsb sy":::"memory");}
    static void cleanSource(const uint8_t *ptr,unsigned bytes) {
        // Keep X2's 64-byte PoC coverage and completion barrier. Issue
        // independent lines in groups, including the first partial line.
        uintptr_t i=uintptr_t(ptr)&~63ull,end=uintptr_t(ptr)+bytes;
        for (;end-i>=256;i+=256)
            __asm__ volatile("dc cvac, %0\n\tdc cvac, %1\n\tdc cvac, %2\n\tdc cvac, %3"
                ::"r"(i),"r"(i+64),"r"(i+128),"r"(i+192):"memory");
        for (;i<end;i+=64) __asm__ volatile("dc cvac, %0"::"r"(i):"memory");
        __asm__ volatile("dsb sy":::"memory");
    }
    static void clean(void *ptr,unsigned bytes) {
        for (uintptr_t i=uintptr_t(ptr)&~63ull;i<uintptr_t(ptr)+bytes;i+=64)
            __asm__ volatile("dc civac, %0"::"r"(i):"memory");
        __asm__ volatile("dsb sy":::"memory");
    }
    // One barrier for the rows of a window, not one for each row. Lines
    // shared with a neighbouring column are clean before they are dropped.
    static void cleanRows(uint8_t *ptr,unsigned row,unsigned bytes,unsigned rows) {
        for (;rows--;ptr+=row)
            for (uintptr_t i=uintptr_t(ptr)&~63ull;i<uintptr_t(ptr)+bytes;i+=64)
                __asm__ volatile("dc civac, %0"::"r"(i):"memory");
        __asm__ volatile("dsb sy":::"memory");
    }
    static void invalidateRows(uint8_t *ptr,unsigned row,unsigned bytes,unsigned rows) {
        __asm__ volatile("dsb sy":::"memory");
        for (;rows--;ptr+=row)
            for (uintptr_t i=uintptr_t(ptr)&~63ull;i<uintptr_t(ptr)+bytes;i+=64)
                __asm__ volatile("dc ivac, %0"::"r"(i):"memory");
        __asm__ volatile("dsb sy":::"memory");
    }
    static void invalidate(void *ptr,unsigned bytes) {
        __asm__ volatile("dsb sy":::"memory");
        for (uintptr_t i=uintptr_t(ptr)&~63ull;i<uintptr_t(ptr)+bytes;i+=64)
            __asm__ volatile("dc ivac, %0"::"r"(i):"memory");
        __asm__ volatile("dsb sy":::"memory");
    }
    bool readVotes(Votes &v) {
        if (!db.open(0x81c60000,0x20000)) return false;
        return v.make(const_cast<const uint8_t *>(db.data),0x20000);
    }
    bool open() {
        return gate.open(0x171000,page,true) && vote.open(0x162000,page,true) &&
            cc.open(0x3d90000,0x10000,true) && iommu.open(0x3da0000,0x40000,true) &&
            regs.open(0x3d00000,0x90000,true);
    }
    void close() {
        heat.close(); heatRom.close();
        regs.close(); iommu.close(); cc.close(); vote.close(); gate.close(); db.close();
    }
    unsigned clk(unsigned reg) {
        if (reg>=0x200000) return vote.get(reg-0x200000);
        if (reg>=0x100000) return gate.get(reg-0x100000);
        return cc.get(reg);
    }
    void clk(unsigned reg,unsigned v) {
        if (reg>=0x200000) vote.set(reg-0x200000,v);
        else if (reg>=0x100000) gate.set(reg-0x100000,v);
        else cc.set(reg,v);
    }
    unsigned rd(unsigned dw) {
        if (dw>=0x9e000/4 && dw<0xa0000/4) return cc.get(dw*4-0x90000);
        return dw<0x90000/4 ? regs.get(dw*4):~0u;
    }
    void wr(unsigned dw,unsigned v) {if (dw<0x90000/4) regs.set(dw*4,v);}
    unsigned mmu(unsigned off) {return iommu.get(off);}
    void mmu(unsigned off,unsigned val) {iommu.set(off,val);}
    uint64_t mmuFar(unsigned off) {
        if (!iommu.data || off>0x40000-8 || (off&4095)!=0x60) return ~uint64_t(0);
        return *reinterpret_cast<volatile uint64_t *>(iommu.data+off);
    }
#ifdef SURFACE_TURNIP
    // 27.3-0.0.16, for the other route (GpuTrial.h, turnipRun). One store of 64 bits: a page of the GPU's context leaves the TLB.
    void mmuWide(unsigned off,uint64_t value) {
        if (!iommu.data || off>0x40000-8 || (off&4095)!=0x620) return;
        *reinterpret_cast<volatile uint64_t *>(iommu.data+off)=value;
    }
    void *service() {return owner;}
    static uint64_t memoryBytes() {return max_mem;}
    // The display's driver is stopped, or the system really sleeps: serve() tells that from the unlit display of a start in
    // the same way. The GPU's power may go then, so the route ends before it, and does not come back in this start.
    bool leaving() {
        if (!broker || Broker::read(broker->terminating)) return true;
        return light.ends(broker->dark(),Broker::read(broker->suspended));
    }
    static void pause(unsigned ms) {IOSleep(ms);}
    // 27.3-0.0.21: the display is lit and shows pictures by itself. It gives that up when it goes dark, or when a flip fails
    // (resetDisplay); lit again, its hardware is looked at anew, as at the first light. Not without an end where it keeps failing.
    unsigned relit=0;
    bool lit(Broker &b) {
        if (attached && relit<20 && !Broker::read(b.dpu.enabled) && !b.dark() && !Broker::read(b.dpu.lost) && ticks()-tryAt>=1000000) {
            attached=false;tries=0;++relit;
        }
        attach(b);
        return Broker::read(b.dpu.enabled)==2 && b.dpu.base;
    }
    template<class T> void recordShow(const T &t) {
        journal.line("M7 turnip show open=%u code=%x base=%x at=%u\n",t.showing,t.showCode,broker->dpu.base,surface6::uptimeMs());
        journal.flush();
    }
    // A step of the start, on the disk before the step touches anything; with step Running, what the core says of itself; and
    // the end of each. A reset leaves the last step begun as the journal's last line.
    template<class T> bool recordTurnip(const T &t,unsigned step,uint64_t value) {
        const auto &r=t.other;
        turnipHeard();
        // On the screen too, for a photograph of a start that does not come back: a step before it begins, and how it ended.
        static const char *const names[]={"","tables","microcode","registers","rings","ring 0","engine","init","normal mode","register list",
            "switching","clock","core","running","stopped","check","discard"};
        if (step==turnip::Idle) journal.show(r.status ? "Surface GPU: failed in step %u, %x\n":"Surface GPU: started\n",r.step,r.status);
        else if (step==turnip::Checks) journal.show("Surface GPU: %u %s %u\n",step,names[step],unsigned(value));
        else if (step!=turnip::Running && step<sizeof(names)/sizeof(names[0])) journal.show("Surface GPU: %u %s\n",step,names[step]);
        journal.line("M7 turnip step=%u value=%llx at=%u route=%u now=%u status=%x detail=%x read=%x tables=%u streams=%u bits=%u mismatch=%x "
            "ttbr0=%llx list=%u pairs=%u triplets=%u clock=%llx phase=%u mode=%x rptr=%u wptr=%u busy=%x fault=%x early=%u late=%u unset=%u first=%x got=%x sync=%x\n",
            step,static_cast<unsigned long long>(value),surface6::uptimeMs(),t.route,r.step,r.status,r.detail,r.value,r.tablesStep,
            r.streams,r.outputBits,r.mismatch,static_cast<unsigned long long>(r.ttbr0),r.listBytes,r.pairs,r.triplets,
            static_cast<unsigned long long>(r.gpuClock),t.phase,rd(0xf400),rd(0x806),rd(0x807),rd(0x12),rd(0x8b5),
            t.unset[0],t.unset[1],t.unset[2],t.unsetAt,t.unsetRead,unsigned(journal.hardError));
        // 27.3-0.0.18: what the checks found (turnip/RingChecks.h), each before the next one begins; and at the end what they led to.
        for (;checksSaid<r.checked;checksSaid++) {
            const auto &c=r.checks[checksSaid];
            journal.line("M7 turnip check=%u status=%x fill=%x low=%x copy=%x wrong=%u\n",c.which,c.status,c.fill,c.low,c.copy,c.wrong);
        }
        // 27.3-0.0.19: every register of the list that a switch of rings left with another value.
        for (;lostSaid<r.lost && lostSaid<sizeof(r.losses)/sizeof(r.losses[0]);lostSaid++) {
            const auto &l=r.losses[lostSaid];
            journal.line("M7 turnip lost at=%x from=%x to=%x\n",l.at,l.from,l.to);
        }
        if (step==turnip::Idle) {
            journal.line("M7 turnip left list=%u blind=%u differs=%u lost=%u alone=%u loses=%u lock=%x,%x,%x,%x\n",r.listBytes,r.blind,
                r.differs,r.lost,r.alone,r.loses,r.lock[0],r.lock[1],r.lock[2],r.lock[3]);
            unsigned wrong=0;
            for (unsigned i=0;i<r.checked;i++) wrong+=!r.checks[i].good();
            journal.show(r.alone ? "Surface GPU: %u of %u checks right, one ring\n":"Surface GPU: %u of %u checks right\n",r.checked-wrong,r.checked);
        }
        if (step==turnip::Running && turnip::running()) {
            static char text[2048];
            size_t n=turnip::describe(text,sizeof(text)-1);
            if (n>sizeof(text)-1) n=sizeof(text)-1;
            text[n]=0;
            journal.line("M7 turnip rounds=%llu faults=%u pending=%u\n",static_cast<unsigned long long>(value),t.otherFaults,turnip::pending());
            // 27.3-0.0.20: the desktop's frames, each copied to the screen by the CPU, and the waits for the GPU before that.
            const auto &d=surface6::displayStats;
            using S=surface6::DisplayStats;
            journal.line("M7 turnip desk frames=%u mean=%u peak=%u slow=%u compressed=%u waits=%u wait=%u waitpeak=%u late=%u empty=%u\n",
                S::read(d.frames),d.mean(),S::read(d.peak),S::read(d.slow),S::read(d.compressed),S::read(d.waits),d.meanWait(),
                S::read(d.waitPeak),S::read(d.late),S::read(d.empty));
            // 27.3-0.0.21: and those the GPU copies. TAKEN: handed to it; SHOWN: on the panel; COPY: from asking to the end of the
            // copy, with what was still being drawn; HELD: the display's thread waited for the panel; LOST: the CPU has copied since.
            if (auto *b=broker) if (b->trace.data) {
                const auto &v=b->trace.data->native.v;
                const unsigned taken=Broker::read(v[NativeStats::Queued]),shown=b->p.confirmed;
                journal.line("M7 turnip flip open=%u taken=%u shown=%u copy=%u swap=%u held=%u heldmost=%u deferred=%u fallback=%u unqueued=%u moves=%u off=%u again=%u lost=%u error=%u\n",
                    t.showing,taken,shown,shown ? b->trace.data->view.busyUs/shown:0,taken ? Broker::read(v[NativeStats::SwapUs])/taken:0,
                    Broker::read(v[NativeStats::QueueUs]),Broker::read(v[NativeStats::QueueMost]),Broker::read(v[NativeStats::Deferred]),
                    b->p.fallback,S::read(d.unqueued),Broker::read(b->dpu.moves),Broker::read(b->dpu.fail),relit,t.showLost,b->p.error);
                // 27.3-0.0.22: the clock, with the milliseconds at each row; and frames that took more than 50 ms from the swap to the
                // end of their copy, with who had the GPU when that was noticed.
                journal.line("M7 turnip clock level=%u most=%u trying=%u proven=%u heat=%u hottest=%u votes=%u fails=%u busy=%u ms=%u,%u,%u,%u,%u,%u,%u,%u,%u proof=%u full=%u gate=%x\n",
                    governor.level,top(),ladder.trying,ladder.proven,Broker::read(v[NativeStats::Heat]),Broker::read(v[NativeStats::MostHeat]),
                    Broker::read(v[NativeStats::Votes]),Broker::read(v[NativeStats::VoteFails]),tunedBusy/1000,
                    v[NativeStats::LevelMs],v[NativeStats::LevelMs+1],v[NativeStats::LevelMs+2],v[NativeStats::LevelMs+3],v[NativeStats::LevelMs+4],
                    v[NativeStats::LevelMs+5],upperMs[0],upperMs[1],upperMs[2],ladder.busyMs,ladder.fullMs,t.gated);
                const unsigned all=__atomic_load_n(&t.longCount,__ATOMIC_ACQUIRE);
                for (unsigned i=longTold+T::longKept<all ? all-T::longKept:longTold;i!=all;i++) {
                    const auto &l=t.longs[i%T::longKept];
                    journal.line("M7 turnip long n=%u at=%u us=%u %s\n",i+1,l.at,l.us,l.who);
                }
                longTold=all;
                if (b->trace.data->stalls) stalled(*b->trace.data->stalls);
            }
            // Line by line: the journal drops a line of 768 characters or more.
            for (size_t at=0;at<n;) {
                size_t end=at;
                while (end<n && text[end]!='\n' && end-at<600) end++;
                journal.line("M7 turnip core %.*s\n",int(end-at),text+at);
                at=end<n && text[end]=='\n' ? end+1:end;
            }
        }
        journal.flush();
        return journal.kept();
    }
    // The core speaks from any thread, and the journal is the worker's: a line waits here for the worker, and one that comes
    // before the worker took it is counted only.
    char heard[100]={};
    unsigned hearing=0, unheard=0, checksSaid=0, lostSaid=0, longTold=0;
    void turnipLine(const char *text) {
        unsigned none=0;
        if (!__atomic_compare_exchange_n(&hearing,&none,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
            __atomic_add_fetch(&unheard,1u,__ATOMIC_RELAXED);
            return;
        }
        strlcpy(heard,text,sizeof(heard));
        __atomic_store_n(&hearing,2u,__ATOMIC_RELEASE);
    }
    void turnipHeard() {
        if (__atomic_load_n(&hearing,__ATOMIC_ACQUIRE)!=2) return;
        journal.line("M7 turnip says %s (%u more unrecorded)\n",heard,__atomic_exchange_n(&unheard,0u,__ATOMIC_RELAXED));
        journal.flush();
        __atomic_store_n(&hearing,0u,__ATOMIC_RELEASE);
    }
    // 27.3-0.0.17: every start takes this route, where it is compiled in. 2: CP_APRIV_CNTL is left as it resets, with the
    // processor's buffers mapped like every other page (rc7: written on a CP that ran, it reset the machine). 1 has it written
    // before the CP starts, as Linux and upstream have it. 27.3-0.0.16 asked a note on the Data volume, for one start at a time.
    static constexpr unsigned otherRoute=2;
    // prepareClock() has waited for the volume. From here on what the journal says is on the disk before the next step begins.
    __attribute__((noinline)) unsigned takeRoute() {
        journal.hard=true;
        journal.line("M7 other wanted=%u\n",otherRoute);
        journal.flush();
        return otherRoute;
    }
#endif
    // Ask the platform for the documented GPU_INIT_REGS service. No writes
    // to fuse registers, trusted memory or security policy on error.
    bool initPlatform() {
        auto call=[](uint64_t fn,uint64_t arg,uint64_t &value) {
            register uint64_t a0 __asm__("x0")=fn;
            register uint64_t a1 __asm__("x1")=1;
            register uint64_t a2 __asm__("x2")=arg;
            register uint64_t a3 __asm__("x3")=0;
            register uint64_t a4 __asm__("x4")=0;
            register uint64_t a5 __asm__("x5")=0;
            register uint64_t a6 __asm__("x6")=0;
            register uint64_t a7 __asm__("x7")=0;
            __asm__ volatile("smc #0" : "+r"(a0),"+r"(a1),"+r"(a2),"+r"(a3),
                "+r"(a4),"+r"(a5),"+r"(a6),"+r"(a7) : :
                "x8","x9","x10","x11","x12","x13","x14","x15","x16","x17","cc","memory");
            value=a1;
            return a0;
        };
        uint64_t result=0;
        scmStatus=unsigned(call(0xc2000601,0x02002801,result));
        available=result==1;
        if (scmStatus || !available) {
            scm=1;
            // Require confirmed platform initialization on Surface 2076.
            return false;
        }
        scm=2;
        scmStatus=unsigned(call(0x42002801,9,result)); // ALWAYS_EN, TSENSE_EN
        if (scmStatus) return false;
        scm=3;
        return true;
    }
    bool trap(unsigned stage,unsigned bank,const FaultRecord &f) {
        journal.line("M7 trap stage=%u bank=%u fsr=%x syn=%x valid=%u far_hi=%x far_lo=%x sid=%x attrs=%x\n",
            stage,bank,f.raw,f.syndrome,f.valid,f.hi,f.lo,f.sid,f.attrs);
        journal.flush();
        return journal.kept();
    }
    template<class T> bool recordRaster(const T &t,unsigned done) {
        const auto &a=t.render;
        // First differing values are synthetic only. Never record desktop
        // content, a cursor position or a digest of a live tile.
        bool test=a.pass!=DesktopLayer;
        journal.line("M7 raster8 stage=%u op=%u index=%u done=%u why=%u begin=%u end=%u token=%x seen=%x mark=%u us=%u rp=%u wp=%u busy=%x irq=%x global=%x pipe=%x hw=%x sqe=%x checked=%u errors=%u guards=%u changed=%u at=%u want=%x got=%x rb=%x zero=%u poison=%u opaque=%u mid=%x endpx=%x limit=%x\n",
            t.stage,a.pass,a.index,done,a.why,a.begin,a.end,a.token,a.observed,a.point,a.us,
            a.rp,a.wp,a.busy,a.irq,a.global,a.pipe,a.hw,a.sqe,a.checked,a.errors,a.guards,
            a.changed,test?a.first:0,test?a.want:0,test?a.got:0,a.rb,
            test?a.zero:0,test?a.poison:0,test?a.opaque:0,test?a.middle:0,test?a.last:0,t.limit);
        if (a.pass==MetalTriangle) {
            journal.line("M7 triangle done=%u abi=1 compile=44070031 build=1e80bb6e vs=%u fs=%u ib=%u reloc=13 attrs=%x br=%x bv=%x covered=%u background=%u\n",
                         done,vsWords*4,fsWords*4,ibWords,a.programAttrs,
                         a.observed,a.rb,a.covered,a.background);
        }
        journal.flush();
        return journal.kept();
    }
    template<class T> bool recordDrain(const T &t,unsigned event) {
        const auto &d=t.drain;
        journal.line("M7 drain stage=%u event=%u path=%u why=%u us=%u sqe0=%x sqe1=%x idle=%x client=%x arbiter=%x clear=%x counter=%x gx_off=%x rpmh=%x ao_busy=%x stable=%u reset=%x mismatch=%x routes=%x sync=%x banks=%x undo=%x req=%u initialack=%u redrive=%u beforedrop=%u afterack=%u heldus=%u gxreq=%x gxinit=%x gxack=%x gxclear=%x prime=%u latch=%u order=%u prepower=%u prereq=%u preack=%u postreq=%u postack=%u\n",
            t.stage,event,d.path,d.why,ticks()-d.start,d.first,d.last,d.idle,d.client,d.arbiter,
            d.clear,d.counter,d.power,d.rpmh,d.busy,d.stable,d.reset,d.mismatch,
            t.domain.routesBack,t.domain.synced,t.domain.banksBack,t.power.restoreError,
            d.request,d.initialAck,d.retry,d.beforeDrop,d.afterDrop,d.heldUs,
            d.gxRequest,d.gxInitial,d.gxAck,d.gxClear,d.prime,d.cxLatch,
            d.order,d.prePower,d.preReq,d.preAck,d.postReq,d.postAck);
        journal.flush();
        return journal.kept();
    }
    template<class T> bool recordCp(const T &t,unsigned event) {
        const auto &c=t.cp;
        journal.line("M7 engine stage=%u event=%u phase=%u el=%u mode=%x region=%x control=%x switch=%u sqe_ctl=%x rb_ctl=%x rptr=%u wptr=%u irq=%x fault=%x busy=%x\n",
            t.stage,event,t.phase,t.el,c.mode,c.region,c.control,t.transition,c.sqe,c.rb,c.rp,c.wp,
            c.irq,c.fault,c.busy);
        journal.flush();
        return journal.kept();
    }
    template<class T> bool arm(const T &t) {
        unsigned table=rd(0x1f985), reset=rd(0x1f800);
        if (table!=hfi || reset!=1) return false;
        journal.line("M7 armed fw=%x prior_ao=%x table=%x reset=%x\n",
                     t.version,t.priorAo,table,reset);
        journal.flush();
        return journal.kept();
    }
    template<class T> bool recordReply(const T &t,unsigned id) {
        // One bounded journal line per transaction. Preserve zero payload
        // words and distinguish a missing response from a zero header.
        char raw[Queue::maxReply*9+1]="-";
        if (t.q.captured>Queue::maxReply) return false;
        for (unsigned i=0;i<t.q.captured;i++) {
            unsigned offset=i*9;
            if (snprintf(raw+offset,sizeof(raw)-offset,"%08x%s",t.q.reply[i],
                         i+1==t.q.captured ? "" : ",")!=(i+1==t.q.captured ? 8:9)) return false;
        }
        journal.line("M7 reply stage=%u id=%u request=%x wait_us=%u txr=%u txw=%u rxr=%u rxw=%u reason=%u raw=%s\n",
            t.stage,id,t.request,t.elapsedAck,t.txRead,t.txWrite,t.rxRead,t.rxWrite,t.q.reason,raw);
        journal.flush();
        return journal.kept();
    }
    template<class T> bool checkpoint(const T &t) {
        journal.show("gpu:%u ",t.stage);
        journal.line("M7 step=%u stage=%u us=%u reg=%x value=%x idle=%x hfi=%x ack=%x error=%x\n",
            ++step,t.stage,ticks()-first,t.reg,t.raw,t.intr,t.request,t.q.ack,t.q.error);
        if (t.stage==Mapping || t.stage>=Cleanup) {
            journal.line("M7 wake round=%u ticket=%u oldfw=%u oldhfi=%u held=%u off=%u quiet=%u accepted=%u retained=%u fresh=%u\n",
                broker ? broker->round:0,t.resume,t.oldFw,t.oldHfi,t.held,t.off,t.quiet,t.accepted,t.retained,
                unsigned(t.bootResult==256 && (t.hfiResult&1) && t.acks>=5));
        }
        if (t.stage==Evidence || t.stage>=Cleanup) {
            journal.line("M7 desktop frames=%u mean_us=%u peak_us=%u over16=%u cpu=1\n",
                surface6::DisplayStats::read(surface6::displayStats.frames),surface6::displayStats.mean(),
                surface6::DisplayStats::read(surface6::displayStats.peak),surface6::DisplayStats::read(surface6::displayStats.slow));
        }
        if (t.stage==Clocks || t.stage==Ownership || t.stage>=Cleanup) {
            auto &p=t.power;
            journal.line("M7 clocks on=%x indirect=%x cb0=%x cb1=%x xo0=%x xo1=%x rs0=%x rs1=%x hub=%x lock=%x gmu_cfg=%x failed_value=%x undo=%x\n",
                p.on,p.indirect,p.before[0],p.after[0],p.before[1],p.after[1],p.before[2],p.after[2],
                p.hubCfg,p.locked,p.gmuCfg,p.failedValue,p.restoreError);
        }
        if (t.stage==Power || t.stage==Ownership || t.stage==Firmware || t.stage>=Cleanup) {
            // rc21: the rows of the table, the frequency voted for, and each row's votes.
            const auto &o=t.votes;
            journal.line("M7 votes phase=%u keys=%x gfx=%x cx=%x rows=%u khz=%u bw=%u g2=%x g3=%x g4=%x g5=%x g6=%x d1=%x d2=%x d3=%x d4=%x d5=%x d6=%x\n",
                o.phase,o.found,o.gx[1],o.cx,o.levels,o.levels ? Votes::points[o.start()-1].khz:0,o.levels ? o.bwOf[o.start()]:0,
                o.gx[2],o.gx[3],o.gx[4],o.gx[5],o.gx[6],o.dep[1],o.dep[2],o.dep[3],o.dep[4],o.dep[5],o.dep[6]);
            journal.line("M7 upper g7=%u g8=%u g9=%u d7=%u d8=%u d9=%u\n",o.gx[7],o.gx[8],o.gx[9],o.dep[7],o.dep[8],o.dep[9]);
            journal.line("M7 power initial=%x pll=%x fail=%x last=%x scm=%u slices=%x chip=%x gmem=%u fw=%x gx=%x\n",
                t.power.initial,t.power.pll,t.power.fail,t.power.last,scm,t.mask,t.chip,t.gmem,t.version,t.gx);
            journal.line("M7 iommu cr=%x id0=%x id1=%x id2=%x pages=%u tables=%u bind=%u reject=%u fsr=%x gfsr=%x\n",
                t.domain.cr,t.domain.id0,t.domain.id1,t.domain.id2,t.mem.mapped,t.mem.used,
                unsigned(t.mapped),t.domain.fail,t.mmuFault,t.global);
            journal.line("M7 route index=%u smr=%x s2cr=%x control=%x\n",
                t.domain.index,t.domain.matchWord,t.domain.routeWord,t.domain.control);
        }
        if (t.stage>=Mapping) {
            journal.line("M7 micro sub=%u available=%u scm_status=%x fuses=%x armed=%u boot_result=%x hfi_result=%x ao=%x index_log=%x ready=%u\n",
                t.sub,available,scmStatus,fuses,unsigned(t.armed),t.bootResult,t.hfiResult,
                t.ao,t.logIndex,unsigned(t.ready));
            journal.line("M7 queue count=%u reason=%u echo=%x wait_us=%u txr=%u txw=%u rxr=%u rxw=%u\n",
                t.acks,t.q.reason,t.q.echo,t.elapsedAck,t.txRead,t.txWrite,t.rxRead,t.rxWrite);
        }
        if (t.stage==Firmware || t.stage>=Cleanup) {
            auto &m=t.mem;
            journal.line("M7 pages privileged=%u shared=%u cache=%x dummy=%x debug=%x hfi_attrs=%x ring=%x\n",
                m.privileged,m.shared,m.cacheAttrs,m.dummyAttrs,m.debugAttrs,m.hfiAttrs,m.ringAttrs);
        }
        if (t.stage>=Engine) {
            journal.line("M7 render phase=%u init=%u tail=%u pre_rptr=%u pre_wptr=%u mask=%x secure=%u sqe_state=%x busy=%x rptr=%u wptr=%u seen=%x checked=%u bad=%u guard=%u fence_guard=%u first=%x last_pixel=%x\n",
                t.phase,t.initWords,t.tail,t.initialRead,t.initialWrite,t.irqMask,t.secure,t.sqeState,
                t.busy,t.rptr,t.wptr,t.seen,t.checked,t.bad,t.guardBad,t.fenceBad,t.firstPixel,t.lastPixel);
            auto *sprite=cursor();
            journal.line("M7 cache8 uche=%x cche=%x ways=%x aperture=%x prior=%x limit=%x rejected=%x raster_error=%u\n",
                t.uche,t.cche,t.ways,t.aperture,t.priorLimit,t.limit,
                sprite ? __atomic_load_n(&sprite->rejected,__ATOMIC_RELAXED):0,t.render.why);
        }
        if (t.stage>=Cleanup) {
            journal.line("M7 layer attempts=%u presented=%u stale=%u skipped=%u ccu=%x\n",
                t.render.layers,t.render.presented,t.render.stale,t.render.skipped,cacheControl);
            auto *a=cursor();
            journal.line("M7 pointer plane=%u swaps=%u mapped=%u clears=%u failures=%u moves=%u captures=%u shown=%u cpu=%u waited=%u\n",
                a?a->advertised:0,a?CursorLayer::read(a->swaps):0,a?CursorLayer::read(a->maps):0,
                a?CursorLayer::read(a->clears):0,a?CursorLayer::read(a->failures):0,a?CursorLayer::read(a->motions):0,
                a?CursorLayer::read(a->captures):0,a?CursorLayer::read(a->shown):0,a?CursorLayer::read(a->cpu):0,
                a?a->warmup:0);
            journal.line("M7 recovery op=%u planned=%u confirmed=%u path=%u\n",
                t.render.pass,unsigned(t.render.pass==RecoveryCopy),unsigned(t.recoveryCheck),t.drain.path);
            journal.line("M7 fault gfx_fsr=%x gmu_fsr=%x gfx_syn=%x gmu_syn=%x controls=%u\n",
                t.faults[0].raw,t.faults[1].raw,t.faults[0].syndrome,t.faults[1].syndrome,unsigned(t.controlRestored));
            journal.line("M7 shutdown cp=%u slumber=%u halt=%u released=%u\n",
                unsigned(t.cpStopped),unsigned(t.slumber),unsigned(t.halted),unsigned(t.released));
            journal.line("M7 result stop=%u restore=%u rptr=%u wptr=%u cookie=%x seen=%x bad=%u cm3=%x cp=%x irq=%x elapsed=%u pass=%u\n",
                t.stopped,t.restored,t.rptr,t.wptr,t.cookie,t.seen,t.bad,t.gmuFault,t.gpuFault,
                t.status,t.elapsed,unsigned(t.stage==Complete));
        }
        journal.flush();
        return journal.kept();
    }
    // rc17. Why the worker left after its gate without starting the GPU: 1 the
    // service is suspended, 2 no memory, 3 a later round without its ticket,
    // 4 ending while it waited for WindowServer. rc18: with the display's raw
    // power values (Broker::power).
    void leave(unsigned why) {
        journal.show("Surface GPU not started, reason %u\n",why);
        journal.line("M7 leave why=%u power=%u\n",why,broker ? Broker::read(broker->power):0u);
        journal.flush();
    }
    void start() {
        // Before the first journal write. Without it the two fields are 0.
        armStack(gauge);
        bool args=PE_parse_boot_argn("m7-gpu",&facts,sizeof(facts));
        args &= PE_parse_boot_argn("m66-id",&session,sizeof(session));
        // rc16. On the native route ("m7-native") WindowServer chooses its
        // driver before its first frame, so the GPU service cannot wait for
        // the desktop as it did since r10: it starts as soon as this journal
        // can be written. rc15 showed the other order on the Surface: the
        // service opened after 28 frames, and WindowServer drew on the CPU.
        unsigned route=0;
        const bool early=PE_parse_boot_argn("m7-native",&route,sizeof(route)) && (route==1 || route==2);
        // rc29. The GPU starts by itself: rc28 showed that it waited 29 s for a
        // lit display and WindowServer then 12 s for it. What the display needs
        // of it, the place of its pictures, is in the loader's map. The journal
        // keeps its text in memory until there is a volume, so a reset before
        // that leaves none; with "m7-order=1" everything waits as until rc28.
        unsigned order=0;
        PE_parse_boot_argn("m7-order",&order,sizeof(order));
        journal.clock=[]() -> unsigned {return ticks();};
        unsigned echo=0;
        journal.loud=PE_parse_boot_argn("surface-echo",&echo,sizeof(echo)) && echo==1;
        alone=early && order!=1 && journal.hold(256*1024);
        for (unsigned i=0;!early && i<240 && !(cursor() && CursorLayer::read(layer->frames));i++) IOSleep(500);
        (void)cursor();
        unsigned initial=layer ? CursorLayer::read(layer->frames):0;
        DesktopProgress progress{};
        journal.gpuTrial=true;
        journal.slot=broker->nextLog;
        // Reuse the exact first-boot observation, never fabricated swaps.
        if (broker->round) {initial=broker->initial;progress=broker->gate;}
        journal.line("M7 boot rev=%u session=%x evidence=%x display=%u args=%u gmu=%u sqe=%u aqe=%u\n",
                     unsigned(SURFACE_REVISION),session,facts,unsigned(display),unsigned(args),unsigned(sizeof(gmu)),
                     unsigned(sizeof(sqe)),unsigned(sizeof(aqe)));
        // A synced record precedes the wait as well as all MMIO. Leave
        // the CPU path untouched on missing frames or a missing journal.
        journal.flush();
        // Early in the boot the Data volume is not there to be written yet:
        // the record waits for it, up to two minutes, before any MMIO.
        for (unsigned i=0;early && !alone && i<480 && (journal.previousError || !journal.fileID || journal.used);i++) {
            IOSleep(250);
            journal.flush();
        }
        if (!journal.kept()) return;
        bool ready=false;
        const bool sooner=early && display && args && session && facts==M7_REQUIRED;
        if (sooner) ready=true;
        else if (display && initial && args && session && facts==M7_REQUIRED) {
            ready=progress.seconds>15 && progress.updates>=2 && progress.frames>=12;
            while (progress.seconds<75 && !ready) {
                IOSleep(1000);
                ready=progress.sample(CursorLayer::read(layer->frames));
            }
        }
        // ENTRY: stack left in start(). LOW: the least left so far, which is
        // what writing the record above has cost.
        journal.line("M7 gate initial=%u frames=%u seconds=%u updates=%u enabled=%u entry=%u low=%u early=%u\n",
                     initial,progress.frames,progress.seconds,progress.updates,unsigned(ready),
                     gauge.entry,gauge.low(),unsigned(sooner));
        journal.flush();
        if (!ready || !journal.kept()) return;
        first=ticks();
        broker->initial=initial;
        broker->gate=progress;
        broker->nextLog=journal.slot;
        // rc17: no way out of here without a line that says why. rc16 left
        // through the next one on the Surface, and the journal ended at the gate.
        if (sooner && !broker->round) {
            // The display's direct scanout is prepared only for a display that
            // is lit, and its buffers are placed in the GPU's address space
            // when the GPU starts. WindowServer may light the display first or
            // ask for the GPU first; that order is not known. So the GPU waits
            // for either, up to a minute: lit first, the scanout is prepared as
            // it always was; asked first, this session shows its frames through
            // the GPU's copy into the console. The record says which it was.
            unsigned tenths=0;
            const auto asked=[this] {
                return broker->trace.data ? Broker::read(broker->trace.data->native.v[NativeStats::Asks]):0u;
            };
            // rc18: and while the service is suspended it waits too, instead
            // of leaving at once as rc16 and rc17 did on the Surface: early in
            // the boot the display's power has not settled.
            while (!Broker::read(broker->terminating) && tenths<600 &&
                   !alone && (Broker::read(broker->suspended) || (broker->dark() && !asked()))) {
                IOSleep(100);
                ++tenths;
            }
            journal.line("M7 early lit=%u asks=%u waited=%u power=%u\n",unsigned(!broker->dark()),asked(),
                         tenths*100,Broker::read(broker->power));
            journal.flush();
            if (!journal.kept()) return;
            if (Broker::read(broker->terminating)) {leave(4);return;}
            // Where the loader put the display's pictures. Nothing of the display is touched.
            unsigned why=0;
            if (alone) {
                auto *proof=IONewZero(surface6::ProbeMemory,1);
                unsigned store=0;
                why=proof ? scanStore(*proof,*broker,session,store):30;
                if (!why && broker->dpu.room==2) broker->slots=store+M7_CURSOR_STORE;
                if (proof) {proof->releaseMaps();IODelete(proof,surface6::ProbeMemory,1);}
            }
            journal.line("M7 order alone=%u slots=%u reason=%u console=%u at=%u began=%u echo=%u\n",unsigned(alone),unsigned(!!broker->slots),why,
                unsigned(!!broker->console),surface6::uptimeMs(),began,unsigned(journal.loud));
            journal.flush();
            if (!journal.kept()) return;
        }
        light.seen=!alone || broker->round;
        if (light.ends(broker->dark(),Broker::read(broker->suspended))) {leave(1);return;}
        // A display that is not lit is left alone altogether: nothing of its scanout is looked at or taken.
        // rc29: and a GPU that starts alone does it later, in attach().
        if (!alone && broker->dpu.prepare && !Broker::read(broker->dpu.enabled) && !Broker::read(broker->dpu.lost) &&
            !(sooner && broker->dark()))
            broker->dpu.prepare(broker->dpu.board,session);
        if (!alone) broker->slots=broker->dpu.base;
        initialMoves=Broker::read(broker->dpu.moves);
        initialHides=Broker::read(broker->dpu.hidden);
        // The trial and its page pool are on the heap: start() is above every
        // journal write. No memory: the CPU desktop stays, before any MMIO.
        struct Run {
            Wired pool;
            Trial<Device,Wired> trial;
            explicit Run(Device &d) : trial(d,pool,{gmu,sqe,aqe,sizeof(gmu),sizeof(sqe),sizeof(aqe)}) {}
        };
        struct Owner {
            Run *run;
            Owner(Device &d) : run(static_cast<Run *>(IOMallocZero(sizeof(Run)))) {if (run) new (Emplace{run}) Run(d);}
            ~Owner() {if (run) {run->~Run();IOFree(run,sizeof(Run));}}
        } owner(*this);
        if (!owner.run) {
            IOLog("Surface M7 GPU trial has no memory, CPU desktop retained\n");
            leave(2);
            return;
        }
        auto &trial=owner.run->trial;
        trial.resume=broker->round && broker->wakeSession==session && broker->wakeRound==broker->round;
        broker->wakeSession=broker->wakeRound=0;
        if (broker->round && !trial.resume) {leave(3);return;}
        if (early && prepareClock()) trial.acd=AcdWanted;
        acd=&trial.acd;acdAcks=&trial.acdAcks;levels=&trial.votes.levels;
#ifdef SURFACE_TURNIP
        // The other route. WindowServer and every program learn at once that this service does not open (NativeService.h {4}),
        // and draw on the CPU: TurnipMetal's driver is loaded only by a program that names it.
        if (early && !broker->round && (trial.route=takeRoute())) Broker::store(broker->otherRoute,1);
#endif
        // rc18: a client that asks meanwhile learns that the GPU is on its way
        // (NativeService.h {4}); run() returns when the service has ended.
        if (broker->trace.data) Broker::store(broker->trace.data->native.v[NativeStats::Starting],1);
        surface6::milestone("SurfaceAtGPU");
        bool passed=trial.run(facts);
#ifdef SURFACE_TURNIP
        Broker::store(broker->otherRoute,2);
#endif
        if (broker->trace.data) Broker::store(broker->trace.data->native.v[NativeStats::Starting],0);
        cleanStop=passed && trial.released && trial.restored && trial.cpStopped && trial.halted &&
            trial.slumber && trial.controlRestored && trial.drain.reset==1 && trial.drain.stable>=2 &&
            trial.domain.synced==3 && trial.domain.banksBack==3 && trial.domain.routesBack==7;
        if (cleanStop) {
            broker->wakeSession=session;
            broker->wakeRound=broker->round+1;
        }
        if (passed && cursor() && trial.render.presented==8)
            layer->take(CursorLayer::Closed,CursorLayer::Cached);
        IOLog("Surface M7 GPU trial pass=%u stage=%u journal=%d CPU desktop retained\n",
            unsigned(passed),trial.stopped,journal.previousError);
    }
};

} // namespace m7
