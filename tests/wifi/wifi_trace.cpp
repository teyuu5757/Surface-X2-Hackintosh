// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#include <cassert>
#include <cstdint>
#include "../../drivers/wifi/WifiTrace.h"

struct Config {
    unsigned reg[1024]{}, selected=0,active=0,delta=0,writes=0;
    bool ignore=false;
    void writeCommand(unsigned cmd) {
        assert(cmd<65536);
        ++writes;
        if (!ignore) reg[1]=(reg[1]&0xffff0000u)|cmd;
    }
    unsigned r32(unsigned off) const {
        assert(!(off&3) && off<4096);
        if (off==0x188) return selected | ((active & (1u << ((selected>>16)&31))) ? 128 : 0);
        if (off==0x18c) return 32+delta*((selected>>16)&255);
        return reg[off/4];
    }
    void w32(unsigned off,unsigned word) {
        assert(off==0x188 && !(word&~0xfff0ffcu) && !(word&3));
        ++writes;
        selected=word&0xfff0f00;
        unsigned bit=1u<<((selected>>16)&31);
        if ((word&28)==12) active|=bit;
        else if ((word&28)==4) active&=~bit;
        else assert(!(word&28));
    }
};

int main() {
    Config bridge;
    bridge.reg[0]=0x012017cb; bridge.reg[1]=0xabcd0402; bridge.reg[2]=0x06040000;
    bridge.reg[3]=1<<16; bridge.reg[6]=0x10100; bridge.reg[0x70/4]=4<<20;
    M6Trace::Forward closed;
    assert(!closed.enable(bridge,false) && !bridge.writes);
    bridge.reg[6]=0x20100;
    assert(!closed.enable(bridge,true) && !bridge.writes);
    bridge.reg[6]=0x10100;
    M6Trace::Forward cold;
    assert(cold.enable(bridge,true) && cold.action==2 && bridge.reg[1]==0xabcd0406);
    M6Trace::Forward warm;
    assert(warm.enable(bridge,false) && warm.action==1 && warm.restore(bridge) && bridge.writes==1);
    assert(cold.restore(bridge) && cold.undo==1 && bridge.reg[1]==0xabcd0402);
    bridge.ignore=true;
    M6Trace::Forward locked;
    assert(!locked.enable(bridge,true) && locked.action==4 && locked.restore(bridge));
    bridge.ignore=false;
    M6Trace::Forward changed;
    assert(changed.enable(bridge,true));
    bridge.reg[1]^=64;
    assert(!changed.restore(bridge) && changed.undo==2 && bridge.reg[1]==0xabcd0446);
    M6Trace t;
    Config c;
    c.reg[0x100/4]=0x18020001;
    c.reg[0x180/4]=0x1c01000b;
    c.reg[0x184/4]=0x4040002;
    c.reg[0x1c0/4]=0x1001e;
    auto &p=t.root;
    p.prepare(c);
    assert(p.caps.aer==0x100 && p.caps.ras==0x180 && p.caps.l1==0x1c0);
    c.reg[0x104/4]=1<<20; c.reg[0x118/4]=20;
    c.reg[0x120/4]=0x1000000; c.reg[0x124/4]=0xf0220030;
    p.sample(c,M6Submitted,0xf0220000,0xf0200000);
    assert(p.at==M6Submitted && p.header==9 && !c.writes);
    c.reg[0x124/4]=0xf0221000;
    p.sample(c,M6Response,0xf0220000,0xf0200000);
    assert(p.at==M6Submitted && p.header==9);
    M6Trace::Port stale;
    stale.prepare(c);
    stale.sample(c,M6Response,0xf0220000,0xf0200000);
    assert(!stale.at && !stale.header);
    c.reg[0x100/4]=0x10010001;
    assert(!stale.caps.discover(c));
    c.reg[0x100/4]=0xffc1000b; c.reg[0xffc/4]=0x1000b;
    assert(stale.caps.discover(c) && !stale.caps.ras);
    c.reg[0x100/4]=0x18010001; c.reg[0x184/4]=0x4030002;
    stale.prepare(c);
    assert(!stale.caps.ras);
    p.traffic.begin(c,p.caps.ras,true);
    assert(p.traffic.armed==7);
    c.delta=1;
    p.traffic.end(c,true,true);
    const auto *d=p.traffic.delta;
    assert(p.traffic.valid==7 && d[0]==12 && d[1]==7 && d[2]==6 && !c.active && !c.selected);
    M6Trace::Traffic ep;
    ep.begin(c,0x180,false);
    c.delta=2;
    ep.end(c,false,true);
    assert(ep.valid==7 && ep.delta[0]==1 && ep.delta[1]==18 && ep.delta[2]==17);
    c.active=2;
    ep.begin(c,0x180,false);
    assert(!ep.armed && c.active==2 && !c.selected);
    t.status(M6Armed,1);
    t.status(M6MsiOn,3);
    t.status(M6Submitted,11);
    t.status(M6Response,11);
    assert(t.first==2 && t.phase==M6MsiOn && t.ur==M6Submitted && t.raised==10);
    auto &q=t.events;
    assert(!q.layout(0x900000a8) && !q.layout(0x9000001f));
    assert(q.layout(0x4000000090000002ULL));
    uint64_t ring[16]{};
    ring[12]=0x4010100000010ULL;
    ring[0]=0x4010000000011ULL;
    ring[1]=(1ULL<<39)|(1ULL<<35);
    ring[2]=0xf0220010;
    q.ring=ring; q.state=M6Trace::Events::Proven;
    c.reg[0xac/4]=3; c.reg[0xa8/4]=3;
    q.observe(c,M6Armed,0,0);
    assert(q.state==M6Trace::Events::Readable);
    c.reg[0xa8/4]=5;
    q.observe(c,M6Response,0xf0220000,0);
    assert(q.changes==2 && q.matched==1 && q.kind==17 && q.flags==3 && q.where==1);
    c.reg[0xa8/4]=0x80000006;
    q.observe(c,M6Shutdown,0,0);
    assert(q.state==M6Trace::Events::Lost && q.matched==1 && c.reg[0xac/4]==3);
    M6Trace::Events noRam;
    assert(noRam.layout(0x90000002));
    noRam.state=M6Trace::Events::Proven;
    c.reg[0xa8/4]=3;
    noRam.observe(c,M6Armed,0,0);
    c.reg[0xa8/4]=4;
    noRam.observe(c,M6MsiOn,0,0);
    assert(noRam.state==M6Trace::Events::Cursors && noRam.changes==1 && !noRam.matched);
    assert(M6Trace::region(4096,0,4096)==3 && M6Trace::region(0,0,0)==4);
}
