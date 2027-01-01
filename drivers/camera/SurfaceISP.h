/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
 * Surface Pro 2076 user-space preview. Uses the CameraAbi.h RGB contract.
 * The caller owns three disjoint ranges and holds a live capture lease.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "CameraAbi.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Render one frame into a dedicated 1280x720 BGRA8 buffer, pitch in bytes.
 * SC_LE16 is right-justified. Mirror applies after mount rotation.
 * Failure clears the supplied output buffer. No raw or processed frame is
 * retained. Caller must check the lease again immediately before publishing.
 */
bool sc_render(const ScFrame *frame, const uint8_t *raw, size_t rawBytes,
               uint8_t *bgra, size_t pitch, size_t outBytes, bool mirror);

#ifdef __cplusplus
}
#endif
