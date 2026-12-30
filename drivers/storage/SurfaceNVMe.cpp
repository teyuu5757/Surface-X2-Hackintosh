// SPDX-License-Identifier: MIT
// Surface 2076 only, since 27.3-0.1.3. The disk inside the machine, for the system. Since 27.3-0.1.6 our own three partitions on it can be
// written (NvmeDisk.h, OWNED), and the system can start from it. Everything else on it can only be read: DiskRequest.h refuses a request to
// write there, and NvmeDisk.h, behind it, does not send one.
//
// After Guoguang's X1ENVMeBlock.cpp (eaa3489, MIT, third_party/snapdragon-hackintosh/stage1-kc/native-nvme): one command at a time, and what
// is read or written is copied through one buffer; a request to synchronize becomes the disk's Flush; it appears after the system's BSD part
// has started. Different here: a thread of its own serves the requests, because the one that asks may ask again from inside the answer.
//
// Two ways to start. When the system comes from the external disk, this one begins as soon as there is a volume to write notes on, before
// the Wi-Fi card makes its table (platform/Shared.h, SmmuTurn): a step that resets the machine is on the volume, and the next start leaves
// the disk alone unless the last one was still well after twenty seconds. When the system comes from this disk (surface-disk-root=1 in the
// menu's arguments), it begins at once and without notes, for there is no other volume.
#include <TargetConditionals.h>
#undef TARGET_OS_OSX
#define TARGET_OS_OSX 1             // the class of the disks as macOS has it
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOMessage.h>
#include <IOKit/IOService.h>
#include <IOKit/pwr_mgt/RootDomain.h>
#include <IOKit/storage/IOBlockStorageDevice.h>
#include <IOKit/storage/IOStorageDeviceCharacteristics.h>
#include <IOKit/storage/IOStorageProtocolCharacteristics.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#include "DiskRequest.h"
#if M5_PORT == 3
#include "DiskBoard.h"
#elif M5_PORT == 2
#include "../../tests/storage/VirtBoard.h"      // only for the emulator (kernel/collection.py --virt-apfs)
#else
#error "The tablet's drivers require the physical URS0 desktop"
#endif

class SurfaceNVMe;
namespace {
// Behind the reader's own reasons.
enum : unsigned { NoLoader = Reader::Reasons, NoVolume, NoNote, LastStart, NotShown };
static_assert(Reader::bytes <= 256 * 1024, "the buffer's alignment");
struct Request : surface6::DiskRequest {
    IOMemoryDescriptor *buffer;
    IOStorageCompletion completion;
    IOReturn result;
    bool through, waits, over;      // to the medium itself; somebody sleeps until it is OVER
};
// Requests that need no new memory: the system may be writing memory out because it has none left.
constexpr unsigned spares = 256;
bool startsHere()
{
    unsigned v = 0;
    return PE_parse_boot_argn("surface-disk-root", &v, sizeof(v)) && v == 1;
}
} // namespace

// What the system sees: a disk of the machine's own, that cannot be taken out. WRITES: there are partitions of ours on it.
class SurfaceNVMeDisk : public IOBlockStorageDevice {
    OSDeclareDefaultStructors(SurfaceNVMeDisk)
public:
    SurfaceNVMe *driver;
    UInt64 sectors, sectorBytes;
    char product[41], revision[9], none[1];
    bool writes;
    void describe(bool root);
    IOReturn doEjectMedia() override { return kIOReturnUnsupported; }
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
};
OSDefineMetaClassAndStructors(SurfaceNVMeDisk, IOBlockStorageDevice)

class SurfaceNVMe : public IOService {
    OSDeclareDefaultStructors(SurfaceNVMe)
public:
    bool start(IOService *provider) override;
    void run();
    void ask(Request *r);
    Request *request();
    void refuse();
    IOReturn flush();
    const surface6::DiskOwn &own() const { return reader.own; }
private:
    void expect();
    unsigned wait();
    void tell(unsigned why, unsigned ms);
    bool publish();
    void serve(Request &r);
    void done(Request *r);
    void loop();
    static IOReturn ending(void *self, void *, UInt32 message, IOService *, void *, vm_size_t);
    DiskLog platform{};
    surface6::Evidence evidence{};
    DiskBoard board{};
    Reader reader{board};
    IOLock *lock;
    surface6::DiskLine<Request> line{};
    surface6::DiskCount count{};
    SurfaceNVMeDisk *disk;
    Request *spare, *unused;
    bool shown, closing, closed, root;
};
OSDefineMetaClassAndStructors(SurfaceNVMe, IOService)

bool SurfaceNVMe::start(IOService *provider)
{
    if (!diskWanted() || !IOService::start(provider)) return false;
    lock = IOLockAlloc();
    spare = IONewZero(Request, spares);
    if (!lock || !spare) return false;
    for (unsigned i = 0; i < spares; ++i) { spare[i].next = unused; unused = spare + i; }
    root = startsHere();
    board.noted = !root;
    // The card's driver may already be on its way.
    if (platform.find(0)) expect();
    if (!surface6::launch<SurfaceNVMe, &SurfaceNVMe::run>(this)) { board.over(); return false; }
    registerService();
    return true;
}

// What the two users of the SMMU's queue share. The other one waits for the disk from now on, but not for long.
void SurfaceNVMe::expect()
{
    auto *shared = board.turns ? nullptr : platform.shared();
    if (!shared) return;
    board.turns = &shared->smmu;
    __atomic_store_n(&board.turns->expected, 1u, __ATOMIC_RELEASE);
}

// Ten minutes for a volume to write notes on, looked for often in the beginning: the card's driver waits for the same volume.
__attribute__((noinline)) unsigned SurfaceNVMe::wait()
{
    for (unsigned i = 0; !surface6::DataVolume::mounted(true); ++i) {
        if (i == 3000 + 540) return NoVolume;
        IOSleep(i < 3000 ? 20 : 1000);
    }
    char word[surface6::DataNote::size + 1];
    const int err = surface6::DataNote::read(diskNote, word);
    if (err) return err == ENOENT ? 0 : unsigned(NoNote);
    if (!strncmp(word, "ok", 2)) return 0;
    if (!strncmp(word, "step ", 5)) reader.place = unsigned(word[5] - '0') % 10 * 10 + unsigned(word[6] - '0') % 10;
    return LastStart;
}

__attribute__((noinline)) void SurfaceNVMe::tell(unsigned why, unsigned ms)
{
    auto &log = platform;
    const auto &r = reader;
    const auto &d = r.stream.domain;
    if (why < Reader::Reasons) log.line("Surface M61 diskway route=%u gdsc=%x cfg=%x clocks=%x votes=%x lnk=%x portid=%x portcmd=%x cmd=%x pm=%u signals=%u\n",
             r.route, r.gdsc, r.sequencer, r.clocks, r.votes, r.link, r.port, r.portCommand, r.diskCommand, r.pm, r.signals);
    if (r.version) log.line("Surface M61 diskregs caplo=%x caphi=%x version=%x cc=%x csts=%x\n", r.capLo, r.capHi, r.version, r.control, r.status);
    if (r.place >= 3 && why < Reader::Reasons) log.line("Surface M61 diskmap why=%u old=%u branches=%u phase=%u syncs=%u cause=%u events=%u kind=%u flags=%x ours=%u\n",
             r.stream.why, r.stream.kind, r.stream.branches, d.managed.phase, d.synced, d.cause, r.events, r.refusal, r.refusalFlags, r.refusalOurs);
    if (r.model[0]) log.line("Surface M61 diskid m0=%x m1=%x m2=%x m3=%x m4=%x m5=%x m6=%x m7=%x m8=%x m9=%x f0=%x f1=%x spaces=%u sectors=%u bytes=%u\n",
             r.model[0], r.model[1], r.model[2], r.model[3], r.model[4], r.model[5], r.model[6], r.model[7], r.model[8], r.model[9],
             r.firmware[0], r.firmware[1], r.namespaces, r.sectors, r.sectorBytes);
    if (r.sectors) log.line("Surface M61 disktable header=%u list=%u places=%u used=%u\n", r.tableCrc, r.listCrc, r.count, r.used);
    if (r.listCrc) log.line("Surface M61 diskown why=%u parts=%u root=%u\n", r.ownedWhy, r.own.count, root);
    for (unsigned i = 0; i < r.used && i < Reader::kept; ++i)
        log.line("Surface M61 diskpart n=%u type=%u first=%u sectors=%u\n", i + 1, r.part[i].type, r.part[i].first, r.part[i].sectors);
    log.line("Surface M61 diskend why=%u place=%u answers=%u answer=%u slowest=%u stopped=%u holds=%u ms=%u at=%u\n",
             why, r.place, r.answers, r.answer, r.slowest, r.stopped, r.holds, ms, surface6::uptimeMs());
}

// The strings of the disk itself, with single blanks and none at the end.
void SurfaceNVMeDisk::describe(bool root)
{
    auto put = [this](const char *key, const char *a, const char *va, const char *b, const char *vb) {
        auto *d = OSDictionary::withCapacity(2);
        auto *x = OSString::withCString(va), *y = OSString::withCString(vb);
        if (d && x && y && d->setObject(a, x) && d->setObject(b, y)) setProperty(key, d);
        OSSafeReleaseNULL(x);
        OSSafeReleaseNULL(y);
        OSSafeReleaseNULL(d);
    };
    // As upstream's X1ENVMeBlock.cpp and drivers/usb/SurfaceHost.cpp have it for the disk that the system starts from.
    put(kIOPropertyProtocolCharacteristicsKey, kIOPropertyPhysicalInterconnectTypeKey,
        root ? kIOPropertyPhysicalInterconnectTypeVirtual : kIOPropertyPhysicalInterconnectTypePCIExpress,
        kIOPropertyPhysicalInterconnectLocationKey, kIOPropertyInternalKey);
    put(kIOPropertyDeviceCharacteristicsKey, kIOPropertyProductNameKey, product, kIOPropertyMediumTypeKey, kIOPropertyMediumTypeSolidStateKey);
}
bool SurfaceNVMe::publish()
{
    auto text = [](char *to, const unsigned *from, unsigned n) {
        for (unsigned i = 0; i < n; ++i) { const char c = char(from[i / 4] >> (24 - 8 * (i % 4))); to[i] = c >= ' ' && c < 127 ? c : ' '; }
        while (n && to[n - 1] == ' ') --n;
        to[n] = 0;
    };
    disk = OSTypeAlloc(SurfaceNVMeDisk);
    if (!disk || !disk->init(nullptr)) return false;
    disk->driver = this;
    disk->sectors = reader.sectors;
    disk->sectorBytes = reader.sectorBytes;
    text(disk->product, reader.model, 40);
    text(disk->revision, reader.firmware, 8);
    disk->writes = reader.own.count;
    disk->describe(root);
    if (!disk->attach(this)) return false;
    if (!disk->start(this)) { disk->detach(this); return false; }
    disk->registerService();
    return true;
}

IOReturn SurfaceNVMeDisk::doAsyncReadWrite(IOMemoryDescriptor *buffer, UInt64 first, UInt64 count, IOStorageAttributes *attributes,
                                           IOStorageCompletion *completion)
{
    using R = surface6::DiskRequest;
    const auto direction = buffer ? buffer->getDirection() : kIODirectionNone;
    if (direction != kIODirectionIn && direction != kIODirectionOut) return kIOReturnBadArgument;
    const unsigned kind = direction == kIODirectionIn ? R::Read : R::Write;
    const auto verdict = R::judge(kind, first, count, sectors, driver->own());
    if (verdict) {
        if (verdict == R::Foreign) driver->refuse();
        return verdict == R::Foreign ? kIOReturnNotWritable : kIOReturnBadArgument;
    }
    auto *r = driver->request();
    if (!r) return kIOReturnNoMemory;
    r->first = first;
    r->count = count;
    r->kind = kind;
    r->through = attributes && attributes->options & kIOStorageOptionForceUnitAccess;
    r->buffer = buffer;
    if (completion) r->completion = *completion;
    buffer->retain();
    driver->ask(r);
    return kIOReturnSuccess;
}
IOReturn SurfaceNVMeDisk::doSynchronize(UInt64, UInt64, IOStorageSynchronizeOptions) { return writes ? driver->flush() : kIOReturnSuccess; }

void SurfaceNVMe::refuse() { __atomic_add_fetch(&count.refused, 1, __ATOMIC_RELAXED); }
Request *SurfaceNVMe::request()
{
    IOLockLock(lock);
    Request *r = unused;
    if (r) unused = static_cast<Request *>(r->next);
    IOLockUnlock(lock);
    if (!r) return IONewZero(Request, 1);
    bzero(r, sizeof(*r));
    return r;
}
void SurfaceNVMe::done(Request *r)
{
    if (r < spare || r >= spare + spares) { IODelete(r, Request, 1); return; }
    IOLockLock(lock);
    r->next = unused;
    unused = r;
    IOLockUnlock(lock);
}
void SurfaceNVMe::ask(Request *r)
{
    IOLockLock(lock);
    line.add(r);
    IOLockWakeup(lock, &line, true);
    IOLockUnlock(lock);
}
// Everything that was asked before is done first, for there is one line. Returns when it is on the medium.
IOReturn SurfaceNVMe::flush()
{
    Request r{};
    r.kind = Request::Flush;
    r.waits = true;
    IOLockLock(lock);
    line.add(&r);
    IOLockWakeup(lock, &line, true);
    while (!r.over) IOLockSleep(lock, &r, THREAD_UNINT);
    IOLockUnlock(lock);
    return r.result;
}

// On this driver's thread alone, which is the only one that talks to the disk.
void SurfaceNVMe::serve(Request &r)
{
    const uint64_t begin = surface6::uptimeUs();
    auto kernel = [](unsigned rc) { return !rc ? kIOReturnSuccess : rc == Reader::Refused ? kIOReturnNotWritable : kIOReturnIOError; };
    IOByteCount moved = 0;
    if (r.kind == Request::Flush) {
        r.result = closed ? kIOReturnOffline : kernel(reader.flush());
        ++count.flushes;
    } else {
        const bool writes = r.kind == Request::Write;
        const unsigned most = Reader::dataBytes / reader.sectorBytes;
        auto *data = static_cast<uint8_t *>(board.buffer) + Reader::dataAt;
        r.result = closed ? kIOReturnOffline : r.buffer->prepare();
        if (!r.result) {
            for (uint64_t at = r.first, left = r.count; left && !r.result;) {
                const unsigned n = left < most ? unsigned(left) : most, size = n * reader.sectorBytes;
                if (writes && r.buffer->readBytes(moved, data, size) != size) r.result = kIOReturnVMError;
                else if ((r.result = kernel(writes ? reader.write(at, n, r.through) : reader.read(at, n)))) break;
                else if (!writes && r.buffer->writeBytes(moved, data, size) != size) r.result = kIOReturnVMError;
                else { at += n; left -= n; moved += size; }
            }
            r.buffer->complete();
        }
        ++(writes ? count.writes : count.reads);
        (writes ? count.wrote : count.kib) += unsigned(moved >> 10);
        r.buffer->release();
    }
    const unsigned us = unsigned(surface6::uptimeUs() - begin);
    if (r.result) ++count.errors;
    if (us > count.slowest) count.slowest = us;
    if (!r.waits) { IOStorage::complete(&r.completion, r.result, moved); return done(&r); }
    // The memory of this one belongs to who waits, and is gone as soon as the lock is free.
    IOLockLock(lock);
    r.over = true;
    IOLockWakeup(lock, &r, true);
    IOLockUnlock(lock);
}

// The system ends: the disk is told, and finds its queues empty.
IOReturn SurfaceNVMe::ending(void *self, void *, UInt32 message, IOService *, void *, vm_size_t)
{
    if (message != kIOMessageSystemWillPowerOff && message != kIOMessageSystemWillRestart) return kIOReturnSuccess;
    auto *d = static_cast<SurfaceNVMe *>(self);
    IOLockLock(d->lock);
    d->closing = true;
    IOLockWakeup(d->lock, &d->line, true);
    IOLockUnlock(d->lock);
    for (unsigned i = 0; i < 10000 && !__atomic_load_n(&d->closed, __ATOMIC_ACQUIRE); ++i) IOSleep(1);
    return kIOReturnSuccess;
}

void SurfaceNVMe::loop()
{
    auto &log = platform;
    surface6::DiskCount said{};
    const uint64_t begin = surface6::uptimeUs();
    uint64_t next = begin + 10000000;
    for (bool noted = false;;) {
        IOLockLock(lock);
        if (!line.head && (!closing || closed)) {
            AbsoluteTime until;
            clock_interval_to_deadline(1000, kMillisecondScale, &until);
            IOLockSleepDeadline(lock, &line, until, THREAD_UNINT);
        }
        Request *r = line.take();
        const bool end = closing && !r;     // first whatever is still in the line
        IOLockUnlock(lock);
        if (r) serve(*r);
        const uint64_t now = surface6::uptimeUs();
        // Twenty seconds with the disk in the system: the next start may have it, too.
        if (!root && !noted && shown && now - begin > 20000000 && !reader.why) { noted = true; (void)surface6::DataNote::write(diskNote, "ok"); }
        if ((now > next && (!shown || !count.same(said))) || (end && !closed)) {
            said = count;
            next = now + 60000000;
            log.line("Surface M61 diskio reads=%u kib=%u writes=%u wrote=%u flushes=%u errors=%u refused=%u again=%u slowest=%u why=%u at=%u\n",
                     said.reads, said.kib, said.writes, said.wrote, said.flushes, said.errors, said.refused, reader.again, said.slowest,
                     reader.why || shown ? reader.why : unsigned(NotShown), unsigned(now / 1000));
        }
        if (end && !closed) { if (shown && reader.own.count) (void)reader.flush(); reader.close(); __atomic_store_n(&closed, true, __ATOMIC_RELEASE); }
    }
}

void SurfaceNVMe::run()
{
    auto &log = platform;
    if (platform.find(5)) {
        evidence.read();
        expect();
    }
    const M6Disk *told = diskFound(board, evidence, log);
    unsigned why = told ? 0u : unsigned(NoLoader);
    const M6Disk place = told ? *told : M6Disk{};
    log.line("Surface M61 disk found=%u segment=%u rid=%x id=%x klass=%x cmd=%x portid=%x portcmd=%x buses=%x\n", place.found, place.segment,
             place.rid, place.id, place.klass, place.command, place.bridge, place.bridgeCommand, place.buses);
    if (!why && !place.found) board.over();
    if (!why && !root) why = wait();
    const uint64_t begin = surface6::uptimeUs();
    if (!why) {
        board.allocate();       // without it the reader ends before it asks the disk anything
        why = reader.run(place);
    }
    board.over();
    const unsigned ms = unsigned(surface6::uptimeUs() - begin) / 1000;
    tell(why, ms);
    // On the screen, too: without this disk there is no system that could show a journal.
    if (root) IOLog("Surface NVMe: why=%u place=%u own=%u parts=%u ms=%u\n", why, reader.place, reader.ownedWhy, reader.own.count, ms);
    if (why) return board.close(reader.holds || reader.stream.domain.dirty);
    // Only the ones with priority hear of the end (IOPMrootDomain::handlePlatformHaltRestart). Until 27.3-0.1.6 this was the other kind, and the
    // disk was never told.
    if (getPMRootDomain()) (void)registerPrioritySleepWakeInterest(&SurfaceNVMe::ending, this, nullptr);
    shown = publish();
    loop();
}

extern "C" kern_return_t surface_nvme_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
extern "C" kern_return_t surface_nvme_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
