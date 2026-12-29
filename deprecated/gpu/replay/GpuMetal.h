// SPDX-License-Identifier: MIT
// Single prevalidated SnapMetal render pass. See metal_host.py and
// metal_validate.c. No address, code, or command originates in a guest app.
#pragma once
#include "GpuMemory.h"

namespace m7 {
constexpr unsigned snapIB=metalBase+4*page, snapVS=snapIB+2*page, snapFS=snapVS+page;
constexpr unsigned ibWords=1080, snapRingWords=35, vsWords=192, fsWords=64;
constexpr unsigned snapWords=ibWords+snapRingWords+vsWords+fsWords;
constexpr unsigned triangleWords=snapRingWords+12;
constexpr unsigned face=0xffff4020, clearBG=0xff4080bf;
static_assert(metalBase==0x10028000 && snapIB==0x1002c000 && snapFS+page==ring);
static_assert(target==0x1003d000 && stamp==0x1003b040 && rbStamp==0x1003b0c0);
static_assert(ibWords*4<2*page && vsWords*4<page && fsWords*4<page);
static_assert(277+(5+maxLayers)*maxPacketWords+triangleWords<(shadow-ring)/4);
static_assert(sizeof(snapTriangle)==snapWords*4);

// Evaluate edges at pixel centres independently of either shader. The
// triangle covers exactly 1152 centres, with no samples on an edge.
inline unsigned trianglePixel(unsigned k) {
    const int x=int(k%64)*2-63, y=int(k/64)*2-15;
    return y>0 && y<96 && 2*(x<0 ? -x:x)<y ? face:clearBG;
}
inline unsigned metalWord(unsigned i) {
    if (i<4*page/4) return 0; // empty bindless tables and border colours
    i-=4*page/4;
    if (i<ibWords) return snapTriangle[i];
    if (i<2*page/4) return 0;
    i-=2*page/4;
    if (i<vsWords) return snapTriangle[ibWords+snapRingWords+i];
    if (i<page/4) return 0;
    i-=page/4;
    return i<fsWords ? snapTriangle[ibWords+snapRingWords+vsWords+i]:0;
}
constexpr unsigned metalWords=(ring-metalBase)/4;
inline unsigned checkMetal(const unsigned *data) {
    unsigned changed=0;
    for (unsigned i=0;i<metalWords;i++) changed+=data[i]!=metalWord(i);
    return changed;
}
// Generated from SnapMetal's indexed path. The IB is followed by an
// aligned private data table and a separate fence template. Never import
// commands, indices, program addresses or code from WindowServer.
constexpr unsigned winIB=1084, winBlock=1184, winRecord=winBlock+snapRingWords;
static_assert(sizeof(snapWindow)==(3*winRecord+192+128)*4);
inline unsigned windowWord(unsigned n,unsigned i) {
    const unsigned offset=i*4;
    if (offset>=0x4000 && offset<0x4000+4*winBlock)
        return snapWindow[n*winRecord+i-4096];
    if (offset>=0x6000 && offset<0x6300) return snapWindow[3*winRecord+i-0x1800];
    if (offset>=0x7000 && offset<0x7200) return snapWindow[3*winRecord+192+i-0x1c00];
    if (offset==0x7800) return 0x10000;
    if (offset==0x7804) return 2;
    return 0;
}
inline bool intactWindow(const unsigned *data,unsigned n) {
    if (!data || n>=3) return false;
    for (unsigned i=0;i<windowStride/4;i++) if (data[i]!=windowWord(n,i)) return false;
    return true;
}
// SnapMetal + air2ir3 X2-85 layer program. Only constants, gathered
// vertices and texels vary. Both IBs use the private result, never a panel.
constexpr unsigned layerIB=994, layerBlock=1200, layerRecord=layerBlock+snapRingWords;
static_assert(6656+1216<=windowStride/4, "Gen8 fragment code must fit the private slot");
static_assert(sizeof(snapLayer)==(4*layerRecord+192+1216)*4);
// Slots 4..7 run Program.metal with the same IB layout and resources, and
// keep the longer fragment code behind the vertex code.
constexpr unsigned programIB=996, programVS=128, programFS=2944, layerSlots=8;
static_assert(8192+programFS<=programStride/4);
static_assert(sizeof(snapProgram)==(4*layerRecord+programVS+programFS)*4);
constexpr unsigned layerSlot(unsigned n) {
    return n<4 ? layerVA+n*windowStride:programVA+(n-4)*programStride;
}
constexpr unsigned layerStride(unsigned n) {return n<4 ? windowStride:programStride;}
inline unsigned layerWord(unsigned n,unsigned i) {
    if (n>=4) {
        if (i>=4096 && i<4096+layerBlock) return snapProgram[(n-4)*layerRecord+i-4096];
        if (i>=6144 && i<6144+programVS) return snapProgram[4*layerRecord+i-6144];
        if (i>=8192 && i<8192+programFS) return snapProgram[4*layerRecord+programVS+i-8192];
        return 0;
    }
    if (i>=4096 && i<4096+layerBlock) return snapLayer[n*layerRecord+i-4096];
    if (i>=6144 && i<6144+192) return snapLayer[4*layerRecord+i-6144];
    if (i>=6656 && i<6656+1216) return snapLayer[4*layerRecord+192+i-6656];
    return 0;
}
inline bool intactLayer(const unsigned *data,unsigned n) {
    if (!data || n>=layerSlots) return false;
    for (unsigned i=0;i<layerStride(n)/4;i++) if (data[i]!=layerWord(n,i)) return false;
    return true;
}
// The words of a layer block that name the block itself, its constants or its
// source. Everything else is the same for a copy at another address: found by
// comparing the four pinned blocks of each package, and checked here again.
constexpr unsigned laneAddress(unsigned lane) {return laneVA+lane*laneStride;}
inline bool buildLane(unsigned *to,unsigned lane,unsigned slot,unsigned source) {
    if (!to || lane>=maxChain || slot>=layerSlots || !source || (source&(page-1))) return false;
    const auto *r=slot<4 ? snapLayer+slot*layerRecord:snapProgram+(slot-4)*layerRecord;
    const unsigned self=slot<4 ? 700:702,own=layerSlot(slot)+0x4000,at=laneAddress(lane);
    if (r[self]!=own+1008*4 || r[self+6]!=own+1104*4 || r[1008]!=uniformVA || r[1104]!=uniformVA ||
        r[1106]!=sourceVA) return false;
    memcpy(to,r,layerBlock*4);
    to[self]=at+1008*4;to[self+6]=at+1104*4;
    to[1008]=to[1104]=at+2*page;
    to[1106]=source;
    return true;
}
static_assert(layerBlock*4<=2*page);
inline unsigned metalCommands(BlitStream &s,unsigned token,unsigned window=0,unsigned layer=0,unsigned at=0) {
    if (window>3 || layer>layerSlots || (layer && window) || (at && !layer)) return 0;
    const auto *r=window ? snapWindow+(window-1)*winRecord+winBlock:snapTriangle+ibWords;
    unsigned ib=window ? windowVA+(window-1)*windowStride+0x4000:snapIB;
    unsigned words=window ? winIB:ibWords;
    if (layer) {
        r=(layer<=4 ? snapLayer+(layer-1)*layerRecord:snapProgram+(layer-5)*layerRecord)+layerBlock;
        ib=layerSlot(layer-1)+0x4000;
        words=layer<=4 ? layerIB:programIB;
    }
    if (!token || s.size<triangleWords || r[4]!=packet(0x3f,3) || r[5]!=ib ||
        r[6] || r[7]!=words || r[18]!=rbStamp || r[25]!=rbStamp || r[30]!=stamp) return 0;
    s.point(progress,1);
    // Upstream BR/BV ring template. BV publishes first, BR waits for
    // that timestamp and publishes its own. Only these three slots vary.
    for (unsigned i=0;i<snapRingWords;i++) {
        bool marker=i==20 || i==27 || i==32;
        if (marker!=(r[i]==0x5ab11ead)) return 0;
        s.word(marker ? token:i==5 && at ? at:r[i]);
    }
    s.word(packet(0x17,1));s.word(0x80000001); // synchronize and return to BR
    s.point(progress,3);
    s.word(packet(0x12,0));s.word(packet(0x26,0));
    return s.n==triangleWords ? s.n:0;
}
} // namespace m7
