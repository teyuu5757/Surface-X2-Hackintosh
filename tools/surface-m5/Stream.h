// SPDX-License-Identifier: BSD-2-Clause-Patent
// Context register layout from Arm SMMUv2. Register sequencing is based on
// X1EUsbXhci (Leo Zhang, BSD-2-Clause-Patent), limited to the measured URS0.
// No global/SMR writes. No other context's registers are modified.
#pragma once
#include "SurfaceUSB.h"

static inline bool m5_storage_route(const M5Report &s)
{
    return m5_found(&s) && s.host == 0x0a600000 && s.sid == 0x1420 &&
        s.cap == 0x01200030 && s.hcs == 0x02000340 && s.hcc == 0x0118ffc5 &&
        s.runtime == 0x1000 && s.page == 1 && s.ports == 2 && s.connected == 2 &&
        (s.portsc[1] & 3) == 3 && !s.cmd && (s.sts & 0x1805) == 1 &&
        s.id0 == 0x7c017eba && s.id1 == 0x6000006f && s.id2 == 0x5222 &&
        s.groups == 186 && s.cr0 == 0x00250406 && s.slot == 3 && s.smr == 0x80001420 &&
        s.s2cr == 0x03000003 && s.shared == 4;
}

// All indices are word offsets inside the measured one MiB aperture.
// In the host tests IO is a traceable array, never a real device.
template<class IO>
class M5Stream {
public:
    IO io;
    unsigned bank=0, cb=0, asid=0;
    unsigned step=0, used=0, enabled=0, tables=0, faults=0, ctl=0;
    unsigned expected=0, observed=0, restored=0, tcr2=0;
    static constexpr unsigned route = 0xc00/4 + 3;
    static constexpr unsigned words = 0x100000/4;
    unsigned read(unsigned i) const { return io.read(i); }
    // FORMAT describes an existing fault, it does not indicate one.
    static constexpr unsigned fsrMask=0xc00001fe;
    unsigned fault() const { return cb ? read(cb+0x58/4)&fsrMask : 0; }

    // Arm IHI 0062D.c pp. 333-338. Use a defined 4 KiB TG1 even with the
    // upper walk disabled. Both TnSZ values describe 36-bit ranges.
    static constexpr unsigned tcrValue=(2u<<30) | (1u<<23) | (28u<<16) | 0x351c;
    static constexpr unsigned tcr2Value=(7u<<15) | 1u;
    static bool compatible(const M5Report &s, unsigned index, unsigned want, unsigned got)
    {
        // Surface 2076 v3.2: TBI1 and TBI0 both read back set. They apply
        // to full 64-bit tagged inputs only. IDR2.UBS=2 is the measured
        // 40-bit upstream bus. Neither AS, PASize nor SEP may differ.
        return got==want || (index==4 && s.id2==0x5222 && want==tcr2Value &&
                             got==(tcr2Value|0x60));
    }

    static bool unusedBase(unsigned lo, unsigned hi)
    {
        // A disabled bank can have indeterminate TTBR fields. Reserve any
        // plausible table in the board's entire low 64 GiB, including RAM
        // outside our allocation. Ignore ASID and bits above the 40-bit OAS.
        if (lo==~0u || hi==~0u) return false;
        return (!lo && !hi) || (hi&0xf0);
    }

    bool idle(const M5Report &s, unsigned i)
    {
        if (i==0 || i >= (s.id1 & 255)) return false;
        if (i == (s.s2cr & 255)) { ++used; return false; }
        for (unsigned j=0; j<s.groups; ++j) {
            if ((read(0x800/4+j)>>31) && (read(0xc00/4+j) & 0x300ff)==i) {
                ++used;
                return false;
            }
        }
        unsigned b=(128+i)*1024;
        if (b+1024>words) return false;
        ctl=read(b);
        if (ctl&1) { ++enabled; return false; }
        if ((read(b+0x58/4)&fsrMask) || (read(b+0x7f4/4)&1)) {
            ++faults;
            return false;
        }
        if (!unusedBase(read(b+0x20/4),read(b+0x24/4)) ||
            !unusedBase(read(b+0x28/4),read(b+0x2c/4))) {
            ++tables;
            return false;
        }
        return true;
    }

    bool sync()
    {
        if (!bank) return false;
        io.write(cb+0x610/4, asid);
        io.write(cb+0x7f0/4, 0);
        for (unsigned j=0; j<1000; ++j) {
            if (!(read(cb+0x7f4/4)&1)) return true;
            io.pause();
        }
        return false;
    }

    bool unchanged(const M5Report &s) const
    {
        if (read(0)!=s.cr0 || read(8)!=s.id0 || read(9)!=s.id1 || read(10)!=s.id2 ||
            read(0x800/4+s.slot)!=s.smr || read(route)!=s.s2cr) return false;
        for (unsigned i=0; i<s.groups; ++i) {
            unsigned smr=read(0x800/4+i);
            if (i!=s.slot && m5_smr(s.sid,smr)) return false;
            if (bank && (smr>>31) && (read(0xc00/4+i)&0x300ff)==bank) return false;
        }
        return io.halted();
    }

    bool activate(const M5Report &s, uint64_t table)
    {
        step=1;
        if (bank || !m5_storage_route(s) || !unchanged(s) || !table ||
            table >= (1ull<<36) || table%4096) return false;
        step=2;
        for (unsigned i=(s.id1&255)-1; i; --i) {
            if (idle(s,i)) {bank=i; break;}
        }
        if (!bank) return false;
        step=3;
        cb=(128+bank)*1024;
        asid=128+bank;
        // Snapshot *before* changing the address format. TTBR1 is disabled
        // by EPD1, but initialise it explicitly for this address space.
        const unsigned reg[] = {0x1800/4+bank, 0x1000/4+bank, cb+0x38/4, cb+0x3c/4,
            cb+0x10/4, cb+0x30/4, cb+0x20/4, cb+0x24/4, cb+0x28/4, cb+0x2c/4};
        const unsigned val[] = {1, 0x1f300u, 0xff, 0,
            tcr2Value, tcrValue, static_cast<unsigned>(table),
            static_cast<unsigned>(table>>32) | (asid<<16), 0, asid<<16};
        constexpr unsigned count=sizeof(reg)/sizeof(reg[0]);
        unsigned saved[count];
        unsigned before=ctl;
        for (unsigned i=0; i<count; ++i) {
            saved[i]=read(reg[i]);
            if (saved[i]==~0u) return false;
        }
        if (!unchanged(s) || !idle(s,bank) || ctl!=before) return false;
        for (unsigned i=0; i<count; ++i) if (saved[i]!=read(reg[i])) return false;
        step=4;
        io.write(cb,0);
        observed=read(cb);
        if (observed&1) return false;
        unsigned written=0;
        for (unsigned i=0; i<count; ++i) {
            step=0x10+i;
            expected=val[i];
            io.write(reg[i],expected);
            ++written;
            observed=read(reg[i]);
            if (i==4) tcr2=observed;
            if (!compatible(s,i,expected,observed)) break;
            if (written==count) step=0x20;
        }
        // Check for aliasing or changes after both halves of each TTBR
        // have been programmed, while the host and translation are off.
        if (step==0x20) {
            for (unsigned i=0; i<count; ++i) {
                expected=i==4 ? tcr2 : val[i];
                observed=read(reg[i]);
                if (observed!=expected) {step=0x40+i; break;}
            }
        }
        if (step==0x20 && sync() && unchanged(s) && !fault()) {
            step=0x21;
            expected=0x1027;
            io.write(cb,expected);
            observed=read(cb);
            if ((observed&0x11ff)==expected && !fault() && unchanged(s)) {
                step=0x22;
                expected = (s.s2cr & ~255u) | bank;
                io.write(route, expected);
                observed=read(route);
                if (observed==expected) {step=0x30; return true;}
                // No controller publication after a failed readback.
                io.write(route,s.s2cr);
                if (read(route)!=s.s2cr) return false;
            }
            io.write(cb,0);
            if (read(cb)&1) return false;
        }
        // Restore format before TTBRs and restore the disabled SCTLR last.
        for (unsigned i=0; i<written; ++i) io.write(reg[i],saved[i]);
        io.write(cb,ctl);
        if (read(cb)!=ctl || read(route)!=s.s2cr) return false;
        for (unsigned i=0; i<count; ++i) if (read(reg[i])!=saved[i]) return false;
        restored=1;
        return false;
    }
};
