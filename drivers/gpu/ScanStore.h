// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The two pictures that the display engine can show directly, and the pointer's:
// memory that the loader set aside, in its map (platform/handoff/WifiRam.h). Its
// place is known from the start of the system. rc29: so the GPU maps it when it
// starts, without a lit display, and DisplayBoard.h looks at the hardware of the
// display later and has to come to the same place.
#pragma once
#include "Broker.h"
#include "GpuBoot.h"
#include "../../platform/handoff/ProbeKernel.h"
#include "../../platform/smmu/WifiStage2.h"

namespace m7 {
// 0, or the reason that goes into the journal. Fills in the first fields of the
// display's record. On success PROOF keeps the map until releaseMaps().
inline unsigned scanStore(surface6::ProbeMemory &proof,Broker &b,unsigned session,unsigned &store) {
    auto &d=b.dpu;
    proof.pair[0]={};proof.pair[1]={};
    const unsigned window=proof.arg("m6-win");
    auto *v=proof.pair[1].v;
    v[M66_session]=session;v[M66_efi_crc]=proof.arg("m66-crc");
    d.low=b.console && b.console<=0x100000000ULL-panelBytes;
    if (!session || !v[M66_efi_crc] || !window) return 16;
    // rc28: from the platform's driver. Until rc27 the SAM's had it, and only
    // after its wait and its look at the radios.
    surface6::PlatformClient platform;
    if (!platform.find(5)) return 17;
    d.copy=proof.handoff(window,platform.service);
    platform.close();
    if (!d.copy) return 18;
    if (proof.pair[0].v[M66_session]!=session) return 19;
    auto *ram=proof.ram;
    d.proof=ram->displayProof;
    const unsigned size=ram->displayBytes, gop=unsigned(b.console);
    store=ram->displayBase;
    d.room=size==M7_DISPLAY_STORE ? 2:size==M7_CURSOR_STORE ? 1:0;
    if (!d.low) return 20;
    if (ram->displayTag!=M7_TAG || !d.room) return 21;
    d.cover=M6Cover(ram,store,size,1,1).reason;
    if (store<0x90000000u ||
        (store&0xffffffu) || store>0x100000000ULL-size ||
        M6Stage2::intersect(store,size,ram->pool,ram->bytes) ||
        M6Stage2::intersect(store,size,gop,panelBytes) ||
        d.cover) return 2;
    return d.proof!=31 ? 22:0;
}
} // namespace m7
