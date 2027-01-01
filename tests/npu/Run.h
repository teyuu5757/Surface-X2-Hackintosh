// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The parts of the driver, put together on the machine of Machine.h as SurfaceNpu.cpp does it, and images like the firmware's (start.cpp, calls.cpp).
#pragma once
#include "Machine.h"
#include "../../drivers/npu/NpuListener.h"
using namespace surface12;
using Dsp = NpuStart<Machine>;
using Link = NpuLink<Machine>;
using Calls = NpuCalls<Machine>;
using Session = NpuSession<Machine>;
using Begin = NpuBegin<Machine>;

static const Kind npu{"cdsp", 37, 18, 432, 94, 601, 5, 6, {0x2400, 0x2000}, 0x8d900000, 0x91900000, 4u << 20, {"cx.lvl", "mxc.lvl", "nsp.lvl"}, 2, "CO0"};
[[maybe_unused]] static const Kind audio{"adsp", 36, 1, 429, 443, 423, 2, 3, {0x1000, 0x1000}, 0x89e00000, 0x8d800000, 0x3a00000, {"lcx.lvl", "lmx.lvl"}, 0, "LP0"};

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
[[maybe_unused]] static std::vector<uint8_t> whole(const char *path)
{
    std::vector<uint8_t> f;
    FILE *h = fopen(path, "rb");
    assert(h);
    uint8_t part[65536];
    for (size_t n; (n = fread(part, 1, sizeof part, h)) > 0;) f.insert(f.end(), part, part + n);
    fclose(h);
    return f;
}
[[maybe_unused]] static void images(Machine &m) { m.file[0] = image(uint32_t(m.kind.treeAt), 0x20000); m.file[1] = image(uint32_t(m.kind.at), m.kind.bytes); }

struct Run {
    Machine &m;
    Dsp dsp{m};
    Link link{dsp};
    Calls calls{link};
    NpuSpace<Machine> space{m};
    std::vector<uint32_t> words = std::vector<uint32_t>(16384);
    NpuAbilities can{};
    int32_t result = 0;
    std::string steps;
    Machine::Memory tables;
    Machine::Pages memory;
    uint64_t memoryAt = 0;
    NpuSlot slot{};
    Dsp::Stream own;
    static constexpr uint32_t room = 128 * 1024;
    explicit Run(Machine &machine) : m(machine), tables(m.memory(Dsp::tablePages * 4096)), memory(m.pages(room, true)),
        own(dsp.registers, reinterpret_cast<volatile uint64_t *>(tables.data), tables.at, Dsp::tablePages) { Machine::Gate::machine = &m; }
    ~Run() { space.close(); memory.drop(); }
    int go()
    {
        int rc = Begin::run(dsp, link, own, words.data(), [](void *s, const char *w) { *static_cast<std::string *>(s) += std::string(w) + " "; }, &steps);
        assert(!m.held && !m.shown[0] && !m.shown[1]);      // its places are not the kernel's to look at any more
        if (!rc && !(rc = space.open(1)) && !(rc = space.put(memory, room, memoryAt))) {
            slot.data = memory.data; slot.at = memoryAt; slot.bytes = room;
            rc = can.ask(calls, slot, result);
        }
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
