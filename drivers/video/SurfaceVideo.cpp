// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Surface 2076 only, since 27.3-0.3.1. The video unit's owner: it starts it, lets it show that it decodes right, and then gives it to macOS.
//
// macOS has a driver for a video unit that lies outside of a virtual machine, and its programs (VideoToolbox, and with it QuickTime, Safari and
// screen recordings) ask for it by name. Guoguang's bridge (X1EVideoParavirt.h, after Leo Zhang's PianoVideo; BSD-2-Clause-Patent) takes that
// name and hands what they want to a helper program of root, x1e-vt-encoderd, which speaks to the engine (VideoEngine.h).
//
// Nothing of that is there until the unit has decoded the two built-in films and every picture was right: a program that finds a unit uses it. Without
// the owner's firmware (qcvss8480.mbn on the Data volume, platform/DataFile.h), without the helper, with surface-video=0 in the start arguments, or in
// the start after one that broke off here (Trail), all films are decoded by the CPU as before.
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOMessage.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/pwr_mgt/RootDomain.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#include "../../platform/DataFile.h"
#include "../../platform/DataNote.h"
#include "../../platform/Evidence.h"
#include "../../platform/HardBoard.h"
#include "../../platform/Version.h"

inline void *operator new(size_t, void *p) noexcept { return p; }
namespace surface9 {
struct VideoBoard : surface8::HardBoard {
    static constexpr uint32_t workBytes = 256 * 1024;
    uint8_t scratch[workBytes];
    // The whole firmware, read once by the driver's own thread. The unit is started again whenever a film begins after a rest, and then deep in a
    // client's call, where the way through the file system would need more stack than is left.
    const uint8_t *firmware;
    uint32_t firmwareBytes;
    uint8_t *work() { return scratch; }
    int read(uint64_t at, void *to, size_t n) const
    {
        if (at > firmwareBytes || n > firmwareBytes - at) return -1;
        memcpy(to, firmware + at, n);
        return 0;
    }
    uint64_t size() const { return firmwareBytes; }
};
static VideoBoard *theBoard;
static inline VideoBoard &videoBoard() { return *theBoard; }
} // namespace surface9
// What the engine and upstream's decoder say goes to the system's log. The first lines of a start, with its self-test, go to the journal too: they
// say where it stopped, if it did.
static unsigned videoLines;
static void videoLog(const char *format, ...) __attribute__((noinline, format(printf, 1, 2)));
static void videoLog(const char *format, ...)
{
    char text[320];
    va_list v;
    va_start(v, format);
    (void)vsnprintf(text, sizeof(text), format, v);
    va_end(v);
    IOLog("%s", text);
    if (surface9::theBoard && surface9::theBoard->talks && __atomic_fetch_add(&videoLines, 1, __ATOMIC_RELAXED) < 400) surface9::theBoard->say("%s", text);
}
#define IOLog videoLog
#include "VideoEngine.h"
#undef IOLog
#include "HeldSurfaces.h"
#include "PictureCopy.h"
namespace surface9 {
// Who may ask for films to be decoded. Every program may that its sandbox lets open this service. Safari's do not get that far, and are let in here by
// name: 16 letters, which all of its processes have in common. Of those only the one for graphics and films gets in, by its entitlement (Leo Zhang's
// PianoVideo, BSD-2-Clause-Patent), and not the one that runs the programs of web pages.
extern "C" void proc_selfname(char *to, int bytes);
constexpr const char *granted = "com.apple.WebKit", *entitled = "com.apple.rootless.storage.WebKitGPUSandbox";
static bool mayWatch(task_t task)
{
    char name[33] = {};
    proc_selfname(name, sizeof(name));
    if (strncmp(name, granted, 16)) return true;
    OSObject *has = IOUserClient::copyClientEntitlement(task, entitled);
    const bool yes = has == kOSBooleanTrue;
    OSSafeReleaseNULL(has);
    return yes;
}
// The threads that bring large pictures into the programs' surfaces (PictureCopy.h).
struct Copier {
    IOLock *bench = nullptr;
    void lock() { IOLockLock(bench); }
    void unlock() { IOLockUnlock(bench); }
    void sleep(void *event) { (void)IOLockSleep(bench, event, THREAD_UNINT); }
    void wake(void *event) { IOLockWakeup(bench, event, false); }
};
static Copier copier;
static CopyCrew<Copier> copyCrew{copier};
static void hireCopiers()
{
    if (!(copier.bench = IOLockAlloc())) return;
    for (unsigned i = 0; i < 3; ++i) {
        thread_t t;
        if (kernel_thread_start([](void *, wait_result_t) { copyCrew.help([] { return false; }); }, nullptr, &t) != KERN_SUCCESS) break;
        thread_deallocate(t);
        ++copyCrew.helpers;
    }
}
// And those that make a film's memory (VideoEngine.h, gPieces): a crew of its own, for a picture must not wait for a film that begins. One film at a time.
static Copier maker;
static CopyCrew<Copier> makers{maker};
static IOLock *makersTurn;
static void makePieces(void (*work)(void *, unsigned), void *context, unsigned pieces)
{
    IOLockLock(makersTurn);
    makers.run(work, context, pieces);
    IOLockUnlock(makersTurn);
}
static void hireMakers()
{
    if (!(maker.bench = IOLockAlloc()) || !(makersTurn = IOLockAlloc())) return;
    for (unsigned i = 0; i < 3; ++i) {
        thread_t t;
        if (kernel_thread_start([](void *, wait_result_t) { makers.help([] { return false; }); }, nullptr, &t) != KERN_SUCCESS) break;
        thread_deallocate(t);
        ++makers.helpers;
    }
    x1e_vpu33::gPieces = makePieces;
}
// The caller has the unit's lock: one picture at a time.
static void copyPicture(const Picture &p)
{
    const auto piece = [](void *of, unsigned n) { static_cast<const Picture *>(of)->piece(n, [](const uint8_t *at, uint64_t bytes) { x1e_vpu33::cacheCleanRange(at, bytes); }); };
    if (uint64_t(p.bytes[0]) * p.rows[0] >= 2u << 20) { copyCrew.run(piece, const_cast<Picture *>(&p), Picture::pieces); return; }
    for (unsigned n = 0; n < Picture::pieces; ++n) piece(const_cast<Picture *>(&p), n);
}
} // namespace surface9
#include "X1EVideoParavirt.h"       // upstream's with patches/, from the build's folder (kernel/collection.py)

namespace {
using surface9::VideoBoard;
constexpr const char *videoNote = "surface-video-" SURFACE_VERSION ".txt", *firmwareName = "qcvss8480.mbn";
constexpr uint32_t places = 1u << VideoBoard::Rsc | 1u << VideoBoard::CmdDb | 1u << VideoBoard::Smmu | 1u << VideoBoard::Gcc | 1u << VideoBoard::Video |
                            1u << VideoBoard::VideoCc | 1u << VideoBoard::VideoRam;
constexpr uint32_t arena = 12u << 20;           // the three tables and the image's header
}

class SurfaceVideo : public IOService {
    OSDeclareDefaultStructors(SurfaceVideo)
public:
    bool start(IOService *provider) override;
    void run();
private:
    const char *begin();
    static IOReturn ending(void *self, void *, UInt32 message, IOService *, void *, vm_size_t);
};
OSDefineMetaClassAndStructors(SurfaceVideo, IOService)

bool SurfaceVideo::start(IOService *provider)
{
    uint32_t on = 1;
    if (!IOService::start(provider)) return false;
    (void)PE_parse_boot_argn("surface-video", &on, sizeof(on));
    if (!on) return true;
    return surface6::launch<SurfaceVideo, &SurfaceVideo::run>(this);
}
// The reason why there is no video unit in this start, or null.
const char *SurfaceVideo::begin()
{
    using namespace surface9;
    if (!(theBoard = static_cast<VideoBoard *>(IOMallocZero(sizeof(VideoBoard))))) return "no memory";
    new (theBoard) VideoBoard;
    VideoBoard &b = *theBoard;
    if (!surface8::Trail::wait()) return "no volume";
    if (!(b.firmware = surface6::DataFile::whole(firmwareName, 8u << 20, b.firmwareBytes))) return "no firmware on the volume, or not root's alone";
    if (!b.open(places, arena)) return "the places or the memory";
    b.talks = true;
    surface8::Trail trail{videoNote};
    if (!trail.may()) return "the last start broke off here";
    trail.step("on");
    const int rc = x1e_vpu33::apiSelfTest();
    trail.good();
    if (!rc) return nullptr;
    const int stage = x1e_vpu33::reached();
    x1e_vpu33::apiStop();
    return stage < 20 ? "the unit did not start" : "the films were not decoded right";
}
void SurfaceVideo::run()
{
    const uint64_t from = surface6::uptimeMs();
    const char *why = begin();
    char line[360];
    x1e_vpu33::formatStatus(line, sizeof(line));
    if (surface9::theBoard && surface9::theBoard->talks) {
        surface9::theBoard->say("video ready=%u ms=%llu %s\n", !why, surface6::uptimeMs() - from, why ? why : "");
        surface9::theBoard->say("video %s\n", line);
    }
    IOLog("Surface video: %s\n", why ? why : "ready");
    if (why) return;
    (void)registerPrioritySleepWakeInterest(ending, this, nullptr);
    surface9::hireCopiers();
    surface9::hireMakers();
    x1e_vtpv::publish();
    // What happened, whenever that was something. The unit stays on between two films (apiStop).
    uint64_t frames = 0, told = 0;
    for (unsigned round = 0;; ++round) {
        IOSleep(5000);
        (void)x1e_vpu33::apiRest();
        if (round % 12 != 11) continue;
        const uint64_t now = x1e_vpu33::framesDone();
        if (now == frames && told) continue;
        frames = now;
        ++told;
        x1e_vpu33::formatStatus(line, sizeof(line));
        surface9::theBoard->say("video %s\n", line);
        x1e_vtpv::formatStatus(line, sizeof(line));
        surface9::theBoard->say("video bridge %s\n", line);
    }
}
// At the end of the system the unit must not write into memory any more.
IOReturn SurfaceVideo::ending(void *, void *, UInt32 message, IOService *, void *, vm_size_t)
{
    if (message == kIOMessageSystemWillPowerOff || message == kIOMessageSystemWillRestart) x1e_vpu33::apiStop();
    return kIOReturnSuccess;
}
extern "C" kern_return_t surface_video_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
extern "C" kern_return_t surface_video_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
