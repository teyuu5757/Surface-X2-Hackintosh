// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The pointer between WindowServer's requests and the display's thread. Never put pixels or positions in the registry or the log.
#pragma once
#include <stdint.h>

namespace m7 {
struct CursorLayer {
    // WindowServer sends layer-1 swaps and separate signed pointer moves.
    // Only the workloop changes scanout. Coalesce pending moves, including
    // visibility, in one atomic word. Keep all positions out of the log.
    unsigned advertised=0, swaps=0, clears=0, maps=0, failures=0, motions=0;
    unsigned cpu=0, frames=0;
    uint64_t pending=0;
    int32_t hotX=0,hotY=0,originX=0,originY=0;
    static unsigned read(const unsigned &v) {return __atomic_load_n(&v,__ATOMIC_ACQUIRE);}
    static void count(unsigned &v) {__atomic_fetch_add(&v,1u,__ATOMIC_RELAXED);}
    void recordSwap(bool image,bool mapped) {
        count(swaps);
        if (!image) count(clears);
        else if (mapped) count(maps);
        else count(failures);
    }
    // rc26. SINCE: when the oldest move not taken yet came, TAKEN: of those that
    // the scanout has. ASLEEP: nobody looks before the next refresh, so whoever
    // moves the pointer wakes the display's thread. GAPS: between two moves, up
    // to 2, 6, 12, 20 and 50 ms; longer is a hand at rest.
    unsigned since=0,taken=0,asleep=0,last=0,gaps[5]{};
    // Says whether to wake the display's thread.
    bool motion(uint64_t x,uint64_t y,bool visible,unsigned at=0) {
        count(motions);
        if (at) {
            static constexpr unsigned most[]={2000,6000,12000,20000,50000};
            const unsigned gap=at-last;
            for (unsigned i=0;last && i<5;i++) if (gap<=most[i]) {count(gaps[i]);break;}
            last=at;
            if (!__atomic_load_n(&pending,__ATOMIC_ACQUIRE)) __atomic_store_n(&since,at,__ATOMIC_RELEASE);
        }
        uint64_t v=(1ull<<33)|(uint64_t(visible)<<32)|((y&65535)<<16)|(x&65535);
        __atomic_store_n(&pending,v,__ATOMIC_SEQ_CST);
        return __atomic_exchange_n(&asleep,0u,__ATOMIC_SEQ_CST);
    }
    static int32_t add(int32_t a,int32_t b) {
        int64_t v=int64_t(a)+b;
        return v<INT32_MIN ? INT32_MIN:v>INT32_MAX ? INT32_MAX:int32_t(v);
    }
    // Match the X1E GOP convention. The layer origin includes the
    // hotspot offset. A move may arrive before the first image.
    template<class Scan> bool applyMotion(Scan &s) {
        uint64_t v=__atomic_exchange_n(&pending,0,__ATOMIC_ACQ_REL);
        if (!v) return false;
        if (!taken) taken=read(since);
        hotX=int16_t(v);hotY=int16_t(v>>16);
        s.moveCursor(add(hotX,originX),add(hotY,originY),bool((v>>32)&1));
        return true;
    }
    void place(int32_t &x,int32_t &y) {
        originX=x;originY=y;
        x=add(hotX,originX);y=add(hotY,originY);
    }
};
} // namespace m7
