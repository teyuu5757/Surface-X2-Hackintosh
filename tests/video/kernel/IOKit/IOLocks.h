// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#pragma once
#include "IOLib.h"
struct IOLock { std::mutex m; bool held = false; };
inline IOLock *IOLockAlloc() { return new IOLock; }
inline void IOLockFree(IOLock *l) { delete l; }
inline void IOLockLock(IOLock *l) { l->m.lock(); l->held = true; }
inline void IOLockUnlock(IOLock *l) { l->held = false; l->m.unlock(); }
