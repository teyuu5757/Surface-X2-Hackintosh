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
static unsigned ending;
static PanelColor colours;
static uint64_t given[3][3];
static unsigned giving, tinted, outs, strange;     // strange: matrices that were not taken

bool SurfacePanel::probe()
{
    const unsigned board = [] { unsigned v = 0; return PE_parse_boot_argn("m6-board", &v, sizeof(v)) ? v : 0; }();
    const bool known = M6Has(board, M6_DISPLAY) && oled.probe();
    if (known) {
        oled.vary.ask(oled);
        if (auto *r = IOService::getResourceService()) r->setProperty("SurfacePanelVary", oled.vary.packed(), 64);
    } else oled.close();
    oled.snapshot();
    return known;
}

// Ten times in a second: what the touch driver has left at the resource service.
static void requests(void *arg, wait_result_t)
{
    auto *b = static_cast<X1EBacklight *>(arg);
    unsigned level = 0;
    uint64_t screen = 0;
    while (!__atomic_load_n(&ending, __ATOMIC_ACQUIRE)) {
        const unsigned pct = unsigned(numberResource("SurfaceEdgeLevel"));
        if (pct >= 15 && pct <= 90 && pct != level) {
            // Along the edge the finger moves the panel's level, whose steps look alike to the eye, and not the light.
            const uint64_t q = x1e_bl::levelToNitsQ16(pct * oled.panel.maxRaw / 100, x1e_bl::kMaxNitsDefault, oled.panel.maxRaw);
            if (b->requestNits(q, X1EBacklight::kSourceNits) == kIOReturnSuccess) level = pct;
        }
        // For the journal: matrices given and shown, how often the panel was put out, its faults, and matrices that were not taken.
        const auto part = [](unsigned v, unsigned at) { return uint64_t(v > 4095 ? 4095 : v) << at; };
        const uint64_t state = part(__atomic_load_n(&colours.serial, __ATOMIC_RELAXED) / 2, 0) | part(__atomic_load_n(&tinted, __ATOMIC_RELAXED) / 2, 12) |
            uint64_t(__atomic_load_n(&tinted, __ATOMIC_RELAXED) & 1) << 24 | part(__atomic_load_n(&outs, __ATOMIC_RELAXED), 28) |
            part(oled.panel.faults, 40) | part(__atomic_load_n(&strange, __ATOMIC_RELAXED), 52);
        if (state != screen) {
            auto *r = IOService::getResourceService();
            if (r && r->setProperty("SurfacePanelScreen", state, 64)) screen = state;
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

void SurfacePanel::power(bool on)
{
    auto *b = __atomic_load_n(&oled.control, __ATOMIC_ACQUIRE);
    if (!b) return;
    if (!on) __atomic_fetch_add(&outs, 1u, __ATOMIC_RELAXED);
    b->power(on);
}

IOReturn SurfacePanel::matrix(unsigned where, const uint64_t (*m)[3][3])
{
    if (!m) return kIOReturnBadArgument;
    // The other places belong to parts of Apple's display hardware that are not here. As upstream, they are accepted.
    if (where != PanelColor::where) return kIOReturnSuccess;
    while (__atomic_exchange_n(&giving, 1u, __ATOMIC_ACQUIRE)) IODelay(1);
    const bool taken = colours.take(*m);
    if (taken) __builtin_memcpy(given, *m, sizeof(given));
    __atomic_store_n(&giving, 0u, __ATOMIC_RELEASE);
    if (!taken) __atomic_fetch_add(&strange, 1u, __ATOMIC_RELAXED);
    return kIOReturnSuccess;
}
IOReturn SurfacePanel::matrix(unsigned, uint64_t (*m)[3][3])
{
    if (!m) return kIOReturnBadArgument;
    while (__atomic_exchange_n(&giving, 1u, __ATOMIC_ACQUIRE)) IODelay(1);
    if (__atomic_load_n(&colours.serial, __ATOMIC_RELAXED)) __builtin_memcpy(*m, given, sizeof(given));
    else for (unsigned i = 0; i < 9; ++i) (*m)[i / 3][i % 3] = i % 4 ? 0 : 1ull << 32;
    __atomic_store_n(&giving, 0u, __ATOMIC_RELEASE);
    return kIOReturnSuccess;
}
template<class Take> static IOReturn filtered(Take take)
{
    while (__atomic_exchange_n(&giving, 1u, __ATOMIC_ACQUIRE)) IODelay(1);
    const bool taken = take();
    __atomic_store_n(&giving, 0u, __ATOMIC_RELEASE);
    if (taken) return kIOReturnSuccess;
    __atomic_fetch_add(&strange, 1u, __ATOMIC_RELAXED);
    return kIOReturnUnsupported;
}
IOReturn SurfacePanel::filter(const void *fixed) { return filtered([&] { return colours.takeFilter(static_cast<const PanelColor::Fixed *>(fixed)); }); }
IOReturn SurfacePanel::filterFactor(uint64_t factor) { return filtered([&] { return colours.takeFactor(factor); }); }
const PanelColor *SurfacePanel::colour() { return &colours; }
void SurfacePanel::coloured(unsigned now, bool refused) { __atomic_store_n(&tinted, now | unsigned(refused), __ATOMIC_RELAXED); }

bool SurfacePanel::follows() { return oled.follows(); }
bool SurfacePanel::follow(bool on) { return oled.follow(on); }
unsigned SurfacePanel::sink() { return oled.sink(); }
bool SurfacePanel::hear(unsigned at, uint8_t *bytes, unsigned n) { return oled.read(at, bytes, n); }
bool SurfacePanel::say(unsigned at, const uint8_t *bytes, unsigned n) { return oled.write(at, bytes, n); }
unsigned SurfacePanel::level() { return __atomic_load_n(&oled.panel.level, __ATOMIC_RELAXED); }
} // namespace surface6
