// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// What a disk behind a tunnel has under it on the Surface: the places of the two root ports (Usb4Pcie.h), and all that the internal disk's board has
// (drivers/storage/DiskBoard.h), of which this one is another. What it may reach in the memory is a buffer of its own and nothing else: it gets a table
// in the SMMU like the internal disk, which is never taken away again, only the disk behind it.
#pragma once
#include "../storage/DiskBoard.h"
#include "Usb4Pcie.h"

namespace {
// The numbers are the caller's here (visit()); NvmeDisk.h asks for them all the same.
struct TunnelMap {
    static constexpr unsigned segment = 0, rid = 0, who = 0;
    static constexpr uint64_t ecam = 0;
    static constexpr bool fenced = true;
    static uint64_t bar(unsigned, unsigned) { return 0; }
};
struct TunnelBoard : DiskBoard {
    using Slot = surface_usb4::Slot;
    static constexpr unsigned most = 4;                 // places in the tree of buses, over the whole time that the system runs
    surface6::Window slot[unsigned(Slot::Count)], registers, smmuPage, eventPage;
    unsigned port = 0;                                  // of the machine
    Piece more[most];
    struct Fence { unsigned who; uint64_t at; bool made; } fence[most]{};
    unsigned fences = 0;
    void (*marks)(const char *) = nullptr;

    // For the root port.
    bool open(Slot s) { return slot[unsigned(s)].data || slot[unsigned(s)].open(surface_usb4::slotAt(port, s), surface_usb4::slotBytes[unsigned(s)].bytes, true); }
    void close(Slot s) { slot[unsigned(s)].close(); }
    uint32_t get(Slot s, unsigned at) const { return slot[unsigned(s)].data ? slot[unsigned(s)].get(at) : UINT32_MAX; }
    void set(Slot s, unsigned at, uint32_t v) { if (slot[unsigned(s)].data) { slot[unsigned(s)].set(at, v); __asm__ volatile("dsb sy" ::: "memory"); } }

    // For the disk. Without the link nothing beyond the root port may be touched: the access would end the machine and not only itself.
    bool linked() const { return get(Slot::Dbi, 0xf48) >> 10 & 1 && slot[unsigned(Slot::Dbi)].data; }
    const surface6::Window *window(A a) const
    {
        switch (a) {
        case A::Port: return &slot[unsigned(Slot::Dbi)];
        case A::Disk: return linked() ? &slot[unsigned(Slot::Config)] : nullptr;
        case A::Registers: return linked() ? &registers : nullptr;
        case A::Smmu: return &smmuPage;
        case A::Events: return &eventPage;
        default: return nullptr;
        }
    }
    bool open(A a, uint64_t at = 0)
    {
        if (a == A::Registers) return registers.open(at, 8192, true);
        if (a == A::Smmu) return smmuPage.data || smmuPage.open(0x15480000, 4096, true);
        if (a == A::Events) return eventPage.data || eventPage.open(0x15490000, 4096, false);
        const auto *w = window(a);
        return w && w->data;
    }
    uint32_t get(A a, unsigned at) const { const auto *w = window(a); return w && w->data ? w->get(at) : UINT32_MAX; }
    uint64_t get64(A a, unsigned at) const { const auto *w = window(a); return w && w->data ? *reinterpret_cast<volatile uint64_t *>(w->data + at) : UINT64_MAX; }
    void set(A a, unsigned at, uint32_t v) { if (const auto *w = window(a); w && w->data) { *reinterpret_cast<volatile uint32_t *>(w->data + at) = v; __asm__ volatile("dsb oshst" ::: "memory"); } }
    void set16(A a, unsigned at, unsigned v) { if (const auto *w = window(a); w && w->data) { *reinterpret_cast<volatile uint16_t *>(w->data + at) = uint16_t(v); __asm__ volatile("dsb sy" ::: "memory"); } }
    bool quiet() const { return !(get(A::Disk, 4) & 4); }
    bool step(unsigned n) const
    {
        const char text[] = {'d', 'i', 's', 'k', ' ', char('0' + n / 10 % 10), char('0' + n % 10), 0};
        if (marks) marks(text);
        return true;
    }
    bool ours(uint64_t at) const
    {
        for (unsigned i = 0; i < fences; ++i) if (fence[i].made && fence[i].at == at) return true;
        return at && turns && (at == turns->branch[surface6::SmmuTurn::Card] || at == turns->branch[surface6::SmmuTurn::Disk]);
    }
    // The table for WHO: 1 there is one from the last time, 0 a new one, -1 no memory.
    int fenceFor(unsigned who)
    {
        if (!buffer) allocate();                        // the buffer, and the memory for the first table
        if (!buffer) return -1;
        for (unsigned i = 0; i < fences; ++i) if (fence[i].made && fence[i].who == who) { tables = more[i].data; tablesAt = more[i].at; return 1; }
        if (fences == most) return -1;
        Piece &p = more[fences];
        if (!fences) p = smmu; else p.allocate(surface6::NvmeStream<TunnelBoard>::bytes, 0x000000ffffffc000ULL);
        if (!p.data) return -1;
        fence[fences] = {who, p.at, false};
        tables = p.data;
        tablesAt = p.at;
        return 0;
    }
    void given(bool made)
    {
        const unsigned size = 2u << (get64(A::Smmu, 0x90) & 31);
        // The memory of a table that did not come to be is not used again: nobody knows whether the SMMU has seen it.
        fence[fences++].made = made;
        turns->give(surface6::SmmuTurn::Tunnel, made ? tablesAt : 0, get(A::Smmu, 0x98) & (size - 1));
        for (auto &m : writable) OSSafeReleaseNULL(m);
    }
    void leave() { registers.close(); smmuPage.close(); eventPage.close(); loader.releaseMaps(); }
};
using TunnelReader = surface6::NvmeDisk<TunnelBoard, TunnelMap>;
} // namespace
