// SPDX-License-Identifier: MIT
// Surface 2076 only, since 27.3-0.1.3. The disk inside the machine, for the system. Since 27.3-0.1.6 our own three partitions on it can be
// written (NvmeDisk.h, OWNED), and the system can start from it. Everything else on it can only be read: DiskRequest.h refuses a request to
// write there, and NvmeDisk.h, behind it, does not send one.
//
// After Guoguang's X1ENVMeBlock.cpp (eaa3489, MIT, third_party/snapdragon-hackintosh/stage1-kc/native-nvme): what is read or written is copied
// through one buffer; a request to synchronize becomes the disk's Flush; it appears after the system's BSD part has started. Different here: a
// thread of its own serves the requests, because the one that asks may ask again from inside the answer; and since 27.3-0.2.5 many
// commands are under way at once (DiskLanes.h), where upstream has one; and since 27.3-0.2.7 three more threads help with copying and with the
// answers. They never talk to the disk.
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
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#include <sys/errno.h>
#include <sys/sysctl.h>
#include "../../platform/Version.h"
#include "../../platform/TrialNote.h"
#include "DiskLanes.h"
#include "DiskNap.h"
#include "HealthNote.h"
#include "LastWords.h"
#if M5_PORT == 3
#include "DiskBoard.h"
#elif M5_PORT == 2
#include "../../tests/storage/VirtBoard.h"      // only for the emulator (kernel/collection.py --virt-apfs)
#else
#error "The tablet's drivers require the physical URS0 desktop"
#endif

// Of the kernel's core (kernel/patches/xnu-x1e/0019): the ring of what went to the console, and who is called before the machine restarts or goes off.
extern "C" {
extern char x1e_klog_early[16384];
extern char *volatile x1e_klog_buf;
extern volatile uint32_t x1e_klog_cap, x1e_klog_pos;
extern void (*volatile x1e_klog_flush_fn)(void);
vm_size_t ml_nofault_copy(vm_offset_t from, vm_offset_t to, vm_size_t bytes);
extern const char *debugger_panic_str;
extern va_list *debugger_panic_args;
}
class SurfaceNVMe;
namespace {
// Behind the reader's own reasons.
enum : unsigned { NoLoader = Reader::Reasons, NoVolume, NoNote, LastStart, NotShown };
static_assert(Reader::bytes <= 2048 * 1024, "one table of the last level");
struct Request : surface6::DiskRequest {
    IOMemoryDescriptor *buffer;
    IOStorageCompletion completion;
    IOReturn result;
    uint64_t begun;
    bool waits, finished;           // somebody sleeps until it is FINISHED
    const IOBlockStorageDeviceExtent *places;       // of Free, COUNT of them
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
    bool writes, frees;
    void describe(bool root);
    static void rename(void *disk, wait_result_t);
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
    IOReturn doUnmap(IOBlockStorageDeviceExtent *places, UInt32 n, IOStorageUnmapOptions) override;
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
    IOReturn free(const IOBlockStorageDeviceExtent *places, unsigned n);
    static constexpr unsigned atOnce = Reader::ranges;
    const surface6::DiskOwn &own() const { return reader.own; }
    using Lanes = surface6::DiskLanes<Request, Reader, SurfaceNVMe>;
    void done(Request *r);
    // For DiskLanes.h: the first three on this driver's thread alone, which is the only one that talks to the disk.
    Request *pull();
    bool prepare(Request &r);
    bool hand(const Lanes::Job &j);
    bool put(Request &r, uint64_t sector, unsigned lane, unsigned n);
    bool take(Request &r, uint64_t sector, unsigned lane, unsigned n);
    void over(Request &r);
    static int serve(struct sysctl_oid *, void *, int, struct sysctl_req *);        // debug.surface_disk_now
private:
    static constexpr unsigned most = 3;         // helpers
    uint8_t *data(unsigned lane) const { return static_cast<uint8_t *>(board.buffer) + reader.dataOf(lane); }
    IOReturn await(Request &r);
    surface6::FreePace pace{};
    void hire();
    void help();
    void expect();
    unsigned wait();
    void tell(unsigned why, unsigned ms);
    bool publish();
    void loop();
    static IOReturn ending(void *self, void *, UInt32 message, IOService *, void *, vm_size_t);
    void listen();
    static void crashed();
    static SurfaceNVMe *one;
    surface6::LastWords words{};
    DiskLog platform{};
    surface6::Evidence evidence{};
    DiskBoard board{};
    surface6::TrialNoteOf<surface6::DataNote> trial{};
    Reader reader{board};
    IOLock *lock;
    surface6::DiskLine<Request> line{};
    surface6::DiskCount count{};
    Lanes lanes{reader, *this};
    surface6::DiskCrew<Lanes::Job, 128> crew{};
    IOLock *bench;              // where helpers without a job sleep
    unsigned helpers, sleepers, lookers;    // LOOKERS: awake and without a job
    unsigned *asked;            // for the processor's clock (drivers/cpu/CpuScale.h)
    SurfaceNVMeDisk *disk;
    Request *spare, *unused;
    bool shown, closing, closed, root;
    unsigned tries;             // how often the last words have been begun
    const surface6::Shared *kept;       // for them, found while that could still be asked for
    int links, rests, lends;    // what was last asked of the link and of the disk (diskLink, diskRest, diskMemory)
    int restSaid;               // the last of them that is in the journal
    surface6::DiskNap nap{};
    unsigned light, deep;       // after how many milliseconds it rests, as it was told last; 0: not
    uint64_t lookAt;
    void rest();
    void look();
    static SurfaceNVMe *inside;
    bool stated;                // what its maker says of its states is in the journal
    void lend(bool first);
    surface6::HealthPace healthPace{};
    void health(bool free);
};
OSDefineMetaClassAndStructors(SurfaceNVMe, IOService)
SurfaceNVMe *SurfaceNVMe::one;

// How the disk may rest while nobody wants anything of it, for root:
//   debug.surface_disk_link   the link to it (NvmeDisk::linkRest): 1 always, 0 never
//   debug.surface_disk_rest   the disk itself (NvmeDisk::rest), lightly after 100 ms and deeply after a second: 2 so, but not deeply while somebody touches the machine and for ten seconds
//                             after that (DiskNap::person), and the first touch wakes it; 4 always so; 1 on the charger only lightly; 3 never deeply, 0 never at all. The first read after a light rest takes 4 ms, and after a deep one up to 30, instead of half
//                             a millisecond. Until 27.3-1.1.9 it did not rest on the charger
//   debug.surface_disk_look   for measuring: every so many milliseconds without work the disk is asked in which state it is; 0 never, as after every start
//   debug.surface_disk_now    what came of it, for everybody: v=1 on=DEPTH light=MS deep=MS pauses=SHORT,SECOND,TEN,LONGER lightms= deepms= (inferred from
//                             the pauses) asked= states=N,N,... (by the disk's own word)
//   debug.surface_disk_memory whether the disk uses the memory that it was lent at the start (NvmeDisk::lend)
static int diskLink = 1, diskRest = 2, diskMemory = 1, diskLook = 0;
static int diskSwitch(struct sysctl_oid *, void *which, int most, struct sysctl_req *req)
{
    int *const v = static_cast<int *>(which);
    int now = __atomic_load_n(v, __ATOMIC_RELAXED), to = 0, err = SYSCTL_OUT(req, &now, sizeof(now));
    if (err || !req->newptr) return err;
    if ((err = SYSCTL_IN(req, &to, sizeof(to)))) return err;
    if (to < 0 || to > most) return EINVAL;
    __atomic_store_n(v, to, __ATOMIC_RELAXED);
    return 0;
}
SYSCTL_DECL(_debug);
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_disk_link, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, &diskLink, 1, diskSwitch, "I", "Surface: the link to the internal disk rests");
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_disk_rest, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, &diskRest, 4, diskSwitch, "I", "Surface: the internal disk rests by itself");
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_disk_look, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, &diskLook, 60000, diskSwitch, "I", "Surface: the internal disk is asked how it rests, every so many ms");
SurfaceNVMe *SurfaceNVMe::inside;
int SurfaceNVMe::serve(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    char text[256];
    const auto *d = __atomic_load_n(&inside, __ATOMIC_ACQUIRE);
    if (!d || req->newptr) return d ? EPERM : ENXIO;
    const auto &n = d->nap;
    const int length = snprintf(text, sizeof(text), "v=1 on=%d light=%u deep=%u pauses=%u,%u,%u,%u lightms=%llu deepms=%llu woken=%u asked=%u states=%u,%u,%u,%u,%u,%u,%u,%u", d->rests, d->light, d->deep,
                                n.pauses[0], n.pauses[1], n.pauses[2], n.pauses[3], n.lightUs / 1000, n.deepUs / 1000, n.woken, n.asked, n.said[0], n.said[1], n.said[2], n.said[3], n.said[4],
                                n.said[5], n.said[6], n.said[7]);
    return SYSCTL_OUT(req, text, size_t(length) + 1);
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_disk_now, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_ANYBODY | CTLFLAG_LOCKED, nullptr, 0, SurfaceNVMe::serve, "A", "Surface: how the internal disk rests");
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_disk_memory, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, &diskMemory, 1, diskSwitch, "I", "Surface: the internal disk uses the memory it was lent");
// The memory for the disk itself, once before the system has the disk; later whether it uses it.
void SurfaceNVMe::lend(bool first)
{
    const uint64_t from = surface6::uptimeUs();
    const unsigned rc = first ? reader.lend() : reader.borrow(lends);
    platform.line("Surface M61 disklent wish=%u least=%u piece=%u given=%u on=%u why=%u answer=%u us=%u at=%u\n", reader.wishes, reader.least, reader.piece,
                  reader.lent, unsigned(reader.borrows), rc, reader.answer, unsigned(surface6::uptimeUs() - from), surface6::uptimeMs());
}
// By the thread that has the disk, while nothing is under way. A disk or a link that has refused once is not asked again for the same.
void SurfaceNVMe::rest()
{
    if (!shown || reader.why || reader.looking()) return;       // what it has been asked about itself comes first
    const int link = __atomic_load_n(&diskLink, __ATOMIC_RELAXED), wish = __atomic_load_n(&diskRest, __ATOMIC_RELAXED);
    if (link != links) {
        links = link;
        uint32_t w[7];
        reader.substates(w);
        platform.line("Surface M61 disklink rests=%u why=%u\n", unsigned(link), reader.linkRest(link));
        platform.line("Surface M61 disksubstates portcan=%x portone=%x porttwo=%x diskcan=%x diskone=%x disktwo=%x ltr=%x\n", w[0], w[1], w[2], w[3], w[4], w[5], w[6]);
    }
    if (const int memory = __atomic_load_n(&diskMemory, __ATOMIC_RELAXED); memory != lends && reader.lent) { lends = memory; lend(false); }
    using surface6::Shared;
    const Shared *const shared = platform.shared();
    const bool battery = shared && Shared::read(shared->powerAt) && !Shared::read(shared->external);
    // The start has many short pauses, and nobody saves anything in its first minute.
    const int may = !wish || surface6::uptimeMs() < 60000 ? Reader::Awake : wish == 3 || (wish == 1 && !battery) ? Reader::Light : Reader::Deep;
    const bool person = wish == 2 && shared && surface6::DiskNap::person(Shared::read(shared->inputAt), surface6::uptimeMs());
    const int to = may == Reader::Deep && person ? Reader::Light : may;
    if (auto *s = platform.shared()) __atomic_store_n(&s->diskSleeps, to == Reader::Deep && wish == 2 ? &line : nullptr, __ATOMIC_RELEASE);
    if (to == rests) return;
    const uint64_t now = surface6::uptimeUs();
    const bool wakes = person && rests == Reader::Deep && nap.isDeep(now, deep);
    rests = to;
    nap.works(now, light, deep);            // what has been until now was with the old times
    const unsigned rc = reader.rest(unsigned(to));
    reader.after(rc ? unsigned(Reader::Awake) : unsigned(to), light, deep);
    // The order alone does not bring it back. One block that is always there, and nobody wants it.
    if (wakes && !rc && !reader.read(0, 1)) ++nap.woken;
    // Not each time that somebody comes and goes.
    if (may == restSaid && !rc) return;
    restSaid = may;
    // The first state in which it rests, and the deepest: microseconds to go there and to come back.
    const auto &all = reader.state;
    unsigned first = 0, last = 0;
    for (unsigned i = 0; i < reader.states; ++i) if (all[i].rest) { if (!first) first = i; last = i; }
    platform.line("Surface M61 diskrest on=%u why=%u answer=%u alone=%u kinds=%u enter=%u leave=%u deepenter=%u deepleave=%u\n", unsigned(may), rc, reader.answer,
                  unsigned(reader.byItself), reader.states, all[first].enter, all[first].leave, all[last].enter, all[last].leave);
    // Once: each of its states, and what its maker says that it takes there, in tenths of a milliwatt. None of that has been measured here.
    for (unsigned i = 0; !stated && i < reader.states; ++i)
        platform.line("Surface M61 diskstate n=%u rest=%u enter=%u leave=%u most=%u idle=%u active=%u\n", i, unsigned(all[i].rest), all[i].enter, all[i].leave, all[i].most, all[i].idle,
                      all[i].active);
    stated = true;
}
// By the thread that has the disk, while nothing is under way: in which state it is, if somebody measures. Once it has refused nobody asks any more.
void SurfaceNVMe::look()
{
    const int every = __atomic_load_n(&diskLook, __ATOMIC_RELAXED);
    if (every <= 0 || !shown || reader.why || reader.looking()) return;
    const uint64_t now = surface6::uptimeUs();
    if (now - lookAt < uint64_t(every) * 1000) return;
    lookAt = now;
    unsigned state = 0;
    if (const unsigned rc = reader.askState(state)) {
        platform.line("Surface M61 disklook why=%u answer=%u\n", rc, reader.answer);
        __atomic_store_n(&diskLook, 0, __ATOMIC_RELAXED);
    } else nap.heard(state);
}

// By the thread that has the disk, at each round. FREE: nothing is under way. What the disk says of its state is fetched, and asked for if somebody has
// wanted to know and nobody waits for the disk. Nothing here waits either (NvmeDisk::askHealth).
void SurfaceNVMe::health(bool free)
{
    using surface6::HealthNote;
    if (!shown || reader.why) return;
    if (reader.healthCame()) HealthNote::say(reader.health, surface6::uptimeMs());
    if (free && !reader.looking() && !reader.blind() && healthPace.due(HealthNote::wanted(), surface6::uptimeMs())) {
        IOLockLock(lock);
        const bool waits = line.head || closing;
        IOLockUnlock(lock);
        if (waits) return;
        HealthNote::asked();
        healthPace.asked(surface6::uptimeMs());
        (void)reader.askHealth();
    }
    if (reader.blind() && !HealthNote::over) {
        HealthNote::end();
        platform.line("Surface M61 diskhealth why=%u answer=%u at=%u\n", reader.healthWhy, reader.answer, surface6::uptimeMs());
    }
}

// Before the system has the disk: is there a place for the last words? From then on they are kept.
void SurfaceNVMe::listen()
{
    using W = surface6::LastWords;
    constexpr unsigned piece = Reader::dataBytes / W::page;
    static_assert(W::pages % piece == 0);
    if (!reader.own.count || !words.find(reader.own.part[0].first, reader.own.part[0].count, reader.sectorBytes, data(0), piece,
                                         [this](uint64_t at, unsigned n) { return !reader.read(at, n); })) return;
    if (words.before.state == 2) platform.line("Surface M64 lastwords times=%u kind=%u at=%llu ms of %.23s\n", words.before.times, words.before.kind,
                                               words.before.milliseconds, words.before.version);
    auto *ring = static_cast<char *>(IOMallocZeroData(W::pages * W::page));
    if (!ring) return;
    // What was said until now comes along. A few characters that are said at this moment may be lost.
    const uint32_t said = x1e_klog_pos, cap = sizeof(x1e_klog_early), n = said < cap ? said : cap;
    for (uint32_t i = 0; i < n; ++i) ring[i] = x1e_klog_early[(said - n + i) % cap];
    x1e_klog_cap = 0;
    __asm__ volatile("dsb sy" ::: "memory");
    x1e_klog_buf = ring;
    x1e_klog_pos = n;
    __asm__ volatile("dsb sy" ::: "memory");
    x1e_klog_cap = W::pages * W::page;
    kept = platform.shared();
    // For the GPU's driver, which asks whether its rest was what ended the last start (GpuOff.h, OffWord).
    if (kept) surface6::Shared::store(const_cast<surface6::Shared *>(kept)->crashes, words.before.times << 8 | (words.before.state == 2 ? words.before.kind & 255 : 0));
#if M5_PORT == 2
    static surface6::Shared stand;
    static const char waits[] = "Surface M61 a line that waits for the next beat\n";
    if (!kept) { stand.lines = waits; stand.lineBytes = sizeof(waits) - 1; kept = &stand; }
#endif
    one = this;
    x1e_klog_flush_fn = crashed;
    platform.line("Surface M64 lastwords ready at=%llu\n", words.at);
}
// By the kernel's core, at the end of a crash, and also of every restart and halt: there the disk has been told already, and there is nothing to tell.
#if M5_PORT == 2
// In the emulator only: with debug.surface_words_trip=1 the last words stumble the first time over what they did from 27.3-1.1.10 to 1.1.14 (tests/system/run_internal.py off WORK crash trip).
static int trips = 0;
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_words_trip, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, &trips, 1, diskSwitch, "I", "The last words stumble");
#endif
// Nothing that takes a lock, asks for memory or calls another driver by its name: the kernel then crashes once more, and that is the end of it. So it was from 27.3-1.1.10 to 1.1.14, which
// asked the platform's driver for Shared here: no crash of those versions left a word. What is needed is found in listen().
// Should it crash in here all the same, the kernel comes by once more, and then there is nothing but the writing.
void SurfaceNVMe::crashed()
{
    using W = surface6::LastWords;
    auto *d = one;
    if (!d || d->closing) return;
    const unsigned before = __atomic_fetch_add(&d->tries, 1, __ATOMIC_ACQ_REL);
    if (before > 1) return;
    const auto say = [](char c) { x1e_klog_buf[x1e_klog_pos % x1e_klog_cap] = c; x1e_klog_pos = x1e_klog_pos + 1; };
    if (before) for (const char *t = "\nSurface: the last words have crashed themselves\n"; *t; ++t) say(*t);
    // The reason, for it may not have come to the console: whoever held the console's lock stands still.
    else if (debugger_panic_str && debugger_panic_args) {
        static char text[512];
        (void)vsnprintf(text, sizeof(text), debugger_panic_str, *debugger_panic_args);
        for (const char *t = "\nSurface reason: "; *t; ++t) say(*t);
        for (const char *t = text; *t; ++t) say(*t);
        say('\n');
    }
    if (!before) (void)W::trace(uint64_t(__builtin_frame_address(0)), uint64_t(&panic) | 0xffffff8000000000ULL,
                   [](uint64_t from, void *to, unsigned n) { return unsigned(ml_nofault_copy(from, vm_offset_t(to), n)); },
                   say);
#if M5_PORT == 2
    if (trips && !before) { surface6::Shared *at = nullptr; (void)d->callPlatformFunction(surface6::PlatformClient::shareCall, false, &at, nullptr, nullptr, nullptr); }
#endif
    // What waited to be written in the journal.
    if (const auto *s = before ? nullptr : d->kept) if (const unsigned n = surface6::Shared::read(s->lineBytes); s->lines && n <= 16384) {
        for (const char *t = "\nSurface journal:\n"; *t; ++t) say(*t);
        for (unsigned i = 0; i < n; ++i) { char c; if (ml_nofault_copy(vm_offset_t(s->lines + i), vm_offset_t(&c), 1) != 1) break; say(c); }
    }
    (void)d->reader.settle(2000000);
    // KIND 2: a processor was at a register of the GPU's that may have been without power.
    (void)d->words.write(x1e_klog_buf, x1e_klog_cap, x1e_klog_pos, d->kept && surface6::Shared::read(d->kept->gpuAt) ? 2 : 1, surface6::uptimeMs(), SURFACE_VERSION, Reader::dataBytes / W::page,
                         [d](unsigned i, const uint8_t *from) { memcpy(d->data(0) + i * W::page, from, W::page); },
                         [d](uint64_t at, unsigned n) { return d->reader.last(at, n, 3000000); });
}

bool SurfaceNVMe::start(IOService *provider)
{
    if (!diskWanted() || !IOService::start(provider)) return false;
    lock = IOLockAlloc();
    spare = IONewZero(Request, spares);
    if (!lock || !spare) return false;
    for (unsigned i = 0; i < spares; ++i) { spare[i].next = unused; unused = spare + i; }
    root = startsHere();
    board.noted = !root;
    sysctl_register_oid(&sysctl__debug_surface_disk_link);
    sysctl_register_oid(&sysctl__debug_surface_disk_rest);
    sysctl_register_oid(&sysctl__debug_surface_disk_memory);
    sysctl_register_oid(&sysctl__debug_surface_disk_look);
#if M5_PORT == 2
    sysctl_register_oid(&sysctl__debug_surface_words_trip);
#endif
    surface6::HealthNote::begin();
    // The card's driver may already be on its way.
    if (platform.find(0)) expect();
    if (!surface6::launch<SurfaceNVMe, &SurfaceNVMe::run>(this)) { board.over(); return false; }
    __atomic_store_n(&inside, this, __ATOMIC_RELEASE);
    sysctl_register_oid(&sysctl__debug_surface_disk_now);
    registerService();
    return true;
}

// What the two users of the SMMU's queue share. The other one waits for the disk from now on, but not for long.
void SurfaceNVMe::expect()
{
    auto *shared = board.turns ? nullptr : platform.shared();
    if (!shared) return;
    board.turns = &shared->smmu;
    asked = &shared->disk;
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
    if (r.model[0]) log.line("Surface M61 diskid m0=%x m1=%x m2=%x m3=%x m4=%x m5=%x m6=%x m7=%x m8=%x m9=%x f0=%x f1=%x spaces=%u sectors=%llu bytes=%u\n",
             r.model[0], r.model[1], r.model[2], r.model[3], r.model[4], r.model[5], r.model[6], r.model[7], r.model[8], r.model[9],
             r.firmware[0], r.firmware[1], r.namespaces, (unsigned long long)r.sectors, r.sectorBytes);
    if (r.sectors) log.line("Surface M61 disktable header=%u list=%u places=%u used=%u\n", r.tableCrc, r.listCrc, r.count, r.used);
    if (r.listCrc) log.line("Surface M61 diskown why=%u parts=%u root=%u\n", r.ownedWhy, r.own.count, root);
    for (unsigned i = 0; i < r.used && i < Reader::kept; ++i)
        log.line("Surface M61 diskpart n=%u type=%u first=%llu sectors=%llu\n", i + 1, r.part[i].type, (unsigned long long)r.part[i].first, (unsigned long long)r.part[i].sectors);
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
    // It has to be: from a disk on PCI Express APFS wants the root hash that iBoot hands over ("failed to find named root snapshot: Need authenticator"),
    // and the machine restarts. Tried in the emulator on 2026-12-31. It asks when it opens the system volume and not again, so the disk gets its real
    // name as soon as the Data volume is there (27.3-0.10.27, rename). Until then the system would call the internal disk a disk image.
    put(kIOPropertyProtocolCharacteristicsKey, kIOPropertyPhysicalInterconnectTypeKey,
        root ? kIOPropertyPhysicalInterconnectTypeVirtual : kIOPropertyPhysicalInterconnectTypePCIExpress,
        kIOPropertyPhysicalInterconnectLocationKey, kIOPropertyInternalKey);
    put(kIOPropertyDeviceCharacteristicsKey, kIOPropertyProductNameKey, product, kIOPropertyMediumTypeKey, kIOPropertyMediumTypeSolidStateKey);
    if (!frees) return;
    // For the file system, which asks before it says what is free (DKIOCGETFEATURES).
    if (auto *d = OSDictionary::withCapacity(1)) {
        if (d->setObject(kIOStorageFeatureUnmap, kOSBooleanTrue)) setProperty(kIOStorageFeaturesKey, d);
        d->release();
    }
}
// On a thread of its own: looking for the volume may need something from this very disk. diskarbitrationd, which passes the name on, starts later.
void SurfaceNVMeDisk::rename(void *p, wait_result_t)
{
    auto *disk = static_cast<SurfaceNVMeDisk *>(p);
    for (unsigned i = 0; i < 1200; ++i) {
        if (surface6::DataVolume::mounted(true)) { disk->describe(false); break; }
        IOSleep(50);
    }
    disk->release();
    thread_terminate(current_thread());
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
    disk->frees = disk->writes && reader.frees;
    disk->describe(root);
    if (!disk->attach(this)) return false;
    if (!disk->start(this)) { disk->detach(this); return false; }
    disk->registerService();
    thread_t t;
    if (root) {
        disk->retain();
        if (kernel_thread_start(SurfaceNVMeDisk::rename, disk, &t) == KERN_SUCCESS) thread_deallocate(t);
        else disk->release();
    }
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
    // Here and not on the driver's thread, for it may have to wait for memory that this very disk has to bring first.
    if (const IOReturn rc = buffer->prepare()) { driver->done(r); return rc; }
    buffer->retain();
    driver->ask(r);
    return kIOReturnSuccess;
}
// What the file system does not need any more. All of it is looked at before anything is sent, and the reader looks once more at what the disk gets.
IOReturn SurfaceNVMeDisk::doUnmap(IOBlockStorageDeviceExtent *places, UInt32 n, IOStorageUnmapOptions)
{
    using R = surface6::DiskRequest;
    if (!frees) return kIOReturnUnsupported;
    if (!places) return kIOReturnBadArgument;
    for (UInt32 i = 0; i < n; ++i) {
        const auto verdict = R::judge(R::Free, places[i].blockStart, places[i].blockCount, sectors, driver->own());
        if (verdict == R::Foreign) driver->refuse();
        if (verdict) return verdict == R::Foreign ? kIOReturnNotWritable : kIOReturnBadArgument;
    }
    for (UInt32 i = 0; i < n; i += SurfaceNVMe::atOnce)
        if (const IOReturn rc = driver->free(places + i, n - i < SurfaceNVMe::atOnce ? n - i : SurfaceNVMe::atOnce)) return rc;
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
    if (asked) __atomic_add_fetch(asked, 1, __ATOMIC_RELAXED);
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
    return await(r);
}
IOReturn SurfaceNVMe::free(const IOBlockStorageDeviceExtent *places, unsigned n)
{
    const uint64_t from = surface6::uptimeUs();
    if (!pace.may(from)) { surface6::DiskCount::add(count.kept, n); return kIOReturnSuccess; }
    Request r{};
    r.kind = Request::Free;
    r.places = places;
    r.count = n;
    const IOReturn rc = await(r);
    pace.took(from, surface6::uptimeUs());
    return rc;
}
IOReturn SurfaceNVMe::await(Request &r)
{
    r.waits = true;
    IOLockLock(lock);
    line.add(&r);
    IOLockWakeup(lock, &line, true);
    while (!r.finished) IOLockSleep(lock, &r, THREAD_UNINT);
    IOLockUnlock(lock);
    return r.result;
}

// The first of the line. It is looked at often while the disk works, hence without the lock as long as there is none.
Request *SurfaceNVMe::pull()
{
    if (!__atomic_load_n(&line.head, __ATOMIC_ACQUIRE)) return nullptr;
    IOLockLock(lock);
    Request *r = line.take();
    IOLockUnlock(lock);
    return r;
}
bool SurfaceNVMe::prepare(Request &r)
{
    r.begun = surface6::uptimeUs();
    r.result = closed ? kIOReturnOffline : kIOReturnSuccess;
    return !r.result;
}
// Gives a job to whoever of the helpers looks first, and wakes one if there are more jobs than helpers that look.
bool SurfaceNVMe::hand(const Lanes::Job &j)
{
    if (!helpers || !crew.push(j)) return false;
    if (__atomic_load_n(&sleepers, __ATOMIC_SEQ_CST) && crew.waiting() > __atomic_load_n(&lookers, __ATOMIC_SEQ_CST)) {
        IOLockLock(bench);
        IOLockWakeup(bench, &crew, true);
        IOLockUnlock(bench);
    }
    return true;
}
void SurfaceNVMe::hire()
{
    crew.begin();
    bench = IOLockAlloc();
    for (unsigned i = 0; bench && i < most; ++i) {
        thread_t t;
        retain();
        if (kernel_thread_start([](void *p, wait_result_t) { static_cast<SurfaceNVMe *>(p)->help(); }, this, &t) != KERN_SUCCESS) { release(); break; }
        thread_deallocate(t);
        ++helpers;
    }
}
// One helper, for as long as the system runs. After a job it looks for the next one for a moment before it sleeps.
void SurfaceNVMe::help()
{
    const auto count = [](unsigned &n, int by) { __atomic_add_fetch(&n, unsigned(by), __ATOMIC_SEQ_CST); };
    count(lookers, 1);
    for (uint64_t last = surface6::uptimeUs();;) {
        Lanes::Job j;
        if (crew.pull(j)) {
            count(lookers, -1);
            do lanes.run(j); while (crew.pull(j));
            count(lookers, 1);
            last = surface6::uptimeUs();
            continue;
        }
        if (surface6::uptimeUs() - last < 100) { board.spin(); continue; }
        IOLockLock(bench);
        count(lookers, -1);
        // Counted before the last look: whoever hands out a job after that look sees that somebody sleeps, and waits for the lock.
        count(sleepers, 1);
        if (crew.empty()) IOLockSleep(bench, &crew, THREAD_UNINT);
        count(sleepers, -1);
        count(lookers, 1);
        IOLockUnlock(bench);
        last = surface6::uptimeUs();
    }
}
bool SurfaceNVMe::put(Request &r, uint64_t sector, unsigned lane, unsigned n)
{
    if (r.kind == Request::Free) {
        for (unsigned i = 0; i < n; ++i) Reader::range(data(lane), i, r.places[sector + i].blockStart, r.places[sector + i].blockCount);
        return true;
    }
    const IOByteCount size = n * reader.sectorBytes;
    return r.buffer->readBytes(sector * reader.sectorBytes, data(lane), size) == size;
}
bool SurfaceNVMe::take(Request &r, uint64_t sector, unsigned lane, unsigned n)
{
    const IOByteCount size = n * reader.sectorBytes;
    return r.buffer->writeBytes(sector * reader.sectorBytes, data(lane), size) == size;
}
void SurfaceNVMe::over(Request &r)
{
    if (!r.result && r.why) r.result = r.why == Lanes::Memory ? kIOReturnVMError : r.why == Reader::Refused ? kIOReturnNotWritable : kIOReturnIOError;
    const IOByteCount moved = r.buffer ? r.good * reader.sectorBytes : 0;
    using Count = surface6::DiskCount;
    if (r.kind == Request::Flush) Count::add(count.flushes);
    else if (r.kind == Request::Free) {
        uint64_t all = 0;
        for (uint64_t i = 0; i < r.count; ++i) all += r.places[i].blockCount;
        Count::add(count.frees);
        if (!r.result) Count::add(count.freed, unsigned(all * reader.sectorBytes >> 20));
    } else {
        r.buffer->complete();
        const bool writes = r.kind == Request::Write;
        Count::add(writes ? count.writes : count.reads);
        Count::add(writes ? count.wrote : count.kib, unsigned(moved >> 10));
        r.buffer->release();
    }
    const unsigned us = unsigned(surface6::uptimeUs() - r.begun);
    if (r.result) Count::add(count.errors);
    if (us > __atomic_load_n(&count.slowest, __ATOMIC_RELAXED)) __atomic_store_n(&count.slowest, us, __ATOMIC_RELAXED);
    if (!r.waits) { IOStorage::complete(&r.completion, r.result, moved); return done(&r); }
    // The memory of this one belongs to who waits, and is gone as soon as the lock is free.
    IOLockLock(lock);
    r.finished = true;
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
    uint64_t moved = begin;         // when something last went to the disk or came back
    for (bool noted = false, expected = false;;) {
        using Wait = surface6::DiskWait;
        const bool busy = lanes.step();
        const auto how = Wait::how(!lanes.idle(), surface6::uptimeUs() - moved);
        bool end = false;
        if (busy || !lanes.idle()) nap.works(surface6::uptimeUs(), light, deep);
        else {
            nap.rests(moved);
            rest();
            look();
        }
        health(!busy && lanes.idle());
        if (busy) moved = surface6::uptimeUs();
        else if (how == Wait::Spin) board.spin();
        else if (how != Wait::Sleep) board.pause(how == Wait::Delay ? 20 : 1000);
        else {
            IOLockLock(lock);
            if (!line.head && (!closing || closed)) {
                AbsoluteTime until;
                const int every = __atomic_load_n(&diskLook, __ATOMIC_RELAXED);
                clock_interval_to_deadline(every > 0 && every < 1000 ? every : 1000, kMillisecondScale, &until);
                IOLockSleepDeadline(lock, &line, until, THREAD_UNINT);
            }
            end = closing && !line.head;        // first whatever is still in the line
            IOLockUnlock(lock);
            moved = surface6::uptimeUs();
        }
        count.deepest = lanes.deepest;
        count.handed = lanes.handed;
        const uint64_t now = surface6::uptimeUs();
        // Twenty seconds with the disk in the system: the next start may have it, too.
        if (!root && !noted && shown && now - begin > 20000000 && !reader.why) { noted = true; (void)trial.put("ok"); }
        // It is there and works: a restart in order before the twenty seconds are over is no reason to leave it alone from then on (TrialNote.h).
        if (const bool works = !root && !noted && shown && !reader.why; works != expected) { expected = works; trial.expect(works ? "ok" : nullptr); }
        if ((now > next && (!shown || !count.same(said))) || (end && !closed)) {
            said = count;
            next = now + 60000000;
            log.line("Surface M61 diskio reads=%u kib=%u writes=%u wrote=%u flushes=%u errors=%u refused=%u again=%u slowest=%u lanes=%u deepest=%u handed=%u why=%u at=%u frees=%u freed=%u kept=%u\n",
                     said.reads, said.kib, said.writes, said.wrote, said.flushes, said.errors, said.refused, reader.again, said.slowest, board.big + board.small, said.deepest, said.handed,
                     reader.why || shown ? reader.why : unsigned(NotShown), unsigned(now / 1000), said.frees, said.freed, said.kept);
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
    lends = 1;
    lend(true);
    if (root) listen();
    hire();
    shown = publish();
    if (!root) trial.begin(diskNote);
    loop();
}

extern "C" kern_return_t surface_nvme_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
extern "C" kern_return_t surface_nvme_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
