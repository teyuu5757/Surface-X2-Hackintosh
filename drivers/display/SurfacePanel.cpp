// SPDX-License-Identifier: MIT
// rc32, Surface 2076 only. See SurfacePanel.h. The backlight's service and its own
// thread for the hardware are X1EBacklight, as in Guoguang's driver (eaa3489).
#include <IOKit/IOLib.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include "PanelDriver.h"
#include "SurfacePanel.h"
#include "../../platform/Platform.h"

namespace surface6 {
static unsigned wanted, shown, ending;

bool SurfacePanel::probe()
{
    const unsigned board = [] { unsigned v = 0; return PE_parse_boot_argn("m6-board", &v, sizeof(v)) ? v : 0; }();
    const bool known = M6Has(board, M6_DISPLAY) && oled.probe();
    if (!known) oled.close();
    oled.snapshot();
    return known;
}

// Ten times in a second: what the touch driver has left at the resource service.
static void requests(void *arg, wait_result_t)
{
    auto *b = static_cast<X1EBacklight *>(arg);
    unsigned level = 0, told = 0;
    while (!__atomic_load_n(&ending, __ATOMIC_ACQUIRE)) {
        const unsigned pct = unsigned(numberResource("SurfaceEdgeLevel"));
        if (pct >= 15 && pct <= 90 && pct != level) {
            const uint64_t q = (uint64_t(pct) * x1e_bl::kMaxNitsDefault << 16) / 100;
            if (b->requestNits(q, X1EBacklight::kSourceNits) == kIOReturnSuccess) level = pct;
        }
        __atomic_store_n(&wanted, unsigned(numberResource("SurfaceRotationRequest")), __ATOMIC_RELEASE);
        const unsigned now = __atomic_load_n(&shown, __ATOMIC_ACQUIRE);
        if (now != told) {
            auto *r = IOService::getResourceService();
            if (r && r->setProperty("SurfaceRotationApplied", now, 32)) told = now;
        }
        IOSleep(100);
    }
    b->release();
    thread_terminate(current_thread());
}

void SurfacePanel::publish(IOService *display)
{
    if (__atomic_load_n(&oled.control, __ATOMIC_ACQUIRE)) return;
    if (auto *b = X1EBacklight::create(display)) {
        oled.panel.stage = Published;
        __atomic_store_n(&oled.control, b, __ATOMIC_RELEASE);
        thread_t t;
        b->retain();
        if (kernel_thread_start(requests, b, &t) == KERN_SUCCESS) thread_deallocate(t);
        else b->release();
    }
    oled.snapshot();
}

void SurfacePanel::close(IOService *display)
{
    __atomic_store_n(&ending, 1u, __ATOMIC_RELEASE);
    auto *b = __atomic_exchange_n(&oled.control, (X1EBacklight *)nullptr, __ATOMIC_ACQ_REL);
    if (b) { b->stop(display); b->detach(display); b->release(); }
    oled.close();
}

IOReturn SurfacePanel::nits(int value)
{
    auto *b = __atomic_load_n(&oled.control, __ATOMIC_ACQUIRE);
    if (!b) return kIOReturnUnsupported;
    if (value <= 0) return kIOReturnBadArgument;
    return b->requestNits(unsigned(value), X1EBacklight::kSourceIOMFB);
}

uint64_t SurfacePanel::brightness(const void *swap)
{
    // 26C60 swap record offsets from the upstream IOMFB adapter.
    const auto *r = static_cast<const uint8_t *>(swap);
    uint64_t bits = 0, q16 = 0;
    if (!r || !__atomic_load_n(&oled.control, __ATOMIC_ACQUIRE) || !r[x1e_bl::kSwapBrightnessPresent + 96]) return 0;
    __builtin_memcpy(&bits, r + x1e_bl::kSwapBrightnessNits + 96, sizeof(bits));
    return x1e_bl::doubleBitsToQ16(bits, uint64_t(x1e_bl::kMaxNitsDefault) << 16, &q16) ? 0 : q16;
}

// It only notes the level: the backlight's own thread writes to the panel.
void SurfacePanel::set(uint64_t nits)
{
    auto *b = nits ? __atomic_load_n(&oled.control, __ATOMIC_ACQUIRE) : nullptr;
    if (b) b->requestNits(nits, X1EBacklight::kSourceSwap);
}

unsigned SurfacePanel::turns() { return __atomic_load_n(&wanted, __ATOMIC_ACQUIRE); }
void SurfacePanel::turned(unsigned now) { __atomic_store_n(&shown, now, __ATOMIC_RELEASE); }
} // namespace surface6
