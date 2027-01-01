// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.1.12. The audio processor's shares of the system cache (LLCC). To save power it works out of the cache alone at times ("island"), and
// ends itself when nobody has set that share up: "Island SCID 12 is not configured" (27.3-0.1.11, when the microphones were opened while the
// light sensor ran). Only its own three, and only those that nobody has set up yet. It turns them on by itself.
// Since 27.3-1.0.15 the platform's driver writes them, for all drivers and with one lock (platform/SystemCache.h); the values are the same.
#pragma once
#include "../../platform/SystemCache.h"

namespace surface8 {
struct CacheShare {
    static constexpr unsigned shares[3] = {12, 6, 22};      // island, sound, its hardware
    uint32_t before[3]{}, after[3]{};
    unsigned why[3]{};
    // CLIENT: surface6::PlatformClient. True when all three are set up.
    template<class Client> bool run(Client &client)
    {
        bool good = true;
        for (unsigned i = 0; i < 3; ++i) {
            surface6::CacheAsk a{};
            if (!client.lookCache(shares[i], a)) return false;
            before[i] = a.size;
            if (!client.changeCache(surface6::CacheAsk::SetUp, shares[i], a)) return false;
            after[i] = a.size;
            why[i] = a.why;
            good &= !a.why && a.size;
        }
        return good;
    }
};
} // namespace surface8
