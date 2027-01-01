// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Arm IHI 0070 G.a 3.21.3, 4.4.3.2 and 5.2. Per-requester Stage 2
// domain for the OS-owned WCN7850, not a reset of the shared PCIe SMMU.
// Keep firmware tables and all other streams untouched. No identity fallback.
#pragma once
struct M6Private {
    enum : unsigned {
        None, Proof, Route, Exit, Layout, Root, Control, Directory, Alias, Busy,
        Exhausted, Changed, Readback, Published, Restored, Failed
    };
    unsigned state=0, tag=0, passes=0, links=0, reason=0, flags=0, phase=0;
    uint64_t *table=nullptr;
    uint64_t base=0;
    unsigned size=0;
    static constexpr uint64_t attributes=0x00400000000007fdULL; // XN, AF, ISH, RW, normal WB, block
    static constexpr unsigned unit=M6_WIFI_CONTROL_BYTES;
    bool deny(unsigned why) { reason=state=why; return false; }
    static bool controlRam(const M6Ram *ram,uint64_t addr,unsigned bytes)
    {
        const auto *run=M6FindRun(ram->finalMap,ram->finalCount,addr);
        return run && run->kind==M6BootData && M6Inside(addr,bytes,run->base,run->bytes) &&
               !(ram->finalAttributes[run-ram->finalMap]&0x8000000000022000ULL) &&
               !M6Cover(ram,addr,bytes,1,0).reason;
    }

    template<class D> bool eligible(const M6Ram *ram,D &d,uint64_t pa,unsigned bytes,
                                    unsigned id,unsigned id1,unsigned id5)
    {
        state=Proof;
        if (!ram || ram->magic!=M6_RAM_MAGIC || ram->sealed!=1 || ram->pool!=pa ||
            ram->bytes!=bytes || !M66Valid(&ram->probe,1) || !M66Valid(&ram->exitProof,3) ||
            !ram->attempts || ram->attempts>3 || ram->finalCount>M6_RAM_FINAL ||
            ram->count>M6_RAM_RUNS) return deny(Proof);
        const auto *e=ram->probe.v,*x=ram->exitProof.v;
        if (e[M66_session]!=x[M66_session] || e[127]!=x[M66_efi_crc] ||
            x[M66_final_attempt]!=ram->attempts || e[M66_pool]!=pa || e[M66_pool_bytes]!=bytes ||
            e[M66_el]!=2 || !e[M66_stable] || !e[M66_mmio_checked]) return deny(Proof);
        flags|=1;
        if (e[M66_iort_policy]!=1 || (e[M66_fabric]&31)!=31 || e[M66_segment]!=4 ||
            e[M66_ecam]!=0x780000000ULL || e[M66_rid]!=256 || e[M66_device]!=0x110717cb ||
            e[M66_command]&7 || e[M66_pm] || e[M66_smmu]!=0x15480000 || e[M66_sid]!=d.sid ||
            e[M66_sid_start]!=0x40000 || e[M66_rid_start] || e[M66_rid_count]!=65536)
            return deny(Route);
        flags|=2;
        const unsigned n=ram->attempts*2;
        if ((x[M66_exit_info]&63)!=((1u<<n)-1) || !x[M66_stable] || !x[M66_ste_read] ||
            !x[M66_mmio_checked] || x[M66_parent]!=d.origin || x[M66_ste_address]!=M6LeafBase(d.origin) ||
            (d.left==~0u ? x[M66_producer]!=d.prod || x[M66_consumer]!=d.prod : d.left!=d.prod)) return deny(Exit);
        for (unsigned i=0;i<n;++i) {
            unsigned edge=(x[M66_edges]>>(8*i))&255;
            if ((edge>>6)!=((i&1) ? (i+1==n ? 2u : 1u) : 0u) ||
                (i+1==n && (edge&63)!=29)) return deny(Exit);
        }
        for (unsigned j=0;j<8;++j) if (x[M66_ste0+j]!=d.old[j]) return deny(Exit);
        flags|=4;
        if (id!=0x080e723b || id1!=0x0e739814 || id5!=0x600012 || d.cr!=13 ||
            d.config!=0x10213 || d.span!=9 || d.qlog!=8 || !d.parent || d.fresh ||
            d.old[0]!=13 || d.old[1]!=0x201f00000000ULL ||
            (d.old[2]&~0xffffULL)!=0x064a255800000000ULL ||
            d.old[4] || d.old[5] || d.old[6] || d.old[7]) return deny(Layout);
        for (unsigned j=0;j<2;++j) {
            const auto *r=j ? x : e;
            if (r[M66_strtab]!=d.st || r[M66_strcfg]!=d.config || r[M66_cmdq]!=d.queue ||
                r[M66_cr0]!=d.cr || r[M66_ack]!=d.cr || r[M66_idr0]!=id ||
                r[M66_idr1]!=id1 || r[M66_idr5]!=id5) return deny(Layout);
        }
        flags|=8;
        // Distinguish the measured uninspectable firmware table from actual
        // permission failures or malformed / changed descriptors. Never map it.
        const auto &s=d.existing;
        if (s.denied || s.mode || s.rootBytes!=8192 || s.root!=d.old[3] ||
            s.root&8191 || !s.tableRange(s.root,s.rootBytes)) return deny(Root);
        if (s.error==M6Stage2::Memory) {
            const M6RamRun *r=M6FindRun(ram->finalMap,ram->finalCount,s.root);
            if (s.tables!=1 || s.direct!=M6Stage2::Memory || s.level!=1 ||
                !r || r->kind!=0 || r->base!=0x85370000ULL || r->bytes!=0xa20000 ||
                !M6Inside(s.root,8192,r->base,r->bytes)) return deny(Root);
        } else if ((s.error!=M6Stage2::Absent && s.error!=M6Stage2::Different) ||
                   (s.direct!=M6Stage2::Absent && s.direct!=M6Stage2::Different) ||
                   s.best || s.candidates || !s.scanned) return deny(Root);
        flags|=16;
        if ((bytes!=32*1024*1024 && bytes!=64*1024*1024 && bytes!=128*1024*1024) ||
            (pa&(bytes-1)) || pa<0x90000000 || pa+bytes>0xff000000ULL ||
            M6Cover(ram,pa,bytes,1,1).reason) return deny(Control);
        base=pa; size=bytes;
        return true;
    }

    // The directory and comparison records stay inside the CPU-only first
    // 2 MiB. Hold no mappings to other clients' translation tables.
    enum Detail : unsigned {
        Clear, BadSpan, BadAddress, NullLeaf, HitsDirectory, HitsQueue, HitsPool,
        PeerRoot, NoDirectory, NoLeaf, TooMany, BadStream, DirectoryMoved,
        StreamMoved, NoParentWrite, NoEntryWrite, CloneChanged, PointerChanged,
        QueueNotWritable, NoTag, CommandFailed
    };
    unsigned detail=0, index=2048, slot=256, spanAt=0, offset=0;
    unsigned rounded=0, shared=0, unique=0, duplicates=0, firstShared=2048, firstRounded=2048;
    unsigned firstOffset=0, firstSpan=0;
    bool redirected=false;
    const volatile uint64_t *source=nullptr;
    volatile uint64_t *original=nullptr;
    volatile uint64_t *copy=nullptr;
    static constexpr unsigned leafBytes=16384, entries=leafBytes/8, maxStreams=32768;
    static constexpr unsigned copyAt=65536, directoryAt=131072, recordsAt=262144;
    static_assert(copyAt%leafBytes==0 && copyAt+leafBytes<=directoryAt &&
                  directoryAt+leafBytes<=recordsAt && recordsAt+maxStreams*32<=unit,
                  "CPU scratch must never be DMA-visible");

    bool stopAt(unsigned why,unsigned what,unsigned at=2048,unsigned word=256,
                uint64_t desc=0)
    {
        if (!detail) {
            detail=what; index=at; slot=word; spanAt=desc&31;
            if (spanAt && spanAt<=9) offset=unsigned((desc&~63ULL)&((32u<<spanAt)-1));
        }
        return deny(why);
    }
    // Retain the first diagnostic after a rollback, including its index.
    void note(unsigned what) { if (!detail) detail=what; }
    bool peers(const uint64_t *old) const
    {
        if (!copy) return true;
        for (unsigned i=0;i<8;++i) if (source[i]!=old[i]) return false;
        for (unsigned i=8;i<entries;++i) if (copy[i]!=source[i]) return false;
        return true;
    }
    // Two complete passes. A duplicate physical array may have hundreds of
    // different parents; walk it once per pass, but check every parent.
    template<class D,class Io> bool reserve(D &d,Io &io)
    {
        const uint64_t st=d.st&d.addrMask&~63ULL, q=d.queue&d.addrMask&~31ULL;
        const uint64_t target=M6LeafBase(d.origin);
        const unsigned highest=0xfffe; // measured IDR0.VMID16
        auto *directory=table+directoryAt/8;
        auto *records=table+recordsAt/8;
        unsigned taken=0, users=0;
        d.role=1;
        auto *root=io.view(st,leafBytes,0);
        if (!root || !d.unchanged(io)) return stopAt(Directory,NoDirectory);
        unique=duplicates=rounded=shared=0;
        for (unsigned i=0;i<entries;++i) {
            const uint64_t desc=root[i];
            if (passes && directory[i]!=desc) return stopAt(Changed,DirectoryMoved,i,256,desc);
            directory[i]=desc;
            unsigned span=desc&31;
            if (!span) continue;
            if (span>9) return stopAt(Directory,BadSpan,i,256,desc);
            if (desc&0xffffff0000000020ULL) return stopAt(Directory,BadAddress,i,256,desc);
            const uint64_t addr=M6LeafBase(desc);
            const unsigned len=32u<<span;
            // The disk's branch: outside of what may be read here, and its tag is never one of those looked at below (NvmeStream.h).
            if (d.other && addr==d.other && i!=(d.sid>>8)) continue;
            if ((desc&~63ULL)!=addr) {
                if (!rounded) {
                    firstRounded=i; firstSpan=span;
                    firstOffset=unsigned((desc&~63ULL)-addr);
                }
                ++rounded;
            }
            if (!addr) return stopAt(Alias,NullLeaf,i,256,desc);
            if (d.overlap(addr,len,st,leafBytes)) return stopAt(Alias,HitsDirectory,i,256,desc);
            if (d.overlap(addr,len,q,4096)) return stopAt(Alias,HitsQueue,i,256,desc);
            if (d.overlap(addr,len,base,size)) return stopAt(Alias,HitsPool,i,256,desc);
            if (i!=(d.sid>>8) && d.overlap(addr,len,target,leafBytes)) {
                if (!shared) firstShared=i;
                ++shared;
            }
            bool seen=false;
            for (unsigned j=0;j<i;++j) {
                unsigned other=directory[j]&31;
                if (other>=span && M6Inside(addr,len,M6LeafBase(directory[j]),32u<<other)) {
                    seen=true; break;
                }
            }
            if (seen) { ++duplicates; continue; }
            if (++unique>256) return stopAt(Directory,TooMany,i,256,desc);
            d.role=6;
            auto *leaf=io.view(addr,len,1);
            if (!leaf) return stopAt(Directory,NoLeaf,i,256,desc);
            for (unsigned j=0;j<len/64;++j) {
                const auto *p=leaf+j*8;
                const uint64_t first=p[0];
                unsigned cfg=first&15;
                if (!(cfg&1) || cfg==1 || cfg==9) continue;
                if (cfg!=11 && cfg!=13 && cfg!=15) return stopAt(Directory,BadStream,i,j,desc);
                if (users>=maxStreams) return stopAt(Directory,TooMany,i,j,desc);
                const uint64_t control=p[2],ptr=p[3];
                const unsigned key=(i<<8)|j;
                auto *record=records+4*users++;
                if ((passes && (record[0]!=key || record[1]!=first || record[2]!=control ||
                     record[3]!=ptr)) || p[0]!=first)
                    return stopAt(Changed,StreamMoved,i,j,desc);
                record[0]=key; record[1]=first; record[2]=control; record[3]=ptr;
                unsigned vmid=control&65535;
                if (vmid<=highest && highest-vmid<32) taken|=1u<<(highest-vmid);
                if ((cfg&4) && M6Inside(ptr&~15ULL,1,base,size))
                    return stopAt(Alias,PeerRoot,i,j,desc);
            }
        }
        for (unsigned i=0;i<entries;++i)
            if (root[i]!=directory[i]) return stopAt(Changed,DirectoryMoved,i,256,directory[i]);
        if (!unique || !users || !d.unchanged(io)) return stopAt(Busy,PointerChanged);
        if (taken==0xffffffffu) return stopAt(Exhausted,NoTag);
        unsigned newTag=highest-unsigned(__builtin_ctz(~taken));
        if (passes && (tag!=newTag || unique!=d.visited || users!=links))
            return stopAt(Changed,StreamMoved);
        tag=newTag; d.visited=unique; links=users;
        d.reassigned=(taken&1)!=0;
        ++passes;
        return true;
    }

    // Keep the device address inside the reserved low DRAM aperture. S2
    // remains enabled and the first block is never accessible to the device.
    bool geometry() const
    {
        return (size==32u<<20 || size==64u<<20 || size==128u<<20) &&
               base>=0x90000000ULL && base<=0xff000000ULL-size &&
               !(base&(size-1)) && (base>>30)==((base+size-1)>>30);
    }
    unsigned startSlot() const { return unsigned((base>>21)&511); }
    bool covers(uint64_t bus,uint64_t length) const
    {
        if (!table || !geometry() || !M6WifiPayload(bus,length,base,size)) return false;
        const volatile uint64_t *p=table;
        if (p[bus>>30]!=((base+8192)|3)) return false;
        const auto last=bus+length-1;
        for (uint64_t at=bus&~uint64_t(unit-1); at<=last; at+=unit)
            if (p[1024+((at>>21)&511)]!=(at|attributes)) return false;
        return true;
    }
    bool verify() const
    {
        if (!table || !geometry()) return false;
        const volatile uint64_t *p=table;
        for (unsigned i=0;i<1024;++i)
            if (p[i]!=(i==(base>>30) ? (base+8192)|3 : 0)) return false;
        const auto start=startSlot();
        for (unsigned i=0;i<512;++i) {
            const bool valid=i>start && i<start+size/unit;
            if (p[1024+i]!=(valid ? (base+uint64_t(i-start)*unit)|attributes : 0)) return false;
        }
        return true;
    }

    template<class D,class Io> bool prepare(D &d,Io &io,uint64_t *p,const M6Ram *ram)
    {
        const auto target=M6LeafBase(d.origin);
        const auto q=d.queue&d.addrMask&~31ULL;
        d.role=2;
        if (!controlRam(ram,q,4096) || !io.allowed(q,4096) || !d.unchanged(io))
            return stopAt(Control,QueueNotWritable);
        flags|=32;
        table=p;
        if (!reserve(d,io)) return false;
        d.role=2;
        d.ring=io.map(q,4096);
        if (!d.ring) return stopAt(Control,QueueNotWritable);
        if (shared) {
            // This board's Wi-Fi is slot zero in its 256-entry L2. Preserve
            // all peers verbatim; the original array never needs write access.
            const auto parentAddress=(d.st&d.addrMask&~63ULL)+8*(d.sid>>8);
            d.role=3;
            if ((d.sid&255) || !controlRam(ram,parentAddress,8) ||
                M6Cover(ram,parentAddress,8,1,0).nc || !io.allowed(parentAddress,8))
                return stopAt(Control,NoParentWrite,d.sid>>8,256,d.origin);
            auto *parent=io.map(parentAddress,8);
            if (!parent || *parent!=d.origin) return stopAt(Control,NoParentWrite,d.sid>>8,256,d.origin);
            d.parent=parent;
            d.role=6;
            source=io.map(target,leafBytes,false);
            if (!source) return stopAt(Directory,NoLeaf,d.sid>>8,256,d.origin);
            copy=p+copyAt/8;
            d.replacement=(base+copyAt)|d.span;
            for (unsigned i=0;i<entries;++i) copy[i]=source[i];
            copy[0]=0; // inaccessible until the atomic L1STD replacement
            io.clean(copy,leafBytes);
            if (!peers(d.old)) return stopAt(Changed,CloneChanged);
        } else {
            d.role=5;
            if (!controlRam(ram,target,64) || !io.allowed(target,64))
                return stopAt(Control,NoEntryWrite,d.sid>>8,0,d.origin);
            auto *write=io.map(target,64);
            if (!write) return stopAt(Control,NoEntryWrite,d.sid>>8,0,d.origin);
            d.entry=write;
        }
        if (!d.unchanged(io)) return stopAt(Changed,PointerChanged);
        d.step=6;
        if (!geometry() || base!=ram->pool || size!=ram->bytes) return deny(Control);
        p[base>>30]=(base+8192)|3;
        d.blocks=size/unit-1;
        for (unsigned i=1;i<=d.blocks;++i) p[1024+startSlot()+i]=(base+uint64_t(i)*unit)|attributes;
        io.clean(p,12288);
        if (!verify()) return deny(Readback);
        if (!reserve(d,io)) return false;
        if (bool(shared)!=bool(copy) || !peers(d.old)) return stopAt(Changed,CloneChanged);
        d.next[0]=d.old[0]; d.next[1]=d.old[1];
        d.next[2]=(d.old[2]&~0xffffULL)|tag;
        d.next[3]=base;
        d.checked=true;
        flags|=64;
        return true;
    }
};
