// SPDX-License-Identifier: MIT
// One pre-driver snapshot, on the SAM worker. No new polling or DMA owner.
// RAM mappings are read-only and released before publishing SurfaceWifiReady.
#pragma once
#include "ProbePath.h"
#include <libkern/c++/OSData.h>
#include <IOKit/IODeviceTreeSupport.h>

namespace surface6 {
struct ProbeMemory {
    M66Record pair[2]{};
    IOMemoryMap *maps[8]{}; // Independent four-level S1 and S2 read windows.
    M6Ram *ram=nullptr;
    M66Word kernel=0, span=0;
    static M66Word us(void *)
    {
        uint64_t t,n;
        clock_get_uptime(&t);
        absolutetime_to_nanoseconds(t,&n);
        return n/1000;
    }
    static IOMemoryMap *readMap(M66Word pa,unsigned n,bool nc)
    {
        auto *d=IOMemoryDescriptor::withPhysicalAddress(pa,n,kIODirectionOut);
        if (!d) return nullptr;
        auto *m=d->createMappingInTask(kernel_task,0,kIOMapAnywhere|kIOMapReadOnly|
                                      (nc?kIOMapWriteCombineCache:kIOMapCopybackCache));
        d->release();
        if (m && (!m->getVirtualAddress() || m->getLength()<n)) OSSafeReleaseNULL(m);
        return m;
    }
    static M66View view(void *ctx,M66Word pa,unsigned n,unsigned slot)
    {
        ProbeMemory &p=*static_cast<ProbeMemory *>(ctx);
        M66Word *v=p.pair[1].v;
        if (!p.ram || !v[M66_sealed] || slot>=sizeof(p.maps)/sizeof(p.maps[0])) return nullptr;
        M6Access a=M6CheckRam(p.ram,pa,n,p.kernel,p.span,false);
        if (!a.reason) {
            OSSafeReleaseNULL(p.maps[slot]);
            auto *m=readMap(pa,n,a.nc);
            p.maps[slot]=m;
            if (m) return reinterpret_cast<M66View>(m->getVirtualAddress());
        }
        v[M66_fault_reason]=a.reason ? a.reason : 6;
        v[M66_fault_rights]=a.access;
        v[M66_fault_kind]=a.kind;
        return nullptr;
    }
    static unsigned arg(const char *name,unsigned fallback=0)
    {
        unsigned x=0;
        return PE_parse_boot_argn(name,&x,sizeof(x)) ? x : fallback;
    }
    bool handoff(unsigned window,IOService *sam=nullptr)
    {
        const unsigned bytes=M6PoolSize(window);
        const M66Word pa=M66Word((window>>16)&255)<<24;
        if (!bytes || !(window&511) || (window&0xc000)!=0xc000) return false;
        auto *chosen=IORegistryEntry::fromPath("/chosen",gIODTPlane);
        if (!chosen) return false;
        auto *prop=OSDynamicCast(OSData,chosen->getProperty("dram-base"));
        if (prop && prop->getLength()==8) memcpy(&kernel,prop->getBytesNoCopy(),8);
        prop=OSDynamicCast(OSData,chosen->getProperty("dram-size"));
        if (prop && prop->getLength()==8) memcpy(&span,prop->getBytesNoCopy(),8);
        chosen->release();
        if (kernel<(1ULL<<32) || kernel>=(1ULL<<40) || !span || span>(1ULL<<40)-kernel) return false;
        ram=static_cast<M6Ram *>(IOMallocData(sizeof(*ram)));
        if (!ram) return false;
        if (sam) {
            // The radio allocator owns the original pages by the time the
            // desktop gate opens. Only accept a sealed kernel snapshot.
            unsigned size=sizeof(*ram);
            if (sam->callPlatformFunction("SurfaceDisplayMapRC27",false,ram,&size,nullptr,nullptr)
                !=kIOReturnSuccess) return false;
        } else {
            auto *m=readMap(pa,65536,false);
            if (!m) return false;
            memcpy(ram,reinterpret_cast<const void *>(m->getVirtualAddress()),sizeof(*ram));
            m->release();
        }
        if (!ram || !M6RamValid(ram,pa,bytes,kernel,span)) return false;
        M66Word *v=pair[1].v;
        v[M66_sealed]=1; v[M66_map_count]=ram->finalCount;
        v[M66_final_attempt]=ram->attempts;
        v[M66_pool]=pa; v[M66_pool_bytes]=bytes;
        v[M66_pool_kind]=M6BootData;
        if (M66Valid(&ram->probe,1) && ram->probe.v[M66_session]==v[M66_session] &&
            ram->probe.v[127]==v[M66_efi_crc] && ram->probe.v[M66_window]==window)
            pair[0]=ram->probe;
        const auto *x=ram->exitProof.v;
        if (pair[0].v[M66_session] && M66Valid(&ram->exitProof,3) &&
            x[M66_session]==v[M66_session] && x[M66_efi_crc]==v[M66_efi_crc] &&
            x[M66_final_attempt]==ram->attempts) {
            v[M66_edges]=x[M66_edges]; v[M66_cursors]=x[M66_cursors];
            v[M66_exit_info]=x[M66_exit_info];
            v[M66_revision]=pair[0].v[M66_revision];
            v[M66_iort_policy]=pair[0].v[M66_iort_policy];
        }
        return true;
    }
    void releaseMaps() {
        for (auto &m : maps) OSSafeReleaseNULL(m);
        if (ram) { IOFreeData(ram,sizeof(*ram)); ram=nullptr; }
    }
};
#ifndef SURFACE_M7
struct Probe : ProbeMemory {
    M6Ram *snapshot=nullptr; // private, immutable until SurfaceSAM::free
    void forget() {
        auto *p=__atomic_exchange_n(&snapshot,nullptr,__ATOMIC_ACQ_REL);
        if (p) IOFreeData(p,sizeof(*p));
    }
    void rootInfo(M66Word *v)
    {
        const auto a=v[M66_root] ? v[M66_root] : pair[0].v[M66_root];
        if (!a || !v[M66_sealed]) return;
        const auto *r=M6FindRun(ram->finalMap,ram->finalCount,a);
        const auto *end=M6FindRun(ram->finalMap,ram->finalCount,a+4096);
        v[M66_final_root_kind]=r ? r->kind : M6Other;
        v[M66_root_last_kind]=end ? end->kind : M6Other;
        if (r) {
            v[M66_final_root_base]=r->base;
            v[M66_final_root_span]=r->bytes;
            v[M66_final_root_flags]=ram->finalAttributes[r-ram->finalMap];
        }
        if (end) v[M66_root_last_flags]=ram->finalAttributes[end-ram->finalMap];
    }
    void capture(unsigned board,unsigned fabric,unsigned pci,unsigned window,unsigned proof,
                 const Wifi &wifi,const Window &root,const Window &ep)
    {
        M66Io io={static_cast<ProbeMemory *>(this),view,us,us(nullptr)};
        M66Word *v=pair[1].v;
        v[M66_magic]=M66_SIGNATURE; v[M66_phase]=2;
        v[M66_session]=arg("m66-id"); v[M66_file_result]=arg("m66-rc",1);
        v[M66_file_us]=arg("m66-us"); v[M66_efi_crc]=arg("m66-crc");
        v[M66_efi_result]=arg("m66-efi");
        v[M66_board]=board; v[M66_fabric]=fabric; v[M66_pci]=pci; v[M66_window]=window;
        M66Cpu(v);
        v[M66_result]=M66_NoRoute;
        if (v[M66_session] && M6Has(board,M6_PCI) && (fabric&31)==31 && (pci&0xffff)==0x3804 &&
            (proof&0x300040)==0x100000 && (proof&15)>=6) {
            // A failed PCI recheck still preserves the original EFI record.
            bool ok=handoff(window);
            v[M66_sequence]=pair[0].v[M66_sequence];
            v[M66_result]=ok ? M66_NoDevice : M66_NoMap;
            if (wifi.match && wifi.route==2 && root.data && ep.data) {
                v[M66_ecam]=Wifi::ecam; v[M66_segment]=4; v[M66_rid]=256;
                v[M66_sid]=M66_SID; v[M66_smmu]=M66_MMIO;
                v[M66_bridge]=root.get(0); v[M66_buses]=root.get(0x18);
                v[M66_mem]=root.get(0x20); v[M66_prefetch]=root.get(0x24);
                v[M66_prefetch_base_hi]=root.get(0x28); v[M66_prefetch_limit_hi]=root.get(0x2c);
                v[M66_bridge_read]=17 | ((root.get(4)&7)<<1); v[M66_link]=wifi.lnk;
                v[M66_device]=ep.get(0); v[M66_class]=ep.get(8); v[M66_pm]=wifi.pm;
                v[M66_command]=ep.get(4)&65535;
                v[M66_bar_lo]=ep.get(0x10); v[M66_bar_hi]=ep.get(0x14);
                if (!wifi.command && !wifi.pm && wifi.aperture==(window&511) &&
                    wifi.vectors==32 && wifi.msi==1 && wifi.bar==7 &&
                    v[M66_bridge]==0x012017cb && (v[M66_buses]&0xffffff)==0x10100) {
                    Window smmu;
                    v[M66_result]=M66_NoMmio;
                    if (smmu.open(M66_MMIO,4096))
                        v[M66_result]=M66Sample(v,&io,reinterpret_cast<const volatile unsigned *>(smmu.data));
                    smmu.close();
                }
            }
            rootInfo(v);
            if (ok && pair[0].v[M66_session] && v[M66_sealed]) {
                M6Ram *empty=nullptr;
                if (__atomic_compare_exchange_n(&snapshot,&empty,ram,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED))
                    ram=nullptr;
            }
        }
        releaseMaps();
        v[M66_elapsed_us]=us(nullptr)-io.start;
        v[127]=M66Crc(&pair[1]);
    }
};
#endif
} // namespace surface6
