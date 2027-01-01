// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Bracket up to three ExitBootServices calls in memory already owned by the
// loader. No file, allocation, boot-service call or Stage 2 table access here.
#pragma once
#include "ProbePath.h"

enum { M6Before=0, M6Retry=1, M6Exited=2, M6Failed=3 };

static inline void M6EdgeSample(M6Ram *ram,unsigned status,M66Io *io,const volatile unsigned *regs)
{
    if (!ram || !ram->attempts || ram->attempts>3 || status>M6Failed) return;
    const M66Word *e=ram->probe.v;
    M66Record record={0};
    M66Word *v=record.v;
    unsigned at=2*(ram->attempts-1)+(status!=M6Before);
    if (at && M66Valid(&ram->exitProof,3) && ram->exitProof.v[M66_session]==e[M66_session]) {
        v[M66_edges]=ram->exitProof.v[M66_edges];
        v[M66_cursors]=ram->exitProof.v[M66_cursors];
        v[M66_exit_info]=ram->exitProof.v[M66_exit_info];
    }
    v[M66_magic]=M66_SIGNATURE; v[M66_phase]=3; v[M66_session]=e[M66_session];
    v[M66_efi_crc]=e[127]; v[M66_final_attempt]=ram->attempts;
    v[M66_fabric]=e[M66_fabric]; v[M66_smmu]=e[M66_smmu]; v[M66_sid]=e[M66_sid];
    v[M66_segment]=e[M66_segment]; v[M66_rid]=e[M66_rid]; v[M66_device]=e[M66_device];
    v[M66_command]=e[M66_command]; v[M66_pm]=e[M66_pm];
    v[M66_bar_lo]=e[M66_bar_lo]; v[M66_bar_hi]=e[M66_bar_hi];
    v[M66_pool]=ram->pool; v[M66_pool_bytes]=ram->bytes; v[M66_window]=e[M66_window];
    v[M66_result]=regs ? M66Sample(v,io,regs) : M66_NoMmio;
    // The phase reports the stream only. A translation walk is deliberately
    // stopped at the leaf. Report the actual mode only for a stable observation.
    unsigned state=!v[M66_stable] ? 1 : v[M66_ste_read] ? 16+(unsigned)(v[M66_ste0]&15) :
        v[M66_result]==M66_NoLeaf && !v[M66_parent] ? 2 :
        v[M66_result]==M66_ParentDenied ? 3 : v[M66_result]==M66_SteDenied ? 4 : 5;
    if (v[M66_producer]!=v[M66_consumer]) state|=32;
    v[M66_edges]|=(M66Word)(state|(status<<6))<<(8*at);
    v[M66_cursors]|=(v[M66_producer]&511)<<(9*at);
    v[M66_exit_info]|=(M66Word)1<<at;
    v[M66_exit_info]+=(io->us(io->ctx)-io->start)<<32;
    v[127]=M66Crc(&record);
    ram->exitProof=record;
}
