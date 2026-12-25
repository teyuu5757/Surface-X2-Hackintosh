// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#ifdef SURFACE_M7
#include "../surface-m7/CursorLayer.h"
#include "../surface-m7/MetalBridge.h"
#endif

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
#ifdef SURFACE_M7
    m7::CursorLayer *layer = nullptr;
    m7::Broker *broker = nullptr;
    bool gpuShadow = false, hwCursor = false;
    bool pending = false, visiblePosted = false, newer = false;
    unsigned retries = 0;
    // Position changes coalesce while the previous glyph is in flight.
    // Only the display timer advances the timeout, never the input rate.
    void serviceCursor() {
        if (!broker) return;
        int frame=broker->advanceDisplay(false);
        if (!frame) return;
        if (frame<0) {leaveHardware(12);drawCursor(false);return;}
        if (!pending) {
            if (newer) drawCursor(false);
            return;
        }
        auto &d=broker->dpu;
        if (!m7::Broker::read(d.enabled)) {pending=hwCursor=false;return;}
        const int result=d.poll(d.board);
        if (!result && ++retries<4) return;
        pending=false;
        if (result<=0) {leaveHardware(14);drawCursor(false);return;}
        m7::Broker::add(visiblePosted && result==1 ? d.moves:d.hidden);
        if (newer) drawCursor(false);
    }
    void leaveHardware(unsigned why=0) {
        if (!broker || !m7::Broker::read(broker->dpu.enabled)) return;
        if (broker->advanceDisplay(true)<0) why=12;
        if (broker->dpu.slot && ready && desktop && output) {
            auto &d=broker->dpu;
            if (d.recover) d.recover(d.board,d.slot,desktop);
            __builtin_memcpy(output,desktop,row*height);
        }
        broker->resetDisplay(why);
        pending=newer=hwCursor=false;
        gpuShadow=false;
    }
#endif

    struct Pixels {
        const uint8_t *bytes;
        uint64_t stride;
        uint32_t w, h;
#ifdef SURFACE_M7
        m7::FrameSource source{};
#endif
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
#ifdef SURFACE_M7
        leaveHardware();
        gpuShadow = false;
#endif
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
#ifdef SURFACE_M7
        if (ready && broker && m7::Broker::read(broker->dpu.enabled) &&
            !m7::Broker::read(broker->suspended) &&
            (hwCursor || m7::Broker::read(broker->state)==m7::Broker::Open)) {
            auto &d=broker->dpu;
            if (restore && hwCursor) return;
            if (!restore && d.pointer) {
                if (pending || m7::Broker::read(d.phase)==m7::Broker::InFlight) {newer=true;return;}
                const bool show=cursorVisible && cw && ch;
                newer=false;
                if (d.pointer(d.board,cursor,x,y,cw,ch,show)) {
                    if (d.poll) {
                        pending=true;
                        visiblePosted=show;
                        retries=0;
                    } else m7::Broker::add(show ? d.moves:d.hidden);
                    hwCursor=true;
                    return;
                }
                leaveHardware(13);
            }
        } else if (hwCursor) leaveHardware();
#endif
        if (!ready || !cw || !ch || (!restore && !cursorVisible)) return;
#ifdef SURFACE_M7
        if (restore && broker && broker->erase(*this)) return;
        if (!restore && broker && (!layer || !layer->advertised) && broker->compose(*this)) return;
        if (!restore && layer) {
            if (layer->get()==m7::CursorLayer::Wanted) layer->capture(*this);
            if (layer->present(*this)) return;
            m7::CursorLayer::count(layer->cpu);
        }
#endif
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
#ifdef SURFACE_M7
        if (hwCursor && x==px && y==py && visible==cursorVisible && broker &&
            m7::Broker::read(broker->dpu.enabled) && !m7::Broker::read(broker->suspended)) return;
#endif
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
            bool copied = false;
#ifdef SURFACE_M7
            if (broker) {
                // Keep the previous pointer visible during staging. The
                // shadow remains cursor-free, including after sparse draws.
                const bool previous = ready && gpuShadow;
                const bool visible = pointer ? (pointer->w && pointer->h) :
                                                (cursorVisible && cw && ch);
#ifdef M6_TABLET
                if (turns) m7::Broker::add(broker->rotated);
                else
#endif
                    copied = broker->present(frame->bytes,frame->stride,desktop,output,
                                             width,height,row,previous,visible,
                                             frame->source.memory ? &frame->source:nullptr);
                if (previous && copied && cursorVisible && cw && ch) drawCursor(true);
                if (!copied) {
                    // A busy GPU lease must not tear down an independent
                    // display route. Repaint GOP, then latch it below.
                    if (!m7::Broker::read(broker->dpu.enabled))
                        pending=newer=hwCursor=false;
                    else if (m7::Broker::read(broker->suspended) ||
                             m7::Broker::read(broker->state)==m7::Broker::Failed)
                        leaveHardware();
                    m7::Broker::add(broker->cpuFrames);
                }
            }
            gpuShadow = copied;
#endif
            // All main-frame paths join before updating the pointer image.
            // A cursor-only swap still avoids the full-frame transfer.
            if (!copied) {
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
#ifdef SURFACE_M7
                if (broker && broker->dpu.slot && m7::Broker::read(broker->dpu.enabled)) {
                    auto &d=broker->dpu;
                    if (broker->advanceDisplay(true)>0 && d.flip && d.flip(d.board,0)) d.slot=0;
                    else {
                        broker->resetDisplay(12);
                        pending=newer=hwCursor=false;
                    }
                }
#endif
            }
            ready = true;
        } else if (pointer) {
            drawCursor(true);
        }
        if (pointer) {
#ifdef SURFACE_M7
            if (layer && layer->advertised) {
                // A null layer-1 swap hides the old image. A new nonempty
                // swap re-enables it even after an earlier hide parameter.
                cursorVisible=pointer->w && pointer->h;
                layer->place(px,py);
            }
#endif
            x = px;
            y = py;
            cw = pointer->w;
            ch = pointer->h;
            for (unsigned j = 0; j < ch; ++j)
                __builtin_memcpy(cursor + j * cw * 4, pointer->bytes + j * pointer->stride, cw * 4);
        }
        // A main-only swap leaves a latched independent plane intact.
#ifdef SURFACE_M7
        if (frame && !pointer && hwCursor && broker && m7::Broker::read(broker->dpu.enabled) &&
            !m7::Broker::read(broker->suspended)) return;
#endif
        drawCursor(false);
    }
};
