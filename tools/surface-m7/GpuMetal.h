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
inline unsigned layerWord(unsigned n,unsigned i) {
    if (i>=4096 && i<4096+layerBlock) return snapLayer[n*layerRecord+i-4096];
    if (i>=6144 && i<6144+192) return snapLayer[4*layerRecord+i-6144];
    if (i>=6656 && i<6656+1216) return snapLayer[4*layerRecord+192+i-6656];
    return 0;
}
inline bool intactLayer(const unsigned *data,unsigned n) {
    if (!data || n>3) return false;
    for (unsigned i=0;i<windowStride/4;i++) if (data[i]!=layerWord(n,i)) return false;
    return true;
}
inline unsigned metalCommands(BlitStream &s,unsigned token,unsigned window=0,unsigned layer=0) {
    if (window>3 || layer>4 || (layer && window)) return 0;
    const auto *r=window ? snapWindow+(window-1)*winRecord+winBlock:snapTriangle+ibWords;
    unsigned ib=window ? windowVA+(window-1)*windowStride+0x4000:snapIB;
    unsigned words=window ? winIB:ibWords;
    if (layer) {
        r=snapLayer+(layer-1)*layerRecord+layerBlock;
        ib=layerVA+(layer-1)*windowStride+0x4000;
        words=layerIB;
    }
    if (!token || s.size<triangleWords || r[4]!=packet(0x3f,3) || r[5]!=ib ||
        r[6] || r[7]!=words || r[18]!=rbStamp || r[25]!=rbStamp || r[30]!=stamp) return 0;
    s.point(progress,1);
    // Upstream BR/BV ring template. BV publishes first, BR waits for
    // that timestamp and publishes its own. Only these three slots vary.
    for (unsigned i=0;i<snapRingWords;i++) {
        bool marker=i==20 || i==27 || i==32;
        if (marker!=(r[i]==0x5ab11ead)) return 0;
        s.word(marker ? token:r[i]);
    }
    s.word(packet(0x17,1));s.word(0x80000001); // synchronize and return to BR
    s.point(progress,3);
    s.word(packet(0x12,0));s.word(packet(0x26,0));
    return s.n==triangleWords ? s.n:0;
}
} // namespace m7
