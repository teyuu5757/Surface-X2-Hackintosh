// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The helper program when the video unit fails, as on the Surface with 27.3-1.1.5: one film runs, another is opened, and 0.7 ms later the firmware reports
// an error of the whole unit. Every picture has to come back to its program exactly once, whoever waits for them has to go on, and a film that is opened
// afterwards has to play.
// The program's side is as VideoToolbox was measured to be (macOS 27.2, a decoder that refuses everything): an error in the answer to "dfrm" gives no
// picture back, the program hears that all is well, and waiting ends only when "Demt" has come for every picture.
#include <IOKit/IOKitLib.h>
static kern_return_t toKernel(mach_port_t, uint32_t, const uint64_t *, uint32_t, uint64_t *, uint32_t *);
static kern_return_t opens(mach_port_t, uint32_t, const uint64_t *, uint32_t, const void *, size_t, uint64_t *, uint32_t *, void *, size_t *);
#define IOConnectCallScalarMethod toKernel
#define IOConnectCallMethod opens
#define main service
#include "x1e_vt_encoderd.mm"
#undef main
#undef NDEBUG
#include <cassert>
#include <random>
#include <set>

static std::vector<std::vector<uint8_t>> told;      // what the service says without a film (its bridge to the driver)
static kern_return_t toKernel(mach_port_t, uint32_t what, const uint64_t *in, uint32_t, uint64_t *, uint32_t *)
{
    if (what == X1E_VTPV_HOST_SEL_REPLY) told.emplace_back(gBridge.txBuf, gBridge.txBuf + in[1]);
    return KERN_SUCCESS;
}

using Clock = std::chrono::steady_clock;
using Film = x1e_vt_dec::DecoderSession;
static std::vector<uint8_t> about;                  // the description of every film here, 1920 x 1088
static void must(bool good, const char *what) { if (!good) { printf("FAIL %s\n", what); fflush(stdout); _exit(1); } }

// The unit with its driver: when it has failed, every film that is open gets an error, and the first one that is opened after all were ended starts it anew.
struct Unit {
    struct Slot { bool open = false; std::vector<std::pair<uint64_t, Clock::time_point>> in; };
    std::mutex m;
    Slot slots[16];
    bool failed = false;
    unsigned starts = 0, opens = 0, handed = 0, busy = 0;
    int failsAfter = -1;                            // so many pictures from now
    Clock::time_point failsAt = Clock::time_point::max();
    void anew() { std::lock_guard<std::mutex> lk(m); for (auto &s : slots) s = {}; failed = false; starts = opens = handed = busy = 0; failsAfter = -1; failsAt = Clock::time_point::max(); }
    bool broken() { if (Clock::now() >= failsAt) { failed = true; failsAt = Clock::time_point::max(); } return failed; }
};
static Unit unit;
// The driver is asked for a film. It starts the unit anew only when all others have heard that it has failed.
static kern_return_t opens(mach_port_t, uint32_t what, const uint64_t *, uint32_t, const void *, size_t, uint64_t *out, uint32_t *, void *, size_t *)
{
    must(what == X1E_VTPV_HOST_SEL_VPU_DEC_OPEN, "another question to the driver");
    std::lock_guard<std::mutex> lk(unit.m);
    if (unit.broken()) { for (auto &s : unit.slots) if (s.open) { ++unit.busy; return kIOReturnBusy; } unit.failed = false; ++unit.starts; }
    for (uint32_t i = 0; i < 16; ++i) if (!unit.slots[i].open) { unit.slots[i] = {}; unit.slots[i].open = true; ++unit.opens; out[0] = i; return KERN_SUCCESS; }
    return kIOReturnError;
}

// A program with one film. Its messages come and go in threads of their own, as in VideoToolbox.
struct Program : x1e_vt_dec::IDecBridge {
    uint8_t name[16];
    std::shared_ptr<Film> film;
    std::mutex m;
    std::condition_variable cv;
    std::deque<std::vector<uint8_t>> mail;
    std::map<uint64_t, int32_t> answers;
    std::set<uint64_t> out;                         // pictures that it has handed in and waits for
    std::map<uint64_t, int32_t> back;
    uint64_t requests = 1, next = 100;
    bool over = false;
    std::thread reader;

    explicit Program(uint8_t n) : name{n} { film = std::make_shared<Film>(n, 1, name, cc("avc1"), *this); reader = std::thread([this] { read(); }); }
    ~Program() { film->stopSession(); { std::lock_guard<std::mutex> lk(m); over = true; } cv.notify_all(); reader.join(); film.reset(); }

    bool sendToGuest(uint32_t, const uint8_t *data, uint32_t len) override { { std::lock_guard<std::mutex> lk(m); mail.emplace_back(data, data + len); } cv.notify_all(); return true; }
    void read()
    {
        for (;;) {
            std::vector<uint8_t> w;
            { std::unique_lock<std::mutex> lk(m); cv.wait(lk, [&] { return over || !mail.empty(); }); if (mail.empty()) return; w = std::move(mail.front()); mail.pop_front(); }
            WireHeader h;
            WireParam p;
            assert(parseHeader(w.data(), uint32_t(w.size()), h));
            const int32_t err = findParam(w.data(), uint32_t(w.size()), cc(",err"), p) ? int32_t(be32(p.value)) : 0;
            if (h.type == cc("Demt")) {
                must(findParam(w.data(), uint32_t(w.size()), cc(",frm"), p), "a picture without its name");
                const uint64_t token = be64(p.value);
                const bool picture = findParam(w.data(), uint32_t(w.size()), cc(",uui"), p);
                {
                    std::lock_guard<std::mutex> lk(m);
                    must(out.erase(token) == 1, "a picture came back twice, or nobody waited for it");
                    must(back.emplace(token, err).second, "a picture came back twice");
                    must(picture == !err, "an error with a picture, or neither");
                }
                cv.notify_all();
            }
            if (h.type == cc("Dbuf") || h.type == cc("Demt")) {
                WireBuilder r(h.type, kFlagReply, h.uuid, h.request);
                const uint8_t surface[16] = {1};
                r.s32(cc(",err"), 0);
                r.uuid(cc(",uui"), surface);
                WireHeader rh;
                parseHeader(r.buf.data(), uint32_t(r.buf.size()), rh);
                const uint32_t id = 7;
                film->onGuestReply(rh, r.buf.data(), uint32_t(r.buf.size()), &id, 1);
            } else if (h.request) {
                { std::lock_guard<std::mutex> lk(m); must(answers.emplace(h.request, err).second, "two answers to one question"); }
                cv.notify_all();
            }
        }
    }
    // Asks and waits for the answer. VideoToolbox waits for ten seconds.
    int32_t ask(const std::function<void(WireBuilder &)> &more, uint32_t type, uint64_t picture = 0)
    {
        uint64_t n;
        { std::lock_guard<std::mutex> lk(m); n = requests++; if (picture) out.insert(picture); }
        WireBuilder w(type, kFlagRequest, name, n);
        more(w);
        WireHeader h;
        parseHeader(w.buf.data(), uint32_t(w.buf.size()), h);
        film->handleMessage(h, w.buf.data(), uint32_t(w.buf.size()));
        std::unique_lock<std::mutex> lk(m);
        must(cv.wait_for(lk, std::chrono::seconds(3), [&] { return answers.count(n); }), "a question without an answer");
        return answers[n];
    }
    int32_t start() { return ask([](WireBuilder &w) { w.addPara(cc(",fds"), cc("=fds"), about.data(), uint32_t(about.size())); }, cc("dsta")); }
    // VTDecompressionSessionDecodeFrame: what the answer says is nothing that the program hears of.
    uint64_t decode(bool apart = true, uint32_t flags = 0, bool sound = true)
    {
        const uint8_t picture[] = {0, 0, 0, 4, 0x65, 0x88, 0x84, 0x21};
        const uint64_t token = next++;
        (void)ask([&](WireBuilder &w) {
            AtomVec a; const size_t at = a.begin(cc("sbuf")); a.atom(sound ? cc("sdat") : cc("nope"), picture, sizeof picture); a.end(at);
            w.s64(cc(",frm"), int64_t(token)); w.u32(cc(",dfl"), flags | apart); w.sampleChunk(cc(",sbf"), a.buf.data(), uint32_t(a.buf.size()));
        }, cc("dfrm"), token);
        std::lock_guard<std::mutex> lk(m);
        if (!apart) must(!out.count(token), "a picture that the program waited for was not there when it went on");
        return token;
    }
    // VTDecompressionSessionWaitForAsynchronousFrames
    double wait()
    {
        const auto from = Clock::now();
        (void)ask([](WireBuilder &) {}, cc("dfin"));
        std::unique_lock<std::mutex> lk(m);
        if (!cv.wait_for(lk, std::chrono::seconds(3), [&] { return out.empty(); })) { printf("FAIL the program waits for %zu pictures without end\n", out.size()); fflush(stdout); _exit(1); }
        return std::chrono::duration<double, std::milli>(Clock::now() - from).count();
    }
    void end() { must(!ask([](WireBuilder &) {}, cc("dinv")), "it did not end"); std::lock_guard<std::mutex> lk(m); must(out.empty(), "it ended with pictures on their way"); }
    unsigned bad() { std::lock_guard<std::mutex> lk(m); unsigned n = 0; for (auto &b : back) n += b.second != 0; return n; }

    bool decOpen(const X1EVtVpuDecOpenReq &q, uint32_t &slot) override { return gBridge.vpuDecOpen(q, slot); }
    int decSubmit(uint32_t slot, const uint8_t *, uint32_t, uint64_t token) override
    {
        std::lock_guard<std::mutex> lk(unit.m);
        must(slot < 16 && unit.slots[slot].open, "a film that is not open");
        if (unit.failsAfter >= 0 && !unit.failsAfter--) unit.failed = true;
        if (unit.broken()) return -5;
        if (unit.slots[slot].in.size() == 4) return 0;
        ++unit.handed;
        unit.slots[slot].in.push_back({token, Clock::now() + std::chrono::microseconds(700)});
        return 1;
    }
    int decPoll(uint32_t slot, X1EVtVpuDecPollResp &r, uint32_t) override
    {
        {
            std::lock_guard<std::mutex> lk(unit.m);
            must(slot < 16 && unit.slots[slot].open, "a film that is not open");
            if (unit.broken()) return -5;
            auto &in = unit.slots[slot].in;
            if (!in.empty() && in.front().second <= Clock::now()) { r = {}; r.token = in.front().first; in.erase(in.begin()); return 1; }
        }
        usleep(200);
        return 0;
    }
    bool decEmit(uint32_t, uint32_t surface, uint32_t, uint32_t) override { std::lock_guard<std::mutex> lk(unit.m); return !unit.broken() || !surface; }
    bool decDrain(uint32_t, bool) override { return true; }
    void decClose(uint32_t slot) override { usleep(300); std::lock_guard<std::mutex> lk(unit.m); must(unit.slots[slot].open, "ended twice"); unit.slots[slot].open = false; }
};

static void playsAgain()
{
    Program later(9);
    must(!later.start(), "a film after the failure does not open");
    for (unsigned k = 0; k < 10; ++k) later.decode();
    (void)later.wait();
    must(!later.bad() && later.back.size() == 10, "a film after the failure does not play");
    later.end();
}

// As it was on the Surface, and all that a program may do then.
static void asOnTheSurface()
{
    unit.anew();
    Program runs(1), comes(2), still(3);            // the third one is open and stands still: it hears of the failure only when it looks the next time
    must(!still.start(), "start");
    still.decode();
    usleep(20000);
    must(!runs.start(), "start");
    for (unsigned k = 0; k < 20; ++k) { runs.decode(); usleep(1000); }
    { std::lock_guard<std::mutex> lk(unit.m); unit.failsAfter = 1; }                     // the second picture of the new film, or of the one that runs
    must(!comes.start(), "start");
    for (unsigned k = 0; k < 10; ++k) comes.decode();
    runs.decode();
    const double a = comes.wait(), b = runs.wait();
    must(a < 500 && b < 500, "it took long");
    must(comes.bad() >= 8 && comes.back.size() == 10 && runs.back.size() == 21, "the count");
    for (auto &[token, err] : comes.back) must(!err || err == -12911 || err == -12903, "another error");
    // They go on as if nothing had happened: each picture comes back with an error, also those that the program waits for one by one.
    for (unsigned k = 0; k < 40; ++k) comes.decode(k & 1);
    (void)comes.wait();
    must(comes.back.size() == 50, "the count after it");
    // A new film plays while the old ones are still there, and the unit was started again once.
    playsAgain();
    must(unit.starts == 1 && unit.busy, "the unit was not started again, or nobody had to wait for it");
    comes.decode();
    comes.end();
    comes.decode(); comes.decode(false);            // no thread is left that could give it back
    usleep(20000);
    { std::lock_guard<std::mutex> lk(comes.m); must(comes.out.empty(), "a picture for a film that has ended is lost"); }
    runs.end();
    still.end();
    printf("PASS as on the Surface: whoever waits goes on after %.1f and %.1f ms, %zu pictures came back once each, the next film plays\n", a, b, comes.back.size() + runs.back.size());
}

// The failure at any moment: while a film is opened, while a picture is brought, between two pictures, while it ends.
static void atAnyMoment()
{
    std::mt19937 dice(1);
    unsigned pictures = 0, errors = 0, failures = 0;
    for (unsigned round = 0; round < 400; ++round) {
        unit.anew();
        { std::lock_guard<std::mutex> lk(unit.m); unit.failsAt = Clock::now() + std::chrono::microseconds(dice() % 20000); }
        Program one(1), two(2), three(3);
        Program *all[] = {&one, &two, &three};
        std::vector<std::thread> people;
        for (Program *p : all) people.emplace_back([p, seed = dice()] {
            std::mt19937 d(seed);
            if (p->start()) return;
            const unsigned n = 1 + d() % 20;
            for (unsigned k = 0; k < n; ++k) { p->decode(d() % 4); if (d() % 3 == 0) usleep(d() % 400); if (d() % 16 == 0) (void)p->wait(); }
            if (d() % 2) (void)p->wait();
            p->end();
        });
        for (auto &p : people) p.join();
        for (Program *p : all) { pictures += p->back.size(); errors += p->bad(); }
        { std::lock_guard<std::mutex> lk(unit.m); failures += unit.broken() || unit.starts; unit.failsAt = Clock::time_point::max(); }      // what has not failed by now does not
        playsAgain();
    }
    must(errors > 400 && errors < pictures && failures > 200, "the failures did not hit anything");
    printf("PASS the failure at any moment: %u pictures in 400 rounds, %u of them with an error, each came back once\n", pictures, errors);
}

// A film that is well refuses what it cannot read, and that comes back too; the others are not touched.
static void refused()
{
    unit.anew();
    Program p(1);
    must(!p.start(), "start");
    for (unsigned k = 0; k < 30; ++k) { if (k % 3 == 0) p.decode(k & 1, 0, false); else if (k % 7 == 0) p.decode(k & 1, 64); else p.decode(k & 1); }
    (void)p.wait();
    must(p.back.size() == 30 && p.bad() == 13 && unit.handed == 17, "the count of what was refused");
    p.end();
    // And without a film: the service was started anew, say.
    static uint8_t room[X1E_VTPV_HOST_TX_BUF_BYTES];
    gBridge.txBuf = room;
    const uint8_t name[16] = {5};
    WireBuilder w(cc("dfrm"), kFlagRequest, name, 77);
    w.s64(cc(",frm"), 1234); w.u32(cc(",dfl"), 1);
    X1EVtHostPacketHeader h{};
    h.kind = X1E_VTPV_PKT_MESSAGE; h.client_id = 1; h.msg_len = uint32_t(w.buf.size());
    handleGuestPacket(&h, w.buf.data());
    gBridge.txBuf = nullptr;
    WireHeader a, b;
    WireParam v;
    must(told.size() == 2 && parseHeader(told[0].data(), uint32_t(told[0].size()), a) && parseHeader(told[1].data(), uint32_t(told[1].size()), b), "two messages");
    must(a.type == cc("Demt") && findParam(told[0].data(), uint32_t(told[0].size()), cc(",frm"), v) && be64(v.value) == 1234, "the picture of no film");
    must(b.type == cc("dfrm") && b.request == 77 && findParam(told[1].data(), uint32_t(told[1].size()), cc(",err"), v) && !be32(v.value), "its answer");
    puts("PASS what is refused comes back: 13 of 30 pictures, and one for a film that the service does not know");
}

int main()
{
    // The description of a film: its size, and its header as it stands in a file (AVC, 1920 x 1088).
    const uint8_t header[] = {0x67, 66, 0, 51, 0xda, 0x01, 0xe0, 0x08, 0x99}, rest[] = {1, 0, 4, 0x68, 0xce, 0x3c, 0x80};
    x1e_vt_dec::DecStreamConfig c;
    must(x1e_vt_dec::parseAvcSps(header, sizeof header, c) && c.width == 1920 && c.height == 1088, "the header");
    about.resize(86);
    std::vector<uint8_t> atom{1, 66, 0, 51, 0xff, 0xe1, 0, sizeof header};
    atom.insert(atom.end(), header, header + sizeof header);
    atom.insert(atom.end(), rest, rest + sizeof rest);
    put32(&about[4], cc("avc1"));
    about[32] = 1920 >> 8; about[33] = 1920 & 255; about[34] = 1088 >> 8; about[35] = 1088 & 255;
    AtomVec box; box.atom(cc("avcC"), atom.data(), atom.size());
    about.insert(about.end(), box.buf.begin(), box.buf.end());
    put32(&about[0], uint32_t(about.size()));
    gBridge.conn = 1;
    asOnTheSurface();
    atAnyMoment();
    refused();
    gBridge.conn = 0;
}
