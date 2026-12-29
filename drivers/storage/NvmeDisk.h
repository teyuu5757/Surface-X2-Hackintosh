// SPDX-License-Identifier: MIT
// The disk inside the machine: how it is started and divided, and its sectors. ALLOWED is the whole list of commands that can reach the
// disk, and every command passes it in one place, ASK. None of them erases or sets anything. One writes, and ASK lets it through only for
// sectors of our own three partitions, which OWNED has found in the disk's table. Without them the disk is only read.
//
// After Guoguang's X1ENVMeProbe.cpp (eaa3489, MIT, third_party/snapdragon-hackintosh/stage1-kc/native-nvme): the order of the start, the
// queues of 16 entries, answers polled for. That is for a Yoga, where the disk is on segment 6 and nothing stands between it and the
// memory. Different here:
//   - the disk is on segment 5 (the Surface's DSDT: device NVME below PCI5), and the loader has asked the firmware (DiskBoot.h);
//   - the port's power and clocks are looked at first (GCC, Linux's gcc-glymur.c), because a register without them resets the machine;
//   - the disk gets a table of its own for what it may reach in the memory (NvmeStream.h). Without it, in 27.3-0.1.3, its first access
//     reset the machine;
//   - every action of the start has a note on the volume before it, and answers are waited for in the memory, not at the disk's registers.
// Since 27.3-0.1.5 the disk stays on and READ brings its sectors, always into the same 128 KiB, as upstream's X1ENVMeBlock.cpp does it. At
// the end, or when it does not answer, the disk is told that it will be switched off, and may not reach the memory any more.
// 27.3-0.1.6: WRITE and FLUSH, with a list of partitions as X1ENVMeBlock.cpp has it. There the partitions of Apple's types within a range of
// sectors that is compiled in; here one of each of three types, of which one is this project's own, and no other partition over them.
// Written from the NVMe Base Specification, UEFI's description of the GPT, Arm IHI 0070 (SMMUv3) and glymur.dtsi.
#pragma once
#include <stdint.h>
#include "../../platform/handoff/WifiRam.h"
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
// microseconds; and what NvmeStream.h asks for.
// MAP: where things are. tests/storage/nvme_qemu.cpp has the one of an emulated machine.
template<class IO, class Map = NvmeMap> struct NvmeDisk {
    enum Why : unsigned {
        Fine, Nothing, Elsewhere, Trail, Mapping, Asleep, Port, Unlinked, Another, Sleeping, Address, Features, Pending, Turn, Table, NoMemory,
        Stuck, Failed, Silent, Mixed, Refused, Sectors, NoTable, BadTable, Reasons
    };
    enum Command : unsigned { CreateSubmission = 1, CreateCompletion = 5, Identify = 6 };
    enum Data : unsigned { Flush = 0, Write = 1, Read = 2 };
    enum Own : unsigned { Ours, NoneOfOurs, Incomplete, Overlaps, Shape };
    // By queue: 0 is the administrator's, 1 for data. The same number is another command on the other queue.
    static constexpr bool allowed(unsigned queue, unsigned command, bool writes)
    {
        return queue ? command == Read || (writes && (command == Write || command == Flush))
                     : command == CreateSubmission || command == CreateCompletion || command == Identify;
    }
    static constexpr unsigned page = 4096, entries = 16;
    // 0-3 queues, 4 answers, 5 the list of the pages that follow, and 32 of them for what is read.
    static constexpr unsigned listAt = 5 * page, dataAt = 6 * page, dataBytes = 32 * page, bytes = dataAt + dataBytes, pages = bytes / page;
    static constexpr unsigned most = 128, kept = 16;
    // Microseconds for an answer. A disk may tidy up for long before it takes more data; Linux gives it as much.
    static constexpr unsigned waits[2] = {2000000, 30000000};
    struct Part { unsigned type, first, sectors; };

    IO &io;
    explicit NvmeDisk(IO &board) : io(board) {}
    unsigned why = Fine, place = 0;             // place: the last step that was begun
    unsigned gdsc = 0, sequencer = 0, clocks = 0, votes = 0, route = 0, link = 0, port = 0, portCommand = 0, diskCommand = 0, pm = 4;
    unsigned capLo = 0, capHi = 0, version = 0, status = 0, control = 0;
    unsigned signals = 0, events = 0, refusal = 0, refusalFlags = 0, refusalOurs = 0;
    unsigned answers = 0, answer = 0, slowest = 0, stopped = 0, holds = 0;
    unsigned model[10]{}, firmware[2]{}, sectors = 0, sectorBytes = 0, namespaces = 0;
    unsigned tableCrc = 0, listCrc = 0, used = 0, count = 0, again = 0;
    DiskOwn own{};                              // stays empty unless OWNEDWHY is Ours
    unsigned ownedWhy = NoneOfOurs;
    Part part[kept]{};

    NvmeStream<IO> stream{io};

    unsigned run(const M6Disk &disk)
    {
        why = look(disk);
        if (!why && Map::fenced) why = apart();
        if (!why) why = talk();
        if (why && begun) finish();
        return why;
    }
    // N sectors from LBA on, to or from DATAAT in the buffer. One call at a time: the caller sees to that. A disk that does not answer once
    // is left alone for the rest of the start. THROUGH: written to the medium, not only to the disk's own memory.
    unsigned read(uint64_t lba, unsigned n)
    {
        const unsigned rc = data(Read, lba, n);
        if (!rc) io.sync(dataAt, n * sectorBytes);
        return rc;
    }
    unsigned write(uint64_t lba, unsigned n, bool through = false)
    {
        if (n && n <= dataBytes / sectorBytes) io.sync(dataAt, n * sectorBytes);
        return data(Write, lba, n, through ? 1u << 30 : 0);
    }
    // What was written before is on the medium.
    unsigned flush() { return ready() ? tried(Flush, 0, 0, 0, 1) : failure(); }
    void close() { if (begun) finish(); }

private:
    using A = DiskArea;
    struct Queue { unsigned submit, complete, tail = 0, head = 0, phase = 1; } queue[2]{{0, page}, {2 * page, 3 * page}};
    bool begun = false, alive = false;
    bool ready() const { return !why && alive; }
    unsigned failure() const { return why ? why : unsigned(Stuck); }
    unsigned data(unsigned what, uint64_t lba, unsigned n, unsigned flags = 0)
    {
        if (!ready()) return failure();
        if (!n || n > dataBytes / sectorBytes || lba >= sectors || n > sectors - lba) return Address;
        return tried(what, unsigned(lba), unsigned(lba >> 32), (n - 1) | flags, (n * sectorBytes + page - 1) / page);
    }
    // An error that the disk does not call final (the bit DNR of its answer) is worth another try.
    unsigned tried(unsigned what, unsigned a, unsigned b, unsigned c, unsigned n)
    {
        unsigned rc = ask(1, what, 1, dataAt, a, b, c, n);
        for (unsigned i = 0; rc == Failed && !(answer >> 14 & 1) && i < 3; ++i) {
            ++again;
            io.pause(10000);
            rc = ask(1, what, 1, dataAt, a, b, c, n);
        }
        if (rc == Stuck || rc == Silent || rc == Mixed) { why = rc; finish(); }
        return rc;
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
        if (io.get(A::Disk, 0) != disk.id || io.get(A::Disk, 8) >> 8 != 0x010802) return Another;
        diskCommand = io.get(A::Disk, 4) & 0xffff;
        const unsigned power = capability(A::Disk, 1);
        if (power) pm = io.get(A::Disk, power + 4) & 3;
        if (pm) return Sleeping;
        express = capability(A::Disk, 16);
        if (!express) return Another;
        // Inside what the port passes on, too: a window of the first kind (at 0x20) or the second (0x24, 0x28, 0x2c).
        const unsigned w = io.get(A::Port, 0x20), p = io.get(A::Port, 0x24);
        const uint64_t up = uint64_t(io.get(A::Port, 0x28)) << 32, top = uint64_t(io.get(A::Port, 0x2c)) << 32, end = bar + 16383;
        const bool first = bar >= uint64_t(w & 0xfff0) << 16 && end <= ((w & 0xfff00000u) | 0xfffff),
                   second = bar >= (up | uint64_t(p & 0xfff0) << 16) && end <= (top | (p & 0xfff00000u) | 0xfffff);
        if (Map::bar(io.get(A::Disk, 0x10), io.get(A::Disk, 0x14)) != bar || !(first || second)) return Address;
        return registers(bar);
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
        if (!io.buffer || !io.bufferAt || io.bufferAt % page) return NoMemory;
        for (unsigned i = 0; io.get(A::Disk, express + 8) & 1u << 21; ++i) {
            if (i == 100) return Pending;
            io.pause(1000);
        }
        if (!io.open(A::Smmu) || !io.open(A::Events)) return Mapping;
        if (!io.step(place = 3)) return Trail;
        if (!io.turn()) return Turn;
        const unsigned rc = stream.set(Map::who, pages);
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
            if (e[0] >> 32 != Map::who) continue;
            if (!events++) {
                const uint64_t flags = e[1], where = e[2];
                refusal = unsigned(e[0] & 255);
                refusalFlags = unsigned(flags >> 31 & 1) | unsigned(flags >> 35 & 1) << 1 | unsigned(flags >> 39 & 1) << 2;
                refusalOurs = where >= io.bufferAt && where < io.bufferAt + bytes;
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

    // The one way to the disk. TO: where in the buffer its answer goes, and in how many pages, or which queue is meant.
    unsigned ask(unsigned q, unsigned what, unsigned space, unsigned to, unsigned a = 0, unsigned b = 0, unsigned c = 0, unsigned n = 1)
    {
        if (!allowed(q, what, own.count) || to >= bytes || to % page || !n || (n > 1 && (to != dataAt || n > dataBytes / page))) return Refused;
        // No more than the pages that go with it; and the last word about where is written: the sectors as they stand in the command.
        if (q && what != Flush && ((c & 0xffff) + 1) * sectorBytes > n * page) return Refused;
        if (q && what == Write && !own.holds(uint64_t(b) << 32 | a, (c & 0xffff) + 1)) return Refused;
        Queue &line = queue[q];
        const uint64_t where = io.bufferAt + to;
        const unsigned number = id++ & 0xffff;
        // The second page, or the list of all but the first.
        const uint64_t more = n < 2 ? 0 : n == 2 ? where + page : io.bufferAt + listAt;
        const bool bare = q && what == Flush;       // it has no data
        const uint32_t entry[16] = {what | number << 16, space, 0, 0, 0, 0, bare ? 0 : uint32_t(where), bare ? 0 : uint32_t(where >> 32),
                                    uint32_t(more), uint32_t(more >> 32), a, b, c, 0, 0, 0};
        auto *slot = reinterpret_cast<uint32_t *>(at(line.submit + 64 * line.tail));
        for (unsigned i = 0; i < 16; ++i) slot[i] = entry[i];
        io.sync(line.submit + 64 * line.tail, 64);
        line.tail = (line.tail + 1) % entries;
        io.set(A::Registers, 0x1000 + 2 * q * stride, line.tail);
        const uint64_t begin = io.now();
        const unsigned back = line.complete + 16 * line.head;
        for (;;) {
            io.sync(back, 16);
            const unsigned last = word(at(back) + 12);
            if ((last >> 16 & 1) == line.phase) {
                const unsigned took = unsigned(io.now() - begin);
                if (took > slowest) slowest = took;
                ++answers;
                line.head = (line.head + 1) % entries;
                if (!line.head) line.phase ^= 1;
                io.set(A::Registers, 0x1000 + (2 * q + 1) * stride, line.head);
                answer = last >> 17;
                return (last & 0xffff) != number ? Mixed : answer ? Failed : Fine;
            }
            const uint64_t waited = io.now() - begin;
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
        for (unsigned i = 0; i < bytes; ++i) at(0)[i] = 0;
        auto *list = reinterpret_cast<uint64_t *>(at(listAt));
        for (unsigned i = 1; i < dataBytes / page; ++i) list[i - 1] = io.bufferAt + dataAt + i * page;
        io.sync(0, bytes);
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
        if (!io.step(place = 8)) return Trail;
        if ((rc = fetch(0, Identify, 1, 4 * page, 0))) return rc;
        const unsigned form = word(p + 128 + 4 * (p[26] & 15)), shift = form >> 16 & 255;
        const uint64_t size = two(p);
        sectorBytes = shift < 32 ? 1u << shift : 0;
        sectors = size > UINT32_MAX ? UINT32_MAX : unsigned(size);
        if ((shift != 9 && shift != 12) || form & 0xffff || size < 256 || size > UINT32_MAX) return Sectors;
        if (!io.step(place = 9)) return Trail;
        if ((rc = ask(0, CreateCompletion, 0, queue[1].complete, (entries - 1) << 16 | 1, 1))) return rc;
        if ((rc = ask(0, CreateSubmission, 0, queue[1].submit, (entries - 1) << 16 | 1, 1 << 16 | 1))) return rc;
        if (!io.step(place = 10)) return Trail;
        if ((rc = fetch(1, Read, 1, 4 * page, 1))) return rc;
        return table(shift);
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
        if (each != 128 || !count || count > most || first < 2 || first > sectors - 64) return BadTable;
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
            if (used < kept) part[used] = {kind(e), unsigned(from), unsigned(to - from + 1)};
            ++used;
        }
        ownedWhy = owned(two(p + 40), two(p + 48), total);
        if (ownedWhy) own = {};
        place = 11;
        return Fine;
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
