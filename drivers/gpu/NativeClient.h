// SPDX-License-Identifier: MIT
// 26C60. The user client of the native route (NativeService.h), stage 1.
// It is opened on the IOAccelerator with type 0x4147, as upstream's driver
// is, and speaks the same tunnelled records. One client at a time, the test
// tool or WindowServer; rc23: and where WindowServer is that client, up to
// NativeApps::most applications beside it.
#pragma once
#include <IOKit/IOUserClient.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <sys/proc.h>
#include "NativeService.h"

// Buffers as upstream eaa3489 X1EAdrenoService.cpp allocates them: pageable
// descriptors without a kernel address, wired for their lifetime. The X2's
// SMMU context does not snoop the CPU's caches, so the zeros are written once
// through a write-combined view and no cached line of a page stays behind.
struct SurfaceNativeBacking {
    void *allocate(uint64_t bytes) {
        const uint64_t size=(bytes+16383)&~16383ull;
        auto *md=IOBufferMemoryDescriptor::inTaskWithOptions(TASK_NULL,
            static_cast<IOOptionBits>(kIODirectionInOut)|static_cast<IOOptionBits>(kIOMemoryMapperNone)|
            static_cast<IOOptionBits>(kIOMemoryPageable),size,4096);
        if (!md) return nullptr;
        if (md->prepare(kIODirectionInOut)!=kIOReturnSuccess) {md->release();return nullptr;}
        auto *view=md->createMappingInTask(kernel_task,0,kIOMapAnywhere|kIOMapWriteCombineCache);
        if (!view) {md->complete(kIODirectionInOut);md->release();return nullptr;}
        memset(reinterpret_cast<void *>(view->getVirtualAddress()),0,size);
        __asm__ volatile("dsb sy":::"memory");
        view->release();
        return md;
    }
    // RUN: how far the memory goes on from there without a gap, in whole pages.
    uint64_t phys(void *memory,unsigned offset,uint64_t &run) {
        IOByteCount length=0;
        const auto at=static_cast<IOMemoryDescriptor *>(memory)->getPhysicalSegment(offset,&length,kIOMemoryMapperNone);
        run=uint64_t(length)&~4095ull;
        return run ? uint64_t(at):0;
    }
    // rc14. The caller's own pages, pinned where they are (an IOSurface's, a
    // buffer made without a copy), as upstream eaa3489 X1EAdrenoService.cpp
    // (BSD-2-Clause-Patent) takes them: for reading and writing, or, where the
    // caller itself may only read them, for reading alone.
    // Only of the task that opened the client, and only while it is the one
    // that calls: the stored pointer is compared and never followed.
    task_t task=TASK_NULL;
    void *borrow(uint64_t address,uint64_t bytes,bool *readOnly) {
        const task_t caller=current_task();
        if (!task || caller!=task) return nullptr;
        for (int only=0;only<2;only++) {
            const IODirection way=only ? kIODirectionOut:kIODirectionInOut;
            auto *md=IOMemoryDescriptor::withAddressRange(mach_vm_address_t(address),mach_vm_size_t(bytes),way,caller);
            if (!md) return nullptr;
            if (md->prepare(way)==kIOReturnSuccess) {*readOnly=only;return md;}
            md->release();
        }
        return nullptr;
    }
    // Where the kernel reaches borrowed pages to clean the CPU's caches of them.
    void *view(void *memory,bool readOnly) {
        return static_cast<IOMemoryDescriptor *>(memory)->createMappingInTask(kernel_task,0,kIOMapAnywhere|(readOnly ? kIOMapReadOnly:0));
    }
    // Every line of the range leaves the caches: written back if the CPU
    // changed it, and read from memory the next time. Apple's kernels do
    // nothing in IOMemoryDescriptor::performOperation for this (their I/O is
    // coherent), so the lines are named one by one, as upstream's cleanInvalidateMd().
    void sync(void *view,uint64_t bytes) {
        auto *map=static_cast<IOMemoryMap *>(view);
        const auto at=map->getVirtualAddress();
        const uint64_t length=map->getLength()<bytes ? map->getLength():bytes;
        for (uint64_t i=0;i<length;i+=64) __asm__ volatile("dc civac, %0"::"r"(at+i):"memory");
        __asm__ volatile("dsb sy":::"memory");
    }
    void giveBack(void *memory,void *view,bool readOnly) {
        if (view) static_cast<IOMemoryMap *>(view)->release();
        auto *md=static_cast<IOMemoryDescriptor *>(memory);
        md->complete(readOnly ? kIODirectionOut:kIODirectionInOut);
        md->release();
    }
    void free(void *memory) {
        auto *md=static_cast<IOBufferMemoryDescriptor *>(memory);
        md->complete(kIODirectionInOut);
        md->release();
    }
    uint64_t now() {
        uint64_t t,ns;
        clock_get_uptime(&t);
        absolutetime_to_nanoseconds(t,&ns);
        return ns;
    }
    // As upstream XnuDisplay's awaitFrame() sleeps: to a deadline, shorter than IOSleep() can.
    IOLock *rest=nullptr;
    void nap(unsigned us) {
        if (!rest) {IOSleep(1);return;}
        AbsoluteTime until;
        clock_interval_to_deadline(us,kMicrosecondScale,&until);
        IOLockLock(rest);
        IOLockSleepDeadline(rest,this,until,THREAD_UNINT);
        IOLockUnlock(rest);
    }
};

class SurfaceNativeClient : public IOUserClient {
    OSDeclareDefaultStructors(SurfaceNativeClient)
    using Service=m7::NativeService<SurfaceNativeBacking>;
    static constexpr size_t tableBytes=sizeof(Service::Buffer)*m7::native::mostBuffers+
                                       sizeof(m7::NativeCall)*m7::native::mostCalls;
    IOService *display=nullptr;
    IOLock *lock=nullptr;
    void *table=nullptr;
    Service service{};
    unsigned closed=0;
    bool counted=false,departed=false;
public:
    // The test tool always. rc15: and WindowServer, where the boot put it on
    // the native route ("m7-native", X1ECpuMetal.cpp); 2 says it is that one.
    // rc23: 3 is an application beside it, which on the native route the test
    // tool is too.
    static unsigned allowed(unsigned route) {
        char name[32]={};
        proc_selfname(name,sizeof(name));
        if (!route) return !strcmp(name,"SurfaceNative") ? 1u:0u;
        return !strcmp(name,"WindowServer") ? 2u:3u;
    }
    // A place for the application that calls. None before WindowServer has the
    // GPU: the desktop comes first, and without it there is no service to share.
    static unsigned place(m7::NativeApps &apps,bool desktop) {
        if (!desktop) {__atomic_add_fetch(&apps.early,1u,__ATOMIC_RELAXED);return 0;}
        for (unsigned i=0;i<m7::NativeApps::most;i++) {
            unsigned none=0;
            auto &a=apps.app[i];
            if (!__atomic_compare_exchange_n(&a.taken,&none,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) continue;
            a.submits=a.done=a.gpuUs=a.peakUs=a.ownMiB=a.lentMiB=a.refused=0;
            a.pid=unsigned(proc_selfpid());
            memset(a.name,0,sizeof(a.name));
            proc_selfname(a.name,sizeof(a.name));
            __atomic_add_fetch(&apps.opens,1u,__ATOMIC_RELAXED);
            const unsigned now=__atomic_add_fetch(&apps.now,1u,__ATOMIC_RELAXED);
            if (m7::Broker::read(apps.peak)<now) m7::Broker::store(apps.peak,now);
            return i+1;
        }
        __atomic_add_fetch(&apps.full,1u,__ATOMIC_RELAXED);
        return 0;
    }
    // Takes the display reference, also when it refuses. rc15: DESKTOP is
    // the way WindowServer's pages are borrowed where the client is
    // WindowServer, and zero for the test tool, which chooses for itself.
    bool connect(m7::Broker &b,IOService *owner,unsigned desktop=0,bool app=false) {
        display=owner;
        auto *data=b.trace.data;
        lock=IOLockAlloc();
        service.backing.rest=IOLockAlloc();
        table=IOMallocZero(tableBytes);
        if (!data || !lock || !table) return false;
        if (app) {
            const unsigned at=place(data->apps,m7::Broker::read(data->nativeDesktop));
            if (!at) return false;
            service.app=at;
            serve(b);
            return true;
        }
        unsigned none=0;
        counted=__atomic_compare_exchange_n(&data->nativeClients,&none,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
        if (!counted) return false;
        ++data->native.v[m7::NativeStats::Opens];
        __atomic_store_n(&data->nativeDesktop,desktop ? 1u:0u,__ATOMIC_RELEASE);
        if (desktop) {
            __atomic_store_n(&data->nativeRoute,desktop,__ATOMIC_RELEASE);
            __atomic_store_n(&data->nativeBorrow,desktop,__ATOMIC_RELEASE);
        }
        serve(b);
        return true;
    }
    void serve(m7::Broker &b) {
        service.bridge=&b;
        // The task whose pages BoImport may pin: the one that opened this client.
        service.backing.task=current_task();
        service.buffers=static_cast<Service::Buffer *>(table);
        service.scratch=reinterpret_cast<m7::NativeCall *>(service.buffers+m7::native::mostBuffers);
    }
    IOReturn clientClose() override {
        if (!__atomic_exchange_n(&closed,1u,__ATOMIC_ACQ_REL)) {
            if (lock && service.bridge) {
                IOLockLock(lock);
                if (service.app) departed=service.closeApp();
                else service.close();
                IOLockUnlock(lock);
            }
            // The place is free when the close returns: Mesa opens the device
            // once to look at it and again to use it.
            leave();
            terminate();
        }
        return kIOReturnSuccess;
    }
    void leave() {
        if (service.app && service.bridge && __atomic_exchange_n(&departed,false,__ATOMIC_ACQ_REL)) {
            // The place goes to the next one only when nothing of this one is left in the tables.
            auto &apps=service.bridge->trace.data->apps;
            auto &a=apps.app[service.app-1];
            __atomic_add_fetch(&apps.pastSubmits,a.submits,__ATOMIC_RELAXED);
            __atomic_add_fetch(&apps.pastUs,a.gpuUs,__ATOMIC_RELAXED);
            __atomic_sub_fetch(&apps.now,1u,__ATOMIC_RELAXED);
            __atomic_store_n(&a.taken,0u,__ATOMIC_RELEASE);
        }
        if (__atomic_exchange_n(&counted,false,__ATOMIC_ACQ_REL) && service.bridge && service.bridge->trace.data) {
            __atomic_store_n(&service.bridge->trace.data->nativeDesktop,0u,__ATOMIC_RELEASE);
            __atomic_store_n(&service.bridge->trace.data->nativeClients,0u,__ATOMIC_RELEASE);
        }
    }
    void free() override {
        // Buffers that could not leave the window keep their pages wired. The
        // table itself holds nothing that the GPU reaches.
        if (service.app && !closed) departed=true;     // never started: nothing was mapped
        leave();
        if (table) IOFree(table,tableBytes);
        if (service.backing.rest) IOLockFree(service.backing.rest);
        if (lock) IOLockFree(lock);
        OSSafeReleaseNULL(display);
        IOUserClient::free();
    }
    IOReturn externalMethod(uint32_t,IOExternalMethodArguments *a,IOExternalMethodDispatch *,OSObject *,void *) override {
        if (!a || !lock || !service.bridge || isInactive() || m7::Broker::read(closed) || !display || display->isInactive())
            return kIOReturnNotReady;
        // A record of the interface fits the inline limit of IOKit.
        if (!a->structureInput || a->structureInputDescriptor || a->structureOutputDescriptor) return kIOReturnBadArgument;
        m7::StackGauge gauge;
        const bool measured=m7::armStack(gauge);
        size_t out=a->structureOutput ? a->structureOutputSize:0;
        int rc;
        if (const auto *wait=Service::waits(a->structureInput,a->structureInputSize)) {
            // Without the lock: another thread of the client submits meanwhile.
            out=0;
            rc=service.waitFence(wait);
        } else {
            IOLockLock(lock);
            // rc24: a call that waited here while another thread closed the client
            // comes too late. Its place may be another application's by now.
            const bool late=m7::Broker::read(closed)!=0;
            rc=late ? kIOReturnNotReady:service.tunnel(a->structureInput,a->structureInputSize,a->structureOutput,&out);
            IOLockUnlock(lock);
        }
        a->structureOutputSize=rc ? 0:uint32_t(out);
        if (measured && service.bridge->trace.data) m7::Broker::least(service.bridge->trace.data->callerStack,gauge.low());
        return IOReturn(rc);
    }
    // The CPU's view of a buffer, by the token of BoCpuMap. The caller asks
    // for a write-combined mapping: the GPU reads these pages past the caches.
    IOReturn clientMemoryForType(UInt32 type,IOOptionBits *options,IOMemoryDescriptor **memory) override {
        if (!options || !memory || !lock || m7::Broker::read(closed)) return kIOReturnBadArgument;
        *memory=nullptr;
        IOLockLock(lock);
        auto *b=m7::Broker::read(closed) ? nullptr:service.find(type);
        // Borrowed pages are the caller's own: they are not handed out again.
        auto *md=b && !b->borrowed ? static_cast<IOBufferMemoryDescriptor *>(b->memory):nullptr;
        if (md) md->retain();
        IOLockUnlock(lock);
        if (!md) return kIOReturnNotFound;
        *memory=md;
        *options=kIOMapWriteCombineCache;
        return kIOReturnSuccess;
    }
};
OSDefineMetaClassAndStructors(SurfaceNativeClient, IOUserClient)
