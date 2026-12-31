// SPDX-License-Identifier: BSD-2-Clause-Patent
// Context register layout from Arm SMMUv2. Register sequencing is based on
// X1EUsbXhci (Leo Zhang, BSD-2-Clause-Patent), limited to Surface 2076.
// No global/SMR writes. No other context's registers are modified.
#pragma once
#include "SurfaceUSB.h"

static constexpr unsigned m5Halted = 1u << 0;
static constexpr unsigned m5SystemError = 1u << 2;
static constexpr unsigned m5NotReady = 1u << 11;
static constexpr unsigned m5ControllerError = 1u << 12;
static constexpr unsigned m5StatusMask = m5Halted | m5SystemError | m5NotReady | m5ControllerError;

// The desktop opts in through its own prelinked personality and must have
// installed the URS0 boot-media notifier. The RAM test has no boot stores.
static inline bool m5_input_enabled(unsigned mode, bool desktopInput, bool bootMedia, unsigned diagnostic)
{
    return desktopInput ? mode == 6 && bootMedia : mode == 4 && !bootMedia && diagnostic == 1;
}

// URS0 as measured, whatever is plugged into it.
static inline bool m5_urs0_identity(const M5Report &s)
{
    return s.matches == 1 && s.host == 0x0a600000 && s.sid == 0x1420 &&
        s.cap == 0x01200030 && s.hcs == 0x02000340 && s.hcc == 0x0118ffc5 &&
        s.runtime == 0x1000 && s.page == 1 && s.ports == 2 &&
        s.id0 == 0x7c017eba && s.id1 == 0x6000006f && s.id2 == 0x5222 &&
        s.groups == 186 && s.cr0 == 0x00250406 && s.slot == 3 && s.smr == 0x80001420 &&
        s.s2cr == 0x03000003 && s.shared == 4;
}
static inline bool m5_storage_identity(const M5Report &s)
{
    return m5_urs0_identity(s) && !s.cmd && (s.sts & m5StatusMask) == m5Halted;
}
// And with the disk that the system starts from.
static inline bool m5_storage_route(const M5Report &s)
{
    return m5_found(&s) && m5_storage_identity(s) && s.connected == 2 && (s.portsc[1] & 3) == 3;
}
// 27.3-0.1.6: the power and the main clock of a controller, from two words of GCC (Linux, gcc-glymur.c: gcc_usb30_prim/sec_gdsc and
// _master_clk). A register of a controller without them resets the machine. The firmware starts the port that it boots from; when the
// system comes from the internal disk that is not certain any more.
static inline bool m5_powered(unsigned gdsc, unsigned clock)
{
    return gdsc != ~0u && clock != ~0u && gdsc >> 31 && !(clock >> 31) && clock & 1;
}

static inline bool m5_urs1_identity(const M5Report &s)
{
    // Slot 4 and the original context were observed with the input hub attached.
    return s.matches == 1 && s.host == 0x0a800000 && s.sid == 0x1460 &&
        s.cap == 0x01200030 && s.hcs == 0x02000340 && s.hcc == 0x0118ffc5 &&
        s.runtime == 0x1000 && s.page == 1 && s.ports == 2 && !(s.connected & ~3u) &&
        s.id0 == 0x7c017eba && s.id1 == 0x6000006f && s.id2 == 0x5222 &&
        s.groups == 186 && s.cr0 == 0x00250406 && s.slot == 4 &&
        s.smr == 0x80001460 && s.s2cr == 0x03000003;
}

static inline bool m5_urs1_route(const M5Report &s)
{
    return m5_urs1_identity(s) && !s.cmd && (s.sts & m5StatusMask) == m5Halted;
}

// USB2 part of the X1EUsbXhci DWC3 PHY workaround (Leo Zhang,
// BSD-2-Clause-Patent). Check the live IP and host mode independently of
// xHCI. Do not switch roles, change the SuperSpeed PHY or touch URS0.
struct M5InputPhy {
    static constexpr unsigned gctl = 0xc110, id = 0xc120, phy = 0xc200;
    static constexpr unsigned suspend = (1u << 6) | (1u << 8); // SUSPHY, ENBLSLPM
    unsigned ip = 0, before = 0, after = 0;
    enum Result { Skipped, AlreadyAwake, Applied, Unconfirmed };
    template<class Host> Result prepare(const M5Report &s, Host &io)
    {
        auto stopped = [&] {
            return !io.read(0x30) && (io.read(0x34) & m5StatusMask) == m5Halted &&
                   io.read(0) == s.cap && io.owned();
        };
        if (!m5_urs1_route(s) || s.connected != 1 || !stopped()) return Skipped;
        ip = io.read(id);
        if ((ip >> 16) != 0x3331 && (ip >> 16) != 0x3332) return Skipped;
        const unsigned mode = io.read(gctl);
        if ((mode & 0x3800u) != 0x1000u) return Skipped; // host, no core reset
        before = after = io.read(phy);
        if (!before || before & (1u << 31)) return Skipped; // no PHY reset
        if (!(before & suspend)) return AlreadyAwake;
        if (io.read(id) != ip || io.read(gctl) != mode || io.read(phy) != before || !stopped())
            return Skipped;
        io.write(phy, before & ~suspend);
        after = io.read(phy);
        return after == (before & ~suspend) ? Applied : Unconfirmed;
    }
};

// xHCI 5.4.1 and 5.4.2 allow HCRST on a halted controller. Recheck the
// live state, then wait for both reset completion and readiness.
//
// The firmware leaves a controller like that when something is plugged in at the
// start: seen on URS1 with a hub, and on URS0 with a USB-C adapter (USBSTS 1019),
// which stayed off for that start [measured, 27.3-0.9.43].
template<class IO>
static bool m5_reset_halted(const M5Report &s, IO &io, bool ours)
{
    constexpr unsigned haltedWithError = m5Halted | m5ControllerError;
    if (!ours || s.cmd || (s.sts & m5StatusMask) != haltedWithError ||
        io.command() || (io.status() & m5StatusMask) != haltedWithError) return false;
    io.resetHost();
    for (unsigned attempt = 0; attempt < 1000; ++attempt) {
        if (!io.command() && (io.status() & m5StatusMask) == m5Halted) return true;
        io.waitForReset();
    }
    return false;
}

template<class IO> static bool m5_reset_urs1(const M5Report &s, IO &io) { return m5_reset_halted(s, io, m5_urs1_identity(s) && s.connected); }
// Only with the system on the internal disk: otherwise this is the controller of the disk that it starts from.
template<class IO> static bool m5_reset_urs0(const M5Report &s, IO &io) { return m5_reset_halted(s, io, m5_urs0_identity(s)); }

enum class M5Route { Storage, Input };

// All indices are word offsets inside the measured one MiB aperture.
// In the host tests IO is a traceable array, never a real device.
template<class IO>
class M5Stream {
public:
    IO io;
    unsigned bank=0, cb=0, asid=0, vmid=0;
    unsigned step=0, used=0, enabled=0, tables=0, faults=0, ctl=0;
    unsigned expected=0, observed=0, restored=0, tcr2=0;
    unsigned route = 0;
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

    // This SMMU reports 8-bit VMIDs. Reserve every observed CBAR tag,
    // even on disabled banks. Keep zero for firmware. Context banks can
    // share cached translations when their VMID and ASID are identical.
    unsigned availableVMID(const M5Report &s) const
    {
        unsigned occupied[8]={1};
        for (unsigned i=0; i<(s.id1&255); ++i) {
            unsigned id=read(0x1000/4+i)&255;
            occupied[id>>5]|=1u<<(id&31);
        }
        for (unsigned id=254; id; --id)
            if (!(occupied[id>>5]&(1u<<(id&31)))) return id;
        return 0;
    }

    bool privateVMID(const M5Report &s) const
    {
        for (unsigned i=0; i<(s.id1&255); ++i) {
            if (i!=bank && (read(0x1000/4+i)&255)==vmid) return false;
        }
        return vmid!=0 && read(0x1000/4+bank)==(0x1f300u|vmid);
    }

    bool sync(bool initial=false)
    {
        if (!bank || !vmid || read(0x1000/4+bank)!=(0x1f300u|vmid)) return false;
        // CB TLBIALL targets the selected VMID, including stale global
        // entries. Subsequent non-global mappings only need TLBIASID.
        if (initial) io.write(cb+0x618/4, 0);
        else io.write(cb+0x610/4, asid);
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

    bool activate(const M5Report &s, uint64_t table, M5Route role = M5Route::Storage)
    {
        step=1;
        const bool allowed = role == M5Route::Storage ? m5_storage_identity(s) : m5_urs1_route(s);
        if (bank || !allowed || !table ||
            table >= (1ull<<36) || table%4096) return false;
        route=0xc00/4+s.slot;
        if (!unchanged(s)) return false;
        step=2;
        for (unsigned i=(s.id1&255)-1; i; --i) {
            if (idle(s,i)) {bank=i; break;}
        }
        if (!bank) return false;
        step=3;
        cb=(128+bank)*1024;
        asid=128+bank;
        vmid=availableVMID(s);
        if (!vmid) return false;
        // Snapshot *before* changing the address format. TTBR1 is disabled
        // by EPD1, but initialise it explicitly for this address space.
        const unsigned reg[] = {0x1800/4+bank, 0x1000/4+bank, cb+0x38/4, cb+0x3c/4,
            cb+0x10/4, cb+0x30/4, cb+0x20/4, cb+0x24/4, cb+0x28/4, cb+0x2c/4};
        const unsigned val[] = {1, 0x1f300u|vmid, 0xff, 0,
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
        if (step==0x20 && privateVMID(s) && unchanged(s) && !fault() && sync(true)) {
            step=0x21;
            // ASIDPNE is an optional broadcast-invalidation hint. The v3.3
            // readback was 0x27. Request exactly M, TRE, AFE and CFRE.
            expected=0x27;
            io.write(cb,expected);
            observed=read(cb);
            if (observed==expected && !fault() && privateVMID(s) && unchanged(s)) {
                step=0x22;
                expected = (s.s2cr & ~255u) | bank;
                io.write(route, expected);
                observed=read(route);
                if (observed==expected && !fault() && read(cb)==0x27 && privateVMID(s)) {
                    step=0x30;
                    return true;
                }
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
