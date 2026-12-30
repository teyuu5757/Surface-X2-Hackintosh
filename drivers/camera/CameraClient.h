/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include "CameraAbi.h"
#ifdef __cplusplus
extern "C" {
#endif
/* One authorized CMIO stream, one serial consumer. No cached device handles. */
typedef struct ScClient ScClient;
uint32_t sc_available(void);
int sc_open(uint32_t lens, ScClient **client);
int sc_next(ScClient *client, uint8_t *bgra, size_t pitch, size_t outBytes, uint64_t *timestampNs);
void sc_close(ScClient **client);
#ifdef __cplusplus
}
#endif
