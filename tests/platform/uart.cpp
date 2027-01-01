// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#include "../../platform/sam/Uart.h"
#include "../../platform/ClockVotes.h"
#include <cassert>
using namespace sam;

using Votes = surface6::ClockVotes;
// GCC's shared page, with the driver of the platform in front of it.
struct Gcc {
    unsigned r[1024]{};
    Votes votes{};
    unsigned get(unsigned at) { return r[at/4]; }
    void set(unsigned at, unsigned v) { r[at/4] = v; }
};
struct Bus {
    Gcc own{};
    Gcc *gcc = &own;
    Votes::Owner owner = Votes::Serial;
    bool refuse = false;
    bool take() { return !refuse && gcc->votes.take(*gcc, owner); }
    void drop() { gcc->votes.drop(*gcc, owner); }
    unsigned r[Regions][4096]{};
    unsigned maps = 0, writes = 0, now = 0, fifo[5]{}, n = 0;
    bool stuck = false;
    Bus() {
        own.r[0x18/4] = 0x100000;
        own.r[0x20/4] = 0x800000;
        r[Wrap][1] = 0x300a0000;
        r[Serial][0x68/4] = 0x201;
        r[Serial][0xe24/4] = 16 << 16;
        r[Serial][0xe28/4] = 16 << 16;
    }
    bool map() { ++maps; return true; }
    void delay() { ++now; }
    unsigned get(Region region, unsigned offset) {
        assert(!(offset & 3) && offset < windows[region].bytes);
        return r[region][offset/4];
    }
    void set(Region region, unsigned offset, unsigned value) {
        get(region, offset);
        ++writes;
        if (region == Clock && offset == 0x66c && !stuck) value &= ~1u;
        if (region == Serial && offset == 0x630) r[Serial][0x40/4] = 0x1000;
        if (region == Serial && offset == 0x634) r[Serial][0x40/4] = 0;
        if (region == Serial && offset == 0x700) { assert(n < 5); fifo[n++] = value; }
        r[region][offset/4] = value;
    }
};

int main()
{
    for (unsigned f = 0; f < 512; ++f) {
        if (M61_ALLOWED(f)) continue;
        Bus bus;
        Uart<Bus> port(bus);
        assert(!port.open(f) && !bus.maps && !bus.writes);
    }
    for (unsigned i = 0; i < 7; ++i) {
        Bus bus;
        Uart<Bus> port(bus);
        if (i == 0) bus.r[Serial][0x68/4] = 0x300;
        if (i == 1) bus.r[Serial][0x40/4] = 0x1000;
        if (i == 2) bus.r[Pins][0x2000/4] = 0x08;
        if (i == 3) bus.r[Clock][0x52c/4] = 4;
        if (i == 4) bus.r[Clock][0x51c/4] = 1u << 31;
        if (i == 5) bus.stuck = true;
        if (i == 6) bus.refuse = true;      // no platform driver: nothing is written
        assert(!port.open(M61_REQUIRED));
        if (i == 6) assert(!bus.writes);
        port.release();
        assert(!bus.n && !bus.r[Serial][0x630/4] && bus.now <= 1000);
        assert(bus.own.r[0x18/4] == 0x100000 && bus.own.r[0x20/4] == 0x800000 && !bus.own.r[0x40/4]);
    }
    {
        Bus bus;
        bus.owner = Votes::Bluetooth;
        Uart<Bus,true> bt(bus);
        assert(!bt.open(M6_UART) && !bt.open(M6_RADIO | (M6_BT << 8)) && !bus.maps);
        assert(bt.open(M6_RADIO) && bt.s.stage == Running);
        assert(bus.own.r[0x18/4] == (0x100000 | 0x207800) && bus.own.r[0x40/4] == 1);
        assert(bus.r[Serial][0x48/4] == 0x41 && bus.r[Clock][0x674/4] == 384);
        assert(bus.r[Serial][0x25c/4] == 0);
        // The numbers of x1e_geni_uart_set_baud() for 3.2 Mbaud, and back.
        assert(bt.speed(true) && bus.r[Serial][0x48/4] == 0x11 && bus.r[Serial][0x4c/4] == 0x11);
        assert(bus.r[Clock][0x674/4] == 64 && bus.r[Clock][0x67c/4] == (~375u & 65535) && bus.r[Clock][0x678/4] == (~(375u - 64) & 65535));
        assert(bus.r[Serial][0x40/4] == 0x1000 && bus.r[Serial][0x630/4] == 1u << 27);
        bt.flow(false);
        assert(bus.r[Serial][0x25c/4] == 2 && bus.r[Serial][0x2ac/4] == 0x80000002);
        bt.flow(true);
        assert(!bus.r[Serial][0x25c/4] && !bus.r[Serial][0x2ac/4]);
        assert(bt.speed(false) && bus.r[Serial][0x48/4] == 0x41 && bus.r[Clock][0x674/4] == 384);
        bus.stuck = true;                       // a clock that does not take the change
        assert(!bt.speed(true));
        bus.stuck = false;
        bus.r[Clock][0x66c/4] = 0;
        bt.release();
        assert(bus.own.r[0x18/4] == 0x100000 && bus.own.r[0x20/4] == 0x800000 && !bus.own.r[0x40/4]);
    }
    for (unsigned flow = 0; flow < 2; ++flow) {
        Bus bus;
        Uart<Bus> port(bus);
        assert(port.open(M61_REQUIRED | (flow ? M61_RTSCTS : 0)));
        assert(port.s.stage == Running && bus.r[Serial][0x25c/4] == (flow ? 0u : 2u));
        assert(bus.r[Clock][0x674/4] == 16 && bus.r[Clock][0x670/4] == 0x2601);
        assert(bus.r[Pins][0] == (flow ? 4u : 0u));
        uint8_t bytes[18] = {1, 2, 3, 4};
        bytes[17] = 7;
        assert(port.send(bytes, sizeof(bytes)) && bus.n == 5);
        assert(bus.fifo[0] == 0x04030201 && bus.fifo[4] == 0x0700);
        bus.r[Serial][0x804/4] = 0xa0000001;
        bus.r[Serial][0x780/4] = 0x123455aa;
        uint8_t b;
        assert(port.read(b) == 1 && b == 0xaa);
        assert(port.read(b) == 1 && b == 0x55);
        bus.r[Serial][0x804/4] = 0;
        assert(port.read(b) == 0);
        // The other engine has one speed, and none of this touches it.
        const unsigned before = bus.writes;
        assert(!port.speed(true));
        port.flow(false);
        assert(bus.writes == before);
        bus.own.r[0x20/4] |= 0x40;
        port.release();
        assert(bus.own.r[0x20/4] == 0x800040 && bus.r[Pins][0x2000/4] == 0);
    }
}
