// SPDX-License-Identifier: MIT
// Surface 2076 only. The first step of USB4 (docs/<lang>/usb4.md), and since 27.3-0.9.46 what USB 3 needs of the plugs.
//
// By itself it does one thing, and only when the system comes from the internal disk: some seconds after the start it asks the processor that knows
// the plugs, and turns the PHY of a port to the pair of lanes that the plug has in use (Usb4Phy.h, turn()). Without that a USB 3 device came up as
// USB 2 whenever its plug was turned over. surface-plugs=0 in the boot arguments leaves it off. All else waits until root asks for it:
//   sudo sysctl debug.surface_usb4=look      only reads: clocks, switches, pads, what is plugged in
//   sudo sysctl debug.surface_usb4=0         starts the router of USB-C port 0, asks it for its configuration, and gives the port back to USB 3
//   sudo sysctl debug.surface_usb4=1         the same for port 1
//   sudo sysctl debug.surface_usb4=plug      asks the processor that knows what is in both ports, and goes on listening; again: what it knows now
//   sudo sysctl debug.surface_usb4=follow    as after the start: the PHYs go with the plugs
//   sudo sysctl debug.surface_usb4=turn01    port 0 turned over by hand (turn00: back; turn10, turn11: port 1). Nothing fast may be plugged in
//   sudo sysctl debug.surface_usb4=pan       and has it tell by itself what a plug is used for. With this a dock may go from USB 3 to USB4
//   sysctl debug.surface_usb4                what came of the last one
// 0 and 1 need the owner's own firmware (usb4-port0.bin, usb4-port1.bin on the Data volume, drivers/usb4/firmware.py) and an empty port.
//
// Each step has its word on the disk before it is taken. If the machine stopped in one, the next request says where and is refused; the one after
// that may try again. The same goes for what is done by itself, with a word of its own (surface-plug-VERSION.txt).
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <libkern/crypto/sha2.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#include <sys/errno.h>
#include <sys/sysctl.h>
#include "../../platform/DataFile.h"
#include "../../platform/DataNote.h"
#include "../../platform/Evidence.h"
#include "../../platform/HardBoard.h"
#include "../../platform/Version.h"
#include "Usb4Trial.h"

inline void *operator new(size_t, void *p) noexcept { return p; }

namespace {
constexpr const char *usb4Note = "surface-usb4-" SURFACE_VERSION ".txt", *plugNote = "surface-plug-" SURFACE_VERSION ".txt";
// What was said, for sysctl. Only one request writes at a time; READY is how much of it is whole.
char said[6144];
unsigned saidBytes, working, wanted;
thread_t scribe;                                   // whose words are for sysctl too
enum : unsigned { Look, Port0, Port1, Plugs, Pan, Follow, Turn, Words = Turn + 4 };      // TURN: of port 0 normal and turned over, of port 1 the same
unsigned following, automatic;
constexpr unsigned early = 7000;                   // ms: not before the desktop is there
bool follows()
{
    unsigned disk = 0, plugs = 1;
    (void)PE_parse_boot_argn("surface-plugs", &plugs, sizeof(plugs));
    return plugs && PE_parse_boot_argn("surface-disk-root", &disk, sizeof(disk)) && disk == 1;
}
IOService *theService;
bool (*begin)();                                  // a thread for the request

struct Usb4Board : surface8::HardBoard {
    static constexpr uint32_t places = 1u << Smem | 1u << Smmu | 1u << Tlmm | 1u << Gcc | 1u << Router0 | 1u << Router1 | 1u << UsbPhy | 1u << UsbAux | 1u << Tcsr |
                                       1u << Usb0 | 1u << Usb1 | 1u << Ipcc;
    surface8::Trail trail{usb4Note};
    unsigned number = 0, step = 0;                  // of the port, and of the step
    void say(const char *format, ...) __attribute__((noinline, format(printf, 2, 3)))
    {
        char text[320];
        va_list v;
        va_start(v, format);
        const int n = vsnprintf(text, sizeof(text), format, v);
        va_end(v);
        HardBoard::say("%s", text);
        if (current_thread() != scribe) return;
        const unsigned have = saidBytes, more = n < 0 ? 0 : unsigned(n) < sizeof(text) ? unsigned(n) : unsigned(sizeof(text) - 1);
        if (more > sizeof(said) - 1 - have) return;
        memcpy(said + have, text, more);
        __atomic_store_n(&saidBytes, have + more, __ATOMIC_RELEASE);
    }
    void mark(const char *what)
    {
        char word[5] = {char('0' + number), '-', char('0' + step / 10 % 10), char('0' + step % 10), 0};
        trail.step(word);
        say("usb4 port=%u step=%02u %s\n", number, step, what);
        ++step;
    }
};
using Usb4 = surface_usb4::Trial<Usb4Board>;
Usb4Board *board;
Usb4 *trial;

// The board and the trial are kept for good, for their memory is what a router may have seen.
const char *prepare()
{
    if (trial) return nullptr;
    if (!board) {
        if (!(board = static_cast<Usb4Board *>(IOMallocZero(sizeof(Usb4Board))))) return "no memory";
        new (board) Usb4Board;                      // IOMallocZero() runs no constructors
        if (!board->open(Usb4Board::places, Usb4::arena)) return "the places or the memory";
        board->talks = true;
    } else return "the places or the memory";       // as the last time
    void *room = IOMallocZero(sizeof(Usb4));
    if (!room) return "no memory";
    trial = new (room) Usb4(*board);
    return nullptr;
}
void sum(const uint8_t *data, size_t bytes, uint8_t *out)
{
    SHA256_CTX c;
    SHA256_Init(&c);
    SHA256_Update(&c, data, bytes);
    SHA256_Final(out, &c);
}
const char *once(unsigned what)
{
    if (const char *why = prepare()) return why;
    if (what == Look) { trial->look(); return nullptr; }
    if (what == Plugs || what == Follow) {
        if (what == Follow) __atomic_store_n(&following, 1u, __ATOMIC_RELEASE);
        const bool good = trial->plugs();
        board->trail.good();
        return good ? nullptr : "not good";
    }
    if (what >= Turn) {
        const unsigned i = (what - Turn) / 2;
        const int rc = trial->turn(i, (what - Turn) & 1);
        board->say("usb4 turn port=%u rc=%d lost=%u phy=%02x\n", i, rc, trial->router[i].phy.lost, trial->router[i].phy.status & 255);
        (void)trial->plugged(i);
        return rc < 0 ? "not good" : nullptr;
    }
    if (what == Pan) {
        if (!trial->talking) return "ask for \"plug\" first";
        __atomic_store_n(&trial->plugged_.wantsPan, 1u, __ATOMIC_RELEASE);
        IOSleep(3000);
        return trial->plugs() ? nullptr : "not good";
    }
    char name[] = "usb4-port0.bin", word[surface6::DataNote::size + 1];
    name[9] = char('0' + what - Port0);
    if (!surface6::DataVolume::mounted(true)) return "no volume";
    if (!surface6::DataNote::read(usb4Note, word) && !strncmp(word, "step", 4)) board->say("usb4 the machine stopped in \"%s\"\n", word);
    if (!board->trail.may()) return "refused, for the last try did not come to its end; the next request may try again";
    uint32_t bytes = 0;
    uint8_t *program = surface6::DataFile::whole(name, 1u << 16, bytes);
    if (!program) return "no firmware on the volume, or not root's alone";
    board->number = what - Port0;
    board->step = 0;
    const bool good = trial->attempt(what - Port0, program, bytes, sum);
    board->trail.good();
    IOFree(program, bytes + 1);
    return good ? nullptr : "not good";
}
int usb4Switch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    const unsigned have = __atomic_load_n(&saidBytes, __ATOMIC_ACQUIRE);
    char word[8]{};
    int err = have ? SYSCTL_OUT(req, said, have) : SYSCTL_OUT(req, "nothing yet", 11);
    if (!err) err = SYSCTL_OUT(req, "", 1);
    if (err || !req->newptr) return err;
    if (!req->newlen || req->newlen >= sizeof(word)) return EINVAL;
    if ((err = SYSCTL_IN(req, word, req->newlen))) return err;
    static const char *const words[Words] = {"look", "0", "1", "plug", "pan", "follow", "turn00", "turn01", "turn10", "turn11"};
    unsigned what = 0;
    while (what < Words && strcmp(word, words[what])) ++what;
    if (what == Words) return EINVAL;
    unsigned none = 0;
    if (!__atomic_compare_exchange_n(&working, &none, 1u, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return EBUSY;
    wanted = what;
    if (begin()) return 0;
    __atomic_store_n(&working, 0u, __ATOMIC_RELEASE);
    return EAGAIN;
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_usb4, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, usb4Switch, "A", "USB4: look, plug, pan, 0 or 1");
}

class SurfaceUSB4 : public IOService {
    OSDeclareDefaultStructors(SurfaceUSB4)
public:
    bool start(IOService *provider) override
    {
        if (theService || !IOService::start(provider)) return false;
        theService = this;
        begin = [] { return surface6::launch<SurfaceUSB4, &SurfaceUSB4::run>(static_cast<SurfaceUSB4 *>(theService)); };
        sysctl_register_oid(&sysctl__debug_surface_usb4);
        if (follows()) {
            working = automatic = 1;
            wanted = Follow;
            if (!begin()) working = automatic = 0;
        }
        return true;
    }
    // Only if the last start that did this was well afterwards.
    static bool mayFollow()
    {
        surface8::Trail trail{plugNote};
        if (!surface8::Trail::wait()) return false;
        while (surface6::uptimeMs() < early) IOSleep(100);
        if (!trail.may()) { IOLog("Surface USB4: the last start stopped at the plugs, so they are left alone\n"); return false; }
        trail.step("plug");
        return true;
    }
    void run()
    {
        const bool self = automatic;
        automatic = 0;
        if (self && !mayFollow()) { __atomic_store_n(&working, 0u, __ATOMIC_RELEASE); return; }
        __atomic_store_n(&saidBytes, 0u, __ATOMIC_RELEASE);
        scribe = current_thread();
        const bool before = trial && trial->talking;
        const char *why = once(wanted);
        if (board) board->say("usb4 end: %s\n", why ? why : "good");
        scribe = nullptr;
        if (self) surface8::Trail{plugNote}.good();
        __atomic_store_n(&working, 0u, __ATOMIC_RELEASE);
        // The thread that has opened the link is the one that listens, for good: a queue that nobody empties would hold the other side up.
        if (trial && trial->talking && !before) while (trial->plugged_.poll()) {
            const bool goes = __atomic_load_n(&following, __ATOMIC_ACQUIRE);
            if (goes) trial->follow();
            // Nothing announces itself here. A device tries its fast side for some tenths of a second after it was plugged in, and then falls back.
            IOSleep(goes && trial->plugged_.busy() ? 2 : 50);
        }
    }
};
OSDefineMetaClassAndStructors(SurfaceUSB4, IOService)

extern "C" {
kern_return_t surface_usb4_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
kern_return_t surface_usb4_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
}
