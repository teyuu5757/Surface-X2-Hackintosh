// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// What TouchDriver.h says to the panel for TouchRest.h (test_touch.py cuts it out), over the real i2c-hid.c, on a bus that knows one controller: every byte that arrives is judged.
#undef NDEBUG
#include "../../drivers/touch/TouchPin.h"
#include "../../drivers/touch/TouchPower.h"
#include "../../drivers/touch/TouchRest.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include "../../drivers/touch/i2c-hid/hid-rdesc.c"
#include "../../drivers/touch/i2c-hid/i2c-hid.c"
using namespace surface6;

static unsigned tick = 1000;                     // ms
static unsigned uptimeMs() { return tick; }
static void IOSleep(unsigned ms) { tick += ms; }
struct Shared { unsigned taps = 0; static void store(unsigned &to, unsigned v) { to = v; } };
struct Gestures { enum State { Free } state = Free; };
static const uint8_t fingers[] = {0x05, 0x0d, 0x09, 0x04, 0xa1, 0x01, 0x85, 0x07, 0x09, 0x22, 0xa1, 0x02, 0x09, 0x42, 0x15, 0, 0x25, 1, 0x75, 1, 0x95, 1, 0x81, 2, 0x75, 7, 0x81, 3,
                                  0x05, 1, 0x09, 0x30, 0x09, 0x31, 0x26, 0xff, 0x0f, 0x75, 16, 0x95, 2, 0x81, 2, 0xc0, 0xc0};
// The controller and its pins: GPIO 38 its supply, GPIO 48 its reset.
struct Chip {
    bool asleep = false, hangs = false, line = false;
    unsigned sleeps = 0, ons = 0, resets = 0, pulses = 0, starts = 0, selected = 0;
    std::map<unsigned, unsigned> pad{{6 * 4096, 0x200}, {6 * 4096 + 4, 3}, {16 * 4096, 0x200}, {16 * 4096 + 4, 3}, {11 * 4096, 0}, {TouchPin::config, 0xab0000c0}, {TouchPin::status, 0}};
    unsigned fellAt = 0;
    uint8_t description[30]{};
    Chip()
    {
        const uint16_t w[] = {30, 0x0100, sizeof(fingers), 2, 3, 16, 4, 0, 5, 6, 0x04f3, 0x4504, 1, 0, 0};
        for (unsigned i = 0; i < 15; ++i) { description[2 * i] = uint8_t(w[i]); description[2 * i + 1] = uint8_t(w[i] >> 8); }
    }
    unsigned get(unsigned at) { if (at == TouchPin::level) return !line; assert(pad.count(at)); return pad[at]; }
    void set(unsigned at, unsigned v)
    {
        if (at == TouchPin::config || at == TouchPin::status) { pad[at] = v; return; }
        assert(at == 16 * 4096 || at == 16 * 4096 + 4);         // its supply is never touched
        const bool was = pad[16 * 4096 + 4] & 2;
        pad[at] = v;
        const bool is = pad[16 * 4096 + 4] & 2;
        if (was && !is) fellAt = tick;
        if (!was && is) { assert(tick - fellAt >= 10); ++pulses; hangs = asleep = false; }
    }
} *chip;
int geni_i2c_start(struct geni_i2c *c, const struct geni_i2c_io *io, uint32_t hz, uint32_t policy)
{
    const geni_i2c_io with = *io;
    memset(c, 0, sizeof(*c));
    c->io = with; c->bus_hz = hz; c->irq_policy = policy; c->started = 1; c->saved_irq_en = 0; c->tx_fifo_words = 64;
    ++chip->starts;
    return 0;
}
int geni_i2c_write(struct geni_i2c *c, uint8_t to, const uint8_t *b, uint32_t n, int more)
{
    assert(c->started && to == 0x16);
    assert(!chip->hangs);                                       // its word might stay in the engine
    if (more) { assert(n == 2); chip->selected = b[0] | b[1] << 8; return 0; }
    assert(n == 4 && b[0] == 5 && !b[1]);                       // the command register, then the word: 7.2.8 and 7.2.1 of the specification
    if (b[3] == 8) { assert(b[2] < 2); chip->asleep = b[2]; ++(b[2] ? chip->sleeps : chip->ons); return 0; }
    assert(b[3] == 1 && !b[2]);
    ++chip->resets; chip->asleep = false; chip->line = true;
    return 0;
}
int geni_i2c_read(struct geni_i2c *c, uint8_t to, uint8_t *b, uint32_t n)
{
    assert(c->started && to == 0x16);
    if (chip->hangs) return GENI_I2C_NACK;
    if (n == 2) { assert(!chip->line && !chip->selected); b[0] = b[1] = 0; return 0; }      // whether it is there: never with a report waiting
    assert(!chip->asleep);
    const unsigned from = chip->selected;
    chip->selected = 0;
    if (from == 1) { assert(n == 30); memcpy(b, chip->description, n); }
    else if (from == 2) { assert(n == sizeof(fingers)); memcpy(b, fingers, n); }
    else { assert(!from); memset(b, 0, n); chip->line = false; }
    return 0;
}
struct TouchDriver {
#include "touch_panel.inc"
    unsigned wholes = 0;
    struct { Shared all; Shared *shared() { return &all; } } platform;
    geni_i2c bus{};
    i2c_hid_dev hid{};
    TouchPower power{};
    TouchPin pin{};
    Chip pads{};
    struct { unsigned left = 0; } rise;
    Gestures gestures;
    struct { unsigned ups = 0; } router;
    bool touched = false, pressed = false;
    Panel panel{*this};
    TouchRest<Panel> rest{panel};
    static int attention(void *d) { return static_cast<TouchDriver *>(d)->pads.line; }
    static uint64_t us(void *) { return tick * 1000ull; }
    static void wait(void *, uint32_t t) { tick += (t + 999) / 1000; }
    void step(bool wanted, bool dark)
    {
        if (const unsigned ms = rest.turn(wanted, dark)) { tick += ms; return; }
        uint32_t t = i2c_hid_step(&hid);
        if (hid.state == I2C_HID_S_READY) { i2c_hid_run(&hid); t = 8000; }
        tick += t == I2C_HID_NO_WAKE ? 20 : (t + 999) / 1000 + !t;
    }
    void run(unsigned ms, bool wanted, bool dark) { for (const unsigned end = tick + ms; int(end - tick) > 0;) step(wanted, dark); }
    void start()
    {
        chip = &pads;
        const geni_i2c_io io{this, nullptr, nullptr, us, wait};
        geni_i2c_start(&bus, &io, 400000, 1);
        bus.saved_irq_en = 0x1234;
        i2c_hid_config cfg{};
        i2c_hid_default_config(&cfg, 0x16, 1);
        assert(power.inspect(pads) && !i2c_hid_begin(&hid, &bus, &cfg, nullptr, this));
        i2c_hid_set_attention(&hid, attention, this);
        run(1000, false, false);
        assert(panel.runs() && pads.resets == 1 && !pads.asleep);
    }
};

int main()
{
    {   // To sleep and back by the two words alone.
        TouchDriver d; d.start(); const unsigned ons = d.pads.ons;
        d.run(3000, true, true); assert(d.pads.asleep && d.pads.sleeps == 1 && d.pads.ons == ons);
        d.run(60000, true, true); assert(d.pads.sleeps == 1);
        d.run(200, true, false); assert(!d.pads.asleep && d.panel.runs() && d.pads.ons == ons + 1 && d.pads.resets == 1 && d.pads.starts == 1 && d.rest.state == d.rest.Awake);
        // Switched off: once through the start, with the system's part of the panel as it was.
        d.run(3000, false, false); assert(d.panel.runs() && d.pads.resets == 2 && !d.pads.pulses && d.bus.saved_irq_en == 0x1234);
        d.run(60000, false, true); assert(d.pads.resets == 2 && d.pads.sleeps == 1);
    }
    {   // Its line was low between two looks: the pin has noted it, once.
        TouchDriver d; d.start(); assert(d.pin.begin(d.pads)); d.pads.pad[TouchPin::status] = 1;      // from before the rest
        d.run(3000, true, true); assert(d.pads.asleep && !d.rest.alerts);
        d.pads.pad[TouchPin::status] = 1; d.run(150, true, true); assert(d.rest.alerts == 1 && !d.pads.asleep && !d.pads.pad[TouchPin::status]);
    }
    {   // It comes back by nothing but its reset line.
        TouchDriver d; d.start(); d.run(3000, true, true); d.pads.hangs = true;
        d.run(12000, true, false); assert(d.panel.runs() && d.pads.pulses == 1 && d.rest.failed && d.pads.get(16 * 4096 + 4) & 2);
    }
    {   // After such a rest another panel answers, or the same one changed: the system never gets that one.
        TouchDriver d; d.start(); d.run(3000, true, true); d.pads.description[20] ^= 1;
        d.run(60000, true, false); assert(!d.panel.runs());
        d.pads.description[20] ^= 1; d.run(12000, true, false); assert(d.panel.runs());
    }
    {   // A finger that only woke it is added to those that were lifted.
        TouchDriver d; d.start(); d.router.ups = 7; d.rest.taps = 2; d.panel.tap(); assert(d.platform.all.taps == 9);
        d.pads.line = true; assert(!d.panel.idle()); d.pads.line = false; assert(d.panel.idle()); d.touched = true; assert(!d.panel.idle());
    }
    puts("touch panel: ok");
}
