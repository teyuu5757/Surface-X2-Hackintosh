// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// All input and output rows are linear BGRA. The firmware mapping is
// write-only. A tightly packed copy of the last desktop backs the cursor.
struct SurfaceScanout {
    static constexpr uint32_t cursorMax = 256;
    static constexpr uint32_t cursorBytes = cursorMax * cursorMax * 4;
    // X1EGopDisplay's interpretation of CPU Metal's linear '&BGA' plane.
    // Some IOSurfaces describe a 16-line tile row instead of a pixel row.
    static constexpr bool losslessValidBpe(uint64_t bpe)
    {
        return bpe == 4u || bpe == 1u || bpe == 1024u;
    }

    static constexpr uint64_t losslessLinearRowBytes(uint64_t planeRowBytes, uint64_t width)
    {
        const uint64_t linear = planeRowBytes / 16u;
        if (width && (planeRowBytes % 16u) == 0 && linear >= width * 4u &&
            linear < ((width + 15u) & ~15ULL) * 4u + 64u)
            return linear;
        return planeRowBytes;
    }

    uint32_t width, height, row;
    uint8_t *output, *desktop, *cursor;
    bool ready;
    int32_t x, y;
    uint32_t cw, ch;
    bool cursorVisible = true;

    struct Pixels {
        const uint8_t *bytes;
        uint64_t stride;
        uint32_t w, h;
    };

#ifdef M6_TABLET
    unsigned turns = 0;
    void rotatedFrame()
    {
        // 3:2 panel. In portrait sample two of every three source pixels
        // on both axes. Write complete contiguous rows to the GOP mapping.
        const auto *src = reinterpret_cast<const uint32_t *>(desktop);
        for (unsigned j = 0; j < height; ++j) {
            auto *dst = reinterpret_cast<uint32_t *>(output + j * row);
            if (turns == 2) {
                for (unsigned i = 0; i < width; ++i)
                    dst[i] = src[(height - 1 - j) * width + width - 1 - i];
            } else {
                const unsigned x0 = turns == 1 ? j : height - 1 - j;
                for (unsigned i = 0; i < 1280; ++i) {
                    unsigned y0 = turns == 1 ? 1279 - i : i;
                    dst[800 + i] = src[(y0 * 3 / 2) * width + x0 * 3 / 2];
                }
            }
        }
    }
    bool rotate(unsigned next)
    {
        if (!ready || next > 3 || width != 2880 || height != 1920 || row != width * 4) return false;
        if (turns == next) return true;
        turns = next;
        if (turns & 1) __builtin_memset(output, 0, row * height);
        if (turns) rotatedFrame();
        else __builtin_memcpy(output, desktop, row * height);
        drawCursor(false);
        return true;
    }
#endif

    void drawCursor(bool restore)
    {
        if (!ready || !cw || !ch || (!restore && !cursorVisible)) return;
        for (uint32_t j = 0; j < ch; ++j) {
            const int64_t dy = (int64_t)y + j;
            if (dy < 0 || dy >= height) continue;
            for (uint32_t i = 0; i < cw; ++i) {
                const int64_t dx = (int64_t)x + i;
                if (dx < 0 || dx >= width) continue;
                const auto *bg = desktop + (dy * width + dx) * 4;
                auto *out = output + dy * row + dx * 4;
#ifdef M6_TABLET
                if (turns == 2) out = output + (height - 1 - dy) * row + (width - 1 - dx) * 4;
                if (turns & 1) {
                    if (dx % 3 == 2 || dy % 3 == 2) continue;
                    const unsigned sx = (dx * 2 + 1) / 3, sy = (dy * 2 + 1) / 3;
                    out = output + (turns == 1 ? sx : 1919 - sx) * row +
                          (800 + (turns == 1 ? 1279 - sy : sy)) * 4;
                }
#endif
                const auto *fg = cursor + (j * cw + i) * 4;
                if (restore || !fg[3]) {
                    __builtin_memcpy(out, bg, 4);
                    continue;
                }
                // Cursor colors are already premultiplied by alpha.
                for (unsigned c = 0; c < 3; ++c) {
                    unsigned v = fg[c] + (bg[c] * (255 - fg[3]) + 127) / 255;
                    out[c] = v > 255 ? 255 : v;
                }
                out[3] = 255;
            }
        }
    }

    void moveCursor(int32_t px, int32_t py, bool visible)
    {
        if (cursorVisible) drawCursor(true);
        x = px;
        y = py;
        cursorVisible = visible;
        drawCursor(false);
    }

    // Null layer leaves its old contents intact. An explicit empty
    // pointer layer hides the cursor. No source pointer survives the call.
    void present(const Pixels *frame, const Pixels *pointer, int32_t px, int32_t py)
    {
        if (frame) {
            const uint32_t bytes = width * 4;
            for (unsigned j = 0; j < height; ++j) {
                uint8_t *dst = desktop + j * bytes;
                __builtin_memcpy(dst, frame->bytes + j * frame->stride, bytes);
#ifdef M6_TABLET
                if (turns) continue;
#endif
                __builtin_memcpy(output + j * row, dst, bytes);
            }
#ifdef M6_TABLET
            if (turns) rotatedFrame();
#endif
            ready = true;
        } else if (pointer) {
            drawCursor(true);
        }
        if (pointer) {
            x = px;
            y = py;
            cw = pointer->w;
            ch = pointer->h;
            for (unsigned j = 0; j < ch; ++j)
                __builtin_memcpy(cursor + j * cw * 4, pointer->bytes + j * pointer->stride, cw * 4);
        }
        drawCursor(false);
    }
};
