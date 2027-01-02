// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// drivers/storage/NvmeDisk.h on a model of the port, the SMMU and a disk. The model ends the test at every write that is not on the
// list below, at every command that is not one of the seven, at every sector written outside the partitions that are ours by its own count,
// and at every access of the disk that the SMMU would not let through. The SMMU of
// the model goes by what it has read before until it is told that it has changed, and its tables are read with drivers/wifi's walker.
// LAZY: the disk takes its time, and ends the commands that are under way in any order, as real ones do.
#include "DiskModel.h"
#include "../../drivers/usb4/Usb4Disk.h"
using Reader = NvmeDisk<Machine>;

static unsigned rounds;
static void run(const char *name, unsigned why, unsigned place, const std::function<void(Machine &, M6Disk &)> &change = {},
                const std::function<void(Machine &, Reader &)> &check = {}, const std::function<void(Machine &, Reader &)> &use = {})
{
    constexpr unsigned R_Turn = Reader::Turn, R_Table = Reader::Table;
    auto m = std::make_unique<Machine>();
    auto disk = Machine::found();
    if (change) change(*m, disk);
    const unsigned portWas = m->port[4] & 0xffff;
    Reader r(*m);
    const unsigned got = r.run(disk);
    if (!got) { assert(m->card[4] & 4 && m->csts == 1 && r.stopped == 0); if (use) use(*m, r); r.close(); }
    assert(m->given_ == (r.place < 3 || got == R_Turn || m->trailFails == 3 ? 0u : got == R_Table ? 1u : 2u));
    if (got != why || r.place != place) { printf("%s: %u at %u, expected %u at %u\n", name, got, r.place, why, place); exit(1); }
    m->after(r.holds, portWas);
    if (check) check(*m, r);
    ++rounds;
}

int main()
{
    using R = Reader;
    // The list of what may be asked: of 512 pairs these five, and three more on a disk with partitions of ours.
    for (bool ours : {false, true}) {
        unsigned pairs = 0;
        for (unsigned q = 0; q < 2; ++q) for (unsigned op = 0; op < 256; ++op) pairs += R::allowed(q, op, ours);
        assert(pairs == (ours ? 10 : 7) && R::allowed(0, 10, ours) && !R::allowed(1, 10, ours) && R::allowed(0, 2, ours) && R::allowed(0, 9, ours) && R::allowed(0, 1, ours) && R::allowed(0, 5, ours) && R::allowed(0, 6, ours) && R::allowed(1, 2, ours));
        assert(R::allowed(1, 0, ours) == ours && R::allowed(1, 1, ours) == ours && R::allowed(1, 9, ours) == ours);
        // Of the data queue: Write Uncorrectable, Write Zeroes. Of the other: firmware, Format, Sanitize.
        // Set Features is let through for the disk's own rest alone (below), Get Features for its state, Get Log Page for one page (health.cpp).
        for (unsigned op : {4u, 8u}) assert(!R::allowed(1, op, ours));
        for (unsigned op : {0u, 0x10u, 0x11u, 0x80u, 0x84u}) assert(!R::allowed(0, op, ours));
    }

    run("as it should be", R::Fine, 11, {}, [](Machine &m, Reader &r) {
        assert((m.steps == std::vector<unsigned>{1, 2, 3, 4, 5, 6, 7, 8, 9, 10}));
        assert((m.commands == std::vector<unsigned>{6, 6, 5, 1, 0x102, 0x102, 0x102, 0x102, 0x102}));
        std::string name;
        for (int i = 0; i < 40; ++i) name += char(r.model[i / 4] >> (24 - 8 * (i % 4)));
        assert(name == "MZ9L8512HFLU-00BMV-SAMSUNG              " && r.firmware[0] == 0x4e584137);
        assert(r.sectors == 1000215216 && r.sectorBytes == 512 && r.namespaces == 1 && r.tableCrc && r.listCrc && r.used == 4 && r.count == 128);
        for (unsigned i = 0; i < 4; ++i) assert(r.part[i].type == i + 1);
        assert(r.part[0].first == 2048 && r.part[0].sectors == 532480 && r.part[3].first == 997001216 && r.part[3].sectors == 3212288);
        assert(!r.events && r.stopped == 1 && !r.holds && r.answers == 9 && r.signals == 0);
        // Its own entry: refusing instead of holding, a tag nobody has, and exactly the pages of the buffer.
        assert(!r.stream.why && r.stream.kind == 13 && r.stream.branches == 1 && r.stream.tag == 0xffde && m.syncs == 3 && m.tagsFlushed == 3);
        assert(m.cached[0] == 13 && m.cached[1] == 0x201f00000000ULL && m.cached[2] == (0x044a255800000000ULL | 0xffde));
        for (uint64_t at = m.bufferAt - 131072; at < m.bufferAt + 2 * 2097152; at += 4096) assert(!m.refused(at) == (at >= m.bufferAt && at < m.bufferAt + R::bytes));
        for (uint64_t at : {0ull, 0x40000000ull, 0x98000000ull, 0x34540000ull, 0x1234540000ull, 0xff34540000ull}) assert(m.refused(at));
        for (unsigned i = 8; i < 2048; ++i) assert(static_cast<uint64_t *>(m.tables)[i] == m.level2[i]);
        assert(m.level1[Machine::inside >> 8] == (m.tablesAt | 9));     // as many entries as before
    });
    run("a disk of 4 KiB sectors", R::Fine, 11, [](Machine &m, M6Disk &) {
        m.shift = 12; m.sectors = 125026902;
        m.layout({{"7C3457EF-0000-11AA-AA11-00306543ECAC", 6, 1000}, {"69646961-6700-11AA-AA11-00306543ECAC", 1001, 2000},
                  {"52637672-7900-11AA-AA11-00306543ECAC", 2001, 3000}, {"0FC63DAF-8483-4772-8E79-3D69D8477DE4", 3001, 4000},
                  {"11111111-2222-3333-4444-555555555555", 4001, 5000}});
    }, [](Machine &, Reader &r) {
        assert(r.sectorBytes == 4096 && r.used == 5 && r.part[0].type == 6 && r.part[1].type == 7 && r.part[2].type == 8 && r.part[3].type == 5 && !r.part[4].type);
    });
    run("more partitions than are kept", R::Fine, 11, [](Machine &m, M6Disk &) {
        std::vector<Machine::P> p;
        for (unsigned i = 0; i < 30; ++i) p.push_back({"EBD0A0A2-B9E5-4433-87C0-68B6B72699C7", 2048 * (i + 1), 2048 * (i + 2) - 1});
        m.layout(p);
    }, [](Machine &, Reader &r) { assert(r.used == 30); });
    run("above 4 GiB", R::Fine, 11, [](Machine &m, M6Disk &d) {
        m.barAt = 0x7b0000000ULL; d.barLo = m.card[0x10] = 0xb0000004; d.barHi = m.card[0x14] = 7;
        m.port[0x24] = 0xb001b001; m.port[0x28] = m.port[0x2c] = 7;
    });
    run("interrupts were on", R::Fine, 11, [](Machine &m, M6Disk &) { m.card[0x50] |= 1u << 16; m.card[0xb0] |= 1u << 31; }, [](Machine &, Reader &r) { assert(r.signals == 3); });
    run("a port that did not pass anything on yet", R::Fine, 11, [](Machine &m, M6Disk &) { m.port[4] = m.card[4] = 0x00100000; });

    // Ended before the port is touched.
    auto untouched = [](Machine &m, Reader &) { assert(m.steps.empty() && !m.sets && !m.commandWrites && !(m.maps & 0x78)); };
    run("the firmware knows of none", R::Nothing, 0, [](Machine &, M6Disk &d) { d = {}; }, untouched);
    run("on another segment", R::Elsewhere, 0, [](Machine &, M6Disk &d) { d.segment = 7; }, untouched);
    run("behind something else", R::Elsewhere, 0, [](Machine &, M6Disk &d) { d.rid = 0x200; }, untouched);
    run("no disk", R::Elsewhere, 0, [](Machine &, M6Disk &d) { d.klass = 0x028000; }, untouched);
    for (unsigned lo : {0u, 0x7a400000u, 0x79000004u, 0x7e000004u, 0x7a400014u, 0x7a401004u, 0x80000004u})
        run("an address that cannot be", R::Address, 0, [lo](Machine &, M6Disk &d) { d.barLo = lo; }, untouched);
    run("an address in the memory", R::Address, 0, [](Machine &, M6Disk &d) { d.barLo = 0xb0000004; d.barHi = 2; }, untouched);
    for (unsigned at : {0x004u, 0x008u}) run("no power", R::Asleep, 0, [at](Machine &m, M6Disk &) { m.clocks[at] = 0; }, untouched);
    for (unsigned at : {0x01cu, 0x04cu}) run("no clock", R::Asleep, 0, [at](Machine &m, M6Disk &) { m.clocks[at] |= 0x80000000; }, untouched);
    run("a clock that rests, but nobody wants it", R::Asleep, 0, [](Machine &m, M6Disk &) { m.votes &= ~4u; }, untouched);
    run("a clock that is off", R::Asleep, 0, [](Machine &m, M6Disk &) { m.bus[0x4f8] = 0x80000000; }, untouched);
    run("no note can be written", R::Trail, 1, [](Machine &m, M6Disk &) { m.trailFails = 1; }, [](Machine &m, Reader &) { assert(!(m.maps & 0x78)); });

    // Ended before the disk's registers.
    auto quiet = [](Machine &m, Reader &) { assert(!m.sets && !m.commandWrites && !(m.maps & 0x40)); };
    run("another way to the configuration", R::Port, 1, [](Machine &m, M6Disk &) { m.parf[0x354] = 0; }, quiet);
    run("the port does not train", R::Port, 1, [](Machine &m, M6Disk &) { m.parf[0x1b0] = 0; }, quiet);
    run("no port", R::Port, 1, [](Machine &m, M6Disk &) { m.port[0] = ~0u; }, quiet);
    run("other buses", R::Port, 1, [](Machine &m, M6Disk &) { m.port[0x18] = 0; }, quiet);
    run("no link", R::Unlinked, 1, [](Machine &m, M6Disk &) { m.port[0x80] = 0; }, [](Machine &m, Reader &) { assert(!(m.maps & 0x60)); });
    run("the link trains", R::Unlinked, 1, [](Machine &m, M6Disk &) { m.port[0x80] |= 0x08000000; }, quiet);
    run("the disk is gone", R::Another, 1, [](Machine &m, M6Disk &) { m.vanishes = true; }, quiet);
    run("another card", R::Another, 1, [](Machine &m, M6Disk &) { m.card[0] = 0x110717cb; }, quiet);
    run("the disk sleeps", R::Sleeping, 1, [](Machine &m, M6Disk &) { m.card[0x44] = 3; }, quiet);
    run("the address has changed", R::Address, 1, [](Machine &m, M6Disk &) { m.card[0x10] = 4; }, quiet);
    run("the port does not pass the address on", R::Address, 1, [](Machine &m, M6Disk &) { m.port[0x20] = 0x7a307a30; }, quiet);
    run("no second note", R::Trail, 2, [](Machine &m, M6Disk &) { m.trailFails = 2; }, quiet);
    for (unsigned a = 0; a < unsigned(A::Count); ++a)
        run("no mapping", R::Mapping, a < 3 ? 0 : a < 6 ? 1 : 2, [a](Machine &m, M6Disk &) { m.failOpen = a; }, [](Machine &m, Reader &) { assert(!m.sets); });

    // Ended before the disk is asked anything.
    auto unasked = [](Machine &m, Reader &r) { assert(!m.sets && m.commands.empty() && !r.holds && m.cc == 0x00460001); };
    run("pages of another size", R::Features, 2, [](Machine &m, M6Disk &) { m.capHi |= 1u << 16; }, unasked);
    run("no disk's commands", R::Features, 2, [](Machine &m, M6Disk &) { m.capHi = 0; }, unasked);
    run("short queues", R::Features, 2, [](Machine &m, M6Disk &) { m.capLo = 0x14000007; }, unasked);
    run("bells far apart", R::Features, 2, [](Machine &m, M6Disk &) { m.capHi = 0x2a; }, unasked);
    // Its own table: not made where something is not as measured, and the disk stays away from the memory then.
    using S = NvmeStream<Machine>;
    auto table = [](const char *name, unsigned why, const std::function<void(Machine &)> &change) {
        run(name, R::Table, 3, [&](Machine &m, M6Disk &) { change(m); }, [&](Machine &m, Reader &r) {
            if (r.stream.why != why) { printf("%s: %u, expected %u\n", name, r.stream.why, why); exit(1); }
            assert(!m.sets && m.commands.empty() && !r.holds && m.cc == 0x00460001 && !(m.card[4] & 4));
            if (why < S::Command) assert(!m.answersSmmu && !r.stream.domain.dirty && (m.raced || m.level1[Machine::inside >> 8] == (m.expect0 ? 0 : Machine::branch | 0x2000 | 9)));
        });
    };
    for (unsigned bit : {0u, 3u, 4u, 18u, 27u}) table("the SMMU cannot do it", S::Registers, [bit](Machine &m) { m.smmu[0] ^= 1u << bit; });
    table("it can only hold", S::Registers, [](Machine &m) { m.smmu[0] |= 2u << 24; });
    table("no pages of 4 KiB", S::Registers, [](Machine &m) { m.smmu[0x14] = 0x600002; });
    table("the SMMU is off", S::Registers, [](Machine &m) { m.smmu[0x20] = m.smmu[0x24] = 0; });
    table("it is being changed", S::Registers, [](Machine &m) { m.smmu[0x24] = 5; });
    table("commands wait", S::Registers, [](Machine &m) { m.smmu[0x98] = 0x100; });
    table("a command failed before", S::Registers, [](Machine &m) { m.smmu[0x9c] |= 1 << 24; });
    table("one level", S::Layout, [](Machine &m) { m.smmu[0x88] = 0x213; });
    table("another split", S::Layout, [](Machine &m) { m.smmu[0x88] = 0x10193; });
    table("too narrow", S::Layout, [](Machine &m) { m.smmu[0x88] = 0x10212; });
    table("a longer queue", S::Layout, [](Machine &m) { m.smmu[0x90] += 1; });
    table("tables nobody may read", S::Unreadable, [](Machine &m) { m.noTables = true; });
    table("no branch", S::Entry, [](Machine &m) { m.level1[0x501] = 0; m.expect0 = true; });
    for (uint64_t kind : {0ull, 1ull, 9ull, 11ull, 15ull}) table("another kind of entry", S::Entry, [kind](Machine &m) { m.level2[0] = kind; });
    for (unsigned bit : {32u, 38u, 46u, 48u, 51u, 52u}) table("another form", S::Entry, [bit](Machine &m) { m.level2[2] ^= 1ULL << bit; });
    table("a buffer across two tables", S::Alignment, [](Machine &m) { m.bufferAt = 0x234500000ULL; });
    table("tables out of line", S::Alignment, [](Machine &m) { m.tablesAt += 4096; });
    table("no tables", S::Alignment, [](Machine &m) { m.tables = nullptr; });
    table("no tag left", S::Tag, [](Machine &m) { for (unsigned i = 0; i < 32; ++i) m.level2[8 * (40 + i) + 2] = 0xffde - i; });
    table("memory that may not be written", S::Closed, [](Machine &m) { m.closed = true; });
    table("a queue that may not be written", S::Closed, [](Machine &m) { m.closedQueue = true; });
    table("somebody was faster", S::Closed, [](Machine &m) { m.raced = true; });
    table("the disk has a branch of the card's", S::Entry, [](Machine &m) { m.level1[0x501] = (Machine::pool + 65536) | 9; m.raced = true; });
    table("the queue does not answer", S::Command, [](Machine &m) { m.deaf = true; });
    table("a command is refused", S::Command, [](Machine &m) { m.errs = true; });
    table("somebody changes the others", S::Command, [](Machine &m) { m.moves = true; });
    run("before the Wi-Fi card has its table", R::Fine, 11, [](Machine &m, M6Disk &) { m.level1[0x401] = Machine::branch | 0x2000 | 9; m.others.clear(); m.shared = {}; });
    run("somebody else keeps the queue", R::Turn, 3, [](Machine &m, M6Disk &) { m.busy = true; }, [](Machine &m, Reader &r) { assert(!m.answersSmmu && !r.holds && !m.sets); });
    run("the first tags are taken", R::Fine, 11, [](Machine &m, M6Disk &) { m.level2[8 * 40 + 2] = 0xffde; m.level2[8 * 41 + 2] = 0xffdd; },
        [](Machine &, Reader &r) { assert(r.stream.tag == 0xffdc); });
    run("still on its way to the memory", R::Pending, 2, [](Machine &m, M6Disk &) { m.card[0x78] = 1u << 21; }, unasked);
    run("no memory", R::NoMemory, 2, [](Machine &m, M6Disk &) { m.buffer = nullptr; }, unasked);
    run("no third note", R::Trail, 3, [](Machine &m, M6Disk &) { m.trailFails = 3; }, unasked);
    run("no fourth note", R::Trail, 4, [](Machine &m, M6Disk &) { m.trailFails = 4; }, unasked);
    for (unsigned n = 5; n <= 10; ++n)
        run("a later note fails", R::Trail, n, [n](Machine &m, M6Disk &) { m.trailFails = n; }, [n](Machine &m, Reader &r) { assert(!r.holds && r.stopped == (n > 6) && (n > 7) == !m.commands.empty()); });

    // The disk does not do as it is told.
    run("does not stop", R::Stuck, 4, [](Machine &m, M6Disk &) { m.neverStops = true; }, [](Machine &m, Reader &r) { assert(!r.holds && m.commands.empty()); });
    run("does not get ready", R::Stuck, 6, [](Machine &m, M6Disk &) { m.neverReady = true; }, [](Machine &, Reader &r) { assert(r.stopped == 2 && !r.holds); });
    run("ends itself", R::Stuck, 6, [](Machine &m, M6Disk &) { m.fatal = true; }, [](Machine &, Reader &r) { assert(r.stopped == 2); });
    run("the SMMU refuses", R::Silent, 7, [](Machine &m, M6Disk &) { m.blocked = true; }, [](Machine &m, Reader &r) {
        assert(r.events == 1 && r.refusal == 0x10 && r.refusalFlags == 6 && r.refusalOurs && r.stopped == 2 && !r.holds && m.us < 103000000);
    });
    run("the SMMU refuses another card", R::Fine, 11, [](Machine &m, M6Disk &) { m.foreign = true; }, [](Machine &m, Reader &r) { assert(!r.events && m.produced > 5); });
    for (unsigned n = 1; n <= 9; ++n) {
        const unsigned place = n < 3 ? 6 + n : n < 5 ? 9 : 10;
        run("a command fails", R::Failed, place, [n](Machine &m, M6Disk &) { m.refuse = n; },
            [n](Machine &m, Reader &r) { assert(r.answer == 0x4002 && r.answers == n && m.commands.size() == n && r.stopped == 1 && !r.holds); });
        run("an answer to something else", R::Mixed, place, [n](Machine &m, M6Disk &) { m.wrongId = n; }, [](Machine &, Reader &r) { assert(r.stopped == 2); });
        run("no answer", R::Silent, place, [n](Machine &m, M6Disk &) { m.silentFrom = n; },
            [n](Machine &m, Reader &r) { assert(r.stopped == 2 && !r.holds && m.us < (n < 5 ? 103000000 : 131000000)); });
    }
    run("does not want to shut down", R::Fine, 11, [](Machine &m, M6Disk &) { m.noShutdown = true; }, [](Machine &, Reader &r) { assert(r.stopped == 2 && !r.holds); });
    run("does not stop at the end", R::Sectors, 8, [](Machine &m, M6Disk &) { m.noShutdown = true; m.cc = 0; m.csts = 0; m.neverStops = true; m.sectors = 100; },
        [](Machine &, Reader &r) { assert(!r.stopped && r.holds); });

    // What is on it.
    run("too small", R::Sectors, 8, [](Machine &m, M6Disk &) { m.sectors = 100; });
    run("no table", R::NoTable, 10, [](Machine &m, M6Disk &) { m.sector(1)[0] = 'X'; }, [](Machine &, Reader &r) { assert(!r.used && r.stopped == 1); });
    run("a damaged head", R::BadTable, 10, [](Machine &m, M6Disk &) { m.sector(1)[40] ^= 1; }, [](Machine &, Reader &r) { assert(!r.tableCrc); });
    run("a damaged list", R::BadTable, 10, [](Machine &m, M6Disk &) { m.sector(9)[7] ^= 1; }, [](Machine &, Reader &r) { assert(r.tableCrc && !r.listCrc && !r.used); });
    run("a head as long as can be claimed", R::BadTable, 10, [](Machine &m, M6Disk &) { put(m.sector(1) + 12, ~0u, 4); });
    run("entries of another size", R::BadTable, 10, [](Machine &m, M6Disk &) { put(m.sector(1) + 84, 256, 4); m.seal(); });
    run("too many entries", R::BadTable, 10, [](Machine &m, M6Disk &) { put(m.sector(1) + 80, 129, 4); m.seal(); });
    run("a list beyond the end", R::BadTable, 10, [](Machine &m, M6Disk &) { put(m.sector(1) + 72, 1000215210, 8); m.seal(); });
    run("a partition beyond the end", R::BadTable, 10, [](Machine &m, M6Disk &) { m.layout({{"EBD0A0A2-B9E5-4433-87C0-68B6B72699C7", 2048, 1000215216}}); });
    {
        // The link's rest, with what the Surface's port and disk say they can.
        Machine m;
        Reader r(m);
        assert(!r.run(Machine::found()) && !m.linkWrites);
        assert(!r.linkRest(true) && m.linkWrites == 2 && (m.port[0x80] & 0xffff) == 0x42 && (m.card[0x80] & 0xffff) == 0x42 && !r.read(4096, 1));
        assert(!r.linkRest(false) && m.linkWrites == 4 && (m.port[0x80] & 0xffff) == 0x40 && (m.card[0x80] & 0xffff) == 0x40);
        m.linkStuck = true;
        assert(r.linkRest(true) == R::Stuck && !r.why);
        m.card[0x7c] &= ~(1u << 11);
        const unsigned writes = m.linkWrites;
        assert(r.linkRest(true) == R::Refused && m.linkWrites == writes);
        r.close();
        m.after(r.holds, 7);
    }
    {
        // The disk's own rest. Never at the start, only when it is asked for, and not while something is under way.
        Machine m;
        Reader r(m);
        assert(!r.run(Machine::found()) && r.byItself && r.states == 5 && !m.restSets);
        assert(!r.rest(R::Deep) && m.restOn && m.restSets == 1);
        // From every working state to the quick rest after 100 ms, from there to the deep one after a second, and from that nowhere.
        for (unsigned i = 0; i < 32; ++i) assert(m.restTable[i] == (i < 3 ? 3u << 3 | 100u << 8 : i == 3 ? 4u << 3 | 900u << 8 : 0u));
        unsigned light = 9, deep = 9;
        r.after(R::Deep, light, deep); assert(light == 100 && deep == 1000);
        r.after(R::Light, light, deep); assert(light == 100 && !deep);
        r.after(R::Awake, light, deep); assert(!light && !deep);
        // The light one alone; and what the maker says of each.
        assert(!r.rest(R::Light) && m.restOn && m.restSets == 2);
        for (unsigned i = 0; i < 32; ++i) assert(m.restTable[i] == (i < 3 ? 3u << 3 | 100u << 8 : 0u));
        assert(!r.rest(R::Deep) && m.restTable[3] == (4u << 3 | 900u << 8) && (m.restSets = 1));
        assert(r.state[0].most == 85000 && r.state[3].most == 500 && r.state[3].idle == 300 && r.state[4].most == 50 && !r.state[4].idle && r.state[0].active == 45000);
        // In which state it is. Nothing else may be asked, and not while something is under way.
        unsigned now = 9;
        for (unsigned s : {0u, 3u, 4u}) { m.stateNow = s; assert(!r.askState(now) && now == s); }
        assert(m.stateAsks == 3 && r.ask(0, R::GetFeatures, 0, 4 * 4096, 0x0c) == R::Refused && r.ask(0, R::GetFeatures, 0, 4 * 4096, 2, 1) == R::Refused &&
               r.ask(1, R::GetFeatures, 1, 4 * 4096, 2) == R::Refused && m.stateAsks == 3 && !r.read(4096, 1));
        assert(!r.rest(R::Awake) && !m.restOn && m.restSets == 2);
        for (const auto v : m.restTable) assert(!v);
        assert(r.ask(0, R::SetFeatures, 0, 4 * 4096, 2, 1) == R::Refused && r.ask(0, R::SetFeatures, 0, 4 * 4096, 0x0c, 2) == R::Refused && m.restSets == 2);
        m.refuse = unsigned(m.commands.size()) + 1;
        assert(r.rest(R::Deep) == R::Failed && !r.why && m.restSets == 2 && !r.read(4096, 1));     // refused: the disk goes on as before
        m.lazy = true;
        assert(!r.begin(0, R::Read, 4096, 1) && r.rest(R::Deep) == R::Refused && r.askState(now) == R::Refused);
        unsigned i, rc;
        while (!r.next(i, rc)) { m.end(0); }
        r.close();
        m.after(r.holds, 7);
    }
    {
        // Memory for the disk itself: as much as it wishes for, once; it is taken back and given again when it is asked for.
        Machine m;
        m.wishes = 16384; m.least = 4096; m.piece = 512;
        Reader r(m);
        assert(!r.run(Machine::found()) && r.wishes == 16384 && r.least == 4096 && !m.lendings && r.borrow(true) == R::Refused);
        assert(r.ask(0, R::SetFeatures, 0, 4 * 4096, 0x0d, 1, 16384) == R::Refused && !m.lendings);      // there is none yet
        assert(!r.lend() && r.lent == 16384 && r.borrows && m.borrowed == 16384 && m.lendings == 1 && r.lend() == R::Refused);
        assert(r.ask(0, R::SetFeatures, 0, 4 * 4096, 0x0d, 1, 16383) == R::Refused && r.ask(0, R::SetFeatures, 0, 4 * 4096, 0x0d, 0, 1) == R::Refused && m.lendings == 1);
        assert(!r.read(4096, 1) && !r.borrow(false) && !r.borrows && !m.borrowed && !r.read(4096, 1) && !r.borrow(true) && m.borrowed == 16384 && m.lendings == 3);
        assert(!r.rest(R::Deep) && m.restOn && !r.read(4096, 1));
        m.lazy = true;
        assert(!r.begin(0, R::Read, 4096, 1) && r.borrow(false) == R::Refused);
        unsigned i, rc;
        while (!r.next(i, rc)) { m.end(0); }
        r.close();
        m.after(r.holds, 7);
    }
    for (int kind = 0; kind < 10; ++kind) {
        // No wish; an odd one; more than anybody gives; less memory than it wishes for, and less than it needs; in the GiB of the buffer; memory at a wrong
        // place, over the end of a GiB and over the buffer; and a disk that says no.
        Machine m;
        m.wishes = kind == 0 ? 0 : kind == 1 ? 1000 : kind == 2 ? 100000 : 16384;
        m.least = kind == 4 ? 8000 : 2000 * (kind != 1);
        if (kind == 3 || kind == 4) m.lentRoom = 16 << 20;
        if (kind == 5) m.lentAt = 0x220000000ULL;
        if (kind == 6) m.lentAt += 4096;
        if (kind == 7) m.lentAt = 0x2be000000ULL;
        if (kind == 8) m.lentAt = m.bufferAt & ~0x1fffffULL;
        Reader r(m);
        assert(!r.run(Machine::found()));
        if (kind == 9) m.refuse = unsigned(m.commands.size()) + 1;
        const unsigned want[] = {R::Nothing, R::Fine, R::Fine, R::Fine, R::NoMemory, R::Fine, R::Table, R::Table, R::Table, R::Failed};
        const unsigned got[] = {0, 1000, 32768, 4096, 0, 16384, 0, 0, 0, 16384};
        const unsigned rc = r.lend();
        assert(rc == want[kind] && r.lent == got[kind] && m.borrowed == (kind == 9 ? 0 : got[kind]) && r.borrows == !rc && !r.why);
        for (unsigned i = 0; i < 100; ++i) assert(!r.read(4096 + i, 1));
        r.close();
        m.after(r.holds, 7);
    }
    for (int kind = 0; kind < 4; ++kind) {
        // A disk that cannot, one whose rest costs too much, one with a deep rest only, and one with more states than there may be.
        Machine m;
        if (kind == 0) m.restsAlone = false;
        if (kind == 1) m.restStates = {{{0, 0, 0}}, {{60000, 60000, 1}}};
        if (kind == 2) m.restStates = {{{0, 0, 0}}, {{10000, 30000, 1}}};
        if (kind == 3) m.restStates.assign(9, {0, 0, 0});
        Reader r(m);
        assert(!r.run(Machine::found()));
        const unsigned rc = r.rest(R::Deep);
        assert(rc == (kind == 0 || kind == 3 ? R::Refused : R::Fine) && m.restSets == (kind == 1 || kind == 2));
        assert(m.restTable[0] == (kind == 2 ? 1u << 3 | 1000u << 8 : 0u));
        r.close();
        m.after(r.holds, 7);
    }
    {
        // More than three times round a queue: the mark of a new answer changes with each round.
        Machine m;
        Reader r(m);
        assert(!r.look(Machine::found()) && !r.apart() && !r.talk());
        for (unsigned i = 0; i < 200; ++i) {
            assert(!r.fetch(1, R::Read, 1, R::dataAt, 1 + i % 3) && !memcmp(r.at(R::dataAt), m.sector(1 + i % 3), 512));
            assert(!r.fetch(0, R::Identify, 1, R::dataAt, 0));
        }
        assert(r.queue[1].tail == (5 + 200) % 64 && r.answers == 9 + 400);
        assert(r.ask(1, 1, 1, R::dataAt, 1) == R::Refused && r.ask(0, 0x80, 1, R::dataAt) == R::Refused && r.answers == 9 + 400);
        assert(r.ask(1, R::Read, 1, 4 * 4096, 1, 0, 15, 2) == R::Refused && r.ask(1, R::Read, 1, R::dataAt, 1, 0, 263, 33) == R::Refused && r.ask(1, R::Read, 1, r.dataOf(12), 1, 0, 39, 5) == R::Refused && r.ask(1, R::Read, 1, r.dataOf(12) + 4096, 1, 0, 15, 2) == R::Refused && r.answers == 9 + 400);
        r.close();
        m.after(r.holds, 7);
    }
    // Sectors for the system: every length up to the buffer's, at the ends of the disk too, right to the byte, on disks of both kinds.
    for (unsigned shift : {9u, 12u}) run("reads", R::Fine, 11, [shift](Machine &m, M6Disk &) {
        if (shift == 12) { m.shift = 12; m.sectors = 125026902; m.layout({{"7C3457EF-0000-11AA-AA11-00306543ECAC", 6, 1000}}); }
        for (unsigned base : {4096u, unsigned(m.sectors) - 600}) for (unsigned i = 0; i < 600; ++i) {
            uint8_t *p = m.sector(base + i);
            for (unsigned b = 0; b < 1u << m.shift; ++b) p[b] = uint8_t((base + i) * 31 + b * 7 + (b >> 8));
        }
    }, [](Machine &, Reader &r) { assert(r.stopped == 1 && !r.holds); }, [](Machine &m, Reader &r) {
        const unsigned size = 1u << m.shift, most = R::dataBytes / size;
        auto same = [&](unsigned lba, unsigned n) {
            for (unsigned i = 0; i < n; ++i) if (memcmp(static_cast<uint8_t *>(m.buffer) + R::dataAt + i * size, m.sector(lba + i), size)) return false;
            return true;
        };
        for (unsigned n = 1; n <= most; ++n) assert(!r.read(4096 + n % 5, n) && same(4096 + n % 5, n));
        assert(!r.read(m.sectors - most, most) && same(m.sectors - most, most) && !r.read(m.sectors - 1, 1) && same(m.sectors - 1, 1));
        const unsigned asked = unsigned(m.commands.size());
        for (auto [lba, n] : {std::pair<uint64_t, unsigned>{0, 0}, {0, most + 1}, {m.sectors, 1}, {m.sectors - 1, 2}, {~0ull, 1}, {1ull << 32, 1}}) assert(r.read(lba, n) == R::Address);
        assert(m.commands.size() == asked);
        // A sector that cannot be read is one error, no more. A disk that does not answer is not asked again.
        m.refuse = asked + 1;
        assert(r.read(4096, 8) == R::Failed && !r.why && !r.read(4096, 8) && same(4096, 8));
        assert(!r.own.count && r.ownedWhy == R::NoneOfOurs);
        assert(r.write(4096, 1) == R::Refused && r.write(600, 1) == R::Refused && r.flush() == R::Refused);
        for (unsigned c : m.commands) assert(c != 0x101 && c != 0x100);
    });
    run("goes silent later", R::Fine, 11, {}, [](Machine &m, Reader &r) {
        assert(r.why == R::Silent && r.stopped == 2 && !r.holds && r.read(4096, 1) == R::Silent && m.commands.size() == 10);
    }, [](Machine &m, Reader &r) { assert(!r.read(4096, 1)); m.silentFrom = 11; assert(r.read(4096, 1) == R::Silent && r.read(4097, 1) == R::Silent && !(m.card[4] & 4)); });
    // Our own partitions: between those of Windows, and only as they should be.
    constexpr const char *boot = "41898BF9-D498-4671-A279-81D49CC53388", *isc = "69646961-6700-11AA-AA11-00306543ECAC", *apfs = "7C3457EF-0000-11AA-AA11-00306543ECAC",
                         *windows = "EBD0A0A2-B9E5-4433-87C0-68B6B72699C7", *esp = "C12A7328-F81F-11D2-BA4B-00A0C93EC93B", *rest = "DE94BBA4-06D1-4D40-A16A-BFD50179D6AC";
    const std::vector<Machine::P> good = {{esp, 2048, 534527}, {windows, 567296, 599999}, {boot, 600064, 2697215}, {isc, 2697216, 3721215},
                                          {apfs, 3721216, 318294015}, {rest, 318294016, 1000213503}};
    for (const bool alike : {false, true}) {
        // At the other end of a Thunderbolt cable: 4 TB, somebody else's, and only read, even if its table looks like that of the one inside.
        Machine m;
        m.who = 0x10300;
        m.topTag = 0xffbe;
        m.sectors = 7814037168;
        m.barAt = 0x41000000;
        m.card[0] = 0x577210ec;
        m.card[0x10] = 0x41000004;
        m.port[0x18] = 0x0f0100;
        m.parf.clear(); m.clocks.clear();
        m.layout(alike ? good : std::vector<Machine::P>{{"E3C9E316-0B5C-4DB8-817D-F92DF00215AE", 34, 32767}, {apfs, 32768, 7814037134}});
        const uint64_t last = m.sectors - 1;
        for (unsigned b = 0; b < 512; ++b) m.sector(last)[b] = uint8_t(b * 5 + 3);
        const unsigned portWas = m.port[4] & 0xffff;
        for (const bool again : {false, true}) {
            m.maps = 0;
            m.steps.clear();
            Reader r(m);
            assert(!r.visit(0x10300, 0x577210ec, 0x41000000, again, false) && m.syncs == 3 && m.card[4] & 4);
            assert(r.sectors == 7814037168 && r.used == (alike ? 6u : 2u) && r.tableCrc && r.listCrc && !r.own.count && r.ownedWhy == R::NoneOfOurs && !r.frees);
            if (!alike) assert(r.part[1].type == 6 && r.part[1].first == 32768 && r.part[1].sectors == 7814004367);
            assert(!r.read(last, 1) && !memcmp(static_cast<uint8_t *>(m.buffer) + R::dataAt, m.sector(last), 512) && r.read(last, 2) == R::Address && r.read(last + 1, 1) == R::Address);
            assert(r.write(600064, 1) == R::Refused && r.write(4096, 1) == R::Refused && r.flush() == R::Refused && r.begin(0, R::Free, 0, 1) == R::Refused);
            // Even the one door that all commands go through does not know them for a visitor.
            r.own.count = 1; r.own.part[0] = {0, m.sectors};
            assert(r.write(600064, 1) == R::Refused && r.flush() == R::Refused);
            r.own.count = 0;
            // The same sectors twice, with many commands under way that end in any order; one that changes meanwhile is seen; one that cannot be read is said.
            m.lazy = true;
            for (unsigned i = 0; i < 40 * 256; ++i) for (unsigned b = 0; b < 512; b += 8) if (i >= 64) m.sector(i)[b] = uint8_t(i * 7 + b);
            surface_usb4::Reading<Reader> twice{};
            assert(twice.run(m, r, 40, true, false) && twice.bytes == 40 * 131072 && twice.run(m, r, 40, true, true) && !twice.differ && !twice.why && !r.under && m.deep > 4);
            m.sector(5000)[77] ^= 1;
            assert(!twice.run(m, r, 40, true, true) && twice.differ == 1 && !twice.why);
            m.sector(5000)[77] ^= 1;
            twice.differ = 0;
            m.refuse = unsigned(m.commands.size()) + 20;
            assert(!twice.run(m, r, 40, false, false) && twice.why == R::Failed && !r.under && !r.why && twice.run(m, r, 40, true, true));
            m.refuse = 0;
            m.lazy = false;
            if (!again) assert(!r.stream.why && r.stream.tag == 0xffbe && m.level1[0x103] == (m.tablesAt | 9) && m.level1[Machine::inside >> 8] == (Machine::branch | 0x2000 | 9));
            r.close();
            m.after(r.holds, portWas);
            assert(r.stopped == 1 && !(m.card[4] & 4));
            for (unsigned c : m.commands) assert(c != 0x101 && c != 0x100 && c != 0x109);
            ++rounds;
        }
        for (unsigned wrong = 0; wrong < 4; ++wrong) {
            Machine n;
            n.who = 0x10300;
            n.card[0x10] = 0x41000004;
            Reader r(n);
            if (wrong == 2) n.card[0x44] = 11;
            if (wrong == 3) n.port[0] = 0x1234;
            assert(r.visit(0x10300, wrong == 0 ? 0x577210ec : 0xa80d144d, wrong == 1 ? 0x42000000 : 0x41000000, false, true) == (wrong == 0 ? R::Another : wrong == 1 ? R::Address : wrong == 2 ? R::Sleeping : R::Port));
            assert(!n.commandWrites && !n.sets && !n.answersSmmu && n.commands.empty());
            ++rounds;
        }
    }
    // When a disk comes by cable, the one inside has long had a branch of the stream table in macOS's own memory, where no driver may look (27.3-1.0.14 stumbled over that place in
    // another driver). The visitor knows whose it is and leaves it alone. 0: that. 1: an earlier visitor's table is there, too. Refused, and nothing has changed: 2, a branch in
    // macOS's memory that nobody has told of; 3, one in memory that is in no map; 4, the word of the one inside is missing.
    for (unsigned way = 0; way < 5; ++way) {
        constexpr uint64_t insideAt = 0x345600000ULL, earlierAt = 0x345610000ULL, strangers = 0x345620000ULL;
        const auto visitor = [](Machine &m) {
            m.who = 0x10300;
            m.topTag = 0xffbe;
            m.barAt = 0x41000000;
            m.card[0] = 0x577210ec;
            m.card[0x10] = 0x41000004;
            m.port[0x18] = 0x0f0100;
            m.parf.clear(); m.clocks.clear();
            m.branchOf(Machine::inside >> 8, insideAt);
            m.shared.branch[SmmuTurn::Disk] = insideAt;
        };
        // Each of the directory's 2048 words is a look, then come the firmware's branch twice, the queue, and the word that is exchanged. Some of them the kernel refuses for want of room.
        constexpr unsigned all = 2052;
        for (const unsigned refused : {0u, 1u, 1282u, 2048u, 2049u, 2050u, 2051u, all}) {
            Machine m;
            visitor(m);
            if (way == 1) { m.branchOf(0x104, earlierAt); m.visitor.fence[0] = {0x10400, earlierAt, true}; m.visitor.fences = 1; }
            if (way == 2) m.branchOf(0x600, strangers);
            if (way == 3) m.branchOf(0x600, 0x190000000ULL);
            if (way == 4) m.shared.branch[SmmuTurn::Disk] = 0;
            m.refusedLook = refused;
            const auto before = m.level1;
            const unsigned portWas = m.port[4] & 0xffff;
            Reader r(m);
            const unsigned got = r.visit(0x10300, 0x577210ec, 0x41000000, false, false);
            using S = NvmeStream<Machine>;
            if (way < 2 && !refused) {
                assert(!got && !r.stream.why && r.stream.tag == 0xffbe && r.stream.branches == 1 && m.level1[0x103] == (m.tablesAt | 9) && m.given_ == 2);
                if (m.looks != all) { printf("%u looks\n", m.looks); return 1; }
            } else {
                // Whatever was not to be seen, the disk has not reached the memory, and nobody's place has changed.
                if (got != R::Table || (r.stream.why != S::Unreadable && r.stream.why != S::Closed)) { printf("way %u, look %u: %u, %u\n", way, refused, got, r.stream.why); return 1; }
                assert(m.level1 == before && !m.answersSmmu && !m.sets && m.commands.empty() && !(m.card[4] & 4) && m.given_ == 1);
            }
            if (!got) r.close();
            m.after(r.holds, portWas);
            ++rounds;
        }
    }
    for (unsigned kind = 0; kind < 4; ++kind) {
        // The same with the word that it may be written: all of it, with any table or none, and in pieces that it can take.
        Machine m;
        m.who = 0x00300;
        m.topTag = 0xffbe;
        m.sectors = 7814037168;
        m.barAt = 0x41000000;
        m.card[0] = 0x577210ec;
        m.card[0x10] = 0x41000004;
        m.parf.clear(); m.clocks.clear();
        m.port[4] = 0x00100000;                                 // a root port that nobody has opened yet
        m.layout(good);
        if (kind == 1) memset(m.sector(1), 0, 512);             // no table that we know
        if (kind == 2) m.sector(1)[40] ^= 1;                    // a damaged one
        if (kind == 3) m.mdts = 3;                              // 32 KiB at once
        m.mine = {{apfs, 0, m.sectors - 1}};
        m.mineAre = 1;
        Reader r(m);
        assert(!r.visit(0x00300, 0x577210ec, 0x41000000, false, true) && r.own.count == 1 && r.ownedWhy == R::Ours && !r.frees && r.place == 11 && r.used == (kind == 0 || kind == 3 ? 6 : 0));
        assert(r.atOnce == (kind == 3 ? 32768u : 131072u) && r.roomOf(0) == r.atOnce && r.roomOf(20) == 16384);
        auto *data = static_cast<uint8_t *>(m.buffer) + R::dataAt;
        const unsigned n = r.roomOf(0) / 512;
        for (const uint64_t at : {uint64_t(0), uint64_t(567300), m.sectors - n}) {
            for (unsigned i = 0; i < n * 512; ++i) data[i] = uint8_t(i * 7 + (i >> 9) + at);
            assert(!r.write(at, n) && !r.flush());
            memset(data, 0, n * 512);
            assert(!r.read(at, n));
            for (unsigned i = 0; i < n * 512; ++i) assert(data[i] == uint8_t(i * 7 + (i >> 9) + at));
        }
        assert(r.write(m.sectors - 1, 2) == R::Address && r.begin(0, R::Free, 0, 1) == R::Refused && (kind != 3 || r.read(0, n + 1) == R::Address));
        // The cable goes with commands under way: each of them ends once, and nothing more is asked of the disk.
        m.lazy = true;
        for (unsigned i = 0; i < 9; ++i) assert(!r.begin(i, i % 2 ? R::Read : R::Write, 4096 * i, 8));
        m.cut = true;
        const unsigned asked = unsigned(m.commands.size()), portWas = m.port[4] & 0xffff;
        r.gone();
        unsigned ended = 0, i = 0, rc = 0;
        while (r.next(i, rc)) { assert(rc == R::Stuck); ++ended; }
        assert(ended == 9 && !r.under && r.read(0, 1) == R::Stuck && r.why == R::Stuck && m.commands.size() == asked && (m.port[4] & 0xffff) != portWas);
        r.close();
        ++rounds;
    }
    auto ours = [&](Machine &m, const std::vector<Machine::P> &parts) { m.layout(parts); m.mine = {good[2], good[3], good[4]}; };
    run("writes to our own", R::Fine, 11, [&](Machine &m, M6Disk &) { ours(m, good); }, [](Machine &m, Reader &r) {
        // Afterwards nothing goes to the disk any more.
        const auto asked = m.commands.size();
        assert(r.flush() == R::Stuck && r.write(600064, 1) == R::Stuck && r.read(600064, 1) == R::Stuck && m.commands.size() == asked);
    }, [&](Machine &m, Reader &r) {
        assert(r.own.count == 3 && r.ownedWhy == R::Ours);
        auto *data = static_cast<uint8_t *>(m.buffer) + R::dataAt;
        auto fill = [&](unsigned n, unsigned seed) { for (unsigned i = 0; i < n * 512; ++i) data[i] = uint8_t(i * 13 + (i >> 9) * 5 + seed); };
        for (unsigned k = 2; k < 5; ++k) for (unsigned n : {1u, 7u, 8u, 9u, 16u, 17u, 255u, 256u}) for (bool end : {false, true}) for (bool through : {false, true}) {
            const unsigned lba = end ? good[k].last + 1 - n : good[k].first;
            const std::vector<uint8_t> before(m.sector(lba - 1), m.sector(lba - 1) + 512), after(m.sector(lba + n), m.sector(lba + n) + 512);
            const unsigned was = m.through;
            fill(n, k + n);
            assert(!r.write(lba, n, through) && m.through == was + through);
            for (unsigned i = 0; i < n; ++i) assert(!memcmp(m.sector(lba + i), data + i * 512, 512));
            assert(!memcmp(before.data(), m.sector(lba - 1), 512) && !memcmp(after.data(), m.sector(lba + n), 512));
            memset(data, 0, n * 512);
            assert(!r.read(lba, n));
            for (unsigned i = 0; i < n * 512; ++i) assert(data[i] == uint8_t(i * 13 + (i >> 9) * 5 + k + n));
        }
        assert(!r.flush() && m.flushes == 1);
        // Every place where a partition begins or ends, from both sides, in all lengths: written if and only if it is within one of ours.
        const auto asked = m.commands.size();
        unsigned refused = 0;
        for (const auto &part : good) for (uint64_t edge : {uint64_t(part.first), uint64_t(part.last) + 1}) for (int off = -9; off <= 9; ++off) for (unsigned n : {1u, 2u, 8u, 9u, 256u}) {
            const uint64_t lba = edge + off;
            bool inside = false;
            for (unsigned k = 2; k < 5; ++k) inside |= lba >= good[k].first && lba + n - 1 <= good[k].last;
            assert(r.write(lba, n) == (inside ? R::Fine : R::Refused));
            refused += !inside;
        }
        for (uint64_t lba : {0ull, 1ull, 2ull, 33ull, 34ull, 2048ull, 567296ull, 1000215215ull}) assert(r.write(lba, 1) == R::Refused);
        // The whole number of the sector counts, also where only the last check sees it.
        assert(r.ask(1, R::Write, 1, R::dataAt, 600064, 1, 0) == R::Refused && r.ask(1, R::Write, 1, R::dataAt, 600064, 0, 8) == R::Refused);
        assert(r.ask(1, R::Read, 1, R::dataAt, 600064, 0, 8) == R::Refused);
        assert(refused > 700 && m.commands.size() == asked + 6 * 2 * 19 * 5 - refused);
        for (auto [lba, n] : {std::pair<uint64_t, unsigned>{600064, 0}, {600064, 257}, {1000215216, 1}, {~0ull, 1}, {600064 + (1ull << 32), 1}}) assert(r.write(lba, n) == R::Address);
        // An error that the disk does not call final is tried again, three times at most.
        const unsigned done = unsigned(m.commands.size());
        m.refuse = done + 1; m.refuseWith = 6; m.refusals_ = 3;
        assert(!r.write(600064, 8) && m.commands.size() == done + 4 && r.again == 3);
        m.refuse = done + 5; m.refusals_ = 4;
        assert(r.write(600064, 8) == R::Failed && m.commands.size() == done + 8 && !r.why && !r.flush() && r.again == 6);
    });
    // 27.3-0.2.5: several commands at once, on a disk that ends them in any order.
    struct Size { unsigned big, small; };
    for (Size size : {Size{12, 30}, {5, 22}, {1, 6}}) run("lanes", R::Fine, 11, [&, size](Machine &m, M6Disk &) { ours(m, good); m.big = size.big; m.small = size.small; }, [](Machine &, Reader &r) { assert(r.stopped == 1 && !r.holds && !r.under); },
                                             [&, size](Machine &m, Reader &r) {
        const unsigned lanes = size.big + size.small;
        m.lazy = true;
        auto lane = [&](unsigned i) { return static_cast<uint8_t *>(m.buffer) + r.dataOf(i); };
        // The lanes lie behind each other, up to the end of the buffer.
        assert(r.laneCount() == lanes && r.dataOf(0) == R::dataAt && r.dataOf(lanes - 1) + r.roomOf(lanes - 1) == r.extent() && r.extent() == m.extent());
        for (unsigned i = 1; i < lanes; ++i) assert(r.dataOf(i) == r.dataOf(i - 1) + r.roomOf(i - 1) && r.listOf(i) >= r.listOf(i - 1) + (r.roomOf(i - 1) / 4096 - 1) * 8 && r.listOf(i) + (r.roomOf(i) / 4096 - 1) * 8 <= 6 * 4096);
        const unsigned at = good[4].first;
        std::vector<unsigned> busy(lanes), ended;
        for (unsigned round = 0; round < 40; ++round) {
            const bool writes = round & 1;
            for (unsigned i = 0; i < lanes; ++i) {
                const unsigned most = r.roomOf(i) / 512, n = 1 + (round * 37 + i * 91) % most;
                if (writes) for (unsigned b = 0; b < n * 512; ++b) lane(i)[b] = uint8_t(round + i * 7 + b / 5);
                assert(r.begin(i, R::Read, at, most + 1) == R::Address);    // more than the lane has room for
                assert(!r.begin(i, writes ? unsigned(R::Write) : unsigned(R::Read), at + i * 300, n));
                busy[i] = n;
                assert(r.begin(i, R::Read, at, 1) == R::Refused);       // the lane is taken
            }
            assert(r.under == lanes && r.begin(lanes, R::Read, at, 1) == R::Refused && r.read(at, 1) == R::Refused);
            for (unsigned left = lanes, i, rc; left;) {
                if (!r.next(i, rc)) { m.pause(5); continue; }
                assert(!rc && i < lanes && busy[i]);
                for (unsigned k = 0; k < busy[i]; ++k) assert(!memcmp(m.sector(at + i * 300 + k), lane(i) + k * 512, 512));
                busy[i] = 0;
                --left;
                ended.push_back(i);
            }
            unsigned i, rc;
            assert(!r.under && !r.next(i, rc));
        }
        bool other = false;
        for (unsigned k = 1; k < ended.size(); ++k) other |= ended[k] < ended[k - 1] && ended[k];
        assert(m.deep * 2 >= lanes && other);
        // Nothing gets past the last check in any lane, and a command has no more pages than its lane.
        for (unsigned i = 0; i < lanes; ++i) assert(r.begin(i, R::Write, good[1].first, 1) == R::Refused && r.begin(i, R::Write, good[4].last, 2) == R::Refused && r.begin(i, 9, at, 1) == R::Refused && !r.under);
        assert(r.ask(1, R::Read, 1, R::dataAt + 4096, at, 0, 15, 2) == R::Refused && r.ask(1, R::Read, 1, r.extent(), at, 0, 0, 1) == R::Refused);
    });
    // The disk goes silent with all lanes taken: each ends once, with the reason, and the disk is kept out of the memory.
    // 27.3-0.8.1: places that are free. As with writes, exactly what is within one of ours passes, and one wrong place on the list stops all of it.
    for (bool knows : {true, false}) run(knows ? "free places" : "a disk that cannot be told", R::Fine, 11, [&](Machine &m, M6Disk &) { ours(m, good); m.knowsFree = knows; }, {}, [&](Machine &m, Reader &r) {
        auto *list = static_cast<uint8_t *>(m.buffer) + R::dataAt;
        assert(r.frees == knows);
        const auto free = [&](std::vector<std::pair<uint64_t, uint64_t>> places) {
            for (unsigned i = 0; i < places.size(); ++i) R::range(list, i, places[i].first, places[i].second);
            const size_t asked = m.commands.size();
            const unsigned rc = r.begin(0, R::Free, 0, unsigned(places.size()));
            assert(m.commands.size() == asked + !rc);
            unsigned i = 9, end = 9;
            if (!rc) assert(r.next(i, end) && !i && !end);
            return rc;
        };
        if (!knows) return assert(free({{good[4].first, 8}}) == R::Refused);
        unsigned refused = 0;
        for (const auto &part : good) for (uint64_t edge : {uint64_t(part.first), uint64_t(part.last) + 1}) for (int off = -9; off <= 9; ++off) for (uint64_t n : {1ull, 8ull, 9ull, 4096ull, 0xffffffffull}) {
            const uint64_t lba = edge + off;
            bool inside = false;
            for (unsigned k = 2; k < 5; ++k) inside |= lba >= good[k].first && lba + n - 1 <= good[k].last;
            assert(free({{lba, n}}) == (inside ? R::Fine : R::Refused));
            assert(free({{good[4].first + 64, 8}, {lba, n}, {good[4].first + 640, 8}}) == (inside ? R::Fine : R::Refused));
            refused += !inside;
        }
        assert(refused > 100);
        // A whole list, the whole of a partition, nothing, too many, and the numbers that go around.
        std::vector<std::pair<uint64_t, uint64_t>> many;
        for (unsigned i = 0; i < 256; ++i) many.push_back({good[4].first + 100 * i, 1 + i % 90});
        const uint64_t was = m.freed;
        assert(!free(many) && m.freed > was && !free({{good[4].first, good[4].last - good[4].first + 1}}));
        many.push_back({good[4].first, 1});
        assert(free(many) == R::Address && free({}) == R::Address && free({{good[4].first, 0}}) == R::Refused);
        assert(free({{good[4].first + (1ull << 32), 1}}) == R::Refused && free({{~0ull, 1}}) == R::Refused && free({{0, ~0u}}) == R::Refused);
        list[0] = 1;            // an attribute that nobody has asked for
        assert(r.begin(0, R::Free, 0, 1) == R::Refused);
    });
    // The kernel has crashed with commands under way: they end, and then its last words go to our own partition and nowhere else.
    run("last words", R::Fine, 11, [&](Machine &m, M6Disk &) { ours(m, good); }, {}, [&](Machine &m, Reader &r) {
        m.lazy = true;
        for (unsigned i = 0; i < 20; ++i) assert(!r.begin(i, i % 3 ? R::Read : R::Write, good[4].first + 256 * i, i < m.big ? 256 : 32));
        auto *data = static_cast<uint8_t *>(m.buffer) + R::dataAt;
        assert(!r.last(4096, 8, 1000000) && !r.last(good[1].first, 8, 1000000) && !r.last(good[4].last, 2, 1000000) && !r.last(good[2].first, 257, 1000000) && !r.last(good[2].first, 0, 1000000));
        const size_t asked = m.commands.size();
        for (unsigned n : {256u, 8u}) {
            // What a command under way still writes there must not be what is written.
            assert(r.settle(60000000) && !r.queue[1].open);
            memset(data, int(n), n * 512);
            assert(r.last(good[2].first + 4096 + n, n, 60000000));
            for (unsigned i = 0; i < n; ++i) assert(m.sector(good[2].first + 4096 + n + i)[17] == uint8_t(n));
        }
        assert(m.commands.size() == asked + 2 && m.commands.back() == 0x101 && !r.queue[1].open);
        for (unsigned i = 0; i < 20; ++i) if (r.lane[i].busy) r.free(i);
    });
    // The same while the disk is in its light or its deep rest, which begins by itself and ends with the first command: 9 and 44 ms by its maker's word. Nobody sleeps, no interrupt comes and no other
    // processor helps, for none of that is there any more; also with an administrator's question under way, which is left alone.
    for (const unsigned depth : {unsigned(Reader::Light), unsigned(Reader::Deep)}) for (const bool asked : {false, true}) for (const uint64_t wakes : {9000ull, 44000ull, 2900000ull, 3100000ull})
        run("last words of one whose disk rests", R::Fine, 11, [&](Machine &m, M6Disk &) { ours(m, good); }, {}, [&](Machine &m, Reader &r) {
            assert(!r.rest(depth) && m.restOn && (m.restTable[3] != 0) == (depth == Reader::Deep));
            if (asked) { m.lazy = m.told = true; assert(r.askHealth()); }
            m.sleepy = m.stands = true;
            m.wakes = wakes;
            auto *data = static_cast<uint8_t *>(m.buffer) + R::dataAt;
            const uint64_t from = m.us;
            assert(r.settle(2000000) && m.us - from < 1000);                // nothing is under way: no time is lost
            memset(data, 7, 256 * 512);
            const bool good_ = [&] { if (asked) m.told = false; return r.last(good[2].first + 4096, 256, 3000000); }();
            assert(good_ == (wakes < 3000000) && m.us - from >= (good_ ? wakes : 3000000u) && m.us - from < 3200000);
            if (good_) for (unsigned i = 0; i < 256; ++i) assert(m.sector(good[2].first + 4096 + i)[17] == 7);
            // Awake now: the next ones take no time.
            const uint64_t then = m.us;
            if (good_) assert(r.last(good[2].first + 4096 + 256, 256, 3000000) && m.us - then < 1000);
            m.stands = m.sleepy = false; m.lazy = m.told = false; m.wakeAt = 0;
            while (!m.pending.empty()) m.end(0);
        });
    for (unsigned k : {0u, 5u, 41u}) run("silent under load", R::Fine, 11, [&](Machine &m, M6Disk &) { ours(m, good); }, [](Machine &m, Reader &r) { assert(r.why == R::Silent && r.stopped == 2 && !r.holds && !(m.card[4] & 4)); },
                                         [&, k](Machine &m, Reader &r) {
        m.silentFrom = unsigned(m.commands.size()) + 1 + k;
        for (unsigned i = 0; i < 42; ++i) assert(!r.begin(i, R::Read, good[4].first + i, 1));
        unsigned good_ = 0, bad = 0;
        for (unsigned i, rc; r.under;) { if (r.next(i, rc)) ++(rc ? bad : good_); else m.pause(1000); }
        assert(good_ == k && bad == 42 - k && r.begin(0, R::Read, good[4].first, 1) == R::Silent);
    });
    run("an answer to nothing", R::Fine, 11, [&](Machine &m, M6Disk &) { ours(m, good); }, [](Machine &, Reader &r) { assert(r.why == R::Mixed && !r.holds); }, [&](Machine &m, Reader &r) {
        m.wrongId = unsigned(m.commands.size()) + 3;
        for (unsigned i = 0; i < 6; ++i) assert(!r.begin(i, R::Read, good[4].first + i, 1));
        unsigned ends = 0;
        for (unsigned i, rc; r.next(i, rc);) ++ends;
        assert(ends == 6 && !r.under);
    });
    // The system's requests, 400 of them and all over each other, with commands that fail for now: what is read and what is left is as if
    // each had been done alone, one after the other. HOW: no helpers; helpers that do their jobs at any time and in any order; three threads.
    enum How { None, Late, Threads };
    for (unsigned seed = 1; seed <= 12; ++seed) for (How how : {None, Late, Threads}) for (Size size : {Size{12, 30}, {1, 6}})
        run("requests", R::Fine, 11, [&](Machine &m, M6Disk &) { ours(m, good); m.big = size.big; m.small = size.small; m.dice.seed(seed); }, {}, [&](Machine &m, Reader &r) {
        struct Job : DiskRequest { std::vector<std::pair<uint64_t, uint64_t>> places; std::vector<uint8_t> data, want; std::atomic<unsigned> ends{0}; unsigned ready = 0; bool broken = false; };
        struct Host {
            using Lanes = DiskLanes<Job, Reader, Host>;
            DiskLine<Job> line;
            Machine &m;
            Reader &r;
            How how;
            std::vector<Lanes::Job> late{};
            DiskCrew<Lanes::Job, 16> crew{};        // small, so that there is no room now and then
            std::atomic<unsigned> over_{0}, copies{0};
            std::atomic<bool> stop{false};
            Job *pull() { return line.take(); }
            bool prepare(Job &j) { ++j.ready; return true; }
            uint8_t *lane(unsigned l) { return static_cast<uint8_t *>(m.buffer) + r.dataOf(l); }
            bool hand(const Lanes::Job &j)
            {
                if (how == Threads) return crew.push(j);
                if (how == None || late.size() == 20) return false;
                late.push_back(j);
                return true;
            }
            bool put(Job &j, uint64_t s, unsigned l, unsigned n)
            {
                if (j.kind == Job::Free) { for (unsigned i = 0; i < n; ++i) Reader::range(lane(l), i, j.places[s + i].first, j.places[s + i].second); return !j.broken; }
                ++copies; memcpy(lane(l), &j.data[s * 512], n * 512); return !j.broken || s < 256;
            }
            bool take(Job &j, uint64_t s, unsigned l, unsigned n) { ++copies; memcpy(&j.data[s * 512], lane(l), n * 512); return !j.broken || s < 256; }
            void over(Job &j) { assert(!j.open && j.ready == 1); assert(!j.ends++); ++over_; }
        } host{{}, m, r, how};
        host.crew.begin();
        Host::Lanes queue{r, host};
        std::minstd_rand dice(seed * 77);
        std::vector<std::thread> helpers;
        for (unsigned i = 0; how == Threads && i < 3; ++i) helpers.emplace_back([&] { for (Host::Lanes::Job j; !host.stop;) if (host.crew.pull(j)) queue.run(j); else std::this_thread::yield(); });
        // One step of the driver, and of helpers that take their time.
        auto step = [&](unsigned us) {
            const bool any = queue.step();
            if (!host.late.empty() && dice() % 3) {
                const unsigned k = unsigned(dice() % host.late.size());
                const auto j = host.late[k];
                host.late.erase(host.late.begin() + k);
                queue.run(j);
            }
            if (!any) m.pause(us);
            if (!any && how == Threads) std::this_thread::yield();
        };
        m.lazy = true;
        m.faults = 60;
        const unsigned at = good[3].last - 1500, span = 1500;       // across nothing: the last sectors of one of ours
        std::vector<uint8_t> truth(span * 512);
        std::vector<std::unique_ptr<Job>> jobs;
        unsigned flushes = 0;
        for (unsigned i = 0; i < 400 || host.over_ < jobs.size();) {
            if (i < 400 && dice() % 4 < (seed & 1 ? 1u : 3u)) {
                auto j = std::make_unique<Job>();
                const unsigned what = unsigned(dice() % 20);
                j->kind = what < 9 ? Job::Read : what < 18 ? Job::Write : what < 19 ? Job::Free : Job::Flush;
                if (j->kind == Job::Flush) ++flushes;
                else if (j->kind == Job::Free) {
                    for (j->count = 1 + dice() % 40; j->places.size() < j->count;) {
                        const unsigned from = unsigned(dice() % span), n = unsigned(1 + dice() % 20) , some = n > span - from ? span - from : n;
                        j->places.push_back({at + from, some});
                        memset(&truth[from * 512], 0, some * 512);
                    }
                } else {
                    j->first = dice() % span;
                    j->count = 1 + dice() % (dice() % 3 ? 48 : 1400);
                    if (j->count > span - j->first) j->count = span - j->first;
                    j->through = dice() % 9 == 0;
                    j->data.resize(j->count * 512);
                    if (j->kind == Job::Write) {
                        for (auto &b : j->data) b = uint8_t(dice() >> 3);
                        memcpy(&truth[j->first * 512], j->data.data(), j->data.size());
                    } else j->want.assign(&truth[j->first * 512], &truth[j->first * 512] + j->data.size());
                    j->first += at;
                }
                host.line.add(j.get());
                jobs.push_back(std::move(j));
                ++i;
            }
            step(5);
        }
        // The model ends commands now and then while others are still being given out, so that not every round fills all lanes.
        assert(queue.idle() && !r.under && host.over_ == 400 && m.flushes == flushes && r.again);
        // Overlapping requests wait for each other here, so not every round fills all lanes.
        assert(queue.deepest <= size.big + size.small && queue.deepest >= (size.big > 1 ? 8 : 3));
        assert(how == None ? !queue.handed : queue.handed > 100);
        for (const auto &j : jobs) assert(j->ends == 1 && !j->why && j->good == j->count && (j->kind != Job::Read || j->data == j->want));
        for (unsigned i = 0; i < span; ++i) assert(!memcmp(m.sector(at + i), &truth[i * 512], 512));
        // Requests that go wrong end once, with what is done up to the first fault. Those behind them are served.
        m.faults = 0;
        m.lazy = false;
        auto one = [&](unsigned kind, uint64_t first, uint64_t count) { auto j = std::make_unique<Job>(); j->kind = kind; j->first = first; j->count = count; j->data.resize(count * 512); return j; };
        auto a = one(Job::Read, at, 1000), b = one(Job::Read, at, 8), c = one(Job::Write, good[1].first, 700), d = one(Job::Write, at, 600), e = one(Job::Flush, 0, 0);
        m.refuse = unsigned(m.commands.size()) + 2;     // the second piece of A, for good
        d->broken = true;
        for (Job *j : {a.get(), b.get(), c.get(), d.get(), e.get()}) host.line.add(j);
        while (host.over_ < 405) step(5);
        assert(a->why == R::Failed && a->good == 256 && !b->why && b->good == 8 && c->why == R::Refused && !c->good && d->why == queue.Memory && d->good == 256 && !e->why && queue.idle());
        for (const Job *j : {a.get(), b.get(), c.get(), d.get(), e.get()}) assert(j->ends == 1);
        // The disk is gone: everything that comes ends, and none waits.
        m.silentFrom = unsigned(m.commands.size()) + 1;
        auto f = one(Job::Read, at, 1000), g = one(Job::Flush, 0, 0), h = one(Job::Write, at, 8);
        for (Job *j : {f.get(), g.get(), h.get()}) host.line.add(j);
        while (host.over_ < 408) step(1000);
        assert(f->why == R::Silent && !f->good && g->why == R::Silent && h->why == R::Silent && queue.idle());
        host.stop = true;
        for (auto &t : helpers) t.join();
    });
    {
        // The helpers' jobs: each is taken once, by one of them, and none is lost, also when there is no room now and then.
        static DiskCrew<unsigned, 8> crew;
        crew.begin();
        assert(crew.empty());
        for (unsigned i = 0; i < 8; ++i) assert(crew.push(i));
        unsigned got = 0;
        assert(!crew.push(8) && !crew.empty());
        for (unsigned i = 0; i < 8; ++i) assert(crew.pull(got) && got == i);
        assert(!crew.pull(got) && crew.empty());
        constexpr unsigned all = 200000;
        static std::atomic<uint8_t> seen[all];
        std::atomic<unsigned> done{0};
        std::vector<std::thread> takers;
        for (unsigned t = 0; t < 3; ++t) takers.emplace_back([&] { for (unsigned j; done < all;) if (crew.pull(j)) { assert(!seen[j]++); ++done; } else std::this_thread::yield(); });
        for (unsigned i = 0; i < all;) if (crew.push(i)) ++i; else std::this_thread::yield();
        for (auto &t : takers) t.join();
        for (auto &n : seen) assert(n == 1);
    }
    struct { const char *name; unsigned why; std::vector<Machine::P> parts; } wrong[] = {
        {"no partition of ours", R::NoneOfOurs, {good[0], good[1], good[5]}},
        {"somebody's APFS alone", R::NoneOfOurs, {good[0], good[4]}},
        {"no iSC", R::Incomplete, {good[0], good[2], good[4]}},
        {"no APFS", R::Incomplete, {good[0], good[2], good[3]}},
        {"two of APFS", R::Incomplete, {good[0], good[2], good[3], good[4], {apfs, 318294016, 1000213503}}},
        {"two of ours", R::Incomplete, {good[2], good[3], good[4], {boot, 318294016, 1000213503}}},
        {"Windows over the end", R::Overlaps, {good[0], {windows, 567296, 600064}, good[2], good[3], good[4]}},
        {"Windows within", R::Overlaps, {good[2], good[3], good[4], {windows, 4000000, 4000007}}},
        {"ours over ours", R::Overlaps, {good[2], {isc, 2697215 - 7, 3721215}, good[4]}},
        {"not on a page", R::Shape, {{boot, 600065, 2697215}, good[3], good[4]}},
        {"not whole pages", R::Shape, {good[2], good[3], {apfs, 3721216, 318294014}}},
        {"over the table", R::Shape, {{boot, 32, 2697215}, good[3], good[4]}},
        {"over the second table", R::Shape, {good[2], good[3], {apfs, 3721216, 1000215215}}},
    };
    for (const auto &w : wrong) run(w.name, R::Fine, 11, [&](Machine &m, M6Disk &) { m.layout(w.parts); }, {}, [&](Machine &m, Reader &r) {
        if (r.ownedWhy != w.why) { printf("%s: %u, expected %u\n", w.name, r.ownedWhy, w.why); exit(1); }
        assert(!r.own.count);
        for (const auto &part : good) assert(r.write(part.first, 1) == R::Refused && r.write(part.last, 1) == R::Refused);
        assert(r.flush() == R::Refused);
        for (unsigned c : m.commands) assert(c != 0x100 && c != 0x101);
    });
    {
        using Q = DiskRequest;
        const DiskOwn none{}, own{{{40, 10}, {50, 10}, {80, 20}}, 3};
        for (unsigned kind : {unsigned(Q::Read), unsigned(Q::Write), 7u}) for (uint64_t first : {0ull, 39ull, 40ull, 49ull, 50ull, 59ull, 60ull, 79ull, 80ull, 99ull, 100ull, ~0ull}) for (uint64_t n : {0ull, 1ull, 10ull, 11ull, 20ull, 100ull, ~0ull}) {
            const bool exists = n && first < 100 && n <= 100 - first, within = n && n <= 20 &&
                ((first >= 40 && first + n <= 50) || (first >= 50 && first + n <= 60) || (first >= 80 && first < 100 && first + n <= 100));
            assert(Q::judge(kind, first, n, 100, none) == (!exists ? Q::Outside : kind == Q::Read ? Q::Fine : Q::Foreign));
            assert(Q::judge(kind, first, n, 100, own) == (!exists ? Q::Outside : kind == Q::Read || (kind == Q::Write && within) ? Q::Fine : Q::Foreign));
        }
        assert(Q::judge(Q::Flush, 0, 0, 100, none) == Q::Fine && !own.holds(45, 0) && own.holds(45, 1));
        Q a{}, b{}, c{};
        DiskLine<Q> line;
        assert(!line.take());
        line.add(&a); line.add(&b); assert(line.take() == &a); line.add(&c);
        assert(line.take() == &b && line.take() == &c && !line.take()); line.add(&a); assert(line.take() == &a && !line.head && !line.tail);
        using W = DiskWait;
        for (uint64_t us : {0ull, 49ull, 50ull, 299ull, 300ull, 1999ull, 2000ull, 30000000ull}) {
            assert(W::how(true, us) == (us < 300 ? W::Spin : us < 2000 ? W::Delay : W::Rest));      // never asleep while the disk works
            assert(W::how(false, us) == (us < 50 ? W::Spin : W::Sleep));
        }
        // Free places: a disk that is quick gets all of them, one that is slow has 20 times as long to itself afterwards.
        FreePace pace{};
        assert(pace.may(0));
        pace.took(1000, 3000);
        assert(pace.may(3000));
        pace.took(5000, 7001);
        assert(!pace.may(7001) && !pace.may(7001 + 2001 * 20 - 1) && pace.may(7001 + 2001 * 20));
        uint64_t now = 0, busy = 0;
        for (FreePace slow{}; now < 60000000; now += 100) if (slow.may(now)) { const uint64_t from = now; now += 80000; busy += 80000; slow.took(from, now); }
        assert(busy * 20 < now);
        SmmuTurn turn{};
        assert(turn.take() && !turn.take()); turn.give(SmmuTurn::Disk, 0x1000, 257);
        assert(turn.left == (257 | SmmuTurn::known) && turn.branch[SmmuTurn::Disk] == 0x1000 && turn.take() && !turn.take());
    }
    printf("PASS NvmeDisk.h: %u rounds, and only Identify, the two queues' set-up, its own rest, Read, Flush and writes to our own three partitions reach the disk\n", rounds);
}
