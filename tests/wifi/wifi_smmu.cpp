// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>
#include "../../platform/handoff/WifiRam.h"
#include "../../drivers/wifi/WifiSmmu.h"
namespace {
constexpr uint64_t PA=0xf0000000, B=0x84000000, L=0x89000000, Q=0x8a000000;
constexpr unsigned pool=128u<<20, sid=0x40100;
struct Model {
    uint64_t regs[32]{}, queue[512]{}, cd[8]{};
    std::vector<uint64_t> root,leaf,cpu;
    unsigned expected=0xfffe, pubs=0, polls=0, stuck=0, fault=0, busy=0, denied=0, writes=0;
    bool liveDevice=false;
    const M6Ram *policy=nullptr;
    unsigned split;
    uint32_t r32(unsigned off) const { return uint32_t(regs[off>>3]>>(32*((off>>2)&1))); }
    void set(unsigned off,uint32_t v) {
        auto s=32*((off>>2)&1); auto &a=regs[off>>3];
        a=(a & ~(uint64_t(0xffffffff)<<s))|(uint64_t(v)<<s);
    }
    uint64_t r64(unsigned off) const { return regs[off>>3]; }
    explicit Model(unsigned n=8):root(n?(1u<<(20-n)):(8u<<20)),leaf(8192),cpu(1u<<18),split(n) {
        set(0,0x0800101a); set(4,(8<<21)|20|(1<<27)); set(20,0x14);
        set(0x20,13); set(0x24,13); set(0x44,1<<20);
        regs[0x80>>3]=B; regs[0x90>>3]=Q|2; set(0x88,n?(65536|(n<<6)|20):20);
        set(0x98,3); set(0x9c,3);
        if (n) root[sid>>n]=L|(n+1);
        ste()[0]=1;
        ste()[8]=1;
    }
    uint64_t *ste() {
        return split ? leaf.data()+8*(sid&((1u<<split)-1)) : root.data()+8*sid;
    }
    bool quiet() { return !liveDevice && (!busy || pubs<busy); }
    void pause() { ++polls; }
    bool allowed(uint64_t p,unsigned n) {
        return readable(p,n) && (!policy || M6RamAllows(policy,p,n,1ULL<<32,12ULL<<30));
    }
    bool readable(uint64_t p,unsigned n) {
        if (policy && M6CheckRam(policy,p,n,1ULL<<32,12ULL<<30,0).reason) return false;
        return (p!=denied && (M6Inside(p,n,B,root.size()*8) || M6Inside(p,n,L,65536) ||
                M6Inside(p,n,Q,sizeof(queue)) || M6Inside(p,n,Q+4096,64)));
    }
    uint64_t *map(uint64_t p,unsigned n,bool write=true) {
        if (write ? !allowed(p,n) : !readable(p,n)) return nullptr;
        if (p==Q) return queue;
        if (p==Q+4096) return cd;
        if (p>=L) return leaf.data()+(p-L)/8;
        return root.data()+(p-B)/8;
    }
    uint64_t *view(uint64_t p,unsigned n,unsigned) { return map(p,n,false); }
    void clean(volatile uint64_t *,unsigned) { ++writes; }
    void submit(unsigned index) {
        unsigned prev=r32(0x98), count=1u<<(r64(0x90)&31);
        assert(quiet() && prev==r32(0x9c) && index==((prev+3)&(2*count-1)));
        assert(queue[2*(prev&(count-1))]==((uint64_t(sid)<<32)|3));
        assert(queue[2*((prev+1)&(count-1))]==((uint64_t(expected)<<48)|17));
        assert(queue[2*((prev+2)&(count-1))]==0x46);
        set(0x98,index); ++pubs;
        if (fault==pubs) set(0x9c,prev|(1<<24));
        else if (stuck!=pubs) set(0x9c,index);
    }
};

// Measured PCI4 layout and previous STE type. Translation tables are synthetic.
// Assert that both STE and all page-table mappings stay read-only.
struct Stage2Model : Model {
    static constexpr uint64_t R=0x98000000, D=R+0x10000, T=D+0x10000;
    static constexpr uint64_t normal=0x4fd; // AF, S2AP=RW, inner/outer WB, block
    std::vector<uint64_t> pages;
    unsigned maps=0, wr=0, queueMaps=0, alter=0;
    Stage2Model():pages(0x80000/8) {
        set(0,r32(0)|1);
        set(20,0x74);
        set(0x88,65536|(8<<6)|19);
        regs[0x90>>3]=Q|8;
        ste()[0]=13;
        ste()[2]=(1ULL<<51)|(2ULL<<48)|(1ULL<<38)|(32ULL<<32)|1;
        ste()[3]=R;
        slot(R,3)=0xc0000000|normal;
    }
    uint64_t &slot(uint64_t a,unsigned i) { return pages.at((a-R)/8+i); }
    uint64_t *map(uint64_t p,unsigned n,bool write=true) {
        if (write) ++wr;
        if (p==Q) ++queueMaps;
        return Model::map(p,n,write);
    }
    uint64_t *view(uint64_t p,unsigned n,unsigned index) {
        assert(index<4);
        if (p==B+(sid>>8)*8 || p==L) return Model::view(p,n,index);
        if (!M6Inside(p,n,R,pages.size()*8) || p==denied) return nullptr;
        if (++maps==alter) slot(R,3)=0;
        return pages.data()+(p-R)/8;
    }
    void blocks(uint64_t bus) {
        slot(R,3)=0;
        slot(R,bus>>30)=D|3;
        for (unsigned i=1;i<64;++i)
            slot(D,((bus>>21)&511)+i)=(PA+(i<<21))|normal;
    }
    void smallPages(unsigned tg) {
        const unsigned g=tg==0?12:tg==1?16:14;
        const unsigned shift=g*2-3;
        const unsigned entries=1u<<(g-3);
        ste()[2]=(1ULL<<51)|(2ULL<<48)|(uint64_t(tg)<<46)|(1ULL<<38)|(32ULL<<32)|1;
        slot(R,3)=0;
        if (g==12) slot(R,3)=D|3;
        for (unsigned off=2u<<20;off<pool;off+=1u<<g) {
            uint64_t pa=PA+off;
            unsigned i=(pa>>shift)&(entries-1), j=(pa>>g)&(entries-1);
            uint64_t ptr=T+(((pa>>shift)-(PA>>shift))<<g);
            slot(g==12?D:R,i)=ptr|3;
            slot(ptr,j)=pa|normal|2;
        }
    }
    void untouched() {
        assert(!wr && !queueMaps && !writes && !pubs && !polls);
    }
};
// r9 geometry, synthetic queue, stream table and firmware handoff only.
// The reserved root has no backing store in the test.
struct Binding : Model {
    M6Ram hand{};
    static constexpr uint64_t reserved=0x85370000;
    unsigned wr=0,rootRequests=0,corrupt=0,wideAt=0;
    Binding() {
        set(0,0x080e723b); set(4,0x0e739814); set(20,0x600012);
        set(0x88,0x10213); regs[0x90>>3]=Q|8; set(0x98,254); set(0x9c,254);
        ste()[0]=13; ste()[1]=0x201f00000000ULL;
        ste()[2]=0x064a255800000003ULL; ste()[3]=reserved+0x26000;
        ste()[8]=13; ste()[10]=0xfffe; ste()[11]=reserved;
        hand.magic=M6_RAM_MAGIC; hand.sealed=hand.count=1; hand.attempts=2;
        hand.pool=PA; hand.bytes=pool;
        hand.count=3;
        hand.finalCount=4; hand.finalMap[0]={reserved,0xa20000,0,0};
        hand.runs[0]={L,16384,M6BootData,M6RamRW};
        hand.runs[1]={Q,4096,M6BootData,M6RamRW};
        hand.runs[2]={PA,pool,M6BootData,M6RamRW};
        for (unsigned j=0;j<3;++j) {
            hand.finalMap[j+1]=hand.runs[j];
            hand.finalMap[j+1].access=0;
        }
        auto *e=hand.probe.v;
        e[M66_magic]=M66_SIGNATURE; e[M66_phase]=1; e[M66_session]=8;
        e[M66_pool]=PA; e[M66_pool_bytes]=pool; e[M66_el]=2;
        e[M66_stable]=e[M66_mmio_checked]=e[M66_iort_policy]=1;
        e[M66_fabric]=255; e[M66_segment]=4; e[M66_ecam]=0x780000000ULL;
        e[M66_rid]=256; e[M66_device]=0x110717cb; e[M66_smmu]=0x15480000;
        e[M66_sid]=sid; e[M66_sid_start]=0x40000; e[M66_rid_count]=65536;
        e[M66_strtab]=B; e[M66_strcfg]=0x10213; e[M66_cmdq]=Q|8;
        e[M66_cr0]=e[M66_ack]=13; e[M66_idr0]=r32(0); e[M66_idr1]=r32(4); e[M66_idr5]=r32(20);
        hand.exitProof=hand.probe;
        auto *x=hand.exitProof.v;
        x[M66_phase]=3; x[M66_final_attempt]=2; x[M66_ste_read]=1; x[M66_parent]=L|9;
        x[M66_ste_address]=L; x[M66_producer]=x[M66_consumer]=254;
        x[M66_exit_info]=15; x[M66_edges]=0x9d024202;
        memcpy(x+M66_ste0,ste(),64);
        seal();
    }
    void seal() {
        hand.probe.v[127]=M66Crc(&hand.probe);
        hand.exitProof.v[M66_efi_crc]=hand.probe.v[127];
        hand.exitProof.v[127]=M66Crc(&hand.exitProof);
    }
    uint64_t *map(uint64_t p,unsigned n,bool write=true) {
        if (write) { assert((p==Q && n==4096) || (p==L && n==64)); ++wr; }
        return Model::map(p,n,write);
    }
    uint64_t *view(uint64_t p,unsigned n,unsigned) {
        if (M6Inside(p,n,reserved,0xa20000)) { ++rootRequests; return nullptr; }
        return Model::map(p,n,false);
    }
    void submit(unsigned index) {
        unsigned prev=r32(0x98);
        assert(quiet() && prev==r32(0x9c) && index==((prev+3)&511));
        bool wide=wideAt&(1u<<pubs);
        assert(queue[2*(prev&255)]==((uint64_t(sid)<<32)|(wide?4:3)));
        assert(queue[2*(prev&255)+1]==(wide?7:1));
        assert(queue[2*((prev+1)&255)]==((0xfffdULL<<32)|0x28));
        assert(queue[2*((prev+2)&255)]==0x46);
        ++pubs; set(0x98,index);
        if (fault==pubs) set(0x9c,prev|(1<<24));
        else if (stuck!=pubs) set(0x9c,index);
        if (corrupt==pubs) cpu[1025]^=1;
    }
};
struct Shared : Binding {
    unsigned scans=0;
    bool race=false;
    Shared() {
        wideAt=1|(1<<4);
        for (unsigned i=hand.count++;i;--i) hand.runs[i]=hand.runs[i-1];
        for (unsigned i=hand.finalCount++;i;--i) hand.finalMap[i]=hand.finalMap[i-1];
        hand.runs[0]={B,16384,M6BootData,M6RamRW};
        hand.runs[1].access=M6RamRO;
        hand.finalMap[0]={B,16384,M6BootData,0};
        assert(M6RamValid(&hand,PA,pool,1ULL<<32,12ULL<<30));
        root[2]=L|9;
        root[3]=(L+4096)|9;
        hand.exitProof.v[M66_parent]=root[sid>>8]=(L+8192)|9;
        for (unsigned i=2;i<256;++i) leaf[i*8+7]=0xaa0000+i;
        seal();
        policy=&hand;
    }
    uint64_t *map(uint64_t p,unsigned n,bool write=true) {
        if (write) { assert((p==Q && n==4096) || (p==B+(sid>>8)*8 && n==8)); ++wr; }
        return Model::map(p,n,write);
    }
    uint64_t *view(uint64_t p,unsigned n,unsigned slot) {
        if (p==B && n==16384 && ++scans==2 && race) root[3]=L|9;
        return Binding::view(p,n,slot);
    }
};
// The disk was there first (platform/Shared.h, SmmuTurn): it has a branch in memory that this driver may not read, and has moved the queue.
static void diskFirst() {
    constexpr uint64_t disk=0x345678000ULL;
    for (unsigned i=0;i<4;++i) {
        Shared m;
        M6Smmu d{};
        m.root[0x501]=disk|9;
        m.set(0x98,263&511); m.set(0x9c,263&511);
        d.left=i==1 ? ~0u : i==2 ? 260 : 263;
        d.other=i==3 ? 0 : disk;
        const auto directory=m.root;
        const bool ok=d.install(m,m.cpu.data(),PA,pool,&m.hand);
        if (i) { assert(!ok && !m.pubs && !d.dirty && m.root==directory); continue; }
        assert(ok && d.valid(m) && m.root[0x501]==(disk|9) && m.root[sid>>8]==((PA+M6Private::copyAt)|9) && d.managed.tag==0xfffd);
        assert(d.restore(m) && m.root==directory);
    }
}
static void aliasTests() {
    for (unsigned span=1;span<=11;++span) {
        unsigned bytes=32u<<span;
        assert(M6LeafBase((L+bytes-64)|span)==L);
        assert(!M6LeafBase(L|span|32));
    }
    for (unsigned i=0;i<7;++i) {
        Shared m;
        M6Smmu d{};
        if (i==1) for (unsigned j=0;j<2048;++j) if (j!=(sid>>8)) m.root[j]=L|9;
        if (i==2) { m.root[2]=0; m.root[3]=(L+4096)|7; }
        if (i==3) m.corrupt=3;
        if (i==4) m.stuck=1;
        if (i==5) m.race=true;
        if (i==6) m.hand.runs[0].access=M6RamRO;
        const auto directory=m.root,leaf=m.leaf;
        bool ok=d.install(m,m.cpu.data(),PA,pool,&m.hand);
        assert(m.leaf==leaf && !d.existing.mode);
        if (i==5 || i==6) {
            assert(!ok && !m.pubs && !d.dirty);
            assert(d.managed.detail==(i==5?M6Private::DirectoryMoved:M6Private::NoParentWrite));
            continue;
        }
        assert(m.root[sid>>8]==((PA+M6Private::copyAt)|9) && d.managed.redirected);
        for (unsigned j=0;j<2048;++j) if (j!=(sid>>8)) assert(m.root[j]==directory[j]);
        if (i==4) {
            assert(!ok && !d.restore(m) && d.dirty && !d.live && m.pubs==1);
            assert(!d.managed.copy[0] && m.leaf==leaf);
            continue;
        }
        assert(m.pubs==3 && m.wr==2 && d.managed.passes==2);
        assert(d.managed.shared==(i==1?2047u:i==2?1u:2u));
        assert(d.managed.unique==(i==2?2u:1u) && d.managed.links==2);
        assert(d.managed.rounded==(!i || i==3?2u:1u));
        for (unsigned j=8;j<2048;++j) assert(d.managed.copy[j]==leaf[j]);
        if (i==3) assert(!ok && !d.live && d.dirty);
        else {
            assert(ok && d.valid(m) && d.live && d.managed.copy[3]==PA && d.synced==3);
            m.leaf[2047]^=1; assert(!d.valid(m)); m.leaf[2047]^=1;
            // Another driver puts commands into the queue: not while they wait, and as before once they are done. Restoring goes on there.
            const unsigned next=(m.r32(0x98)+9)&511;
            m.set(0x98,next); assert(!d.valid(m));
            m.set(0x9c,next|(1<<24)); assert(!d.valid(m));
            m.set(0x9c,next); assert(d.valid(m) && d.prod==next);
            m.set(0x98,(next+3)&511); m.set(0x9c,(next+3)&511);
        }
        assert(d.restore(m) && !d.managed.redirected && !d.live && !d.dirty);
        assert(m.pubs==5 && m.root==directory && m.leaf==leaf);
    }
    for (unsigned i=0;i<8;++i) {
        Binding m;
        M6Smmu d{};
        unsigned reason=0;
        switch (i) {
        case 0:m.root[1]=(L+0x5000)|9;break;
        case 1:m.root[1]=B|9;reason=M6Private::HitsDirectory;break;
        case 2:m.root[1]=Q|7;reason=M6Private::HitsQueue;break;
        case 3:m.root[1]=PA|9;reason=M6Private::HitsPool;break;
        case 4:m.root[1]=9;reason=M6Private::NullLeaf;break;
        case 5:m.root[1]=L|0x29;reason=M6Private::BadAddress;break;
        case 6:m.ste()[11]=PA+4096;reason=M6Private::PeerRoot;break;
        case 7:m.root[1]=L|10;reason=M6Private::BadSpan;break;
        }
        const auto directory=m.root,leaf=m.leaf;
        bool ok=d.install(m,m.cpu.data(),PA,pool,&m.hand);
        if (!i) {
            assert(ok && !d.managed.copy && d.managed.rounded==1 && d.managed.firstOffset==4096);
            assert(d.restore(m) && m.pubs==6);
        } else {
            assert(!ok && !m.pubs && !d.dirty && d.managed.detail==reason);
            assert(d.managed.index==(i==6?sid>>8:1) && d.managed.slot==(i==6?1:256));
        }
        assert(m.root==directory && m.leaf==leaf);
    }
}
// Independently walk the published S2 descriptors as a 40-bit input table.
// Exercise every aligned placement, including pools at 1 GiB boundaries.
static void identityTests() {
    struct Tables {
        uint64_t base;
        uint64_t *words;
        uint64_t *view(uint64_t pa,unsigned n,unsigned) {
            assert((pa==base && n==8192) || (pa==base+8192 && n==4096));
            return words+(pa-base)/8;
        }
    };
    for (unsigned size:{32u<<20,64u<<20,128u<<20}) {
        for (uint64_t pa=0x90000000;pa+size<=0xff000000;pa+=size) {
            Binding m;
            M6Smmu d{};
            auto &h=m.hand;
            h.pool=h.probe.v[M66_pool]=h.exitProof.v[M66_pool]=pa;
            h.bytes=h.probe.v[M66_pool_bytes]=h.exitProof.v[M66_pool_bytes]=size;
            h.runs[2].base=h.finalMap[3].base=pa;
            h.runs[2].bytes=h.finalMap[3].bytes=size;
            m.seal();
            assert(d.install(m,m.cpu.data(),pa,size,&h) && d.dmaBase()==pa);
            Tables tables{pa,m.cpu.data()};
            M6Stage2 walk{};
            M6Stage2::Cache cache{};
            assert(!walk.parse(m.ste(),m.r32(0),m.r32(20)));
            for (uint64_t bus=0;bus<1ULL<<32;bus+=2u<<20) {
                M6Stage2::Span span{};
                auto result=walk.lookup(tables,cache,bus,span);
                if (bus>=pa+(2u<<20) && bus<pa+size) {
                    assert(!result && span.pa==bus && span.length==2u<<20 && span.attr==15);
                    assert(d.managed.covers(bus,span.length));
                } else {
                    assert(result==M6Stage2::Absent && !d.managed.covers(bus,1));
                }
            }
            assert(d.restore(m) && d.undo==1);
        }
    }
}
static void privateTests() {
    identityTests();
    for (unsigned i=0;i<26;++i) {
        Binding m;
        M6Smmu d{};
        auto &h=m.hand;
        auto *x=h.exitProof.v;
        switch (i) {
        case 1:h.probe.v[M66_iort_policy]=2;break;
        case 2:h.probe.v[M66_iort_policy]=3;break;
        case 3:x[M66_session]++;break;
        case 4:x[M66_edges]^=1ULL<<24;break;
        case 5:x[M66_exit_info]=7;break;
        case 6:x[M66_ste2]++;break;
        case 7:x[M66_parent]++;break;
        case 8:x[M66_producer]++;break;
        case 9:m.denied=Q;break;
        case 10:m.root[2]=L|9;break;
        case 11:h.finalMap[0].bytes-=4096;break;
        case 12:m.ste()[2]^=1ULL<<56; x[M66_ste2]=m.ste()[2]; break;
        case 13:h.finalMap[0].kind=M6Runtime;break;
        case 14:m.liveDevice=true;break;
        case 15:for (unsigned j=1;j<=32;++j) { m.ste()[8*j]=13; m.ste()[8*j+2]=0xffff-j; } break;
        case 16:m.ste()[11]=PA;break;
        case 17:m.cpu[1024]=1;break;
        case 18:m.stuck=1;break;
        case 19:m.fault=2;break;
        case 20:m.corrupt=3;break;
        case 21:h.runs[2].access=M6RamRO;break;
        case 23:h.runs[0].access=M6RamRO;break;
        case 24:h.runs[1].access=M6RamRO;break;
        case 25:h.finalAttributes[2]=0x20000;break;
        }
        m.seal();
        if (i==22) x[127]^=1;
        const auto directory=m.root, leaf=m.leaf;
        bool ok=d.install(m,m.cpu.data(),PA,pool,&h);
        assert(m.root==directory && !memcmp(m.ste()+8,leaf.data()+8,leaf.size()*8-64));
        if (!i) {
            assert(ok && d.live && d.dirty && d.checked && d.synced==3 && d.valid(m));
            assert(m.pubs==3 && m.wr==2 && m.rootRequests==1 && !d.existing.mode);
            assert(d.managed.state==M6Private::Published && d.managed.passes==2 &&
                   d.managed.flags==127 && d.managed.tag==0xfffd && d.managed.links==2);
            assert(d.dmaBase()==PA && m.ste()[3]==PA && (m.ste()[2]&65535)==0xfffd);
            for (unsigned j=0;j<1024;++j) assert(m.cpu[j]==(j==(PA>>30) ? PA+8192+3 : 0));
            for (unsigned j=0;j<512;++j)
                assert(m.cpu[1024+j]==(j>384 && j<448 ? (PA+((j-384)<<21))|0x00400000000007fdULL : 0));
            assert(d.managed.covers(PA+(2<<20),pool-(2<<20)));
            assert(!d.managed.covers(PA,1) && !d.managed.covers(PA+pool-1,2));
            assert(!d.managed.covers(0x40200000,512u<<10));
            m.cpu[1024+384]=1; assert(!d.valid(m)); m.cpu[1024+384]=0;
            m.cpu[1024+386]^=1;
            assert(!d.managed.covers(PA+(4<<20)-32,64) && !d.valid(m));
            m.cpu[1024+386]^=1;
            m.liveDevice=true; assert(!d.restore(m)); m.liveDevice=false;
            assert(d.restore(m) && d.undo==1 && m.pubs==6 && !d.dirty && !d.live);
        } else if (i==18 || i==19) {
            assert(!ok && !d.live && d.dirty && !d.restore(m) && d.undo==2 && !m.ste()[0]);
            continue;
        } else if (i==20) {
            assert(!ok && !d.live && d.dirty && d.restore(m) && d.undo==1 && m.pubs==6);
        } else {
            assert(!ok && !d.dirty && !d.live && !m.pubs && d.restore(m));
        }
        assert(m.leaf==leaf);
    }
}

static void reuseTests() {
    for (unsigned t=0;t<10;++t) {
        Stage2Model m;
        M6Smmu d{};
        uint64_t bus=PA;
        unsigned size=pool;
        switch(t) {
        case 1:bus=0x60000000; m.blocks(bus);break;
        case 2:m.blocks(PA);break;
        case 3:case 4:case 5:m.smallPages(t-3);break;
        case 6:m.ste()[2]^=(32ULL^24ULL)<<32;break; // 40-bit IPA, concatenated L1
        case 7:m.ste()[2]^=(3ULL<<38)|((32ULL^16ULL)<<32); m.slot(m.R,3)=0;
               m.slot(m.R,0)=m.D|3; m.slot(m.D,3)=0xc0000000|m.normal; break;
        case 8:m.blocks(0x60000000); m.slot(m.R,3)=0xc0000000|m.normal;break;
        case 9:bus=0;size=32u<<20;m.blocks(bus);m.denied=Q;break;
        }
        const auto root=m.root, leaf=m.leaf, pages=m.pages;
        assert(d.install(m,m.cpu.data(),PA,size) && d.step==10 && d.checked && d.live);
        assert(d.dmaBase()==bus && d.existing.mode==(bus==PA?1u:2u));
        assert(d.existing.verified==size-M6Smmu::block && !d.synced && !d.dirty);
        assert(!d.ring && d.previous==13 && d.blocks==size/M6Smmu::block-1);
        assert(d.valid(m) && d.valid(m) && d.existing.checks==3);
        assert(d.restore(m) && !d.live && !d.undo && root==m.root && leaf==m.leaf && pages==m.pages);
        m.untouched();
    }
    for (unsigned t=0;t<27;++t) {
        Stage2Model m;
        M6Smmu d{};
        switch (t) {
        case 0:m.set(0,m.r32(0)&~1);break;
        case 1:m.ste()[2]&=~(1ULL<<51);break;
        case 2:m.ste()[2]|=1ULL<<52;break;
        case 3:m.ste()[2]|=1ULL<<60;break;
        case 4:m.ste()[3]=Q;break;
        case 5:m.ste()[3]=PA;break;
        case 6:m.ste()[3]=L;break;
        case 7:m.ste()[3]=B;break;
        case 8:m.ste()[3]=m.R+16;break;
        case 9:m.ste()[3]|=8;break;
        case 10:m.ste()[1]=1ULL<<28;break;
        case 11:m.denied=m.R;break;
        case 12:m.slot(m.R,3)=m.R|3;break;
        case 13:m.slot(m.R,3)=3;break;
        case 14:m.slot(m.R,3)&=~128ULL;break;
        case 15:m.slot(m.R,3)&=~64ULL;break;
        case 16:m.slot(m.R,3)&=~1024ULL;break;
        case 17:m.slot(m.R,3)&=~60ULL;break;
        case 18:m.slot(m.R,3)|=0x200000;break;
        case 19:m.blocks(0x60000000);m.slot(m.D,256+63)=0;break;
        case 20:m.blocks(0x60000000);m.slot(m.D,256+32)^=0x200000;break;
        case 21:m.smallPages(0);m.slot(m.T+63*4096,511)=0;break;
        case 22:m.alter=2;break;
        case 23:m.ste()[2]|=3ULL<<38;break;
        case 24:m.slot(m.R,3)=0;break;
        case 25:m.blocks(PA);m.slot(m.D,384+2)^=8;break;
        case 26:m.ste()[1]|=1ULL<<25;break;
        }
        auto leaf=m.leaf;
        assert(!d.install(m,m.cpu.data(),PA,pool));
        assert(!d.live && !d.checked && !d.dirty && d.existing.error && d.step==5);
        assert(m.leaf==leaf && d.restore(m));
        m.untouched();
    }
    for (unsigned t=0;t<5;++t) {
        Stage2Model m;
        M6Smmu d{};
        assert(d.install(m,m.cpu.data(),PA,pool));
        switch(t) {
        case 0:m.ste()[2]^=1;break;
        case 1:m.slot(m.R,3)=0;break;
        case 2:m.root[sid>>8]=0;break;
        case 3:m.set(0x9c,7);break;
        case 4:m.liveDevice=true;break;
        }
        assert(!d.valid(m) && !d.live && !d.checked && d.existing.error);
        assert(d.restore(m));
        m.untouched();
    }
}
void success(unsigned split,bool fresh,bool existing=false) {
    Model m(split); M6Smmu d{};
    if (fresh) m.root[sid>>split]=0;
    if (existing) { m.ste()[0]=(Q+4096)|11; m.cd[0]=0x1234000080000000ULL; }
    auto before=m.root,other=m.leaf;
    assert(d.install(m,m.cpu.data(),PA,pool) && d.valid(m) && d.step==10 && d.live);
    assert(d.synced==(fresh?1u:2u) && d.blocks==63);
    assert(d.entry[0]==(PA|11) && d.entry[1]==0x3000080000d6ULL);
    assert((m.cpu[0]>>48)==0xfffe && m.cpu[1]==PA+4096 && m.cpu[3]==0xff);
    assert(m.cpu[513]==PA+8192+3 && !m.cpu[512] && !m.cpu[514]);
    for (unsigned i=0;i<512;i++) {
        uint64_t pte=m.cpu[1024+i];
        if (!i || i>=64) assert(!pte);
        else assert(pte==((PA+i*M6Smmu::block)|0x0060000000000f41ULL));
    }
    assert(!d.install(m,m.cpu.data(),PA,pool));
    m.liveDevice=true; assert(!d.restore(m) && d.undo==2);
    m.liveDevice=false;
    assert(d.restore(m) && d.undo==1 && !d.live && !d.dirty);
    assert(m.root==before && other==m.leaf);
}
}
int main() {
    reuseTests();
    privateTests();
    aliasTests();
    diskFirst();
    assert(M6WifiPayload(PA+M6Smmu::block,pool-M6Smmu::block,PA,pool));
    assert(!M6WifiPayload(PA+4096,64,PA,pool));
    assert(!M6WifiPayload(PA+pool-1,2,PA,pool));
    assert(!M6WifiPayload(PA+pool-1,~0ULL,PA,pool));
    success(0,false);
    for (unsigned bits:{8u,16u}) for (unsigned size:{32u<<20,64u<<20,128u<<20}) {
        Model m; M6Smmu d{};
        if (bits==8) m.set(0,m.r32(0)&~4096u);
        m.expected=(1u<<bits)-3;
        m.ste()[8]=(Q+4096)|11;
        m.cd[0]=(uint64_t(m.expected+1)<<48)|(1ULL<<31);
        assert(d.install(m,m.cpu.data(),PA,size) && d.asid==m.expected && d.reassigned && d.checked);
        assert(d.verify(m.cpu.data(),PA,size));
        for (unsigned i:{0u,1u,512u,513u,1024u,1025u,1024u+size/M6Smmu::block}) {
            m.cpu[i]^=1; assert(!d.verify(m.cpu.data(),PA,size)); m.cpu[i]^=1;
        }
        assert(d.restore(m));
    }
    success(8,false,true);
    for (auto n:{6,8,10}) { success(n,false); success(n,true); }
    M6Ram ram{};
    ram.magic=M6_RAM_MAGIC; ram.count=ram.finalCount=ram.sealed=1;
    ram.pool=PA; ram.bytes=pool;
    ram.runs[0]={0x80000000ULL,0x180000000ULL,M6BootData,M6RamRW};
    ram.finalMap[0]={0x80000000ULL,0x180000000ULL,M6BootData,0};
    assert(M6RamValid(&ram,PA,pool,1ULL<<32,12ULL<<30));
    ram.count=2; ram.runs[1]={Q,4096,M6BootData,M6RamRW};
    assert(!M6RamValid(&ram,PA,pool,1ULL<<32,12ULL<<30));
    ram.count=1;
    for (auto bad: {0x60000000ULL,0xeffffff8ULL,0xf0000000ULL,0xfffffff8ULL,
                    0x100000000ULL,0xfffffffffffffff8ULL})
        assert(!M6RamAllows(&ram,bad,64,1ULL<<32,12ULL<<30));
    assert(M6RamAllows(&ram,Q,64,1ULL<<32,12ULL<<30));
    // Reproduce the measured 19/8/8 geometry with a split 16 KiB directory.
    // Existing leaves need only a readable directory, new leaves need a writable slot.
    for (unsigned i=0;i<10;++i) {
        Model m; M6Smmu d{};
        m.set(0x88,65536|(8<<6)|19); m.regs[0x90>>3]=Q|8;
        m.set(0x98,255); m.set(0x9c,255);
        M6Ram policy{};
        policy.magic=M6_RAM_MAGIC; policy.sealed=1;
        policy.pool=PA; policy.bytes=pool;
        policy.finalCount=1; policy.finalMap[0]={0x80000000,1ULL<<31,M6BootData,0};
        policy.count=5;
        policy.runs[0]={B,8192,M6BootData,M6RamRW};
        policy.runs[1]={B+8192,8192,M6BootData,M6RamRO};
        policy.runs[2]={L,16384,M6BootData,M6RamRW};
        policy.runs[3]={Q,4096,M6BootData,M6RamRW};
        policy.runs[4]={PA,pool,M6BootData,M6RamRW};
        m.policy=&policy;
        switch (i) {
        case 1:m.root[sid>>8]=0;break;
        case 2:policy.runs[1].base+=4096;policy.runs[1].bytes-=4096;break;
        case 3:policy.runs[2].access=M6RamRO;break;
        case 4:policy.runs[3].access=M6RamRO;break;
        case 5:policy.runs[1].access=M6RamProtected;break;
        case 6:policy.runs[1].access=M6RamUnknown;break;
        case 7:policy.runs[1].access=M6RamRW|M6RamNC;break;
        case 8:policy.runs[0].access=policy.runs[1].access=M6RamRO|M6RamNC;break;
        case 9:policy.runs[1].kind=M6LoaderData;break;
        }
        const auto orig=m.root, other=m.leaf;
        assert(M6RamValid(&policy,PA,pool,1ULL<<32,12ULL<<30));
        if (i==0 || i==8) {
            assert(!M6RamAllows(&policy,B,16384,1ULL<<32,12ULL<<30));
            assert(d.install(m,m.cpu.data(),PA,pool) && d.valid(m));
            assert(d.width==19 && d.split==8 && d.qlog==8 && d.synced==2 && d.blocks==63);
            assert(d.restore(m) && d.undo==1);
        } else {
            assert(!d.install(m,m.cpu.data(),PA,pool));
            assert(!d.live && !d.dirty && !m.writes && !m.pubs);
        }
        assert(m.root==orig && m.leaf==other);
    }
    for (unsigned i=0;i<25;i++) {
        Model m; M6Smmu d{};
        switch(i) {
        case 0:m.set(0x24,9);break;
        case 1:m.set(0x9c,4);break;
        case 2:m.set(0x60,1);break;
        case 3:m.set(0x88,18);break;
        case 4:m.root[sid>>8]=L|10;break;
        case 5:m.ste()[0]=15;break;
        case 6:m.ste()[1]=1<<28;break;
        case 7:m.set(0x44,1u<<31);break;
        case 8:m.set(20,0);break;
        case 9:m.regs[0x90>>3]=B|2;break;
        case 10:m.regs[0x90>>3]=Q|1;break;
        case 11:m.liveDevice=true;break;
        case 12:m.stuck=1;break;
        case 13:m.fault=2;break;
        case 14:m.root[1]=m.root[sid>>8];break;
        case 15:m.denied=L;break;
        case 16:m.ste()[8]=Q|11;break;
        case 17:m.set(4,0);break;
        case 18:m.regs[0x80>>3]=B+64;break;
        case 19:m.ste()[0]=11;break;
        case 20:m.set(0x20,0);m.set(0x24,0);break;
        case 22:m.set(4,m.r32(4)|(1<<28));break;
        case 23:m.ste()[8]=B|11;break;
        case 24:m.ste()[8]=L|11;break;
        case 21:m.ste()[0]=m.ste()[8]=(Q+4096)|11; break;
        }
        auto before=m.leaf;
        assert(!d.install(m,m.cpu.data(),PA,pool) && !d.live);
        if (i==12 || i==13) {
            assert(!d.restore(m) && d.undo==2);
            if (i==12) assert(m.polls==2000);
        } else assert(!m.pubs && m.leaf==before && !d.dirty);
    }
}
