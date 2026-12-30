/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Compile this unit instead of the Yoga variant. The builders reference
 * preprocessor constants; keeping the source in one place prevents drift.
 * Separate translation unit so no board defines leak into QcomGlink. */
#include "SurfaceReach.h"
#define x1e_ar_config_playback_shmem surface8_base_shmem
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-audio/X1EAudioReach.c"
#undef x1e_ar_config_playback_shmem

/* The media-format length covers the PCM descriptor and one byte per
 * channel. Keep the enclosing APM parameter padded to 8 bytes. Guard the
 * layout before rewriting the inner length in the upstream builder. */
uint32_t x1e_ar_config_playback_shmem(uint8_t *out, uint32_t cap, uint32_t port,
                                       uint32_t token, const X1EArFormat *f)
{
    if (!out || !f || f->channels != 2 || f->bits != 16 || f->rate != 48000) return 0;
    const uint32_t param = X1E_GPR_HEADER_BYTES + CMD_HEADER;
    const uint32_t media = param + PARAM_HEADER;
    const uint32_t pcm = 16u + f->channels;
    const uint32_t count = surface8_base_shmem(out, cap, port, token, f);
    if (count != media + align8(12u + pcm) || count > cap ||
        le32(out + param) != X1E_AR_IID_PLAY_SHMEM ||
        le32(out + param + 4) != PARAM_MEDIA_FORMAT ||
        le32(out + param + 8) != count - media ||
        le32(out + media + 4) != MEDIA_PCM) return 0;
    W packet = {out, count, cap, 0};
    set32(&packet, media + 8, pcm);
    return count;
}
