// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Read-only, target-specific M6.6 sampler shared by DarwinBoot and SurfaceSAM.
// Arm IHI 0070 G.a 5.2, 6.3. Do not use the snapshot to authorize DMA.
// No polling, command submission, PCI writes, arbitrary MMIO or RAM dumps.
#pragma once
#include "WifiRam.h"
#include "../../drivers/wifi/WifiRange.h"

typedef const volatile M66Word *M66View;
typedef struct {
    void *ctx;
    M66View (*view)(void *, M66Word, unsigned, unsigned);
    M66Word (*us)(void *);
    M66Word start;
} M66Io;
#define M66_BUDGET_US 20000u
#define M66_SID 0x40100u

#if defined(__aarch64__) && !defined(M66_HOST)
static inline void M66Cpu(M66Word *v)
{
#define M66_SYS(name,reg) __asm__ volatile("mrs %0, " #reg : "=r"(v[M66_##name]))
    M66_SYS(el,CurrentEL);
    v[M66_el] >>= 2;
    M66_SYS(frequency,cntfrq_el0);
    if (v[M66_el]==2) {
        M66_SYS(hcr,hcr_el2);
        M66_SYS(sctlr,sctlr_el2);
        M66_SYS(tcr,tcr_el2);
        M66_SYS(mair,mair_el2);
    } else if (v[M66_el]==1) {
        M66_SYS(sctlr,sctlr_el1);
        M66_SYS(tcr,tcr_el1);
        M66_SYS(mair,mair_el1);
    }
#undef M66_SYS
}
#endif

static inline void M66Barrier(void)
{
#if defined(__aarch64__)
    __asm__ volatile("dsb sy" ::: "memory");
#endif
}

static inline int M66Conflict(M66Word base,unsigned n,M66Word other,M66Word bytes)
{
    return bytes && base<other+bytes && other<base+n;
}

typedef struct {
    M66Word base[5];
    unsigned size[5];
    M66View va[5];
} M66Tables;
static inline M66View M66Table(M66Word *v,M66Io *io,M66Tables *t,
                               M66Word base,unsigned bytes,unsigned slot)
{
    const M66Word cmd=v[M66_cmdq];
    if (!bytes || (base&(bytes-1)) || base<0x80000000ULL || base>(1ULL<<40)-bytes ||
        M66Conflict(base,bytes,v[M66_pool],v[M66_pool_bytes]) ||
        M66Conflict(base,bytes,cmd&0x00ffffffffffffe0ULL,16ULL<<(cmd&31))) return 0;
    for (unsigned i=(slot==1 && !t->va[0]) ? 1 : 0;i<slot;++i)
        if (M66Conflict(base,bytes,t->base[i],t->size[i])) return 0;
    if (t->va[slot] && t->base[slot]==base && t->size[slot]==bytes) return t->va[slot];
    t->base[slot]=base;
    t->size[slot]=bytes;
    ++v[M66_tables];
    t->va[slot]=io->view(io->ctx,base,bytes,slot);
    if (!t->va[slot]) {
        v[M66_fault_pa]=base;
        v[M66_fault_bytes]=bytes;
    }
    return t->va[slot];
}

// Validate only the observed 40-bit, 4 KiB, level-1 Stage 2 format. Report
// the first differing or inaccessible span. Alternate IOVAs remain the job
// of WifiStage2, which does its own checks after the probe has finished.
static inline unsigned M66Walk(M66Word *v,M66Io *io,M66Tables *t)
{
    M66Word control=v[M66_ste2];
    v[M66_t0]=(control>>32)&63;
    v[M66_sl]=(control>>38)&3;
    v[M66_tg]=(control>>46)&3;
    v[M66_ps]=(control>>48)&7;
    v[M66_vmid]=control&65535;
    if ((v[M66_idr0]&9)!=9 || !(v[M66_idr5]&16) || (v[M66_idr5]&7)<2 ||
        (v[M66_idr5]&7)==7 || (v[M66_ste1]&((3ULL<<28)|(1ULL<<25))) ||
        ((control>>51)&3)!=1 || (control>>59) || v[M66_t0]!=24 || v[M66_sl]!=1 ||
        v[M66_tg]!=0 || v[M66_ps]!=2 || (v[M66_ste3]&~0xffffffe000ULL)) return M66_Unsupported;
    v[M66_root]=v[M66_ste3];
    v[M66_root_bytes]=8192;
    if (!v[M66_pool_bytes] || M6PoolSize((unsigned)v[M66_window])!=v[M66_pool_bytes] ||
        (((v[M66_window]>>16)&255)<<24)!=v[M66_pool]) return M66_NoPool;
    M66Word end=v[M66_pool]+v[M66_pool_bytes];
    for (M66Word bus=v[M66_pool]+M6_WIFI_CONTROL_BYTES;bus<end;) {
        M66Word at=v[M66_root];
        v[M66_iova]=bus;
        v[M66_l1]=v[M66_l2]=v[M66_l3]=0;
        v[M66_output]=v[M66_s2ap]=v[M66_af]=v[M66_attr]=0;
        for (unsigned l=1;l<=3;++l) {
            v[M66_level]=l;
            if (v[M66_tables]>=70 || io->us(io->ctx)-io->start>=M66_BUDGET_US) return M66_Budget;
            unsigned n=l==1?8192:4096, shift=39-9*l;
            M66View p=M66Table(v,io,t,at,n,l+1);
            if (!p) return M66_Denied;
            M66Word entry=p[(bus>>shift)&(n/8-1)];
            v[M66_l1+l-1]=entry;
            if (!(entry&1)) return M66_Absent;
            at=entry&0x0000fffffffff000ULL;
            if (at>=(1ULL<<40)) return M66_BadEntry;
            if (l<3 && (entry&2)) continue;
            M66Word mask=(1ULL<<shift)-1;
            if ((at&mask) || (l==3 && !(entry&2)) || (entry&(3ULL<<48))) return M66_BadEntry;
            v[M66_output]=at+(bus&mask);
            v[M66_s2ap]=(entry>>6)&3;
            v[M66_af]=(entry>>10)&1;
            v[M66_attr]=(entry>>2)&15;
            if (v[M66_s2ap]!=3 || (!v[M66_af] && ((control>>53)&9)!=1) ||
                v[M66_attr]<5 || !(v[M66_attr]&3) || ((entry>>8)&3)==1) return M66_Permission;
            if (v[M66_output]!=bus) return M66_NonIdentity;
            M66Word next=(bus|mask)+1;
            if (next>end) next=end;
            v[M66_checked]+=next-bus;
            bus=next;
            break;
        }
    }
    return M66_Identity;
}

static inline unsigned M66Stream(M66Word *v,M66Io *io)
{
    M66Tables t={{0},{0},{0}};
    unsigned cfg=(unsigned)v[M66_strcfg], fmt=(cfg>>16)&3, split=(cfg>>6)&31, width=cfg&63;
    unsigned qlog=(unsigned)(v[M66_cmdq]&31);
    if ((v[M66_idr1]&(1u<<28)) || fmt>1 || width<19 || width>20 ||
        (fmt && split!=6 && split!=8 && split!=10) ||
        ((v[M66_strtab]|v[M66_cmdq])&0xbf00000000000000ULL) ||
        qlog<2 || qlog>19 || qlog>((v[M66_idr1]>>21)&31)) return M66_BadConfig;
    M66Word base=v[M66_strtab]&0x00ffffffffffffc0ULL;
    unsigned bytes=fmt ? 8u<<(width-split) : 64u<<width;
    unsigned index=M66_SID;
    M66View parent=0;
    if (fmt) {
        parent=M66Table(v,io,&t,base,bytes,0);
        if (!parent) return M66_ParentDenied;
        parent+=index>>split;
        v[M66_parent]=*parent;
        unsigned span=(unsigned)(v[M66_parent]&31);
        index&=(1u<<split)-1;
        if (!span || span>split+1 || index>=(1u<<(span-1)) ||
            (v[M66_parent]&0xff00000000000020ULL)) return M66_NoLeaf;
        bytes=32u<<span;
        base=M6LeafBase(v[M66_parent]);
    }
    // Limit a linear table to a single audited page for the target SID.
    if (!fmt) {
        if ((base&(bytes-1)) || base<0x80000000ULL || base>(1ULL<<40)-bytes) return M66_BadConfig;
        // Keep the complete table excluded from every subsequent walk.
        t.base[0]=base;
        t.size[0]=bytes;
        base+=(index>>6)*4096ULL;
        index&=63;
        bytes=4096;
    }
    v[M66_ste_address]=base+index*64;
    M66View leaf=M66Table(v,io,&t,base,bytes,1);
    if (!leaf) return M66_SteDenied;
    leaf+=index*8;
    for (unsigned i=0;i<8;++i) v[M66_ste0+i]=leaf[i];
    v[M66_ste_read]=1;
    unsigned result=(v[M66_ste0]&15)==13 ? M66Walk(v,io,&t) : (unsigned)M66_OtherMode;
    M66Barrier();
    if (parent && *parent!=v[M66_parent]) return M66_Changed;
    for (unsigned i=0;i<8;++i) if (v[M66_ste0+i]!=leaf[i]) return M66_Changed;
    return result;
}

static inline unsigned M66Sample(M66Word *v,M66Io *io,const volatile unsigned *regs)
{
    if (!regs || (v[M66_fabric]&31)!=31 || v[M66_smmu]!=M66_MMIO ||
        v[M66_sid]!=M66_SID || v[M66_segment]!=4 || v[M66_rid]!=256 ||
        v[M66_device]!=0x110717cb || (v[M66_command]&7) || v[M66_pm]!=0 ||
        !M6WifiSlot((unsigned)v[M66_bar_lo],(unsigned)v[M66_bar_hi])) return M66_NoRoute;
    if (io->us(io->ctx)-io->start>=M66_BUDGET_US) return M66_Budget;
#define M66_REG(off) regs[(off)/4]
#define M66_PAIR(off) (*(const volatile M66Word *)(regs+(off)/4))
    v[M66_idr0]=M66_REG(0); v[M66_idr1]=M66_REG(4); v[M66_idr5]=M66_REG(20);
    v[M66_cr0]=M66_REG(0x20); v[M66_ack]=M66_REG(0x24); v[M66_gbpa]=M66_REG(0x44);
    v[M66_gerror]=M66_REG(0x60); v[M66_gerrorn]=M66_REG(0x64);
    v[M66_strtab]=M66_PAIR(0x80); v[M66_strcfg]=M66_REG(0x88);
    v[M66_cmdq]=M66_PAIR(0x90); v[M66_producer]=M66_REG(0x98); v[M66_consumer]=M66_REG(0x9c);
    M66Barrier();
    v[M66_mmio_checked]=1;
    if ((v[M66_idr1]&63)!=20 || v[M66_idr0]==0xffffffff || v[M66_idr5]==0xffffffff ||
        v[M66_cr0]==0xffffffff || !(v[M66_cr0]&1) || v[M66_cr0]!=v[M66_ack] ||
        (v[M66_gbpa]>>31) || ((v[M66_gerror]^v[M66_gerrorn])&0x1ff)) return M66_Inactive;
    unsigned result=M66Stream(v,io);
    M66Barrier();
    if (v[M66_strtab]!=M66_PAIR(0x80) || v[M66_strcfg]!=M66_REG(0x88) ||
        v[M66_cmdq]!=M66_PAIR(0x90) || v[M66_cr0]!=M66_REG(0x20) ||
        v[M66_ack]!=M66_REG(0x24) || result==M66_Changed) return M66_Changed;
    v[M66_stable]=1;
    return result;
#undef M66_PAIR
#undef M66_REG
}
