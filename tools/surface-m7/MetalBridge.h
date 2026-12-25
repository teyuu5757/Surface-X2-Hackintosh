// SPDX-License-Identifier: MIT
// Single-owner kernel broker. No mappings or command buffers cross the
// boundary. A contending caller uses the pre-existing CPU path immediately.
#pragma once
#include <stdint.h>
#include <string.h>
#include "CursorLayer.h"

namespace m7 {
constexpr unsigned panelWidth=2880, panelHeight=1920, packedRow=4*panelWidth;
constexpr unsigned panelBytes=packedRow*panelHeight;
constexpr unsigned bandRows=16,bandBytes=bandRows*packedRow;
static_assert(panelHeight%bandRows==0 && panelHeight/bandRows<256 && bandBytes%4096==0);
constexpr unsigned maxSpans=8;
constexpr unsigned maxTransfers=60000; // Unique cookie suffix, bounded warm session.
static_assert(maxTransfers<65536);
enum Job : unsigned { Calibration=1, BufferUpload, SystemCheck, WindowFrame, CursorOver, BufferCopy, BufferFill, Publish, Erase, ScanA, ScanB, MetalDraw, MetalClear, LayerDraw };
struct Shape {
    unsigned w,h;
    // Destination and visible extent for a kernel-generated panel blit.
    unsigned x=0,y=0,visibleW=0,visibleH=0,sourceOffset=0;
    unsigned bytes() const {return w*h*4;}
    unsigned layerSourceBytes() const {return visibleW*visibleH*4*(1+y);}
    bool valid(Job j) const {
        // Selector 21 counts rows in units of 11520 bytes. Slots 2/3
        // consume two units per RGBA16F row. Never admit half a row.
        if (j==LayerDraw) return w==panelWidth && h && h<=panelHeight && x<=3 && y<=1 &&
            (x<2 || !(h&1)) &&
            visibleW && visibleW<=4096 && visibleH && visibleH<=4096 &&
            layerSourceBytes()<=panelBytes && !sourceOffset;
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
inline bool layerData(const unsigned *u,Shape s) {
    if (!u || !s.valid(LayerDraw)) return false;
    for (unsigned i=0;i<116;i++) if ((u[i]&0x7fffffff)>0x4b800000u) return false;
    if (u[20]>=u[22] || u[21]>=u[23] || u[22]>layerFloat(s.w) || u[23]>layerFloat(s.x<2 ? s.h:s.h/2) ||
        u[24]!=layerFloat(s.visibleW) || u[25]!=layerFloat(s.visibleH)) return false;
    // The source stride flag must agree with the number of bytes copied.
    if ((u[27]==layerFloat(2))!=bool(s.y) || (s.y && !u[26])) return false;
    for (unsigned i=26;i<=31;i++) if (u[i] && u[i]!=layerFloat(1) && u[i]!=layerFloat(2)) return false;
    return true;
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
    unsigned layerIssued=0,layerWS=0,layerApp=0,layerTextured=0,layerOver=0,layerTime=0,halfWS=0,halfApp=0;
    uint64_t layerBytes=0;
    unsigned wsMatch=0,wsDirect=0,wsClear=0,wsDraw=0;
    unsigned imports=0,verifiedSource=0,direct=0,stageFallback=0,pinReject=0;
    unsigned pinUs=0,unpinUs=0,verifyUs=0,unmaps=0;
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
struct Broker {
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
        store(dpu.phase,done>0 ? Latched:Cancelled);
        return done>0 ? 1:-1;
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
    }
    enum : unsigned { Cold, Open, Leased, Failed, Closed };
    uint64_t console=0; // Set once before the worker starts.
    unsigned state=Cold, clients=0, ws=0, returned=0, missed=0, completed=0, cpuFrames=0, closing=0;
    // Opening the kernel client precedes the IOKit policy decision. Count a
    // handshake only when a valid status RPC reaches the client afterwards.
    unsigned handshakes=0, wsHello=0, polls=0, livePolls=0, closeCount=0;
    unsigned received=0, delivered=0, wsDelivered=0, errors=0, lastRC=0;
    unsigned rotated=0, badSurface=0, inactive=0, contention=0, failed=0;
    unsigned commandAck=0;
    unsigned legacyRender=0,legacyCompute=0,legacyBlit=0;
    unsigned wsStats[10]{},wsStores=0,wsDetail[10]{};
    // Like X1EGopDisplay's pending surface, match only the ID from the
    // actual swap. Tickets convey no authority to map or modify a surface.
    unsigned surfaceID=0;
    uint64_t pendingStore[8]{};
    // Guarded by the same lease as the actual swap and its one-shot ticket.
    bool drawStore[8]{},drawFrame=false;
    unsigned storeKinds[8]{};
    void noteStore(unsigned id,unsigned stamp,bool draw=false,unsigned code=0,unsigned kinds=0) {
        storeKinds[id&7]=kinds;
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
    unsigned frontWS[32]{},frontApp[32]{};
    unsigned stagesWS[16]{},stagesApp[16]{};
    unsigned routeWS[32]{},routeApp[32]{};
    uint8_t *input=nullptr, *output=nullptr;
    Progress p{};
    static unsigned read(const unsigned &v) {return __atomic_load_n(&v,__ATOMIC_ACQUIRE);}
    static void store(unsigned &dst,unsigned v) {__atomic_store_n(&dst,v,__ATOMIC_RELEASE);}
    static void add(unsigned &v) {__atomic_fetch_add(&v,1u,__ATOMIC_RELAXED);}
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
    void release() {
        store(completed,p.count);
        store(state,p.error ? Failed:p.count+(console ? maxSpans:0)>=maxTransfers ? Closed:Open);
    }
    // Only the worker detaches. It waits for active copies before unmapping.
    bool detach() {
        store(closing,1);
        if (read(state)==Leased || (!take(Open,Closed) && read(state)!=Closed && read(state)!=Failed))
            return false;
        harvest();
        context=nullptr;run=nullptr;now=nullptr;pin=nullptr;unpin=nullptr;input=output=nullptr;uniforms=nullptr;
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
            if (uniforms[26]) ++p.layerTextured;
        }
        if (job==MetalClear) ++p.clear;
        if (job==ScanA || job==ScanB) ++p.targets;
        if (job==WindowFrame || job==ScanA || job==ScanB) {
            ++p.frames;
            p.frameBytes+=shape.bytes();
            if (shape.h!=panelHeight) ++p.partial;
        }
        if (job==CursorOver) {++p.blends;p.blendBytes+=shape.bytes();}
        return true;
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
    bool present(const uint8_t *src, uint64_t stride, uint8_t *back, uint8_t *gop,
                 unsigned width,unsigned height,unsigned row,bool previous,bool cursor=false,
                 const FrameSource *source=nullptr) {
        if (!src || !back || !gop || width!=panelWidth || height!=panelHeight ||
            stride<packedRow || stride>65536 || row!=packedRow) {
            add(badSurface);
            return false;
        }
        if (!claim()) {
            unsigned s=read(state);
            if (s==Leased || s==Open) add(contention);
            else {add(inactive);add(demand);}
            return false;
        }
        const unsigned begin=time();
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
            const unsigned kinds=storeKinds[surfaceID&7];
            if (kinds&3) ++p.renderStores;
            if (kinds&2) ++p.indexStores;
            if (kinds&4) ++p.sixStores;
            if (!hinted) {++p.reclassified;++p.indexAsked;}
        }
        if (mapped) ++p.imports;
        else if (source) ++p.stageFallback;
        const bool fast=read(dpu.enabled)==2 && dpu.base && dpu.flip &&
            (!mapped || (p.verifiedSource && dpu.recover && (!drawFrame || p.indexChecked)));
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
        } else {++p.fallback;add(failed);}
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
        if (!console || !s.cursorVisible || s.turns || s.width!=panelWidth ||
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
} // namespace m7
