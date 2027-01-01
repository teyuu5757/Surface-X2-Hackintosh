// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Surface 2076 WCN7850. Only the boot worker writes these counters.
// No access to any device outside the verified PCI4 endpoint.
#pragma once
#include "MhiPort.h"
struct M6Mhi {
    unsigned seen=0, failed=0, error=0, ee=0, state=0, pm=0;
    unsigned polls=0, resets=0, initial=0, final=0, first=0, image=0;
    unsigned bhi=0, bhie=0, bootError=0, elapsed=0, repaired=0, rejected=0;
    unsigned contexts=0, readback=0, tx=0, debug=0, detail=0;
    uint64_t start=0, firstBus=0;
    static constexpr unsigned chunk=512*1024, maxEntries=32, bytes=6090816;
    enum { Bounds=1, Address, Shape, Contents, Offline, Unstable, Command, Context, Mapping, Visibility, Registers };
    int reject(unsigned why,int rc=-5) {
        if (!rejected) rejected=why;
        return rc;
    }
    void mark(unsigned event,int ret,unsigned execution,unsigned dev,unsigned power,
              unsigned status,unsigned code,uint64_t now)
    {
        if (!event || event>M6Mission) return;
        if (!seen) start=now;
        seen|=1u<<(event-1);
        // Catch the first inner error before mhi_power_down or STE restoration.
        if (failed) return;
        ee=execution&255; state=dev&255; pm=power&65535;
        if (event==M6BhiReply) { bhi=status&3; bootError=code; }
        if (event==M6BhieReply) bhie=status&3;
        elapsed=unsigned(now-start);
        if (ret) { failed=event; error=unsigned(ret); }
    }
    static bool window(uint64_t base,uint64_t size) {
        return !(base&(M6_WIFI_CONTROL_BYTES-1)) && (size==32u<<20 || size==64u<<20 || size==128u<<20)
            && base<=(1ULL<<32)-size;
    }
    template<class Io> int settle(Io &io)
    {
        // The boot ROM can be visible while the reset is still completing.
        // Do not wait for READY here. It is only required after the first image.
        unsigned stable=0;
        for (unsigned i=0;i<101;++i) {
            if (i) io.delay();
            if (!io.online()) return reject(Offline);
            const unsigned off=io.reg(0x28);
            if (!validOffset(off,io.span())) return reject(Bounds);
            const unsigned ctrl=io.reg(0x38), status=io.reg(0x48), env=io.reg(off+0x28);
            if (ctrl==~0u || status==~0u || env==~0u) return reject(Offline);
            const unsigned sample=(ctrl&2) | (status&0xff05u) | ((env&255u)<<16);
            if (!polls) initial=sample;
            ++polls;
            if (ctrl&2) ++resets;
            if ((ctrl&2) || (status&4) || env!=0 || (i && final!=sample)) stable=0;
            else ++stable;
            final=sample;
            if (stable>=2) return 0;
        }
        return reject(Unstable,-110);
    }
    static bool validOffset(unsigned off,unsigned limit) {
        return limit>=0x100 && off>=0x80 && !(off&3) && off<=limit-0x48;
    }
    // Contexts are owned by the host until the controller receives them.
    // Never invalidate the asynchronous event buffers from this path.
    template<class Io> int context(Io &io,const void *ptr,uint64_t bus,uint64_t len,unsigned index)
    {
        if (index>=3 || !ptr || !window(io.base(),io.size()) || (bus&63) ||
            !M6WifiPayload(bus,len,io.base(),io.size()) || len>65536 ||
            ptr!=io.address(bus) || !io.online() || !io.mapped(bus,len))
            return reject(Context);
        io.cleanData(bus,unsigned(len));
        contexts|=1u<<index;
        return 0;
    }
    // Do not export bus addresses from the kernel. Only report how the
    // programmed image and the ROM diagnostics relate to the requested DMA.
    int programmed(unsigned lo,unsigned hi,unsigned len)
    {
        tx=1;
        if (firstBus && lo==unsigned(firstBus) && hi==unsigned(firstBus>>32)) tx|=2;
        if (len==chunk) tx|=4;
        if (tx!=7 || contexts!=7 || !(readback&1)) return reject(Registers);
        return 0;
    }
    void feedback(unsigned lo,unsigned hi,unsigned n)
    {
        debug=1;
        if (firstBus && lo==unsigned(firstBus) && hi==unsigned(firstBus>>32)) debug|=2;
        if (n==chunk) debug|=4;
        if ((lo|hi|n)==0) debug|=8;
        if (lo==~0u && hi==~0u && n==~0u) debug|=16;
        if (n<=chunk) detail=n;
    }
    // Validate against BOTH the allocated payload and the signed-off amss
    // bytes. The DMA control block, including the SMMU tables, is excluded.
    template<class Io> int sync(Io &io,const void *ptr,uint64_t bus,uint64_t len,bool vector)
    {
        if (!window(io.base(),io.size()) || !ptr ||
            !M6WifiPayload(bus,len,io.base(),io.size()) || (bus&63) ||
            ptr!=io.address(bus) || !io.online()) return reject(Address);
        if (!io.mapped(bus,len)) return reject(Mapping);
        if (!vector) {
            if (len!=chunk) return reject(Shape);
            if (!io.matches(bus,0,chunk)) return reject(Contents);
            // Compare once before and once after clean+invalidate. The
            // second comparison cannot be satisfied by the original dirty
            // CPU lines. It is still not evidence of a PCIe completion.
            io.cleanData(bus,chunk);
            if (!io.matches(bus,0,chunk)) return reject(Visibility);
            io.cleanData(bus,chunk);
            firstBus=bus;
            readback|=1;
            first=chunk>>10;
            return 0;
        }
        // This exact firmware contains a single image. The extended transfer
        // includes its initial segment again. Check the complete vector first.
        const unsigned count=(bytes+chunk-1)/chunk;
        if (len!=count*16 || count>maxEntries) return reject(Shape);
        const auto *list=static_cast<const uint8_t *>(ptr);
        uint64_t addresses[maxEntries]{};
        unsigned sizes[maxEntries]{},done=0;
        for (unsigned i=0;i<count;++i) {
            uint64_t addr=0,n=0;
            __builtin_memcpy(&addr,list+16*i,8);
            __builtin_memcpy(&n,list+16*i+8,8);
            const unsigned want=bytes-done<chunk ? bytes-done : chunk;
            if (n!=want || (addr&63) || !M6WifiPayload(addr,n,io.base(),io.size()) ||
                (addr<bus+len && bus<addr+n)) return reject(Shape);
            for (unsigned j=0;j<i;++j)
                if (addr<addresses[j]+sizes[j] && addresses[j]<addr+n) return reject(Shape);
            if (!io.mapped(addr,n)) return reject(Mapping);
            if (!io.matches(addr,done,want)) return reject(Contents);
            addresses[i]=addr; sizes[i]=want; done+=want;
        }
        for (unsigned i=0;i<count;++i) io.cleanData(addresses[i],sizes[i]);
        io.cleanData(bus,unsigned(len));
        done=0;
        for (unsigned i=0;i<count;++i) {
            uint64_t addr=0,n=0;
            __builtin_memcpy(&addr,list+16*i,8);
            __builtin_memcpy(&n,list+16*i+8,8);
            if (addresses[i]!=addr || sizes[i]!=n || !io.matches(addr,done,sizes[i]))
                return reject(Visibility);
            done+=sizes[i];
        }
        for (unsigned i=0;i<count;++i) io.cleanData(addresses[i],sizes[i]);
        io.cleanData(bus,unsigned(len));
        readback|=2;
        image=count;
        return 0;
    }
};
