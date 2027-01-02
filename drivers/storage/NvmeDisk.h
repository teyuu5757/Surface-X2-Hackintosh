// SPDX-License-Identifier: MIT
// The disk inside the machine: how it is started and divided, and its sectors. ALLOWED is the whole list of commands that can reach the
// disk, and every command passes it in one place, SEND. None of them sets anything. One writes and one says which sectors are free, and SEND lets
// both through only for sectors of our own three partitions, which OWNED has found in the disk's table. Without them the disk is only read.
//
// After Guoguang's X1ENVMeProbe.cpp (eaa3489, MIT, third_party/snapdragon-hackintosh/stage1-kc/native-nvme): the order of the start, the
// queues of 16 entries, answers polled for. That is for a Yoga, where the disk is on segment 6 and nothing stands between it and the
// memory. Different here:
//   - the disk is on segment 5 (the Surface's DSDT: device NVME below PCI5), and the loader has asked the firmware (DiskBoot.h);
//   - the port's power and clocks are looked at first (GCC, Linux's gcc-glymur.c), because a register without them resets the machine;
//   - the disk gets a table of its own for what it may reach in the memory (NvmeStream.h). Without it, in 27.3-0.1.3, its first access
//     reset the machine;
//   - every action of the start has a note on the volume before it, and answers are waited for in the memory, not at the disk's registers.
// Since 27.3-0.1.5 the disk stays on and READ brings its sectors, up to 27.3-0.2.4 always into the same 128 KiB, as upstream's
// X1ENVMeBlock.cpp does it. At
// the end, or when it does not answer, the disk is told that it will be switched off, and may not reach the memory any more.
// 27.3-0.1.6: WRITE and FLUSH, with a list of partitions as X1ENVMeBlock.cpp has it. There the partitions of Apple's types within a range of
// sectors that is compiled in; here one of each of three types, of which one is this project's own, and no other partition over them.
// 27.3-0.2.5: several commands at once, 15 at first. Until then there was one at a time, and the disk, which can do several times more, gave 1 GB/s
// however many asked. The memory for the disk has a lane of 128 KiB for each command that is under way; it is 2 MiB instead of 256 KiB, and
// everything else about it is as it was: one piece, one table in the SMMU, and nothing beside it can be reached.
// 27.3-0.2.7: the same 2 MiB, divided into 12 lanes of 128 KiB and 30 of 16 KiB, for requests in order do not get faster with more than eight
// commands, and small ones do.
// 27.3-0.8.1: FREE (Dataset Management, "TRIM"): what the file system has given back, so that the disk need not keep it.
// 27.3-0.9.49: VISIT, for a disk at the other end of a Thunderbolt cable (drivers/usb4). It is somebody's whole disk, with any table or none, and is
// written only if the caller says so. GONE, when its cable was pulled. Disks of more than 2 TiB, and those that take less than 128 KiB at once.
// 27.3-0.10.15: LEND. This disk has no memory of its own. What it needs to know of where things are it reads from its flash, unless the machine lends it some
// memory (Host Memory Buffer); Windows does, and upstream does for disks behind a cable (X1EUsb4NvmeBlock.h, setHmb). It gets what it wishes for, once, and
// keeps it until the machine restarts.
// 27.3-1.0.12: ASKHEALTH and HEALTHCAME, for the disk's own account of its state. It is the one command that nobody waits for: it goes only when nothing is under way,
// requests go on beside it on their own queue, and its answer is looked for whenever the driver's thread comes by.
// Written from the NVMe Base Specification, UEFI's description of the GPT, Arm IHI 0070 (SMMUv3) and glymur.dtsi.
#pragma once
#include <stdint.h>
#include "../../platform/handoff/WifiRam.h"
#include "DiskHealth.h"
#include "DiskRequest.h"
#include "NvmeArea.h"
#include "NvmeStream.h"

namespace surface6 {
struct NvmeMap {
    static constexpr unsigned segment = 5, rid = 0x100;
    static constexpr unsigned who = 0x50000 | rid;     // the number the SMMU has for the disk (glymur.dtsi: iommu-map of pcie5)
    static constexpr uint64_t ecam = 0x7a0000000ULL;
    static constexpr bool fenced = true;               // there is an SMMU between the disk and the memory
    static constexpr struct { uint64_t at; unsigned size; bool write; } area[unsigned(DiskArea::Count)] = {
        {0x001c3000, 4096, false},          // GCC, the port's own page
        {0x001ba000, 4096, false},          // GCC, the clocks of its configuration space
        {0x00162000, 4096, false},          // GCC, the votes
        {0x01b40000, 4096, false},          // PARF
        {ecam, 4096, true},                 // the port's configuration space
        {ecam + 0x100000, 4096, true},      // the disk's
        {0, 8192, true},                    // the disk's registers and the bells of two pairs of queues
        {0x15480000, 4096, true},           // SMMU, page 0; written only to say that there are commands (0x98)
        {0x15490000, 4096, false},          // SMMU, page 1
    };
    // The segment's memory: 64 MiB below 4 GiB as in the DSDT, or what its high window has beside the configuration space.
    static uint64_t bar(unsigned lo, unsigned hi)
    {
        if ((lo & 7) != 4 || (lo & 0x3ff0)) return 0;
        lo &= ~15u;
        const bool low = !hi && lo >= 0x7a000000 && lo < 0x7e000000, high = hi == 7 && lo >= 0xb0000000 && lo < 0xe0000000;
        return low || high ? uint64_t(hi) << 32 | lo : 0;
    }
};

// IO: open(area[, address]), get(area, at), get64(area, at), set(area, at, value), set16, table(pa, bytes, slot) of the firmware's tables or
// null, buffer (memory for the disk: its address BUFFERAT, size BYTES), sync(offset, n) before the disk reads and before the processor
// does, step(n) into the trail, turn() to have the SMMU's queue to itself and given(ok) when it is done with it, pause(us), now() in
// microseconds; BIG and SMALL, how many lanes of each kind the buffer is for; and what NvmeStream.h asks for.
// MAP: where things are. tests/storage/nvme_qemu.cpp has the one of an emulated machine.
template<class IO, class Map = NvmeMap> struct NvmeDisk {
    enum Why : unsigned {
        Fine, Nothing, Elsewhere, Trail, Mapping, Asleep, Port, Unlinked, Another, Sleeping, Address, Features, Pending, Turn, Table, NoMemory,
        Stuck, Failed, Silent, Mixed, Refused, Sectors, NoTable, BadTable, Reasons
    };
    enum Command : unsigned { CreateSubmission = 1, GetLogPage = 2, CreateCompletion = 5, Identify = 6, SetFeatures = 9, GetFeatures = 10 };
    static constexpr unsigned restByItself = 0x0c, lentMemory = 0x0d;       // the two features that are ever set
    static constexpr unsigned whichState = 0x02;                            // and the one that is ever asked for (power management)
    enum Data : unsigned { Flush = 0, Write = 1, Read = 2, Free = 9 };
    enum Own : unsigned { Ours, NoneOfOurs, Incomplete, Overlaps, Shape };
    // By queue: 0 is the administrator's, 1 for data. The same number is another command on the other queue.
    static constexpr bool allowed(unsigned queue, unsigned command, bool writes)
    {
        return queue ? command == Read || (writes && (command == Write || command == Flush || command == Free))
                     : command == CreateSubmission || command == GetLogPage || command == CreateCompletion || command == Identify || command == SetFeatures || command == GetFeatures;
    }
    static constexpr unsigned page = 4096, entries = 64;        // of each queue: a page of commands, and more than there are lanes
    // Pages 0-3 queues, 4 answers, 5 for each lane the list of its pages but the first, and behind them the lanes, the big ones first.
    static constexpr unsigned listAt = 5 * page, dataAt = 6 * page, dataBytes = 32 * page, smallBytes = 4 * page;
    static constexpr unsigned bigList = 256, smallList = 32;    // bytes for 31 addresses, and for three
    static constexpr unsigned lanes = 42;                       // the most of both kinds
    static constexpr unsigned bytesFor(unsigned big, unsigned small) { return dataAt + big * dataBytes + small * smallBytes; }
    static constexpr bool fits(unsigned big, unsigned small) { return big && big + small <= lanes && big * bigList + small * smallList <= page; }
    static constexpr unsigned bytes = bytesFor(12, 30);
    static_assert(fits(12, 30) && bytes <= 512 * page && lanes < entries, "one table of the last level, and a queue that is never full");
    static constexpr unsigned lentListAt = listAt + page - 64, mostLent = 32768;        // behind the lanes' lists; pages, 128 MiB as with Linux
    static_assert(12 * bigList + 30 * smallList <= page - 64, "room for one more line");
    // Where the answer to ASKHEALTH goes, and nothing else ever: behind the administrator's 64 answers of 16 bytes, in a part of their page that nobody uses. So one
    // that comes after everybody has given it up overwrites nothing.
    static constexpr unsigned healthAt = page + 2048;
    static_assert(healthAt >= page + entries * 16 && healthAt + DiskHealth::bytes <= 2 * page);
    static constexpr unsigned most = 128, kept = 16;
    // What goes with FREE: up to 256 places, 16 bytes each: attributes (none), how many sectors, the first one.
    static constexpr unsigned ranges = page / 16, deallocate = 4;
    static void range(uint8_t *list, unsigned i, uint64_t first, uint64_t n)
    {
        const uint32_t w[4] = {0, uint32_t(n), uint32_t(first), uint32_t(first >> 32)};
        __builtin_memcpy(list + 16 * i, w, 16);
    }
    // Microseconds for an answer. A disk may tidy up for long before it takes more data; Linux gives it as much.
    static constexpr unsigned waits[2] = {2000000, 30000000};
    struct Part { unsigned type; uint64_t first, sectors; };

    IO &io;
    explicit NvmeDisk(IO &board) : io(board) {}
    unsigned why = Fine, place = 0;             // place: the last step that was begun
    unsigned gdsc = 0, sequencer = 0, clocks = 0, votes = 0, route = 0, link = 0, port = 0, portCommand = 0, diskCommand = 0, pm = 4;
    unsigned capLo = 0, capHi = 0, version = 0, status = 0, control = 0;
    unsigned signals = 0, events = 0, refusal = 0, refusalFlags = 0, refusalOurs = 0;
    unsigned result = 0;                        // the first word of the last answer: for an administrator's question, what was asked for
    unsigned answers = 0, answer = 0, slowest = 0, stopped = 0, holds = 0;
    unsigned model[10]{}, firmware[2]{}, sectorBytes = 0, namespaces = 0;
    uint64_t sectors = 0;
    unsigned tableCrc = 0, listCrc = 0, used = 0, count = 0, again = 0;
    DiskOwn own{};                              // stays empty unless OWNEDWHY is Ours
    unsigned ownedWhy = NoneOfOurs;
    bool frees = false;                         // the disk knows FREE
    // Its states of rest as it describes them: microseconds to go there and to come back, and whether it is one in which it takes no commands (it
    // comes back by itself for one). BYITSELF: it can go there alone.
    // MOST, IDLE, ACTIVE: what it takes there, as its maker has written it into it, in tenths of a milliwatt; 0: not said. Nobody here has measured that.
    struct State { unsigned enter, leave; bool rest; unsigned most, idle, active; } state[8]{};
    unsigned states = 0;
    bool byItself = false;
    unsigned wishes = 0, least = 0, piece = 0, lent = 0;       // pages of 4 KiB that it would like to have, needs, and in one piece; and that it was given
    bool borrows = false;                       // it uses them
    Part part[kept]{};

    NvmeStream<IO> stream{io};
    unsigned who = Map::who;                    // the number the SMMU has for the disk
    bool visitor = false, whole = false;        // not the one inside the machine; and then, whether all of it may be written, or nothing
    unsigned atOnce = dataBytes;                // the most that it takes with one command

    unsigned run(const M6Disk &disk)
    {
        why = look(disk);
        if (!why && Map::fenced) why = apart();
        if (!why) why = talk();
        if (why && begun) finish();
        return why;
    }
    // A disk behind a tunnel. The caller has started its port, given the disk its address BAR and shown both of their configuration spaces; ID is what the
    // disk said it is. FENCED: the SMMU has the table for WHO already, from the last time.
    unsigned visit(unsigned who_, unsigned id_, uint64_t bar, bool fenced, bool writes)
    {
        visitor = true;
        whole = writes;
        who = who_;
        stream.top = NvmeStream<IO>::visitorsTag;
        why = meet(id_, bar);
        if (!why && !fenced) why = apart();
        if (!why) why = talk();
        if (why && begun) finish();
        return why;
    }
    // After how long without a command the disk goes to rest by itself, and where (Autonomous Power State Transition, NVMe 2.0, 8.1.17). For each state
    // the next deeper one that is worth it, by the rule of Linux (nvme_configure_apst): one that costs up to 15 ms there and back after 100 ms, one
    // that costs up to 100 ms after two seconds, and none that costs more. Until 27.3-0.9.30 nobody asked for it, and the disk never rested.
    // 27.3-1.1.10: after one second, as Windows has it on the battery (Microsoft's guideline for these disks). Between the page that a film's player reads ahead and the next
    // one there are a few. The time of each state counts from when the disk came into it, so behind the light rest the deep one has 900 ms.
    static constexpr unsigned quick = 15000, quickAfter = 100, slow = 100000, slowAfter = 1000;
    enum Depth : unsigned { Awake, Light, Deep };
    static uint64_t nextRest(const State (&all)[8], unsigned n, unsigned from, unsigned depth = Deep)
    {
        for (unsigned i = from + 1; i < n; ++i) {
            const uint64_t both = uint64_t(all[i].enter) + all[i].leave;
            if (all[i].rest && both <= (depth == Deep ? slow : quick)) return i << 3 | (both <= quick ? quickAfter : all[from].rest ? slowAfter - quickAfter : slowAfter) << 8;
        }
        return 0;
    }
    // Whether the link between the port and the disk may rest while nothing goes over it (ASPM L1, PCI Express 5.4.1). The firmware has set up the deeper
    // kinds of it at both ends (L1 substates) and left this off. The port first, and the other way round on the way back. A read right after others
    // takes as long as before; one after a pause of 20 ms and more half a millisecond longer (measured on the Surface).
    unsigned linkRest(bool on)
    {
        if (!ready()) return failure();
        const unsigned above = capability(A::Port, 16), below = capability(A::Disk, 16);
        if (!above || !below || !(io.get(A::Port, above + 12) >> 11 & 1) || !(io.get(A::Disk, below + 12) >> 11 & 1)) return Refused;
        const auto set = [&](A a, unsigned at) { io.set16(a, at, (io.get(a, at) & 0xfffc) | (on ? 2 : 0)); return (io.get(a, at) & 3) == (on ? 2u : 0u); };
        const bool first = on ? set(A::Port, above + 16) : set(A::Disk, below + 16);
        return first && (on ? set(A::Disk, below + 16) : set(A::Port, above + 16)) ? Fine : Stuck;
    }
    // What the firmware has set at both ends for the deeper kinds of the link's rest (L1 PM Substates, PCI Express 7.8.3, and the disk's own LTR, 7.8.2), to be compared; they have
    // to agree, or the link may not come back. W: the port's abilities and its two words, then the same of the disk, and what the disk says of the longest wait. Reads only.
    void substates(uint32_t (&w)[7])
    {
        for (auto &v : w) v = 0;
        if (!ready()) return;
        for (unsigned end = 0; end < 2; ++end) {
            const A a = end ? A::Disk : A::Port;
            unsigned at = 0x100;
            for (unsigned n = 0; n < 32 && at >= 0x100 && at <= 0xff0 && !(at & 3); ++n) {
                const unsigned h = io.get(a, at);
                if (!h || h == UINT32_MAX) break;
                if ((h & 0xffff) == 0x1e) for (unsigned k = 0; k < 3; ++k) w[3 * end + k] = io.get(a, at + 4 + 4 * k);
                if (end && (h & 0xffff) == 0x18) w[6] = io.get(a, at + 4);
                at = h >> 20;
            }
        }
    }
    // Only when nothing is under way. Not Fine: the disk has refused it (ANSWER), and goes on as before.
    unsigned rest(unsigned depth)
    {
        const bool on = depth != Awake;
        if (!ready()) return failure();
        if (under || looking() || !byItself || !states) return Refused;
        uint8_t *table = at(4 * page);
        for (unsigned i = 0; i < page; ++i) table[i] = 0;
        for (unsigned i = 0; on && i < states; ++i) {
            const uint64_t v = nextRest(state, states, i, depth);
            for (unsigned k = 0; k < 8; ++k) table[8 * i + k] = uint8_t(v >> 8 * k);
        }
        io.sync(4 * page, page);
        return ask(0, SetFeatures, 0, 4 * page, restByItself, on);
    }
    // After how many milliseconds it goes to a light rest, and to a deep one; 0: never.
    void after(unsigned depth, unsigned &light, unsigned &deep) const
    {
        light = deep = 0;
        for (unsigned i = 0, hop = 0, sum = 0; depth && hop < states; ++hop) {
            const uint64_t v = nextRest(state, states, i, depth);
            if (!v) break;
            const unsigned ms = unsigned(v >> 8);
            i = unsigned(v >> 3) & 31;
            sum += ms;
            (ms == quickAfter ? light : deep) = sum;
        }
    }
    // In which state the disk is, by its own word. An administrator's command does not wake it (NVMe 2.0, 8.1.17: only work for a data queue does).
    unsigned askState(unsigned &now)
    {
        if (!ready()) return failure();
        if (under || looking() || !states) return Refused;
        const unsigned rc = ask(0, GetFeatures, 0, 4 * page, whichState);
        if (!rc) now = result & 31;
        else if (rc == Silent) { overdue = true; overdueNumber = asked; }
        return rc;
    }
    // Once, when nothing is under way. IO.lend(bytes): the address of so much memory in one piece at a multiple of 2 MiB and within one GiB, that nobody
    // else has nor will have, out of the processor's cache; or 0. Not Fine: it goes on without, as before.
    unsigned lend()
    {
        if (!ready()) return failure();
        if (under || looking() || lent || visitor) return Refused;
        if (!wishes || least > mostLent) return Nothing;
        constexpr unsigned step = NvmeStream<IO>::block / page;
        unsigned n = wishes < mostLent ? wishes : mostLent;
        uint64_t from = 0;
        for (n = (n + step - 1) / step * step; n && n >= least && n >= piece; n = n / 2 / step * step) if ((from = io.lend(n * page))) break;
        if (!from) return NoMemory;
        if (Map::fenced && !stream.lend(from, uint64_t(n) * page)) return Table;
        lent = n < wishes ? n : wishes;
        // One line: where it begins, and how many pages. It stays as it is as long as the disk has the memory.
        const uint32_t w[4] = {uint32_t(from), uint32_t(from >> 32), lent, 0};
        __builtin_memcpy(at(lentListAt), w, 16);
        io.sync(lentListAt, 16);
        return borrow(true);
    }
    // Whether it uses what it was lent.
    unsigned borrow(bool on)
    {
        if (!ready()) return failure();
        if (under || looking() || !lent) return Refused;
        const unsigned rc = ask(0, SetFeatures, 0, 4 * page, lentMemory, on, on ? lent : 0);
        if (!rc) borrows = on;
        return rc;
    }
    // The disk's account of its state. True: asked. Only when nothing is under way, and never again once it has said no, or nothing, or nonsense (HEALTHWHY).
    bool askHealth()
    {
        if (!ready() || visitor || under || healthState != Rests) return false;
        for (unsigned i = 0; i < DiskHealth::bytes; ++i) at(healthAt)[i] = 0;
        io.sync(healthAt, DiskHealth::bytes);
        if (const unsigned rc = send(0, GetLogPage, DiskHealth::everywhere, healthAt, DiskHealth::ask, 0, 0, 1, healthNumber)) return unhealthy(rc);
        healthSince = io.now();
        healthState = Asked;
        return true;
    }
    // Whether the answer has come, and is in HEALTH now. Does not wait. Whatever becomes of it, the disk goes on as before, and so do its errors.
    bool healthCame()
    {
        if (healthState != Asked || !ready()) return false;
        const unsigned others = answer;
        unsigned number = 0;
        const bool came = answered(0, number);
        const unsigned said = answer;
        answer = others;
        if (!came) return io.now() - healthSince > waits[0] ? unhealthy(Silent) : false;
        if (overdue && number == overdueNumber && number != healthNumber) { overdue = false; return false; }
        if (number != healthNumber) return unhealthy(Mixed);
        if (said) return unhealthy(Failed);
        io.sync(healthAt, DiskHealth::bytes);
        if (!health.read(at(healthAt))) return unhealthy(BadTable);
        healthState = Rests;
        return true;
    }
    bool looking() const { return healthState == Asked; }       // the administrator's queue is taken until then
    bool blind() const { return healthState == Over; }
    DiskHealth health{};
    unsigned healthWhy = Fine;
    unsigned under = 0;                         // commands under way
    unsigned laneCount() const { return io.big + io.small; }       // lanes there are
    unsigned dataOf(unsigned i) const { return dataAt + (i < io.big ? i * dataBytes : io.big * dataBytes + (i - io.big) * smallBytes); }
    unsigned roomOf(unsigned i) const { const unsigned room = i < io.big ? dataBytes : smallBytes; return room < atOnce ? room : atOnce; }
    unsigned listOf(unsigned i) const { return listAt + (i < io.big ? i * bigList : io.big * bigList + (i - io.big) * smallList); }
    unsigned extent() const { return bytesFor(io.big, io.small); }
    // Gives the disk one command: N sectors from LBA on, to or from DATAOF(I) in the buffer, Flush for all that was written and answered
    // before, or Free for the N places whose list is in DATAOF(I). All calls come from one thread. THROUGH: written to the medium, not only to the disk's own memory. Lane I is taken until NEXT has
    // given it back, unless this returns why the command was not sent.
    unsigned begin(unsigned i, unsigned what, uint64_t lba = 0, unsigned n = 0, bool through = false)
    {
        if (!ready()) return failure();
        if (i >= laneCount() || lane[i].busy || (what != Read && what != Write && what != Flush && what != Free)) return Refused;
        if (what == Flush) n = 0;
        else if (what == Free) { if (!frees) return Refused; if (!n || n > ranges) return Address; io.sync(dataOf(i), n * 16); }
        else if (!n || n > roomOf(i) / sectorBytes || lba >= sectors || n > sectors - lba) return Address;
        if (what == Write) io.sync(dataOf(i), n * sectorBytes);
        auto &l = lane[i];
        l = {};
        l.what = what;
        l.lba = lba;
        l.sectors = n;
        l.through = through && what == Write;
        if (const unsigned rc = give(i)) return rc;
        l.busy = true;
        ++under;
        return Fine;
    }
    // One that has ended: its lane and how. Not in the order in which they were begun. False: none at this moment. What was read is in the
    // lane. An error that the disk does not call final (the bit DNR of its answer) is worth another try. A disk that does not answer once is
    // left alone for the rest of the start, and all that was under way ends with that.
    bool next(unsigned &i, unsigned &rc)
    {
        for (;;) {
            if (!under) return false;
            if (!ready()) {
                for (i = 0; !lane[i].busy; ++i) {}
                rc = failure();
                return free(i);
            }
            unsigned number = 0;
            const bool came = answered(1, number);
            const uint64_t now = io.now();
            if (!came) return late(now) ? next(i, rc) : false;
            for (i = 0; i < laneCount() && !(lane[i].busy && !lane[i].rests && lane[i].number == number); ++i) {}
            if (i == laneCount()) { lost(Mixed); continue; }
            auto &l = lane[i];
            if (now - l.since > slowest) slowest = unsigned(now - l.since);
            if (answer && !(answer >> 14 & 1) && l.tries < 3) {
                ++again;
                ++l.tries;
                l.rests = true;
                l.since = now;
                continue;
            }
            rc = answer ? Failed : Fine;
            if (!rc && l.what == Read) io.sync(dataOf(i), l.sectors * sectorBytes);
            return free(i);
        }
    }
    // One command alone, in the first lane, and its end. Not while others are under way.
    unsigned read(uint64_t lba, unsigned n) { return alone(Read, lba, n, false); }
    unsigned write(uint64_t lba, unsigned n, bool through = false) { return alone(Write, lba, n, through); }
    unsigned flush() { return alone(Flush, 0, 0, false); }
    // Only when nothing is under way.
    void close() { if (begun) finish(); }
    // The way to it is cut. What is under way ends as failed (NEXT), and nobody waits for it.
    void gone() { if (!why) lost(Stuck); }
    // N sectors from the first lane's memory to LBA, when the kernel has crashed (LastWords.h): the driver's thread stands wherever it was, and nobody sleeps
    // or wakes any more. What was under way comes to its end first, for it may still write into that memory; its answers are nobody's business now.
    // PATIENCE_: microseconds for everything. SETTLE has to come before the memory is filled.
    bool settle(unsigned patience_)
    {
        const uint64_t from = io.now();
        for (unsigned number = 0; alive && queue[1].open;) { if (io.now() - from > patience_) return false; if (!answered(1, number)) io.spin(); }
        return alive;
    }
    bool last(uint64_t lba, unsigned n, unsigned patience_)
    {
        if (!alive || !n || n * sectorBytes > dataBytes || !own.holds(lba, n) || !settle(patience_)) return false;
        const uint64_t from = io.now();
        unsigned number = 0, mine = 0;
        io.sync(dataOf(0), n * sectorBytes);
        if (send(1, Write, 1, dataOf(0), unsigned(lba), unsigned(lba >> 32), (n - 1) | 1u << 30, (n * sectorBytes + page - 1) / page, mine)) return false;
        while (!answered(1, number) || number != mine) { if (io.now() - from > patience_) return false; io.spin(); }
        return !answer;
    }

private:
    using A = DiskArea;
    // OPEN: sent and not answered yet.
    struct Queue { unsigned submit, complete, tail = 0, head = 0, phase = 1, open = 0; } queue[2]{{0, page}, {2 * page, 3 * page}};
    // RESTS: the disk has refused it for now, and it is sent again a little later. SINCE: when it was sent, or refused.
    struct Lane { bool busy, rests, through; uint8_t tries; unsigned number, what, sectors; uint64_t lba, since; } lane[lanes]{};
    enum : unsigned { Rests, Asked, Over } healthState = Rests;
    unsigned healthNumber = 0, overdueNumber = 0, asked = 0;
    bool overdue = false;              // an answer that nobody waits for any more may still come
    uint64_t healthSince = 0;
    bool unhealthy(unsigned rc) { healthState = Over; healthWhy = rc; return false; }
    bool begun = false, alive = false;
    bool ready() const { return !why && alive; }
    unsigned failure() const { return why ? why : unsigned(Stuck); }
    unsigned give(unsigned i)
    {
        auto &l = lane[i];
        const bool bare = l.what == Flush;
        l.since = io.now();
        if (l.what == Free) return send(1, Free, 1, dataOf(i), l.sectors - 1, deallocate, 0, 1, l.number);
        return send(1, l.what, 1, dataOf(i), unsigned(l.lba), unsigned(l.lba >> 32), bare ? 0 : (l.sectors - 1) | (l.through ? 1u << 30 : 0),
                    bare ? 1 : (l.sectors * sectorBytes + page - 1) / page, l.number);
    }
    bool free(unsigned i) { lane[i].busy = false; --under; return true; }
    void lost(unsigned reason) { why = reason; finish(); }
    // Nothing has come: one that rested long enough is sent again. True: the disk is given up.
    bool late(uint64_t now)
    {
        for (unsigned i = 0; i < laneCount(); ++i) {
            auto &l = lane[i];
            if (!l.busy) continue;
            if (l.rests) {
                if (now - l.since < 10000) continue;
                l.rests = false;
                if (give(i)) { lost(Stuck); return true; }      // cannot be: it was sent before
            } else if (now - l.since > waits[1]) {
                status = io.get(A::Registers, 0x1c);
                lost(status == UINT32_MAX || status & 2 ? Stuck : Silent);
                return true;
            }
        }
        return false;
    }
    unsigned alone(unsigned what, uint64_t lba, unsigned n, bool through)
    {
        if (under) return Refused;
        if (const unsigned rc = begin(0, what, lba, n, through)) return rc;
        const uint64_t begun_ = io.now();
        for (unsigned i = 0, rc = 0;;) {
            if (next(i, rc)) return rc;
            io.pause(io.now() - begun_ < 2000 ? 20 : 1000);
        }
    }
    unsigned id = 1, stride = 4, patience = 0, express = 0, eventLog = 0, eventsBefore = 0;
    uint64_t eventRing = 0;

    unsigned capability(A a, unsigned type)
    {
        if (!(io.get(a, 4) & 1u << 20)) return 0;
        unsigned at = io.get(a, 0x34) & 255;
        for (unsigned n = 0; n < 48 && at >= 0x40 && at <= 0xec && !(at & 3); ++n) {
            const unsigned h = io.get(a, at);
            if ((h & 255) == type) return at;
            at = h >> 8 & 255;
        }
        return 0;
    }
    // As Radio.h has it for the port of the Wi-Fi card, with this port's registers.
    bool awake()
    {
        gdsc = io.get(A::Clocks, 0x004);
        sequencer = io.get(A::Clocks, 0x008);
        return gdsc != UINT32_MAX && gdsc >> 31 && sequencer != UINT32_MAX && (sequencer & 0x18000) == 0x10000;
    }

    // Nothing is written up to here but the step.
    unsigned look(const M6Disk &disk)
    {
        if (!disk.found) return Nothing;
        const uint64_t bar = Map::bar(disk.barLo, disk.barHi);
        if (disk.segment != Map::segment || disk.rid != Map::rid || disk.klass != 0x010802) return Elsewhere;
        if (!bar) return Address;
        if (!io.open(A::Clocks) || !io.open(A::Bus) || !io.open(A::Votes)) return Mapping;
        votes = io.get(A::Votes, 0x030);
        const bool on = awake();
        // Slave, slave of the configuration, master, auxiliary, configuration; last the pipe, which may rest with the link. The first,
        // the third and the fifth can switch themselves off while idle (bit 1), and are on then if they have a vote.
        static constexpr struct { A a; unsigned at, vote; } clock[6] = {
            {A::Clocks, 0x024, 2}, {A::Clocks, 0x01c, 0}, {A::Clocks, 0x038, 3}, {A::Clocks, 0x04c, 0}, {A::Bus, 0x4f8, 4}, {A::Clocks, 0x05c, 0}};
        for (unsigned i = 0; i < 6; ++i) {
            const unsigned v = io.get(clock[i].a, clock[i].at);
            if (!(v >> 31) || (clock[i].vote && v != UINT32_MAX && v & 2 && votes >> clock[i].vote & 1)) clocks |= 1u << i;
        }
        if (!on || (clocks & 31) != 31) return Asleep;
        if (!io.step(place = 1)) return Trail;
        if (!io.open(A::Parf)) return Mapping;
        const auto pair = [this](unsigned off) { return io.get(A::Parf, off) | uint64_t(io.get(A::Parf, off + 4)) << 32; };
        route = (pair(0x350) == Map::ecam) | (pair(0x380) == Map::ecam) << 1 | (io.get(A::Parf, 0x1b0) >> 8 & 1) << 2;
        if (route != 7) return Port;
        if (!io.open(A::Port)) return Mapping;
        port = io.get(A::Port, 0);
        portCommand = io.get(A::Port, 4) & 0xffff;
        const unsigned above = capability(A::Port, 16);
        if ((port & 0xffff) != 0x17cb || (io.get(A::Port, 12) >> 16 & 127) != 1 || (io.get(A::Port, 0x18) & 0xffffff) != 0x10100 ||
            !above) return Port;
        link = io.get(A::Port, above + 16) >> 16;
        if ((link & 0x2800) != 0x2000 || !(link & 0x3f0) || !(link & 15)) return Unlinked;
        if (!io.open(A::Disk)) return Mapping;
        if (const unsigned rc = itself(disk.id)) return rc;
        // Inside what the port passes on, too: a window of the first kind (at 0x20) or the second (0x24, 0x28, 0x2c).
        const unsigned w = io.get(A::Port, 0x20), p = io.get(A::Port, 0x24);
        const uint64_t up = uint64_t(io.get(A::Port, 0x28)) << 32, top = uint64_t(io.get(A::Port, 0x2c)) << 32, end = bar + 16383;
        const bool first = bar >= uint64_t(w & 0xfff0) << 16 && end <= ((w & 0xfff00000u) | 0xfffff),
                   second = bar >= (up | uint64_t(p & 0xfff0) << 16) && end <= (top | (p & 0xfff00000u) | 0xfffff);
        if (Map::bar(io.get(A::Disk, 0x10), io.get(A::Disk, 0x14)) != bar || !(first || second)) return Address;
        return registers(bar);
    }
    unsigned meet(unsigned id_, uint64_t bar)
    {
        if (!io.step(place = 1)) return Trail;
        if (!io.open(A::Port)) return Mapping;
        port = io.get(A::Port, 0);
        portCommand = io.get(A::Port, 4) & 0xffff;
        if ((port & 0xffff) != 0x17cb || (io.get(A::Port, 12) >> 16 & 127) != 1) return Port;
        if (!io.open(A::Disk)) return Mapping;
        if (const unsigned rc = itself(id_)) return rc;
        if (!bar || (io.get(A::Disk, 0x10) & 7) != 4 || (io.get(A::Disk, 0x10) & ~15u) != unsigned(bar) || io.get(A::Disk, 0x14) != unsigned(bar >> 32)) return Address;
        return registers(bar);
    }
    // The same disk as was found, awake.
    unsigned itself(unsigned id_)
    {
        if (io.get(A::Disk, 0) != id_ || io.get(A::Disk, 8) >> 8 != 0x010802) return Another;
        diskCommand = io.get(A::Disk, 4) & 0xffff;
        const unsigned power = capability(A::Disk, 1);
        if (power) pm = io.get(A::Disk, power + 4) & 3;
        if (pm) return Sleeping;
        express = capability(A::Disk, 16);
        return express ? Fine : Another;
    }
    void command(A a, unsigned value) { io.set16(a, 4, value); }
    unsigned registers(uint64_t bar)
    {
        if (!io.step(place = 2)) return Trail;
        // The disk may not reach the memory from here on, until its own queues are set.
        begun = true;
        command(A::Port, portCommand | 2);
        command(A::Disk, (diskCommand & ~4u) | 2 | 1u << 10);
        // Answers are polled for: an interrupt would be one more access to the memory.
        const unsigned plain = capability(A::Disk, 5), many = capability(A::Disk, 17);
        signals = (plain ? io.get(A::Disk, plain) >> 16 & 1 : 0) | (many ? io.get(A::Disk, many) >> 31 << 1 : 0);
        if (signals & 1) io.set16(A::Disk, plain + 2, (io.get(A::Disk, plain) >> 16) & ~1u);
        if (signals & 2) io.set16(A::Disk, many + 2, (io.get(A::Disk, many) >> 16) & 0x7fff);
        if (!(io.get(A::Port, 4) & 2) || (io.get(A::Disk, 4) & 6) != 2 || !io.open(A::Registers, bar)) return Mapping;
        capLo = io.get(A::Registers, 0);
        capHi = io.get(A::Registers, 4);
        version = io.get(A::Registers, 8);
        control = io.get(A::Registers, 0x14);
        status = io.get(A::Registers, 0x1c);
        if (version == UINT32_MAX || status == UINT32_MAX || !version) return Failed;
        stride = 4u << (capHi & 15);
        patience = (capLo >> 24) * 500000u;
        if (patience < 500000u) patience = 500000u;
        if (patience > 20000000u) patience = 20000000u;
        // Pages of 4 KiB, the commands of a disk, and bells within what is mapped.
        if ((capLo & 0xffff) + 1 < entries || (capHi >> 16 & 15) || !(capHi >> 5 & 1) || 3 * stride + 4 > 4096) return Features;
        return Fine;
    }

    // The disk's own table, while the disk is kept away from the memory.
    unsigned apart()
    {
        if (!io.buffer || !io.bufferAt || io.bufferAt % page || !fits(io.big, io.small)) return NoMemory;
        for (unsigned i = 0; io.get(A::Disk, express + 8) & 1u << 21; ++i) {
            if (i == 100) return Pending;
            io.pause(1000);
        }
        if (!io.open(A::Smmu) || !io.open(A::Events)) return Mapping;
        if (!io.step(place = 3)) return Trail;
        if (!io.turn()) return Turn;
        const unsigned rc = stream.set(who, extent() / page);
        io.given(!rc);
        if (rc) return Table;
        const uint64_t ring = io.get64(A::Smmu, 0xa0);
        eventRing = ring & 0x000fffffffffffe0ULL;
        eventLog = unsigned(ring & 31);
        eventsBefore = io.get(A::Events, 0xa8);
        return Fine;
    }
    // Refusals since APART, of this disk alone. Nothing is taken out of the SMMU's list.
    void refusals()
    {
        if (!eventLog || eventLog > 12) return;         // the reader did not come as far as APART's end
        const unsigned now = io.get(A::Events, 0xa8);
        if (now == UINT32_MAX || eventsBefore == UINT32_MAX) return;
        const unsigned mask = (2u << eventLog) - 1, n = (now - eventsBefore) & mask, size = 1u << eventLog;
        for (unsigned i = 0; i < n && i < 32 && i < size; ++i) {
            const uint64_t at = eventRing + ((eventsBefore + i) & (size - 1)) * 32ULL;
            const volatile uint64_t *e = io.table(at / page * page, page, 0);
            if (!e) return;
            e += at % page / 8;
            if (e[0] >> 32 != who) continue;
            if (!events++) {
                const uint64_t flags = e[1], where = e[2];
                refusal = unsigned(e[0] & 255);
                refusalFlags = unsigned(flags >> 31 & 1) | unsigned(flags >> 35 & 1) << 1 | unsigned(flags >> 39 & 1) << 2;
                refusalOurs = where >= io.bufferAt && where < io.bufferAt + extent();
            }
        }
    }

    bool settled(bool on)
    {
        const uint64_t begin = io.now();
        for (;;) {
            status = io.get(A::Registers, 0x1c);
            if (status == UINT32_MAX || (on && status & 2)) return false;
            if ((status & 1) == on) return true;
            if (io.now() - begin > patience) return false;
            io.pause(1000);
        }
    }
    uint8_t *at(unsigned offset) { return static_cast<uint8_t *>(io.buffer) + offset; }
    static unsigned word(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | unsigned(p[3]) << 24; }
    static uint64_t two(const uint8_t *p) { return word(p) | uint64_t(word(p + 4)) << 32; }

    // The one way to the disk. TO: where in the buffer its answer goes, and in how many pages, or which queue is meant. NUMBER: by which the
    // answer is known.
    unsigned send(unsigned q, unsigned what, unsigned space, unsigned to, unsigned a, unsigned b, unsigned c, unsigned n, unsigned &number)
    {
        // Of all that Get Log Page can bring, this page alone, and to its own place.
        const bool looks = !q && what == GetLogPage;
        if (looks && (space != DiskHealth::everywhere || to != healthAt || a != DiskHealth::ask || b || c || n != 1)) return Refused;
        if (!allowed(q, what, own.count && (!visitor || whole)) || to >= extent() || (to % page && !looks) || !n) return Refused;
        const bool lends = !q && what == SetFeatures && a == lentMemory && lent;
        if (!q && what == SetFeatures && ((a != restByItself && !lends) || b > 1 || c != (lends && b ? lent : 0) || n != 1)) return Refused;
        const bool asks = !q && what == GetFeatures;
        if (asks && (a != whichState || b || c || n != 1)) return Refused;
        // Several pages are one lane, from its first page on, and no more than it has.
        unsigned mine = 0;
        while (n > 1 && mine < laneCount() && dataOf(mine) != to) ++mine;
        if (n > 1 && (mine == laneCount() || n > roomOf(mine) / page)) return Refused;
        // No more than the pages that go with it; and the last word about where is written: the sectors as they stand in the command.
        if (q && what != Flush && ((c & 0xffff) + 1) * sectorBytes > n * page) return Refused;
        if (q && what == Write && !own.holds(uint64_t(b) << 32 | a, (c & 0xffff) + 1)) return Refused;
        // Of each place on the list, as the disk will read it.
        if (q && what == Free) {
            if (a >= ranges || b != deallocate || c) return Refused;
            for (unsigned i = 0; i <= a; ++i) if (const uint8_t *r = at(to + 16 * i); word(r) || !own.holds(two(r + 8), word(r + 4))) return Refused;
        }
        Queue &line = queue[q];
        if (line.open >= entries - 1) return Refused;       // one more would look like none at all
        const uint64_t where = io.bufferAt + to;
        number = id++ & 0xffff;
        // The second page, or the list of all but the first.
        const uint64_t more = n < 2 ? 0 : n == 2 ? where + page : io.bufferAt + listOf(mine);
        const bool bare = lends || asks || (q && what == Flush);        // it has no data
        const uint64_t list = lends && b ? io.bufferAt + lentListAt : 0;
        const uint32_t entry[16] = {what | number << 16, space, 0, 0, 0, 0, bare ? 0 : uint32_t(where), bare ? 0 : uint32_t(where >> 32),
                                    uint32_t(more), uint32_t(more >> 32), a, b, c, uint32_t(list), uint32_t(list >> 32), list ? 1u : 0};
        auto *slot = reinterpret_cast<uint32_t *>(at(line.submit + 64 * line.tail));
        for (unsigned i = 0; i < 16; ++i) slot[i] = entry[i];
        io.sync(line.submit + 64 * line.tail, 64);
        line.tail = (line.tail + 1) % entries;
        ++line.open;
        io.set(A::Registers, 0x1000 + 2 * q * stride, line.tail);
        return Fine;
    }
    // The next answer in the queue, if there is one: NUMBER, and what it says in ANSWER.
    bool answered(unsigned q, unsigned &number)
    {
        Queue &line = queue[q];
        const unsigned back = line.complete + 16 * line.head;
        io.sync(back, 16);
        const unsigned last = word(at(back) + 12);
        if ((last >> 16 & 1) != line.phase) return false;
        ++answers;
        if (line.open) --line.open;
        line.head = (line.head + 1) % entries;
        if (!line.head) line.phase ^= 1;
        io.set(A::Registers, 0x1000 + (2 * q + 1) * stride, line.head);
        answer = last >> 17;
        result = word(at(back));
        number = last & 0xffff;
        return true;
    }
    // One command and its answer, for the start, when nothing else is under way.
    unsigned ask(unsigned q, unsigned what, unsigned space, unsigned to, unsigned a = 0, unsigned b = 0, unsigned c = 0, unsigned n = 1)
    {
        unsigned number = 0, came = 0;
        if (const unsigned rc = send(q, what, space, to, a, b, c, n, number)) return rc;
        asked = number;
        for (const uint64_t begin = io.now();;) {
            const bool there = answered(q, came);
            // The same of the one to ASKSTATE.
            if (there && !q && overdue && came == overdueNumber && came != number) { overdue = false; continue; }
            // The answer to ASKHEALTH, long after it was given up.
            if (there && !q && healthState == Over && healthWhy == Silent && came == healthNumber && came != number) { healthWhy = Nothing; continue; }
            const uint64_t waited = io.now() - begin;
            if (there) {
                if (waited > slowest) slowest = unsigned(waited);
                return came != number ? Mixed : answer ? Failed : Fine;
            }
            if (waited > waits[q]) {
                status = io.get(A::Registers, 0x1c);
                return status == UINT32_MAX || status & 2 ? Stuck : Silent;
            }
            io.pause(waited < 2000 ? 20 : 1000);
        }
    }
    // An answer of a whole page, or less, with what was there before cleared.
    unsigned fetch(unsigned q, unsigned what, unsigned space, unsigned to, unsigned a, unsigned b = 0, unsigned c = 0)
    {
        for (unsigned i = 0; i < page; ++i) at(to)[i] = 0;
        io.sync(to, page);
        const unsigned rc = ask(q, what, space, to, a, b, c);
        if (!rc) io.sync(to, page);
        return rc;
    }

    unsigned talk()
    {
        if (!io.step(place = 4)) return Trail;
        // Whatever the firmware had set ends first; its memory belongs to the system now.
        io.set(A::Registers, 0x14, control & ~1u);
        if (!settled(false)) return Stuck;
        for (unsigned i = 0; i < extent(); ++i) at(0)[i] = 0;
        for (unsigned l = 0; l < laneCount(); ++l) {
            auto *list = reinterpret_cast<uint64_t *>(at(listOf(l)));
            for (unsigned i = 1; i < roomOf(l) / page; ++i) list[i - 1] = io.bufferAt + dataOf(l) + i * page;
        }
        io.sync(0, extent());
        io.set(A::Registers, 0x24, (entries - 1) << 16 | (entries - 1));
        const uint64_t submit = io.bufferAt + queue[0].submit, complete = io.bufferAt + queue[0].complete;
        io.set(A::Registers, 0x28, unsigned(submit));
        io.set(A::Registers, 0x2c, unsigned(submit >> 32));
        io.set(A::Registers, 0x30, unsigned(complete));
        io.set(A::Registers, 0x34, unsigned(complete >> 32));
        if (!io.step(place = 5)) return Trail;
        command(A::Port, portCommand | 6);
        command(A::Disk, diskCommand | 6 | 1u << 10);
        if ((io.get(A::Port, 4) & 6) != 6 || (io.get(A::Disk, 4) & 6) != 6) return Stuck;
        if (!io.step(place = 6)) return Trail;
        alive = true;
        io.set(A::Registers, 0x14, 4u << 20 | 6u << 16 | 1);    // answers of 16 bytes, commands of 64, pages of 4 KiB, on
        if (!settled(true)) return Stuck;
        if (!io.step(place = 7)) return Trail;
        unsigned rc = fetch(0, Identify, 0, 4 * page, 1);
        if (rc) return rc;
        const uint8_t *p = at(4 * page);
        for (unsigned i = 0; i < 40; ++i) model[i / 4] |= unsigned(p[24 + i]) << (24 - 8 * (i % 4));
        for (unsigned i = 0; i < 8; ++i) firmware[i / 4] |= unsigned(p[64 + i]) << (24 - 8 * (i % 4));
        namespaces = word(p + 516);
        frees = p[520] >> 2 & 1;
        byItself = p[265] & 1;
        if (p[77] && p[77] < 5) atOnce = page << p[77];     // MDTS, in pages of 4 KiB (the disk's smallest, or REGISTERS had refused it)
        wishes = word(p + 272);
        least = word(p + 276);
        piece = word(p + 332);
        states = p[263] < 8 ? p[263] + 1u : 0;              // more than anybody has; then it is left alone
        for (unsigned i = 0; i < states; ++i) {
            const uint8_t *s = p + 2048 + 32 * i;
            const auto watts = [s](unsigned at, unsigned scale) { const unsigned v = s[at] | s[at + 1] << 8; return scale == 1 ? v : scale == 2 ? v * 100 : 0; };
            state[i] = {word(s + 4), word(s + 8), (s[3] >> 1 & 1) != 0, watts(0, s[3] & 1 ? 1 : 2), watts(16, s[18] >> 6), watts(20, s[22] >> 6)};
        }
        if (!io.step(place = 8)) return Trail;
        if ((rc = fetch(0, Identify, 1, 4 * page, 0))) return rc;
        const unsigned form = word(p + 128 + 4 * (p[26] & 15)), shift = form >> 16 & 255;
        const uint64_t size = two(p);
        sectorBytes = shift < 32 ? 1u << shift : 0;
        sectors = size;
        if ((shift != 9 && shift != 12) || form & 0xffff || size < 256 || size >> 40) return Sectors;
        if (!io.step(place = 9)) return Trail;
        if ((rc = ask(0, CreateCompletion, 0, queue[1].complete, (entries - 1) << 16 | 1, 1))) return rc;
        if ((rc = ask(0, CreateSubmission, 0, queue[1].submit, (entries - 1) << 16 | 1, 1 << 16 | 1))) return rc;
        if (!io.step(place = 10)) return Trail;
        if ((rc = fetch(1, Read, 1, 4 * page, 1))) return rc;
        rc = table(shift);
        return visitor ? theirs(rc) : rc;
    }

    static unsigned crc(const uint8_t *p, unsigned n, unsigned skip = 1u << 30)
    {
        unsigned x = ~0u;
        for (unsigned i = 0; i < n; ++i) {
            x ^= i - skip < 4 ? 0 : p[i];
            for (unsigned b = 0; b < 8; ++b) x = x >> 1 ^ (0xedb88320u & (0u - (x & 1)));
        }
        return ~x;
    }
    // 0 for a type that is none of these.
    static unsigned kind(const uint8_t *p)
    {
        static constexpr uint64_t known[9][2] = {
            {0x11d2f81fc12a7328ULL, 0x3bc93ec9a0004bbaULL},     // 1 the EFI system partition
            {0x4db80b5ce3c9e316ULL, 0xae1502f02df97d81ULL},     // 2 reserved by Windows
            {0x4433b9e5ebd0a0a2ULL, 0xc79926b7b668c087ULL},     // 3 data of Windows
            {0x4d4006d1de94bba4ULL, 0xacd67901d5bf6aa1ULL},     // 4 recovery of Windows
            {0x477284830fc63dafULL, 0xe47d47d8693d798eULL},     // 5 Linux
            {0x11aa00007c3457efULL, 0xacec4365300011aaULL},     // 6 APFS
            {0x11aa670069646961ULL, 0xacec4365300011aaULL},     // 7 Apple's iSC
            {0x11aa790052637672ULL, 0xacec4365300011aaULL},     // 8 Apple's recovery
            {0x4671d49841898bf9ULL, 0x8833c59cd48179a2ULL},     // 9 this project's own (installer/disk_layout.py, BOOT)
        };
        for (unsigned i = 0; i < 9; ++i) if (two(p) == known[i][0] && two(p + 8) == known[i][1]) return i + 1;
        return 0;
    }
    unsigned table(unsigned shift)
    {
        const uint8_t *p = at(4 * page);
        if (two(p) != 0x5452415020494645ULL) return NoTable;
        const unsigned size = word(p + 12), each = word(p + 84);
        const uint64_t first = two(p + 72);
        used = 0;
        count = word(p + 80);
        if (size < 92 || size > 512 || two(p + 24) != 1 || crc(p, size, 16) != word(p + 16)) return BadTable;
        tableCrc = 1;
        if (each != 128 || !count || count > most || first < 2 || first > sectors - 64 || first >> 31) return BadTable;
        const unsigned want = word(p + 88), total = count * each, step = page >> shift;
        for (unsigned done = 0; done < total; done += page) {
            const unsigned lba = unsigned(first) + (done >> shift);
            const unsigned rc = fetch(1, Read, 1, dataAt + done, lba, 0, step - 1);
            if (rc) return rc;
        }
        if (crc(at(dataAt), total) != want) return BadTable;
        listCrc = 1;
        for (unsigned i = 0; i < count; ++i) {
            const uint8_t *e = at(dataAt + i * each);
            if (!two(e) && !two(e + 8)) continue;
            const uint64_t from = two(e + 32), to = two(e + 40);
            if (from > to || to >= sectors) return BadTable;
            if (used < kept) part[used] = {kind(e), from, to - from + 1};
            ++used;
        }
        ownedWhy = owned(two(p + 40), two(p + 48), total);
        if (ownedWhy) own = {};
        place = 11;
        return Fine;
    }
    // Of a visitor nothing is ours, whatever its table looks like, and it need not have one. RC: what TABLE said.
    unsigned theirs(unsigned rc)
    {
        if (rc == NoTable || rc == BadTable) { rc = Fine; used = 0; }
        own = {};
        frees = false;
        ownedWhy = whole ? Ours : NoneOfOurs;
        if (!rc && whole) { own.part[0] = {0, sectors}; own.count = 1; }
        place = 11;
        return rc;
    }
    // Which partitions may be written: exactly one of each of the types 9, 7 and 6, whole pages, where partitions may be at all, and with no
    // other partition over them. The list lies at DATAAT.
    unsigned owned(uint64_t low, uint64_t high, unsigned total)
    {
        static constexpr unsigned types[DiskOwn::most] = {9, 7, 6};
        const unsigned whole = page / sectorBytes;
        for (unsigned t = 0; t < DiskOwn::most; ++t) {
            const uint8_t *mine = nullptr;
            for (unsigned i = 0; i < total; i += 128) {
                const uint8_t *e = at(dataAt + i);
                if (kind(e) != types[t]) continue;
                if (mine) return Incomplete;            // two of a type: whose are they?
                mine = e;
            }
            if (!mine) return own.count || t ? Incomplete : NoneOfOurs;
            const uint64_t from = two(mine + 32), to = two(mine + 40);
            if (from < low || to > high || from % whole || (to + 1) % whole) return Shape;
            for (unsigned i = 0; i < total; i += 128) {
                const uint8_t *e = at(dataAt + i);
                if (e != mine && (two(e) || two(e + 8)) && two(e + 32) <= to && two(e + 40) >= from) return Overlaps;
            }
            own.part[own.count++] = {from, to - from + 1};
        }
        return Ours;
    }

    // Leaves the disk as at a normal shutdown and out of the memory. HOLDS: it could not be stopped for certain, and the buffer has to
    // stay as long as the system runs.
    void finish()
    {
        begun = false;
        refusals();
        if (alive) {
            const unsigned set = io.get(A::Registers, 0x14);
            if (why != Stuck && why != Silent && why != Mixed) {
                io.set(A::Registers, 0x14, (set & ~(3u << 14)) | 1u << 14);
                const uint64_t begin = io.now();
                while (((status = io.get(A::Registers, 0x1c)) & 12) != 8 && status != UINT32_MAX && io.now() - begin < 5000000) io.pause(1000);
                stopped = status != UINT32_MAX && (status & 12) == 8;
            }
            if (!stopped) {
                io.set(A::Registers, 0x14, set & ~1u);
                stopped = settled(false) ? 2 : 0;
            }
        }
        command(A::Disk, diskCommand & ~4u);
        const bool out = !(io.get(A::Disk, 4) & 4);
        command(A::Port, portCommand);
        holds = alive && !(stopped && out);
        alive = false;
    }
};
} // namespace surface6
