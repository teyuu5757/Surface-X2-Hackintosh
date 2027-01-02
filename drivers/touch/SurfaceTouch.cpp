// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// rc31, Surface 2076 only. The touch panel behind QUP1's SE0, a driver of its
// own: until rc30 it was a part of the SAM's and waited for Bluetooth's and
// Wi-Fi's checks.
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <kern/clock.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include <sys/errno.h>
#include <sys/sysctl.h>
#include "../../platform/DataNote.h"
#include "../../platform/Evidence.h"
#include "../../platform/Timeline.h"
#include "TouchDriver.h"

#if M5_PORT != 3
#error "The tablet's drivers require the physical URS0 desktop"
#endif

// What the touch panel's controller does while the display is dark (TouchRest.h). Root writes 0, 1 or 2; everybody may read what became of it, and nothing is asked of the panel for that.
SYSCTL_DECL(_debug);
static surface6::TouchDriver *panel = nullptr;
static int restSwitch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    auto *d = __atomic_load_n(&panel, __ATOMIC_ACQUIRE);
    if (!d || !d->screen) return ENXIO;
    if (req->newptr) {
        char word[4]{};
        if (!req->newlen || req->newlen >= sizeof(word)) return EINVAL;
        if (const int err = SYSCTL_IN(req, word, req->newlen)) return err;
        if (word[0] < '0' || word[0] > '2' || word[1]) return EINVAL;
        __atomic_store_n(&surface6::restWanted, unsigned(word[0] - '0'), __ATOMIC_RELAXED);
    }
    const auto &r = d->rest;
    char text[288];
    const int n = snprintf(text, sizeof(text), "v=1 wanted=%u known=%u fingers=%u state=%u works=%u failed=%u why=%u times=%u seconds=%u took=%u slowest=%u alerts=%u taps=%u repairs=%u reports=%u errors=%u",
                           surface6::restWanted, surface6::restKnown, r.fingers, r.state, unsigned(d->hid.state == I2C_HID_S_RUNNING && r.state == r.Awake), unsigned(r.failed), r.why, r.times, r.seconds, r.took, r.slowest,
                           r.alerts, r.taps, r.repairs, d->hid.stats.reports, d->hid.stats.transfer_errors);
    return SYSCTL_OUT(req, text, size_t(n) + 1);
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_touch_rest, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, restSwitch, "A", "Surface: the touch panel rests while the display is dark (0, 1, 2)");

// What is known of the panel's rest, read once there is a volume, and written when it has changed (TouchTrust).
static unsigned writers = 0;
static void known(void *write, wait_result_t)
{
    using surface6::DataNote;
    using surface6::TouchTrust;
    char word[DataNote::size + 1];
    // One writer at a time, and what it writes last is what is known then: a word that comes meanwhile is written behind the one before.
    for (unsigned i = 0; write && i < 120;) {
        const unsigned count = __atomic_load_n(&writers, __ATOMIC_ACQUIRE);
        if (DataNote::write(TouchTrust::file, TouchTrust::words[__atomic_load_n(&surface6::restKnown, __ATOMIC_ACQUIRE)])) { ++i; IOSleep(5000); continue; }
        unsigned seen = count;
        if (__atomic_compare_exchange_n(&writers, &seen, 0, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) break;
    }
    for (unsigned i = 0; !write && i < 120; ++i) {
        const int err = DataNote::read(TouchTrust::file, word);
        unsigned none = TouchTrust::Unknown;
        if (!err) (void)__atomic_compare_exchange_n(&surface6::restKnown, &none, TouchTrust::of(word), false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
        if (!err || err == ENOENT) break;
        IOSleep(5000);
    }
    (void)thread_terminate(current_thread());
}
static void keep(void *write)
{
    if (write && __atomic_fetch_add(&writers, 1, __ATOMIC_ACQ_REL)) return;            // the one that writes sees to it
    thread_t t;
    if (kernel_thread_start(known, write, &t) == KERN_SUCCESS) thread_deallocate(t);
}

class SurfaceTouch : public IOService {
    OSDeclareDefaultStructors(SurfaceTouch)
public:
    bool start(IOService *provider) override;
    void run();
private:
    surface6::PlatformClient platform{};
    surface6::Evidence evidence{};
    surface6::TouchDriver touch{};
};
OSDefineMetaClassAndStructors(SurfaceTouch, IOService)

bool SurfaceTouch::start(IOService *provider)
{
    if (!surface6::Evidence::wanted() || !IOService::start(provider)) return false;
    if (!surface6::launch<SurfaceTouch, &SurfaceTouch::run>(this)) return false;
    registerService();
    return true;
}

void SurfaceTouch::run()
{
    if (platform.find(5)) evidence.read();
    touch.log = &platform;
    touch.learnt = [] { keep(&panel); };
    keep(nullptr);
    __atomic_store_n(&panel, &touch, __ATOMIC_RELEASE);
    sysctl_register_oid(&sysctl__debug_surface_touch_rest);
    if (M6Has(evidence.board, M6_TOUCH)) touch.run(this, M6Has(evidence.board, M6_TOUCH_D0));
    touch.report();
}

extern "C" kern_return_t surface_touch_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
extern "C" kern_return_t surface_touch_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
