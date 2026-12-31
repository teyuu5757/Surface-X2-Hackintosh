// SPDX-License-Identifier: BSD-2-Clause-Patent
// rc29. The GPU has a service of its own (SurfaceGPU.cpp). Until rc28 its worker
// belonged to the display's driver and began once the display was lit.
// The Broker is what the GPU, the display and the clients of Metal share. It is
// made when this extension is loaded, before either of its services starts, and
// stays: neither has to wait for the other to have it.
#pragma once
#include "Broker.h"

namespace m7 {
bool makeBroker();              // from the extension's start routine, once
Broker &broker();
uint64_t consoleFrame();        // the firmware's picture, checked page by page; 0: none to use
} // namespace m7
