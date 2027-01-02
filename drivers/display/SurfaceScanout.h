// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include "FramePlace.h"
#include "Stretch.h"
#ifdef SURFACE_M7
#include "CursorLayer.h"
#include "PanelColor.h"
#include "../gpu/Broker.h"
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
    bool out = false;           // the system has put the display out: black, whatever comes meanwhile is only kept
    surface6::FramePlace place{}, coming{};     // of the picture that is shown, and of the next one; the display's driver sets COMING before it
    int32_t givenX = 0, givenY = 0;             // the pointer as the system gave it
    // The picture stands elsewhere from now on, and the pointer goes along.
    bool settlePlace()
    {
        if (coming == place) return false;
        place = coming;
        x = place.x(givenX);
        y = place.y(givenY);
        return true;
    }
    // A picture of another size than the panel, at its place and black around it. The rows go to the kept desktop, which has the panel's size, and from there on.
    void centre(const uint8_t *bytes, uint64_t stride, uint32_t ownW, uint32_t ownH)
    {
        const uint32_t w = uint32_t(coming.width), h = uint32_t(coming.height), left = uint32_t(coming.left), top = uint32_t(coming.top);
        const auto black = [](uint8_t *to, uint32_t pixels) { for (uint32_t i = 0; i < pixels; ++i) { to[4 * i] = to[4 * i + 1] = to[4 * i + 2] = 0; to[4 * i + 3] = 255; } };
        for (uint32_t j = 0; j < height; ++j) {
            uint8_t *dst = desktop + uint64_t(j) * width * 4;
            if (j < top || j >= top + h) black(dst, width);
            else {
                black(dst, left);
                if (coming.scaled) surface6::Stretch::row(dst + left * 4, j - top, w, h, bytes, stride, ownW, ownH);
                else __builtin_memcpy(dst + left * 4, bytes + (j - top) * stride, w * 4);
                black(dst + (left + w) * 4, width - left - w);
            }
            if (!out) __builtin_memcpy(output + uint64_t(j) * row, dst, width * 4);
        }
    }
#ifdef SURFACE_M7
    m7::CursorLayer *layer = nullptr;
    m7::Broker *broker = nullptr;
    bool gpuShadow = false, hwCursor = false;
    bool pending = false, visiblePosted = false, newer = false;
    bool carrying = false;
    bool tinting = false;       // what is PENDING is the colours, not the pointer
    unsigned tinted = 0, tintedAt = 0;  // the matrix on the panel (PanelColor.h), and with which route it was written
    bool tintless = false;      // the hardware did not take one
    bool tintOn = false;        // the panel's colours are changed now
    unsigned retries = 0;
    // rc26, on the native route. A pointer that moves by itself is sent at once,
    // as XnuDisplay::moveCursor does (sqlsec eaa3489), and the next one when it
    // is on the panel. rc25 sent it only in the last 1.6 ms before a refresh and
    // looked once whether it had landed: a timer a millisecond late, or a
    // panel that takes the flush at another line than assumed, cost a refresh.
    //
    // While frames come, the pointer still waits for the next of them (carry()),
    // but no longer than until HOLD microseconds are left. A flip that comes later
    // joins it (DisplayEngine.h), so neither costs the other a refresh.
    // 27.3-0.0.2: of a refresh of 16.7 ms, and as much of one of 8.35 ms at 120 Hz.
    static constexpr unsigned pointerHold = 10500, holdOf = 16667;
    unsigned refreshUs() const {
        auto *pace=broker && broker->trace.data ? broker->trace.data->pointer.pace:nullptr;
        return pace && pace->clock.total ? pace->clock.ns()/1000:holdOf;
    }
    void follow() {
        if (!broker || !broker->trace.data) return;
        auto &d=broker->trace.data->pointer;
        d.who=this;
        d.carry=[](void *p) {static_cast<SurfaceScanout *>(p)->carry();};
        d.idle=[](void *p) {(void)static_cast<SurfaceScanout *>(p)->pointerTurn();};
    }
    bool paced() const {
        if (!broker || !broker->trace.data || !broker->nativeReady()) return false;
        const auto &d=broker->trace.data->pointer;
        return d.edge && d.load && d.carry;
    }
    bool moved() const {
        return newer || (layer && layer->advertised && __atomic_load_n(&layer->pending,__ATOMIC_ACQUIRE));
    }
    bool pointerWaits() const {return paced() && hwCursor && (pending || moved());}
    // Microseconds that the pointer still waits for a frame.
    unsigned held() const {
        if (!paced()) return 0;
        const auto &d=broker->trace.data->pointer;
        const unsigned refresh=refreshUs(),hold=refresh*pointerHold/holdOf;
        const bool flipping=broker->nativePending() ||
            (d.landed && broker->trace.stamp && broker->trace.stamp()-d.landed<refresh+refresh/4);
        const unsigned left=flipping ? d.edge(broker->dpu.board):0;
        return left>hold ? left-hold:0;
    }
    // The pointer is written now, with the moves up to here.
    void sent() {
        if (!layer || !broker->trace.data) return;
        broker->trace.data->pointer.since=layer->taken;
        layer->taken=0;
    }
    // From the engine, before it writes a flip.
    // The distance of the picture that the panel has or is getting (PanelShift.h), and the one with which the pointer was last placed.
    int asideX=0, asideY=0;
    bool aside() {
        const int right=broker->shift.right(),down=broker->shift.down();
        const bool other=right!=asideX || down!=asideY;
        asideX=right;asideY=down;
        return other;
    }
    void carry() {
        if (carrying || !broker || !broker->onNative() || !ready || !hwCursor) return;
        auto &d=broker->dpu;
        carrying=true;
        // The engine has seen the flush before this one end.
        if (pending) {
            pending=false;
            if (tinting) tinting=false;
            else {
                m7::Broker::add(visiblePosted ? d.moves:d.hidden);
                if (broker->trace.stamp) broker->trace.data->pointer.arrived(broker->trace.stamp());
            }
        }
        if (layer && layer->advertised) layer->applyMotion(*this);
        const bool show=cursorVisible && cw && ch;
        auto &link=broker->trace.data->pointer;
        if (aside()) newer=true;                    // this frame stands elsewhere, and the pointer goes along
        if (newer && link.load && link.load(d.board,cursor,x+asideX,y+asideY,cw,ch,show)) {
            newer=false;
            link.riding=show ? 1:2;
            sent();
        }
        if (colour) recolour();
        carrying=false;
    }
    // On the display's thread, also while that waits. Microseconds until it
    // wants to be called again, 0: not before something moves.
    unsigned pointerTurn() {
        if (carrying || !hwCursor || !paced()) return 0;
        const unsigned next=pointerNext();
        if (next || !layer) return next;
        // A move from here on wakes this thread; one that came just before is seen here.
        __atomic_store_n(&layer->asleep,1u,__ATOMIC_SEQ_CST);
        return moved() ? 200:0;
    }
    unsigned pointerNext() {
        auto &d=broker->dpu;
        if (m7::Broker::read(d.phase)==m7::Broker::InFlight) return moved() ? 400:0;
        const auto &link=broker->trace.data->pointer;
        if (pending) {
            const int result=d.poll(d.board);
            // serviceCursor() counts how long that takes.
            if (!result) return link.due ? link.due(d.board):400;
            settle(result);
            if (!hwCursor) return 0;
        }
        if (!moved()) return 0;
        if (const unsigned wait=held()) return wait+20;
        if (layer && layer->advertised) layer->applyMotion(*this);
        if (newer) drawCursor(false);
        if (!hwCursor) return 0;
        return pending && link.due ? link.due(d.board):400;
    }
    void settle(int result) {
        const bool colours=tinting;
        pending=tinting=false;
        if (result<=0) {leaveHardware(14);drawCursor(false);return;}
        if (colours) return;
        m7::Broker::add(visiblePosted && result==1 ? broker->dpu.moves:broker->dpu.hidden);
        if (broker->trace.data && broker->trace.stamp) broker->trace.data->pointer.arrived(broker->trace.stamp());
    }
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
        settle(result);
        if (newer) drawCursor(false);
    }
    // The colours the system wants on the finished picture, from COLOUR (PanelColor.h): they go with the next flip or, while
    // there are none, in a flush of their own, which is looked after like the pointer's. Without a matrix nothing is ever written.
    const surface6::PanelColor *colour=nullptr;
    void recolour() {
        if (!colour || tintless || !ready || !broker || !broker->trace.data || !m7::Broker::read(broker->dpu.enabled) || broker->dark()) return;
        auto &d=broker->dpu;
        auto &link=broker->trace.data->pointer;
        if (!link.tint || !d.poll) return;
        const unsigned route=m7::Broker::read(d.tries);
        if (!colour->newer(tinted) && (!tinted || route==tintedAt)) return;
        if (!carrying && (pending || m7::Broker::read(d.phase)==m7::Broker::InFlight || broker->nativePending())) return;
        unsigned words[9];
        bool on;
        const unsigned serial=colour->read(words,on);
        if (!serial) return;                    // being written at this moment
        // A matrix that changes nothing, on a panel where nothing is changed: the hardware is not touched for it.
        const int result=on || tintOn ? link.tint(d.board,words,on):2;
        if (!result) return;                    // busy; the next refresh asks again
        tinted=serial;tintedAt=route;
        tintless=result<0;
        tintOn=on && result>0;
        if (result==2) return;
        if (carrying) return;                   // the flip takes it along
        pending=tinting=true;
        retries=0;
    }
    void leaveHardware(unsigned why=0) {
        if (!broker || !m7::Broker::read(broker->dpu.enabled)) return;
        if (broker->advanceDisplay(true)<0) why=12;
        if (broker->dpu.slot && ready && desktop && output) {
            auto &d=broker->dpu;
            if (d.recover) {
                d.recover(d.board,d.slot,desktop);
                // The picture comes back from the panel, and the processor shows it at its own place.
                const unsigned was=d.slot<3 ? d.slot:0;
                m7::PanelShift::undo(desktop,width,height,width*4,broker->shift.x[was],broker->shift.y[was]);
            }
            __builtin_memcpy(output,desktop,row*height);
        }
        broker->resetDisplay(why);
        pending=newer=hwCursor=tinting=false;
        gpuShadow=false;
    }
#endif

    // Pair by pair. The screen's memory is mapped past the caches, and there memset()'s own instruction for zeros (DC ZVA) is a fault: the first time
    // that the display went dark, 27.3-0.9.38 on the Surface, it stopped the kernel.
    static void blacken(uint8_t *to, uint64_t bytes)
    {
        for (uint64_t at = 0; at + 16 <= bytes; at += 16) __asm__ volatile("stp xzr, xzr, [%0]" :: "r"(to + at) : "memory");
        for (uint64_t at = bytes & ~15ull; at < bytes; ++at) reinterpret_cast<volatile uint8_t *>(to)[at] = 0;
        __asm__ volatile("dsb oshst" ::: "memory");
    }
    // The display is out: an OLED that shows black gives no light and does not wear. The desktop is kept, and is there again at once.
    void goOut()
    {
        if (out) return;
#ifdef SURFACE_M7
        leaveHardware();
#endif
        out = true;
        if (ready && output) blacken(output, row * height);
    }
    void comeBack()
    {
        if (!out) return;
        out = false;
        if (!ready || !output || !desktop) return;
        for (unsigned j = 0; j < height; ++j) __builtin_memcpy(output + j * row, desktop + j * width * 4, width * 4);
        drawCursor(false);
    }

    struct Pixels {
        const uint8_t *bytes;
        uint64_t stride;
        uint32_t w, h;
#ifdef SURFACE_M7
        m7::FrameSource source{};
#endif
        uint32_t shownW = 0, shownH = 0;        // of a pointer over a scaled desktop, its size there
    };

    void drawCursor(bool restore)
    {
        if (out) return;
#ifdef SURFACE_M7
        if (ready && broker && m7::Broker::read(broker->dpu.enabled) &&
            !broker->dark() &&
            (hwCursor || m7::Broker::read(broker->state)==m7::Broker::Open)) {
            auto &d=broker->dpu;
            if (restore && hwCursor) return;
            if (!restore && d.pointer) {
                if (pending || carrying || m7::Broker::read(d.phase)==m7::Broker::InFlight ||
                    (hwCursor && held())) {newer=true;return;}
                const bool show=cursorVisible && cw && ch;
                newer=false;
                aside();
                if (d.pointer(d.board,cursor,x+asideX,y+asideY,cw,ch,show)) {
                    if (d.poll) {
                        pending=true;
                        sent();
                        if (broker->trace.data && broker->trace.data->pointer.pace) ++broker->trace.data->pointer.pace->alone;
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
        if (!restore && layer) m7::CursorLayer::count(layer->cpu);
#endif
        for (uint32_t j = 0; j < ch; ++j) {
            const int64_t dy = (int64_t)y + j;
            if (dy < 0 || dy >= height) continue;
            for (uint32_t i = 0; i < cw; ++i) {
                const int64_t dx = (int64_t)x + i;
                if (dx < 0 || dx >= width) continue;
                const auto *bg = desktop + (dy * width + dx) * 4;
                auto *out = output + dy * row + dx * 4;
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
        givenX = px;
        givenY = py;
        px = place.x(px);
        py = place.y(py);
#ifdef SURFACE_M7
        if (hwCursor && x==px && y==py && visible==cursorVisible && broker &&
            m7::Broker::read(broker->dpu.enabled) && !broker->dark()) return;
#endif
        if (cursorVisible) drawCursor(true);
        x = px;
        y = py;
        cursorVisible = visible;
        drawCursor(false);
    }

#ifdef SURFACE_M7
    // rc22. Hands a frame to the GPU, which copies it behind the commands that draw it, and does not wait. No pointer to its pixels
    // is needed. The first frame is the CPU's.
    bool presentQueued(const Pixels &frame, const Pixels *pointer)
    {
        if (!broker || !ready || !frame.source.memory) return false;
        const bool visible = pointer ? (pointer->w && pointer->h) : (cursorVisible && cw && ch);
        return broker->presentNative(&frame.source, visible);
    }
#endif

    // Null layer leaves its old contents intact. An explicit empty
    // pointer layer hides the cursor. No source pointer survives the call.
    // QUEUED: presentQueued() has taken the frame already.
    void present(const Pixels *frame, const Pixels *pointer, int32_t px, int32_t py, bool queued = false)
    {
        (void)queued; // only the builds with a GPU have presentQueued()
        bool settled = false; (void)settled;
        if (frame) {
            bool copied = false;
#ifdef SURFACE_M7
            if (broker) {
                // Keep the previous pointer visible during staging. The
                // shadow remains cursor-free, including after sparse draws.
                const bool previous = ready && gpuShadow;
                copied = queued;
                if (previous && copied && cursorVisible && cw && ch) drawCursor(true);
                if (!copied) {
                    // A busy GPU must not tear down the display's pictures.
                    // Repaint GOP, then latch it below.
                    if (!m7::Broker::read(broker->dpu.enabled))
                        pending=newer=hwCursor=false;
                    else if (broker->dark() ||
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
                if (coming.width) centre(frame->bytes, frame->stride, frame->w, frame->h);
                else for (unsigned j = 0; j < height; ++j) {
                    uint8_t *dst = desktop + j * bytes;
                    __builtin_memcpy(dst, frame->bytes + j * frame->stride, bytes);
                    if (out) continue;
                    __builtin_memcpy(output + j * row, dst, bytes);
                }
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
            settled = settlePlace();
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
            givenX = px;
            givenY = py;
            x = place.x(px);
            y = place.y(py);
            const bool other = pointer->w && pointer->h && pointer->shownW && pointer->shownH && pointer->shownW <= cursorMax && pointer->shownH <= cursorMax;
            cw = other ? pointer->shownW : pointer->w;
            ch = other ? pointer->shownH : pointer->h;
            if (other) for (unsigned j = 0; j < ch; ++j) surface6::Stretch::row(cursor + j * cw * 4, j, cw, ch, pointer->bytes, pointer->stride, pointer->w, pointer->h);
            else for (unsigned j = 0; j < ch; ++j)
                __builtin_memcpy(cursor + j * cw * 4, pointer->bytes + j * pointer->stride, cw * 4);
        }
        // A main-only swap leaves a latched independent plane intact.
#ifdef SURFACE_M7
        if (frame && !pointer && !settled && hwCursor && broker && m7::Broker::read(broker->dpu.enabled) &&
            !broker->dark()) return;
#endif
        drawCursor(false);
    }
};
