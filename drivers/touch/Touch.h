// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Recover each contact's Tip, number, X and Y from a validated HID touchscreen
// descriptor. No vendor report layouts, pen events or key fields are forwarded.
#pragma once
#include <stdint.h>
namespace surface6 {
struct Finger {
    struct Field {
        unsigned offset, width, maximum;
        bool value(const uint8_t *p, unsigned n, unsigned &v) const
        {
            if (!width || width > 16 || !maximum || offset + width > n * 8) return false;
            v = 0;
            for (unsigned i = 0; i < width; ++i)
                v |= unsigned((p[(offset + i) / 8] >> ((offset + i) & 7)) & 1) << i;
            return v <= maximum;
        }
    };
    struct Global { uint16_t page, id; unsigned size, count, lo, hi; };    // seventeen of them are on the stack
    unsigned id = 0;
    Field tip{}, x{}, y{};
    Field contacts{};
    unsigned contactReport = 0;
    // 27.3-0.0.8: all fingers of the report, not the first alone.
    static constexpr unsigned most = 10;
    struct Contact { Field tip, number, x, y, sure; } every[most + 1]{};    // the last: no room for it
    unsigned fingers = 0;
    bool usable = false;

    enum Failure : unsigned { Good, Length, Truncated, Stack, Collection, BadId, Count, Mixed,
                              NoFinger, NoTip, Axes, ReportLength };
    unsigned reason = 0, item = 0, forms = 0, parsed = 0, inputBytes = 0;
    bool fail(Failure why) { usable = false; reason = why; return false; }

    bool parse(const uint8_t *p, unsigned n, unsigned maxInput = 514)
    {
        *this = {};
        if (!p || !n || n > 4096) return fail(Length);
        // The transport already validated every collection and report. Match
        // its global stack limit and skip bounded long items, including those
        // belonging to a pen or vendor application after the first finger.
        Global g{}, saved[16]{};
        unsigned pos[256]{}, usage[32]{}, count = 0, stack = 0;
        unsigned depth = 0, touch = 0, finger = 0, one = 0, lo = 0;
        unsigned from = 0;
        bool haveAxes = false;
        bool range = false, seen = false;
        for (unsigned i = 0; i < n;) {
            item = i;
            unsigned tag = p[i++], bytes = tag & 3, u = 0;
            if (tag == 254) {
                if (n-i < 2 || p[i] > n-i-2) return fail(Truncated);
                i += 2u + p[i];
                forms |= 1;
                continue;
            }
            if (bytes == 3) bytes = 4;
            if (bytes > n-i) return fail(Truncated);
            for (unsigned j = 0; j < bytes; ++j) u |= unsigned(p[i++]) << (8 * j);
            const unsigned code = bytes == 4 ? u : ((unsigned(g.page) << 16) | u);
            switch (tag & 0xfc) {
                case 0x04: g.page = uint16_t(u); break;
                case 0x14: g.lo = u; break;
                case 0x24: g.hi = u; break;
                case 0x74: g.size = u; break;
                case 0x84: if (!u || u > 255) return fail(BadId); g.id = uint16_t(u); break;
                case 0x94: g.count = u; break;
                case 0xa4: if (stack == 16) return fail(Stack); saved[stack++] = g; break;
                case 0xb4: if (!stack) return fail(Stack); g = saved[--stack]; break;
                case 0x08:
                    if (count < 32) usage[count++] = code;
                    break;
                case 0x18: lo = code; range = true; break;
                case 0x28:
                    if (range && lo <= code && (lo >> 16) == (code >> 16)) {
                        forms |= 2;
                        for (unsigned j = 0; j <= code-lo && count < 32; ++j) usage[count++] = lo+j;
                    }
                    range = false;
                    break;
                case 0xa0:
                    if (++depth > 32) return fail(Collection);
                    if (count && usage[0] == 0xd0004 && u == 1 && !touch && !haveAxes) {
                        touch = depth;
                        contacts = {};
                    }
                    if (touch && count && usage[0] == 0xd0022 && !one) {
                        one = depth;
                        every[fingers] = {};
                        from = g.id;
                    }
                    if (touch && count && usage[0] == 0xd0022 && !finger && !haveAxes) {
                        finger = depth;
                        seen = true;
                        tip = {}; x = {}; y = {};
                    }
                    break;
                case 0xc0:
                    if (!depth) return fail(Collection);
                    if (depth == finger) {
                        haveAxes = x.width && y.width;
                        usable = tip.width && haveAxes;
                        finger = 0;
                    }
                    if (depth == one) {
                        const Contact &c = every[fingers];
                        if (fingers < most && from == id && c.tip.width && c.number.width && c.x.width && c.y.width) ++fingers;
                        one = 0;
                    }
                    if (depth == touch) touch = 0;
                    --depth;
                    break;
                case 0x80:
                    if (!g.size || !g.count || uint64_t(g.size)*g.count > 65533u*8u - pos[g.id])
                        return fail(Count);
                    if (touch && (u & 7) == 2 && g.size <= 16) {
                        for (unsigned j = 0; j < count && j < g.count; ++j) {
                            if (usage[j] == 0xd0054 && !contacts.width && !g.lo &&
                                g.hi && g.hi < (1u << g.size)) {
                                contacts = {pos[g.id] + g.size * j, g.size, g.hi};
                                contactReport = g.id;
                            }
                            if (one && g.id == from) {
                                Contact &c = every[fingers];
                                Field *f = usage[j] == 0xd0042 ? &c.tip : usage[j] == 0xd0051 ? &c.number :
                                           usage[j] == 0x10030 ? &c.x : usage[j] == 0x10031 ? &c.y :
                                           usage[j] == 0xd0047 ? &c.sure : nullptr;     // Confidence: 0 for a palm
                                const bool axis = !g.lo && g.hi && g.hi < (1u << g.size);
                                const bool bit = f == &c.tip || f == &c.sure;
                                if (f && !f->width && (bit ? g.size == 1 : f == &c.number || axis)) {
                                    f->offset = pos[g.id] + g.size * j;
                                    f->width = g.size;
                                    f->maximum = bit ? 1 : f == &c.number ? (1u << g.size) - 1 : g.hi;
                                }
                            }
                            if (!finger) continue;
                            Field *f = usage[j] == 0xd0042 ? &tip : usage[j] == 0x10030 ? &x :
                                       usage[j] == 0x10031 ? &y : nullptr;
                            if (!f || f->width) continue;
                            unsigned maximum = g.hi;
                            if (f == &tip) {
                                // The explicit Tip Switch usage is binary. A one-bit
                                // switch cannot encode the larger inherited axis range.
                                if (g.size == 1) {
                                    if (g.lo || g.hi != 1) forms |= 4;
                                    maximum = 1;
                                } else if (!g.lo && g.hi == 1) forms |= 8;
                                else continue;
                            } else if (g.lo || !g.hi || g.hi >= (1u << g.size)) continue;
                            if ((tip.width || x.width || y.width) && id != g.id) return fail(Mixed);
                            id = g.id;
                            *f = {pos[id] + g.size * j, g.size, maximum};
                            parsed = item;
                        }
                    }
                    pos[g.id] += g.size * g.count;
                    break;
            }
            if (!(tag & 12)) { count = 0; range = false; }
        }
        if (depth) return fail(Collection);
        if (stack) return fail(Stack);
        if (!seen) return fail(NoFinger);
        // Some descriptors expose only Contact Count in the same Touch
        // Screen report. Never infer a press from a coordinate or padding.
        if (!tip.width && haveAxes && contacts.width && contactReport == id) {
            forms |= 16;
            usable = true;
        }
        if (!tip.width && !usable) return fail(NoTip);
        if (!usable) return fail(Axes);
        inputBytes = ((pos[id]+7)/8) + !!id;
        if (!inputBytes || inputBytes > 512 || inputBytes + 2 > maxInput) return fail(ReportLength);
        return true;
    }
    bool point(const uint8_t *p, unsigned n, bool &down, unsigned &px, unsigned &py) const
    {
        if (!usable || !p || !n || n > 512) return false;
        if (id) { if (*p++ != id) return false; --n; }
        unsigned t, a, b;
        if (!(forms & 16 ? contacts : tip).value(p, n, t)) return false;
        down = (forms & 16) ? t == 1 : t != 0;
        if (!down) return true;
        if (!x.value(p, n, a) || !y.value(p, n, b)) return false;
        px = (a * 32767 + x.maximum / 2) / x.maximum;
        py = (b * 32767 + y.maximum / 2) / y.maximum;
        return true;
    }
};

// 27.3-0.0.8. All contacts of one moment, on 0 to 32767 both ways. A panel
// that has more fingers than places in its report sends several: the first
// says how many there are, the others say 0.
struct Touches {
    struct Point { unsigned number, x, y; } point[Finger::most]{};
    unsigned count = 0;     // that touch the panel
    unsigned want = 0, have = 0;
    unsigned unsure = 0;    // contacts that the panel itself did not take for fingers; only counted so far
    enum Result { Bad, More, Whole };
    Result feed(const Finger &f, const uint8_t *p, unsigned n)
    {
        unsigned x = 0, y = 0;
        bool down = false;
        if (!f.fingers || !f.contacts.width || f.contactReport != f.id) {   // the first contact alone, as before
            if (!f.point(p, n, down, x, y)) return Bad;
            count = down;
            point[0] = {0, x, y};
            return Whole;
        }
        if (!p || !n || n > 512) return Bad;
        if (f.id) { if (*p++ != f.id) return Bad; --n; }
        unsigned told = 0;
        if (!f.contacts.value(p, n, told)) return drop();
        if (told || have >= want) { want = told < Finger::most ? told : Finger::most; have = count = 0; }
        for (unsigned i = 0; i < f.fingers && have < want; ++i, ++have) {
            const auto &c = f.every[i];
            unsigned tip = 0, a = 0, b = 0, number = 0;
            if (!c.tip.value(p, n, tip)) return drop();
            if (!tip) continue;
            if (!c.number.value(p, n, number) || !c.x.value(p, n, a) || !c.y.value(p, n, b)) return drop();
            if (unsigned sure = 0; c.sure.value(p, n, sure) && !sure) ++unsure;
            point[count++] = {number, (a * 32767 + c.x.maximum / 2) / c.x.maximum, (b * 32767 + c.y.maximum / 2) / c.y.maximum};
        }
        return have < want ? More : Whole;
    }
private:
    Result drop() { want = have = count = 0; return Bad; }
};
} // namespace surface6
