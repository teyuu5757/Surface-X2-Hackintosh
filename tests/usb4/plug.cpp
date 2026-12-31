// SPDX-License-Identifier: BSD-2-Clause-Patent
// The link to the processor that knows what is plugged in, with that processor at the other end: its queues are ours the other way round, it has a
// UCSI with two connectors, and it tells of a USB4 dock once it was asked for that.
#include "../../drivers/usb4/PlugLink.h"
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#define must(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n%s", __FILE__, __LINE__, #x, said.c_str()); abort(); } } while (0)

static std::string said;
static uint32_t words[8];
static uint8_t there[16384], back[16384];

struct Far {                                            // the SOCCP
    QcomGlink glink{};
    QcomGlinkChannel *channel = nullptr;
    uint8_t storage[4 * 2048]{};
    unsigned rings = 0, commands = 0;
    uint32_t cci = 0, version = 0x210, panArg = 0, taken = 0;
    uint8_t message[16]{};
    bool silent = false, pan = false, over = false, early = false;       // OVER: the plug is turned over; EARLY: as after our start, nothing is there yet
    static uint32_t w(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
    void send(const std::vector<uint32_t> &v) { must(qcom_glink_send(&glink, channel, v.data(), uint32_t(4 * v.size())) == QcomGlinkOk); }
    void control(uint64_t c)
    {
        ++commands;
        memset(message, 0, sizeof(message));
        const unsigned what = c & 255, one = c >> 16 & 127;
        cci = 1u << 31;
        if (what == 1) cci = 1u << 27;
        else if (what == 4) cci = 1u << 29;
        else if (what == 6) { message[4] = 2; cci |= 16u << 8; }
        else if (what == 0x12) { must(one == 1 || one == 2); if (one == 2 && !early) { message[2] = 8 | 1 << 5; message[3] = 1 << 5; if (over) message[10] = 1 << 6; } cci |= (version >= 0x200 ? 19u : 9u) << 8; }
        else if (what == 0xc) { message[0] = 0x87; message[1] = 0x80; cci |= 6u << 8; }
        else must(what == 5);
    }
    void hear(const uint8_t *d, uint32_t n)
    {
        if (silent) return;
        must(n >= 12 && w(d + 4) == 1);
        const uint32_t owner = w(d), code = w(d + 8);
        const uint32_t room = version >= 0x200 ? 528 : 48;
        if (owner == 0x800b && code == 0x12) { must(n == 12 + room + 4); uint64_t c; memcpy(&c, d + 20, 8); control(c); send({owner, 1, code, 0}); }
        else if (owner == 0x800b && code == 0x11) {
            std::vector<uint32_t> v(3 + room / 4 + 1);
            v[0] = owner; v[1] = 1; v[2] = code; v[3] = version; v[4] = cci;
            memcpy(&v[7], message, 16);
            send(v);
        } else {
            must(owner == 0x800c && code == 0x15 && n == 24);
            if (w(d + 12) == 0x10) { panArg = w(d + 16); pan = true; } else { must(w(d + 12) == 0x11); taken |= 1u << w(d + 16); }
            send({owner, 1, code, 0});
        }
    }
    void begin()
    {
        // Its indices are its own: it reads what we write and writes what we read.
        qcom_glink_init(&glink, {words + 3, words + 2, back, sizeof(back)}, {words + 1, words, there, sizeof(there)}, [](void *) {}, this);
        const QcomGlinkClient c{[](void *, QcomGlinkChannel *, int) {}, [](void *self, QcomGlinkChannel *, const uint8_t *d, uint32_t n) { static_cast<Far *>(self)->hear(d, n); }};
        channel = qcom_glink_channel(&glink, "PMIC_RTR_SOCCP_APPS", 2048, 4, storage, &c, this, 0);
        must(channel);
    }
};

struct Board {
    enum Place { Ipcc };
    Far *far = nullptr;
    uint64_t us = 1000;
    void set(Place, uint32_t at, uint32_t v) { must(at == 0xc && v == 46u << 16); ++far->rings; }
    uint64_t now() { return us; }
    void pause(unsigned n) { us += n; if (far->channel) must(qcom_glink_poll(&far->glink) >= 0); }
    void say(const char *f, ...) __attribute__((format(printf, 2, 3))) { char t[400]; va_list v; va_start(v, f); vsnprintf(t, sizeof(t), f, v); va_end(v); said += t; }
};

static void talk(uint32_t version)
{
    using Link = surface_usb4::PlugLink<Board>;
    memset(words, 0, sizeof(words));
    Board b;
    auto far = std::make_unique<Far>();
    b.far = far.get();
    far->version = version;
    far->begin();
    auto link = std::make_unique<Link>(b);
    must(link->open(nullptr, there, sizeof(there), back, sizeof(back)) == Link::NoQueues);
    must(!link->open(words, there, sizeof(there), back, sizeof(back)) && far->rings);
    for (unsigned i = 0; i < 8000 && !link->settled(); ++i) { must(link->poll()); b.pause(1000); }
    must(link->ucsi.step == x1e_batt::UcsiSession::Idle && link->ucsi.numConn == 2);
    must(!link->ucsi.conn[0].connected && link->ucsi.conn[1].connected && link->ucsi.conn[1].altSvid[0] == 0x8087);
    must(link->version == version && link->state[1][0] == ((8u | 1 << 5) << 16 | 1u << 29) && !link->state[0][0]);
    // Nothing of PAN without having been asked for.
    for (unsigned i = 0; i < 100; ++i) { must(link->poll()); b.pause(1000); }
    must(!far->pan && !link->panOn);
    link->wantsPan = 1;
    for (unsigned i = 0; i < 100; ++i) { must(link->poll()); b.pause(1000); }
    must(far->pan && far->panArg == 0x11 && link->answers == 1);
    // A dock: port 1, the plug turned, a tunnel, 20 Gbit/s a lane.
    far->send({0x800c, 2, 0x16, 0x00040101, 0, 1, 0, 0});
    for (unsigned i = 0; i < 100; ++i) { must(link->poll()); b.pause(1000); }
    must(link->plug[1].known && link->plug[1].turned == 1 && link->plug[1].use == 4 && link->plug[1].flags == 1 && link->plug[1].events == 1 && far->taken == 2);
    // Something that is no message of theirs is counted, and nothing else happens.
    far->send({0x800c, 2});
    far->send({0x800c, 2, 0x16, 0x00040109, 0, 1, 0, 0});
    far->send({0x1234, 2, 0x16});
    for (unsigned i = 0; i < 100; ++i) { must(link->poll()); b.pause(1000); }
    must(link->strange == 3 && far->taken == 2);
    link->tell();
    must(said.find("connector=1 there=1") != std::string::npos && said.find("pan=1 turned=1 use=4") != std::string::npos);
}

int main()
{
    using Link = surface_usb4::PlugLink<Board>;
    talk(0x120);
    talk(0x210);
    Board b;
    // A processor that says nothing: an end after five seconds, and no endless questions.
    memset(words, 0, sizeof(words));
    auto far = std::make_unique<Far>();
    b.far = far.get();
    far->begin();
    far->silent = true;
    auto link = std::make_unique<Link>(b);
    must(!link->open(words, there, sizeof(there), back, sizeof(back)));
    const uint64_t from = b.us;
    for (unsigned i = 0; i < 8000 && !link->settled(); ++i) { must(link->poll()); b.pause(1000); }
    must(link->ucsi.step == x1e_batt::UcsiSession::Failed && b.us - from < 6000000);
    // Nobody at all.
    memset(words, 0, sizeof(words));
    far = std::make_unique<Far>();
    b.far = far.get();
    link = std::make_unique<Link>(b);
    must(link->open(words, there, sizeof(there), back, sizeof(back)) == Link::NoChannel);
    // And one of a version that nobody knows.
    memset(words, 0, sizeof(words));
    far = std::make_unique<Far>();
    b.far = far.get();
    far->version = 0x900;
    far->begin();
    link = std::make_unique<Link>(b);
    must(!link->open(words, there, sizeof(there), back, sizeof(back)));
    for (unsigned i = 0; i < 8000 && !link->settled(); ++i) { must(link->poll()); b.pause(1000); }
    must(link->ucsi.step == x1e_batt::UcsiSession::Failed && !far->commands);
    // What was plugged in before our start is not told the first time, but when it is asked for again; and which way round it is.
    memset(words, 0, sizeof(words));
    far = std::make_unique<Far>();
    b.far = far.get();
    far->early = true;
    far->begin();
    link = std::make_unique<Link>(b);
    must(!link->again() && !link->open(words, there, sizeof(there), back, sizeof(back)));
    auto settle = [&] { for (unsigned i = 0; i < 8000 && !link->settled(); ++i) { must(link->poll()); b.pause(1000); } must(link->ucsi.step == x1e_batt::UcsiSession::Idle); };
    settle();
    must(!link->there(0) && !link->there(1) && !link->there(9) && !link->turned(9));
    far->early = false;
    for (const bool over : {false, true, false}) {
        far->over = over;
        must(link->again() && !link->again());
        settle();
        must(!link->there(0) && link->there(1) && link->turned(1) == over && !link->turned(0));
    }
    puts("usb4 plug: two versions, two connectors, one dock, two silences, one unknown");
}
