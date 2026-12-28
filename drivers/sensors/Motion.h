// SPDX-License-Identifier: MIT
// Standard HID sensor page, simple orientation, gravity and acceleration.
// Reject mixed scales and out-of-range samples. No floating point in XNU.
#pragma once
#include <stdint.h>

namespace surface6 {
struct Acceleration {
    unsigned kind = 0, id = 0, width = 0, at[3]{}, bytes = 0;
    int minimum = 0, maximum = 0;
    static int signedBits(unsigned value, unsigned bits)
    {
        const int64_t n = value;
        return int(n - ((value & (1u << (bits-1))) ? (1ll << bits) : 0));
    }
    bool parse(const uint8_t *p, unsigned len)
    {
        if (parseFor(p,len,0x8f) || parseFor(p,len,0x7b) || parseFor(p,len,0x73)) return true;
        *this = {};
        return false;
    }
    bool parseFor(const uint8_t *p, unsigned len, unsigned target)
    {
        *this = {};
        if (!p || !len || len > 4096) return false;
        struct Context { unsigned page, id, size, count, unit, exponent; int low, high; };
        Context g{}, axis{}, stack[8]{};
        unsigned sp = 0, depth = 0, app = 0, fields[16]{}, used = 0, mask = 0;
        unsigned positions[256]{}, selector = 0, first = 0, last = 0;
        const bool simple = target == 0x8f;
        for (unsigned i=0; i<len;) {
            unsigned tag = p[i++], n = tag & 3, v = 0;
            if (n == 3) n = 4;
            if (tag == 254 || n > len-i) return false;
            for (unsigned j=0; j<n; ++j) v |= unsigned(p[i++]) << (8*j);
            switch (tag & 0xfc) {
            case 0x04: g.page = v; break;
            case 0x08:
                if (used < 16) fields[used++] = n == 4 ? v : (g.page<<16)|v;
                break;
            case 0x18: first = n == 4 ? v : (g.page<<16)|v; break;
            case 0x28: last = n == 4 ? v : (g.page<<16)|v; break;
            case 0x14: case 0x24:
                if (!n) return false;
                if ((tag&0xfc)==0x14) g.low = signedBits(v,8*n);
                else g.high = signedBits(v,8*n);
                break;
            case 0x54: g.exponent = v; break;
            case 0x64: g.unit = v; break;
            case 0x74: g.size = v; break;
            case 0x84: if (!v || v > 255) return false; g.id = v; break;
            case 0x94: g.count = v; break;
            case 0xa4: if (sp==8) return false; stack[sp++] = g; break;
            case 0xb4: if (!sp) return false; g=stack[--sp]; break;
            case 0xa0:
                if (++depth > 32) return false;
                if (used && fields[0] == (0x200000|target) && !app) app = depth;
                if (app && simple && used && fields[0] == 0x200489 && !selector) selector = depth;
                break;
            case 0xc0:
                if (!depth) return false;
                if (selector == depth) selector = 0;
                if (app == depth) {
                    app = 0;
                    if (mask && mask != 7) return false;
                }
                --depth;
                break;
            case 0x80:
                if (!g.size || !g.count || uint64_t(g.size)*g.count > 4096-positions[g.id])
                    return false;
                if (app && simple && !(v&5) && (selector || (used && fields[0]==0x200489))) {
                    if (mask || g.count!=1 || (positions[g.id]&7) || (g.size!=8 && g.size!=16) ||
                        (g.low!=0 && g.low!=1) || g.high != g.low+5) return false;
                    if (selector) {
                        if (used == 6) {
                            for (unsigned k=0; k<6; ++k) if (fields[k]!=0x2008f0+k) return false;
                        } else if (used || first!=0x2008f0 || last!=0x2008f5) return false;
                    }
                    axis=g;
                    at[0] = positions[g.id]/8 + !!g.id;
                    mask=7;
                }
                if (app && !simple && (v&7)==2) {
                    if (!used && first==0x200453 && last==0x200455 && g.count==3) {
                        for (unsigned k=0;k<3;++k) fields[used++]=first+k;
                    }
                    for (unsigned j=0; j<used && j<g.count; ++j) {
                        if (fields[j] < 0x200453 || fields[j] > 0x200455) continue;
                        unsigned a = fields[j] - 0x200453;
                        if ((mask & (1u<<a)) || g.low >= 0 || g.high <= 0 ||
                            (g.size!=16 && g.size!=32) || (positions[g.id]&7)) return false;
                        if (!mask) axis = g;
                        if (g.id!=axis.id || g.size!=axis.size || g.unit!=axis.unit ||
                            g.exponent!=axis.exponent || g.low!=axis.low || g.high!=axis.high) return false;
                        at[a] = (positions[g.id]+j*g.size)/8 + !!g.id;
                        mask |= 1u<<a;
                    }
                }
                positions[g.id] += g.size*g.count;
                break;
            }
            if (!(tag&12)) used=first=last=0;
        }
        if (depth || sp || mask!=7) return false;
        kind = simple ? 3 : (target==0x7b ? 2 : 1);
        minimum = axis.low; maximum = axis.high;
        id = axis.id; width = axis.size/8;
        bytes = (positions[id]+7)/8 + !!id;
        return bytes <= 512;
    }
    // 0..3 are clockwise quarter turns, 4 means ambiguous or flat.
    unsigned orientation(const uint8_t *p, unsigned n) const
    {
        if (!p || !width || n != bytes || (id && p[0] != id)) return 4;
        if (kind == 3) {
            if (at[0]+width > n) return 4;
            unsigned value=p[at[0]];
            if (width==2) value|=unsigned(p[at[0]+1])<<8;
            // CCW device rotation requires the same number of clockwise
            // display steps. Face up, face down and null states remain stable.
            unsigned turn=value-unsigned(minimum);
            return turn < 4 ? turn : 4;
        }
        int64_t axes[3]{};
        for (unsigned j=0; j<3; ++j) {
            if (at[j]+width > n) return 4;
            unsigned v=0;
            for (unsigned k=0; k<width; ++k) v |= unsigned(p[at[j]+k]) << (8*k);
            axes[j]=signedBits(v,8*width);
            if (axes[j] <= minimum || axes[j] >= maximum) return 4;
        }
        auto mag = [](int64_t v) { return v<0 ? -v : v; };
        auto x=mag(axes[0]), y=mag(axes[1]), z=mag(axes[2]);
        auto dominant=x>y?x:y, other=x>y?y:x;
        if (dominant < 4 || dominant*2 < 3*other || dominant*4 < z*5) return 4;
        return x>y ? (axes[0]>0 ? 1 : 3) : (axes[1]>0 ? 0 : 2);
    }
};

struct Attitude {
    unsigned pending = 4, stable = 0, previous = 4;
    bool observe(unsigned turn)
    {
        if (turn > 3) { pending=4; stable=0; return false; }
        if (pending != turn) { pending=turn; stable=1; return false; }
        if (stable < 5) ++stable;
        if (stable < 5 || previous == turn) return false;
        previous = turn;
        return true;
    }
};
} // namespace surface6
