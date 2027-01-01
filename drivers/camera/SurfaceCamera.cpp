// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Surface 2076 only, since 27.3-0.1.9. The two colour cameras for the system, one at a time. The camera extension (cmio/) asks for pictures and
// makes them into what the apps see; the system asks the person before an app may have them.
//
// Private by its construction: a camera gets power only behind its light (CameraBoard.h), only while a client has it open, and only the
// system's camera service (its own user) can be that client. The memory of the pictures is cleared when it closes. The settings of the
// cameras are the machine owner's, from Microsoft's driver package (module.py); without them there is no camera.
//
// It is switched off by surface-camera=0 in the start arguments, and by itself for one start after a use that broke off (Trail). One thread
// does everything here.
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOMessage.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/pwr_mgt/RootDomain.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#include <sys/kauth.h>
#include "../../platform/DataFile.h"
#include "../../platform/DataNote.h"
#include "../../platform/Evidence.h"
#include "../../platform/HardBoard.h"
#include "../../platform/PowerVote.h"
#include "../../platform/Version.h"
#include "../../platform/smmu/AppsStream.h"
#include "CameraAbi.h"
#include "CameraTake.h"

inline void *operator new(size_t, void *p) noexcept { return p; }
namespace {
struct Board : surface8::HardBoard {
    bool request(const uint32_t *address, const uint32_t *data, unsigned count) { return surface8::powerVote(*this, address, data, count); }
};
struct SmmuRegisters {
    Board &b;
    uint32_t get(unsigned at) const { return b.get(Board::Smmu, at); }
    void set(unsigned at, uint32_t v) const { b.set(Board::Smmu, at, v); }
    void pause(unsigned us) const { b.pause(us); }
    void barrier() const { __asm__ volatile("dsb sy" ::: "memory"); }
};
using Stream = surface6::AppsStream<SmmuRegisters>;
using surfacecam::CameraMode;
using Take = surfacecam::CameraTake<Board>;
constexpr const char *cameraNote = "surface-camera-" SURFACE_VERSION ".txt";
constexpr uint32_t places = 1u << Board::Rsc | 1u << Board::CmdDb | 1u << Board::Smmu | 1u << Board::Tlmm | 1u << Board::Camera | 1u << Board::Gcc | 1u << Board::I2c5;
constexpr uid_t cameraServer = 262;             // _cmiodalassistants, whose extensions deal with cameras
constexpr unsigned tablePages = 48;
constexpr uint32_t seenAt = 0x20000000;         // where the camera's side finds the pictures
struct Parts {
    Board board;
    Take take{board};
    CameraMode modes[2];
    uint8_t names[0x20000];
};
} // namespace

class SurfaceCameraClient;
class SurfaceCamera : public IOService {
    OSDeclareDefaultStructors(SurfaceCamera)
public:
    bool start(IOService *provider) override;
    IOReturn newUserClient(task_t task, void *token, UInt32 type, OSDictionary *properties, IOUserClient **out) override;
    void run();
    uint32_t bytes(unsigned lens) const { return p->modes[lens].bytes(); }
    IOReturn begin(unsigned lens, IOBufferMemoryDescriptor *memory);
    IOReturn next(ScFrame *to);
    void acknowledge();
    void end();
    void leaving(SurfaceCameraClient *c) { IOLockLock(lock); if (client == c) client = nullptr; IOLockUnlock(lock); }
private:
    int prepare();
    int on();
    void off();
    void loop();
    static void ready(void *self, unsigned place);
    static IOReturn ending(void *self, void *, UInt32 message, IOService *, void *, vm_size_t);
    Parts *p;
    IOLock *lock;
    SurfaceCameraClient *client;
    IOBufferMemoryDescriptor *image;
    surface8::HardBoard::Memory tables;
    Stream *way;
    uint32_t bandwidth;
    unsigned lens, given, uses, pictures, faults;
    bool wanted, running, closing, closed, works;
    int why;
};
OSDefineMetaClassAndStructors(SurfaceCamera, IOService)

class SurfaceCameraClient : public IOUserClient {
    OSDeclareDefaultStructors(SurfaceCameraClient)
public:
    bool initWithTask(task_t owner, void *token, UInt32 type, OSDictionary *properties) override
    {
        lens = type;
        return type <= SC_REAR && IOUserClient::initWithTask(owner, token, type, properties);
    }
    bool start(IOService *provider) override
    {
        if (!(driver = OSDynamicCast(SurfaceCamera, provider)) || !IOUserClient::start(provider)) return false;
        image = IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task, IOOptionBits(kIODirectionInOut) | IOOptionBits(kIOMemoryKernelUserShared),
                                                            SC_PAGE + SC_SLOTS * SC_MAP_BYTES(driver->bytes(lens)), PAGE_SIZE);
        // Not more than a page: that would ask for 38 MB in one physical piece, which there was none of (27.3-0.1.11).
        if (!image) return false;
        bzero(image->getBytesNoCopy(), image->getLength());
        return true;
    }
    void leave()
    {
        if (on) driver->end();
        on = false;
        if (image) bzero(image->getBytesNoCopy(), image->getLength());
    }
    void stop(IOService *provider) override { leave(); if (driver) driver->leaving(this); IOUserClient::stop(provider); }
    IOReturn clientClose() override { leave(); if (!isInactive()) terminate(); return kIOReturnSuccess; }
    void free() override { OSSafeReleaseNULL(image); IOUserClient::free(); }
    IOReturn clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory) override
    {
        if (type != SC_IMAGE || !image) return kIOReturnBadArgument;
        *options = kIOMapReadOnly;
        image->retain();
        *memory = image;
        return kIOReturnSuccess;
    }
    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *a, IOExternalMethodDispatch *, OSObject *, void *) override
    {
        if (a->scalarInputCount || a->structureInputSize || a->scalarOutputCount || a->structureOutputSize) return kIOReturnBadArgument;
        switch (selector) {
        case SC_START: {
            if (on) return kIOReturnBusy;
            on = true;
            const IOReturn rc = driver->begin(lens, image);
            if (rc) leave();
            return rc;
        }
        case SC_NEXT: return on ? driver->next(static_cast<ScFrame *>(image->getBytesNoCopy())) : kIOReturnNotOpen;
        case SC_ACK: if (on) driver->acknowledge(); return on ? kIOReturnSuccess : kIOReturnNotOpen;
        case SC_STOP: leave(); return kIOReturnSuccess;
        }
        return kIOReturnUnsupported;
    }
private:
    SurfaceCamera *driver;
    IOBufferMemoryDescriptor *image;
    unsigned lens;
    bool on;
};
OSDefineMetaClassAndStructors(SurfaceCameraClient, IOUserClient)

bool SurfaceCamera::start(IOService *provider)
{
    unsigned v = 1;
    if ((PE_parse_boot_argn("surface-camera", &v, sizeof(v)) && !v) || !IOService::start(provider)) return false;
    return (lock = IOLockAlloc()) && surface6::launch<SurfaceCamera, &SurfaceCamera::run>(this);
}

IOReturn SurfaceCamera::newUserClient(task_t task, void *token, UInt32 type, OSDictionary *properties, IOUserClient **out)
{
    const uid_t who = kauth_cred_getuid(kauth_cred_get());
    if (!works || (who != cameraServer && who)) return kIOReturnNotPermitted;
    auto *c = OSTypeAlloc(SurfaceCameraClient);
    if (!c || !c->initWithTask(task, token, type, properties)) { OSSafeReleaseNULL(c); return kIOReturnBadArgument; }
    IOLockLock(lock);
    const bool taken = client || closing;
    if (!taken) client = c;
    IOLockUnlock(lock);
    if (taken) { c->release(); return kIOReturnExclusiveAccess; }
    if (!c->attach(this)) { leaving(c); c->release(); return kIOReturnError; }
    if (!c->start(this)) { leaving(c); c->detach(this); c->release(); return kIOReturnNoMemory; }
    *out = c;
    return kIOReturnSuccess;
}

IOReturn SurfaceCamera::begin(unsigned which, IOBufferMemoryDescriptor *memory)
{
    IOLockLock(lock);
    while (running && !closing) IOLockSleep(lock, &running, THREAD_UNINT);
    if (closing) { IOLockUnlock(lock); return kIOReturnNotReady; }
    lens = which;
    image = memory;
    given = 0;
    why = 0;
    wanted = true;
    IOLockWakeup(lock, &wanted, true);
    // Until it runs, or cannot.
    while (wanted && !running && !why) IOLockSleep(lock, &running, THREAD_UNINT);
    const int rc = why;
    IOLockUnlock(lock);
    return rc ? kIOReturnIOError : kIOReturnSuccess;
}
void SurfaceCamera::end()
{
    IOLockLock(lock);
    wanted = false;
    IOLockWakeup(lock, &wanted, true);
    IOLockWakeup(lock, &given, false);
    // The memory is the client's: it must not go before the camera has let go of it.
    while (running || image) IOLockSleep(lock, &running, THREAD_UNINT);
    IOLockUnlock(lock);
}
IOReturn SurfaceCamera::next(ScFrame *to)
{
    auto &t = p->take;
    uint64_t due;
    clock_interval_to_deadline(1000, kMillisecondScale, &due);
    IOLockLock(lock);
    t.reading = Take::none;
    while (wanted && running && !why && (t.newest == Take::none || t.total == given))
        if (IOLockSleepDeadline(lock, &given, due, THREAD_ABORTSAFE) != THREAD_AWAKENED) break;
    IOReturn rc = !wanted || !running || why ? kIOReturnIOError : t.newest == Take::none || t.total == given ? kIOReturnTimeout : kIOReturnSuccess;
    if (!rc) {
        const CameraMode &m = p->modes[lens];
        static constexpr uint32_t dots[4] = {SC_RGGB, SC_GRBG, SC_GBRG, SC_BGGR};
        t.reading = t.newest;
        given = t.total;
        ScFrame f{};
        f.magic = SC_MAGIC; f.version = SC_VERSION; f.lens = lens; f.sequence = given; f.width = m.width; f.height = m.height; f.stride = m.stride(); f.bytes = m.bytes();
        f.packing = SC_RAW10; f.bayer = dots[m.dots]; f.black = surfacecam::CameraPath<Board>::black; f.timestampNs = t.last * 1000; f.slot = t.reading;
        *to = f;
    }
    IOLockUnlock(lock);
    return rc;
}
void SurfaceCamera::acknowledge() { IOLockLock(lock); p->take.reading = Take::none; IOLockUnlock(lock); }

// The processor has read nothing of this place since the camera wrote it, but may have fetched some on its own.
void SurfaceCamera::ready(void *self, unsigned place)
{
    auto &c = *static_cast<SurfaceCamera *>(self);
    const uintptr_t from = uintptr_t(c.p->take.picture[place]), to = from + c.p->modes[c.lens].bytes();
    for (uintptr_t line = from; line < to; line += 64) __asm__ volatile("dc civac, %0" ::"r"(line) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
}

int SurfaceCamera::on()
{
    auto &b = p->board;
    auto &t = p->take;
    const CameraMode &m = p->modes[lens];
    const uint32_t slot = SC_MAP_BYTES(m.bytes());
    for (uint32_t i = 0; i < tables.bytes; i += 8) *reinterpret_cast<volatile uint64_t *>(tables.data + i) = 0;
    way->used = 1;
    auto *data = static_cast<const uint8_t *>(image->getBytesNoCopy());
    // Nothing of the zeros may still be on its way to the memory when the camera writes there.
    for (uintptr_t line = uintptr_t(data), end = line + image->getLength(); line < end; line += 64) __asm__ volatile("dc civac, %0" ::"r"(line) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
    int rc = 0;
    for (unsigned i = 0; !rc && i < SC_SLOTS; ++i) {
        t.picture[i] = data + SC_PAGE + i * slot;
        t.seen[i] = seenAt + i * slot;
        rc = int(way->gather(t.seen[i], slot, Stream::Plain, [&](uint64_t at, uint64_t &run) -> uint64_t {
            IOByteCount n = 0;
            const uint64_t place = image->getPhysicalSegment(SC_PAGE + i * slot + at, &n, kIOMemoryMapperNone);
            run = n;
            return place;
        }));
    }
    b.alone(true);
    if (!rc && !(rc = int(way->open()))) rc = int(way->route(0x800, 0x20));
    b.alone(false);
    surface8::Trail{cameraNote}.step(lens ? "rear" : "frnt");
    return rc ? rc : t.start(surfacecam::Lens(lens), m, bandwidth);
}
void SurfaceCamera::off()
{
    auto &t = p->take;
    const auto &n = t.path.counts;
    uint64_t far = 0;
    const uint32_t fault = way->fault(far);
    const int rc = t.stop();
    p->board.say("camera lens=%u why=%d off=%d pictures=%u missed=%u errors=%x bad=%u refused=%x overflow=%x fault=%x far=%llx lines=%u gain=%u mean=%u light=%d detail=%x,%x\n",
                 lens, why, rc, t.total, n.again, n.errors, n.crc, n.refused, n.overflow, fault, far, t.lines, t.gain, t.mean, t.camera.lit[lens], unsigned(t.camera.detail),
                 unsigned(t.path.detail));
    p->board.alone(true);
    way->close();
    p->board.alone(false);
    pictures += t.total;
    t.path.counts = {};
    if (!closing) surface8::Trail{cameraNote}.good();
}

void SurfaceCamera::loop()
{
    IOLockLock(lock);
    while (!closing) {
        if (!wanted) { IOLockSleep(lock, &wanted, THREAD_UNINT); continue; }
        IOLockUnlock(lock);
        ++uses;
        const int rc = on();
        IOLockLock(lock);
        why = rc;
        running = !rc;
        IOLockWakeup(lock, &running, false);
        bool noted = false;
        while (wanted && !why && !closing) {
            const unsigned had = p->take.total;
            // Two seconds well: the note does not wait for the end, which may be the system's.
            if (had == 60 && !noted) { noted = true; IOLockUnlock(lock); surface8::Trail{cameraNote}.good(); IOLockLock(lock); continue; }
            // The places change hands under the lock; what the camera is told in between takes a few milliseconds.
            const int now = p->take.step(ready, this);
            if (now) { why = now; ++faults; }
            if (p->take.total != had || why) IOLockWakeup(lock, &given, false);
            uint64_t due;
            clock_interval_to_deadline(1, kMillisecondScale, &due);
            (void)IOLockSleepDeadline(lock, &wanted, due, THREAD_UNINT);
        }
        if (why || closing) IOLockWakeup(lock, &given, false);
        IOLockUnlock(lock);
        if (!rc) p->take.path.look();
        off();
        IOLockLock(lock);
        wanted = running = false;
        image = nullptr;
        IOLockWakeup(lock, &running, false);
    }
    running = wanted = false;
    image = nullptr;
    IOLockWakeup(lock, &running, false);
    IOLockUnlock(lock);
}

IOReturn SurfaceCamera::ending(void *self, void *, UInt32 message, IOService *, void *, vm_size_t)
{
    if (message != kIOMessageSystemWillPowerOff && message != kIOMessageSystemWillRestart) return kIOReturnSuccess;
    auto *d = static_cast<SurfaceCamera *>(self);
    IOLockLock(d->lock);
    d->closing = true;
    IOLockWakeup(d->lock, &d->wanted, true);
    IOLockWakeup(d->lock, &d->running, false);
    IOLockUnlock(d->lock);
    for (unsigned i = 0; i < 2000 && !__atomic_load_n(&d->closed, __ATOMIC_ACQUIRE); ++i) IOSleep(1);
    return kIOReturnSuccess;
}

int SurfaceCamera::prepare()
{
    auto &b = p->board;
    if (!surface8::Trail::wait()) return -2;
    unsigned lenses = 0;
    for (unsigned i = 0; i < 2; ++i) {
        uint32_t n = 0;
        uint8_t *text = surface6::DataFile::whole(i ? "rear.txt" : "front.txt", 65536, n);
        if (!text) continue;
        if (p->modes[i].read(reinterpret_cast<const char *>(text), n) && p->modes[i].bytes() <= SC_MAX_BYTES) lenses |= 1u << i;
        IOFree(text, n + 1);
    }
    if (!lenses) return -3;
    if (!surface8::Trail{cameraNote}.may()) return -4;
    if (!b.open(places, tablePages * 4096)) return -1;
    b.talks = true;
    tables = b.memory(tablePages * 4096);
    void *room = IOMallocZero(sizeof(SmmuRegisters) + sizeof(Stream));
    if (!tables.data || !room) return -5;
    auto *registers = new (room) SmmuRegisters{b};
    way = new (static_cast<uint8_t *>(room) + sizeof(SmmuRegisters)) Stream{*registers, reinterpret_cast<volatile uint64_t *>(tables.data), tables.at, tablePages};
    for (unsigned i = 0; i < sizeof(p->names); i += 4) { const uint32_t w = b.get(Board::CmdDb, i); memcpy(p->names + i, &w, 4); }
    QcomRpmhResource r{};
    if (qcom_cmd_db_find(p->names, sizeof(p->names), "MM1", &r)) return -6;
    bandwidth = r.address;
    setProperty(SC_LENSES, uint64_t(lenses), 32);
    return 0;
}

void SurfaceCamera::run()
{
    void *room = IOMallocZero(sizeof(Parts));
    if (!room) return;
    p = new (room) Parts{};
    const int rc = prepare();
    p->board.say("camera ready=%d front=%ux%u rear=%ux%u vote=%x\n", rc, p->modes[0].width, p->modes[0].height, p->modes[1].width, p->modes[1].height, bandwidth);
    if (rc) return;
    if (getPMRootDomain()) (void)registerPrioritySleepWakeInterest(&SurfaceCamera::ending, this, nullptr);
    works = true;
    registerService();
    loop();
    __atomic_store_n(&closed, true, __ATOMIC_RELEASE);
}

extern "C" kern_return_t surface_camera_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
extern "C" kern_return_t surface_camera_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
