/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * 27.3-0.1.9. What SurfaceCamera.cpp in the kernel and the camera extension (cmio/) agree on. Frame metadata adapted from Guoguang eaa3489,
 * X1ECameraABI.h. Here one client at a time opens one camera, and starts it by a call of its own; there is no public way to read a picture.
 *
 * The memory that the client sees, only to be read: this header in the first SC_PAGE, then SC_SLOTS places of SC_MAP_BYTES(bytes) each, of which
 * SLOT has the picture between SC_NEXT and SC_ACK. */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define SC_CLASS "SurfaceCamera"
#define SC_CLIENT "SurfaceCameraClient"
#define SC_LENSES "SurfaceRGBMask"
#define SC_MAGIC 0x53434331u
#define SC_VERSION 2u
#define SC_OUTPUT_WIDTH 1280u
#define SC_OUTPUT_HEIGHT 720u
#define SC_MAX_STRIDE 9216u
#define SC_MAX_BYTES (SC_MAX_STRIDE * 3456u)
#define SC_PAGE 16384u
#define SC_SLOTS 3u
#define SC_MAP_BYTES(n) (((n) + SC_PAGE - 1u) & ~(SC_PAGE - 1u))
enum { SC_FRONT, SC_REAR, SC_IR };
enum { SC_RAW10 = 1, SC_LE16 = 2 };
enum { SC_RGGB = 1, SC_BGGR, SC_GRBG, SC_GBRG };
enum { SC_START, SC_NEXT, SC_ACK, SC_STOP };
enum { SC_IMAGE = 0 };

typedef struct ScFrame {
    uint32_t magic, version, lens, sequence;
    uint32_t width, height, stride, bytes;
    uint32_t packing, bayer, black, rotation;
    uint64_t timestampNs;
    uint32_t slot, reserved;
} ScFrame;

static inline bool sc_valid_frame(const ScFrame *f, size_t rawBytes) {
    if (!f || f->magic != SC_MAGIC || f->version != SC_VERSION ||
        f->lens > SC_REAR || !f->sequence || !f->timestampNs ||
        f->slot >= SC_SLOTS || f->reserved || f->width < SC_OUTPUT_WIDTH ||
        f->height < SC_OUTPUT_HEIGHT || f->width > 4608 || f->height > 3456 ||
        (f->width & 3u) || (f->height & 1u) || f->stride > SC_MAX_STRIDE ||
        f->bayer < SC_RGGB || f->bayer > SC_GBRG || f->black >= 1023 ||
        (f->rotation != 0 && f->rotation != 180)) return false;
    const uint32_t minRow = f->packing == SC_RAW10 ? f->width / 4 * 5 :
                            f->packing == SC_LE16 ? f->width * 2 : 0;
    return minRow && f->stride >= minRow && f->bytes == f->stride * f->height &&
           f->bytes <= rawBytes;
}
