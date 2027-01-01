// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.7.5. The driver's side of MemoryVote.h: the places of the hardware, and the switch for root, "sysctl debug.surface_memory":
// 0 nothing is asked for from now on, 1 by the processors' work, 101 to 1212 fixed: a hundred times the cache's point, and the memory's.
#pragma once
#include <IOKit/IOLib.h>
#include <sys/sysctl.h>
#include "../../platform/HardBoard.h"
#include "MemoryVote.h"

SYSCTL_DECL(_debug);
static int memoryWanted = surface6::MemoryPace::byDefault;
static int memorySwitch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    int now = __atomic_load_n(&memoryWanted, __ATOMIC_RELAXED), to = 0, err = SYSCTL_OUT(req, &now, sizeof(now));
    if (err || !req->newptr) return err;
    if ((err = SYSCTL_IN(req, &to, sizeof(to)))) return err;
    if (!surface6::MemoryVote::may(to)) return EINVAL;
    __atomic_store_n(&memoryWanted, to, __ATOMIC_RELAXED);
    return 0;
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_memory, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, memorySwitch, "I", "Surface: how fast the memory is");

namespace surface6 {
struct MemoryClock {
    MemoryVote vote{};
    MemoryPace pace{};
    surface8::HardBoard *board = nullptr;
    unsigned sets = 0, fails = 0;

    // With a volume there and the platform's driver running. False: the memory stays as the firmware has it.
    bool begin()
    {
        using B = surface8::HardBoard;
        board = IONew(B, 1);
        if (!board) return false;
        *board = {};
        auto *copy = static_cast<uint8_t *>(IOMallocData(MemoryVote::databaseBytes));
        if (copy && board->open(1u << B::Rsc | 1u << B::CmdDb, 16384)) {
            for (unsigned i = 0; i < MemoryVote::databaseBytes; i += 4) { const uint32_t w = board->get(B::CmdDb, i); __builtin_memcpy(copy + i, &w, 4); }
            (void)vote.find(copy);
            board->hide(B::CmdDb);
        }
        if (copy) IOFreeData(copy, MemoryVote::databaseBytes);
        if (vote.known) sysctl_register_oid(&sysctl__debug_surface_memory);
        return vote.known;
    }
    // NEED: what the busiest core really works, in MHz.
    void follow(unsigned need, unsigned nowMs)
    {
        const int how = __atomic_load_n(&memoryWanted, __ATOMIC_RELAXED);
        if (!vote.known || !how || fails >= 5) return;
        unsigned cache = pace.next(need, nowMs), memory = cache;
        if (how != 1) { cache = unsigned(how) / 100 - 1; memory = unsigned(how) % 100 - 1; }
        if (cache == vote.at[MemoryVote::Cache] && memory == vote.at[MemoryVote::Memory]) return;
        if (vote.ask(*board, cache, memory)) ++sets; else ++fails;
    }
};
} // namespace surface6
