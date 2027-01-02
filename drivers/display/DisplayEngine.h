// SPDX-License-Identifier: BSD-2-Clause-Patent
// Adapted from XnuDisplay::programVig01LinearLocked, dpuUpdateHwCursorLocked
// and dpuCursorCtlLocked in X1EGopDisplay.cpp (sqlsec eaa3489). Only the
// existing split linear GOP mode. No changes to clocks or panel timings.
#pragma once
#include "../gpu/Broker.h"
#include "PanelFollow.h"
namespace m7 {
template<class IO> struct SplitDisplay {
    IO &io;
    static constexpr unsigned ctl=0x15000,flush=ctl+24,frame=0x390ac;
    static constexpr unsigned vig=0x4000,dma=0x24000,lm=0x44000;
    static constexpr unsigned fields[]={0,4,8,12,16,20,36,48,52};
    unsigned original[2][11]{},layers[2]{},fetch=0,boot=0,active=0,visible=0;
    unsigned fmt=0,unpack=0, glyph=0, first=0;
    unsigned mismatch=0;
    unsigned rightBase=0,originalCount=0;
    bool countOwned=false,sourceSplit=false,loading=false,valid=false,v12=false,issued=false;
    uint16_t total=0;       // lines of a refresh; timing() takes no more than 8191
    static constexpr unsigned countEnable=0x390a8,line=0x390b0;
    // Guoguang eaa3489 X1EGopDisplay::initDpuVsync, specialized to INTF5.
    // SnapAdreno a2d43d0 AdrenoDisplayBeam.h: bracket each line by two
    // frame reads. Count register readback alone is never evidence of motion.
    void snapshot(Beam &b,unsigned gop) {
        b={};
        b.prior=b.after=get(countEnable);
        b.status=get(0x3926c);
        unsigned hp=get(0x39008)>>16;
        b.total=hp ? get(0x3900c)/hp:0;
        total=b.total<8192 ? uint16_t(b.total):0;
        b.left=get(ctl);b.right=get(ctl+4);
        b.stride=get(vig+36)&65535; b.unpack=get(vig+52);
        b.mixer=get(lm+4); b.mixerR=get(lm+0x1004);
        b.offset=get(vig+0x2000+20)-gop;
    }
    bool observe(Beam &b,unsigned limit) {
        b.frames=b.lines=b.wraps=0;
        unsigned f=get(frame),l=get(line);
        for (unsigned i=0;i<limit;++i) {
            io.pause();
            if (!(i&31) && !io.live()) return false;
            unsigned a=get(frame),y=get(line),z=get(frame);
            if (a!=z) continue;
            if (y>b.total+1 || z-f>2) return false;
            if (y!=l) {
                ++b.lines;
                if (l>y && l-y>b.total/2) ++b.wraps;
            }
            b.frames+=z-f;
            f=z;l=y;
            if (b.frames>=2 && b.lines>=4 && b.wraps) return true;
            if (i==7 && !b.lines && !b.frames && (b.after&3)!=3 && !countOwned) break;
        }
        return false;
    }
    bool restoreCount() {
        if (!countOwned) return true;
        if (!io.live() || get(countEnable)!=3) return false;
        put(countEnable,originalCount);
        countOwned=get(countEnable)!=originalCount;
        return !countOwned;
    }
    bool timing(Beam &b) {
        if (!owns() || waiting() || b.total<panelHeight || b.total>=8192 ||
            (b.prior&~3u) || b.status==~0u || countOwned) return false;
        if (observe(b,1200)) return owns();
        if (b.prior==3 || get(countEnable)!=b.prior || !owns() || waiting()) return false;
        // Only arm the counters on our verified boot route. Never touch
        // timing, clocks, IRQ enables, stream tables, or other interfaces.
        originalCount=b.prior;
        b.attempt=1;
        put(countEnable,3);
        b.after=get(countEnable);
        countOwned=b.after==3;
        if (countOwned && observe(b,1200) && owns()) return true;
        restoreCount();
        return false;
    }
    // Microseconds until the panel takes the next flush, 0 if not known: the
    // counter of lines starts again where the counter of frames moves on.
    unsigned edgeIn() {
        if (follow.on) return follow.toStep(io.stamp());
        const unsigned at=get(line);
        return total && at<total ? (total-at)*PanelClock::lineNs/1000+1:0;
    }
    // Until it is worth asking poll() again.
    unsigned dueIn() {
        const unsigned left=get(frame)==posted ? edgeIn():0;
        return left ? left+60:200;
    }
    // For the record: a flip joined a pointer's flush, a flush was seen taken
    // before the counter of frames moved, and after, at which line.
    enum : unsigned { Joined, Early, Taken };
    unsigned pending=0, posted=0;
    int poll() {
        if (!pending) return 1;
        if (!io.live()) return -1;
        endLong();
        if ((get(flush)&pending) || get(frame)==posted) return 0;
        pending=0;
        if (!owns()) return -1;
        for (unsigned i=0;i<2;i++) if ((visible&(1u<<i)) &&
            get(dma+i*0x2000+20)!=io.glyphAddress(glyph)) return -1;
        arrived();
        return 1;
    }
    unsigned get(unsigned o) {return io.get(o);}
    // 27.3-0.9.17. What the panel has still to take. DEAD: a bit that it did not take in mend(), however long it was given, though it takes the others.
    // Only the one of the colours can become that; then the colours stay as they are (tint), and the pictures do not wait for it.
    unsigned dead=0;
    unsigned waiting() {return get(flush)&~dead;}
    void put(unsigned o,unsigned v) {io.set(o,v);}
    // 27.3-0.2.1. Long refreshes while nothing changes (PanelStill.h). Whatever is flushed ends the long one at once, and is on the panel with
    // the one that begins then. STRETCHED: they are long now. SENT: flushes so far.
    static constexpr unsigned longer=0x39270;
    unsigned sent=0;
    bool stretched=false;
    // WAITS: this thread stands here until the panel has it, and ends no long refresh by the clock meanwhile.
    void send(unsigned mask,bool waits=false) {
        put(flush,mask);
        ++sent;
        if (!follow.on) {if (stretched) stretch(false);return;}
        const auto s=spot();
        if (!stretched && s.line>=PanelFollow::step) return;    // joined a flush whose cut is already under way
        const unsigned what=follow.sent(s.at,s.frame,s.line);
        if (waits || what==PanelFollow::End) {follow.cutAt=0;stretch(false);}
        else if (what==PanelFollow::Cut) endSoon(follow.cutAt-s.at);
    }
    // The panel's refresh follows what is shown (PanelFollow.h).
    PanelFollow follow{};
    static constexpr unsigned longest=0x3927c,intfFlush=ctl+0x110,intf5=1u<<5,intfBit=1u<<31;
    // Where the panel is. The line belongs to the frame only if that did not move meanwhile.
    struct Spot {unsigned at,frame,line;};
    Spot spot() {
        Spot s{};
        for (unsigned i=0;i<4;i++) {
            s.frame=get(frame);s.line=get(line);s.at=io.stamp();
            if (get(frame)==s.frame) break;
        }
        return s;
    }
    // The timer comes a little earlier, and the rest is waited for by the clock: timers come late.
    void endSoon(unsigned left) {io.soon(left>100 ? left-100:0);}
    // A long refresh is ended for a picture when its step has come. Called by a timer of its own, and by everybody who looks for that picture.
    void endLong() {
        if (!follow.cutAt) return;
        unsigned left=unsigned(follow.cutAt-io.stamp());
        if (int(left)>200) {endSoon(left);return;}
        while (int(left)>0) left=unsigned(follow.cutAt-io.stamp());
        const unsigned now=io.stamp();
        stretch(false);
        follow.cut(now);
    }
    void unfollow() {
        if (!follow.on) return;
        if (stretched) stretch(false);
        follow.lost();
        follow.on=false;
    }
    // What was flushed is on the panel.
    void arrived() {
        if (!follow.on) return;
        const auto s=spot();
        if (follow.taken(s.at,s.frame,s.line)) stretch(true,true);
    }
    // Once in a step. False: the engine did not take the new length of the refreshes, and the panel has to go on as without all this.
    bool followed(unsigned nowMs) {
        if (!follow.on) return true;
        endLong();
        const auto s=spot();
        if (follow.tick(s.at,s.frame,s.line,waiting()!=0,nowMs)) stretch(true,true);
        if (queued || pending || waiting() || !stretched || !follow.relength(s.at,s.line)) return true;
        return relength(follow.want);
    }
    // LINES: the longest refresh from now on. It counts from the next refresh, which begins at once when this one is behind its first step.
    bool relength(unsigned lines) {
        const unsigned width=get(0x39008)>>16;
        put(longest,width*lines);
        put(intfFlush,intf5);
        put(flush,intfBit);
        stretch(false);
        for (unsigned i=0;get(flush)&intfBit;i++) {
            if (i==400) return false;
            io.pause();
        }
        if (get(longest)!=width*lines) return false;
        follow.relengthed(lines);
        arrived();
        return true;
    }
    // MINE: of what is under way, the panel has taken all.
    bool stretch(bool on,bool mine=false) {
        if (mine) {put(longer,on);stretched=on;return true;}
        if (on && (queued || pending || issued || !owns() || waiting())) return false;
        put(longer,on);
        stretched=on;
        return true;
    }
    // Glymur DPU 12.2 selects pipes on LM0/1. CTL_LAYER is not a
    // routing register on this revision. Keep every boot selection intact.
    Crossbar mux{};
    unsigned initial[2][12]{},savedBlend[2][2]{};
    static constexpr unsigned vacant=0xc0c0;
    static unsigned selector(unsigned i,unsigned stage) {
        return lm+i*4096+(stage ? 0x44+(stage-1)*0x30:0x14);
    }
    unsigned overlay(unsigned side,unsigned mask) const {
        bool on=sourceSplit ? !!mask:(mask&(1u<<side));
        return on ? (0xc000|(sourceSplit ? 0:side)):vacant;
    }
    bool route12() {
        // On 12.2 PIPE_ACTIVE is independent of FETCH_PIPE_ACTIVE.
        // The original VIG0/VIG1 pair must be the sole owner of both.
        mux.pipes=get(ctl+0x12c);
        mux.active=get(ctl+0x130);
        unsigned high=0;
        for (unsigned side=0;side<2;side++) {
            for (unsigned stage=0;stage<=11;stage++) {
                unsigned val=initial[side][stage]=get(selector(side,stage));
                if (!stage) mux.bg[side]=val;
                if (val==vacant) continue;
                mux.used[side]|=1u<<stage;
                mux.src[side]=val;
                if (stage>high) high=stage;
            }
        }
        const unsigned a=mux.src[0],b=mux.src[1];
        if (mux.active!=3 || mux.pipes!=0x30000 || !mux.used[0] || mux.used[0]!=mux.used[1] ||
            (mux.used[0]&(mux.used[0]-1)) || high>=11) return false;
        if (a==0x4140 && b==a) mux.mode=1;
        else if ((a==0xc040 || a==0x40c0) && (b==0xc041 || b==0x41c0)) mux.mode=2;
        else return false;
        mux.stage=high+1;
        for (unsigned i=0;i<2;i++) {
            unsigned at=selector(i,mux.stage);
            savedBlend[i][0]=get(at-4);savedBlend[i][1]=get(at+4);
        }
        return true;
    }
    bool owns12(bool exiting=false) {
        if (!mux.mode || get(ctl+0x130)!=mux.active) return false;
        const unsigned pipes=get(ctl+0x12c);
        if (pipes!=(mux.pipes|visible) && !(exiting && pipes==mux.pipes)) return false;
        for (unsigned i=0;i<2;i++) for (unsigned j=0;j<=11;j++) {
            unsigned expected=j==mux.stage ? overlay(i,visible):initial[i][j];
            unsigned got=get(selector(i,j));
            if (got!=expected && !(exiting && j==mux.stage && got==vacant)) return false;
        }
        return true;
    }
    void setOverlay(unsigned mask) {
        for (unsigned i=0;i<2;i++) {
            unsigned at=selector(i,mux.stage);
            unsigned sel=overlay(i,mask);
            // Premultiplied BGRA over opaque scanout. v12 packs 10-bit
            // constant alphas at +8, the adjacent word selects the pipe.
            put(at-4,sel==vacant ? savedBlend[i][0]:0x600);
            put(at+4,sel==vacant ? savedBlend[i][1]:0x03ff0000);
            put(at,sel);
        }
        put(ctl+0x12c,mux.pipes|mask);
    }
    bool inspect(unsigned gop,bool use12=false) {
        v12=use12;
        mux={};
        const bool cross=v12 && route12();
        boot=gop;
        fetch=get(ctl+0xfc);
        fmt=get(vig+48);unpack=get(vig+52);
        rightBase=0;
        if (get(vig+0x2000+20)==boot+packedRow/2 &&
            !get(vig+0x2000+8) && get(vig+0x2000)==((panelHeight<<16)|panelWidth/2))
            rightBase=packedRow/2;
        valid=false;
        mismatch=unsigned(!boot) | (unsigned(fetch!=0x30000)<<1) | (unsigned(!!waiting())<<2) |
            (unsigned((fmt|256)!=0x237ff)<<3) | (unsigned(unpack!=0x03020001)<<4);
        for (unsigned i=0;i<2;i++) {
            unsigned p=vig+i*0x2000, m=lm+i*0x1000;
            layers[i]=get(ctl+i*4);
            const unsigned route=layers[i]&0xffffff;
            const bool split=route==0x2d;
            const bool paired=route==(i ? 5u<<3:5u) && (get(ctl+4*(1-i))&0xffffff)==(i ? 5u:5u<<3);
            const unsigned failures=unsigned(get(p+20)!=boot+i*rightBase) | (unsigned((get(p+36)&65535)!=packedRow)<<1) |
                (unsigned(get(p+48)!=fmt || get(p+52)!=unpack)<<2) |
                (unsigned(get(p+28) || (get(p+56)&1))<<3) |
                (unsigned(get(m+4)!=((panelHeight<<16)|panelWidth/2))<<4) |
                (unsigned(v12 ? !cross:(!split && !paired))<<5) | ((get(dma+i*0x2000+56)&1)<<6);
            mismatch|=failures<<(8+8*i);
            for (unsigned j=0;j<9;j++) original[i][j]=get(dma+i*0x2000+fields[j]);
            if (!v12) {original[i][9]=get(m+128);original[i][10]=get(m+132);}
        }
        valid=!mismatch;
        sourceSplit=valid && (v12 ? mux.mode==1:((layers[0]&0xffffff)==0x2d && (layers[1]&0xffffff)==0x2d));
        return valid;
    }
    // 27.3-0.9.16. In one start of 124 a flip failed 7 s after the kernel, the display was given back, and every look at it after that found something
    // other than at the first light. So the CPU copied all pictures until the next start: WindowServer took 70 % of a processor for it, and the
    // fan turned. What was different is not known. So the registers that are ever written here are kept as they were at the first light, and written
    // again when a later look finds them otherwise. Nothing else is touched, and the look that follows decides, as strictly as the first.
    struct Kept {
        unsigned boot,fetch,pipes,stage,base[2],selected[2][12],blend[2][2],pointer[2][9];
    } kept{};
    void keep() {
        if (!v12 || kept.boot) return;
        kept.fetch=fetch;kept.pipes=mux.pipes;kept.stage=mux.stage;
        for (unsigned i=0;i<2;i++) {
            kept.base[i]=boot+i*rightBase;
            for (unsigned j=0;j<12;j++) kept.selected[i][j]=initial[i][j];
            for (unsigned j=0;j<2;j++) kept.blend[i][j]=savedBlend[i][j];
            for (unsigned j=0;j<9;j++) kept.pointer[i][j]=original[i][j];
        }
        kept.boot=boot;
    }
    // Which of them are not as kept, for the journal: 1 and 2 the picture's place, 4 the pipes fetched, 8 the pipes shown, 16 a layer, 32 the pointer's, 64 something that the
    // panel has still to take, 128 one that it never takes (DEAD).
    unsigned strange() {
        unsigned out=(get(ctl+0xfc)!=kept.fetch)<<2 | (get(ctl+0x12c)!=kept.pipes)<<3 | unsigned(!!waiting())<<6 | unsigned(!!dead)<<7;
        for (unsigned i=0;i<2;i++) {
            out|=unsigned(get(vig+i*0x2000+20)!=kept.base[i])<<i;
            for (unsigned j=0;j<12;j++) if (get(selector(i,j))!=kept.selected[i][j]) out|=16;
            for (unsigned j=0;j<9;j++) if (get(dma+i*0x2000+fields[j])!=kept.pointer[i][j]) out|=32;
        }
        return out;
    }
    // Only while nobody uses the display (Broker::unused). Its place is before the way to the memory is looked at (DisplayBoard.h, setup()), so not
    // live() is asked but awake(): with live() it gave up at once, every time, until 27.3-0.9.41, and one lost bit left the CPU with all pictures.
    // The frames are counted meanwhile, for commit() goes by them.
    bool mend() {
        if (!kept.boot || kept.boot!=boot || active || visible || queued || pending || countOwned || !io.awake()) return false;
        const unsigned counted=get(countEnable);
        if ((counted&3)!=3) put(countEnable,3);
        const bool done=rewrite();
        if ((counted&3)!=3) put(countEnable,counted);
        return done;
    }
    bool rewrite() {
        for (unsigned i=0;i<2;i++) {
            for (unsigned j=0;j<9;j++) put(dma+i*0x2000+fields[j],kept.pointer[i][j]);
            const unsigned at=selector(i,kept.stage);
            put(at-4,kept.blend[i][0]);put(at+4,kept.blend[i][1]);
            for (unsigned j=0;j<12;j++) if (get(selector(i,j))!=kept.selected[i][j]) put(selector(i,j),kept.selected[i][j]);
            put(vig+i*0x2000+20,kept.base[i]);
        }
        put(ctl+0x12c,kept.pipes);
        put(ctl+0xfc,kept.fetch);
        if (!commit(3|(1u<<17)|(3u<<11)|(3u<<6))) return false;
        // [inferred] That start is explained by the colours' bit alone, the only one that is ever sent and that restore() does not wait for: flips
        // would have waited for it, restore() would have been content, and each look after it not. So it is asked for once more.
        if (get(flush)==colours) {
            for (unsigned side=0;side<2;side++) put(pccFlush+4*side,pccBit);
            if (!commit(colours)) dead=colours;
        }
        return true;
    }
    // A write posted to CTL is not a completed frame. Require the flush
    // to drain, the independent INTF5 counter to move, and live readback.
    bool commit(unsigned mask) {
        unsigned before=get(frame);
        send(mask,true);
        for (unsigned i=0;i<500;i++) {
            if (!(get(flush)&mask) && get(frame)!=before) return true;
            io.pause();
        }
        return false;
    }
    bool owns() {
        const unsigned addr=active ? first+(active-1)*panelBytes:boot;
        return valid && io.live() && get(vig+20)==addr && get(vig+0x2000+20)==addr+rightBase &&
             (v12 ? owns12():(get(ctl)==(layers[0]|((visible&1) ? 6u<<18:0)) &&
             get(ctl+4)==(layers[1]|(sourceSplit ? (visible ? 6u<<18:0):((visible&2) ? 6u<<21:0))))) &&
             get(ctl+0xfc)==(fetch|visible);
    }
    // A cursor update and a VIG update share CTL. Leave both scanout
    // slots reserved until we have a frame edge and a drained flush.
    unsigned queued=0,edge=0;
    // rc25. A flip and a move of the pointer each took a flush, and so a
    // refresh, of its own: with a new frame at every refresh the pointer hardly
    // moved. Now a flip asks for the newest pointer (the carry() of IO calls load()) and both
    // go in one flush.
    //
    // rc26. A flip that finds the flush of a pointer still pending no longer
    // waits for the refresh after: it asks for its own pipes and the pointer's
    // again, in one word. Whether the register adds what is written or takes it
    // in place of what was there, both are then asked for. The pointer's
    // registers stay as they are, for the panel may take them at any moment.
    // Guoguang eaa3489 writes one flush over the other without that care.
    unsigned extra=0;
    bool load(const uint8_t *pixels,int x,int y,unsigned w,unsigned h,bool show) {
        return loading && !extra && w<=256 && h<=256 && (!show || !w || !h || pixels) && place(pixels,x,y,w,h,show,extra);
    }
    int advance() {
        if (!queued || !io.live()) return -1;
        endLong();
        if (!issued) {
            const int done=pending ? poll():1;
            if (done<0) return done;
            if (done) {
                if (!owns() || waiting()) return -1;
                extra=0;
                loading=true;
                io.carry();
                loading=false;
            } else {
                if (waiting()&~pending) return -1;
                extra=pending;
                pending=0;
                io.saw(Joined,0);
            }
            const unsigned addr=first+(queued-1)*panelBytes;
            put(vig+20,addr);put(vig+0x2000+20,addr+rightBase);
            active=queued;
            if (follow.on) {
                const auto s=spot();
                if (const unsigned lines=follow.rides(s.at,s.line)) {
                    put(longest,(get(0x39008)>>16)*lines);
                    put(intfFlush,intf5);
                    extra|=intfBit;
                    follow.rode(lines);
                }
            }
            edge=get(frame);
            send(3|extra);
            issued=true;
            return 0;
        }
        if (get(flush)&(3|extra)) return 0;
        if (get(frame)==edge) {
            const unsigned at=get(line);
            if (get(frame)==edge) io.saw(Early,at);
            return 0;
        }
        io.saw(Taken,get(line));
        if (!owns()) return -1;
        if (extra) for (unsigned i=0;i<2;i++) if ((visible&(1u<<i)) &&
            get(dma+i*0x2000+20)!=io.glyphAddress(glyph)) return -1;
        extra=0;
        issued=false;
        queued=0;
        arrived();
        return 1;
    }
    bool post(unsigned slot) {
        if (!slot || slot>2 || slot==active || !first || queued || !owns()) return false;
        queued=slot;
        if (advance()>=0) return true;
        queued=0;
        return false;
    }
    int retire(bool wait) {
        if (wait && follow.cutAt) {follow.cutAt=0;stretch(false);}
        for (unsigned i=0;i<(wait ? 500u:1u);i++) {
            int result=advance();
            if (result || !wait) return result;
            io.pause();
        }
        return -1;
    }
    bool flip(unsigned slot) {
        if (queued) return false;
        for (unsigned i=0;pending && i<500;i++) {
            int result=poll();
            if (result<0) return false;
            if (result) break;
            io.pause();
        }
        if (pending || !first || slot>2 || !owns() || waiting()) return false;
        unsigned addr=slot ? first+(slot-1)*panelBytes:boot;
        put(vig+20,addr);put(vig+0x2000+20,addr+rightBase);
        active=slot;
        return commit(3) && owns();
    }
    bool cursor(const uint8_t *pixels,int x,int y,unsigned w,unsigned h,bool show,bool async=false) {
        if (queued || pending || !owns() || waiting() || w>256 || h>256 || (show && w && h && !pixels)) return false;
        unsigned bits=0;
        if (!place(pixels,x,y,w,h,show,bits)) return false;
        if (!bits) return true;
        posted=get(frame);
        pending=bits;
        send(pending,!async);
        if (async) return true;
        for (unsigned i=0;i<500;i++) {
            int result=poll();
            if (result) return result>0;
            io.pause();
        }
        return false;
    }
    // The colours of the finished picture: the matrix behind each of the two mixers. Block and offsets from Linux's own table of this chip
    // (dpu_12_2_glymur.h: dspp_0 and dspp_1, each belonging to the mixer of its number; dpu_hw_dspp.c; dpu_hw_ctl.c for the flush).
    // 1: under way, in a flush of its own or in that of the flip that is being written; 0: not now; -1: the registers do not keep it.
    static constexpr unsigned pcc=0x54000+0x1700,pccNext=0x2000,pccFlush=ctl+0x13c,pccBit=1u<<4,colours=1u<<29;
    int tint(const unsigned *words,bool on) {
        const bool rides=loading;
        if (dead&colours) return -1;
        if (!io.live() || (rides ? (extra&colours)!=0:(queued || pending || !owns() || waiting()))) return 0;
        bool kept=true;
        for (unsigned side=0;side<2;side++) {
            const unsigned at=pcc+side*pccNext;
            if (on) for (unsigned i=0;i<9;i++) {
                put(at+0x10+4*i,words[i]);
                kept&=(get(at+0x10+4*i)&0x3ffff)==words[i];
            }
            for (unsigned i=4;i<16 && on;i+=4) put(at+i,0);
        }
        for (unsigned side=0;side<2;side++) put(pcc+side*pccNext,on && kept);
        for (unsigned side=0;side<2;side++) put(pccFlush+4*side,pccBit);
        if (rides) extra|=colours;
        else {
            posted=get(frame);
            pending=colours;
            send(pending);
        }
        return kept ? 1:-1;
    }
    // Writes the registers of the pointer and says which bits of a flush make
    // them count: none where it was hidden and stays so.
    bool place(const uint8_t *pixels,int x,int y,unsigned w,unsigned h,bool show,unsigned &out) {
        const unsigned pitch=w*4;
        int64_t left=x,top=y;
        // WindowServer may pad a small cursor to 256 square. Trim only
        // transparent black. Keep the original hotspot and row pitch.
        if (show && w && h && (w>128 || h>128)) {
            unsigned l=w,t=h,r=0,b=0;
            for (unsigned j=0;j<h;j++) for (unsigned i=0;i<w;i++) {
                auto *p=pixels+j*pitch+4*i;
                if (!(p[0]|p[1]|p[2]|p[3])) continue;
                if (i<l) l=i;
                if (j<t) t=j;
                if (i>=r) r=i+1;
                if (j>=b) b=j+1;
            }
            if (!r) show=false;
            else {
                if (r-l>128 || b-t>128) return false;
                pixels+=t*pitch+4*l;
                left+=l;top+=t;w=r-l;h=b-t;
            }
        }
        unsigned mask=0;
        const int64_t right=left+w,bottom=top+h;
        const int64_t t=top<0 ? 0:top, b=bottom>panelHeight ? panelHeight:bottom;
        unsigned next=glyph^1;
        bool upload=false;
        // Reuse X1E's source split for a shared VIG route: keep DMA_0
        // in panel coordinates on both mixers even across the seam.
        // A paired VIG route still requires two locally clipped pipes.
        for (unsigned i=0;i<(sourceSplit ? 1u:2u);i++) {
            int64_t start=i*panelWidth/2,stop=sourceSplit ? panelWidth:start+panelWidth/2;
            int64_t l=left<start ? start:left, r=right<stop ? right:stop;
            if (!show || l>=r || t>=b) continue;
            if (!upload) io.upload(next,pixels,w,h,pitch);
            upload=true;
            unsigned size=(unsigned(b-t)<<16)|unsigned(r-l);
            unsigned values[]={size,0x800080,(unsigned(t-top)<<16)|unsigned(l-left),size,
                               (unsigned(t)<<16)|unsigned(l-start),io.glyphAddress(next),
                               512,fmt|256,unpack};
            for (unsigned j=0;j<9;j++) put(dma+i*0x2000+fields[j],values[j]);
            if (!v12) put(lm+i*0x1000+128,0x600);
            if (!v12) put(lm+i*0x1000+132,0xff0000);
            if (!v12 && sourceSplit) {
                put(lm+0x1000+128,0x600);
                put(lm+0x1000+132,0xff0000);
            }
            mask|=1u<<i;
        }
        if (!mask && !visible) return true;
        const unsigned bits=mask|visible;
        // X1EGopDisplay::dpuCursorCtlLocked avoids relatching the
        // controller on position-only updates (panel dimming on X1E).
        bool changed=visible!=mask;
        if (changed) {
            if (v12) setOverlay(mask);
            else put(ctl,layers[0]|((mask&1) ? 6u<<18:0));
            if (!v12) put(ctl+4,layers[1]|(sourceSplit ? (mask ? 6u<<18:0):((mask&2) ? 6u<<21:0)));
            put(ctl+0xfc,fetch|mask);
        }
        visible=mask;glyph=next;
        out=(changed ? 1u<<17:0)|(bits<<11)|((sourceSplit ? 3u:bits)<<6);
        return true;
    }
    // Even when a latch times out, never free or remap a possible live
    // fetch target. The private EFI allocation lasts for this boot.
    // For the journal, how it was when it was given back: what the panel had still to take, the picture's place, the pipes fetched, and what was going on.
    unsigned gave[4]{};
    bool restore() {
        if (io.live()) {
            gave[0]=get(flush);gave[1]=get(vig+20);gave[2]=get(ctl+0xfc);
            gave[3]=active|visible<<4|queued<<8|unsigned(issued)<<12|unsigned(pending!=0)<<13|unsigned(extra!=0)<<14|1u<<31;
        }
        if (stretched && io.live()) stretch(false);
        stretched=false;
        follow.lost();
        follow.on=false;        // whoever has the engine next begins anew
        if (!valid || !io.live()) return false;
        unsigned addr=active ? first+(active-1)*panelBytes:boot;
        for (unsigned i=0;i<2;i++) {
            unsigned value=get(vig+i*0x2000+20);
            if (value!=addr+i*rightBase && value!=boot+i*rightBase) return false;
        }
        if ((get(ctl+0xfc)&~3u)!=fetch) return false;
        if (v12) {
            if (!owns12(true)) return false;
            setOverlay(0);
        } else {
            if ((get(ctl)&~(7u<<18))!=layers[0] ||
                (get(ctl+4)&~(7u<<(sourceSplit ? 18:21)))!=layers[1]) return false;
            put(ctl,layers[0]);put(ctl+4,layers[1]);
        }
        put(ctl+0xfc,fetch);
        for (unsigned i=0;i<2;i++) {
            put(vig+i*0x2000+20,boot+i*rightBase);
            for (unsigned j=0;j<9;j++) put(dma+i*0x2000+fields[j],original[i][j]);
            if (!v12) {put(lm+i*0x1000+128,original[i][9]);put(lm+i*0x1000+132,original[i][10]);}
        }
        const unsigned length=extra&intfBit;    // the flush may replace the one carrying the new length
        active=visible=pending=queued=extra=0;
        issued=false;
        return commit(3|(1u<<17)|(3u<<11)|(3u<<6)|length) && owns() && restoreCount();
    }
};
} // namespace m7
