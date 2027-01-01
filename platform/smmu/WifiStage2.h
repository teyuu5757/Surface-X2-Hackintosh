// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Read-only Wi-Fi walk for the Non-secure PCI4 STE. Arm IHI 0070 G.a
// section 5.2, A-profile VTCR_EL2 and VMSAv8-64 stage 2 descriptors.
// Never change the firmware's VMID, stream, table entries or command queue.
#pragma once
struct M6Stage2 {
    enum : unsigned {
        Ok, Capability, Format, Policy, Geometry, Root, Address, Memory, Descriptor,
        Absent, Permission, AccessFlag, Attribute, Different, Alignment, Limit, Changed,
        Control, ShortWindow
    };
    static constexpr uint64_t end32=1ULL<<32, mask48=(1ULL<<48)-1;
    static constexpr unsigned skip=M6_WIFI_CONTROL_BYTES;
    // mode 1 is identity, 2 is an existing translated low IOVA.
    unsigned mode=0, error=0, direct=0, tg=0, sl=0, t0=0, ps=0, features=0;
    unsigned shift=0, first=0, bits=0, output=0, rootBytes=0, bytes=0;
    unsigned tables=0, scanned=0, candidates=0, verified=0, checks=0, level=0;
    unsigned attribute=0, denied=0, gaps=0, best=0, permissions=0, af=0;
    uint64_t root=0, physical=0, base=0, bound=0;
    uint64_t st=0, leaf=0, queue=0;
    unsigned stBytes=0, leafBytes=0, qBytes=0;
    bool ignoreAF=false;

    static bool intersect(uint64_t a,unsigned n,uint64_t b,unsigned m)
    {
        return m && a<b+m && b<a+n;
    }
    bool tableRange(uint64_t p,unsigned n) const
    {
        return n && !(p&(n-1)) && p>=0x80000000ULL && p<(1ULL<<40) &&
               p+n<=1ULL<<output && !intersect(p,n,physical,bytes) &&
               !intersect(p,n,st,stBytes) && !intersect(p,n,leaf,leafBytes) &&
               !intersect(p,n,queue,qBytes);
    }
    unsigned parse(const uint64_t *ste,unsigned id,unsigned id5)
    {
        const uint64_t control=ste[2], ptr=ste[3];
        t0=(control>>32)&63; sl=(control>>38)&3;
        tg=(control>>46)&3; ps=(control>>48)&7;
        features=((id&1)?1u:0u) | unsigned((control>>51)&3)<<1 |
                 unsigned((ptr>>3)&1)<<3 | unsigned((ste[1]>>28)&3)<<4 |
                 unsigned((control>>60)&3)<<6;
        // Ordinary little-endian, 64-bit descriptors only. Reject ATS,
        // permission indirection, extended formats and forced write-back.
        if (!(id&1) || !(id&8) || (ste[0]&15)!=13) return Capability;
        if (!(control&(1ULL<<51)) || (control&(1ULL<<52)) ||
            (ptr&~(mask48&~15ULL)) || (control>>59)) return Format;
        if (ste[1]&((3ULL<<28)|(1ULL<<25))) return Policy;
        const unsigned gran=tg==0 ? 4 : tg==1 ? 6 : 5;
        if (tg==3 || !(id5&(1u<<gran)) || ps==7 || (id5&7)==7) return Capability;
        const unsigned widths[]={32,36,40,42,44,48,52};
        output=widths[ps<(id5&7) ? ps : (id5&7)];
        if (output>48 && tg==1) return Format;
        if (t0<16 || t0>39 || sl==3) return Geometry;
        shift=tg==0 ? 12 : tg==1 ? 16 : 14;
        first=(tg==0 ? 2 : 3)-sl;
        bits=shift-3;
        const unsigned top=shift+bits*(3-first), ipa=64-t0;
        // A short starting table or up to 16 concatenated tables.
        if (ipa<=top || ipa>top+bits+4) return Geometry;
        rootBytes=8u<<(ipa-top);
        root=ptr;
        if (!tableRange(root,rootBytes) || (output>48 && (root&63))) return Root;
        bound=ipa<32 ? 1ULL<<ipa : end32;
        ignoreAF=(control&(1ULL<<53)) && !(control&(1ULL<<56));
        return Ok;
    }

    // Slots are indexed by architectural level. Never dereference a table
    // outside the EFI handoff's permitted RAM. Discard the cache on each pass.
    struct Cache {
        uint64_t address[4]{};
        const volatile uint64_t *va[4]{};
        unsigned maps=0, steps=0;
    };
    struct Span { uint64_t pa=0, length=0; unsigned attr=0; };
    template<class Io> unsigned lookup(Io &io, Cache &c, uint64_t bus, Span &s, bool readOnly=false)
    {
        if (bus>=bound) return ShortWindow;
        if (++c.steps>1200000) return Limit;
        uint64_t at=root;
        for (unsigned l=first;l<=3;++l) {
            level=l;
            unsigned n=l==first ? rootBytes : 1u<<shift;
            unsigned pos=shift+bits*(3-l);
            uint64_t offset=bus&((1ULL<<pos)-1);
            s.length=(1ULL<<pos)-offset;
            if (s.length>bound-bus) s.length=bound-bus;
            if (!at) return Address;
            if (c.address[l]!=at) {
                if (!tableRange(at,n)) return Address;
                for (unsigned j=first;j<l;++j)
                    if (intersect(at,n,c.address[j],j==first ? rootBytes : 1u<<shift)) return Address;
                if (++c.maps>3072) return Limit;
                ++tables;
                c.va[l]=io.view(at,n,l);
                if (!c.va[l]) return Memory;
                c.address[l]=at;
            }
            uint64_t index=(bus>>pos)&((n>>3)-1);
            const uint64_t v=c.va[l][index];
            if (!(v&1)) { ++gaps; return Absent; }
            const uint64_t out=v&mask48&~4095ULL;
            if (out>=(1ULL<<output)) return Address;
            if (l<3 && (v&2)) {
                if (out&((1ULL<<shift)-1)) return Descriptor;
                at=out;
                continue;
            }
            if ((l==3 && !(v&2)) || !l || (l==1 && shift!=12) ||
                (out&((1ULL<<pos)-1)) || (v&(3ULL<<48))) return Descriptor;
            s.pa=out+offset;
            s.attr=(v>>2)&15;
            permissions=(v>>6)&3;
            af=(v>>10)&1;
            if (permissions!=3 && !(readOnly && permissions==1)) { ++denied; return Permission; }
            if (!af && !ignoreAF) { ++denied; return AccessFlag; }
            // Normal memory only. A device encoding is not a DMA pool.
            if (s.attr<5 || !(s.attr&3) || ((v>>8)&3)==1) return Attribute;
            return Ok;
        }
        return Descriptor;
    }

    template<class Io> unsigned match(Io &io,Cache &cache,uint64_t candidate)
    {
        unsigned done=0, attr=0;
        if ((candidate&(skip-1)) || candidate>=bound || bytes>bound-candidate)
            return ShortWindow;
        while (done<bytes-skip) {
            Span s{};
            unsigned rc=lookup(io,cache,candidate+skip+done,s);
            if (rc) return rc;
            if (s.pa!=physical+skip+done) return Different;
            if (done && attr!=s.attr) return Attribute;
            attr=s.attr;
            uint64_t left=bytes-skip-done;
            done+=unsigned(s.length<left ? s.length : left);
            if (done>best) best=done;
        }
        if (attribute && attribute!=attr) return Changed;
        attribute=attr;
        return Ok;
    }
    template<class Io> bool select(Io &io,const uint64_t *ste,unsigned id,unsigned id5,
                                   uint64_t pa,unsigned size)
    {
        physical=pa; bytes=size;
        if ((size!=(128u<<20) && size!=(64u<<20) && size!=(32u<<20)) ||
            (pa&(size-1)) || pa<0x90000000ULL || pa>end32-size) { error=Alignment; return false; }
        error=parse(ste,id,id5);
        if (error) return false;
        Cache c{};
        direct=match(io,c,pa);
        if (!direct) { mode=1; base=pa; return true; }
        if (direct==Address || direct==Memory || direct==Limit) { error=direct; return false; }
        error=direct;
        // A valid affine window has a 2 MiB-aligned bus base. Probe only
        // possible starts below 4 GiB. Verify every byte of each candidate
        // using block/page spans. Never stitch unrelated fragments together.
        for (uint64_t start=0;start+size<=bound;start+=skip) {
            if (start==pa) continue;
            Span s{};
            ++scanned;
            unsigned rc=lookup(io,c,start+skip,s);
            if (rc==Address || rc==Memory || rc==Limit) { error=rc; return false; }
            if (s.pa!=pa+skip) continue;
            ++candidates;
            if (!rc) rc=match(io,c,start);
            if (!rc) {
                base=start; mode=2; error=Ok; return true;
            }
            error=rc;
            if (rc==Address || rc==Memory || rc==Limit) return false;
        }
        return false;
    }
    template<class Io> bool recheck(Io &io)
    {
        if (error || !mode) return false;
        Cache c{};
        unsigned rc=match(io,c,base);
        if (rc) { error=rc; verified=0; return false; }
        ++checks;
        verified=bytes-skip;
        return true;
    }
};
