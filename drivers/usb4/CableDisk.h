// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The disk behind a Thunderbolt or USB4 cable as the system has it: like the internal one (drivers/storage/SurfaceNVMe.cpp), with the same distribution of
// requests over many commands (DiskLanes.h), but one that may go at any moment. Then everything that was asked has an answer, an error, and the disk is
// taken out of the system; whoever still holds it is told that there is none.
//
// One thread serves the requests, that of the cable (SurfaceUSB4.cpp), for as long as the disk is there. No helpers copy: the cable is slower than one
// processor. The object that the system has is new for each plug; CableServe is one, and stays.
#pragma once
#ifndef SURFACE_FAKE_IOKIT                              // tests/usb4/serve.cpp has the few parts of it that are used here, and its own board
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/storage/IOBlockStorageDevice.h>
#include <IOKit/storage/IOStorageDeviceCharacteristics.h>
#include <IOKit/storage/IOStorageProtocolCharacteristics.h>
#include "TunnelBoard.h"
#endif
#include "../storage/DiskLanes.h"

namespace {
struct CableRequest : surface6::DiskRequest {
    IOMemoryDescriptor *buffer;
    IOStorageCompletion completion;
    IOReturn result;
    bool waits, finished;                               // somebody sleeps until it is FINISHED
};
} // namespace
struct CableServe;

class SurfaceCableDisk : public IOBlockStorageDevice {
    OSDeclareDefaultStructors(SurfaceCableDisk)
public:
    CableServe *serve;
    UInt64 sectors, sectorBytes;
    unsigned life;                                      // which plug it was made for
    char product[41], revision[9], none[1];
    bool writes;
    // The system asks when nobody holds the disk any more and all is written, and says of any other answer that the disk could not be ejected.
    IOReturn doEjectMedia() override { return kIOReturnSuccess; }
    IOReturn doFormatMedia(UInt64) override { return kIOReturnUnsupported; }
    UInt32 doGetFormatCapacities(UInt64 *all, UInt32 room) const override { if (all && room) all[0] = sectors * sectorBytes; return 1; }
    char *getVendorString() override { return none; }
    char *getProductString() override { return product; }
    char *getRevisionString() override { return revision; }
    char *getAdditionalDeviceInfoString() override { return none; }
    IOReturn reportBlockSize(UInt64 *size) override { *size = sectorBytes; return kIOReturnSuccess; }
    IOReturn reportEjectability(bool *is) override { *is = false; return kIOReturnSuccess; }
    IOReturn reportMaxValidBlock(UInt64 *last) override { *last = sectors - 1; return kIOReturnSuccess; }
    IOReturn reportMediaState(bool *present, bool *changed) override { *present = true; if (changed) *changed = false; return kIOReturnSuccess; }
    IOReturn reportRemovability(bool *is) override { *is = false; return kIOReturnSuccess; }
    IOReturn reportWriteProtection(bool *is) override { *is = !writes; return kIOReturnSuccess; }
    IOReturn getWriteCacheState(bool *) override { return kIOReturnUnsupported; }
    IOReturn setWriteCacheState(bool) override { return kIOReturnUnsupported; }
    IOReturn doUnmap(IOBlockStorageDeviceExtent *, UInt32, IOStorageUnmapOptions) override { return kIOReturnUnsupported; }
    IOReturn doSynchronize(UInt64, UInt64, IOStorageSynchronizeOptions) override;
    IOReturn doAsyncReadWrite(IOMemoryDescriptor *buffer, UInt64 first, UInt64 count, IOStorageAttributes *, IOStorageCompletion *completion) override;
    void describe();
};

struct CableServe {
    using Request = CableRequest;
    using Reader = TunnelReader;
    using Lanes = surface6::DiskLanes<Request, Reader, CableServe>;
    static constexpr unsigned spares = 256;             // so that a request needs no new memory while the system writes memory out
    IOLock *lock = nullptr;
    Request *spare = nullptr, *unused = nullptr;
    surface6::DiskLine<Request> line{};
    surface6::DiskCount count{};
    unsigned *asked = nullptr;                          // for the processor's clock (drivers/cpu/CpuScale.h)
    Reader *reader = nullptr;
    uint8_t *data = nullptr;
    unsigned life = 0;
    bool letting = false, held = false;                 // HELD: there is a disk that wants to be told; the caller of RUN takes it back
    bool open = false, closing = false;                 // OPEN: with LOCK, requests of LIFE are taken. CLOSING: the system ends

    // LET: the disk is let go of in good order, by STAYS itself. END: the same because the system ends; waits for it, but not for ever.
    void let() { letting = true; }
    void end()
    {
        IOLockLock(lock);
        closing = true;
        IOLockWakeup(lock, &line, true);
        IOLockUnlock(lock);
        for (unsigned i = 0; i < 10000 && __atomic_load_n(&held, __ATOMIC_ACQUIRE); ++i) IOSleep(1);
    }
    bool begin()
    {
        if (lock) return true;
        spare = IONewZero(Request, spares);
        if (!spare || !(lock = IOLockAlloc())) return false;
        for (unsigned i = 0; i < spares; ++i) { spare[i].next = unused; unused = spare + i; }
        return true;
    }
    // By whoever wants something of the disk.
    Request *request()
    {
        IOLockLock(lock);
        Request *r = unused;
        if (r) unused = static_cast<Request *>(r->next);
        IOLockUnlock(lock);
        if (!r) return IONewZero(Request, 1);
        bzero(r, sizeof(*r));
        return r;
    }
    void done(Request *r)
    {
        if (r < spare || r >= spare + spares) { IODelete(r, Request, 1); return; }
        IOLockLock(lock);
        r->next = unused;
        unused = r;
        IOLockUnlock(lock);
    }
    // False: the disk of that plug is gone.
    bool ask(Request *r, unsigned of)
    {
        if (asked) __atomic_add_fetch(asked, 1, __ATOMIC_RELAXED);
        IOLockLock(lock);
        const bool there = open && of == life;
        if (there) { line.add(r); IOLockWakeup(lock, &line, true); }
        IOLockUnlock(lock);
        return there;
    }
    IOReturn flush(unsigned of)
    {
        Request r{};
        r.kind = Request::Flush;
        r.waits = true;
        if (!ask(&r, of)) return kIOReturnNoDevice;
        IOLockLock(lock);
        while (!r.finished) IOLockSleep(lock, &r, THREAD_UNINT);
        IOLockUnlock(lock);
        return r.result;
    }

    // For DiskLanes.h, by the cable's thread.
    Request *pull()
    {
        if (!__atomic_load_n(&line.head, __ATOMIC_ACQUIRE)) return nullptr;
        IOLockLock(lock);
        Request *r = line.take();
        IOLockUnlock(lock);
        return r;
    }
    bool prepare(Request &r) { r.result = __atomic_load_n(&open, __ATOMIC_ACQUIRE) ? kIOReturnSuccess : kIOReturnNoDevice; return !r.result; }
    bool hand(const Lanes::Job &) { return false; }
    bool put(Request &r, uint64_t sector, unsigned lane, unsigned n)
    {
        const IOByteCount size = n * reader->sectorBytes;
        return r.buffer->readBytes(sector * reader->sectorBytes, data + reader->dataOf(lane), size) == size;
    }
    bool take(Request &r, uint64_t sector, unsigned lane, unsigned n)
    {
        const IOByteCount size = n * reader->sectorBytes;
        return r.buffer->writeBytes(sector * reader->sectorBytes, data + reader->dataOf(lane), size) == size;
    }
    void over(Request &r)
    {
        using Count = surface6::DiskCount;
        if (!r.result && r.why) r.result = r.why == Lanes::Memory ? kIOReturnVMError : r.why == Reader::Refused ? kIOReturnNotWritable : reader->why ? kIOReturnNoDevice : kIOReturnIOError;
        const IOByteCount moved = r.buffer ? r.good * reader->sectorBytes : 0;
        if (r.kind == Request::Flush) Count::add(count.flushes);
        else {
            r.buffer->complete();
            r.buffer->release();
            const bool writes = r.kind == Request::Write;
            Count::add(writes ? count.writes : count.reads);
            Count::add(writes ? count.wrote : count.kib, unsigned(moved >> 10));
        }
        if (r.result) Count::add(count.errors);
        if (!r.waits) { IOStorage::complete(&r.completion, r.result, moved); return done(&r); }
        IOLockLock(lock);
        r.finished = true;
        IOLockWakeup(lock, &r, true);
        IOLockUnlock(lock);
    }

    // Gives the disk to the system and serves it. STAYS(): the way to it is there; asked about ten times a second, and never while it matters that it is
    // quick. Returns when the disk has gone, has failed, or the system ends. HOLDER: its place in the registry. TOLD(): it is still there after a while.
    enum End : unsigned { Gone, Broken, System, Unshown };
    template<class Stays, class Told> End run(IOService *holder, Reader &r, TunnelBoard &board, Stays stays, Told told) { return run(holder, r, board, stays, told, [](SurfaceCableDisk *) {}); }
    // SHOWN(disk): the system has it now.
    template<class Stays, class Told, class Shown> __attribute__((noinline)) End run(IOService *holder, Reader &r, TunnelBoard &board, Stays stays, Told told, Shown shown)
    {
        using Wait = surface6::DiskWait;
        auto *lanes = IONewZero(Lanes, 1);
        if (!lanes) return Unshown;
        new (lanes) Lanes(r, *this);
        reader = &r;
        data = static_cast<uint8_t *>(board.buffer);
        count = {};
        letting = false;
        __atomic_store_n(&held, true, __ATOMIC_RELEASE);
        IOLockLock(lock);
        ++life;
        open = !closing;
        IOLockUnlock(lock);
        SurfaceCableDisk *disk = publish(holder, r);
        End how = disk ? Gone : Unshown;
        if (disk) shown(disk);
        const uint64_t begun = surface6::uptimeUs();
        uint64_t moved = begun, looked = begun;
        bool said = false;
        while (disk) {
            const bool busy = lanes->step();
            const uint64_t now = surface6::uptimeUs();
            if (r.why) { how = r.why == Reader::Stuck && !board.linked() ? Gone : Broken; break; }
            if (now - looked > 100000) {
                looked = now;
                if (!stays()) break;
                if (!said && now - begun > 20000000) { said = true; told(); }
            }
            if (busy) { moved = now; continue; }
            const auto wait = Wait::how(!lanes->idle(), now - moved);
            if (wait == Wait::Spin) { board.spin(); continue; }
            if (wait != Wait::Sleep) { board.pause(wait == Wait::Delay ? 20 : 1000); continue; }
            IOLockLock(lock);
            const bool end = (closing || letting) && !line.head;
            if (!line.head && !end) {
                AbsoluteTime until;
                clock_interval_to_deadline(100, kMillisecondScale, &until);
                IOLockSleepDeadline(lock, &line, until, THREAD_UNINT);
            }
            IOLockUnlock(lock);
            if (end) { how = System; break; }
            moved = surface6::uptimeUs();
        }
        // Nobody can ask any more, and all that was asked has its answer.
        IOLockLock(lock);
        open = false;
        IOLockUnlock(lock);
        if (how == System && r.own.count) (void)r.flush();
        if (how == Gone) r.gone();
        while (lanes->step() || !lanes->idle() || __atomic_load_n(&line.head, __ATOMIC_ACQUIRE)) board.pause(100);
        if (disk) { disk->terminate(kIOServiceRequired); disk->release(); }
        reader = nullptr;
        IODelete(lanes, Lanes, 1);
        return how;
    }
private:
    SurfaceCableDisk *publish(IOService *holder, Reader &r)
    {
        const auto text = [](char *to, const unsigned *from, unsigned n) {
            for (unsigned i = 0; i < n; ++i) { const char c = char(from[i / 4] >> (24 - 8 * (i % 4))); to[i] = c >= ' ' && c < 127 ? c : ' '; }
            while (n && to[n - 1] == ' ') --n;
            to[n] = 0;
        };
        auto *disk = OSTypeAlloc(SurfaceCableDisk);
        if (!disk) return nullptr;
        if (!disk->init(nullptr)) { disk->release(); return nullptr; }
        disk->serve = this;
        disk->life = life;
        disk->sectors = r.sectors;
        disk->sectorBytes = r.sectorBytes;
        disk->writes = r.own.count;
        text(disk->product, r.model, 40);
        text(disk->revision, r.firmware, 8);
        disk->describe();
        if (!disk->attach(holder)) { disk->release(); return nullptr; }
        if (!disk->start(holder)) { disk->detach(holder); disk->release(); return nullptr; }
        disk->registerService();
        return disk;
    }
};

void SurfaceCableDisk::describe()
{
    const auto put = [this](const char *key, const char *a, const char *va, const char *b, const char *vb) {
        auto *d = OSDictionary::withCapacity(2);
        auto *x = OSString::withCString(va), *y = OSString::withCString(vb);
        if (d && x && y && d->setObject(a, x) && d->setObject(b, y)) setProperty(key, d);
        OSSafeReleaseNULL(x);
        OSSafeReleaseNULL(y);
        OSSafeReleaseNULL(d);
    };
    put(kIOPropertyProtocolCharacteristicsKey, kIOPropertyPhysicalInterconnectTypeKey, kIOPropertyPhysicalInterconnectTypePCIExpress,
        kIOPropertyPhysicalInterconnectLocationKey, kIOPropertyExternalKey);
    put(kIOPropertyDeviceCharacteristicsKey, kIOPropertyProductNameKey, product, kIOPropertyMediumTypeKey, kIOPropertyMediumTypeSolidStateKey);
}
IOReturn SurfaceCableDisk::doSynchronize(UInt64, UInt64, IOStorageSynchronizeOptions) { return writes ? serve->flush(life) : kIOReturnSuccess; }
IOReturn SurfaceCableDisk::doAsyncReadWrite(IOMemoryDescriptor *buffer, UInt64 first, UInt64 count, IOStorageAttributes *attributes, IOStorageCompletion *completion)
{
    using R = surface6::DiskRequest;
    const auto direction = buffer ? buffer->getDirection() : kIODirectionNone;
    if (direction != kIODirectionIn && direction != kIODirectionOut) return kIOReturnBadArgument;
    if (!count || first >= sectors || count > sectors - first) return kIOReturnBadArgument;
    if (direction == kIODirectionOut && !writes) return kIOReturnNotWritable;
    auto *r = serve->request();
    if (!r) return kIOReturnNoMemory;
    r->first = first;
    r->count = count;
    r->kind = direction == kIODirectionIn ? R::Read : R::Write;
    r->through = attributes && attributes->options & kIOStorageOptionForceUnitAccess;
    r->buffer = buffer;
    if (completion) r->completion = *completion;
    if (const IOReturn rc = buffer->prepare()) { serve->done(r); return rc; }
    buffer->retain();
    if (serve->ask(r, life)) return kIOReturnSuccess;
    buffer->complete();
    buffer->release();
    serve->done(r);
    return kIOReturnNoDevice;
}
