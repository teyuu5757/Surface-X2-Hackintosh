// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Survey the APPS/ADSP directory and validated queue indices. No GLINK endpoints opened,
// no payloads inspected, no attempt to start, stop or patch a processor.
#pragma once
#include "X1EAdspSurvey.h"

namespace surface6 {
struct Sensor {
    unsigned stage = 0, items = 0, cached = 0, cacheState = 0;
    unsigned desc = 0, length[3]{}, valid = 0, pending[2]{};
    void note(unsigned key, unsigned pos, unsigned bytes)
    {
        if (key < 2) return;
        if (key == 2) desc = pos;
        length[key-2] = bytes;
    }
    template<class W> void queues(W &smem, unsigned off, unsigned end, unsigned low)
    {
        // Same descriptor layout as native-display's QcomGlinkFifo. Never
        // dereference the ring addresses or advance a consumer index.
        if (!desc || (desc&3) || length[0] < 16) return;
        for (unsigned i=0; i<2; ++i) {
            unsigned n = length[i+1];
            if (n < 16 || (n&7)) continue;
            unsigned at = desc + 8*i, tail = smem.get(at), head = smem.get(at+4);
            if (head>=n || tail>=n || ((head|tail)&7) ||
                tail!=smem.get(at) || head!=smem.get(at+4)) continue;
            valid |= 1u<<i;
            pending[i] = (n+head-tail)%n;
        }
        if (smem.get(off+12)!=end || smem.get(off+16)!=low) {
            valid=pending[0]=pending[1]=0;
        }
    }
    template<class W> void survey(W &smem)
    {
        *this = {};
        using namespace x1e_adsp_survey;
        stage = 1;
        if (!smem.open(kSmemPhys,kSmemSize)) return;
        stage = 2;
        const unsigned toc = kSmemSize - 4096;
        if (smem.get(toc) != kTocMagic || smem.get(toc+4) != 1) return;
        const unsigned count = smem.get(toc+8);
        if (count > (4096-kTocHeader)/kTocEntry) return;
        stage = 3;
        unsigned off = 0, size = 0, line = 0;
        for (unsigned i = 0; i < count; ++i) {
            unsigned entry = toc + kTocHeader + i*kTocEntry;
            unsigned pair = smem.get(entry+12);
            if (pair != (kHostApps | unsigned(kHostAdsp)<<16) &&
                pair != (kHostAdsp | unsigned(kHostApps)<<16)) continue;
            if (off) return;
            off = smem.get(entry);
            size = smem.get(entry+4);
            line = smem.get(entry+16);
            if (!off || ((off|size)&3) || off >= toc || size < kPartHeader || size > toc-off)
                return;
        }
        if (!off) return;
        stage = 4;
        if (smem.get(off) != kPartMagic || smem.get(off+8) != size) return;
        const unsigned end = smem.get(off+12);
        if (end < kPartHeader || end > size || (end&3)) return;
        stage = 5;
        unsigned mask = 0, at = kPartHeader, entries = 0;
        const unsigned keys[] = {kItemSmp2pIn,kItemSmp2pOut,kItemGlinkDesc,kItemGlinkTx,kItemGlinkRx};
        while (at < end) {
            if (++entries > 1024 || end-at < kItemHeader) return;
            unsigned tag = smem.get(off+at), bytes = smem.get(off+at+4);
            unsigned pads = smem.get(off+at+8);
            unsigned data = at + kItemHeader + (pads>>16);
            if ((tag&65535) != kCanary || bytes <= (pads&65535) ||
                data > end || bytes > end-data || ((data+bytes)&3)) return;
            for (unsigned j = 0; j < 5; ++j) {
                if ((tag>>16) != keys[j]) continue;
                if (mask & (1u<<j)) return;
                note(j,off+data,bytes-(pads&65535));
                mask |= 1u<<j;
            }
            at = data + bytes;
        }
        if (smem.get(off+12) != end) return;
        items = mask;
        stage = 6;
        // Cached allocations grow down from the other end. Inspect only
        // metadata, never a payload. Discard a moving snapshot.
        const unsigned low = smem.get(off+16);
        if (low == size) { cacheState = 1; queues(smem,off,end,low); return; }
        cacheState = 2;
        if (low < end || low > size || (low&3) || line < 16 || line > 4096 ||
            (line & (line-1))) return;
        unsigned high = size;
        while (high > low) {
            if (++entries > 1024 || high-low < line) return;
            high -= line;
            unsigned tag = smem.get(off+high), bytes = smem.get(off+high+4);
            unsigned pad = smem.get(off+high+8)&65535;
            if ((tag&65535) != kCanary || bytes <= pad || bytes > high-low || (bytes&3)) return;
            for (unsigned j=0; j<5; ++j) {
                if ((tag>>16) != keys[j]) continue;
                if (mask & (1u<<j)) return;
                note(j,off+high-bytes,bytes-pad);
                mask |= 1u<<j;
            }
            high -= bytes;
        }
        if (smem.get(off+12) != end || smem.get(off+16) != low) return;
        cached = mask & ~items;
        items = mask;
        cacheState = 3;
        queues(smem,off,end,low);
    }
};
} // namespace surface6
