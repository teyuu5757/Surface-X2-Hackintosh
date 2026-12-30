// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
extern uint64_t clockNs;
inline uint64_t mach_absolute_time() { return clockNs; }
inline void absolutetime_to_nanoseconds(uint64_t t, uint64_t *ns) { *ns = t; }
