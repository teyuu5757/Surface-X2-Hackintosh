// SPDX-License-Identifier: MIT
// 26C60. The user client of the native route (NativeService.h), stage 1.
// It is opened on the IOAccelerator with type 0x4147, as upstream's driver
// is, and speaks the same tunnelled records. One client at a time, and only
// the test tool: this build does not offer the route to applications.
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
    uint64_t phys(void *memory,unsigned offset) {
        IOByteCount length=0;
        const auto at=static_cast<IOMemoryDescriptor *>(memory)->getPhysicalSegment(offset,&length,kIOMemoryMapperNone);
        return length>=4096 ? uint64_t(at):0;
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
    bool counted=false;
public:
    // The test tool always. rc15: and WindowServer, where the boot put it on
    // the native route ("m7-native", X1ECpuMetal.cpp); 2 says it is that one.
    static unsigned allowed(unsigned route) {
        char name[32]={};
        proc_selfname(name,sizeof(name));
        return !strcmp(name,"SurfaceNative") ? 1u:route && !strcmp(name,"WindowServer") ? 2u:0u;
    }
    // Takes the display reference, also when it refuses. rc15: DESKTOP is
    // the way WindowServer's pages are borrowed where the client is
    // WindowServer, and zero for the test tool, which chooses for itself.
    bool connect(m7::Broker &b,IOService *owner,unsigned desktop=0) {
        display=owner;
        auto *data=b.trace.data;
        lock=IOLockAlloc();
        table=IOMallocZero(tableBytes);
        if (!data || !lock || !table) return false;
        unsigned none=0;
        counted=__atomic_compare_exchange_n(&data->nativeClients,&none,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
        if (!counted) return false;
        ++data->native.v[m7::NativeStats::Opens];
        __atomic_store_n(&data->nativeDesktop,desktop ? 1u:0u,__ATOMIC_RELEASE);
        if (desktop) {
            __atomic_store_n(&data->nativeRoute,desktop,__ATOMIC_RELEASE);
            __atomic_store_n(&data->nativeBorrow,desktop,__ATOMIC_RELEASE);
        }
        service.bridge=&b;
        // The task whose pages BoImport may pin: the one that opened this client.
        service.backing.task=current_task();
        service.buffers=static_cast<Service::Buffer *>(table);
        service.scratch=reinterpret_cast<m7::NativeCall *>(service.buffers+m7::native::mostBuffers);
        return true;
    }
    IOReturn clientClose() override {
        if (!__atomic_exchange_n(&closed,1u,__ATOMIC_ACQ_REL)) {
            if (lock && service.bridge) {
                IOLockLock(lock);
                service.close();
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
        if (__atomic_exchange_n(&counted,false,__ATOMIC_ACQ_REL) && service.bridge && service.bridge->trace.data) {
            __atomic_store_n(&service.bridge->trace.data->nativeDesktop,0u,__ATOMIC_RELEASE);
            __atomic_store_n(&service.bridge->trace.data->nativeClients,0u,__ATOMIC_RELEASE);
        }
    }
    void free() override {
        // Buffers that could not leave the window keep their pages wired. The
        // table itself holds nothing that the GPU reaches.
        leave();
        if (table) IOFree(table,tableBytes);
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
        IOLockLock(lock);
        const int rc=service.tunnel(a->structureInput,a->structureInputSize,a->structureOutput,&out);
        IOLockUnlock(lock);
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
        auto *b=service.find(type);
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
