// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#pragma once
namespace surface6 {
// Registers as they are mapped, each at its own fixed place; the disk's are where its BAR says (NvmeMap::bar).
enum class DiskArea : unsigned { Clocks, Bus, Votes, Parf, Port, Disk, Registers, Smmu, Events, Count };
} // namespace surface6
