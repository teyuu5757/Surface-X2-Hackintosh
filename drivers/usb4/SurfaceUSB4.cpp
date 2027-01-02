// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Surface 2076 only. The first step of USB4 (docs/<lang>/usb4.md), and since 27.3-0.9.46 what USB 3 needs of the plugs.
//
// By itself it does two things, and only when the system comes from the internal disk: some seconds after the start it asks the processor that knows
// the plugs, and turns the PHY of a port to the pair of lanes that the plug has in use (Usb4Phy.h, turn()). Without that a USB 3 device came up as
// USB 2 whenever its plug was turned over. surface-plugs=0 in the boot arguments leaves it off.
//
// Since 27.3-0.9.49 it also brings up what is plugged in with USB4 or Thunderbolt 3, if there is a disk behind it, and gives that to the system (Cable.h,
// CableDisk.h). Whatever has none for us, a dock for instance, is left alone until it is pulled, and does not go back to USB 3 by itself (Cable.h).
// surface-cable=0 leaves this off. All else waits until root asks:
//   sudo sysctl debug.surface_usb4=look      only reads: clocks, switches, pads, what is plugged in
//   sudo sysctl debug.surface_usb4=0         starts the router of USB-C port 0, asks it for its configuration, and gives the port back to USB 3
//   sudo sysctl debug.surface_usb4=1         the same for port 1
//   sudo sysctl debug.surface_usb4=plug      asks the processor that knows what is in both ports, and goes on listening; again: what it knows now
//   sudo sysctl debug.surface_usb4=follow    as after the start: the PHYs go with the plugs
//   sudo sysctl debug.surface_usb4=turn01    port 0 turned over by hand (turn00: back; turn10, turn11: port 1). Nothing fast may be plugged in
//   sudo sysctl debug.surface_usb4=pan       and has it tell by itself what a plug is used for. With this a dock may go from USB 3 to USB4
//   sudo sysctl debug.surface_usb4=screen    asks the display in a port what it is and what it can show (Screen.h). No picture is sent to it
//   sudo sysctl debug.surface_usb4=picture   and shows it a chequered test picture for half a minute (ScreenLink.h). "picture N" (hexadecimal): with these
//                                            changes (ScreenLink.h, Way), and the display is asked something after every step. "picture 80": nothing is done,
//                                            and "screen KIND r|w AT N|VALUES" says for five minutes what is (Usb4Trial.h, byHand; hexadecimal)
//   sudo sysctl debug.surface_usb4=link      the same as pan, and waits five minutes for a USB4 or Thunderbolt 3 device in either port. Then it starts that
//                                            port's router, brings the cable up, asks the device what it is, watches the link for 20 seconds and
//                                            gives the port back. No tunnel is made: nothing on a disk behind it is read or written
//   sudo sysctl debug.surface_usb4="display N"  whether displays are looked for by themselves: 0 no (the one that is there goes), 1 yes, as after the start
//   sudo sysctl debug.surface_usb4=ro        the disk behind a cable may not be written, from now on (rw: it may). The one that is there is let go of and
//                                            taken again, so nothing on it may be in use
//   sudo sysctl debug.surface_usb4=log       reads the diary of the processor that agrees with the other end what the plug is used for, from now on:
//                                            sudo sysctl -n debug.surface_usb4_log. "log CATEGORIES LEVEL" (hexadecimal) says how much it writes
//   sudo sysctl debug.surface_usb4="ucsi N"  one question about the connectors (hexadecimal, PlugLink.h, MAY), and its answer
//   sudo sysctl debug.surface_usb4="pan N"   the word that says what plugs may be used for, as it stands (0: as the driver has it)
//   sudo sysctl debug.surface_usb4=tunnel    as link, and then through a tunnel for PCIe to a disk behind it: what it is, its partitions' types, how fast it
//                                            reads, and whether the same sectors come out the same twice. It is only read, and the system does not see it
//   sudo sysctl debug.surface_usb4=open      as tunnel, but what fails stays as it is for a quarter of an hour and answers questions about its registers
//                                            (Usb4Link.h, wait()): "get ROUTE SPACE ADAPTER AT WORDS", "put ROUTE SPACE ADAPTER AT WORD ...", up to four words,
//                                            hexadecimal; "go" tries it once more. For finding out why a device does not work, by hand
//   sysctl debug.surface_usb4                what came of the last one, or has come so far
// Since 27.3-0.10.2 a display in a socket gets the desktop by itself (ScreenLink.h, ../display/ScreenHead.h), with words of its own on the disk
// (surface-screen-VERSION.txt). surface-screens=0 in the boot arguments leaves it out.
// 0, 1, link, tunnel and open need the owner's own firmware (usb4-port0.bin, usb4-port1.bin on the Data volume, drivers/usb4/firmware.py); 0 and 1 an empty port.
//
// Each step has its word on the disk before it is taken. If the machine stopped in one, the next request says where and is refused; the one after
// that may try again. The same goes for what is done by itself, with a word of its own (surface-plug-VERSION.txt).
#include <TargetConditionals.h>
#undef TARGET_OS_OSX
#define TARGET_OS_OSX 1             // the class of the disks as macOS has it
#include <IOKit/IOLib.h>
#include <IOKit/IOMessage.h>
#include <IOKit/IOService.h>
#include <IOKit/pwr_mgt/RootDomain.h>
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
#include "Cable.h"
#include "CableDisk.h"
#include "TunnelBoard.h"
#include "Usb4Trial.h"

inline void *operator new(size_t, void *p) noexcept { return p; }

namespace {
constexpr const char *screenNote = "surface-screen-" SURFACE_VERSION ".txt";
constexpr const char *usb4Note = "surface-usb4-" SURFACE_VERSION ".txt", *plugNote = "surface-plug-" SURFACE_VERSION ".txt";
// What was said, for sysctl. Only one request writes at a time; READY is how much of it is whole.
char said[49152];
unsigned saidBytes, working, wanted;
thread_t scribe;                                   // whose words are for sysctl too
enum : unsigned { Look, Port0, Port1, Plugs, Pan, Follow, LinkUp, TunnelUp, OpenUp, Shown, Picture, Turn, Words = Turn + 4 };      // TURN: of port 0 normal and turned over, of port 1 the same
unsigned following, automatic, pictureWays, pictureAsks;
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
                                       1u << Usb0 | 1u << Usb1 | 1u << Ipcc | 1u << DispCc | 1u << Screens;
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
    // The rest of USB 3's controllers (drivers/usb/UsbRestDriver.h): first the word that the socket is taken, then a look whether its controller rests; it does it the other way
    // round. It is back within some tenths of a second.
    bool rests(unsigned i) const { return shared && __atomic_load_n(&shared->usbRests, __ATOMIC_SEQ_CST) >> i & 1; }
    bool awake(unsigned i)
    {
        if (!shared) return true;
        __atomic_store_n(&shared->usbTaken[i], 1u, __ATOMIC_SEQ_CST);
        for (unsigned n = 0; n < 400 && rests(i); ++n) IOSleep(5);
        return !rests(i);
    }
    void left(unsigned i) { if (shared) __atomic_store_n(&shared->usbTaken[i], 0u, __ATOMIC_RELEASE); }
    // The display's thread has a note and steps of its own: a disk may be in use at the other socket.
    surface8::Trail screens{screenNote};
    thread_t screener = nullptr;
    unsigned screenPort = 0, screenStep = 0;
    void mark(const char *what)
    {
        if (current_thread() == screener) {
            const char word[5] = {char('0' + screenPort), '-', char('0' + screenStep / 10 % 10), char('0' + screenStep % 10), 0};
            screens.step(word);
            HardBoard::say("screen port=%u step=%02u %s\n", screenPort, screenStep, what);
            ++screenStep;
            return;
        }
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
// What a disk behind a tunnel needs under it. Kept for good: the SMMU knows its tables.
TunnelBoard *cable;
bool readied(unsigned i)
{
    if (!cable) {
        if (!(cable = static_cast<TunnelBoard *>(IOMallocZero(sizeof(TunnelBoard))))) return false;
        new (cable) TunnelBoard;
        cable->noted = false;                       // the notes are this driver's
        cable->marks = [](const char *what) { board->mark(what); };
    }
    cable->port = i;
    cable->turns = &board->shared->smmu;
    return cable->loader.handoff(surface6::Evidence::arg("m6-win"), board->platform.service);
}
struct ReadBack {
    TunnelReader disk{*cable};
    surface_usb4::Reading<TunnelReader> reading{};
};
// USE(reader, reading, known) with the disk behind PORT, which may be written if WRITES.
template<class Port, class Use> __attribute__((noinline)) bool withReader(Port &port, bool writes, Use use)
{
    const unsigned who = port.stream();
    const int known = cable->fenceFor(who);
    void *room = known < 0 ? nullptr : IOMallocZero(sizeof(ReadBack));
    if (!room) { board->say("usb4 disk: no memory\n"); return false; }
    auto &x = *new (room) ReadBack;
    auto &r = x.disk;
    const unsigned rc = r.visit(who, port.disk.id, port.disk.bar, known, writes);
    board->say("usb4 disk who=%x why=%u place=%u table=%u/%u branches=%u tag=%x known=%d version=%x status=%x answers=%u\n", who, rc, r.place, r.stream.why, r.stream.domain.step,
               r.stream.branches, r.stream.tag, known, r.version, r.status, r.answers);
    bool good = !rc;
    if (good) {
        char name[41];
        for (unsigned i = 0; i < 40; ++i) { const char c = char(r.model[i / 4] >> (24 - 8 * (i % 4))); name[i] = c >= ' ' && c < 127 ? c : ' '; }
        name[40] = 0;
        board->say("usb4 disk \"%s\" sectors=%llu of %u bytes, at once=%u, partitions=%u, written=%u\n", name, (unsigned long long)r.sectors, r.sectorBytes, r.atOnce, r.used, r.own.count);
        for (unsigned i = 0; i < r.used && i < r.kept; ++i)
            board->say("usb4 disk partition=%u type=%u first=%llu sectors=%llu\n", i + 1, r.part[i].type, (unsigned long long)r.part[i].first, (unsigned long long)r.part[i].sectors);
        good = use(r, x.reading);
    }
    board->mark("disk off");
    r.close();
    board->say("usb4 disk stopped=%u holds=%u why=%u refused by the SMMU=%u kind=%x\n", r.stopped, r.holds, r.why, r.events, r.refusal);
    x.~ReadBack();
    IOFree(room, sizeof(ReadBack));
    return good;
}
template<class Reading> bool readOnce(TunnelReader &r, Reading &reading, unsigned chunks, bool sums, bool again)
{
    board->mark("read");
    const bool good = reading.run(*cable, r, chunks, sums, again);
    board->say("usb4 disk read=%llu MiB %s us=%llu speed=%llu MB/s why=%u differ=%u slowest=%u again=%u\n", (unsigned long long)(reading.bytes >> 20), again ? "again" : "once",
               (unsigned long long)reading.us, (unsigned long long)(reading.us ? reading.bytes / reading.us : 0), reading.why, reading.differ, r.slowest, r.again);
    return good;
}
template<class Port> bool readDisk(Port &port)
{
    return withReader(port, false, [](TunnelReader &r, auto &reading) {
        return readOnce(r, reading, 512, true, false) && readOnce(r, reading, 512, true, true) && readOnce(r, reading, 8192, false, false);
    });
}
// The firmware of both routers, once and for good.
struct Program { uint8_t *data; uint32_t bytes; } programs[surface_usb4::ports];
bool programmed(unsigned i)
{
    if (programs[i].data) return true;
    char name[] = "usb4-port0.bin";
    name[9] = char('0' + i);
    uint32_t bytes = 0;
    uint8_t *data = surface6::DataFile::whole(name, 1u << 16, bytes);
    programs[i].bytes = bytes;
    __atomic_store_n(&programs[i].data, data, __ATOMIC_RELEASE);
    return data;
}

// By itself, since 27.3-0.9.49: what is plugged in with USB4 or Thunderbolt 3 is brought up, and its disk given to the system (Cable.h, CableDisk.h).
// WRITING: the system may write to it. RENEW: the disk is let go of, and taken again as WRITING has it now.
using Keeper = surface_usb4::Cable<surface_usb4::PlugLink<Usb4Board>>;
CableServe served;
unsigned writing = 1, renew;
// By itself, since 27.3-0.10.2: a display. SHOWING: whether they are looked for.
unsigned showing = 1;
bool screensWanted()
{
    unsigned v = 1;
    (void)PE_parse_boot_argn("surface-screens", &v, sizeof(v));
    return v && follows();
}
bool cableWanted()
{
    unsigned v = 1;
    (void)PE_parse_boot_argn("surface-cable", &v, sizeof(v));
    return v && follows();
}
Keeper::Outcome serveCable(unsigned i)
{
    using K = Keeper;
    if (!readied(i)) return K::Failed;
    K::Outcome how = K::Failed;
    __atomic_store_n(&renew, 0u, __ATOMIC_RELEASE);     // said while there was no disk: this one is taken as it should be from the beginning
    (void)trial->tunnel(i, programs[i].data, programs[i].bytes, sum, *cable, [&how](auto &port, auto alive) {
        return withReader(port, __atomic_load_n(&writing, __ATOMIC_ACQUIRE), [&](TunnelReader &r, auto &reading) {
            // Once more before the system trusts it: 32 MiB, twice the same.
            if (!readOnce(r, reading, 256, true, false) || !readOnce(r, reading, 256, true, true)) return false;
            board->mark("in use");
            const uint64_t from = board->now();
            const auto stays = [&] { return !__atomic_exchange_n(&renew, 0u, __ATOMIC_ACQ_REL) ? alive() : (served.let(), true); };
            const auto end = served.run(theService, r, *cable, stays, [] { board->trail.good(); });
            const auto &c = served.count;
            board->say("usb4 disk end=%u after %llu s reads=%u kib=%u writes=%u wrote=%u flushes=%u errors=%u\n", end, (unsigned long long)(board->now() - from) / 1000000,
                       c.reads, c.kib, c.writes, c.wrote, c.flushes, c.errors);
            if (end == CableServe::Gone || end == CableServe::System) how = K::Served;
            return how == K::Served;
        });
    });
    __atomic_store_n(&served.held, false, __ATOMIC_RELEASE);
    cable->leave();
    return how == K::Failed && trial->link_.none ? K::Nothing : how;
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
    unsigned i = what - Port0;
    const bool waits = what == LinkUp || what == TunnelUp || what == OpenUp;
    char word[surface6::DataNote::size + 1];
    if ((waits || what == Shown || what == Picture) && !trial->talking) return "ask for \"plug\" first";
    if (!surface6::DataVolume::mounted(true)) return "no volume";
    if (!surface6::DataNote::read(usb4Note, word) && !strncmp(word, "step", 4)) board->say("usb4 the machine stopped in \"%s\"\n", word);
    if (!board->trail.may()) return "refused, for the last try did not come to its end; the next request may try again";
    if (what == Shown || what == Picture) {
        for (i = 0; i < surface_usb4::ports && !trial->plugged_.shows(i); ++i) ;
        if (i == surface_usb4::ports) return "no display in either port";
        board->number = i;
        board->step = 0;
        const bool seen = what == Picture ? trial->picture(i, pictureAsks ? 10 : 30, pictureWays, pictureAsks) : trial->screen(i);
        board->trail.good();
        return seen ? nullptr : "not good";
    }
    // Both before anything is waited for: some enclosures give the tunnel up after ten seconds.
    for (unsigned k = 0; k < surface_usb4::ports; ++k) if ((waits || k == i) && !programmed(k)) return "no firmware on the volume, or not root's alone";
    if (waits) {
        __atomic_store_n(&trial->plugged_.wantsPan, 1u, __ATOMIC_RELEASE);
        board->say("usb4 link: waits for a USB4 or Thunderbolt 3 device\n");
        const uint64_t from = board->now();
        for (i = 0; !trial->plugged_.tunnels(i); i = (i + 1) % surface_usb4::ports) {
            if (board->now() - from > 300000000) { board->trail.good(); return "nobody came with a tunnel"; }
            if (i) IOSleep(5);
        }
        IOSleep(2);                                 // the rest of what the message says
    }
    board->number = i;
    board->step = 0;
    bool good = false;
    if (what == LinkUp) good = trial->link(i, programs[i].data, programs[i].bytes, sum);
    else if (what == TunnelUp || what == OpenUp) {
        if (!readied(i)) { board->trail.good(); return "the loader's map of the memory"; }
        const auto read = [](auto &port, auto) { return readDisk(port); };
        good = what == OpenUp ? trial->ask(i, programs[i].data, programs[i].bytes, sum, *cable, read) : trial->tunnel(i, programs[i].data, programs[i].bytes, sum, *cable, read);
        cable->leave();
    } else good = trial->attempt(i, programs[i].data, programs[i].bytes, sum);
    board->trail.good();
    return good ? nullptr : "not good";
}
// For finding out why a device does not get what it could: the words with numbers behind them. -1: none of these. By the thread of whoever asks.
constexpr uint32_t diaryBytes = 256 * 1024;
char *diary;
uint64_t number(const char *&s)
{
    uint64_t v = 0;
    while (*s == ' ') ++s;
    for (;; ++s) {
        const char c = *s;
        if (c >= '0' && c <= '9') v = v << 4 | unsigned(c - '0');
        else if (c >= 'a' && c <= 'f') v = v << 4 | unsigned(c - 'a' + 10);
        else return v;
    }
}
// "get", "put" and "go", for what waits after "open". -1: none of these.
int asking(const char *word)
{
    const bool go = !strcmp(word, "go"), writes = !strncmp(word, "put ", 4);
    if (!go && !writes && strncmp(word, "get ", 4)) return -1;
    if (!trial || !trial->link_.asks) return EAGAIN;
    auto &q = trial->link_.question;
    using Q = Usb4::Question;
    if (__atomic_load_n(&q.state, __ATOMIC_ACQUIRE) == Q::Asked) return EBUSY;
    q.go = go;
    if (!go) {
        const char *s = word + 4;
        q.writes = writes;
        q.route = number(s);
        const uint64_t space = number(s), adapter = number(s), at = number(s);
        unsigned n = 0;
        if (writes) for (; n < 4 && *s == ' '; ++n) q.data[n] = uint32_t(number(s));
        else { n = unsigned(number(s)); bzero(q.data, sizeof(q.data)); }
        if (*s || !n || n > 4 || space > 8 || adapter > 63 || at % (space < 4 ? 1 : 4) || at >= (space < 4 ? 0x2000 : 0x1000000)) return EINVAL;
        q.space = uint8_t(space);
        q.adapter = uint8_t(adapter);
        q.at = uint32_t(at);
        q.words = uint8_t(n);
    }
    __atomic_store_n(&q.state, uint32_t(Q::Asked), __ATOMIC_RELEASE);
    for (unsigned i = 0; i < 300 && __atomic_load_n(&q.state, __ATOMIC_ACQUIRE) == Q::Asked; ++i) IOSleep(10);
    uint32_t asked = Q::Asked;
    if (__atomic_compare_exchange_n(&q.state, &asked, uint32_t(Q::None), false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return EAGAIN;      // nothing waits just now
    return q.good ? 0 : EIO;
}
int looking(const char *word)
{
    if (const int rc = asking(word); rc >= 0) return rc;
    // One step of a link that is made by hand.
    if (!strncmp(word, "screen ", 7)) {
        if (!trial || !trial->holds) return EAGAIN;
        auto &w = trial->word;
        const char *s = word + 7;
        w.kind = *s;
        if (*s) ++s;
        while (*s == ' ') ++s;
        w.writes = *s == 'w';
        if (*s == 'r' || *s == 'w') ++s;
        w.at = uint32_t(number(s));
        w.n = 0;
        if (w.writes || w.kind == 'l') { while (*s == ' ' && w.n < 16) w.v[w.n++] = uint32_t(number(s)); }
        else if (*s) w.n = uint32_t(number(s));
        if (*s) return EINVAL;
        if (!w.n) w.n = 1;
        if (w.kind == 'l') w.at = w.at == 0x5400 ? 5400 : w.at == 0x2700 ? 2700 : w.at == 0x8100 ? 8100 : 1620;
        __atomic_store_n(&w.state, uint32_t(w.Asked), __ATOMIC_RELEASE);
        for (unsigned i = 0; i < 600 && __atomic_load_n(&w.state, __ATOMIC_ACQUIRE) != w.Done; ++i) IOSleep(10);
        return __atomic_load_n(&w.state, __ATOMIC_ACQUIRE) == w.Done ? 0 : EIO;
    }
    if (!strncmp(word, "display ", 8)) {
        if ((word[8] != '0' && word[8] != '1') || word[9]) return EINVAL;
        __atomic_store_n(&showing, unsigned(word[8] == '1'), __ATOMIC_RELEASE);
        return 0;
    }
    if (!trial || !trial->talking) return !strncmp(word, "log", 3) || !strncmp(word, "ucsi ", 5) || !strncmp(word, "pan ", 4) ? EAGAIN : -1;
    auto &l = trial->plugged_;
    if (!strncmp(word, "log", 3)) {
        const char *s = word + 3;
        const uint64_t categories = number(s), level = number(s);
        if (!diary) {
            auto *room = static_cast<uint8_t *>(IOMallocZero(l.logRoom));
            auto *text = static_cast<char *>(IOMallocZero(diaryBytes));
            if (!room || !text) return ENOMEM;
            diary = text;
            l.listen(room, text, diaryBytes);
        }
        if (word[3] == ' ') l.tune(categories, unsigned(level));
        return 0;
    }
    if (!strncmp(word, "pan ", 4)) {
        const char *s = word + 4;
        const uint64_t v = number(s);
        if (v > 127) return EINVAL;
        __atomic_store_n(&l.panArgument, unsigned(v), __ATOMIC_RELEASE);
        return 0;
    }
    if (strncmp(word, "ucsi ", 5)) return -1;
    const char *s = word + 5;
    const uint64_t control = number(s);
    if (!l.question1(control)) return l.may(control) ? EBUSY : EINVAL;
    for (unsigned i = 0; i < 700 && __atomic_load_n(&l.renewal, __ATOMIC_ACQUIRE); ++i) IOSleep(10);
    char text[128];
    unsigned at = 0;
    for (unsigned i = 0; i < l.replyBytes && i < 48; ++i) at += unsigned(snprintf(text + at, sizeof(text) - at, "%02x", l.reply[i]));
    text[at] = 0;
    unsigned none = 0;
    if (__atomic_compare_exchange_n(&working, &none, 1u, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        __atomic_store_n(&saidBytes, 0u, __ATOMIC_RELEASE);
        scribe = current_thread();
        board->say("usb4 ucsi %llx cci=%08x bytes=%u %s\n", (unsigned long long)control, l.replyCci, l.replyBytes, text);
        scribe = nullptr;
        __atomic_store_n(&working, 0u, __ATOMIC_RELEASE);
    }
    return l.replyCci ? 0 : EIO;
}
int diarySwitch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    if (!diary || !trial) return SYSCTL_OUT(req, "", 1);
    const uint32_t all = trial->plugged_.logAt, have = all < diaryBytes ? all : diaryBytes, from = (all - have) % diaryBytes, first = have < diaryBytes - from ? have : diaryBytes - from;
    int err = SYSCTL_OUT(req, diary + from, first);
    if (!err && have > first) err = SYSCTL_OUT(req, diary, have - first);
    return err ? err : SYSCTL_OUT(req, "", 1);
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_usb4_log, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED, nullptr, 0, diarySwitch, "A", "USB4: what the plugs' processor writes down");
int usb4Switch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    const unsigned have = __atomic_load_n(&saidBytes, __ATOMIC_ACQUIRE);
    char word[96]{};
    int err = have ? SYSCTL_OUT(req, said, have) : SYSCTL_OUT(req, "nothing yet", 11);
    if (!err) err = SYSCTL_OUT(req, "", 1);
    if (err || !req->newptr) return err;
    if (!req->newlen || req->newlen >= sizeof(word)) return EINVAL;
    if ((err = SYSCTL_IN(req, word, req->newlen))) return err;
    if (const int rc = looking(word); rc >= 0) return rc;
    // These two are not for the thread: they change what the cable's own does.
    if (!strcmp(word, "ro") || !strcmp(word, "rw")) {
        __atomic_store_n(&writing, unsigned(word[1] == 'w'), __ATOMIC_RELEASE);
        __atomic_store_n(&renew, 1u, __ATOMIC_RELEASE);
        return 0;
    }
    pictureAsks = !strncmp(word, "picture ", 8);
    pictureWays = 0;
    if (pictureAsks) { const char *s = word + 8; pictureWays = unsigned(number(s)); if (*s) return EINVAL; word[7] = 0; }
    static const char *const words[Words] = {"look", "0", "1", "plug", "pan", "follow", "link", "tunnel", "open", "screen", "picture", "turn00", "turn01", "turn10", "turn11"};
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
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_usb4, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, usb4Switch, "A", "USB4: look, plug, pan, link, tunnel, open, 0 or 1");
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
        sysctl_register_oid(&sysctl__debug_surface_usb4_log);
        if (follows()) {
            working = automatic = 1;
            wanted = Follow;
            if (!begin()) working = automatic = 0;
        }
        if (cableWanted() && served.begin()) {
            if (getPMRootDomain()) (void)registerPrioritySleepWakeInterest(&SurfaceUSB4::ending, this, nullptr);
            (void)surface6::launch<SurfaceUSB4, &SurfaceUSB4::keep>(this);
        }
        if (screensWanted()) (void)surface6::launch<SurfaceUSB4, &SurfaceUSB4::display>(this);
        return true;
    }
    // The system ends: the disk is told, as the one inside is.
    static IOReturn ending(void *, void *, UInt32 message, IOService *, void *, vm_size_t)
    {
        if (message == kIOMessageSystemWillPowerOff || message == kIOMessageSystemWillRestart) served.end();
        return kIOReturnSuccess;
    }
    // For as long as the system runs.
    void keep()
    {
        // Not before the look at the plugs has ended: until then its own step is on the disk, and would be taken for one at which the last start stopped.
        for (unsigned i = 0; !(__atomic_load_n(&following, __ATOMIC_ACQUIRE) && !__atomic_load_n(&working, __ATOMIC_ACQUIRE) && trial && trial->talking); ++i) { if (i == 6000) return; IOSleep(100); }
        for (unsigned k = 0; k < surface_usb4::ports; ++k) if (!programmed(k)) { board->say("usb4 cable: no firmware, so USB4 and Thunderbolt stay off\n"); return; }
        if (!board->trail.may()) { board->say("usb4 cable: the last start stopped at a cable, so USB4 and Thunderbolt stay off until the next one\n"); return; }
        void *room = IOMallocZero(sizeof(Keeper));
        if (!room) return;
        auto *keeper = new (room) Keeper(trial->plugged_);
        served.asked = &board->shared->disk;
        keeper->begin();
        for (;; IOSleep(50)) {
            const int i = served.closing ? -1 : keeper->due(board->now());
            unsigned none = 0;
            if (i < 0 || !__atomic_compare_exchange_n(&working, &none, 1u, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) continue;
            IOSleep(5);                             // the rest of what the message says
            __atomic_store_n(&saidBytes, 0u, __ATOMIC_RELEASE);
            scribe = current_thread();
            board->number = unsigned(i);
            board->step = 0;
            const auto how = serveCable(unsigned(i));
            board->trail.good();
            const bool back = keeper->ended(unsigned(i), how, board->now());
            board->say("usb4 end: %s%s\n", how == Keeper::Served ? "good" : how == Keeper::Nothing ? "no disk behind it" : "not good", back ? ", and is left alone until it is pulled" : "");
            scribe = nullptr;
            __atomic_store_n(&working, 0u, __ATOMIC_RELEASE);
        }
    }
    // For as long as the system runs. A display that does not come up is left alone until its plug says something new, or after a while, three times.
    void display()
    {
        for (unsigned i = 0; !(__atomic_load_n(&following, __ATOMIC_ACQUIRE) && !__atomic_load_n(&working, __ATOMIC_ACQUIRE) && trial && trial->talking); ++i) { if (i == 6000) return; IOSleep(100); }
        if (!board->screens.may()) { board->say("screen: the last start stopped at a display, so they stay dark until the next one\n"); return; }
        // Who tells of them. Without the cable's thread nobody has asked for that yet.
        __atomic_store_n(&trial->plugged_.wantsPan, 1u, __ATOMIC_RELEASE);
        board->screener = current_thread();
        auto &share = board->shared->screen;
        unsigned failed[surface_usb4::ports]{}, said[surface_usb4::ports]{};
        uint64_t came[surface_usb4::ports]{};
        for (;; IOSleep(200)) for (unsigned i = 0; i < surface_usb4::ports; ++i) {
            const uint32_t events = trial->plugged_.plug[i].events;
            if (!trial->plugged_.shows(i)) { failed[i] = 0; came[i] = 0; continue; }
            // A dock says that a display is there, and some tenths of a second later, with bit 7, that it has looked at it. Asked before that, one offered
            // half of its rate, and stayed with it until the next plug: 1080p where 4K had been [measured, 27.3-0.10.37]. Some never say the second.
            if (!came[i]) came[i] = board->now();
            if (!(trial->plugged_.plug[i].flags >> 7) && board->now() - came[i] < 2500000) continue;
            if (events != said[i]) { said[i] = events; if (failed[i] == 3) failed[i] = 2; }
            if (!__atomic_load_n(&showing, __ATOMIC_ACQUIRE)) failed[i] = 0;    // and root's word to show it begins anew
            if (!__atomic_load_n(&showing, __ATOMIC_ACQUIRE) || failed[i] == 3 || !share.there()) continue;
            board->screenPort = i;
            board->screenStep = 0;
            bool well = false;
            const int rc = trial->desktop(i, share, [&](uint64_t us) {
                if (!well && us > 10000000) { board->screens.good(); well = true; }
                return __atomic_load_n(&showing, __ATOMIC_ACQUIRE) != 0;
            });
            board->screens.good();
            failed[i] = rc < 0 ? failed[i] + 1 : 0;
            if (!rc) came[i] = 0;                               // it was pulled: what is there now may be new
            board->say("screen port=%u end=%d%s\n", i, rc, failed[i] == 3 ? ", and is left alone until its plug says something new" : "");
            if (rc < 0) IOSleep(3000);
        }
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
            // Before the PHY is turned: a controller that rests has to come back first.
            if (board->shared) {
                __atomic_store_n(&board->shared->plugs, goes ? trial->sockets() : 0u, __ATOMIC_RELEASE);
                __atomic_store_n(&board->shared->plugsAt, surface6::uptimeMs(), __ATOMIC_RELEASE);
            }
            if (goes) trial->follow();
            // Nothing announces itself here. A device tries its fast side for some tenths of a second after it was plugged in, and then falls back.
            IOSleep(goes && trial->plugged_.busy() ? 2 : 50);
        }
    }
};
OSDefineMetaClassAndStructors(SurfaceUSB4, IOService)
OSDefineMetaClassAndStructors(SurfaceCableDisk, IOBlockStorageDevice)

extern "C" {
kern_return_t surface_usb4_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
kern_return_t surface_usb4_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
}
