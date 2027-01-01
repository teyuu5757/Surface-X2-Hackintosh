// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Synthetic backing only. Model the observed SID, stream-table geometry,
// concatenated L1 and 128 MiB allocation without copying vendor memory.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#define M66_HOST 1
#include "../../platform/handoff/ProbePath.h"
#include "../../platform/handoff/WifiHandoff.h"

static M66Word parent[2048], leaf[2048], root[1024], l2[512], l3[512];
static _Alignas(8) unsigned regs[64];
static M66Record rec;
static unsigned reads,deny,mutate,expired;
static M66Word micros(void *ctx)
{
    assert(ctx==&rec);
    return expired && reads>=2 ? M66_BUDGET_US : 0;
}
static M66View view(void *ctx,M66Word pa,unsigned n,unsigned slot)
{
    assert(ctx==&rec);
    static const M66Word addresses[]={0x85000000,0x86000000,0x87000000,0x88000000,0x89000000};
    static const unsigned sizes[]={16384,16384,8192,4096,4096};
    static M66View tables[]={parent,leaf,root,l2,l3};
    assert(slot<5 && pa==addresses[slot] && n==sizes[slot]);
    if (deny==slot) {
        rec.v[M66_fault_kind]=0;
        rec.v[M66_fault_reason]=8;
        return NULL;
    }
    if (mutate && slot==2) leaf[2]^=1;
    ++reads;
    return tables[slot];
}
static void prepare(void)
{
    memset(&rec,0,sizeof(rec));
    reads=mutate=expired=0;
    deny=5;
    M66Word *v=rec.v;
    v[M66_magic]=M66_SIGNATURE; v[M66_phase]=1; v[M66_session]=123;
    v[M66_fabric]=255; v[M66_smmu]=M66_MMIO; v[M66_sid]=M66_SID;
    v[M66_segment]=4; v[M66_rid]=256; v[M66_device]=0x110717cb;
    v[M66_bar_lo]=0x78000004; v[M66_window]=0x3f0c801;
    v[M66_pool]=0xf0000000; v[M66_pool_bytes]=128<<20;
    regs[0]=0x801b; regs[1]=(8<<21)|20; regs[5]=18;
    regs[8]=regs[9]=13;
    regs[0x80/4]=0x85000000;
    regs[0x88/4]=(1<<16)|(8<<6)|19;
    regs[0x90/4]=0x84000008;
    parent[M66_SID>>8]=0x86000009;
    leaf[0]=13; leaf[2]=(1ULL<<51)|(2ULL<<48)|(1ULL<<38)|(24ULL<<32)|7;
    leaf[3]=0x87000000;
    root[3]=0x88000003;
    for (unsigned i=0;i<512;++i) l2[i]=(0xc0000000ULL+(i<<21))|0x7fd;
}
static unsigned sample(void)
{
    M66Io io={&rec,view,micros,0};
    unsigned original[64];
    memcpy(original,regs,sizeof(regs));
    unsigned result=M66Sample(rec.v,&io,regs);
    assert(!memcmp(regs,original,sizeof(regs)));
    rec.v[M66_result]=result;
    rec.v[127]=M66Crc(&rec);
    assert(M66Valid(&rec,1));
    return result;
}
int main(void)
{
    prepare();
    M6Ram ram={0};
    ram.probe=rec; ram.pool=rec.v[M66_pool]; ram.bytes=rec.v[M66_pool_bytes];
    M66Io io={&rec,view,micros,0};
    deny=2;
    parent[M66_SID>>8]=0;
    ram.attempts=1;
    M6EdgeSample(&ram,M6Before,&io,regs);
    M6EdgeSample(&ram,M6Retry,&io,regs);
    ram.attempts=2;
    M6EdgeSample(&ram,M6Before,&io,regs);
    parent[M66_SID>>8]=0x86000009;
    regs[0x98/4]=regs[0x9c/4]=150;
    M6EdgeSample(&ram,M6Exited,&io,regs);
    assert(M66Valid(&ram.exitProof,3) && ram.exitProof.v[M66_edges]==0x9d024202 &&
           ram.exitProof.v[M66_exit_info]==15 && (ram.exitProof.v[M66_cursors]>>27)==150 &&
           ram.exitProof.v[M66_ste3]==0x87000000 && reads==5);
    ram.attempts=4;
    M6EdgeSample(&ram,M6Before,&io,regs);
    assert(ram.exitProof.v[M66_edges]==0x9d024202 && reads==5);
    M66Word *v=rec.v;
    prepare(); deny=2;
    assert(sample()==M66_Denied && reads==2 && v[M66_root_bytes]==8192 && v[M66_ste_read]);
    assert(v[M66_fault_reason]==8 && !v[M66_checked] && v[M66_stable]);
    assert(v[M66_vmid]==7 && v[M66_idr0]&0x8000);
    prepare(); assert(sample()==M66_Identity && reads==4 && v[M66_checked]==126u*1024*1024);
    prepare(); l2[385]^=1<<21;
    assert(sample()==M66_NonIdentity && !v[M66_checked]);
    prepare(); l2[385]&=~64ULL; assert(sample()==M66_Permission);
    prepare(); l2[385]=0; assert(sample()==M66_Absent);
    prepare(); l2[385]=0x89000003;
    for (unsigned i=0;i<512;++i) l3[i]=(0xf0200000ULL+(i<<12))|0x7ff;
    assert(sample()==M66_Identity && reads==5);
    prepare(); root[3]=0x87000003; assert(sample()==M66_Denied && reads==3);
    prepare(); leaf[3]=0xf0000000; assert(sample()==M66_Denied && reads==2);
    prepare(); leaf[3]|=8; assert(sample()==M66_Unsupported && reads==2);
    prepare(); mutate=1; assert(sample()==M66_Changed && !v[M66_stable]);
    prepare(); expired=1; assert(sample()==M66_Budget && reads==2);
    prepare(); v[M66_sid]++; assert(sample()==M66_NoRoute && !reads);
    prepare(); v[M66_command]=4; assert(sample()==M66_NoRoute && !reads);
    prepare(); regs[9]=1; assert(sample()==M66_Inactive && !reads);
    prepare(); regs[0x88/4]=0xffffffff; assert(sample()==M66_BadConfig && !reads);
    prepare(); parent[M66_SID>>8]=0; assert(sample()==M66_NoLeaf && reads==1);
    prepare(); parent[M66_SID>>8]=0x86001009;
    assert(sample()==M66_Identity && v[M66_parent]==0x86001009 && v[M66_ste_address]==0x86000000);
    prepare(); parent[M66_SID>>8]=0x86000029; assert(sample()==M66_NoLeaf && reads==1);
    prepare(); parent[M66_SID>>8]=0x100000086000009ULL; assert(sample()==M66_NoLeaf && reads==1);
    prepare(); deny=1; assert(sample()==M66_SteDenied && reads==1);
    prepare(); deny=0; assert(sample()==M66_ParentDenied && !reads);
    prepare(); leaf[0]=11; assert(sample()==M66_OtherMode && reads==2);
    prepare(); deny=2;
    const M66Record before=rec;
    clock_t start=clock();
    for (unsigned i=0;i<10000;++i) { rec=before; reads=0; assert(sample()==M66_Denied && reads==2); }
    printf("r8 geometry, blocked root, sampler+CRC, 10000 runs: %.2f us/record\n",
           (double)(clock()-start)*1000000/CLOCKS_PER_SEC/10000);
    return 0;
}
