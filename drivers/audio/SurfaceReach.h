/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Packet ABI and compact graph from sqlsec/Snapdragon-Hackintosh eaa3489.
 * Instance allocation per Omarchy's GLYMUR-Microsoft-Surface-Laptop-8.m4
 * (ca055350ee, also selected for Surface Pro 12). Fixed 48 kHz stereo.
 * No logger or DSP-side gain: the endpoint format stays fixed, HAL owns
 * software volume. The compact path still needs a Surface APM trace. */
#pragma once
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-audio/X1EGpr.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-audio/X1EAudioReach.h"

#if X1E_AR_SG_PLAY != 0x4002 || X1E_AR_SG_CAPTURE != 0x4004 || \
    X1E_AR_IID_SPK_DMA != 0x6052 || X1E_AR_IID_MIC_DMA != 0x6180
#error Reconcile the upstream compact graph with the Surface topology first
#endif

/* Keep the original packet codec private to this driver. Both this
 * translation unit and the controller must see the same instance IDs. */
#undef X1E_AR_SG_PLAY
#undef X1E_AR_SG_CAPTURE
#undef X1E_AR_IID_PLAY_SHMEM
#undef X1E_AR_IID_PLAY_DEC
#undef X1E_AR_IID_PLAY_CNV
#undef X1E_AR_IID_PLAY_MFC
#undef X1E_AR_IID_CAP_MFC
#undef X1E_AR_IID_CAP_CNV
#undef X1E_AR_IID_CAP_ENC
#undef X1E_AR_IID_CAP_SHMEM

#define X1E_AR_SG_PLAY        0x4001u
#define X1E_AR_SG_CAPTURE     0x4003u
#define X1E_AR_IID_PLAY_SHMEM 0x6001u
#define X1E_AR_IID_PLAY_DEC   0x6002u
#define X1E_AR_IID_PLAY_CNV   0x6003u
#define X1E_AR_IID_PLAY_MFC   0x6005u
#define X1E_AR_IID_CAP_MFC    0x6021u
#define X1E_AR_IID_CAP_CNV    0x6022u
#define X1E_AR_IID_CAP_ENC    0x6023u
#define X1E_AR_IID_CAP_SHMEM  0x6024u
