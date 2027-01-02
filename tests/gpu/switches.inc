// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The GPU's switches as SurfaceGPU.cpp has them (test_gpu.py puts them in), asked as sysctl(8) asks. What that sends was read in its source
// (apple-oss-distributions/system_cmds, sysctl/sysctl.c, parse(), case CTLTYPE_STRING: strlen(newvalstr)+1): text goes with the zero behind it, a number
// as four bytes. This test once left the zero out, by guess, and so passed what refused everybody in 27.3-1.0.17. A program may leave it out: both are taken.
#undef NDEBUG
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include "FarMemory.h"

struct sysctl_oid;
struct sysctl_req { const void *newptr; size_t newlen, taken; std::string out; };
static int give(sysctl_req *r,const void *from,size_t n) {r->out.append(static_cast<const char *>(from),n);return 0;}
static int take(sysctl_req *r,void *to,size_t n) {if (r->newlen-r->taken<n) return EINVAL;memcpy(to,static_cast<const char *>(r->newptr)+r->taken,n);r->taken+=n;return 0;}
#define SYSCTL_OUT(r,p,n) give(r,p,n)
#define SYSCTL_IN(r,p,n) take(r,p,n)
#define IOMallocData(n) malloc(n)
#define IOFreeData(p,n) free(p)
enum {CTLTYPE_INT=2,CTLTYPE_STRING=3,CTLFLAG_RW=0,CTLFLAG_RD=0,CTLFLAG_LOCKED=0};
struct Oid {int type;void *one;int two;int (*serve)(sysctl_oid *,void *,int,sysctl_req *);};
static std::map<std::string,Oid> all;
#define SYSCTL_OID_MANUAL(parent,number,name,kind,arg,most,serve,format,what) static const bool name##_=[] {all[#name]={kind,(void *)(arg),most,serve};return true;}()
namespace turnip {
static int priced=-1;
static void price(bool on) {priced=on;}
static size_t price(char *text,size_t room) {return size_t(snprintf(text,room,"on=%d",priced));}
}
#include "../../drivers/gpu/GpuEase.h"
#include "../../drivers/gpu/GpuOff.h"
namespace m7 { inline unsigned lineWish=0,mostWish=9,easeWish=0,offWished=300,offHand=0,offZero=0; inline int lineNow=0,offSteadyWished=1,offDarkWished=1; inline unsigned offNapWished=0; }
// switches

struct struct_wakes {uint32_t count,sum,most;};
static bool closed;                 // whether the zero goes with the text
static int ask(const char *name,const char *value,std::string *out=nullptr)
{
    const Oid &o=all.at(name);
    sysctl_req r{};
    const int number=value ? atoi(value):0;
    if (value && o.type==CTLTYPE_INT) {r.newptr=&number;r.newlen=sizeof(number);}
    if (value && o.type==CTLTYPE_STRING) {r.newptr=value;r.newlen=strlen(value)+closed;}
    const int err=o.serve(nullptr,o.one,o.two,&r);
    if (out) *out=r.out.c_str();
    return err;
}

int main()
{
    assert(all.size()==13);
    assert(!ask("surface_gpu_off_dark","0") && !m7::offDarkWished && ask("surface_gpu_off_dark","2")==EINVAL && !ask("surface_gpu_off_dark","1") && m7::offDarkWished==1);
    for (const char *us:{"50","180","250","0"}) assert(!ask("surface_gpu_off_nap",us) && m7::offNapWished==unsigned(atoi(us)));
    for (const char *wrong:{"1","49","251","-180"}) assert(ask("surface_gpu_off_nap",wrong)==EINVAL && !m7::offNapWished);
    std::string text;
    for (bool zero:{true,false}) {
    closed=zero;turnip::priced=-1;
    assert(!ask("surface_gpu_price","1",&text) && turnip::priced==1 && text=="on=-1");
    assert(!ask("surface_gpu_price",nullptr,&text) && text=="on=1" && turnip::priced==1);
    assert(!ask("surface_gpu_price","0") && turnip::priced==0);
    for (const char *wrong:{"2","","10","x"," 1"}) assert(ask("surface_gpu_price",wrong)==EINVAL && turnip::priced==0);
    assert(!ask("surface_gpu_far","2") && (m7::farLook&255)==2 && !ask("surface_gpu_far","8") && (m7::farLook&255)==8 && ask("surface_gpu_far","x")==EINVAL);
    }
    assert(!ask("surface_gpu_cache","1") && m7::cacheWish==1 && !ask("surface_gpu_cache","2") && m7::cacheWish==2 && ask("surface_gpu_cache","3")==EINVAL && m7::cacheWish==2);
    assert(!ask("surface_gpu_prefetch","1") && m7::prefetchWish==1 && ask("surface_gpu_prefetch","2")==EINVAL && !ask("surface_gpu_prefetch","0") && !m7::prefetchWish);
    assert(!ask("surface_gpu_interrupt","1") && m7::lineWish==1 && ask("surface_gpu_interrupt","2")==EINVAL);
    for (const char *row:{"1","4","9"}) assert(!ask("surface_gpu_most",row) && m7::mostWish==unsigned(atoi(row)));
    for (const char *wrong:{"0","10","-1"}) assert(ask("surface_gpu_most",wrong)==EINVAL && m7::mostWish==9);
    for (const char *percent:{"50","100","150","0"}) assert(!ask("surface_gpu_ease",percent) && m7::easeWish==unsigned(atoi(percent)));
    for (const char *wrong:{"1","49","151","-75"}) assert(ask("surface_gpu_ease",wrong)==EINVAL && !m7::easeWish);
    // Nobody has written it: it goes by itself (GpuOff.h, Self). A wrong word changes nothing, and a look neither.
    assert(ask("surface_gpu_off","3")==EINVAL && !ask("surface_gpu_off",nullptr) && !m7::offHand && !m7::offZero && m7::offWished==300);
    for (const char *us:{"1","2","100","300","20000","0"}) {m7::offZero=0;assert(!ask("surface_gpu_off",us) && m7::offWished==unsigned(atoi(us)) && m7::offZero==unsigned(!atoi(us)));}      // a 0 by hand begins anew (offReopen)
    for (const char *wrong:{"3","99","20001","-300"}) assert(ask("surface_gpu_off",wrong)==EINVAL && !m7::offWished && m7::offHand==1);
    assert(!ask("surface_gpu_off_steady","0") && !m7::offSteadyWished && ask("surface_gpu_off_steady","2")==EINVAL && !ask("surface_gpu_off_steady","1") && m7::offSteadyWished==1);
    // The longest text there is fits, with its zero.
    {
        using namespace m7;
        OffState s;
        memset(static_cast<void *>(&s),255,sizeof(s));s.wasDark=s.waiting=false;
        OffGate g;
        g.refused=g.refusedAt=~0u;
        for (auto &n:g.passed) n=~0u;
        OffNote::say(s,g,struct_wakes{~0u,~0u,~0u},~0u);
        assert(!ask("surface_gpu_offstate",nullptr,&text) && text.size()<OffNote::room+800-1 && text.find(" faultat=ffffffff quickus=")!=std::string::npos && text.find(" steadyms=")!=std::string::npos && text.rfind(" self=4294967295 effect=4294967295 offpercent=4294967295 offs=4294967295 noeffect=4294967295 again=4294967295 changes=4294967295 failed=4294967295")!=std::string::npos && text.rfind(" gone=0")+7==text.size() && text.find("which=ffffffff,ffffffff,ffffffff spoilt=4294967295 restms=")!=std::string::npos && text.find(" refusedat=ffffffff ")!=std::string::npos);
    }
    {
        using m7::PictureNote;
        for (uint32_t *v:{&PictureNote::why,&PictureNote::row,&PictureNote::base,&PictureNote::beat,&PictureNote::hold,&PictureNote::calls,&PictureNote::lifts,&PictureNote::raised,&PictureNote::lowered,
            &PictureNote::streams,&PictureNote::low,&PictureNote::votes,&PictureNote::vote,&PictureNote::voteMost,&PictureNote::lifted,&PictureNote::seen,&PictureNote::seenMost,&PictureNote::set,&PictureNote::setMost}) *v=~0u;
        for (unsigned k=0;k<4;k++) for (unsigned i=0;i<8;i++) PictureNote::in[k][i]=PictureNote::ends[k][i]=~0u-i;
        assert(!ask("surface_gpu_pictures",nullptr,&text) && text.size()<1200 && text.find(" full=4294967295,4294967294,")!=std::string::npos && text.find(" lowshared=4294967295,")!=std::string::npos &&
            text.find(" endslow=4294967295,")!=std::string::npos && text.rfind(",4294967288 lifted=")!=std::string::npos && text.rfind(" setmost=4294967295")+19==text.size());
    }
    puts("the GPU's switches take what sysctl(8) writes: ok");
}
