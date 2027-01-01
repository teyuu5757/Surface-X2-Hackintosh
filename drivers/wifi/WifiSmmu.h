// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Arm IHI 0070 G.a sections 4.3–4.5, 5.1–5.4 and 6.3.
// Only the ACPI-confirmed PCI4 requester, after ExitBootServices with its
// bus master stopped. No global register changes, stream bypass or global TLBI.
#pragma once
#include "../../platform/smmu/WifiStage2.h"
#include "WifiPrivate.h"
struct M6Smmu {
    static constexpr unsigned block=M6_WIFI_CONTROL_BYTES, bus=1u<<30;
    unsigned sid=0x40100;       // 27.3-0.1.4: another device's in drivers/storage/NvmeStream.h
    static constexpr uint64_t addrMask=(1ULL<<56)-1;
    unsigned step=0, fmt=0, width=0, split=0, span=0, qlog=0, previous=0;
    unsigned synced=0, undo=0, blocks=0, cause=0, model=0, asid=0, flags=0;
    uint32_t cr=0, config=0, prod=0, qmask=0;
    uint64_t st=0, queue=0, origin=0, replacement=0;
    volatile uint64_t *entry=nullptr,*parent=nullptr,*ring=nullptr;
    uint64_t old[8]{},next[8]{};
    bool fresh=false, dirty=false, live=false, reassigned=false, checked=false;
    unsigned visited=0, contexts=0, role=0;
    // Where another of our drivers left the queue, and its branch of the stream table (platform/Shared.h, SmmuTurn). ~0: nobody was there.
    unsigned left=~0u;
    uint64_t other=0;
    M6Stage2 existing{};
    M6Private managed{};
    uint64_t dmaBase() const {
        if (existing.mode) return existing.base;
        return managed.state==M6Private::Published ? managed.base : bus;
    }
    // Mapping readback is independent of controller traffic. Never grant
    // the device access to the first (table-bearing) block or the tail.
    bool verify(const volatile uint64_t *p,uint64_t pa,unsigned size) const {
        if (!p || blocks+1!=size/block || blocks>63 ||
            p[0]!=((uint64_t(asid)<<48)|(7ULL<<45)|(1ULL<<41)|0xc0003520ULL) ||
            p[1]!=pa+4096 || p[2] || p[3]!=0xff) return false;
        for (unsigned i=0; i<512; ++i) {
            const uint64_t l1=(i==(bus>>30)) ? ((pa+8192)|3) : 0;
            const uint64_t l2=i && i<=blocks ? (pa+uint64_t(i)*block)|0x0060000000000f41ULL : 0;
            if (p[512+i]!=l1 || p[1024+i]!=l2) return false;
        }
        return true;
    }
    static bool overlap(uint64_t a,uint64_t n,uint64_t b,uint64_t m) {
        return a < b+m && b < a+n;
    }
    // The first 2 MiB is permanently allocated to CPU-owned structures.
    // Start at L1 for a 32-bit input. Each nG, XN, RW L2 block is 2 MiB.
    bool build(uint64_t *p,uint64_t pa,unsigned size,unsigned id)
    {
        if (!p || (pa&0xffffff) || pa<0x90000000 || pa>=0x100000000ULL ||
            (size!=32*1024*1024 && size!=64*1024*1024 && size!=128*1024*1024) ||
            pa%size || pa+size>0xff000000ULL) return false;
        // AArch64, 4K granule, T0SZ=32, cacheable inner-shareable walks,
        // no TTBR1, abort/report faults and an SMMU-local ASID.
        p[0]=(uint64_t(asid)<<48)|(7ULL<<45)|(1ULL<<41)|0xc0003520ULL;
        p[1]=pa+4096;
        p[3]=0xff;
        p[512+(bus>>30)]=(pa+8192)|3;
        blocks=size/block-1;
        for (unsigned i=1; i<=blocks; ++i)
            p[1024+i]=(pa+uint64_t(i)*block)|0x0060000000000f41ULL;
        next[0]=pa|11; // valid, stage 1 only, one linear CD
        next[1]=0xd6 | (model==0 ? 1ULL<<27 : 0) | ((id&(1u<<27)) ? 3ULL<<44 : 0);
        return true;
    }
    template<class Io> bool fixed(Io &io) const
    {
        return io.r32(0x20)==cr && io.r32(0x24)==cr && io.r32(0x88)==config &&
            io.r64(0x80)==st && io.r64(0x90)==queue && !(io.r32(0x44)&0x80000000u) &&
            !((io.r32(0x60)^io.r32(0x64))&0x1ff);
    }
    template<class Io> bool idle(Io &io) const
    {
        const auto c=io.r32(0x9c);
        return fixed(io) && io.quiet() && !(c&0x7f000000) &&
               (c&qmask)==prod && (io.r32(0x98)&qmask)==prod;
    }
    // The queue has a second user since 27.3-0.1.4 (drivers/storage/NvmeStream.h): go on from where it stands now. Whether everything in it
    // is done is for idle() to say, as ever.
    template<class Io> void follow(Io &io) { if (qmask) prod=io.r32(0x98)&qmask; }
    template<class Io> bool sync(Io &io,bool directory=false)
    {
        if (!idle(io)) { cause=1; return false; }
        // A copied L2 changes one L1STD. Invalidate exactly its 256 SIDs
        // and intermediate descriptor (4.3.2, Range=7). Single-entry edits
        // retain the narrower CFGI_STE command.
        if (directory && (!managed.copy || split!=8 || span!=9 || (sid&255))) return false;
        // A private S2 uses only its own unused VMID. Do not invalidate
        // translations for the original, potentially shared firmware VMID.
        const uint64_t tlbi=managed.phase ? (uint64_t(managed.tag)<<32)|0x28ULL :
                                           (uint64_t(asid)<<48)|0x11ULL;
        const uint64_t ops[6]={(uint64_t(sid)<<32)|(directory?4ULL:3ULL),
                               directory?7ULL:(fresh?0ULL:1ULL),tlbi,0,0x46,0};
        unsigned index=prod;
        for (unsigned i=0;i<3;i++) {
            auto *slot=ring+2*(index&((1u<<qlog)-1));
            slot[0]=ops[2*i]; slot[1]=ops[2*i+1];
            io.clean(slot,16);
            index=(index+1)&qmask;
        }
        if (!idle(io)) { cause=2; return false; }
        io.submit(index);
        prod=index;
        for (unsigned spin=0; spin<2000; ++spin) {
            auto c=io.r32(0x9c);
            if (c&0x7f000000) { cause=0x80|((c>>24)&127); return false; }
            if ((c&qmask)==prod) {
                if (!idle(io)) { cause=3; return false; }
                ++synced;
                return true;
            }
            io.pause();
        }
        cause=4;
        return false;
    }
    bool same(const uint64_t *image) const
    {
        for (unsigned i=0;i<8;++i) if (entry[i]!=image[i]) return false;
        return true;
    }
    template<class Io> bool unchanged(Io &io) const
    {
        return idle(io) && (!parent || *parent==origin) && same(old);
    }
    bool matchingBranch()
    {
        if (parent && *parent!=((fresh || managed.redirected) ? replacement : origin)) {
            managed.note(M6Private::PointerChanged); return false;
        }
        if (!managed.peers(old)) {
            managed.note(M6Private::CloneChanged); return false;
        }
        return true;
    }
    template<class Io> bool moveBranch(Io &io,bool back)
    {
        // Only a single aligned directory word changes. Keep a live, valid
        // branch for sibling SIDs, and never write to the shared array.
        uint64_t expected=back ? replacement : origin;
        if (!parent || !managed.copy || managed.redirected!=back ||
            !matchingBranch() || !idle(io) ||
            !__atomic_compare_exchange_n(parent,&expected,back?origin:replacement,false,
                                         __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
            managed.note(M6Private::PointerChanged);
            return false;
        }
        dirty=true;
        managed.redirected=!back;
        managed.phase=back ? 4 : 1;
        if (!back) managed.original=entry;
        entry=back ? managed.original : managed.copy;
        io.clean(parent,8);
        return true;
    }
    template<class Io> bool valid(Io &io)
    {
        if (!live) return false;
        follow(io);
        if (existing.mode) {
            role=8;
            if (!unchanged(io) || !existing.recheck(io) || !unchanged(io)) {
                if (!existing.error) existing.error=M6Stage2::Control;
                checked=live=false;
                cause=23;
                return false;
            }
            return true;
        }
        if (managed.phase && (!idle(io) || managed.phase!=3 || !managed.verify())) return false;
        return fixed(io) && matchingBranch() &&
               same(next) && !(io.r32(0x9c)&0x7f000000);
    }
    // Break before make. Even an invalid STE's non-valid words may have
    // been prefetched. Synchronize after filling them and again after V=1.
    template<class Io> bool transition(Io &io,bool rollback)
    {
        const auto *dst=rollback ? old : next;
        const auto *src=managed.phase>=2 ? next : old;
        if (!idle(io) || !parent || !matchingBranch()) return false;
        bool move=managed.copy && !rollback;
        if (move) {
            if (managed.phase || !same(old) || managed.copy[0]) return false;
            for (unsigned i=1;i<8;++i) if (managed.copy[i]!=old[i]) return false;
            if (!moveBranch(io,false)) return false;
        } else if (!managed.phase || managed.phase==3) {
            if (!same(src)) return false;
            entry[0]=0;
            dirty=true;
            managed.phase=rollback ? 2 : 1;
            io.clean(entry,8);
        }
        if (!entryInvalid(src) || !sync(io,move) || !idle(io) || !matchingBranch() || !entryInvalid(src))
            return false;
        if (rollback && managed.redirected) {
            // All old STEs are intact. After invalidating the private Wi-Fi
            // slot, restore the exact raw L1STD, including ignored low bits.
            if (!moveBranch(io,true)) return false;
            return sync(io,true) && idle(io) && matchingBranch() && same(old);
        }
        if (!rollback) step=8;
        for (unsigned i=1;i<8;++i) entry[i]=dst[i];
        managed.phase=rollback ? 1 : 2;
        io.clean(entry,64);
        if (!entryInvalid(dst) || !sync(io) || !idle(io) || !matchingBranch() || !entryInvalid(dst))
            return false;
        if (!rollback) step=9;
        entry[0]=dst[0];
        managed.phase=rollback ? 4 : 3;
        io.clean(entry,8);
        return sync(io) && idle(io) && matchingBranch() && same(dst);
    }
    bool entryInvalid(const uint64_t *image) const
    {
        if (entry[0]) return false;
        for (unsigned i=1;i<8;++i) if (entry[i]!=image[i]) return false;
        return true;
    }
    template<class Io> bool restore(Io &io)
    {
        if (existing.mode) { live=false; return !dirty; }
        if (!dirty) return true;
        live=false;
        undo=2;
        follow(io);
        if (managed.phase) {
            checked=false;
            if (managed.phase==4 || !transition(io,true)) {
                managed.note(M6Private::CommandFailed);
                managed.state=M6Private::Failed; return false;
            }
            managed.state=M6Private::Restored;
            managed.phase=0;
            dirty=false;
            undo=1;
            return true;
        }
        if (!idle(io) || (parent && *parent!=(fresh?replacement:origin))) return false;
        if (!same(next) && !(entry[0]==0 && !fresh)) return false;
        if (fresh) {
            *parent=origin;
            io.clean(parent,8);
        } else {
            entry[0]=0;
            io.clean(entry,8);
        }
        if (!sync(io)) return false;
        if (!fresh) {
            for (unsigned i=1;i<8;++i) entry[i]=old[i];
            io.clean(entry,64);
            entry[0]=old[0];
            io.clean(entry,8);
            if (!sync(io) || !same(old)) return false;
        }
        if (parent && *parent!=origin) return false;
        dirty=false;
        undo=1;
        return true;
    }
    // Firmware may leave sparsely populated L2 tables. Check leaf ownership
    // and SMMU-local ASIDs, without walking another client's translation tables.
    template<class Io> bool privateDomain(Io &io, uint64_t stBase, unsigned stBytes)
    {
        // Reserve the first unused ID in a narrow high-end range. A
        // firmware CD can legitimately use the previous fixed ASID.
        uint32_t taken=0;
        const uint64_t qBase=queue&addrMask&~31ULL;
        const unsigned qBytes=16u<<qlog;
        role=1;
        auto *root=io.view(stBase,stBytes,0);
        if (!root) { cause=10; return false; }
        for (unsigned i=0;i<(fmt ? stBytes/8 : 1);++i) {
            auto *leaf=root;
            unsigned slots=stBytes/64;
            if (fmt) {
                uint64_t d=root[i];
                unsigned range=d&31;
                if (!range) continue;
                if (range>split+1 || (d&0xff00000000000020ULL) || ++visited>4096) {
                    cause=11; return false;
                }
                unsigned bytes=32u<<range;
                const auto address=M6LeafBase(d);
                if (!address || overlap(address,bytes,stBase,stBytes) ||
                    overlap(address,bytes,qBase,qBytes) || (i!=(sid>>split) && origin &&
                    overlap(address,bytes,M6LeafBase(origin),32u<<span))) {
                    cause=12; return false;
                }
                role=6;
                leaf=io.view(address,bytes,1);
                if (!leaf) { cause=13; return false; }
                slots=bytes/64;
            }
            for (unsigned j=0;j<slots;++j) {
                auto first=leaf[8*j];
                if ((first&15)!=11 && (first&15)!=15) continue;
                // Only one linear, non-nested CD can be checked here.
                if ((first&63)!=11 || (first>>56) || ++contexts>4096) { cause=14; return false; }
                // An idle, plain S1 entry left by the boot service may be
                // rebound only when it has its own CD. Never edit that CD.
                const unsigned stream=fmt ? (i<<split)+j : j;
                if (previous==11 && stream!=sid && (first&~63ULL)==(old[0]&~63ULL)) {
                    cause=17; return false;
                }
                const uint64_t cdBase=first&~63ULL;
                if (overlap(cdBase,64,qBase,qBytes) || overlap(cdBase,64,stBase,stBytes) ||
                    (fmt && origin && overlap(cdBase,64,M6LeafBase(origin),32u<<span))) {
                    cause=18; return false;
                }
                role=7;
                auto *cd=io.view(cdBase,64,2);
                if (!cd) { cause=15; return false; }
                const uint64_t word=cd[0];
                if (word&(1ULL<<31)) {
                    unsigned current=unsigned(word>>48);
                    if (asid==0xfe && current>255) { cause=19; return false; }
                    if (current<=asid && asid-current<32) taken|=1u<<(asid-current);
                }
            }
        }
        if (taken==0xffffffff) { cause=16; return false; }
        reassigned=(taken&1)!=0;
        asid-=unsigned(__builtin_ctz(~taken));
        return true;
    }
    template<class Io> bool install(Io &io,uint64_t *tables,uint64_t pa,unsigned bytes,
                                     const M6Ram *handoff=nullptr)
    {
        if (step || dirty || live || !tables) return false;
        step=1;
        auto id=io.r32(0), id1=io.r32(4), id5=io.r32(20);
        model=(id>>24)&3;
        flags=((id&2)?1:0)|((id&8)?2:0)|((id5&16)?4:0)|((id&16)?8:0);
        cr=io.r32(0x20);
        if ((flags&7)!=7 || model>1 || (id1&63)!=20 || (cr&9)!=9 ||
            cr==0xffffffff || id==0xffffffff || id5==0xffffffff || !io.quiet()) return false;
        asid=(id&4096)?0xfffe:0xfe;
        step=2;
        config=io.r32(0x88); st=io.r64(0x80); queue=io.r64(0x90);
        fmt=(config>>16)&3; split=(config>>6)&31; width=config&63;
        qlog=unsigned(queue&31);
        if ((id1&(1u<<28)) || fmt>1 || width<19 || width>20 || (fmt && split!=6 && split!=8 && split!=10) ||
            qlog<2 || qlog>19 || qlog>((id1>>21)&31) || !fixed(io) ||
            ((st|queue)&0xbf00000000000000ULL)) return false;
        uint64_t stBase=st&addrMask&~63ULL;
        uint64_t qBase=queue&addrMask&~31ULL;
        unsigned stBytes=fmt ? 8u<<(width-split) : 64u<<width;
        unsigned qBytes=16u<<qlog;
        if ((stBase&(stBytes-1)) || (qBase&(qBytes-1)) || overlap(qBase,qBytes,stBase,stBytes) ||
            !stBase || !qBase) { cause=5; return false; }
        // Inspect first. Reusing an existing domain needs no command queue mapping.
        role=1;
        if (!io.readable(stBase,stBytes)) {
            role=2;
            io.allowed(qBase,qBytes);
            cause=5;
            return false;
        }
        step=3;
        qmask=(2u<<qlog)-1;
        prod=io.r32(0x98)&qmask;
        if (!idle(io)) return false;
        step=4;
        uint64_t target=stBase+uint64_t(sid)*64;
        if (fmt) {
            auto l1=stBase+uint64_t(sid>>split)*8;
            // Start with a read-only view. A separate writable mapping is
            // possible only after a shared Stage 2 branch has been audited.
            role=3;
            auto *probe=io.view(l1,8,0);
            if (!probe) return false;
            origin=*probe;
            parent=io.map(l1,8,!origin);
            if (!parent || *parent!=origin) return false;
            span=origin&31;
            unsigned index=sid&((1u<<split)-1);
            if (!origin) {
                fresh=true;
                replacement=(pa+65536)|(split+1);
                entry=tables ? tables+8192+8*index : nullptr;
            } else {
                if (!span || span>split+1 || index>=(1u<<(span-1)) ||
                    (origin&0xff00000000000020ULL)) return false;
                const auto base=M6LeafBase(origin);
                unsigned len=32u<<span;
                role=4;
                if (!base || !io.readable(base,len) || overlap(base,len,stBase,stBytes) ||
                    overlap(base,len,qBase,qBytes)) return false;
                target=base+64*index;
            }
        }
        step=5;
        role=5;
        if (!fresh) {
            auto *probe=io.view(target,64,1);
            if (!probe) return false;
            for (unsigned i=0;i<8;++i) old[i]=probe[i];
            previous=old[0]&15;
            if (previous==13) {
                entry=io.map(target,64,false);
                if (!entry || !unchanged(io)) {
                    existing.error=M6Stage2::Control; cause=23; return false;
                }
                role=8;
                existing.st=stBase; existing.stBytes=stBytes;
                existing.queue=qBase; existing.qBytes=qBytes;
                existing.leaf=M6LeafBase(origin);
                existing.leafBytes=fmt ? 32u<<span : 0;
                if (!existing.select(io,old,id,id5,pa,bytes)) {
                    cause=22;
                    if (!handoff || !managed.eligible(handoff,*this,pa,bytes,id,id1,id5) ||
                        !managed.prepare(*this,io,tables,handoff)) return false;
                    cause=0;
                    step=7;
                    if (!transition(io,false)) {
                        managed.note(M6Private::CommandFailed);
                        if (!cause) cause=24;
                        checked=false;
                        return managed.deny(M6Private::Changed);
                    }
                    live=true;
                    if (!valid(io)) {
                        live=checked=false; cause=25;
                        return managed.deny(M6Private::Readback);
                    }
                    managed.state=M6Private::Published;
                    step=10;
                    return true;
                }
                live=true;
                if (!valid(io)) return false;
                checked=true;
                blocks=bytes/block-1;
                step=10;
                return true;
            }
            entry=io.map(target,64);
            if (!entry || !same(old)) return false;
        } else {
            if (!entry) return false;
            for (unsigned i=0;i<8;++i) old[i]=entry[i];
            previous=old[0]&15;
        }
        role=2;
        if (!io.allowed(qBase,qBytes) || !idle(io) || !(ring=io.map(qBase,qBytes))) {
            cause=6; return false;
        }
        role=5;
        // This endpoint is idle. Permit a private firmware stage 1 context
        // only after confirming no PASIDs, ATS, nesting or shared descriptors.
        if ((previous&1) && previous!=1 && previous!=9 && previous!=11) return false;
        if (previous==11 && ((old[0]>>56) || (old[0]&48) || (old[1]&(3ULL<<30)) ||
                            !(old[0]&~63ULL))) return false;
        if (old[1]&(3ULL<<28)) return false;
        if (!privateDomain(io,stBase,stBytes)) return false;
        step=6;
        if (!build(tables,pa,bytes,id1)) return false;
        io.clean(tables,12288);
        checked=verify(tables,pa,bytes);
        if (!checked) { cause=20; return false; }
        if (!idle(io) || !same(old) || (parent && *parent!=origin)) return false;
        step=7;
        if (fresh) {
            for (unsigned i=0;i<8;++i) entry[i]=next[i];
            io.clean(tables+8192,64u<<split);
            if (!idle(io) || *parent!=origin) return false;
            *parent=replacement;
            io.clean(parent,8);
            dirty=true;
        } else {
            entry[0]=0;
            io.clean(entry,8);
            dirty=true;
            if (!sync(io)) return false;
            step=8;
            if (!idle(io) || entry[0] || (parent && *parent!=origin)) return false;
            for (unsigned i=1;i<8;++i) entry[i]=next[i];
            io.clean(entry,64);
            entry[0]=next[0];
            io.clean(entry,8);
        }
        step=9;
        if (!sync(io)) return false;
        live=true;
        if (!valid(io) || !idle(io) || !verify(tables,pa,bytes)) {
            live=false; cause=21; return false;
        }
        step=10;
        return true;
    }
};
