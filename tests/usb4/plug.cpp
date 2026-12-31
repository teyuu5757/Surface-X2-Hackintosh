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
    unsigned reset = 0;                                 // 1: it was, and nobody has said yet that this is heard
    bool stuck = false;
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
        else if (what == 3) {
            // The word about tunnels comes first, and nothing else is asked until the reset is done.
            must((panArg >> 3 & 15) == 1 && one == 2 && !(c >> 23) && !reset);
            reset = 1;
            if (stuck) { cci = 1u << 28; return; }
        } else must(what == 5);
        if (what != 3 && what != 4 && reset == 1) must(false);
        if (what == 4 && reset == 1) { must(c == 0x20004); reset = 2; }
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
    // Its diary: a line each time that somebody asks, and as much of the message empty as is left.
    QcomGlinkChannel *logs = nullptr;
    uint8_t logStorage[2 * 256]{};
    unsigned lines = 0;
    uint32_t tuned[3]{};
    void write(const uint8_t *d, uint32_t n)
    {
        must(w(d) == 0x800a && w(d + 4) == 1);
        if (w(d + 8) == 0x19) { must(n == 24); for (unsigned i = 0; i < 3; ++i) tuned[i] = w(d + 12 + 4 * i); return; }
        must(w(d + 8) == 0x18 && n == 16 && w(d + 12) == 8192);
        std::vector<uint32_t> v(3 + 4096 / 4);          // the real one sends all 8 KiB, in two pieces; this link sends one
        v[0] = 0x800a; v[1] = 1; v[2] = 0x18;
        snprintf(reinterpret_cast<char *>(&v[3]), 100, "line %u\n", ++lines);
        owed = v;
    }
    // When the other side has room for it.
    std::vector<uint32_t> owed;
    void pay() { if (!owed.empty() && qcom_glink_send(&glink, logs, owed.data(), uint32_t(4 * owed.size())) == QcomGlinkOk) owed.clear(); }
    void begin()
    {
        // Its indices are its own: it reads what we write and writes what we read.
        qcom_glink_init(&glink, {words + 3, words + 2, back, sizeof(back)}, {words + 1, words, there, sizeof(there)}, [](void *) {}, this);
        const QcomGlinkClient c{[](void *, QcomGlinkChannel *, int) {}, [](void *self, QcomGlinkChannel *, const uint8_t *d, uint32_t n) { static_cast<Far *>(self)->hear(d, n); }};
        channel = qcom_glink_channel(&glink, "PMIC_RTR_SOCCP_APPS", 2048, 4, storage, &c, this, 0);
        const QcomGlinkClient d{[](void *, QcomGlinkChannel *, int) {}, [](void *self, QcomGlinkChannel *, const uint8_t *p, uint32_t n) { static_cast<Far *>(self)->write(p, n); }};
        logs = qcom_glink_channel(&glink, "PMIC_LOGS_SOCCP_APPS", 256, 2, logStorage, &d, this, 1);
        must(channel);
    }
};

struct Board {
    enum Place { Ipcc };
    Far *far = nullptr;
    uint64_t us = 1000;
    void set(Place, uint32_t at, uint32_t v) { must(at == 0xc && v == 46u << 16); ++far->rings; }
    uint64_t now() { return us; }
    void pause(unsigned n) { us += n; if (far->channel) { must(qcom_glink_poll(&far->glink) >= 0); far->pay(); } }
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
    must(far->pan && link->answers == 1);
    // As the Surface said it of an enclosure that stayed with USB 3 (2027-01-01), the numbers of the form in the upper bits.
    far->send({0x800c, 2, 0x16, 0x00012101, 0xff000000, 0, 0, 0});
    for (unsigned i = 0; i < 100; ++i) { must(link->poll()); b.pause(1000); }
    must(link->plug[1].known && link->plug[1].turned == 1 && link->plug[1].use == 1 && link->plug[1].mode == 0xff00 && !link->tunnels(1) && far->taken == 2);
    link->plug[1] = {};
    far->taken = 0;
    // A dock: port 1, the plug turned, a tunnel, 20 Gbit/s a lane. The firmware goes there only for an installed system that knows the newer form.
    must((far->panArg & 7) == 1 && far->panArg >> 3 == 1);
    far->send({0x800c, 2, 0x16, 0x00042101, 0, 1, 0, 0});
    for (unsigned i = 0; i < 100; ++i) { must(link->poll()); b.pause(1000); }
    must(link->plug[1].known && link->plug[1].turned == 1 && link->plug[1].use == 4 && link->plug[1].flags == 1 && link->plug[1].events == 1 && far->taken == 2);
    // Something that is no message of theirs is counted, and nothing else happens.
    far->send({0x800c, 2});
    far->send({0x800c, 2, 0x16, 0x00040109, 0, 1, 0, 0});
    far->send({0x1234, 2, 0x16});
    for (unsigned i = 0; i < 100; ++i) { must(link->poll()); b.pause(1000); }
    must(link->strange == 3 && far->taken == 2);
    // A connector is reset, one at a time. What was said about tunnels is not said again.
    must(link->renew(1) && !link->renew(0) && !link->renew(7));
    for (unsigned i = 0; i < 300; ++i) { must(link->poll()); b.pause(1000); }
    must((far->panArg & 7) == 1 && far->panArg >> 3 == 1 && far->reset == 2 && link->renews == 1 && !link->renewal && link->ucsi.step == x1e_batt::UcsiSession::Idle);
    must(link->again());                                // the session goes on as before
    for (unsigned i = 0; i < 1000; ++i) { must(link->poll()); b.pause(1000); }
    must(link->ucsi.step == x1e_batt::UcsiSession::Idle && link->there(1));
    // One question of our own, with its answer; and never one that changes who gives power, or the firmware.
    far->panArg = 0;
    must(link->question1(0x12 | 2 << 16) && !link->question1(0x06));
    for (unsigned i = 0; i < 100 && link->renewal; ++i) { must(link->poll()); b.pause(1000); }
    must(!link->renewal && link->replyCci >> 31 && link->replyBytes == (version >= 0x200 ? 19 : 9) && link->reply[2] == (8 | 1 << 5) && !link->question1(0x0b | 1 << 16) && !link->question1(0x14 | 1 << 16) && !link->question1(0x1f) && !link->question1(1));
    link->panArgument = 0x25;
    for (unsigned i = 0; i < 100; ++i) { must(link->poll()); b.pause(1000); }
    must(far->panArg == 0x25);
    link->panArgument = 0;
    for (unsigned i = 0; i < 100; ++i) { must(link->poll()); b.pause(1000); }
    must(far->panArg == 9);
    // The diary: nobody reads it unasked, and only its end is kept.
    must(!far->lines);
    std::vector<uint8_t> room(Link::logRoom);
    char text[64]{};
    link->listen(room.data(), text, sizeof(text));
    link->tune(0x500000003, 5);
    for (unsigned i = 0; i < 4000; ++i) { must(link->poll()); b.pause(1000); }
    must(far->lines > 10 && far->tuned[0] == 3 && far->tuned[1] == 5 && far->tuned[2] == 5 && link->logAt > sizeof(text) && link->logCode == 0x18);
    std::string all, end;
    for (unsigned i = 1; i <= link->logAnswers; ++i) all += "line " + std::to_string(i) + "\n";
    for (unsigned i = link->logAt - sizeof(text); i < link->logAt; ++i) end += text[i % sizeof(text)];
    must(all.size() == link->logAt && all.substr(all.size() - sizeof(text)) == end);
    // One that never ends is given up.
    far->reset = 0;
    far->stuck = true;
    must(link->renew(1));
    for (unsigned i = 0; i < 7000; ++i) { must(link->poll()); b.pause(1000); }
    must(far->reset == 1 && !link->renewal && !link->renewing && link->renews == 2 && !link->replyCci);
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
