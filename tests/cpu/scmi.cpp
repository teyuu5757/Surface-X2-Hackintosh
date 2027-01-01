// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The questions to the CPU's power processor (Scmi.h), against a stand-in that
// answers as DEN0056 says. The numbers of the messages are written out here, as in
// Linux's scmi/perf.c: 27.3-0.0.3 had one of them wrong in the header and, taken
// from there, in this test too.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "../../drivers/cpu/Scmi.h"
using surface6::Scmi;
using surface6::CpuDomain;

struct Box {
    unsigned m[Scmi::area/4]{}, rings=0, pauses=0, version=0x30000, each=3, held=0, late=0;
    bool silent=false, error=false, wrongHeader=false;
    int status=0;
    unsigned highest[2]={19,19},lowest[2]={0,0},now[2]={9,10},setters=0;
    static constexpr unsigned total=20;
    unsigned page=17;
    Box() {m[1]=1;}
    unsigned get(unsigned at) {assert(at<Scmi::area && !(at&3));return m[at/4];}
    void set(unsigned at,unsigned v) {
        assert(at<Scmi::area && !(at&3) && !held);
        // Marked as taken before anything else is written.
        assert(at==Scmi::Status ? (m[1]&1) && !v : !(m[1]&1));
        m[at/4]=v;
    }
    void pause(unsigned) {
        ++pauses;
        if (held && !--held) m[1]=1;
        if (late && !--late) answer();
    }
    void ring() {++rings;assert(!m[1] && !m[4]);if (!silent) late=3;}
    void answer() {
        const unsigned h=m[6],message=h&0xff,*in=m+7;
        assert((h>>10&0xff)==0x13 && !(h>>8&3));
        unsigned out[89]{},n=0;
        switch (message) {
        case 0: assert(m[5]==4);out[n++]=version;break;
        case 1: assert(m[5]==4);out[n++]=2;break;
        case 3: assert(m[5]==8 && in[0]<2);out[n++]=0xea000000;out[n++]=0;out[n++]=3400000;out[n++]=in[0] ? 15:13;for (unsigned i=0;i<4;i++) out[n++]=0;break;
        case 4: {                               // PERFORMANCE_DESCRIBE_LEVELS
            assert(m[5]==12 && in[0]<2 && in[1]<total);
            const unsigned from=in[1],most=each==5 || page==1 ? page:7,here=total-from<most ? total-from:most;
            out[n++]=here|(total-from-here)<<16;
            for (unsigned i=from;i<from+here;i++) {out[n++]=1000+i;out[n++]=100+i;out[n++]=5;if (each==5) {out[n++]=1000000+i;out[n++]=i;}}
            break;}
        case 5: assert(m[5]==16 && in[0]<2 && (in[1] || in[2]) && in[2]<=in[1]);highest[in[0]]=in[1];lowest[in[0]]=in[2];++setters;break;     // LIMITS_SET
        case 6: assert(m[5]==8 && in[0]<2);out[n++]=highest[in[0]];out[n++]=lowest[in[0]];break;                                          // LIMITS_GET
        case 7: assert(m[5]==12 && in[0]<2 && in[1]<=highest[in[0]] && in[1]>=lowest[in[0]]);now[in[0]]=in[1];++setters;break;              // LEVEL_SET
        case 8: assert(m[5]==8 && in[0]<2);out[n++]=now[in[0]];break;                                                                    // LEVEL_GET
        default: assert(!"unknown message");
        }
        m[7]=unsigned(status);
        for (unsigned i=0;i<n;i++) m[8+i]=out[i];
        m[5]=8+4*n;m[1]=error ? 3:1;
        if (wrongHeader) m[6]^=1u<<18;
    }
};
int main() {
    static_assert(Scmi::header(8,1)==(8u|0x13u<<10|1u<<18) && Scmi::header(0,0x7ff)==(0x13u<<10|0x3ffu<<18));
    Scmi::Answer a;
    {Box b;assert(!Scmi::ask(b,Scmi::Version,1,nullptr,0,a) && a.count==1 && a.w[0]==0x30000 && b.rings==1);}
    // One level with each answer, as on the Surface; as many as fit; and the older format.
    for (unsigned page:{1u,17u}) for (unsigned each:{3u,5u}) {
        Box b;b.each=each;b.page=page;CpuDomain d;unsigned token=0;const unsigned who=1,version=each==5 ? 0x40000:0x30000;
        Scmi::ask(b,Scmi::Domain,++token,&who,1,a);
        assert(d.describe(a) && d.sustainedKhz==3400000 && d.sustained==15 && d.indexed() && d.settable() && d.limited());
        unsigned pages=0;
        for (bool more=true;more;pages++) {const unsigned from[]={1,d.count};Scmi::ask(b,Scmi::Levels,++token,from,2,a);more=d.add(a,version);}
        assert(pages==(page==1 ? 20u:each==5 ? 2u:3u) && d.count==20 && !d.left && !d.why);
        for (unsigned i=0;i<20;i++) assert(d.level[i]==1000+i && d.index[i]==i && d.name(i)==i && d.place(i)==i && d.khz[i]==(each==5 ? 1000000:1000)+i);
        assert(d.place(99)==20);
        // Asking has changed nothing.
        assert(!b.setters && b.now[1]==10 && b.highest[1]==19);
        assert(!Scmi::ask(b,Scmi::Level,++token,&who,1,a) && a.w[0]==10);
        const unsigned to[]={1,17};assert(!Scmi::ask(b,Scmi::SetLevel,++token,to,2,a) && !a.count && b.now[1]==17 && b.now[0]==9);
        const unsigned range[]={1,19,0};assert(!Scmi::ask(b,Scmi::SetLimits,++token,range,3,a) && b.setters==2);
        // The mistake of 27.3-0.0.3: 5 where the levels were meant, and no table.
        CpuDomain none;assert(!none.add(a,version) && none.why==Scmi::Short && !none.usable());
    }
    // Only a table that makes sense is used.
    {
        const auto good=[] {CpuDomain d;d.attributes=0xc2000000;d.count=5;for (unsigned i=0;i<5;i++) {d.khz[i]=400000+i*800000;d.index[i]=i;d.level[i]=i+7;}return d;};
        assert(good().usable());
        CpuDomain d=good();d.khz[2]=d.khz[1];assert(!d.usable());
        d=good();d.index[4]=0;assert(!d.usable());
        d=good();d.attributes=0x82000000;assert(!d.usable());
        d=good();d.left=1;assert(!d.usable());
        d=good();d.khz[4]=1900000;d.khz[3]=1800000;d.khz[2]=1700000;assert(!d.usable());
        d=good();d.count=3;assert(!d.usable());
    }
    // Somebody else's request is waited for, and never written over.
    {Box b;b.m[1]=0;b.held=40;assert(!Scmi::ask(b,Scmi::Version,1,nullptr,0,a) && a.w[0]==0x30000);}
    {Box b;b.m[1]=0;b.held=100000;assert(Scmi::ask(b,Scmi::Version,1,nullptr,0,a)==Scmi::Busy && !b.rings);}
    {Box b;b.m[1]=~0u;assert(Scmi::ask(b,Scmi::Version,1,nullptr,0,a)==Scmi::Broken && !b.rings);}
    // No answer, an error of the transport, an answer to something else, a refusal.
    {Box b;b.silent=true;assert(Scmi::ask(b,Scmi::Version,1,nullptr,0,a)==Scmi::Silent && !a.count && b.pauses==200);}
    {Box b;b.error=true;assert(Scmi::ask(b,Scmi::Version,1,nullptr,0,a)==Scmi::Broken);}
    {Box b;b.wrongHeader=true;assert(Scmi::ask(b,Scmi::Version,1,nullptr,0,a)==Scmi::Odd);}
    {Box b;b.status=-1;CpuDomain d;const unsigned who=0;assert(Scmi::ask(b,Scmi::Domain,1,&who,1,a)==Scmi::Denied && a.status==~0u && !d.describe(a) && d.why==Scmi::Denied);}
    // 4000 rounds of 16 additions in 16 us of the 19.2 MHz timer.
    assert(surface6::cpuMHz(4000,307,19200000)==4002 && !surface6::cpuMHz(4000,0,19200000));
    puts("PASS levels read in pages of both formats, a busy channel left alone, a level set only by the message for it");
}
