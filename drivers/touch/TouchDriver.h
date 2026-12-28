// SPDX-License-Identifier: MIT
// Physical M6 only. Reuse native-input's MIT transport and descriptor checks;
// none of the Yoga interrupt, pin, address or transfer tables are used.
#pragma once
#include "../../platform/Window.h"
#include "../../platform/Platform.h"
#include "../../platform/Timeline.h"
#include "Touch.h"
#include "TouchPower.h"
#include "../sensors/Rotation.h"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/hid/IOHIDDevice.h>
#include <libkern/c++/OSString.h>
#include "i2c-hid/geni-i2c.c"
#include "i2c-hid/hid-rdesc.c"
#include "i2c-hid/i2c-hid.c"

// Mouse application with one tip button and absolute 15-bit coordinates.
// No device-supplied HID descriptor is ever handed to the OS.
class SurfaceTouchPointer : public IOHIDDevice {
    OSDeclareDefaultStructors(SurfaceTouchPointer)
public:
    OSString *newProductString() const override { return OSString::withCString("Surface Touch Pointer"); }
    OSString *newTransportString() const override { return OSString::withCString("I2C"); }
    OSNumber *newReportIntervalNumber() const override { return OSNumber::withNumber(8000, 32); }
    IOReturn newReportDescriptor(IOMemoryDescriptor **out) const override
    {
        static const uint8_t desc[] = {
            5,1, 9,2, 0xa1,1, 9,1, 0xa1,0,
            5,9, 0x19,1, 0x29,1, 0x15,0, 0x25,1, 0x75,1, 0x95,1, 0x81,2,
            0x75,7, 0x95,1, 0x81,3,
            5,1, 9,0x30, 9,0x31, 0x15,0, 0x26,0xff,0x7f, 0x75,16, 0x95,2, 0x81,2,
            0xc0,0xc0
        };
        *out = IOBufferMemoryDescriptor::withBytes(desc, sizeof(desc), kIODirectionOutIn);
        return *out ? kIOReturnSuccess : kIOReturnNoMemory;
    }
    IOReturn point(bool tip, unsigned x, unsigned y)
    {
        uint8_t msg[] = {uint8_t(tip),uint8_t(x),uint8_t(x >> 8),uint8_t(y),uint8_t(y >> 8)};
        auto *md = IOBufferMemoryDescriptor::withBytes(msg, sizeof(msg), kIODirectionOutIn);
        if (!md) return kIOReturnNoMemory;
        uint64_t ticks;
        clock_get_uptime(&ticks);
        auto r = handleReportWithTime(ticks, md, kIOHIDReportTypeInput, 0);
        md->release();
        return r;
    }
};
OSDefineMetaClassAndStructors(SurfaceTouchPointer, IOHIDDevice)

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

struct TouchDriver {
    PlatformClient platform;    // the clock votes shared with Bluetooth
    Window ahb, clock, wrap, se, pads;
    geni_i2c bus{};
    i2c_hid_dev hid{};
    TouchPower power{};
    Finger finger{};
    Rotation rotate{};
    EdgeSlider slider{};
    TouchStats stats{};
    const PlatformClient *log = nullptr;    // for the journal
    LogPace pace{};
    SurfaceTouchPointer *pointer = nullptr;
    unsigned savedPads[2]{}, pinMask = 0;
    unsigned savedSe[8]{};
    bool voted = false, configured = false, pressed = false;
    unsigned x = 0, y = 0;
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
    static int attention(void *ctx) { return !(static_cast<TouchDriver *>(ctx)->pads.get(11 * 4096 + 4) & 1); }

    void snapshot()
    {
        stats.known = power.known;
        stats.active = slider.active || pressed;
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
        stats.forms = finger.forms;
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
                     unsigned(numberResource("SurfaceRotationApplied")));
    }
    void release()
    {
        if (pressed) {
            if (pointer->point(false, x, y) == kIOReturnSuccess) {
                ++stats.lifts;
                pressed = false;
            } else ++stats.refused;
        }
    }
    void event(const uint8_t *p, unsigned len)
    {
        unsigned a = 0, b = 0;
        bool down = false;
        stats.lastId = (hid.rinfo.numbered && len) ? p[0] : 0;
        stats.length = len;
        if (!finger.point(p, len, down, a, b)) {
            ++stats.ignored;
            if (stats.lastId == finger.id) ++stats.rejected;
            return;
        }
        uint64_t stamp = nowUs(nullptr);
        unsigned pct = 0;
        if (slider.feed(down, a, b, pct)) {
            if (pct) {
                auto *r = IOService::getResourceService();
                if (r && r->setProperty("SurfaceEdgeLevel", pct, 32)) r->setProperty("SurfaceEdgeSteps", ++stats.edgeSteps, 32);
            }
            return;
        }
        const auto what = rotate.gesture(down, a, b, stamp);
        if (what == Rotation::Rotate) {
            auto *r = IOService::getResourceService();
            OSObject *current = r ? r->copyProperty("SurfaceRotationApplied") : nullptr;
            auto *prior = OSDynamicCast(OSNumber, current);
            if (prior) rotate.turn = (prior->unsigned32BitValue()+1) & 3;
            OSSafeReleaseNULL(current);
            if (r && r->setProperty("SurfaceRotationRequest", rotate.turn, 32)) {
                stats.requested = rotate.turn;
                ++stats.rotations;
            }
            return;
        }
        if (what == Rotation::Ignore) return;
        if (!down) { release(); return; }
        auto *root = IOService::getResourceService();
        OSObject *obj = root ? root->copyProperty("SurfaceRotationApplied") : nullptr;
        auto *number = OSDynamicCast(OSNumber, obj);
        const unsigned active = number ? number->unsigned32BitValue() : 0;
        OSSafeReleaseNULL(obj);
        if (!Rotation::inverse(active, a, b)) { release(); return; }
        x = a; y = b; lastContact = stamp;
        if (pointer->point(true, x, y) != kIOReturnSuccess) { ++stats.refused; return; }
        if (!pressed) ++stats.contacts;
        if (x < 6554 || x > 26213) {
            if (y < 6554 || y > 26213)
                stats.zones |= 1u << ((x > 26213) | (unsigned(y > 26213) << 1));
        }
        ++stats.sent;
        pressed = true;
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
        cfg.poll_us = 8000; cfg.max_reinit = 1; cfg.max_reads_per_tick = 2;
        if (i2c_hid_begin(&hid, &bus, &cfg, deliver, this)) return false;
        i2c_hid_set_attention(&hid, attention, this);
        stats.stage = 6;
        return true;
    }
    void close()
    {
        release();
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
        if (pointer) { stats.stage = 9; return i2c_hid_run(&hid) == I2C_HID_R_OK; }
        pointer = OSTypeAlloc(SurfaceTouchPointer);
        if (!pointer || !pointer->init() || !pointer->attach(service)) {
            OSSafeReleaseNULL(pointer);
            return false;
        }
        if (!pointer->start(service)) {
            pointer->detach(service);
            OSSafeReleaseNULL(pointer);
            return false;
        }
        pointer->registerService();
        milestone("SurfaceAtTouch");
        IOLog("Surface touch ready at %u ms\n", uptimeMs());
        stats.stage = 9;
        return i2c_hid_run(&hid) == I2C_HID_R_OK;
    }
    void run(IOService *service, bool powerMatched)
    {
        if (open(powerMatched)) {
            for (;;) {
                uint32_t us = i2c_hid_step(&hid);
                if (hid.state == I2C_HID_S_READY) {
                    if (!publish(service)) break;
                    us = 8000;
                }
                if (us == I2C_HID_NO_WAKE) break;
                if (pressed && (hid.state != I2C_HID_S_RUNNING || nowUs(nullptr) - lastContact > 10000000)) {
                    release(); ++stats.lost;
                }
                if (pace.due(nowUs(nullptr))) { snapshot(); report(); }
                waitUs(nullptr, us ? us : 1000);
            }
            if (hid.state == I2C_HID_S_FAILED) stats.stage = 10;
        }
        snapshot();
        close();
        snapshot();
    }
};
} // namespace surface6
