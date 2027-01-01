// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#include "../../platform/acpi/AdrenoProbe.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-gpu/NativeAdrenoABI.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>

using Bytes = std::vector<unsigned char>;

static void put(Bytes &b, unsigned at, unsigned v)
{
    for (unsigned i = 0; i < 4; ++i) b.at(at + i) = v >> (8 * i);
}

static void seal(Bytes &b)
{
    put(b, 4, b.size());
    b[9] = 0;
    unsigned sum = 0;
    for (auto x : b) sum += x;
    b[9] = -sum;
}

static void resources()
{
    // Synthetic, short-form DeviceOp with one Memory32Fixed and one IRQ.
    Bytes d(36);
    memcpy(d.data(), "DSDT", 4);
    d.insert(d.end(), {0x5b, 0x82, 0, 'G','P','U','0',
        8,'G','H','I','D',13,'Q','C','O','M','0','F','3','6',0,
        8,'G','D','E','P',18,2,0, 8,'G','B','U','F',17,26,10,23,
        0x86,9,0,1,0,0,0xd0,3,0,0,16,0, 0x89,6,0,1,1,76,1,0,0, 0x79,0});
    d[38] = d.size() - 38;
    seal(d);
    M7GpuResources out;
    assert(M7GpuDsdt(d.data(), d.size(), &out));
    assert(out.window == 0x03d00000 && out.irqCount == 1 && out.irq[0] == 332);
    for (unsigned n = 36; n < d.size(); ++n) {
        Bytes cut(d.begin(), d.begin() + n);
        seal(cut);
        assert(!M7GpuDsdt(cut.data(), cut.size(), &out) && !out.window);
    }
    auto bad = d;
    put(bad, bad.size() - 19, 0xae00000); // Display aperture alone.
    seal(bad);
    assert(!M7GpuDsdt(bad.data(), bad.size(), &out));
    bad = d;
    bad.insert(bad.end(), d.begin() + 36, d.end());
    seal(bad);
    assert(!M7GpuDsdt(bad.data(), bad.size(), &out));
    d[9]++;
    assert(!M7GpuDsdt(d.data(), d.size(), &out));
}

static void streams()
{
    constexpr unsigned gpu = 48, map = gpu + 40, mmu = map + 80;
    Bytes b(mmu + 76);
    memcpy(b.data(), "IORT", 4);
    put(b, 36, 2);
    put(b, 40, gpu);
    b[gpu] = 1; b[gpu + 1] = mmu - gpu;
    put(b, gpu + 8, 4);
    put(b, gpu + 12, map - gpu);
    memcpy(b.data() + gpu + 29, "\\_SB.GPU0", 10);
    b[mmu] = 3; b[mmu + 1] = 76;
    put(b, mmu + 16, 0x03da0000);
    put(b, mmu + 24, 0x40000);
    put(b, mmu + 32, 3);
    unsigned pos = map;
    for (auto pair : {std::pair{0x3030060,5}, {0x3030000,0}, {0x3030080,1}, {0x3030040,4}}) {
        put(b, pos, pair.first);
        put(b, pos + 8, pair.second);
        put(b, pos + 12, mmu);
        pos += 20;
    }
    seal(b);
    assert(M7GpuStreams(b.data(), b.size()) == M7_GPU_STREAMS);
    auto display=b;
    put(display,mmu+16,0x15000000);put(display,mmu+24,0x100000);
    for (unsigned i=0;i<2;i++) {
        put(display,map+20*i,0x30000+i);put(display,map+20*i+8,0x1de0+i*2);
    }
    seal(display);
    assert(M7DisplayStreams(display.data(),display.size())==3);
    for (auto pair:{std::pair{mmu+16,0x15400000u},{mmu+24,0x40000u},
                    {map+20,0x30000u},{map+8,0x1de1u},{map+12,mmu+1},{map+48,0x1de2u}}) {
        auto wrong=display;
        put(wrong,pair.first,pair.second);seal(wrong);
        assert(M7DisplayStreams(wrong.data(),wrong.size())!=3);
    }
    for (unsigned n = 36; n < b.size(); ++n) {
        Bytes cut(b.begin(), b.begin() + n);
        seal(cut);
        assert(!M7GpuStreams(cut.data(), cut.size()));
    }
    auto reject = [&](unsigned where, unsigned value) {
        auto bad = b;
        put(bad, where, value);
        seal(bad);
        assert(M7GpuStreams(bad.data(), bad.size()) != M7_GPU_STREAMS);
    };
    reject(mmu, 4 | (76 << 8)); // SMMUv3
    reject(mmu + 16, 0x15000000);
    reject(mmu + 24, 0x100000);
    reject(mmu + 32, 2);
    reject(gpu + 8, ~0u);
    reject(gpu + 12, 0);
    reject(gpu + 37, '1');
    reject(map, 0x3030061);
    reject(map + 12, mmu + 1);
    reject(map + 16, 1);
    reject(map + 60, 0x3030000);
    reject(map + 64, 1); // This range also covers SID 5.
    reject(map + 68, 1);
    reject(map + 64, ~0u);
    b[9]++;
    assert(!M7GpuStreams(b.data(), b.size()));
}

static void geometry()
{
    // Only the geometry fields of the existing ABI are exercised here.
    NativeAdrenoAbiDeviceInfo info{};
    for (unsigned m = 0; m < 256; ++m) {
        info.chip_id = M7GpuGeometry(0x44060000, m, &info.gmem_bytes);
        if (!m || m > 7) {
            assert(!info.chip_id && !info.gmem_bytes);
            continue;
        }
        unsigned slices = __builtin_popcount(m);
        assert(info.chip_id == 0x44060000 + slices * 16);
        assert(info.gmem_bytes == 16515072 / 3 * slices);
    }
    for (unsigned family : {0x43050c01u, 0x44070001u, 0x44060030u, ~0u})
        assert(!M7GpuGeometry(family, 7, &info.gmem_bytes) && !info.gmem_bytes);
}

static Bytes readTable(const char *file)
{
    std::ifstream in(file, std::ios::binary | std::ios::ate);
    auto n = in.tellg();
    if (n < 36 || n > 1024 * 1024) return {};
    Bytes b(n);
    if (!in.seekg(0).read(reinterpret_cast<char *>(b.data()), n)) return {};
    return b;
}

int main(int argc, char **argv)
{
    if (argc == 1) {
        resources();
        streams();
        geometry();
        return 0;
    }
    if (argc != 3) return 2;
    auto d = readTable(argv[1]), i = readTable(argv[2]);
    M7GpuResources out;
    int dsdt = M7GpuDsdt(d.data(), d.size(), &out);
    unsigned mask = M7GpuStreams(i.data(), i.size());
    printf("dsdt_match=%d aperture=%#x irq_count=%u", dsdt, out.window, out.irqCount);
    for (unsigned k = 0; k < out.irqCount; ++k) printf(" gsiv%u=%u", k, out.irq[k]);
    printf(" iort_valid=%d sid_mask=%#x\n", M7GpuTable(i.data(), i.size(), "IORT"), mask);
    unsigned display=M7DisplayStreams(i.data(),i.size());
    printf("APPS MMU-500 display mask=%u\n",display);
    return dsdt && mask == M7_GPU_STREAMS && display==3 ? 0 : 1;
}
