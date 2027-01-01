// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Additional Surface 2076 evidence, independent of the SAM decision.
// Only fixed board resources are eligible. AML is never executed here.
#pragma once
#define M6_DISPLAY  0x01U
#define M6_I2C      0x02U
#define M6_ITCH     0x04U
#define M6_UART     0x08U
#define M6_BT       0x10U
#define M6_PCI      0x20U
#define M6_SEN2     0x40U
#define M6_SEN3     0x80U
#define M6_TOUCH_D0 0x10000U
#define M6_TOUCH (M6_I2C | M6_ITCH)
#define M6_RADIO (M6_UART | M6_BT)

// A repeated device sets its corresponding veto bit; other buses remain usable.
static inline int M6Has(unsigned f, unsigned required)
{
    return (f & (required | (required << 8))) == required;
}

#ifndef M61_KERNEL
#include "../handoff/ProbeRecord.h"
static int M6Contains(const unsigned char *p, unsigned n, const char *s)
{
    for (unsigned i = 0; i < n; ++i)
        if (M61Eq(p + i, n - i, s)) return 1;
    return 0;
}

static int M6Window(const unsigned char *p, unsigned n, unsigned base, unsigned bytes)
{
    for (unsigned i = 0; i + 12 <= n; ++i) {
        const unsigned char *r = p + i;
        if (r[0] == 0x86 && r[1] == 9 && !r[2] && r[3] == 1 &&
            M61U32(r + 4) == base && M61U32(r + 8) == bytes) return 1;
    }
    return 0;
}

static int M6SerialBus(const unsigned char *p, unsigned n, int touch)
{
    unsigned matches = 0;
    for (unsigned i = 0; i + 12 <= n; ++i) {
        const unsigned char *r = p + i;
        if (r[0] != 0x8e || r[5] != (touch ? 1 : 3)) continue;
        unsigned size = touch ? 28 : 32;
        unsigned off = size - 10;
        if (i + size > n || r[1] != size - 3 || r[2] || (r[3] != 1 && r[3] != 2) ||
            r[4] || r[6] != 2 || r[8] || r[9] != 1 || r[10] != off - 12 || r[11] ||
            r[size - 1] || !M61Eq(r + off, 10, touch ? "\\_SB.I2C9" : "\\_SB.UR15")) return 0;
        if (touch) {
            if (r[7] || M61U32(r + 12) != 400000 || r[16] != 0x16 || r[17]) return 0;
        } else if (r[7] != 0x35 || M61U32(r + 12) != 115200 || r[20] || r[21] != 0xc0) return 0;
        ++matches;
        i += size - 1;
    }
    return matches == 1;
}

// Board-local touch D0 power program. Parse the named package, GPIO roles
// and both delays. Never execute AML or take pin numbers from the table.
static int M6Pkg(const unsigned char *p, unsigned limit, unsigned *at, unsigned *end, unsigned count)
{
    return *at < limit && p[(*at)++] == 0x12 && M61Package(p, limit, at, end) &&
           *at < *end && p[(*at)++] == count;
}

static int M6String(const unsigned char *p, unsigned limit, unsigned *at, const char *name)
{
    if (*at >= limit || p[(*at)++] != 13) return 0;
    while (*name)
        if (*at >= limit || p[(*at)++] != (unsigned char)*name++) return 0;
    return *at < limit && !p[(*at)++];
}

static int M6Value(const unsigned char *p, unsigned end, unsigned *at, unsigned value)
{
    unsigned got;
    return M61Integer(p, end, at, &got) && got == value;
}

static int M6Power(const unsigned char *p, unsigned n, unsigned at)
{
    unsigned end, stop, sub;
    if (!M6Pkg(p,n,&at,&end,7) || !M6String(p,end,&at,"DEVICE") ||
        !M6String(p,end,&at,"\\_SB.ITCH") || !M6Pkg(p,end,&at,&stop,3) ||
        !M6String(p,stop,&at,"COMPONENT") || !M6Value(p,stop,&at,0) ||
        !M6Pkg(p,stop,&at,&sub,2) || !M6String(p,sub,&at,"FSTATE") ||
        !M6Value(p,sub,&at,0) || at != sub || sub != stop) return 0;
    if (!M6Pkg(p,end,&at,&stop,7) || !M6String(p,stop,&at,"DSTATE") ||
        !M6Value(p,stop,&at,0)) return 0;
    static const unsigned char pins[3][6] = {{43,0,0,0,0,7},{38,1,0,1,0,7},{48,1,0,1,1,0}};
    for (unsigned i = 0; i < 3; ++i) {
        unsigned row;
        if (!M6Pkg(p,stop,&at,&row,3) || !M6String(p,row,&at,"TLMMGPIO_V2") ||
            !M6Value(p,row,&at,1) || !M6Pkg(p,row,&at,&sub,6) || sub != row) return 0;
        for (unsigned j = 0; j < 6; ++j)
            if (!M6Value(p,sub,&at,pins[i][j])) return 0;
        if (at != sub) return 0;
        if (i && (!M6Pkg(p,stop,&at,&row,2) || !M6String(p,row,&at,"DELAY") ||
                  !M6Pkg(p,row,&at,&sub,1) || !M6Value(p,sub,&at,i == 1 ? 5 : 150) ||
                  at != sub || sub != row)) return 0;
    }
    if (at != stop) return 0;
    for (unsigned i = 1; i < 4; ++i) {
        if (at >= end || p[at++] != 0x12 || !M61Package(p,end,&at,&stop) ||
            at >= stop || p[at++] < 2 || !M6String(p,stop,&at,"DSTATE") ||
            !M6Value(p,stop,&at,i)) return 0;
        at = stop;
    }
    return at == end;
}

// PCI4 01:00.0 has requester ID 0x100. Confirm the expected mapping
// in the live, checksummed ACPI tables without configuring SMMU or MSI.
static inline unsigned M6EcamTrace(const unsigned char *p, unsigned n, M66Word *v)
{
    unsigned matches = 0;
    if (n < 44 || ((n - 44) & 15)) return 0;
    if (v) v[M66_mcfg_count]=(n-44)/16;
    for (unsigned k = 44; k < n; k += 16) {
        if (p[k + 8] != 4 || p[k + 9]) continue;
        if (v) {
            v[M66_ecam]=M61U32(p+k) | ((M66Word)M61U32(p+k+4)<<32);
            v[M66_bus_first]=p[k+10];
            v[M66_bus_last]=p[k+11];
        }
        if (M61U32(p + k) != 0x80000000 || M61U32(p + k + 4) != 7 ||
            p[k + 10] || p[k + 11] < 1) return 0;
        ++matches;
    }
    return matches == 1;
}

static unsigned M6Route(const unsigned char *p, unsigned size, unsigned input, unsigned expected, M66Word *v)
{
    if (size < 16) return 0;
    unsigned count = M61U32(p + 8), offset = M61U32(p + 12), target = 0;
    if (offset < 16 || offset > size || count > (size - offset) / 20) return 0;
    for (unsigned j = 0; j < count; ++j) {
        const unsigned char *m = p + offset + 20 * j;
        unsigned start = M61U32(m);
        if (input < start || input - start > M61U32(m + 4)) continue;
        if (target || M61U32(m + 16) || input - start > expected ||
            M61U32(m + 8) != expected - (input - start)) return 0;
        if (v) {
            v[M66_rid_start]=start;
            v[M66_rid_count]=(M66Word)M61U32(m+4)+1;
            v[M66_sid_start]=M61U32(m+8);
            v[M66_sid]=v[M66_sid_start]+input-start;
        }
        target = M61U32(m + 12);
    }
    return target;
}

// A direct, unique input is required to assign a private DMA domain. Never
// assume an RMR or a second requester can be dropped when binding this SID.
// Called only after the complete bounded node walk in M6IortTrace.
static inline unsigned M6IortPolicy(const unsigned char *p,unsigned count,unsigned first,unsigned smmu)
{
    unsigned links=0;
    for (unsigned i=0,k=first;i<count;++i) {
        const unsigned char *node=p+k;
        unsigned size=node[1]|(node[2]<<8);
        unsigned mappings=M61U32(node+8),off=M61U32(node+12);
        if (node[0]>6) return 3;
        if (node[0]==6 && !mappings) return 2;
        if (mappings && (off<16 || off>size || mappings>(size-off)/20)) return 3;
        for (unsigned j=0;j<mappings;++j) {
            const unsigned char *m=node+off+20*j;
            if (M61U32(m+12)!=smmu) continue;
            unsigned flags=M61U32(m+16),base=M61U32(m+8),last=M61U32(m+4);
            if ((flags&~1u) || (!(flags&1) && last>0xffffffffu-base)) return 3;
            if (base>0x40100 || 0x40100-base>((flags&1) ? 0 : last)) continue;
            if (node[0]==6) return 2;
            if (node[0]!=2 || size<36 || M61U32(node+28)!=4 || flags ||
                M61U32(m)>256 || 256-M61U32(m)!=0x40100-base || ++links!=1) return 3;
        }
        k+=size;
    }
    return links==1 ? 1 : 3;
}

static inline unsigned M6IortTrace(const unsigned char *p, unsigned n, M66Word *v)
{
    if (n < 48) return 0;
    unsigned count = M61U32(p + 36), first = M61U32(p + 40);
    if (count > 4096 || first < 48 || first >= n) return 0;
    if (v) {
        if (v[M66_iort_count]) v[M66_iort_policy]=4;
        v[M66_iort_count]=count;
    }
    unsigned target = 0, found = 0;
    for (unsigned pass = 0; pass < 3; ++pass) {
        unsigned k = first, next = 0, matches = 0;
        for (unsigned i = 0; i < count; ++i) {
            if (n - k < 16) return 0;
            const unsigned char *node = p + k;
            unsigned size = node[1] | (node[2] << 8);
            if (size < 16 || size > n - k) return 0;
            if (pass == 0 && node[0] == 2 && size >= 36 && M61U32(node + 28) == 4) {
                ++matches;
                next = M6Route(node, size, 0x100, 0x40100, v);
            } else if (pass == 1 && k == target && node[0] == 4 && size >= 68 &&
                       M61U32(node + 16) == 0x15480000 && !M61U32(node + 20)) {
                ++matches;
                if (v) v[M66_smmu]=M61U32(node+16);
                next = M6Route(node, size, 0x40100, 0xc0100, 0);
            } else if (pass == 2 && k == target && !node[0] && size >= 24 && M61U32(node + 16)) {
                ++matches;
            }
            k += size;
        }
        if (matches != 1) break;
        if (pass == 1) {
            found |= 1;
            if (v && !v[M66_iort_policy]) v[M66_iort_policy]=M6IortPolicy(p,count,first,target);
        }
        if (pass == 2) found |= 2;
        if (!next) break;
        target = next;
    }
    return found;
}

static inline unsigned M6Ecam(const unsigned char *p, unsigned n) { return M6EcamTrace(p,n,0); }
static inline unsigned M6Iort(const unsigned char *p, unsigned n) { return M6IortTrace(p,n,0); }

static inline unsigned M6TabletScan(const unsigned char *p, unsigned n, unsigned prior)
{
    for (unsigned i = 0; i + 8 <= n; ++i) {
        if (p[i] == 0x12 && M6Power(p,n,i))
            prior |= (prior & M6_TOUCH_D0) ? (M6_TOUCH_D0 << 8) : M6_TOUCH_D0;
        if (p[i] != 0x5b || p[i + 1] != 0x82) continue;
        unsigned at = i + 2, end, bit = 0;
        if (!M61Package(p, n, &at, &end) || end - at < 4 || end - at > 65536) continue;
        if (p[at] == 0x5c) ++at;
        if (at < end && p[at] == 0x2e) {
            if (end - at < 9 || !M61Eq(p + at + 1, 4, "_SB_")) continue;
            at += 5;
        }
        if (end - at < 4) continue;
        const unsigned char *name = p + at, *d = name + 4;
        unsigned len = end - at - 4;
        if (M61Eq(name, 4, "GPU0") && M6Contains(d, len, "QCOM0F36") &&
            M6Window(d, len, 0xae00000, 0x200000)) bit = M6_DISPLAY;
        if (M61Eq(name, 4, "I2C9") && M6Contains(d, len, "QCOM0F10") &&
            M6Window(d, len, 0xa80000, 0x4000)) bit = M6_I2C;
        if (M61Eq(name, 4, "UR15") && M6Contains(d, len, "QCOM0F16") &&
            M6Window(d, len, 0xa98000, 0x4000)) bit = M6_UART;
        if (M61Eq(name, 4, "ITCH") && M6Contains(d, len, "PNP0C50") &&
            M6Contains(d, len, "MSHW0784") && M6SerialBus(d, len, 1)) bit = M6_ITCH;
        if (M61Eq(name, 4, "BTH0") && M6Contains(d, len, "QCOM0F6B") &&
            M6SerialBus(d, len, 0)) bit = M6_BT;
        if (M61Eq(name, 4, "PCI4") && M6Contains(d, len, "\x08_SEG\x0a\x04")) {
            for (unsigned j = 0; j + 26 <= len; ++j) {
                const unsigned char *r = d + j;
                if (r[0] == 0x87 && r[1] == 23 && !r[2] && !r[3] &&
                    M61U32(r + 10) == 0x78000000 && M61U32(r + 14) == 0x79ffffff &&
                    !M61U32(r + 18) && M61U32(r + 22) == 0x2000000) bit = M6_PCI;
            }
        }
        if (M61Eq(name, 4, "SEN2") && M6Contains(d, len, "MSHW0473") &&
            M6Contains(d, len, "ADSP")) bit = M6_SEN2;
        if (M61Eq(name, 4, "SEN3") && M6Contains(d, len, "MSHW0474") &&
            M6Contains(d, len, "ADSP")) bit = M6_SEN3;
        prior |= ((prior & bit) << 8) | bit;
    }
    return prior;
}
#endif
