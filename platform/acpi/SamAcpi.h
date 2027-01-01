// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Bounded recognition of static AML resources for Surface 2076. No AML execution.
// Both the bound loader and the kernel side use these evidence bits.
#pragma once
#define M61_HID       0x001U
#define M61_ROUTE     0x002U
#define M61_SERIAL    0x004U
#define M61_MEMORY    0x008U
#define M61_RTSCTS    0x010U
#define M61_CONFLICT  0x020U
#define M61_DSDT      0x040U
#define M61_CONTROLLER 0x080U
#define M61_IRQ       0x100U
#define M61_REQUIRED  (M61_HID | M61_ROUTE | M61_SERIAL | M61_MEMORY | M61_DSDT | M61_CONTROLLER)
#define M61_ALLOWED(f) (((f) & (M61_REQUIRED | M61_CONFLICT)) == M61_REQUIRED)

// Compact numeric handoff. Keep the firmware values intact even on rejection.
// format = type-specific flags, parity, enabled lines (low to high).
// meta = descriptor revision, source index, general flags, type revision.
typedef struct {
    unsigned raw, format, fifo, meta, subr, proof, reject;
} M61Serial;
#define M61_RATE 4000000U
#define M61_BUFFER 1U
#define M61_FIELD 2U
#define M61_SUBR 4U
#define M61_INIT 8U
#define M61_CRS 16U
#define M61_PROVEN (M61_BUFFER | M61_FIELD | M61_SUBR | M61_INIT | M61_CRS)
#define M61_BAD_RATE   1U
#define M61_BAD_FORMAT 2U
#define M61_BAD_PARITY 4U
#define M61_BAD_FLOW   8U
#define M61_MULTIPLE   16U
#define M61_HANDOFF    32U

static inline unsigned M61Source(const M61Serial *s)
{
    if (s->raw == M61_RATE) return 1;
    if (!s->raw && s->subr == M61_RATE && s->proof == M61_PROVEN) return 2;
    return 0;
}

static inline unsigned M61Reject(const M61Serial *s)
{
    unsigned bad = M61Source(s) ? 0 : M61_BAD_RATE;
    if ((s->format & 0xfffc) != 0x34) bad |= M61_BAD_FORMAT;
    if (s->format & 0xff0000) bad |= M61_BAD_PARITY;
    if ((s->format & 3) > 1) bad |= M61_BAD_FLOW;
    return bad;
}


// Cross-check the firmware snapshot against the boot decision before MMIO.
static inline unsigned M61Validate(unsigned flags, M61Serial *s, int complete)
{
    if (!complete || ((flags & M61_ROUTE) && (!s->meta ||
        (M61Reject(s) & ~s->reject) || (!(flags & M61_CONFLICT) &&
        (s->reject || !(flags & M61_SERIAL) || !!(flags & M61_RTSCTS) != (s->format & 1)))))) {
        s->reject |= M61_HANDOFF;
        flags |= M61_CONFLICT;
    }
    return flags;
}

#ifndef M61_KERNEL
static unsigned M61U32(const unsigned char *p)
{
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned)p[3] << 24);
}

static int M61Eq(const unsigned char *data, unsigned size, const char *s)
{
    unsigned i;
    for (i = 0; s[i]; ++i)
        if (i >= size || data[i] != (unsigned char)s[i]) return 0;
    return 1;
}

// Package length includes its own encoding. Keep all offsets relative to
// the enclosing device and never read the following object on truncation.
static int M61Package(const unsigned char *p, unsigned end, unsigned *pos, unsigned *stop)
{
    unsigned at = *pos;
    if (at >= end) return 0;
    unsigned count = p[at] >> 6;
    if (count >= end - at || (count && (p[at] & 0x30))) return 0;
    unsigned size = p[at] & (count ? 15u : 63u);
    for (unsigned i = 0; i < count; ++i)
        size |= (unsigned)p[at + 1 + i] << (4 + 8 * i);
    if (size < count + 1 || size > end - at) return 0;
    *pos = at + count + 1;
    *stop = at + size;
    return 1;
}

static int M61Integer(const unsigned char *p, unsigned end, unsigned *pos, unsigned *value)
{
    if (*pos >= end) return 0;
    unsigned op = p[(*pos)++];
    if (op < 2) { *value = op; return 1; }
    if (op < 10 || op > 12) return 0;
    unsigned n = 1U << (op - 10);
    if (n > end - *pos) return 0;
    *value = 0;
    for (unsigned i = 0; i < n; ++i) *value |= (unsigned)p[(*pos)++] << (i * 8);
    return 1;
}

// Optional Surface hooks may be called through CondRefOf. Accept only the
// exact guarded call to the same device, with no additional side effects.
static int M61Hook(const unsigned char *p, unsigned at, unsigned end, const char *name, int ret)
{
    unsigned stop;
    if (at == end) return 1;
    if (p[at++] != 0xa0 || !M61Package(p, end, &at, &stop) || stop != end ||
        end - at != 33U + ret || p[at++] != 0x5b || p[at++] != 0x12) return 0;
    for (unsigned i = 0; i < 2; ++i) {
        if (p[at++] != 0x5c || p[at++] != 0x2f || p[at++] != 3 ||
            !M61Eq(p + at, 8, "_SB_SSH_") || !M61Eq(p + at + 8, 4, name)) return 0;
        at += 12;
        if (!i && (p[at++] || (ret && p[at++] != 0xa4))) return 0;
    }
    return 1;
}

// Recognize the two possible assignments to BAUD at the start of _INI.
// Both branches must agree. A literal 4 Mbaud elsewhere is never evidence.
static int M61Init(const unsigned char *p, unsigned at, unsigned end)
{
    unsigned stop, speed;
    if (at >= end || p[at++] != 0xa0 || !M61Package(p, end, &at, &stop)) return 0;
    if (stop - at != 15 || p[at++] != 0x93 || !M61Eq(p + at, 4, "SULS")) return 0;
    at += 4;
    if (p[at++] != 0 || p[at++] != 0x70 || !M61Eq(p + at, 8, "SUBRBAUD")) return 0;
    at = stop;
    if (at >= end || p[at++] != 0xa1 || !M61Package(p, end, &at, &stop)) return 0;
    if (at >= stop || p[at++] != 0x70 || !M61Integer(p, stop, &at, &speed) ||
        speed != M61_RATE || stop - at != 4 || !M61Eq(p + at, 4, "BAUD")) return 0;
    return M61Hook(p, stop, end, "PINI", 0);
}

// Restricted structural reader for the SSH device's named terms. Skip
// strings, packages and unrelated method bodies rather than searching them.
// Do not execute AML or edit the table in memory.
static unsigned M61Binding(const unsigned char *p, unsigned len, unsigned speedAt, unsigned *subr)
{
    enum { hidName = 32, sulsName = 64 };
    unsigned at = 0, proof = 0, base = 0, seen = 0, value, end;
    while (at < len) {
        unsigned op = p[at++];
        if (op == 8) { // Name
            if (len - at < 5) return 0;
            const unsigned char *id = p + at;
            at += 4;
            if (M61Eq(id, 4, "_HID")) {
                if ((seen & hidName) || len - at < 10 || p[at] != 13 ||
                    !M61Eq(p + at + 1, 8, "MSHW0084") || p[at + 9]) return 0;
                seen |= hidName;
                at += 10;
            } else if (M61Eq(id, 4, "SULS")) {
                if ((seen & sulsName) || !M61Integer(p, len, &at, &value)) return 0;
                seen |= sulsName;
            } else if (M61Eq(id, 4, "SUBR")) {
                if ((seen & M61_SUBR) || !M61Integer(p, len, &at, subr)) return 0;
                seen |= M61_SUBR;
                if (*subr == M61_RATE) proof |= M61_SUBR;
            } else if (M61Eq(id, 4, "SBUF")) {
                if (base || p[at++] != 0x11 || !M61Package(p, len, &at, &end) ||
                    !M61Integer(p, end, &at, &value) || value != end - at ||
                    speedAt != at + 12 || speedAt + 4 > end) return 0;
                base = at;
                proof |= M61_BUFFER;
                at = end;
            } else if (p[at] == 13) { // String
                while (at < len && p[at]) ++at;
                if (at == len) return 0;
                ++at;
            } else if (p[at] >= 0x11 && p[at] <= 0x13) {
                ++at;
                if (!M61Package(p, len, &at, &end)) return 0;
                at = end;
            } else if (!M61Integer(p, len, &at, &value)) return 0;
        } else if (op == 0x8a || op == 0x8b) { // CreateDWordField / CreateWordField
            if (len - at < 4 || !M61Eq(p + at, 4, "SBUF")) return 0;
            at += 4;
            if (!M61Integer(p, len, &at, &value) || len - at < 4) return 0;
            if (M61Eq(p + at, 4, "BAUD")) {
                if (op != 0x8a || !base || (seen & M61_FIELD)) return 0;
                seen |= M61_FIELD;
                if (speedAt - base == value) proof |= M61_FIELD;
            }
            at += 4;
        } else if (op == 0x14) { // Method
            if (!M61Package(p, len, &at, &end) || end - at < 5) return 0;
            if (M61Eq(p + at, 4, "_INI")) {
                if ((seen & M61_INIT) || (p[at + 4] & 7)) return 0;
                seen |= M61_INIT;
                if (M61Init(p, at + 5, end)) proof |= M61_INIT;
            } else if (M61Eq(p + at, 4, "_CRS")) {
                if ((seen & M61_CRS) || (p[at + 4] & 7)) return 0;
                seen |= M61_CRS;
                if (end - at >= 10 && p[end - 5] == 0xa4 && M61Eq(p + end - 4, 4, "SBUF") &&
                    M61Hook(p, at + 5, end - 5, "PCRS", 1))
                    proof |= M61_CRS;
            }
            at = end;
        } else return 0;
    }
    return (seen & (hidName | sulsName)) == (hidName | sulsName) ? proof : 0;
}


// Accept only this one controller's fixed memory resource, not an arbitrary
// address from ACPI. Limit the scan to the named DeviceOp body.
static unsigned M61Device(const unsigned char *p, unsigned len, int uart, M61Serial *out)
{
    unsigned flags = 0;
    unsigned i;
    for (i = 0; i < len; ++i) {
        const unsigned char *r = p + i;
        unsigned left = len - i;
        if (uart) {
            if (left >= 12 && r[0] == 0x86 && r[1] == 9 && !r[2] &&
                M61U32(r + 4) == 0x898000 && M61U32(r + 8) == 0x4000)
                flags |= M61_MEMORY;
            if (left >= 26 && r[0] == 0x87 && r[1] >= 23 && !r[2] && !r[3] &&
                M61U32(r + 10) == 0x898000 && M61U32(r + 14) == 0x89bfff &&
                !M61U32(r + 18) && M61U32(r + 22) == 0x4000)
                flags |= M61_MEMORY;
            if (left >= 46 && r[0] == 0x8a && r[1] >= 43 && !r[2] && !r[3] &&
                M61U32(r + 14) == 0x898000 && !M61U32(r + 18) &&
                M61U32(r + 22) == 0x89bfff && !M61U32(r + 26) &&
                !M61U32(r + 30) && !M61U32(r + 34) &&
                M61U32(r + 38) == 0x4000 && !M61U32(r + 42))
                flags |= M61_MEMORY;
            if (left >= 9 && r[0] == 0x89 && r[1] >= 6 && r[4] == 1 && M61U32(r + 5) == 493)
                flags |= M61_IRQ;
            continue;
        }
        if (left >= 10 && r[0] == 0x0d && M61Eq(r + 1, left - 1, "MSHW0084") && !r[9])
            flags |= M61_HID;
        if (left < 27 || r[0] != 0x8e || r[5] != 3 || (r[3] != 1 && r[3] != 2)) continue;
        unsigned total = 3 + r[1] + (r[2] << 8);
        unsigned name = 12 + r[10] + (r[11] << 8);
        if (total > left || name < 22 || name + 5 > total || r[total - 1]) continue;
        unsigned count = total - name;
        if (!((count == 10 && M61Eq(r + name, count, "\\_SB.UR23")) ||
              (count == 11 && M61Eq(r + name, count, "\\_SB_.UR23")) ||
              (count == 5 && M61Eq(r + name, count, "UR23")))) continue;
        if (flags & M61_ROUTE) {
            out->reject |= M61_MULTIPLE;
            flags |= M61_CONFLICT;
            continue;
        }
        flags |= M61_ROUTE;
        out->raw = M61U32(r + 12);
        out->format = r[7] | (r[8] << 8) | (r[20] << 16) | ((unsigned)r[21] << 24);
        out->fifo = M61U32(r + 16);
        out->meta = r[3] | (r[4] << 8) | (r[6] << 16) | ((unsigned)r[9] << 24);
        if (!out->raw) out->proof = M61Binding(p, len, i + 12, &out->subr);
        out->reject = M61Reject(out);
        if (out->reject) flags |= M61_CONFLICT;
        else flags |= M61_SERIAL | ((r[7] & 1) ? M61_RTSCTS : 0);
    }
    return flags;
}

// Share a zero-initialized snapshot across all DSDT/SSDT scans in this boot.
static inline unsigned M61Scan(const unsigned char *data, unsigned n, M61Serial *out)
{
    unsigned flags = 0;
    if (n < 8) return 0;
    for (unsigned i = 0; i <= n - 8; ++i) {
        if (data[i] != 0x5b || data[i + 1] != 0x82) continue;
        const unsigned char *p = data + i + 2;
        unsigned off = 0, size;
        if (!M61Package(p, n - i - 2, &off, &size) || off >= size || size > 65536) continue;
        if (p[off] == 0x5c) ++off;
        if (off < size && p[off] == 0x2e) off += 5; // DualNamePrefix and _SB_
        if (off + 4 > size) continue;
        int uart = M61Eq(p + off, 4, "UR23");
        if (!uart && !M61Eq(p + off, 4, "SSH_")) continue;
        off += 4;
        M61Serial info = {0};
        unsigned bits = M61Device(p + off, size - off, uart, &info);
        if (uart) flags |= M61_CONTROLLER | bits;
        else if (bits & M61_HID) {
            if (bits & M61_ROUTE) {
                if (out->meta) {
                    out->reject |= M61_MULTIPLE;
                    bits |= M61_CONFLICT;
                } else *out = info;
            }
            flags |= bits;
        }
    }
    return flags;
}
#endif
