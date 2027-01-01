// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#pragma once
#include <stdint.h>

// URS1 only, under the mapper lock. Borrow existing kernel buffer views
// strictly between map and unmap. Never map a physical address from an event.
struct M5EndpointZero {
    struct View {
        uint64_t dma, bytes;
        const volatile uint32_t *words;
    };
    struct Result {
        unsigned number, irqMask, readable, events, verified, phase, status, control;
    };
    static constexpr unsigned limit = 32;
    View views[128] = {};
    Result result = {};
    unsigned requests = 0;
    bool active = false;

    void add(uint64_t a, uint64_t length, const void *ptr)
    {
        if (!a || !ptr || (a & 15) || (uintptr_t(ptr) & 3) || length < 16) return;
        for (auto &v : views) if (!v.words) {
            v = {a, length, static_cast<const volatile uint32_t *>(ptr)};
            break;
        }
    }
    void remove(uint64_t a)
    {
        for (auto &v : views) if (v.dma == a) v = {};
    }
    const volatile uint32_t *trb(uint64_t a) const
    {
        if (!a || (a & 15)) return nullptr;
        for (auto &v : views)
            if (v.words && a >= v.dma && a - v.dma <= v.bytes - 16)
                return v.words + (a - v.dma) / 4;
        return nullptr;
    }
    // The measured 26C60 TD is SETUP, DATA IN, STATUS. Require the actual
    // 18-byte GET_DESCRIPTOR request in the same view. Never follow a DATA
    // buffer pointer or infer the failing stage from the residual alone.
    unsigned identify(uint64_t a) const
    {
        auto *p = trb(a);
        if (!p) return 0;
        const unsigned type = (p[3] >> 10) & 63;
        if (type < 2 || type > 4) return 0;
        const unsigned offset = (type - 2) * 16;
        if (a < offset) return 0;
        const uint64_t start = a - offset;
        for (auto &v : views) {
            if (!v.words || start < v.dma || v.bytes < 48 || start - v.dma > v.bytes - 48)
                continue;
            auto *s = v.words + (start - v.dma) / 4;
            if ((s[3] & 0x3fc40) == 0x30840 && s[0] == 0x01000680 && s[1] == 0x00120000 &&
                (s[2] & 0x1ffff) == 8 && (s[7] & 0x1fc00) == 0x10c00 &&
                (s[6] & 0x1ffff) == 18 && (s[11] & 0x1fc00) == 0x1000)
                return type - 1;
            break;
        }
        return 0;
    }

    // Snapshot the next entry at each ERDP. A pre-existing event or an IRQ
    // for another endpoint cannot be evidence for a new descriptor request.
    struct Cursor {
        uint64_t address;
        unsigned control;
    } cursor[3] = {};
    static uint64_t dequeue(const volatile uint32_t *ir)
    {
        return (ir[6] & ~15u) | (uint64_t(ir[7]) << 32);
    }
    unsigned begin(const volatile uint32_t *ir)
    {
        if (active || requests >= limit) return 0;
        result = {};
        result.number = ++requests;
        for (unsigned i = 0; i < 3; ++i) {
            const auto a = dequeue(ir + i * 8);
            auto *entry = trb(a);
            cursor[i] = {a, entry ? entry[3] : 0};
            if (entry) result.readable |= 1u << i;
        }
        active = true;
        return requests;
    }
    void observe(unsigned i, const volatile uint32_t *ir)
    {
        if (!active || i >= 3) return;
        result.irqMask |= 1u << i;
        auto &prev = cursor[i];
        const auto a = dequeue(ir);
        auto *e = trb(a);
        if (!e) return;
        result.readable |= 1u << i;
        const unsigned control = e[3];
        if (a == prev.address && control == prev.control) return;
        prev = {a, control};
        // Transfer Event, endpoint context 1 (EP0), valid slot, no Event Data.
        if (((control >> 10) & 63) != 32 || ((control >> 16) & 31) != 1 ||
            !(control >> 24) || (control & 4)) return;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        const unsigned status = e[2];
        const auto ptr = uint64_t(e[0]) | (uint64_t(e[1]) << 32);
        if (!(status >> 24) || control != e[3]) return;
        ++result.events;
        const unsigned phase = identify(ptr);
        if (phase) ++result.verified;
        // Prefer a confirmed request and retain its first error across retries.
        if (result.phase && (!phase || (result.status >> 24) != 1)) return;
        if (result.status && !phase && (result.status >> 24) != 1) return;
        result.phase = phase;
        result.status = status;
        result.control = control;
    }
    Result finish(unsigned number)
    {
        if (!active || !number || number != result.number) return {};
        active = false;
        return result;
    }
};
