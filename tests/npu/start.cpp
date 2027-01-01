// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The NPU of the X2 is loaded, started, linked and asked what it can do (drivers/npu) on the machine of Machine.h. Every step may fail; then the right
// reason comes, and what can be taken back is. The audio processor goes the same way with its own numbers, for both share AdspStart.h. With two
// files as arguments (the device tree and the firmware of the NPU) the real images are taken apart and put in their places as well.
#include "Run.h"

int main(int argc, char **argv)
{
    unsigned cases = 0;
    for (const bool opens : {true, false}) {
        Machine m(npu);
        images(m);
        m.opens = opens;
        Run r(m);
        const int rc = r.go();
        if (rc) printf("%d: %s", rc, m.said.c_str());
        assert(!rc && r.steps == "prep tree strt link " && r.dsp.running && m.answered == 1 && !r.calls.odd);
        assert(r.can.words[0] == 0 && r.can.words[NpuAbilities::Unsigned] == 1 && r.can.words[NpuAbilities::Generation] == 0x81 && r.can.words[NpuAbilities::Vectors128] == 4 && r.can.words[NpuAbilities::VtcmPage] == 4u << 20 &&
               r.can.words[NpuAbilities::VtcmCount] == 2 && r.can.words[NpuAbilities::MatrixDepth] == 1 && r.can.words[NpuAbilities::MatrixSpatial] == 1 && r.can.words[255] == 0x12345678);
        // It votes for itself, and ours are gone, but for the two rails that others need.
        assert(m.handed && !r.dsp.voted && m.dark() && m.votes["cx.lvl"] == 1 && m.votes["mxc.lvl"] == 1 && !m.votes["nsp.lvl"] && m.on);
        // Four banks and entries at the most that are not free any more: itself and session 1.
        unsigned entries = 0;
        for (unsigned i = 0; i < 64; ++i) entries += m.reg[Machine::Smmu][0x800 + 4 * i] >> 31;
        assert(entries == 4 && r.own.bank != r.space.way.bank && r.own.tag != r.space.way.tag);
        const uint64_t at = r.memoryAt & 0xffffffff;
        assert(r.memoryAt >> 56 == 1 && m.walk(0x2401, at) && !m.walk(0x2402, at) && !m.walk(0x1962, at) && !m.walk(0x2401, at + Run::room) && !m.walk(0x2401, at - 1));
        assert(m.used <= 2u << 20);
        // Again and again: every call has a mark of its own.
        for (unsigned i = 0; i < 300; ++i) { r.can.words[6] = 0; assert(!r.can.ask(r.calls, r.slot, r.result) && r.can.words[6] == 0x81); }
        assert(m.answered == 301 && !r.calls.odd && !r.calls.look());
        // A processor that stops later is noticed.
        m.state(1);
        m.startedAt = m.now;            // it says nothing else any more
        assert(r.calls.look() == Stopped);
        ++cases;
    }
    // Another start on the same machine finds what the last one left in the shared memory, and is not misled by it.
    {
        Machine m(npu);
        images(m);
        { Run r(m); assert(!r.go()); }
        for (unsigned i = 0; i < 64; ++i) m.reg[Machine::Smmu][0x800 + 4 * i] = 0;
        m.started[0] = m.started[1] = m.linked = m.handed = false;
        m.votes.clear();
        m.broken = "late";
        Run r(m);
        assert(r.go() == Begin::Late);
        ++cases;
    }
    static const struct { const char *what; int why; } breaks[] = {
        {"mutex", 2}, {"tell", 5}, {"votes", 5}, {"addresses", Begin::NoPlace}, {"tree header", 1}, {"place", 2}, {"rights", Begin::NoRights}, {"odd rights", 2}, {"bank", 3},
        {"tree start", 1}, {"header", 1}, {"start", 1}, {"fatal", Begin::Died}, {"late", Begin::Late}, {"queue", NoQueues}, {"channel", NoChannel},
        {"silent", TooLate}, {"refuse", Refused}, {"dies", Stopped}, {"garbage", Broken}};
    for (const auto &c : breaks) {
        Machine m(npu);
        images(m);
        m.broken = c.what;
        Run r(m);
        const int rc = r.go();
        if (rc != c.why) printf("%s: %d, not %d: %s\n", c.what, rc, c.why, m.said.c_str());
        assert(rc == c.why);
        assert(r.dsp.running == (rc <= -801));
        if (c.why == Refused) assert(uint32_t(r.result) == 0x80000414);
        // Nothing more is asked of one that owes an answer, for it may still write to that memory.
        if (c.why == TooLate) assert(r.calls.left == 1 && r.slot.busy && r.can.ask(r.calls, r.slot, r.result) == InUse);
        if (c.why == Begin::Died) { char t[40]; r.dsp.reason(t, sizeof t); assert(!strcmp(t, "a test of the end")); }
        r.clean();
        // And then it works.
        if (!r.dsp.running && strcmp(c.what, "mutex")) {
            m.broken = "";
            m.linked = m.handed = false;
            memset(r.tables.data ? const_cast<uint8_t *>(r.tables.data) : nullptr, 0, r.tables.bytes);
            r.own.used = 1;
            assert(!r.go());
        }
        ++cases;
    }
    // Answers of somebody else, and that a program has ended, are not taken for ours; the table of what it may reach may be longer than expected.
    for (const char *what : {"stray", "long rights"}) {
        Machine m(npu);
        images(m);
        m.broken = what;
        Run r(m);
        assert(!r.go() && r.calls.odd == (what[0] == 's') && r.can.words[6] == 0x81);
        ++cases;
    }
    // A file that ends too early or is none, no memory left, and sessions that there are not (9 belongs to the secure world).
    { Machine m(npu); images(m); m.file[1].resize(0x5000); Run r(m); assert(r.go() == 3); r.clean(); ++cases; }
    { Machine m(npu); images(m); m.file[1][0] = 0; Run r(m); assert(r.go() == 3); r.clean(); ++cases; }
    { Machine m(npu); images(m); Run r(m); m.poolBytes = m.used + 16384; assert(r.go()); r.clean(); ++cases; }
    { Machine m(npu); Machine::Gate::machine = &m; for (unsigned n : {0u, 9u, 10u, 11u, 15u}) { NpuSpace<Machine> s{m}; assert(s.open(n) == Bad); } ++cases; }
    // The audio processor, as SoundEngine.h starts it.
    {
        Machine m(audio);
        images(m);
        using Audio = surface8::AdspStart<Machine>;
        Audio dsp{m};
        std::vector<uint32_t> words(16384);
        const auto tables = m.memory(Audio::tablePages * 4096);
        Audio::Stream own(dsp.registers, reinterpret_cast<volatile uint64_t *>(tables.data), tables.at, Audio::tablePages);
        m.shown[0] = m.shown[1] = true;         // its places stay the kernel's
        assert(!dsp.prepare() && m.powered() && !dsp.load(0));
        const unsigned have = dsp.wants(1, words.data(), 16384);
        assert(have && !dsp.allow(own, words.data(), have) && !dsp.go(0) && !dsp.load(1) && !dsp.go(1));
        uint32_t state = 0;
        for (unsigned i = 0; i < 500 && (state & 7) != 6; ++i) { state = dsp.look(); m.pause(10000); }
        assert((state & 7) == 6 && dsp.vote(false) && m.dark() && !m.votes["lcx.lvl"] && !m.votes["lmx.lvl"] && m.votes["xo.lvl"] == 3);
        dsp.stop();
        assert(!m.started[0] && !m.started[1] && !m.on);
        ++cases;
    }
    if (argc == 3) {
        Kind real = npu;
        real.bytes = 0x4000000;
        Machine m(real);
        m.file[0] = whole(argv[1]);
        m.file[1] = whole(argv[2]);
        Run r(m);
        const int rc = r.go();
        if (rc) printf("%d: %s", rc, m.said.c_str());
        assert(!rc && r.can.words[6] == 0x81);
        for (unsigned i = 0; i < 2; ++i)
            printf("%s: %zu bytes, %u pieces, %#llx to %#llx, %u of %u pages of tables\n", i ? "the firmware" : "the device tree", m.file[i].size(), r.dsp.image[i].count,
                   (unsigned long long)r.dsp.image[i].min_address, (unsigned long long)r.dsp.image[i].max_address, r.own.used, r.own.pages);
        ++cases;
    }
    printf("PASS: %u cases\n", cases);
}
