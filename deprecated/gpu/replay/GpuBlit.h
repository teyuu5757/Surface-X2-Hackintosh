// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Fixed Adreno X2-85 linear render passes. See docs/en/surface-m7.md for
// Gen8 register layouts and the native-metal blit completion protocol.
#pragma once
#include "GpuProtocol.h"
#include "../display/CursorLayer.h"
#include "MetalBridge.h"

namespace m7 {
enum RasterPass : unsigned { Rectangles=1, TextureCopy, AlphaOver, DesktopLayer, Swatches, RecoveryCopy, MetalTriangle, LiveBlend, LiveFill, PresentPanel, RestorePanel, RenderA, RenderB,
    LoadLayer, StoreLayer, FillLayer };
enum RasterFailure : unsigned { RasterOK, BadInput, BadStream, BadSubmit, FenceTimeout,
    ActiveEngine, DamagedGuard, WrongPixels, ChangedState, LostJournal, ChangedSource };
constexpr unsigned tileBytes=tileCount*4, guard0=fence+page, target=guard0+page;
constexpr unsigned guard1=target+tileBytes, texture=guard1+page, guard2=texture+tileBytes;
constexpr unsigned rasterEnd=guard2+page, stamp=fence+64, progress=fence+128, rbStamp=fence+192;
static_assert(guard0==0x1003c000 && rasterEnd==0x10047000 && tileSide==64);
// Private input and output, each with unmapped neighbours. Each transfer
// has a fixed kernel-selected layout. There is no user packet submission.
constexpr unsigned sourceVA=0x11000000, resultVA=0x12800000, panelVA=0x14000000;
// A private, read-only 21.1 MiB window, populated for one swap at a time.
constexpr unsigned importVA=0x19000000;
// Its writable counterpart for the one image a layer request may store.
constexpr unsigned exportVA=0x1b000000;
// More of the first kind, so that one submission can read several images.
constexpr unsigned extraVA=0x1d000000, extraStep=0x1800000;
constexpr unsigned windowBase(unsigned window) {
    return window==ImportWindow ? importVA:window==ExportWindow ? exportVA:
        window>ImageWindow && window<LayerWindows ? extraVA+(window-ImageWindow-1)*extraStep:0;
}
static_assert(exportVA+panelBytes+page<extraVA && panelBytes+page<extraStep &&
              extraVA+(LayerWindows-ImageWindow-1)*extraStep<=0x40000000);
constexpr unsigned flipVA=0x15800000, flipStep=0x1800000;
static_assert(resultVA+panelBytes+page<panelVA && panelVA+panelBytes+page<flipVA &&
              panelBytes+page<flipStep && flipVA+flipStep+panelBytes+page<importVA);
static_assert(sourceVA+panelBytes+page<resultVA && panelBytes%page==0);
static_assert(importVA+panelBytes+page<exportVA && exportVA+panelBytes+page<0x40000000);
constexpr unsigned maxLayers=48, maxPacketWords=148;
static_assert(277+(5+maxLayers)*maxPacketWords<(shadow-ring)/4);

// Six CCUs, three active slices. Reserve the Gen8.2 position/attribute
// buffers at the top of GMEM. Color and depth offsets are in 4 KiB units.
constexpr unsigned gmemBytes=3*5376*1024;
constexpr unsigned colorBase=gmemBytes-6*(32+128+64+128)*1024;
constexpr unsigned depthBase=colorBase-6*192*1024;
constexpr unsigned cacheControl=(3u<<30)|((depthBase/page)<<16)|(colorBase/page);
constexpr unsigned gmemLimit=(gmemBytes/page)<<16;
static_assert(colorBase%page==0 && depthBase%page==0 && depthBase<colorBase);
static_assert(colorBase+6*128*1024<=gmemBytes && gmemLimit==0x0fc00000);

struct Box {unsigned x,y,right,bottom,rgba;};
constexpr Box scene[]={{0,0,63,63,0xff1b2345},{5,7,45,49,0xffe09518},
                       {22,25,57,54,0xff53c6f2},{28,12,34,51,0xff497acd}};
// A separate, non-image source for the textured rectangle path. Only
// four texels carry color. The GPU must scale, position and overlap them.
inline unsigned swatch(unsigned k) {return k<4 ? scene[k].rgba:~signature;}
inline unsigned pattern(unsigned k) {
    unsigned x=k%tileSide,y=k/tileSide,v=0;
    for (auto b:scene) if (x>=b.x && x<=b.right && y>=b.y && y<=b.bottom) v=b.rgba;
    return v;
}
// A deliberately different *source* texel for the last private copy.
// The GPU destination starts poisoned and the normal comparator is unchanged.
constexpr unsigned recoveryColor=0xff13c8b2;
inline unsigned recoveryInput(unsigned k) {return k ? pattern(k):recoveryColor;}
inline unsigned alphaPattern(unsigned k) {
    unsigned a=((k^(k/64))&3)*85;
    return (a<<24)|((a/5)<<16)|((a/17)<<8)|a;
}
inline unsigned type4(unsigned off,unsigned n) {
    return 0x40000000u|(odd(off)<<27)|(off<<8)|(odd(n)<<7)|n;
}
struct BlitStream {
    unsigned *dst, size;
    unsigned n=0;
    void word(unsigned v) {
        if (n<size) dst[n]=v;
        ++n;
    }
    void reg(unsigned off,unsigned v) {word(type4(off,1));word(v);}
    void event(unsigned v) {word(packet(0x46,1));word(v);}
    void signal(unsigned eventId,unsigned where,unsigned value) {
        word(packet(0x46,4));word((1u<<27)|eventId);
        word(where);word(0);word(value);
    }
    void point(unsigned where,unsigned value) {
        word(packet(0x3d,3));word(where);word(0);word(value);
    }
    void draw(const Box &b,bool solid) {
        word(type4(0x8505,2));
        word((b.y<<16)|b.x); word((b.bottom<<16)|b.right);
        if (solid) {
            word(type4(0x8c2c,4));
            for (unsigned j=0;j<4;j++) word((b.rgba>>(j*8))&255);
        }
        word(packet(0x26,0));
        word(packet(0x2c,1));word(3); // CP_BLIT, BLIT_OP_SCALE
    }
    unsigned build(unsigned pass,unsigned token,Shape shape={tileSide,tileSide},unsigned color=0,bool imported=false,unsigned from=importVA) {
        const bool panel=pass==PresentPanel || pass==RestorePanel;
        const bool scan=pass==RenderA || pass==RenderB;
        if (imported && ((!scan && pass!=TextureCopy) || shape.w!=panelWidth ||
                         shape.h!=panelHeight || !shape.valid(WindowFrame))) return 0;
        const bool move=pass>=LoadLayer && pass<=FillLayer;
        const bool frame=scan || panel || move || pass==LiveBlend || pass==LiveFill || (pass==TextureCopy && shape.w!=tileSide);
        if (scan ? !shape.valid(ScanA):move ? !shape.valid(pass==LoadLayer ? LayerLoad:pass==StoreLayer ? LayerStore:LayerFill):panel ? !shape.valid(pass==PresentPanel ? Publish:Erase):
            pass==LiveFill ? !shape.valid(BufferFill):
            pass==LiveBlend ? !shape.valid(CursorOver):
            frame ? !(shape.valid(WindowFrame)||shape.valid(BufferUpload)):
            (shape.w!=tileSide || shape.h!=tileSide)) return 0;
        const unsigned width=shape.w, height=shape.h;
        // One side of a move is the private result, whose rows start at TOP.
        const unsigned top=move ? shape.sourceOffset:0;
        const unsigned dx=panel || move ? shape.x:0, dy=panel || move ? shape.y-(pass==StoreLayer ? 0:top):0;
        const unsigned sx=move ? shape.x:0, sy=move ? shape.y-(pass==StoreLayer ? top:0):0;
        const unsigned nx=panel || move ? shape.visibleW:width, ny=panel || move ? shape.visibleH:height;
        const unsigned sw=pass==StoreLayer ? panelWidth:width, sh=pass==StoreLayer ? panelHeight:height;
        if (!dst || !token || pass<Rectangles || (pass>RecoveryCopy && pass!=LiveBlend && pass!=LiveFill && !panel && !scan && !move) || n) return 0;
        const bool solid=pass==Rectangles || pass==LiveFill || pass==FillLayer, blend=pass==AlphaOver || pass==DesktopLayer || pass==LiveBlend;
        constexpr unsigned rgba8=0x30, mask=15;
        const unsigned control=(mask<<20)|(rgba8<<8)|(solid ? 128:0);
        // Premultiplied source over opaque destination, both color and alpha.
        constexpr unsigned over=1|(1<<6)|(7<<14)|(1<<19)|(7u<<27);
        word(packet(0x17,1));word((1u<<27)|1); // render thread, no binning
        word(packet(0x26,0));
        event(0x19);event(0x18);event(0x33);
        word(packet(0x26,0));
        // A fresh linear sysmem pass has no inherited draw state. Reset
        // pending loads and explicitly select non-array, unrotated output.
        reg(0xab1f,0x3f);
        word(packet(0x26,0));
        reg(0xab02,0);reg(0xb182,4);reg(0xb183,0);
        reg(0x88f1,1);reg(0x8c34,0);reg(0xb2d1,0);
        reg(0x88e5,cacheControl);
        reg(0x8c01,blend ? over:0);
        reg(0x8c00,control);reg(0x8500,control);
        reg(0xb2d2,1u<<29); // 2D texture
        reg(0xa9bf,(mask<<12)|(rgba8<<3));
        word(type4(0x8c17,4));
        word(rgba8);word(scan ? flipVA+(pass-RenderA)*flipStep:pass==StoreLayer ? exportVA:panel ? panelVA:frame ? resultVA:pass==TextureCopy ? texture:target);
        word(0);word((panel || (move && pass!=StoreLayer) ? panelWidth:width)*4/64);
        if (!solid) {
            word(type4(0xb2c0,5));
            word(rgba8|(1<<20)|(1<<22));word(sw|(sh<<15));
            word(imported ? importVA:pass==LoadLayer ? from:pass==StoreLayer ? resultVA:pass==PresentPanel ? resultVA+shape.sourceOffset:frame ? sourceVA:pass==TextureCopy ? target:texture);word(0);word((sw*4)<<3);
            if (pass!=Swatches) {
                word(type4(0x8501,4));
                word(sx<<8);word((sx+nx-1)<<8);word(sy<<8);word((sy+ny-1)<<8);
            }
        }
        point(progress,1);
        if (pass==LiveFill || pass==FillLayer) {
            // Same solid fill as the calibrated rectangle path. Pad the
            // shorter state sequence with CP_NOP to keep a 90-word slot.
            word(packet(0x10,5));for (unsigned i=0;i<5;i++) word(0);
            draw({dx,dy,dx+nx-1,dy+ny-1,color},true);
        } else if (solid) for (auto b:scene) draw(b,true);
        else if (pass==Swatches) {
            for (unsigned i=0;i<4;i++) {
                word(type4(0x8501,4));word(i<<8);word(i<<8);word(0);word(0);
                draw(scene[i],false);
            }
        } else draw({dx,dy,dx+nx-1,dy+ny-1,0},false);
        point(progress,2);
        // Distinguish RB completion from the later memory-visible fence.
        // Wait for color writeback before flushing the unified cache.
        signal(0x16,rbStamp,token);
        event(0x21);word(packet(0x26,0));
        event(0x31);
        word(packet(0x12,0));word(packet(0x26,0));
        point(progress,3);
        signal(0x04,stamp,token);
        word(packet(0x12,0));word(packet(0x26,0));
        return n<=size && n<=maxPacketWords ? n:0;
    }
};
struct Raster {
    unsigned pass=0, index=0, why=0, begin=0, end=0, token=0, observed=0, point=0;
    unsigned checked=0, errors=0, guards=0, changed=0, first=0, want=0, got=0;
    unsigned us=0, rp=0, wp=0, busy=0, irq=0, global=0, pipe=0, hw=0, sqe=0;
    unsigned rb=0, zero=0, poison=0, opaque=0, middle=0, last=0;
    unsigned covered=0, background=0, programAttrs=0;
    unsigned layers=0, presented=0, stale=0, skipped=0;
    bool fail(RasterFailure reason) {if (!why) why=reason;return false;}
};
} // namespace m7
