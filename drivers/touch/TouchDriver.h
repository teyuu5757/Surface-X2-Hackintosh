// SPDX-License-Identifier: MIT
// Physical M6 only. Reuse native-input's MIT transport and descriptor checks;
// none of the Yoga interrupt, pin, address or transfer tables are used.
#pragma once
#include "../../platform/Window.h"
#include "../../platform/Platform.h"
#include "../../platform/Timeline.h"
#include "Touch.h"
#include "TouchPower.h"
#include "Gestures.h"
#include "TouchPace.h"
#include "TouchPin.h"
#include "TouchRest.h"
#include "../../platform/InputSign.h"
#include "../../platform/LineWake.h"
#include "../../platform/WakeLine.h"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/hid/IOHIDDevice.h>
#include <IOKit/hid/IOHIDDeviceKeys.h>
#include <libkern/c++/OSString.h>
#include "i2c-hid/geni-i2c.c"
#include "i2c-hid/hid-rdesc.c"
#include "i2c-hid/i2c-hid.c"
#include "i2c-hid/touch-native.h"

// 27.3-0.0.8. The panel as macOS's own kind of touch screen: until then it was a
// mouse with one button. The reports are those of upstream's touch-native.h
// (x1e-touch-native=2, its default), ten fingers with their places. WindowServer
// gives the touches to the display whose number is "displayUUID", on the HID
// event service above this device, and drops them without it. No device-supplied
// HID descriptor is ever handed to the OS.
namespace surface6 {
static constexpr x1etouch::Axes touchAxes{32767, 32767, 2743, 1829};    // 2880 x 1920 at 267 dpi, in 0.1 mm
static constexpr auto touchDescriptor = x1etouch::makeDescriptor(touchAxes);
} // namespace surface6

class SurfaceTouchScreen : public IOHIDDevice {
    OSDeclareDefaultStructors(SurfaceTouchScreen)
public:
    bool init(OSDictionary *) override
    {
        if (!IOHIDDevice::init(nullptr)) return false;
        // The display's own number, made as SurfaceDisplay makes it (IOMFBUUID): of its width and height.
        char uuid[40];
        snprintf(uuid, sizeof(uuid), "44726F69-6456-4D00-0000-%012x", (2880u << 16) | 1920u);
        return setProperty(kIOHIDBuiltInKey, kOSBooleanTrue) && setProperty("DisplayIntegrated", kOSBooleanTrue) &&
               setProperty("DigitizerCollectionDispatch", kOSBooleanTrue) && setProperty("displayUUID", uuid) && setProperty("SurfaceTaps", 0ull, 32);
    }
    OSString *newProductString() const override { return OSString::withCString("Surface Touch Screen"); }
    OSString *newManufacturerString() const override { return OSString::withCString("Surface"); }
    OSString *newTransportString() const override { return OSString::withCString("I2C"); }
    OSNumber *newReportIntervalNumber() const override { return OSNumber::withNumber(8000, 32); }
    IOReturn newReportDescriptor(IOMemoryDescriptor **out) const override
    {
        *out = IOBufferMemoryDescriptor::withBytes(surface6::touchDescriptor.bytes, surface6::touchDescriptor.length, kIODirectionOutIn);
        return *out ? kIOReturnSuccess : kIOReturnNoMemory;
    }
    // Feature report 2 of that descriptor: how many fingers at most.
    IOReturn getReport(IOMemoryDescriptor *report, IOHIDReportType type, IOOptionBits options) override
    {
        const uint8_t most[] = {2, x1etouch::kSlots};
        if (type != kIOHIDReportTypeFeature || (options & 0xff) != 2 || !report || report->getLength() < sizeof(most)) return kIOReturnUnsupported;
        return report->writeBytes(0, most, sizeof(most)) == sizeof(most) ? kIOReturnSuccess : kIOReturnError;
    }
    using IOHIDDevice::getReport;
    // US: when it happened, on the clock of the system's uptime.
    IOReturn show(const uint8_t *bytes, uint64_t us)
    {
        auto *md = IOBufferMemoryDescriptor::withBytes(bytes, x1etouch::kReportBytes, kIODirectionOutIn);
        if (!md) return kIOReturnNoMemory;
        uint64_t ticks;
        nanoseconds_to_absolutetime(us * 1000, &ticks);
        auto r = handleReportWithTime(ticks, md, kIOHIDReportTypeInput, 0);
        md->release();
        return r;
    }
    // How many fingers have been put down since the start: a number and nothing else, neither where nor which. It is for a program that wants to know that the
    // glass was touched just now, the on-screen keyboard: macOS gives a finger to the one it touches, and the others hear of nothing. Who has asked IOKit for this
    // service's notices is told (IOServiceAddInterestNotification), so that nobody has to look again and again.
    __attribute__((noinline)) void tapped(unsigned downs)
    {
        if (setProperty("SurfaceTaps", downs, 32)) (void)messageClients(kIOMessageServicePropertyChange);
    }
    // An event service appears above this device: it gets the display's number before anybody reads it.
    static bool published(void *, void *ref, IOService *service, IONotifier *)
    {
        auto *screen = static_cast<IOService *>(ref);
        for (IOService *p = service ? service->getProvider() : nullptr; p; p = p->getProvider()) {
            if (p != screen) continue;
            OSObject *uuid = screen->copyProperty("displayUUID");
            if (uuid) {
                service->setProperty("displayUUID", uuid);
                service->setProperty("DisplayIntegrated", kOSBooleanTrue);
            }
            IOLog("Surface touch: %s has the display's number %u\n", service->getMetaClass()->getClassName(), unsigned(uuid != nullptr));
            OSSafeReleaseNULL(uuid);
            break;
        }
        return true;
    }
};
OSDefineMetaClassAndStructors(SurfaceTouchScreen, IOHIDDevice)

namespace surface6 {
struct TouchStats {
    unsigned known, before, raised;
    unsigned stage, branches, fw, cfg, scl, pads, gpio, result, state, failure, dlen, maxInput;
    unsigned reports, errors, nacks, contacts, lifts, sent, refused, lost, requested, rotations, zones;
    unsigned timeouts, skips, resets, unknown, ignored;
    unsigned report, tip, xpos, xbits, xmax, ypos, ybits, ymax;
    unsigned why, item, forms, parsed, tipBits, expected, lastId, length, rejected;
    unsigned edgeSteps;
    unsigned contactsAt, countBits, polls, wrong, oversized;
    bool active;
};

inline unsigned restWanted = 2, restKnown = 0;         // debug.surface_touch_rest; a TouchTrust
struct TouchDriver {
    // For TouchRest.h. What is said here goes by the encoders of i2c-hid.h, between two of its steps.
    struct Panel {
        TouchDriver &d;
        unsigned ms() const { return unsigned(uptimeMs()); }
        static void pause(unsigned ms) { IOSleep(ms); }
        bool line() const { return attention(&d); }
        bool rang() const { return d.pin.rang(d.pads); }
        bool runs() const { return d.hid.state == I2C_HID_S_RUNNING; }
        bool dead() const { return d.hid.state == I2C_HID_S_FAILED; }
        bool idle() const { return runs() && !d.touched && !d.pressed && !d.rise.left && d.gestures.state == Gestures::Free && !line(); }
        unsigned reports() const { return d.wholes; }
        // Two bytes read: what waits for nobody is an empty report. With its line low it is there, and nothing of what it has to say may be taken away.
        bool there() const { uint8_t w[2]; return line() || !geni_i2c_read(&d.bus, d.hid.cfg.address, w, sizeof(w)); }
        unsigned lifts() const { return d.router.ups; }
        void tap() const { if (auto *s = d.platform.shared()) Shared::store(s->taps, d.router.ups + d.rest.taps); }
        int power(bool on) const
        {
            uint8_t word[5];
            const uint32_t n = i2c_hid_encode_set_power(&d.hid.desc, on ? I2C_HID_POWER_ON : I2C_HID_POWER_SLEEP, word, sizeof(word));
            return geni_i2c_write(&d.bus, d.hid.cfg.address, word, n, 0);
        }
        bool answers() const
        {
            const uint8_t at[2] = {uint8_t(d.hid.cfg.desc_register), uint8_t(d.hid.cfg.desc_register >> 8)};
            uint8_t now[I2C_HID_DESC_BYTES];
            return !geni_i2c_write(&d.bus, d.hid.cfg.address, at, 2, 1) && !geni_i2c_read(&d.bus, d.hid.cfg.address, now, sizeof(now)) && !memcmp(now, d.hid.desc_raw, sizeof(now));
        }
        // What the start does, without its first part: the clocks and pins are as they were. What the system knows of the panel stays, and it has to be the same one.
        __attribute__((noinline)) void again(bool pulse) const          // out of the loop: its copy of the bus would stand on the stack all the time
        {
            if (pulse) d.power.pulse(d.pads, [](unsigned ms) { IOSleep(ms); });
            const geni_i2c old = d.bus;
            const geni_i2c_io io = old.io;
            (void)geni_i2c_start(&d.bus, &io, old.bus_hz, old.irq_policy);      // if it cannot be, the first transfer says so, and this is done again
            d.bus.saved_irq_en = old.saved_irq_en;                              // what the firmware had, not what we have
            d.bus.saved_tx_len = old.saved_tx_len;
            d.bus.saved_rx_len = old.saved_rx_len;
            d.bus.stats = old.stats;
            d.hid.init_errors = d.hid.consecutive_errors = d.hid.reinits = d.hid.failure = 0;
            d.hid.state = there() ? I2C_HID_S_DESC : I2C_HID_S_FAILED;          // nothing is written to one that does not answer
        }
    };
    PlatformClient platform;    // the clock votes shared with Bluetooth
    Window ahb, clock, wrap, se, pads;
    geni_i2c bus{};
    i2c_hid_dev hid{};
    TouchPower power{};
    Finger finger{};
    Touches now{};
    x1etouch::Router router{};
    x1etouch::Out out{};
    Gestures gestures{};
    Rise rise{};
    TouchStats stats{};
    const PlatformClient *log = nullptr;    // for the journal
    LogPace pace{};
    TouchPace looks{};
    TouchPin pin{};
    LineWake<WakeLine<32 + 208>> wake{};    // of all pins together (tlmm in glymur.dtsi); only the panel's is switched on here
    static void rang(void *arg) { static_cast<TouchDriver *>(arg)->wake.ring(); }
    Touches::Point begun{};                 // the first finger since the panel was last untouched, and when it came
    uint64_t begunAt = 0;
    bool touched = false;
    unsigned late = 0;                      // fingers at the right or the lower edge that the system heard of a little later
    unsigned docks = 0;                     // swipes for the Dock
    uint64_t told = 0;                      // the time of the last touch that the system has heard of
    Panel panel{*this};
    TouchRest<Panel> rest{panel};
    void (*learnt)() = nullptr;
    unsigned restSeen = 0, wholes = 0;      // WHOLES: complete looks at the fingers, also at none
    SurfaceTouchScreen *screen = nullptr;
    IONotifier *above = nullptr;
    unsigned savedPads[2]{}, pinMask = 0;
    unsigned savedSe[8]{};
    bool voted = false, configured = false, pressed = false;
    uint64_t lastContact = 0;
    static constexpr unsigned savedOffsets[] = {GENI_SER_M_CLK_CFG, GENI_I2C_SCL_COUNTERS, GENI_BYTE_GRAN,
          GENI_DMA_MODE_EN, GENI_TX_PACKING_CFG0, GENI_TX_PACKING_CFG1, GENI_RX_PACKING_CFG0, GENI_RX_PACKING_CFG1};

    static uint64_t nowUs(void *)
    {
        uint64_t t, ns;
        clock_get_uptime(&t);
        absolutetime_to_nanoseconds(t, &ns);
        return ns / 1000;
    }
    static void waitUs(void *, uint32_t us)
    {
        if (us < 1000) IODelay(us);
        else IOSleep((us + 999) / 1000);
    }
    static uint32_t read(void *ctx, uint32_t off) { return static_cast<TouchDriver *>(ctx)->se.get(off); }
    static void write(void *ctx, uint32_t off, uint32_t v) { static_cast<TouchDriver *>(ctx)->se.set(off, v); }
    static int attention(void *ctx) { return !(static_cast<TouchDriver *>(ctx)->pads.get(TouchPin::level) & 1); }

    void snapshot()
    {
        stats.known = power.known;
        stats.active = touched || pressed;
        stats.before = power.before;
        stats.raised = power.raised;
        stats.state = hid.state;
        stats.failure = hid.failure;
        stats.dlen = hid.rdesc_len;
        stats.maxInput = hid.desc.max_input;
        stats.reports = hid.stats.reports;
        stats.errors = hid.stats.transfer_errors + hid.stats.bad_length + hid.stats.wrong_size;
        stats.nacks = bus.stats.nacks;
        stats.timeouts = bus.stats.timeouts;
        stats.skips = hid.stats.attention_skips;
        stats.resets = hid.stats.reset_acks;
        stats.unknown = hid.stats.unknown_id;
        stats.report = finger.id;
        stats.why = finger.reason;
        stats.item = finger.item;
        stats.forms = finger.forms | finger.fingers << 8;   // and how many fingers one report holds
        stats.parsed = finger.parsed;
        stats.tipBits = finger.tip.width;
        stats.expected = finger.inputBytes;
        stats.contactsAt = finger.contacts.offset;
        stats.countBits = finger.contacts.width;
        stats.polls = hid.stats.polls;
        stats.wrong = hid.stats.wrong_size;
        stats.oversized = hid.stats.oversize_inputs;
        stats.tip = finger.tip.offset;
        stats.xpos = finger.x.offset;
        stats.xbits = finger.x.width;
        stats.xmax = finger.x.maximum;
        stats.ypos = finger.y.offset;
        stats.ybits = finger.y.width;
        stats.ymax = finger.y.maximum;
    }
    // Counts and the layout alone: never where the panel was touched.
    __attribute__((noinline)) void report()
    {
        if (!this->log) return;
        auto &log = *this->log;
        const auto &s = stats;
        log.line("Surface M61 finger why=%u item=%u forms=%x parsed=%u tipbits=%u expected=%u lastid=%u length=%u rejected=%u\n",
                     s.why,s.item,s.forms,s.parsed,s.tipBits,s.expected,s.lastId,s.length,s.rejected);
        log.line("Surface M61 hid countat=%u countbits=%u polls=%u wrong=%u oversized=%u\n",
                     s.contactsAt,s.countBits,s.polls,s.wrong,s.oversized);
        log.line("Surface M61 layout report=%u tip=%u xpos=%u xbits=%u xmax=%u ypos=%u ybits=%u ymax=%u "
                     "timeouts=%u skips=%u resets=%u unknown=%u ignored=%u\n",
                     s.report, s.tip, s.xpos, s.xbits, s.xmax, s.ypos, s.ybits, s.ymax,
                     s.timeouts, s.skips, s.resets, s.unknown, s.ignored);
        log.line("Surface M61 touchpower known=%x before=%x raised=%x\n",
                     s.known, s.before, s.raised);
        log.line("Surface M61 touch stage=%u clocks=%x fw=%x cfg=%x scl=%x pads=%x gpio=%x result=%u state=%u "
                     "failure=%u dlen=%u maxin=%u reports=%u errors=%u nacks=%u\n",
                     s.stage, s.branches, s.fw, s.cfg, s.scl, s.pads, s.gpio, s.result, s.state, s.failure,
                     s.dlen, s.maxInput, s.reports, s.errors, s.nacks);
        log.line("Surface M61 input contacts=%u lifts=%u sent=%u refused=%u lost=%u zones=%x turns=%u target=%u applied=%u\n",
                     s.contacts, s.lifts, s.sent, s.refused, s.lost, s.zones, s.rotations, s.requested,
                     shown());
        log.line("Surface M61 touchrate most=%u quick=%u slow=%u late=%u repairs=%u\n",
                     looks.most, looks.quick, looks.slow, late, hid.stats.reinits);
        log.line("Surface M61 touchwake phase=%u rang=%u missed=%u empty=%u rounds=%u code=%x config=%x\n",
                     wake.trust.phase, wake.rang, wake.trust.missed, wake.empty, wake.rounds, wake.io.code, wake.io.readback);
        log.line("Surface M61 touchedge docks=%u late=%u\n", docks, late);
        // What the panel's own description has besides fingers. PLACES: of its fingers, those with a bit for "not a palm".
        unsigned kinds[5]{}, places = 0;
        for (unsigned i = 0; i < hid.rinfo.napps && i < HID_RDESC_MAX_APPS; ++i) {
            const auto &a = hid.rinfo.apps[i];
            if (a.page == 0x0d) ++kinds[a.usage == 4 ? 0 : a.usage == 2 ? 1 : a.usage == 5 ? 2 : 3];
            else ++kinds[4];
        }
        for (unsigned i = 0; i < finger.fingers; ++i) places += finger.every[i].sure.width != 0;
        log.line("Surface M61 touchkinds screens=%u pens=%u trackpads=%u digitizers=%u others=%u places=%u unsure=%u\n",
                     kinds[0], kinds[1], kinds[2], kinds[3], kinds[4], places, now.unsure);
    }
    // What the router made of the contacts, to macOS. The counts go by fingers.
    void hand(uint64_t us)
    {
        for (unsigned i = 0; i < out.count; ++i) {
            if (screen->show(out.report[i], us) == kIOReturnSuccess) ++stats.sent;
            else ++stats.refused;
        }
        if (stats.contacts != router.downs) screen->tapped(stats.contacts = router.downs);
        if (stats.lifts != router.ups) {
            stats.lifts = router.ups;
            if (auto *s = platform.shared()) Shared::store(s->taps, router.ups + rest.taps);      // macOS lights the display for a button, and not for a finger
        }
        pressed = x1etouch::anyTouching(router);
    }
    // The panel is gone or says nothing: no finger stays down.
    void release()
    {
        rise.left = 0;
        x1etouch::cancelAll(router, out);
        hand(nowUs(nullptr));
    }
    static bool request(const char *what, unsigned value)
    {
        auto *r = IOService::getResourceService();
        return r && r->setProperty(what, value, 32);
    }
    // The picture's quarter turns, from the program that turns it (drivers/sensors/MotionDevice.h).
    static unsigned shown() { return unsigned(numberResource("SurfaceRotation")) / 90 & 3; }
    // True: the finger is ours, and macOS is not told.
    bool ours(uint64_t stamp)
    {
        unsigned pct = 0;
        switch (gestures.take(now.count, now.point[0].x, now.point[0].y, stamp, pct, shown())) {
            case Gestures::System: return false;
            case Gestures::Late: ++late; settle(stamp); pass(&begun, 1, begunAt); return false;
            case Gestures::Bright: if (request("SurfaceEdgeLevel", pct)) request("SurfaceEdgeSteps", ++stats.edgeSteps); break;
            case Gestures::Dock: ++docks; rise.begin(begun.number, gestures.x0, gestures.turns, stamp); climb(stamp); break;
            case Gestures::Kept: break;
        }
        return true;
    }
    // The next step of the swipe for the Dock, if it is time for one.
    void climb(uint64_t at)
    {
        unsigned count = 0;
        Touches::Point p{};
        if (!rise.next(at, count, p.x, p.y)) return;
        p.number = rise.number;
        pass(&p, count, at);
    }
    // Before the system hears of a real finger again: the one of the swipe is up.
    void settle(uint64_t at)
    {
        if (!rise.left) return;
        rise.left = 0;
        pass(nullptr, 0, at);
    }
    // In the panel's own directions, however the picture stands: the system knows that itself (Gestures::place).
    void pass(const Touches::Point *point, unsigned count, uint64_t stamp)
    {
        if (stamp < told) stamp = told;     // a finger that is told late, while the swipe for the Dock has not ended
        told = stamp;
        uint8_t slot[Finger::most * x1etouch::kGoodixFingerBytes];
        for (unsigned i = 0; i < count; ++i) {
            const unsigned x = point[i].x, y = point[i].y;
            if (x < 6554 || x > 26213) {
                if (y < 6554 || y > 26213) stats.zones |= 1u << ((x > 26213) | (unsigned(y > 26213) << 1));
            }
            uint8_t *s = slot + i * x1etouch::kGoodixFingerBytes;
            s[0] = 1;
            s[1] = uint8_t(point[i].number);
            s[2] = uint8_t(x); s[3] = uint8_t(x >> 8);
            s[4] = uint8_t(y); s[5] = uint8_t(y >> 8);
        }
        lastContact = nowUs(nullptr);
        InputSign::give(platform.shared(), unsigned(lastContact / 1000));
        if (x1etouch::updateSlots(router, slot, count, touchAxes, out)) hand(stamp);
    }
    void event(const uint8_t *p, unsigned len)
    {
        stats.lastId = (hid.rinfo.numbered && len) ? p[0] : 0;
        stats.length = len;
        const auto got = now.feed(finger, p, len);
        if (got == Touches::Bad) {
            ++stats.ignored;
            if (stats.lastId == finger.id) ++stats.rejected;
        }
        if (got != Touches::Whole) return;
        ++wholes;
        const uint64_t stamp = nowUs(nullptr);
        if (now.count && !touched) { begun = now.point[0]; begunAt = stamp; }
        touched = now.count != 0;
        if (!ours(stamp)) { settle(stamp); pass(now.point, now.count, stamp); }
    }
    static void deliver(void *ctx, const uint8_t *p, uint32_t n)
    {
        static_cast<TouchDriver *>(ctx)->event(p, n);
    }
    bool open(bool powerMatched)
    {
        stats.stage = 1;
        if (!platform.find(0) || !clock.open(0x1b3000,4096) ||
            !ahb.open(0x1c5000,4096) || !wrap.open(0xac0000,4096) ||
            !se.open(0xa80000,0x4000,true) || !pads.open(0xf120000,17*4096,true)) return false;
        stats.stage = 2;
        for (unsigned i = 0; i < 2; ++i) {
            savedPads[i] = pads.get(i * 4096);
            stats.pads |= (savedPads[i] & 0x3ff) << (i * 10);
            if (savedPads[i] == UINT32_MAX || ((savedPads[i] >> 2) & 15) > 1 ||
                (savedPads[i] & 0x1000) || (!(savedPads[i] & 0x3c) && (savedPads[i] & 0x200))) return false;
        }
        if (!power.inspect(pads)) return false;
        stats.gpio = power.before | ((pads.get(11 * 4096 + 4) & 1) << 2);
        if (power.before != 3 && !powerMatched) return false;
        stats.stage = 3;
        if (!platform.take(ClockVotes::Touch)) return false;
        voted = true;
        IODelay(100);
        constexpr unsigned offsets[] = {0x17c,0x180,0x184,0x198};
        for (unsigned i = 0; i < 4; ++i) {
            unsigned v = ahb.get(offsets[i]);
            if (v == UINT32_MAX || ((v >> 31) && !(v & 2))) return false;
            stats.branches |= 1u << i;
        }
        if (clock.get(4) >> 31) return false;
        stats.branches |= 16;
        stats.stage = 4;
        unsigned version = wrap.get(4);
        if (version == UINT32_MAX || version < 0x20050000) return false;
        stats.fw = se.get(GENI_FW_REVISION_RO);
        stats.cfg = se.get(GENI_SER_M_CLK_CFG);
        stats.scl = se.get(GENI_I2C_SCL_COUNTERS);
        if (((stats.fw >> 8) & 255) != GENI_PROTOCOL_I2C || (se.get(GENI_IF_DISABLE_RO) & 1) ||
            (se.get(GENI_STATUS) & (GENI_M_ACTIVE | GENI_S_ACTIVE)) ||
            (se.get(GENI_TX_FIFO_STATUS) & GENI_TX_FIFO_WC_MASK) ||
            (se.get(GENI_RX_FIFO_STATUS) & GENI_RX_FIFO_WC_MASK) ||
            (se.get(GENI_M_IRQ_STATUS) & GENI_IRQ_ERRORS)) return false;
        stats.stage = 5;
        for (unsigned i = 0; i < 8; ++i) savedSe[i] = se.get(savedOffsets[i]);
        if (!(stats.cfg & 1) || !(stats.cfg & 0xfff0) || !stats.scl) {
            // Only a confirmed 19.2 MHz XO path permits initial 400 kHz setup.
            if ((clock.get(0x18) & 0x10371f) != 1 || (clock.get(0x28) & 1)) return false;
            se.set(GENI_SER_M_CLK_CFG, 0x21);
            se.set(GENI_I2C_SCL_COUNTERS, (5u << 20) | (11u << 10) | 22u);
        }
        configured = true;
        for (unsigned i = 0; i < 2; ++i) {
            if (savedPads[i] & 0x3c) continue;
            pinMask |= 1u << i;
            pads.set(i * 4096, (savedPads[i] & ~0x3ffu) | 7);
        }
        if (!power.wake(pads, powerMatched, [](unsigned ms){ IOSleep(ms); })) {
            stats.stage = 2;
            return false;
        }
        geni_i2c_io io{this,read,write,nowUs,waitUs};
        stats.result = geni_i2c_start(&bus, &io, 400000, GENI_I2C_IRQ_MASKED);
        if (stats.result) return false;
        i2c_hid_config cfg{};
        i2c_hid_default_config(&cfg, 0x16, 1);
        cfg.poll_us = TouchPace::idle; cfg.max_reinit = 3; cfg.max_reads_per_tick = 2;
        if (i2c_hid_begin(&hid, &bus, &cfg, deliver, this)) return false;
        i2c_hid_set_attention(&hid, attention, this);
        stats.stage = 6;
        return true;
    }
    void close()
    {
        if (pin.on) { wake.end(); pin.end(pads); }
        if (screen) release();
        if (bus.started) geni_i2c_stop(&bus);
        if (configured && !(se.get(GENI_STATUS) & (GENI_M_ACTIVE | GENI_S_ACTIVE))) {
            for (unsigned i = 0; i < 8; ++i) se.set(savedOffsets[i], savedSe[i]);
            for (unsigned i = 0; i < 2; ++i)
                if (pinMask & (1u << i)) pads.set(i * 4096, savedPads[i]);
        }
        if (power.raised) power.undo(pads, [](unsigned ms){ IOSleep(ms); });
        if (voted) platform.drop(ClockVotes::Touch);
        voted = false;
        pads.close(); se.close(); wrap.close(); ahb.close(); clock.close(); platform.close();
    }
    bool publish(IOService *service)
    {
        stats.stage = 7;
        if (!finger.parse(hid.rdesc, hid.rdesc_len, hid.desc.max_input)) return false;
        if (hid_rdesc_report_bytes(&hid.rinfo, HID_REPORT_INPUT, finger.id) != finger.inputBytes)
            return finger.fail(Finger::ReportLength);
        stats.stage = 8;
        if (screen) { stats.stage = 9; return i2c_hid_run(&hid) == I2C_HID_R_OK; }
        screen = OSTypeAlloc(SurfaceTouchScreen);
        if (!screen || !screen->init(nullptr) || !screen->attach(service)) {
            OSSafeReleaseNULL(screen);
            return false;
        }
        if (auto *match = IOService::serviceMatching("IOHIDEventService")) {
            above = IOService::addMatchingNotification(gIOFirstPublishNotification, match, SurfaceTouchScreen::published, nullptr, screen);
            match->release();
        }
        if (!screen->start(service)) {
            if (above) above->remove();
            above = nullptr;
            screen->detach(service);
            OSSafeReleaseNULL(screen);
            return false;
        }
        screen->registerService();
        milestone("SurfaceAtTouch");
        IOLog("Surface touch ready at %u ms\n", uptimeMs());
        stats.stage = 9;
        return i2c_hid_run(&hid) == I2C_HID_R_OK;
    }
    // Not 0: the controller rests, and is left alone for so many milliseconds (TouchRest.h).
    __attribute__((noinline)) unsigned rests()
    {
        if (!screen) return 0;
        auto *s = platform.shared();
        const unsigned ms = rest.turn(s && TouchTrust::wants(__atomic_load_n(&restWanted, __ATOMIC_RELAXED), __atomic_load_n(&restKnown, __ATOMIC_RELAXED)), s && Shared::read(s->dark));
        // Written by a thread of its own, for a write to the disk needs more stack than is left here.
        if (const unsigned was = __atomic_load_n(&restKnown, __ATOMIC_RELAXED), is = TouchTrust::learns(was, rest.fingers, rest.failed); is != was) {
            __atomic_store_n(&restKnown, is, __ATOMIC_RELEASE);
            if (learnt) learnt();
        }
        const unsigned now = rest.times << 16 ^ rest.repairs << 8 ^ rest.alerts << 4 ^ rest.state << 2 ^ unsigned(rest.failed);
        if (now != restSeen) {
            restSeen = now;
            if (log) log->line("Surface M64 touchrest state=%u why=%u failed=%u times=%u seconds=%u took=%u slowest=%u alerts=%u taps=%u repairs=%u hid=%u at=%u\n", rest.state, rest.why,
                               unsigned(rest.failed), rest.times, rest.seconds, rest.took, rest.slowest, rest.alerts, rest.taps, rest.repairs, hid.state, unsigned(uptimeMs()));
        }
        return ms;
    }
    void run(IOService *service, bool powerMatched)
    {
        if (open(powerMatched)) {
            for (;;) {
                if (const unsigned ms = rests()) { IOSleep(ms); continue; }
                const uint32_t had = hid.stats.reports;
                uint32_t us = i2c_hid_step(&hid);
                if (hid.state == I2C_HID_S_READY) {
                    if (!publish(service)) break;
                    us = 8000;
                    if (!wake.trust.phase && pin.begin(pads)) {
                        if (wake.io.take(rang, this)) wake.begin(uptimeMs());
                        else pin.end(pads);
                    }
                }
                if (us == I2C_HID_NO_WAKE) {
                    if (!rest.times) break;
                    us = 20000;                 // it has rested in this start: it is started anew (TouchRest.h)
                }
                if (pressed && screen && (hid.state != I2C_HID_S_RUNNING || nowUs(nullptr) - lastContact > 10000000)) {
                    release(); ++stats.lost;
                }
                const uint64_t at = nowUs(nullptr);
                bool looked = false;
                if (hid.state == I2C_HID_S_RUNNING) {
                    const unsigned pause = looks.next(at, hid.stats.reports);
                    if (us == TouchPace::idle) { us = pause; looked = true; }
                    if (looks.healed(at, hid.stats.transfer_errors)) hid.reinits = 0;
                    if (screen && gestures.due(at)) { ++late; settle(at); pass(&begun, 1, begunAt); pass(now.point, now.count, at); }
                    if (screen) climb(at);
                }
                if (pace.due(at)) { snapshot(); report(); }
                // 27.3-0.9.24: a pause between two looks ends when the panel has a report. Not longer than before while the driver itself waits for a moment:
                // whether a finger at the edge rests, and the steps of the swipe for the Dock.
                if (looked && pin.on) {
                    const bool soon = gestures.state == Gestures::Watched || gestures.state == Gestures::Low || rise.left;
                    wake.rest(uptimeMs(), (us + 999) / 1000, soon, pin.stuck(pads, hid.stats.reports != had), [&] { return pin.waits(pads); });
                } else waitUs(nullptr, us ? us : 1000);
            }
            if (hid.state == I2C_HID_S_FAILED) stats.stage = 10;
        }
        snapshot();
        close();
        snapshot();
    }
};
} // namespace surface6
