// SPDX-License-Identifier: MIT
// The NPU of the X2 is loaded, started, linked and asked what it can do (drivers/npu) on the machine of Machine.h. Every step may fail; then the right
// reason comes, and what can be taken back is. The audio processor goes the same way with its own numbers, for both share AdspStart.h. With two
// files as arguments (the device tree and the firmware of the NPU) the real images are taken apart and put in their places as well.
#include "Machine.h"
#include "../../drivers/npu/NpuLink.h"
using namespace surface12;
using Dsp = NpuStart<Machine>;
using Link = NpuLink<Machine>;
using Begin = NpuBegin<Machine>;
using Audio = surface8::AdspStart<Machine>;

static const Kind npu{"cdsp", 37, 18, 432, 94, 601, 5, 6, {0x2400, 0x2000}, 0x8d900000, 0x91900000, 4u << 20, {"cx.lvl", "mxc.lvl", "nsp.lvl"}, 2, "CO0"};
static const Kind audio{"adsp", 36, 1, 429, 443, 423, 2, 3, {0x1000, 0x1000}, 0x89e00000, 0x8d800000, 0x3a00000, {"lcx.lvl", "lmx.lvl"}, 0, "LP0"};

// An image: its headers, the hashes, a program, data with zeros behind it, only zeros.
static std::vector<uint8_t> image(uint32_t at, uint32_t bytes)
{
    const uint32_t head = 52 + 5 * 32, code = 0x5000, data = 0x1230;
    const uint32_t rows[5][6] = {{0, 0, 0, head, 0, 0x7000000}, {0, head, 0, 0x300, 0x300, 0x2000000}, {1, 0x1000, at, code, code, 0x8000005},
                                 {1, 0x7000, at + 0x8000, data, 0x4000, 0x8000006}, {1, 0x9000, at + 0x10000, 0, bytes - 0x10000, 0x8000006}};
    std::vector<uint8_t> f(0x9000);
    for (size_t i = head; i < f.size(); ++i) f[i] = uint8_t(i * 31 + (i >> 9) + at);
    memcpy(&f[0], "\x7f" "ELF\1\1\1", 7);
    Machine::put16(f, 16, 2); Machine::put16(f, 18, 164); Machine::put32(f, 24, at); Machine::put32(f, 28, 52); Machine::put16(f, 42, 32); Machine::put16(f, 44, 5);
    for (unsigned i = 0; i < 5; ++i) {
        const uint32_t v[8] = {rows[i][0], rows[i][1], rows[i][2], rows[i][2], rows[i][3], rows[i][4], rows[i][5], 4096};
        for (unsigned k = 0; k < 8; ++k) Machine::put32(f, 52 + 32 * i + 4 * k, v[k]);
    }
    return f;
}
static std::vector<uint8_t> whole(const char *path)
{
    std::vector<uint8_t> f;
    FILE *h = fopen(path, "rb");
    assert(h);
    uint8_t part[65536];
    for (size_t n; (n = fread(part, 1, sizeof part, h)) > 0;) f.insert(f.end(), part, part + n);
    fclose(h);
    return f;
}
static void images(Machine &m) { m.file[0] = image(uint32_t(m.kind.treeAt), 0x20000); m.file[1] = image(uint32_t(m.kind.at), m.kind.bytes); }

struct Run {
    Machine &m;
    Dsp dsp{m};
    Link talk{dsp};
    std::vector<uint32_t> words = std::vector<uint32_t>(16384);
    uint32_t can[Link::Abilities] = {};
    int32_t result = 0;
    std::string steps;
    Machine::Memory tables, few, memory;
    Dsp::Stream own, mine;
    explicit Run(Machine &machine) : m(machine), tables(m.memory(Dsp::tablePages * 4096)), few(m.memory(Link::sessionPages * 4096)), memory(m.memory(Link::room)),
        own(dsp.registers, reinterpret_cast<volatile uint64_t *>(tables.data), tables.at, Dsp::tablePages),
        mine(dsp.registers, reinterpret_cast<volatile uint64_t *>(few.data), few.at, Link::sessionPages) {}
    int go()
    {
        const int rc = Begin::run(dsp, talk, own, mine, memory, words.data(), can, &result, [](void *s, const char *w) { *static_cast<std::string *>(s) += std::string(w) + " "; }, &steps);
        assert(!m.held && !m.shown[0] && !m.shown[1]);      // its places are not the kernel's to look at any more
        return rc;
    }
    // What the driver does after a start that failed.
    void clean()
    {
        if (dsp.running) return;
        dsp.stop();
        assert(!dsp.loaded[0] && !dsp.loaded[1]);
        m.alone(true); own.close(); m.alone(false);
        for (unsigned i = 0; i < 64; ++i) assert(!(m.reg[Machine::Smmu][0x800 + 4 * i] >> 31));
        assert(m.dark() && !m.on);
    }
};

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
        assert(!rc && r.steps == "prep tree strt link asks " && r.dsp.running && m.answered == 1 && !r.talk.odd);
        assert(r.can[0] == 0 && r.can[Link::Unsigned] == 1 && r.can[Link::Generation] == 0x81 && r.can[Link::Vectors128] == 4 && r.can[Link::VtcmPage] == 4u << 20 &&
               r.can[Link::VtcmCount] == 2 && r.can[Link::MatrixDepth] == 1 && r.can[Link::MatrixSpatial] == 1 && r.can[255] == 0x12345678);
        // It votes for itself, and ours are gone, but for the two rails that others need.
        assert(m.handed && !r.dsp.voted && m.dark() && m.votes["cx.lvl"] == 3 && m.votes["mxc.lvl"] == 3 && !m.votes["nsp.lvl"] && m.on);
        // Four banks and entries at the most that are not free any more: itself and session 1.
        unsigned entries = 0;
        for (unsigned i = 0; i < 64; ++i) entries += m.reg[Machine::Smmu][0x800 + 4 * i] >> 31;
        assert(entries == 4 && r.own.bank != r.mine.bank && r.own.tag != r.mine.tag);
        assert(!m.walk(0x2402, Link::at) && !m.walk(0x1962, Link::at) && !m.walk(0x2401, Link::at + Link::room) && !m.walk(0x2401, Link::at - 1));
        assert(m.used <= 2u << 20);
        // Again and again: every call has a mark of its own.
        for (unsigned i = 0; i < 300; ++i) { r.can[6] = 0; assert(!r.talk.abilities(r.can, &r.result) && r.can[6] == 0x81); }
        assert(m.answered == 301 && !r.talk.odd && !r.talk.poll());
        // A processor that stops later is noticed.
        m.state(1);
        m.startedAt = m.now;            // it says nothing else any more
        assert(r.talk.poll() == Link::Stopped);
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
        {"tree start", 1}, {"header", 1}, {"start", 1}, {"fatal", Begin::Died}, {"late", Begin::Late}, {"queue", Link::NoQueues}, {"channel", Link::NoChannel},
        {"silent", Link::TooLate}, {"refuse", Link::Refused}, {"dies", Link::Stopped}, {"garbage", Link::Broken}};
    for (const auto &c : breaks) {
        Machine m(npu);
        images(m);
        m.broken = c.what;
        Run r(m);
        const int rc = r.go();
        if (rc != c.why) printf("%s: %d, not %d: %s\n", c.what, rc, c.why, m.said.c_str());
        assert(rc == c.why);
        assert(r.dsp.running == (rc <= -801));
        if (c.why == Link::Refused) assert(uint32_t(r.result) == 0x80000414);
        // Nothing more is asked of one that owes an answer, for it may still write to that memory.
        if (c.why == Link::TooLate) assert(r.talk.lost && r.talk.abilities(r.can, &r.result) == Link::NoWay);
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
        assert(!r.go() && r.talk.odd == (what[0] == 's') && r.can[6] == 0x81);
        ++cases;
    }
    // A file that ends too early or is none, no memory left, and sessions that there are not (9 belongs to the secure world).
    { Machine m(npu); images(m); m.file[1].resize(0x5000); Run r(m); assert(r.go() == 3); r.clean(); ++cases; }
    { Machine m(npu); images(m); m.file[1][0] = 0; Run r(m); assert(r.go() == 3); r.clean(); ++cases; }
    { Machine m(npu); images(m); Run r(m); m.poolBytes = m.used + 16384; assert(r.go()); r.clean(); ++cases; }
    { Machine m(npu); images(m); Run r(m); for (unsigned n : {0u, 9u, 10u, 11u, 15u}) assert(r.talk.reach(r.mine, n, r.memory) == Link::Bad); ++cases; }
    // The audio processor, as SoundEngine.h starts it.
    {
        Machine m(audio);
        images(m);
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
        assert(!rc && r.can[6] == 0x81);
        for (unsigned i = 0; i < 2; ++i)
            printf("%s: %zu bytes, %u pieces, %#llx to %#llx, %u of %u pages of tables\n", i ? "the firmware" : "the device tree", m.file[i].size(), r.dsp.image[i].count,
                   (unsigned long long)r.dsp.image[i].min_address, (unsigned long long)r.dsp.image[i].max_address, r.own.used, r.own.pages);
        ++cases;
    }
    printf("PASS: %u cases\n", cases);
}
