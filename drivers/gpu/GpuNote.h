// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// "sysctl debug.surface_gpu_now": the clock that was last set for the GPU and the highest it may have now, in MHz (0: nobody governs it), for how many
// microseconds it has worked since the start (32 bits, which begin again after 71 minutes of work), and its hottest sensor in tenths of a degree, -1 while
// that is not known. Everybody may read it and nobody may write it. One line of NAME=NUMBER. They are the numbers by which the driver chooses the clock,
// twenty times a second at the most: whoever reads makes nobody wait, and touches no hardware.
#pragma once
#include <IOKit/IOLib.h>
#include <sys/sysctl.h>

SYSCTL_DECL(_debug);
namespace m7 {
struct GpuNote {
    static inline unsigned mhz,top,busy;
    static inline int heat=-1;
    static void begin();
    static void say(unsigned now,unsigned most,unsigned busyUs,int tenths) {
        __atomic_store_n(&mhz,now,__ATOMIC_RELAXED);
        __atomic_store_n(&top,most,__ATOMIC_RELAXED);
        __atomic_store_n(&busy,busyUs,__ATOMIC_RELAXED);
        __atomic_store_n(&heat,tenths,__ATOMIC_RELAXED);
    }
    static int show(struct sysctl_oid *,void *,int,struct sysctl_req *req) {
        char text[96];
        snprintf(text,sizeof(text),"v=1 mhz=%u top=%u busyus=%u heat=%d",__atomic_load_n(&mhz,__ATOMIC_RELAXED),__atomic_load_n(&top,__ATOMIC_RELAXED),
                 __atomic_load_n(&busy,__ATOMIC_RELAXED),__atomic_load_n(&heat,__ATOMIC_RELAXED));
        return SYSCTL_OUT(req,text,strlen(text)+1);
    }
};
} // namespace m7
SYSCTL_OID_MANUAL(_debug,OID_AUTO,surface_gpu_now,CTLTYPE_STRING|CTLFLAG_RD|CTLFLAG_LOCKED,nullptr,0,m7::GpuNote::show,"A","Surface GPU: clock, work and temperature");
inline void m7::GpuNote::begin() {sysctl_register_oid(&sysctl__debug_surface_gpu_now);}
