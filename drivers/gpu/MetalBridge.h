// SPDX-License-Identifier: MIT
// Single-owner kernel broker. No mappings or command buffers cross the
// boundary. A contending caller uses the pre-existing CPU path immediately.
#pragma once
#include <stdint.h>
#include <string.h>
#include "../display/CursorLayer.h"
#include "../display/PanelClock.h"
#include "../../diagnostics/StackGauge.h"

// Constructs an object in memory from the kernel heap. Kernel threads have
// 16 KB of stack, so nothing large is a local variable in this driver.
namespace m7 { struct Emplace { void *at; }; }
inline void *operator new(size_t,m7::Emplace p) noexcept {return p.at;}
inline void operator delete(void *,m7::Emplace) noexcept {}

namespace m7 {
constexpr unsigned panelWidth=2880, panelHeight=1920, packedRow=4*panelWidth;
constexpr unsigned panelBytes=packedRow*panelHeight;
constexpr unsigned bandRows=16,bandBytes=bandRows*packedRow;
static_assert(panelHeight%bandRows==0 && panelHeight/bandRows<256 && bandBytes%4096==0);
constexpr unsigned maxSpans=8;
// Unique cookie suffix, bounded warm session. A composited desktop issues
// thousands of jobs a second, which used up a 16-bit suffix within a minute.
constexpr unsigned maxTransfers=16000000;
static_assert(maxTransfers<(1u<<24));
enum Job : unsigned { Calibration=1, BufferUpload, SystemCheck, WindowFrame, CursorOver, BufferCopy, BufferFill, Publish, Erase, ScanA, ScanB, MetalDraw, MetalClear, LayerDraw,
    LayerLoad, LayerStore, LayerFill };
struct Shape {
    unsigned w,h;
    // Destination and visible extent for a kernel-generated panel blit.
    unsigned x=0,y=0,visibleW=0,visibleH=0,sourceOffset=0;
    unsigned bytes() const {return w*h*4;}
    unsigned layerSourceBytes() const {return visibleW*visibleH*4*(1+y);}
    bool valid(Job j) const {
        // Selector 21 counts rows in units of 11520 bytes. Slots 2/3 and
        // 6/7 consume two units per RGBA16F row. Never admit half a row.
        // Slots from 4 run Program.metal, whose images share one import.
        if (j==LayerDraw) return w==panelWidth && h && h<=panelHeight && x<=7 && y<=1 &&
            (!(x&2) || !(h&1)) && (x<4 || !y) &&
            visibleW && visibleW<=4096 && visibleH && visibleH<=4096 &&
            layerSourceBytes()<=panelBytes && !sourceOffset;
        // A rectangle x,y of a caller's image with w pixels to a row, whose
        // row sourceOffset is the first one of the private result.
        if (j==LayerLoad || j==LayerStore || j==LayerFill)
            return w && w<=panelWidth && !(w%16) && h && h<=panelHeight && visibleW && visibleH &&
                x<w && visibleW<=w-x && y<h && visibleH<=h-y && sourceOffset<=y;
        if (j==Publish || j==Erase) {
            bool tile=!sourceOffset && w==h && (w==64 || w==128 || w==256);
            bool band=j==Publish && w==panelWidth && h && h<=panelHeight &&
                      !(h%bandRows) && visibleW==w && visibleH==h && !(y%bandRows) &&
                      sourceOffset%bandBytes==0 && sourceOffset<=panelBytes-bytes();
            return (tile || band) && x<panelWidth && y<panelHeight &&
                   visibleW && visibleH && visibleW<=w && visibleH<=h &&
                   visibleW<=panelWidth-x && visibleH<=panelHeight-y;
        }
        if (x || y || visibleW || visibleH || sourceOffset) return false;
        if (j==ScanA || j==ScanB) return w==panelWidth && h==panelHeight;
        if (j==MetalDraw) return w==64 && h==64;
        if (j==MetalClear) return w>=16 && w<=4096 && !(w%16) && h && h<=4096 &&
            bytes()>=16384 && bytes()<=4194304 && !(bytes()%4096);
        if (j==WindowFrame) return w==panelWidth && h && h<=panelHeight && !(h%bandRows);
        if (j==CursorOver) return w==h && (w==64 || w==128 || w==256);
        if (j==Calibration) return w==panelWidth && h==panelHeight;
        if (j==SystemCheck) return w==1024 && h==4;
        return (j==BufferUpload || j==BufferCopy || j==BufferFill) && w==1024 && h>=4 && h<=1024;
    }
};
// IEEE-754 encodings of small positive integer dimensions, without FP
// operations in kernel context. Scissor and texel bounds cover this request
// only, even if another client used a larger buffer immediately before it.
inline unsigned layerFloat(unsigned n) {
    if (!n) return 0;
    unsigned shift=31-__builtin_clz(n);
    return ((127+shift)<<23)|((n<<(23-shift))&0x7fffff);
}
// The reverse, for exact integers up to 4096. All ones for anything else.
inline unsigned layerWhole(unsigned bits) {
    if (!bits) return 0;
    const unsigned e=bits>>23;
    if (e<127 || e>139 || (bits&(0x7fffff>>(e-127)))) return ~0u;
    const unsigned n=((bits&0x7fffff)|0x800000)>>(150-e);
    return n<=4096 ? n:~0u;
}
// Program.metal, in words: 0 four images, 16 viewport, 20 scissor, 24 origin,
// 28 operations, 29 swap, 64 vertices. It masks every register, constant and
// operation index itself. Here: no texel beyond the data of this request,
// which may have come from another process, and bounded work.
constexpr unsigned programOperations=192, programBudget=32u<<20;
inline bool programData(const unsigned *u,Shape s) {
    if (!u || s.x<4 || !s.valid(LayerDraw)) return false;
    for (unsigned i=16;i<26;i++) if ((u[i]&0x7fffffff)>0x4b800000u) return false;
    for (unsigned i=64;i<160;i++) if ((u[i]&0x7fffffff)>0x4b800000u) return false;
    const unsigned x0=layerWhole(u[20]),y0=layerWhole(u[21]),x1=layerWhole(u[22]),y1=layerWhole(u[23]);
    if (x1>s.w || y1>(s.x&2 ? s.h/2:s.h) || x0>=x1 || y0>=y1) return false;
    if (u[28]>programOperations || u[29]>1 ||
        uint64_t(u[28])*(x1-x0)*(y1-y0)>programBudget) return false;
    const uint64_t words=s.layerSourceBytes()/4;
    for (unsigned i=0;i<4;i++) {
        const unsigned w=u[4*i+1]&0xffff,h=u[4*i+1]>>16;
        const uint64_t need=uint64_t(w ? w:1)*(h ? h:1)*(1+(u[4*i+2]&1));
        if (u[4*i]>=words || need>words-u[4*i]) return false;
    }
    return true;
}
inline bool layerData(const unsigned *u,Shape s) {
    if (s.x>=4) return programData(u,s);
    if (!u || !s.valid(LayerDraw)) return false;
    for (unsigned i=0;i<116;i++) if ((u[i]&0x7fffffff)>0x4b800000u) return false;
    if (u[20]>=u[22] || u[21]>=u[23] || u[22]>layerFloat(s.w) || u[23]>layerFloat(s.x&2 ? s.h/2:s.h) ||
        u[24]!=layerFloat(s.visibleW) || u[25]!=layerFloat(s.visibleH)) return false;
    // The source stride flag must agree with the number of bytes copied.
    if ((u[27]==layerFloat(2))!=bool(s.y) || (s.y && !u[26])) return false;
    // Only two boolean switches in the r30 fragment program. No sampler
    // descriptors or application-selected ISA cross this boundary.
    if ((u[113] && (u[113]!=layerFloat(1) || u[26]!=layerFloat(1))) ||
        (u[114] && (u[114]!=layerFloat(1) || !u[26]))) return false;
    for (unsigned i=26;i<=31;i++) if (u[i] && u[i]!=layerFloat(1) && u[i]!=layerFloat(2)) return false;
    return true;
}
// Consecutive draws into one window of the private result, selector 21's job
// in every other respect. The caller's rows are read once before the first
// job and written once after the last. Input: a table of four words per job
// (mode, texel width and height, first texel word), one 4 KiB page of layer
// data per job, then the texels. SnapMetal 8fe64cb likewise keeps the draws of
// a pass in one submission.
constexpr unsigned maxBatch=32, maxChain=16;
// The memory of one draw of a chain, and where its constants are in it.
constexpr unsigned laneBytes=3*4096, laneData=2*4096;
struct LayerBatch {
    static constexpr unsigned head=4096*(1+maxBatch), least=8192;
    unsigned jobs=0,rows=0,x=0,width=0,pitch=0,half=0;
    bool set(const uint64_t *v) {
        for (unsigned i=0;i<6;i++) if (v[i]>65535) return false;
        jobs=unsigned(v[0]);rows=unsigned(v[1]);x=unsigned(v[2]);width=unsigned(v[3]);
        pitch=unsigned(v[4]);half=unsigned(v[5]);
        return jobs && jobs<=maxBatch && half<=1 && rows && rows<=panelHeight>>half &&
            width && width<=panelWidth && x<=panelWidth-width &&
            !(pitch%64) && pitch<=row() && pitch>=left()+bytes();
    }
    unsigned row() const {return packedRow<<half;} // in the private result
    unsigned left() const {return x*4<<half;}
    unsigned bytes() const {return width*4<<half;}
    // A shorter structure would arrive inline, without a descriptor.
    unsigned output() const {return rows*pitch<least ? least:rows*pitch;}
    // IMAGE: the job samples a mapped image, not the texels of the request.
    bool shape(const unsigned *job,uint64_t texels,Shape &s,bool image=false) const {
        const unsigned mode=job[0];
        if (mode>15 || (mode>>1&1)!=half || job[1]>4096 || job[2]>4096) return false;
        s={panelWidth,rows<<half,(mode&3)|(mode>>1&4),mode>>2&1,job[1],job[2]};
        return s.valid(LayerDraw) && (image || uint64_t(job[3])*4<=texels) && (image || s.layerSourceBytes()<=texels-uint64_t(job[3])*4);
    }
    // Only the window was read, so no job may touch a pixel outside it.
    bool inside(const unsigned *u) const {
        const unsigned x0=layerWhole(u[20]),x1=layerWhole(u[22]),y1=layerWhole(u[23]);
        return x0>=x && x0<x1 && x1<=x+width && y1<=rows;
    }
};
// Selector 37 is selector 36 for images that stay where they are. The first
// page of the request, from word 128 on, also names memory of the caller: what
// to load under the draws, images to sample, and where the result belongs.
// Like SnapAdreno a2d43d0 (AdrenoMemoryMap), the kernel wires the caller's own
// pages for one request and maps nothing the caller could not read or write
// itself. Unlike there, the caller never learns or chooses a GPU address.
struct LayerPlan {
    static constexpr unsigned word=128,maxLoads=4,maxImages=8,imported=0xfffffff0u;
    struct Place {
        uint64_t address=0;
        unsigned pitch=0,height=0;
        unsigned bytes() const {return (pitch*height+4095)&~4095u;}
        bool valid(unsigned limit,unsigned align) const {
            return address && !(address&4095) && address<(1ull<<47) && pitch && pitch<=limit && !(pitch%align) &&
                height && height<=4096 && uint64_t(pitch)*height<=panelBytes;
        }
        bool same(const Place &o) const {return address==o.address && pitch==o.pitch && height==o.height;}
    };
    struct Load { Place from; unsigned x=0,y=0,w=0,h=0,color=0,memory=0; };
    unsigned loads=0,images=0,top=0,store=0;
    Load load[maxLoads]{};
    Place image[maxImages]{};
    // The result goes to STAGE, private memory of the caller. Only when every
    // job is done and STORE is set does it go to TARGET instead, so nobody
    // ever sees half a pass.
    Place stage{},target{};
    static bool target32(const Place &p) {return p.valid(packedRow,64) && p.height<=panelHeight;}
    static Shape shape(const Load &l,unsigned top) {
        return l.memory ? Shape{l.from.pitch/4,l.from.height,l.x,l.y,l.w,l.h,top}:
            Shape{panelWidth,panelHeight,l.x,l.y,l.w,l.h,top};
    }
    // The private result may hold pixels of another process. The first load
    // has to replace the whole window, and none may reach beyond it.
    bool valid(const LayerBatch &b) const {
        if (b.half || !loads || loads>maxLoads || images>maxImages || store>1 || top>=panelHeight) return false;
        for (unsigned i=0;i<loads;i++) {
            const auto &l=load[i];
            if (l.memory>1 || (l.memory && !target32(l.from)) ||
                !shape(l,top).valid(l.memory ? LayerLoad:LayerFill)) return false;
            if (l.x<b.x || l.x+l.w>b.x+b.width || l.y+l.h>top+b.rows) return false;
            if (!i && (l.x!=b.x || l.w!=b.width || l.y!=top || l.h!=b.rows)) return false;
        }
        for (unsigned i=0;i<images;i++) if (!image[i].valid(32768,4)) return false;
        return target32(stage) && stored(b,stage).valid(LayerStore) &&
            (!store || (target32(target) && stored(b,target).valid(LayerStore)));
    }
    Shape stored(const LayerBatch &b,const Place &to) const {return {to.pitch/4,to.height,b.x,top,b.width,b.rows,top};}
    // Zero, or one more than the image a job samples. The shaders address
    // texels as one array, so every texel of the shape has to be mapped.
    unsigned sampled(const unsigned *job,const Shape &s) const {
        const unsigned k=job[3]-imported;
        return job[3]>=imported && k<images && s.layerSourceBytes()<=image[k].bytes() ? k+1:0;
    }
};
static_assert(sizeof(LayerPlan)==336 && sizeof(LayerPlan)+LayerPlan::word*4<=4096 && maxBatch*16<=LayerPlan::word*4);
// What the job at hand must do besides drawing. Selector 21 keeps the default.
struct LayerSpan {
    unsigned left=0,bytes=0; // of every row, 0 for whole rows
    bool enter=true,leave=true,source=true;
    bool imported=false;  // the source is a mapped image
    unsigned color=0;     // of LayerFill
};
// Images of a caller, mapped for one job at a time.
// Those after ImageWindow are ImportWindow's kind, for a chain.
enum LayerWindow : unsigned { ImportWindow, ExportWindow, ImageWindow, ExtraWindow, LayerWindows=ExtraWindow+5 };
constexpr unsigned readWindows=1+LayerWindows-ExtraWindow;
constexpr unsigned readWindow(unsigned i) {return i ? ExtraWindow+i-1:ImportWindow;}
// One job of a chain: consecutive jobs in one submission with one doorbell
// and one wait. SnapMetal 8fe64cb puts all encoders of a command buffer into
// one submission. The order in the ring is the order of execution, and every
// job keeps the barriers and the fence it has on its own.
struct Link {
    Job job=LayerDraw;
    Shape shape{};
    // Where a load or a draw reads. Without a window, the staging input.
    unsigned window=LayerWindows, offset=0;
    unsigned fresh=0;     // bytes there that the CPU has just written
    unsigned color=0;     // of LayerFill
    bool textured=false;
};
// How much a job may keep the display waiting, in operations of Program.metal.
// The other kinds are weighted by their measured time per pixel (rc1 log).
inline uint64_t layerWork(const unsigned *u,Shape s) {
    const unsigned x0=layerWhole(u[20]),y0=layerWhole(u[21]),x1=layerWhole(u[22]),y1=layerWhole(u[23]);
    if (x1>s.w || y1>s.h || x0>=x1 || y0>=y1) return uint64_t(s.w)*s.h*programOperations;
    return uint64_t(x1-x0)*(y1-y0)*(s.x>=4 && u[28]>8 ? u[28]:8);
}
// Provided only by the gated display swap. The Metal user client has no
// selector for this type. A separate prepare reference survives the swap
// in the event that the CP or address-space drain fails.
struct FrameSource {
    void *memory=nullptr;
    uint64_t offset=0;
    bool (*hold)(void *)=nullptr;
    void (*drop)(void *)=nullptr;
    uint64_t (*segment)(void *,uint64_t,unsigned &)=nullptr;
    unsigned layout=0; // display-validated BGRA, &BGA linear or &BGA tile accounting
};
// Check the actual import before enabling direct flips. On arm64 the
// kernel has no SIMD state: gather independent words of a cache line
// before comparing, without a panel-sized temporary or bytewise WC reads.
inline bool samePanel(const uint8_t *source,const uint8_t *rendered) {
    static_assert(panelBytes%128==0);
    for (unsigned i=0;i<panelBytes;i+=128) {
        uint64_t a[16],b[16];
        __builtin_memcpy(a,source+i,sizeof(a));
        __builtin_memcpy(b,rendered+i,sizeof(b));
        uint64_t different=0;
        #pragma clang loop unroll(full)
        for (unsigned j=0;j<16;j++) different|=a[j]^b[j];
        if (different) return false;
    }
    return true;
}
struct Progress {
    unsigned stores[7]{}, formats[3]{}, matchedLayout=0, noTicket=0, noMap=0;
    unsigned replaced=0, expired=0, reclassified=0;
    unsigned renderStores=0,indexStores=0,sixStores=0;
    unsigned probeAttempt=0,probeMask=0,probeStatus=0,probeMismatch=0,probeWait=0,probeAck=0;
    unsigned submitted=0,confirmed=0,cancelled=0,waiting=0,waitUs=0,postUs=0;
    unsigned indexed=0,indexFlips=0,indexUs=0,indexChecked=0,indexCheckUs=0,indexAsked=0;
    unsigned verifyBytes=0,firstUs=0;
    unsigned batches=0,yields=0,batchKiB=0;
    unsigned layerIssued=0,layerWS=0,layerApp=0,layerTextured=0,layerOver=0,layerTime=0,halfWS=0,halfApp=0,programs=0;
    uint64_t layerBytes=0;
    // Selector 37. The kind of transfer that has been compared in full, any
    // difference found, and the pixels that never crossed the CPU.
    unsigned directs=0,loads=0,fillsLayer=0,images=0,layerStores=0,directKiB=0,directUs=0;
    uint64_t directBytes=0;
    unsigned directChecked=0,directBad=0,directOff=0,rescued=0,directDenied=0,directWhy=0;
    // Submissions of several jobs, the jobs in them, and requests that were
    // drawn both ways with the same result.
    unsigned chains=0,chained=0,chainChecked=0,chainOff=0;
    unsigned wsMatch=0,wsDirect=0,wsClear=0,wsDraw=0;
    unsigned imports=0,verifiedSource=0,direct=0,stageFallback=0,pinReject=0;
    unsigned pinUs=0,unpinUs=0,verifyUs=0,unmaps=0;
    unsigned tests=0,controlStale=0,wbStale=0,unexpected=0,proven=0,trialUs=0;
    unsigned coldNs[2]{},hotNs[2]{},afterNs[2]{},resident=0,method=0;
    unsigned cached=0,cleaned=0,verifiedWB=0,refusedWB=0;
    unsigned pinSamples=0,pinSegments=0,holdUs=0,mapUs=0,cleanUs=0,syncUs=0,maxMap=0,maxClean=0;
    unsigned count=0, calibrated=0, uploads=0, probes=0, frames=0, fallback=0;
    unsigned gpuUs=0, peakUs=0, wraps=0, last=0, cursorFrames=0;
    uint64_t bytes=0, dirty=0, frameBytes=0, blendBytes=0;
    unsigned published=0, erases=0, panelUs=0, testCopies=0, testFills=0;
    uint64_t panelTraffic=0;
    unsigned copies=0, fills=0, blitUs=0;
    unsigned blends=0, partial=0, unchanged=0, stageUs=0, publishUs=0;
    unsigned draw=0,clear=0,probeDraw=0,nativeUs=0,targets=0,flips=0,latchUs=0;
    unsigned readUs=0, diffUs=0, packUs=0;
    unsigned frameUs=0, blendUs=0, wallUs=0, wallPeak=0;
    unsigned error=0, bad=0, rp=0, wp=0, stamp=0, rb=0, token=0;
};
// One immutable acquisition record per display route. No glyphs, surface IDs,
// desktop pixels or absolute buffer addresses in the journal.
struct Beam {
    unsigned prior=0,after=0,attempt=0,status=0,total=0,lines=0,wraps=0,frames=0;
    unsigned stride=0,unpack=0,left=0,right=0,mixer=0,mixerR=0,offset=0;
};
// The layout of tiled and compressed surfaces on this platform: what stage 10
// of GpuNative.h programs and what NativeService.h tells the driver.
namespace layout {
constexpr unsigned highestBankBit=16, hbb=highestBankBit-13, hbbHigh=hbb>>2, hbbLow=hbb&3;
constexpr unsigned level2Off=1, level3Off=1;        // UBWC_FLAG_DISABLE_SWIZZLE_LVL2 | LVL3
constexpr unsigned versionTag=4;                    // UBWC 5.0
constexpr unsigned predictor565=1, amsbc=1, flagPredictor=2;
constexpr unsigned gras=hbb<<5|level3Off<<4|level2Off<<3;
constexpr unsigned colorCache=level3Off<<5|level2Off<<4|hbbHigh<<3|hbbLow<<1;
constexpr unsigned compressor=versionTag<<15|predictor565<<2|amsbc<<1;
constexpr unsigned shader=level3Off<<13|level2Off<<12|hbbHigh<<10|flagPredictor<<4|hbbLow<<1;
constexpr unsigned texture=level3Off<<7|level2Off<<6|hbbHigh<<4|hbbLow<<1;
static_assert(gras==0x78 && colorCache==0x36 && compressor==0x20006 && shader==0x3026 && texture==0xc6);
}
// The native route (GpuNative.h): what a client asks of the GPU service.
struct NativeCall { uint64_t iova; unsigned words; };
// What the service does for a client. All of it runs under the lease, on the
// caller's thread. 0: done. 1: a wrong argument, nothing changed. 2: not now.
// 3: the GPU is in doubt and the service is closing. 4: no room, wait for a
// submission to end.
struct FrameSource;
struct NativeGate {
    unsigned (*open)(void *);
    unsigned (*map)(void *,uint64_t iova,unsigned bytes,unsigned access,uint64_t (*phys)(void *,unsigned offset),void *who);
    unsigned (*unmap)(void *,uint64_t iova,unsigned bytes);
    unsigned (*submit)(void *,const NativeCall *,unsigned count,unsigned *fence);
    // rc7, for the test tool: one stage of the opening (GpuNative.h), and
    // which parts the frames of later submissions have.
    unsigned (*stage)(void *,unsigned which);
    unsigned (*parts)(void *,unsigned parts);
    // rc22. A submission returns as soon as the GPU has it. poll() notes what
    // has ended since, and never waits; drain() waits until nothing is left.
    unsigned (*poll)(void *);
    unsigned (*drain)(void *);
    // The copy of a surface to scan buffer 1 or 2, behind what is submitted
    // already, and the release of the surface once that copy has ended
    // (NativeView::scanned).
    unsigned (*scan)(void *,const FrameSource &,unsigned slot);
    unsigned (*unscan)(void *);
    // A row of the GPU's frequency table (GpuScale.h).
    unsigned (*vote)(void *,unsigned level);
    // rc23. The same for an application, by its place in NativeApps (1 to
    // NativeApps::most): a part of the address space of its own above 4 GiB.
    // Kept apart from the entries above, which stay WindowServer's as they
    // were. leave() takes the whole part away at once; 4: something still runs.
    unsigned (*appMap)(void *,unsigned app,uint64_t iova,unsigned bytes,unsigned access,uint64_t (*phys)(void *,unsigned offset),void *who);
    unsigned (*appUnmap)(void *,unsigned app,uint64_t iova,unsigned bytes);
    unsigned (*appSubmit)(void *,unsigned app,const NativeCall *,unsigned count,unsigned *fence);
    unsigned (*appLeave)(void *,unsigned app);
};
// rc23. Applications on the native route beside WindowServer. Counters only,
// written with atomic additions or under the lease; the name is what the
// kernel calls the process, for the journal on this machine.
struct NativeApps {
    static constexpr unsigned most=24;
    struct App {
        unsigned taken,pid,submits,done,gpuUs,peakUs,ownMiB,lentMiB,refused;
        char name[20];
    };
    App app[most];
    // Opened in all, now and at most at once; turned away: no place, or no
    // WindowServer on the route; submissions that waited for a turn.
    unsigned opens,now,peak,full,early,turns;
    unsigned pastSubmits,pastUs;    // of the applications that have left
};
// For the journal. Only counts, register values and addresses inside the window.
struct NativeStats {
    enum : unsigned { State, Writes, Mismatch, Maps, Unmaps, Pages, Submits, Completed, Calls, GpuUs, PeakUs,
                      Fail, Rptr, Wptr, Status, Irq, Global, PipeHw, PipeIrq, Ib1, Ib1Left, Ib2, Ib2Left,
                      Protect, Sequence, Stamp, BvStamp, Done, Stages, Parts,
                      // rc9: what the registers of stages 10 and 11 held before they were written.
                      Before,
                      // rc10: what the same registers read back after they were written.
                      After=Before+7,
                      // rc14: how many buffers were borrowed from the client, how many ranges
                      // of them were cleaned from the CPU's caches, and how many mappings go
                      // through the caches instead (Data::nativeBorrow says which it is).
                      Borrowed=After+7, Syncs, Snooped,
                      // rc15: the most pages the window held at once, and how many clients were admitted.
                      // rc16: how often a client asked whether the service is up (it waits for it).
                      // rc18: 1 while the worker is powering the GPU up; the client that asks is told so and
                      // waits longer than for a service nobody has begun to start.
                      // rc19: what the kernel would not give its client (how often, why as bits of
                      // NativeService.h, and the largest such request in MiB), and what the client holds
                      // now: buffers, its own in MiB, borrowed ones in MiB. rc18 on the Surface ran out
                      // of the window and only the client's own output said so.
                      MostPages, Opens, Asks, Starting, Refused, RefusedWhy, Live, OwnMiB, LentMiB, MostAsk,
                      // rc22, times in microseconds. Flying: the most submissions at once. SubmitUs: inside
                      // the submit calls. GapUs: from the end of one to the start of the next, less the time
                      // waited for fences in between: the client's own work. Waits, WaitUs: for fences.
                      Flying, SubmitUs, GapUs, Waits, WaitUs, NoRoom,
                      // Frames whose copy went behind the rendering, those of them that waited for the
                      // display first, submissions that waited for such a frame, and the display's own time.
                      Queued, Deferred, Held, SwapUs, ScanUs, Lagged, LateFrames,
                      // GpuScale.h: the row now, how often it changed and failed to, the temperature of the
                      // hottest sensor (tenths of a degree, last and highest), readings that were not valid,
                      // and milliseconds spent in each row.
                      Level, Votes, VoteFails, Heat, MostHeat, HeatBad, LevelMs, LevelEnd=LevelMs+5,
                      // rc23, a submission that did not end: whose it is (0 WindowServer, otherwise the place of
                      // the application), how many of its command buffers the CP had taken and how many it has, the
                      // one taken last (address, words), how long it had run, how many were in the ring, the row of
                      // the frequency table, and what each pipe was reading. rc22 on the Surface read the
                      // registers of the pipes without choosing one, and got 0xdeafbead.
                      LostWho, LostTaken, LostOf, LostHigh, LostLow, LostWords, LostUs, LostFlying, LostLevel,
                      Status1, GfxStatus, BrStatus, BvStatus, MiscStatus,
                      BrIb1High, BrIb1Low, BrIb1Left, BrIb2High, BrIb2Low, BrIb2Left,
                      BvIb1High, BvIb1Low, BvIb1Left, BvIb2High, BvIb2Low, BvIb2Left,
                      // rc25, waits in microseconds, all and the longest: the display's thread for the commands
                      // of a frame (LateFrames counts them, Overdue those given up), a submission for the frame
                      // before it (Held), and the display's thread for a scan buffer. Rode: moves of the pointer
                      // that went with a flip.
                      OrderUs, OrderMost, Overdue, HeldUs, HeldMost, QueueUs, QueueMost, Rode, Count };
    unsigned v[Count]{};
};
struct Crossbar {
    unsigned active=0, bg[2]{}, used[2]{}, src[2]{}, mode=0, stage=0, pipes=0;
};
struct DisplayPath {
    unsigned second=0, attr=0, fmt=0, ctrl=0, fault=0, config=0, upstream=0;
    unsigned walked=0, bytes=0, why=0, denied=0, depth=0;

    unsigned hits=0,slot=0,smr=0,route=0,cbar=0,cba2r=0,ctl=0,fsr=0,leaves=0,error=0;
};
struct DisplayLink {
    unsigned control=0,id0=0,id1=0,id2=0;
    DisplayPath paths[2]{};
    Beam beam{};
    Crossbar mux{};
    void *board=nullptr;
    void (*prepare)(void *,unsigned)=nullptr;
    bool (*flip)(void *,unsigned)=nullptr;
    bool (*post)(void *,unsigned)=nullptr;
    int (*retire)(void *,bool)=nullptr;
    unsigned phase=0,polls=0;
    bool (*pointer)(void *,const uint8_t *,int,int,unsigned,unsigned,bool)=nullptr;
    int (*poll)(void *)=nullptr;
    bool (*restore)(void *)=nullptr;
    void (*recover)(void *,unsigned,uint8_t *)=nullptr;
    unsigned base=0,tag=0,proof=0,room=0,sids=0,walk=0,layout=0,fmt=0,mode=0;
    unsigned copy=0,low=0,cover=0,clockMask=0,counter=0,checks=0,tries=0;
    unsigned enabled=0,fail=0,slot=0,moves=0,hidden=0,restored=0,lost=0;
};
// X1EGopDisplay eaa3489 separates programming from confirmed scanout.
// The X2 display gate is the sole producer. Export a bounded read-only
// timing history, never IOSurface IDs, pixels, addresses or cursor details.
// Each slot is published only after all fields are complete. Reads do not
// take the GPU lease or extend its lifetime.
// rc22. Until rc21 a submission returned when the GPU had finished it, and a
// swap when its copy to the scan buffer had: the CPU and the GPU took turns.
// Now both go into the ring and the call returns. The ring runs in order, so
// the copy sees the finished frame without the CPU waiting for it.
//
// One copy at a time (one window of addresses for its source). A frame that
// comes while the last flip is not on the panel yet waits here (NEXT) until
// a scan buffer is free; no later submission of the client enters the ring
// before it, so nothing can draw into its surface first.
//
// DONE and SCANNED are written by whoever polls, under the lease. SCAN, NEXT
// and everything of the display engine belong to the display's own thread.
// rc26. The tick of the panel, and what the journal says of it and of the
// pointer. Allocated by itself: PresentationLog::Data has no room left.
struct PointerPace {
    PanelClock clock;
    // For the record. ALONE: sent without a flip. JOINED: flips that took a pending
    // pointer along. AGE: from a move to the panel, in microseconds. SLOW: 40 ms
    // or more of it. EARLY, TAKEN: DisplayEngine.h, with the smallest line.
    unsigned alone,joined,aged,ageUs,ageMost,slow,early,earlyLine,taken,takenLine;
    // How late the timers came: the tick, and the one of flips and pointer.
    unsigned tickAt,turnAt,tickLate,turnLate,tickMost,turnMost;
    // The timing that the firmware left in the interface of the display engine,
    // only read, for a later change to 120 Hz, as Guoguang did 60 to 90
    // (X1EDpuTiming.h). rc27: the DisplayPort link is not read. rc26 did at the
    // start of the display, with X1E's offset, and the machine reset (DisplayMap.h).
    static constexpr unsigned intfRegs[]={0x04,0x08,0x0c,0x14,0x1c,0x24,0x2c,0x34,0x3c,0x40,0x60,0x64,0x90,0x170};
    unsigned intf[14],told;
    void saw(unsigned what,unsigned line) {
        if (!what) {++joined;return;}
        auto &n=what==1 ? early:taken;
        auto &least=what==1 ? earlyLine:takenLine;
        if (!n++ || line<least) least=line;
    }
    void arrived(unsigned us) {
        ++aged;ageUs+=us;
        if (us>ageMost) ageMost=us;
        if (us>=40000) ++slow;
    }
    // A timer meant for DUE came at NOW. Later by a millisecond counts.
    static void came(unsigned now,unsigned &due,unsigned &late,unsigned &most) {
        const int us=due ? int(now-due):0;
        due=0;
        if (us<=0) return;
        if (us>=1000) ++late;
        if (unsigned(us)>most) most=unsigned(us);
    }
};
// rc25, the pointer beside the flips (SurfaceScanout.h). LOAD puts it into the
// flip that is about to be written, EDGE tells the time left until the panel
// takes a flush. WHO is the display's own state: CARRY is called for every
// flip, IDLE while the display's thread waits for something.
struct PointerLink {
    bool (*load)(void *,const uint8_t *,int,int,unsigned,unsigned,bool);
    unsigned (*edge)(void *);
    void (*carry)(void *);
    void (*idle)(void *);
    void *who;
    unsigned riding;    // the flip under way has the pointer: 1 shown, 2 hidden
    // rc26. DUE: until a pointer sent alone may have landed. TICK: PanelClock.h.
    unsigned (*due)(void *);
    unsigned (*tick)(void *);
    unsigned landed;        // when the last flip was seen on the panel, 0 none
    unsigned since;         // when the oldest move in the pointer under way came
    PointerPace *pace;      // may be null
    void arrived(unsigned now) {
        if (since && pace) pace->arrived(now-since);
        since=0;
    }
};
// rc25. What took 20 ms or more, by the clock of the flips (trace.stamp), so
// that a pause in SurfaceDrag's record can be looked up. The journal writes
// what is new since its last record.
struct Stalls {
    // ORDER: the display's thread for a frame's commands. HOLD: a submission for
    // the frame before. QUEUE: the display's thread for a scan buffer. PANEL: a
    // flip. CLIENT: WindowServer between two submissions, its fences not
    // counted. GPU: one submission, plus 16 times the application's place.
    // RECORD: the journal's, with the lease held. 27.3-0.0.10, from 5 ms on and
    // with the buffer's pages for SUBMITS: PIN, the pages of a surface that
    // WindowServer lends; DOOR, the wait for the lease; MAP, their leaves.
    enum : unsigned { Order=1, Hold=2, Queue=3, Panel=4, Client=5, Gpu=6, Record=7, Pin=8, Door=9, Map=10 };
    static constexpr unsigned capacity=64;
    struct Entry {unsigned at,kind,us,submits;} entry[capacity];
    unsigned count,told;    // TOLD: up to where the journal has them
    // 27.3-0.0.13, page faults of the clients (GpuTrial.h, clientFault()): how often one was seen, how often more than
    // one had come since the last look, and of the first and of the latest whose submission was running (0 WindowServer,
    // a place of the applications, 255 the display's copy, 254 none), the address and the SMMU's syndrome.
    struct Stray {unsigned who,high,low,syndrome;} first,late;
    unsigned strays,crowds;
};
struct NativeView {
    unsigned done;              // the last submission that has ended
    unsigned busyUs;            // time the GPU has worked, for GpuScale.h
    unsigned since;             // rc23: when the submission it works on began, 0: none
    unsigned scan, scanned;     // the scan buffer being copied to; the copy has ended
    unsigned scanAt, nextAt, postAt;
    unsigned snoopOff;          // the read through the CPU's caches was refused
    unsigned lag;               // submissions come from a thread of the driver's
    unsigned swapSeen;          // submissions at the last swap
    unsigned lastCall, waited;  // of GapUs
    FrameSource next;
};
struct PresentationLog {
    static constexpr unsigned capacity=128;
    // Per-store timing from WindowServer, not a GPU receipt. It follows the
    // same one-shot ticket through asynchronous scanout as the route. Never
    // report a replaced, unmatched or expired ticket on a subsequent flip.
    struct Cost { unsigned field[20]; };
    struct Entry { unsigned sequence,submit,confirm,route,shaders,epoch; Cost cost; };
    // SurfaceDisplay must stay inside the 16 KiB kalloc type limit.
    // Optional, owned for the same lifetime as the display and its broker.
    struct Data {
        Entry slots[capacity];
        unsigned legacyWS[3],auditWS[32];
        Cost pending[8],active;
        unsigned wsStats[10],wsDetail[10];  // selectors 15 and 16
        unsigned storeKinds[8],storeRoutes[8];
        // The least kernel stack left during a draw request of any client.
        // In bytes, 0 before the first measurement.
        unsigned callerStack;
        // The native route of GpuNative.h: null until the service offers it.
        // The broker itself has no room left (see the size check below).
        const NativeGate *gate;
        // Written under the lease; the counters of borrowed pages (rc14) by the
        // one client's service, under its own lock.
        NativeStats native;
        // At most one client of the native route.
        unsigned nativeClients;
        // rc14: how the one client may borrow pages (NativeService.h), chosen by
        // the test tool. Zero, not at all, unless it asks.
        unsigned nativeBorrow;
        // rc15: the boot put WindowServer on the native route (the way its
        // pages are borrowed, 1 or 2), and WindowServer is the client now.
        unsigned nativeRoute, nativeDesktop;
        // rc22: frames on their way to the display (NativeView).
        NativeView view;
        NativeApps apps;
        PointerLink pointer;
        Stalls *stalls;
    };
    static_assert(sizeof(Data)<=16384);
    Data *data=nullptr;
    unsigned latest=0,start=0,route=0,shaders=0,epoch=0;
    unsigned (*stamp)()=nullptr;
    void latch(unsigned us) {
        if (!data) return;
        unsigned seq=__atomic_load_n(&latest,__ATOMIC_RELAXED)+1;
        if (!seq) return;
        auto &slot=data->slots[seq%capacity];
        __atomic_store_n(&slot.sequence,0,__ATOMIC_SEQ_CST);
        __atomic_store_n(&slot.submit,start,__ATOMIC_RELEASE);
        __atomic_store_n(&slot.confirm,us,__ATOMIC_RELEASE);
        __atomic_store_n(&slot.route,route,__ATOMIC_RELEASE);
        __atomic_store_n(&slot.shaders,shaders,__ATOMIC_RELEASE);
        __atomic_store_n(&slot.epoch,epoch,__ATOMIC_RELEASE);
        for (unsigned i=0;i<20;i++)
            __atomic_store_n(&slot.cost.field[i],data->active.field[i],__ATOMIC_RELEASE);
        __atomic_store_n(&slot.sequence,seq,__ATOMIC_RELEASE);
        __atomic_store_n(&latest,seq,__ATOMIC_RELEASE);
    }
    void costs(unsigned want,uint64_t *out) const {
        for (unsigned i=0;i<11;i++) out[i]=0;
        unsigned head=__atomic_load_n(&latest,__ATOMIC_ACQUIRE);
        if (!data || !want || want>head || head-want>=capacity) return;
        auto &s=data->slots[want%capacity];
        if (__atomic_load_n(&s.sequence,__ATOMIC_ACQUIRE)!=want) return;
        for (unsigned i=0;i<10;i++) {
            unsigned lo=__atomic_load_n(&s.cost.field[2*i],__ATOMIC_ACQUIRE);
            unsigned hi=__atomic_load_n(&s.cost.field[2*i+1],__ATOMIC_ACQUIRE);
            out[1+i]=lo|(uint64_t(hi)<<32);
        }
        if (__atomic_load_n(&s.sequence,__ATOMIC_ACQUIRE)==want) out[0]=want;
        else for (unsigned i=1;i<11;i++) out[i]=0;
    }
    // The caller requests a specific sequence, or zero to get the head.
    // Returning sequence zero reports a gap without exposing a torn slot.
    void sample(unsigned want,uint64_t *out) const {
        unsigned head=__atomic_load_n(&latest,__ATOMIC_ACQUIRE);
        out[0]=head;
        out[1]=out[2]=out[3]=out[4]=0;
        if (!data || !want || want>head || head-want>=capacity) return;
        auto &s=data->slots[want%capacity];
        if (__atomic_load_n(&s.sequence,__ATOMIC_ACQUIRE)!=want) return;
        unsigned a=__atomic_load_n(&s.submit,__ATOMIC_ACQUIRE);
        unsigned z=__atomic_load_n(&s.confirm,__ATOMIC_ACQUIRE);
        unsigned r=__atomic_load_n(&s.route,__ATOMIC_ACQUIRE);
        unsigned n=__atomic_load_n(&s.shaders,__ATOMIC_ACQUIRE);
        unsigned e=__atomic_load_n(&s.epoch,__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&s.sequence,__ATOMIC_ACQUIRE)!=want) return;
        out[1]=want;out[2]=(uint64_t(a)<<32)|z;out[3]=(uint64_t(n)<<32)|r;out[4]=e;
    }
};
// rc29. A GPU that starts by itself runs while the display's power has yet to
// settle, and nothing says how often the system's word goes on and off in that
// time. Before the display has been lit once, a suspension is that and no sleep:
// it is counted, and the service goes on.
struct FirstLight {
    bool seen;
    unsigned held;
    bool ends(bool dark,bool suspended) {
        seen|=!dark;
        if (seen) return suspended;
        held+=suspended;
        return false;
    }
};
struct Broker {
    PresentationLog trace{};
    DisplayLink dpu{};
    // Idle power management is deferred. Keep the r17 stop codes for
    // journal compatibility. A quiet desktop alone must never revoke GX.
    enum End : unsigned { Running, Idle, Exercise, Budget, Suspend, Failure, Deadline };
    unsigned endReason=0,serviceTicks=0,quietTicks=0;
    static unsigned serviceEnd(unsigned current,bool suspend,bool terminate) {
        if (current==Failed) return Failure;
        if (current==Closed) return Budget;
        return suspend || terminate ? Suspend:Running;
    }
    // At most 60 live samples plus calibration, activation and the final
    // drain. Preserve space for the shutdown record even on long runs.
    static unsigned sampleInterval(unsigned n) {
        return n<10 ? 250:n<20 ? 500:n<30 ? 3000:9000;
    }
    unsigned drawAck=0;
    unsigned wakeSession=0,wakeRound=0; // worker-owned, consumed once after verified shutdown
    enum : unsigned { InFlight=1, Latched=2, Cancelled=3 };
    // Only the display gate touches the DPU. The worker may sample a
    // completion under its lease, including during GPU shutdown. It never
    // polls hardware or releases a slot based on a submission count.
    int advanceDisplay(bool wait) {
        if (read(dpu.phase)!=InFlight) return 1;
        int done=read(dpu.enabled) && dpu.retire ? dpu.retire(dpu.board,wait):-1;
        if (!done && !wait && ++dpu.polls<4) return 0;
        if (done>0 && trace.stamp) trace.latch(trace.stamp());
        landed(done>0);
        store(dpu.phase,done>0 ? Latched:Cancelled);
        return done>0 ? 1:-1;
    }
    void landed(bool shown) {
        if (!trace.data) return;
        auto &riding=trace.data->pointer.riding;
        if (shown && trace.stamp) {
            const unsigned now=trace.stamp();
            trace.data->pointer.landed=now ? now:1;
            if (riding) trace.data->pointer.arrived(now);
        }
        if (shown && riding) {
            add(riding==1 ? dpu.moves:dpu.hidden);
            count(NativeStats::Rode);
        }
        riding=0;
    }
    // rc25. A wait of KIND that began at BEGIN is over.
    void waited(unsigned kind,unsigned begin,unsigned end,unsigned sum=0,unsigned most=0) {
        if (!trace.data) return;
        const unsigned us=end-begin;
        auto &k=trace.data->native.v;
        if (sum) count(sum,us);
        if (most && us>read(k[most])) store(k[most],us);
        stalled(trace.data->stalls,kind,end,us,read(k[NativeStats::Submits]));
    }
    static void stalled(Stalls *s,unsigned kind,unsigned at,unsigned us,unsigned submits) {
        if (!s || us<(kind>=Stalls::Pin && kind<=Stalls::Map ? 5000u:20000u)) return;
        const unsigned n=__atomic_fetch_add(&s->count,1u,__ATOMIC_ACQ_REL);
        s->entry[n%Stalls::capacity]={at,kind,us,submits};
    }
    void idle() {
        if (trace.data && trace.data->pointer.idle) trace.data->pointer.idle(trace.data->pointer.who);
    }
    void harvest() {
        if (!p.waiting) return;
        unsigned phase=read(dpu.phase);
        if (phase==InFlight) return;
        if (phase==Latched) {
            ++p.confirmed;
            ++p.flips;
            if (p.waiting&2) ++p.direct;
            if (p.waiting&4) ++p.wsDirect;
            if (p.waiting&8) ++p.indexFlips;
        } else ++p.cancelled;
        p.waiting=0;
    }
    void resetDisplay(unsigned why) {
        if (!__atomic_exchange_n(&dpu.enabled,0u,__ATOMIC_ACQ_REL)) return;
        if (read(dpu.phase)==InFlight) store(dpu.phase,Cancelled);
        if (why) store(dpu.fail,why);
        if (dpu.restore && dpu.restore(dpu.board)) add(dpu.restored);
        else add(dpu.lost);
        dpu.slot=0;
        if (trace.data) trace.data->pointer.riding=0;
    }
    enum : unsigned { Cold, Open, Leased, Failed, Closed };
    uint64_t console=0; // Set once, by whichever of the two services starts first.
    // rc29: the place of the display's two pictures, for the GPU's tables (ScanStore.h).
    // dpu.base has the same once the display's hardware has been checked.
    unsigned slots=0;
    struct CursorLayer *layer=nullptr;     // the display's, 0 until it has started
    unsigned state=Cold, clients=0, ws=0, returned=0, missed=0, completed=0, cpuFrames=0, closing=0;
    // Opening the kernel client precedes the IOKit policy decision. Count a
    // handshake only when a valid status RPC reaches the client afterwards.
    unsigned handshakes=0, wsHello=0, polls=0, livePolls=0, closeCount=0;
    unsigned received=0, delivered=0, wsDelivered=0, errors=0, lastRC=0;
    unsigned rotated=0, badSurface=0, inactive=0, contention=0, failed=0;
    unsigned commandAck=0;
    unsigned legacyRender=0,legacyCompute=0,legacyBlit=0;
    unsigned wsStores=0;
    // Like X1EGopDisplay's pending surface, match only the ID from the
    // actual swap. Tickets convey no authority to map or modify a surface.
    unsigned surfaceID=0;
    uint64_t pendingStore[8]{};
    // Guarded by the same lease as the actual swap and its one-shot ticket.
    bool drawStore[8]{},drawFrame=false;
    void noteStore(unsigned id,unsigned stamp,bool draw=false,unsigned code=0,unsigned kinds=0,unsigned route=0,
                   const uint64_t *cost=nullptr) {
        if (auto *d=trace.data) {
            for (unsigned i=0;i<20;i++) d->pending[id&7].field[i]=cost ? unsigned(cost[i/2]>>(32*(i&1))):0;
            d->storeRoutes[id&7]=route;d->storeKinds[id&7]=kinds;
        }
        if (code && code<=7) ++p.stores[code-1];
        if (pendingStore[id&7]) ++p.replaced;
        drawStore[id&7]=draw;
        if (draw) ++p.indexAsked;
        uint64_t ticket=(uint64_t(stamp)<<32)|id;
        __atomic_store_n(&pendingStore[id&7],ticket,__ATOMIC_RELEASE);
        add(wsStores);
    }
    bool matchStore(unsigned id,unsigned stamp) {
        if (!id) return false;
        auto &slot=pendingStore[id&7];
        uint64_t ticket=__atomic_load_n(&slot,__ATOMIC_ACQUIRE);
        if (unsigned(ticket)!=id || !__atomic_compare_exchange_n(&slot,&ticket,uint64_t(0),false,
            __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return false;
        if (stamp-unsigned(ticket>>32)<2000000u) return true;
        ++p.expired;
        return false;
    }
    unsigned demand=0, suspended=0, terminating=0, round=0, cursorFallback=0;
    // 27.3-0.0.16: this start of the GPU is on the other route (GpuDriver.h, takeRoute), and this service never opens. 2: it has
    // ended, or did not get there.
    unsigned otherRoute=0;
    // 27.3-0.0.20: on that route WindowServer hands a frame over when its commands are submitted. Waits until the GPU has written
    // the IOSurface, at most NS; false: it has not (turnip::drawn).
    bool (*drawn)(const void *surface,uint64_t ns)=nullptr;
    // 27.3-0.0.21: and there the display's frames go the way of the native route (presentNative), with a gate that copies on that route
    // (GpuTrial.h, turnipShow). None of the buffers of this service exist: what copies through them is refused, and the CPU does it.
    bool other() const {return read(otherRoute);}
    // rc17. SUSPENDED ends the GPU service; that the display's client has not
    // lit the display is a state of its own (dark()). Until rc16 they were
    // one flag. On the native route the display's client is the GPU's client
    // too (WindowServer), and the service must be up before it lights
    // anything: there the service is suspended by system sleep alone, and
    // dark() keeps what belongs to the display (its direct scanout and cursor
    // plane). Off the native route the two are always equal.
    // rc18. The display driver's power notices in one place (powered()), so
    // that a Mac can run them in the orders a boot has. POWER keeps the raw
    // values, also for the journal: 1 system power is on, 2 the client's
    // power is on, 4 system power has been on, 8 the native route, 16 the
    // family has stopped the hardware, 32 the display is not lit.
    // rc17 on the Surface: the first notice came before the driver knew it
    // was on the native route, or with system power not on yet; either way
    // the service was marked suspended at boot, and the GPU worker left.
    // On the native route only a real sleep suspends now: system power off
    // after it has been on.
    // (One word for all of it: this object has no room for more.)
    unsigned power=0;
    bool dark() const {return read(power)&32;}
    void route() {
        store(power,8|32);  // not lit until the client lights it
    }
    void powered(bool system,bool client,bool stopped=false) {
        const bool native=read(power)&8,ending=read(terminating);
        const bool lit=system && client && !stopped;
        const unsigned word=(read(power)&(4|8))|(system ? 1u|4u:0u)|(client ? 2u:0u)|(stopped ? 16u:0u)|(lit && !ending ? 0u:32u);
        store(power,word);
        const bool asleep=native ? (word&4) && !system:!lit;
        store(suspended,asleep || ending ? 1:0);
    }
    // Only the worker owns the boot gate and resets per-epoch counters.
    // Metrics for existing IOKit connections remain cumulative.
    DesktopProgress gate{};
    unsigned initial=0, nextLog=0;
    unsigned (*now)(void *)=nullptr;
    void *context=nullptr;
    bool (*run)(void *, Job, Shape)=nullptr;
    bool (*pin)(void *,const FrameSource &,const uint8_t *)=nullptr;
    bool (*unpin)(void *)=nullptr;
    unsigned *uniforms=nullptr;
    LayerSpan span{};
    // Waiting for the lease. A batch gives way between two jobs, at once to
    // the display and after a millisecond to another client.
    unsigned urgent=0,queued=0;
    void (*rest)(unsigned)=nullptr;
    bool (*place)(void *,unsigned,const FrameSource &,unsigned)=nullptr;
    bool (*lift)(void *,unsigned)=nullptr;
    // Drop the CPU's view of rows of the result, or write back all of it.
    void (*expose)(void *,unsigned left,unsigned bytes,unsigned top,unsigned rows)=nullptr;
    void (*settle)(void *)=nullptr;
    // Write back and drop rows of a caller's image before and after a store.
    // Wiring can fill new pages with zeros, in the cache, so this comes last.
    void (*tidy)(void *,uint8_t *,unsigned row,unsigned bytes,unsigned rows)=nullptr;
    // The CPU wrote to the result, and no job has written those lines back.
    bool loose=false;
    // Needs the read snooping that was measured before the service opened.
    // Lanes for the constants of a chain, and its submission.
    uint8_t *lanes=nullptr;
    bool (*chain)(void *,const Link *,unsigned)=nullptr;
    bool canChain() const {return chain && lanes && !p.chainOff && !p.error;}
    // Before the first use, and now and then, a request is drawn both ways.
    bool chainDue() const {return !p.chainChecked || !(p.batches&255);}
    bool canPlace() const {return place && lift && expose && settle && tidy && p.proven && !p.directOff && !p.error;}
    unsigned frontWS[32]{},frontApp[32]{};
    unsigned stagesWS[16]{},stagesApp[16]{};
    unsigned routeWS[32]{},routeApp[32]{};
    unsigned diagWS[32]{},diagApp[32]{};
    unsigned masksWS[16]{},masksApp[16]{};
    unsigned pathWS[32]{},pathApp[32]{};
    unsigned outWS[32]{},outApp[32]{};
    unsigned execWS[32]{},execApp[32]{};
    unsigned passWS[32]{},passApp[32]{};
    unsigned whyWS[32]{},whyApp[32]{};
    uint8_t *input=nullptr, *output=nullptr;
    Progress p{};
    static unsigned read(const unsigned &v) {return __atomic_load_n(&v,__ATOMIC_ACQUIRE);}
    static void store(unsigned &dst,unsigned v) {__atomic_store_n(&dst,v,__ATOMIC_RELEASE);}
    static void add(unsigned &v) {__atomic_fetch_add(&v,1u,__ATOMIC_RELAXED);}
    static void least(unsigned &dst,unsigned v) {
        unsigned old=read(dst);
        while (v && (!old || v<old) &&
               !__atomic_compare_exchange_n(&dst,&old,v,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {}
    }
    static void increment(unsigned &v,unsigned delta) {
        __atomic_fetch_add(&v,delta,__ATOMIC_RELAXED);
    }
    bool take(unsigned want,unsigned value) {
        return __atomic_compare_exchange_n(&state,&want,value,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    }
    bool claim() {
        if (read(closing) || read(suspended)) return false;
        if (take(Open,Leased)) return true;
        if (read(state)==Leased) add(missed);
        return false;
    }
    bool enter(unsigned limit,unsigned &line) {
        if (claim()) return true;
        if (!trace.stamp || !rest || read(state)!=Leased) return false;
        add(line);
        const unsigned begin=trace.stamp();
        bool ok=false;
        for (unsigned used=0;!ok && used<limit;used=trace.stamp()-begin) {
            const unsigned s=read(state);
            if ((s!=Leased && s!=Open) || read(closing) || read(suspended)) break;
            if (s==Open) ok=claim();
            if (!ok) rest(&line==&urgent || used<300 ? 20:1000);
        }
        __atomic_fetch_sub(&line,1u,__ATOMIC_RELAXED);
        return ok;
    }
    bool giveWay(unsigned held) const {return read(urgent) || (held>=1000 && read(queued));}
    void release() {
        span={};
        store(completed,p.count);
        store(state,p.error ? Failed:p.count+(console ? maxSpans:0)>=maxTransfers ? Closed:Open);
    }
    // Only the worker detaches. It waits for active copies before unmapping.
    bool detach() {
        store(closing,1);
        if (read(state)==Leased || (!take(Open,Closed) && read(state)!=Closed && read(state)!=Failed))
            return false;
        if (trace.data && trace.data->gate && context) {
            // No flip from here: the display engine belongs to the display's thread.
            dropNext();
            if (!trace.data->gate->drain(context) && trace.data->view.scan) (void)trace.data->gate->unscan(context);
            trace.data->view.scan=0;
        }
        harvest();
        context=nullptr;run=nullptr;chain=nullptr;lanes=nullptr;now=nullptr;pin=nullptr;unpin=nullptr;place=nullptr;lift=nullptr;expose=nullptr;settle=nullptr;tidy=nullptr;input=output=nullptr;uniforms=nullptr;
        return true;
    }
    bool rearm() {
        if (read(state)!=Closed || !read(closing) || read(suspended) ||
            context || run || input || output || p.error || !p.calibrated) return false;
        p={}; add(round);
        endReason=serviceTicks=quietTicks=0;
        store(completed,0);store(commandAck,0);store(drawAck,0);store(returned,0);
        for (auto &ticket:pendingStore) __atomic_store_n(&ticket,uint64_t(0),__ATOMIC_RELEASE);
        store(state,Cold);
        store(closing,0);
        return true;
    }
    bool execute(Job job, Shape shape) {
        if (!run || !context || !shape.valid(job) || p.count>=maxTransfers || p.error) return false;
        if (!run(context,job,shape)) return false;
        account(job,shape,job==LayerDraw && (shape.x<4 ? uniforms[26]:uniforms[1]));
        return true;
    }
    bool execute(const Link *link,unsigned n) {
        if (!canChain() || !context || !n || n>maxChain || p.count+n>maxTransfers) return false;
        for (unsigned i=0;i<n;i++)
            if ((link[i].job!=LayerDraw && link[i].job!=LayerLoad && link[i].job!=LayerFill) ||
                !link[i].shape.valid(link[i].job)) return false;
        if (!chain(context,link,n)) return false;
        for (unsigned i=0;i<n;i++) account(link[i].job,link[i].shape,link[i].textured);
        p.chained+=n;
        return true;
    }
    void account(Job job,Shape shape,bool textured) {
        if (job==Publish || job==Erase) {
            p.panelTraffic+=shape.visibleW*shape.visibleH*4;
            if (job==Publish) ++p.published;
            else ++p.erases;
        }
        if (job==Calibration) p.calibrated++;
        if (job==BufferUpload) p.uploads++;
        if (job==SystemCheck) p.probes++;
        if (job==BufferCopy) p.copies++;
        if (job==BufferFill) p.fills++;
        if (job==MetalDraw) ++p.draw;
        if (job==LayerDraw) {
            ++p.draw; ++p.layerIssued;
            p.layerBytes+=shape.bytes();
            if (shape.x&1) ++p.layerOver;
            if (shape.x>=4) ++p.programs;
            if (textured) ++p.layerTextured;
        }
        if (job==LayerLoad) ++p.loads;
        if (job==LayerStore) ++p.layerStores;
        if (job==LayerFill) ++p.fillsLayer;
        if (job==MetalClear) ++p.clear;
        if (job==MetalDraw) loose=true;
        if (job==ScanA || job==ScanB) ++p.targets;
        if (job==WindowFrame || job==ScanA || job==ScanB) {
            ++p.frames;
            p.frameBytes+=shape.bytes();
            if (shape.h!=panelHeight) ++p.partial;
        }
        if (job==CursorOver) {++p.blends;p.blendBytes+=shape.bytes();}
    }
    // Pack changed bands only for sources that cannot be directly imported.
    // Only a fixed display command targets the console. The first swap
    // after a CPU presentation or a worker restart always repaints the panel.
    static bool sameBand(const uint8_t *a,const uint8_t *b) {
        for (unsigned i=0;i<bandBytes;i+=8) {
            uint64_t x,y;
            __builtin_memcpy(&x,a+i,8);
            __builtin_memcpy(&y,b+i,8);
            if (x!=y) return false;
        }
        return true;
    }
    unsigned time() const {return now ? now(context):0;}
    // rc22. See NativeView. All of these under the lease and on the display's thread.
    bool onNative() const {return trace.data && read(trace.data->nativeDesktop) && trace.data->gate;}
    bool nativeReady() const {
        return onNative() && context && run && !p.error && console && read(dpu.enabled)==2 && dpu.base &&
            dpu.post && dpu.retire && dpu.recover && p.verifiedSource && p.verifiedWB && !trace.data->view.snoopOff && !dark();
    }
    void count(unsigned what,unsigned n=1) {if (trace.data) __atomic_add_fetch(&trace.data->native.v[what],n,__ATOMIC_RELAXED);}
    void dropNext() {
        auto &s=trace.data->view.next;
        if (s.memory) s.drop(s.memory);
        s={};
    }
    unsigned startNative(const FrameSource &s,unsigned at) {
        auto &v=trace.data->view;
        const unsigned slot=dpu.slot==1 ? 2:1,code=trace.data->gate->scan(context,s,slot);
        if (code) return code;
        v.scan=slot;v.scanAt=at;
        ++p.imports;++p.formats[s.layout-1];
        p.dirty+=panelBytes;
        account(slot==1 ? ScanA:ScanB,{panelWidth,panelHeight},false);
        return 0;
    }
    void pumpNative() {
        auto &v=trace.data->view;
        const auto *g=trace.data->gate;
        if (!g || !context || p.error) return;
        if (g->poll(context)) return;
        if (v.scan && read(v.scanned)) {
            const unsigned slot=v.scan;
            v.scan=0;
            if (g->unscan(context)) return;
            const unsigned sent=time();
            if (read(dpu.enabled) && dpu.post(dpu.board,slot)) {
                p.postUs+=time()-sent;
                p.publishUs+=time()-sent;
                dpu.slot=slot;
                trace.start=v.scanAt;trace.route=64;trace.epoch=read(round);
                // What WindowServer has drawn so far: its submissions that have ended.
                trace.shaders=read(trace.data->native.v[NativeStats::Completed]);
                if (trace.data) trace.data->active={};
                p.waiting=3;
                ++p.submitted;
                dpu.polls=0;
                v.postAt=time();
                store(dpu.phase,InFlight);
            } else {resetDisplay(12);++p.fallback;add(failed);}
        }
        if (read(dpu.phase)==InFlight) {
            // Not advanceDisplay(): that one gives up after a few looks, and
            // this one looks several times in a frame.
            const int now=read(dpu.enabled) && dpu.retire ? dpu.retire(dpu.board,false):-1;
            if (now>0) {
                if (trace.stamp) {
                    const unsigned at=trace.stamp();
                    trace.latch(at);
                    waited(Stalls::Panel,v.postAt,at);
                }
                landed(true);
                store(dpu.phase,Latched);
            } else if (now<0 || time()-v.postAt>200000) {
                store(dpu.phase,Cancelled);
                resetDisplay(12);
            }
        }
        harvest();
        if (v.next.memory && !v.scan && read(dpu.phase)!=InFlight) {
            const unsigned code=nativeReady() ? startNative(v.next,v.nextAt):1;
            if (code==4) return;
            if (code) {++p.fallback;add(failed);}
            dropNext();
        }
    }
    bool nativePending() const {
        const auto *d=trace.data;
        return d && read(d->nativeDesktop) && (d->view.scan || d->view.next.memory || read(dpu.phase)==InFlight);
    }
    // From the display's timer. Says whether to come again.
    bool turnNative() {
        if (!nativePending()) return false;
        if (read(closing) || read(suspended)) return false;
        const unsigned s=read(state);
        if (s!=Open && s!=Leased) return false;
        if (take(Open,Leased)) {pumpNative();release();}
        return nativePending();
    }
    // rc25. Before a frame is taken: its commands are in the kernel, or its
    // pixels are written (WAITING says no longer). Until rc24 the display's
    // thread slept here and did nothing else, while the submission it waited
    // for slept in NativeService.h until this thread had sent off the frame
    // before: both ran into their limits, about 0.15 s, and with the thread
    // stood the pointer. So the frame before and the pointer go on from here.
    // Upstream's XnuDisplay waits on a thread of its own.
    void orderNative(bool (*waiting)(void *),void *who) {
        auto *d=trace.data;
        if (!d || !trace.stamp) return;
        const unsigned &submits=d->native.v[NativeStats::Submits];
        const unsigned begin=trace.stamp();
        bool late=false;
        for (;;) {
            if (!read(d->view.lag) && read(submits)!=d->view.swapSeen) break;
            if (!waiting(who)) break;
            late=true;
            if (trace.stamp()-begin>100000) {count(NativeStats::Overdue);break;}
            (void)turnNative();
            idle();
            if (rest) rest(1000);
        }
        if (late) {
            count(NativeStats::LateFrames);
            waited(Stalls::Order,begin,trace.stamp(),NativeStats::OrderUs,NativeStats::OrderMost);
        }
        d->view.swapSeen=read(submits);
    }
    // Before a job that needs the GPU for itself: everything submitted has
    // ended, and a copy that was under way is posted.
    bool quietNative() {
        if (!trace.data || !trace.data->gate || !context) return true;
        dropNext();
        if (trace.data->gate->drain(context)) return false;
        if (trace.data->view.scan) pumpNative();
        return !p.error;
    }
    // Before the CPU reads a surface itself (a rotated screen, or any frame
    // the GPU did not take): what draws it has ended. The front end no longer
    // waits for that on its own, see NativeView.
    void finishNative() {
        if (!onNative() || !enter(16000,urgent)) return;
        (void)quietNative();
        release();
    }
    bool presentNative(const FrameSource *s,bool cursor) {
        if (!onNative() || !s || !s->memory || !s->hold || !s->drop || (s->layout!=1 && s->layout!=2) || !trace.stamp) return false;
        const unsigned begin=trace.stamp();
        unsigned rested=0;
        if (!enter(4000,urgent)) return false;
        auto &v=trace.data->view;
        bool ok=false;
        for (;;) {
            pumpNative();
            if (!nativeReady()) break;
            if (!v.next.memory) {
                unsigned code=4;
                if (!v.scan && read(dpu.phase)!=InFlight) code=startNative(*s,begin);
                if (code==4 && s->hold(s->memory)) {
                    v.next=*s;v.nextAt=begin;
                    count(NativeStats::Deferred);
                    code=0;
                }
                ok=!code;
                break;
            }
            // Two frames ahead of the panel already: this is the pace of the display.
            if (trace.stamp()-begin>100000) break;
            release();
            if (!rested) rested=trace.stamp();
            idle();
            if (rest) rest(1000);
            if (!enter(4000,urgent)) return false;
        }
        if (rested) waited(Stalls::Queue,rested,trace.stamp(),NativeStats::QueueUs,NativeStats::QueueMost);
        if (ok) {
            count(NativeStats::Queued);
            if (cursor) ++p.cursorFrames;
        }
        count(NativeStats::SwapUs,trace.stamp()-begin);
        release();
        return ok;
    }
    bool present(const uint8_t *src, uint64_t stride, uint8_t *back, uint8_t *gop,
                 unsigned width,unsigned height,unsigned row,bool previous,bool cursor=false,
                 const FrameSource *source=nullptr) {
        if (other()) return false;
        if (!src || !back || !gop || width!=panelWidth || height!=panelHeight ||
            stride<packedRow || stride>65536 || row!=packedRow) {
            add(badSurface);
            return false;
        }
        if (!enter(4000,urgent)) {
            unsigned s=read(state);
            if (s==Leased || s==Open) add(contention);
            else {add(inactive);add(demand);}
            return false;
        }
        const unsigned begin=time();
        if (!quietNative()) {++p.fallback;add(failed);release();return false;}
        if (read(dpu.phase)==InFlight) {
            const int done=advanceDisplay(true);
            if (done<0) {
                harvest();resetDisplay(12);++p.fallback;add(failed);release();return false;
            }
            p.waitUs+=time()-begin;
        }
        harvest();
        const unsigned started=time();
        const bool metal=matchStore(surfaceID,started);
        // Validate the first direct read against the real, still pinned
        // IOSurface. This also works when the DPU path is unavailable.
        drawFrame=metal && source && source->layout>=1 && source->layout<=2;
        const bool mapped=console && stride==packedRow && source && pin && unpin &&
            pin(context,*source,src);
        if (p.error) {release();return false;}
        const unsigned layout=mapped ? source->layout:0;
        const bool known=layout>=1 && layout<=3;
        if (!mapped) ++p.noMap;
        else if (!metal) ++p.noTicket;
        if (known) ++p.formats[layout-1];
        // The plug-in sees texture views, which need not use the same
        // format as the pinned backing. Only the trusted swap can promote
        // a plain store to a draw, never a surface ID on its own.
        const bool hinted=metal && drawStore[surfaceID&7];
        drawFrame=known && metal;
        if (drawFrame) {
            ++p.matchedLayout;
            const unsigned kinds=trace.data ? trace.data->storeKinds[surfaceID&7]:0;
            if (kinds&3) ++p.renderStores;
            if (kinds&2) ++p.indexStores;
            if (kinds&4) ++p.sixStores;
            if (!hinted) {++p.reclassified;++p.indexAsked;}
        }
        if (mapped) ++p.imports;
        else if (source) ++p.stageFallback;
        const bool fast=read(dpu.enabled)==2 && dpu.base && dpu.flip &&
            (!mapped || (p.verifiedSource && dpu.recover && (!drawFrame || p.indexChecked) &&
                // rc22: the second frame of the native route proves the read through the caches, in the private copy.
                (!onNative() || !p.proven || layout>2 || p.verifiedWB || trace.data->view.snoopOff)));
        const bool diff=!mapped && !fast && previous && p.frames;
        unsigned char rows[panelHeight/bandRows];
        // X1EGopDisplay::software scanout (upstream eaa3489): read each
        // WC row once with memcpy. Never run a scalar diff on mapped I/O.
        if (!mapped) {
            if (stride==packedRow) memcpy(input,src,panelBytes);
            else for (unsigned y=0;y<panelHeight;y++)
                memcpy(input+y*packedRow,src+y*stride,packedRow);
        }
        const unsigned fetched=time();
        p.readUs+=fetched-started;
        if (fast) {
            const unsigned slot=dpu.slot==1 ? 2:1;
            bool ok=execute(slot==1 ? ScanA:ScanB,{width,height});
            if (mapped && ok) ok=unpin(context);
            const unsigned sent=time();
            if (ok) {
                // No second blit to the GOP. The retained shadow is only
                // used if we have to leave the scanout/cursor path.
                const bool async=dpu.post && dpu.retire;
                ok=async ? dpu.post(dpu.board,slot):dpu.flip(dpu.board,slot);
                if (async) p.postUs+=time()-sent;
                else p.latchUs+=time()-sent;
                p.dirty+=panelBytes;
                if (ok) {
                    dpu.slot=slot;
                    if (metal) ++p.wsMatch;
                    trace.start=begin;
                    // Routes are front-end hints for the matched final store
                    // only. Never turn these into a verified shader receipt.
                    trace.route=(metal ? 32u|(trace.data ? trace.data->storeRoutes[surfaceID&7]:0u):0u)|(mapped ? 64u:0u);
                    if (trace.data) for (unsigned i=0;i<20;i++)
                        trace.data->active.field[i]=metal ? trace.data->pending[surfaceID&7].field[i]:0;
                    trace.shaders=onNative() ? read(trace.data->native.v[NativeStats::Completed]):p.layerWS;
                    trace.epoch=read(round);
                    if (!async && trace.stamp) trace.latch(time());
                    if (async) {
                        p.waiting=1u|(mapped ? 2u:0u)|(mapped && metal ? 4u:0u)|(drawFrame ? 8u:0u);
                        ++p.submitted;
                        dpu.polls=0;
                        store(dpu.phase,InFlight);
                    } else {
                        if (mapped && metal) ++p.wsDirect;
                        if (drawFrame) ++p.indexFlips;
                        if (mapped) ++p.direct;
                        ++p.flips;
                    }
                    if (!mapped) memcpy(back,input,panelBytes);
                    if (cursor) ++p.cursorFrames;
                }
            }
            if (!ok) {resetDisplay(12);++p.fallback;add(failed);}
            if (!ok && mapped && !p.error) (void)unpin(context);
            p.stageUs+=fetched-started;
            const unsigned end=time();
            p.publishUs+=end-sent;
            p.wallUs+=end-begin;
            if (end-begin>p.wallPeak) p.wallPeak=end-begin;
            release();
            return ok;
        }
        unsigned used=0;
        for (unsigned k=0;k<panelHeight/bandRows;k++) {
            if (diff && sameBand(back+k*bandBytes,input+k*bandBytes)) continue;
            rows[used++]=static_cast<unsigned char>(k);
        }
        const unsigned compared=time();
        p.diffUs+=compared-fetched;
        // Pack disjoint spans into one private transfer. Bound the number
        // of panel commands even for adversarial alternating damage.
        unsigned spans=used ? 1:0;
        for (unsigned k=1;k<used;k++) if (rows[k]!=rows[k-1]+1) ++spans;
        if (console && spans>maxSpans) {
            used=rows[used-1]-rows[0]+1;
            for (unsigned k=1;k<used;k++) rows[k]=static_cast<unsigned char>(rows[0]+k);
        }
        for (unsigned k=0;k<used;k++) {
            // rows is monotone, so each copy is disjoint and never
            // overwrites the source of a later band.
            if (rows[k]!=k) memcpy(input+k*bandBytes,input+rows[k]*bandBytes,bandBytes);
        }
        const unsigned packed=time();
        p.packUs+=packed-compared;
        p.stageUs+=packed-started;
        bool ok=true;
        if (!used) ++p.unchanged;
        else if ((ok=execute(WindowFrame,{width,used*bandRows}) && (!mapped || unpin(context)))) {
            if (cursor) ++p.cursorFrames;
            const unsigned publish=time();
            if (console) {
                for (unsigned k=0;k<used && ok;) {
                    unsigned first=k++;
                    while (k<used && rows[k]==rows[k-1]+1) ++k;
                    unsigned top=rows[first]*bandRows, lines=(k-first)*bandRows;
                    unsigned offset=first*bandBytes;
                    ok=execute(Publish,{panelWidth,lines,0,top,panelWidth,lines,offset});
                    if (ok) {
                        memcpy(back+top*packedRow,output+offset,lines*packedRow);
                        p.dirty+=lines*packedRow;
                    } else {++p.fallback;add(failed);}
                }
            }
            constexpr unsigned block=256;
            static_assert(bandBytes%block==0);
            for (unsigned k=0;!console && k<used;k++) {
                const unsigned base=rows[k]*bandBytes;
                auto *data=output+k*bandBytes;
                unsigned end=0;
                while (end<bandBytes) {
                    if (diff && !memcmp(back+base+end,data+end,block)) {
                        end+=block;
                        continue;
                    }
                    unsigned start=end;
                    do {end+=block;}
                    while (end<bandBytes && (!diff || memcmp(back+base+end,data+end,block)));
                    memcpy(back+base+start,data+start,end-start);
                    memcpy(gop+base+start,data+start,end-start);
                    p.dirty+=end-start;
                }
            }
            if (ok && dpu.slot && dpu.flip) {
                ok=dpu.flip(dpu.board,0);
                if (ok) dpu.slot=0;
                else resetDisplay(12);
            }
            if (ok && metal) ++p.wsMatch;
            p.publishUs+=time()-publish;
        } else {
            ++p.fallback;add(failed);
            // A refused comparison is no fault of the GPU's: the surface goes back.
            if (mapped && !p.error) (void)unpin(context);
        }
        unsigned elapsed=time()-begin;
        if (mapped && p.imports==1) p.firstUs=elapsed;
        p.wallUs+=elapsed;
        if (elapsed>p.wallPeak) p.wallPeak=elapsed;
        release();
        return ok;
    }

    // Erase only the clipped previous pointer, using the pristine desktop.
    // The panel is never a texture source or a CPU readback target.
    template<class Scan> bool erase(const Scan &s) {
        if (other() || !console || !s.cursorVisible || s.turns || s.width!=panelWidth ||
            s.height!=panelHeight || s.row!=packedRow) return false;
        CursorLayer::Bounds b{};
        unsigned reason=CursorLayer::bounds(s,b);
        if (reason==CursorLayer::Outside || reason==CursorLayer::Empty) return true;
        if ((reason && reason!=CursorLayer::TooLarge) || !claim()) return false;
        unsigned side=64;
        while (side<b.w || side<b.h) side*=2;
        unsigned x=unsigned(int64_t(s.x)+b.x), y=unsigned(int64_t(s.y)+b.y);
        memset(input,0,side*side*4);
        for (unsigned j=0;j<b.h;j++)
            memcpy(input+j*side*4,s.desktop+(y+j)*packedRow+x*4,b.w*4);
        bool ok=execute(Erase,{side,side,x,y,b.w,b.h});
        release();
        return ok;
    }

    // Composite the real premultiplied pointer. Do not advertise a new
    // hardware plane or burn its pixels into the clean desktop shadow.
    template<class Scan> bool compose(const Scan &s) {
        if (other()) return false;
        if (console && (s.width!=panelWidth || s.height!=panelHeight || s.row!=packedRow)) return false;
        CursorLayer::Bounds clip{};
        unsigned rejected=CursorLayer::bounds(s,clip);
        if (rejected==CursorLayer::Empty || rejected==CursorLayer::Outside) return true;
        if ((rejected && rejected!=CursorLayer::TooLarge) || !claim()) {
            if (read(state)==Closed) add(demand);
            add(cursorFallback);
            return false;
        }
        unsigned side=64;
        while (side<clip.w || side<clip.h) side*=2;
        const unsigned x=unsigned(int64_t(s.x)+clip.x),y=unsigned(int64_t(s.y)+clip.y);
        auto *fg=reinterpret_cast<unsigned *>(input);
        auto *bg=reinterpret_cast<unsigned *>(output);
        for (unsigned j=0;j<side;j++) {
            unsigned k=j*side;
            unsigned n=j<clip.h ? clip.w:0;
            if (n) {
                memcpy(fg+k,s.cursor+((clip.y+j)*s.cw+clip.x)*4,n*4);
                memcpy(bg+k,s.desktop+((y+j)*s.width+x)*4,n*4);
                for (unsigned i=0;i<n;i++) {
                    if (!(fg[k+i]>>24)) fg[k+i]=0;
                    bg[k+i]|=0xff000000;
                }
            }
            for (unsigned i=n;i<side;i++) {fg[k+i]=0;bg[k+i]=0xff000000;}
        }
        bool ok=execute(CursorOver,{side,side});
        if (ok && console) ok=execute(Publish,{side,side,x,y,clip.w,clip.h});
        else if (ok) {
            for (unsigned j=0;j<clip.h;j++)
                memcpy(s.output+(y+j)*s.row+x*4,bg+j*side,clip.w*4);
        }
        if (!ok) add(cursorFallback);
        release();
        return ok;
    }
};
// Until rc28 it was a part of SurfaceDisplay, which may not exceed 16 KiB. Now it
// has an allocation of its own. Statistics still go to PresentationLog::Data.
static_assert(sizeof(Broker)<=4096);
} // namespace m7
