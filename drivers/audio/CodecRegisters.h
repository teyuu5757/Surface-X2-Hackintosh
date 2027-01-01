// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#pragma once
#include <stdint.h>

namespace surface8::codecmap {
// Order is Codec::Page. Physical register extents, not page-rounded lengths.
constexpr uint64_t bases[] = {0x07660000, 0x06c90000, 0x06c80000, 0x07760000};
constexpr uint32_t limits[] = {0x2000, 0x1000, 0x10000, 0x20000};
}
