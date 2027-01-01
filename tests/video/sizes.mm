// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The helper program's own code: which sizes of a film it asks the driver for; and sixteen films at once with a driver that answers at once, each
// picture of which has to reach the unit without delay, however long the film stood still before.
#define main service
#include "x1e_vt_encoderd.mm"
#undef main
#undef NDEBUG
#include <cassert>
#include <random>

struct Writer {
    std::vector<uint8_t> bytes{0x67};           // a sequence parameter set
    unsigned bit = 0;
    void put(uint32_t v, unsigned n) { while (n--) { if (!bit) bytes.push_back(0); bytes.back() |= uint8_t((v >> n & 1) << (7 - bit)); bit = (bit + 1) & 7; } }
    void ue(uint32_t v) { unsigned k = 0; while ((v + 1) >> (k + 1)) ++k; put(0, k); put(v + 1, k + 1); }
};

static bool takes(uint32_t w, uint32_t h, x1e_vt_dec::DecStreamConfig &c)
{
    Writer s;
    s.put(66, 8); s.put(0, 8); s.put(51, 8);
    s.ue(0); s.ue(0); s.ue(2); s.ue(1); s.put(0, 1);            // number, counting, order, one picture kept, no gaps
    s.ue((w + 15) / 16 - 1); s.ue((h + 15) / 16 - 1); s.put(1, 1); s.put(1, 1);
    const uint32_t right = (16 - w % 16) % 16, below = (16 - h % 16) % 16;
    s.put(right || below, 1);
    if (right || below) { s.ue(0); s.ue(right / 2); s.ue(0); s.ue(below / 2); }
    s.put(0, 1); s.put(1, 1);
    // No three bytes of a header may look like the beginning of the next one.
    std::vector<uint8_t> safe;
    unsigned zeros = 0;
    for (uint8_t b : s.bytes) { if (zeros == 2 && b < 4) { safe.push_back(3); zeros = 0; } safe.push_back(b); zeros = b ? 0 : zeros + 1; }
    c = {};
    c.sps = safe;
    return x1e_vt_dec::parseAvcSps(safe.data(), uint32_t(safe.size()), c);
}

using Clock = std::chrono::steady_clock;

// The driver and the program that watches, as the service sees them: what is handed in comes out as a picture, and every question is answered.
struct Side : x1e_vt_dec::IDecBridge {
    struct Film { std::vector<std::pair<uint64_t, Clock::time_point>> in; Clock::time_point handed; double latest = 0; unsigned polls = 0, shown = 0; bool closed = false; x1e_vt_dec::DecoderSession *s = nullptr; };
    std::mutex m;
    Film films[16];
    std::map<uint32_t, uint32_t> replies;
    std::map<uint32_t, int32_t> errors;         // the last one of each kind
    uint32_t next = 0, opens = 0;
    unsigned slow = 0;                          // milliseconds that the driver needs to open a film
    bool refuses = false, deaf = false;         // it has no room; the program that watches does not answer
    // What the unit forgets with DRAIN: every picture after it is grey until a film begins anew. KEEPS: it holds the last one back until then.
    unsigned drains = 0, grey = 0;
    bool forgot = false, keeps = false;

    bool sendToGuest(uint32_t client, const uint8_t *data, uint32_t len) override
    {
        WireHeader h;
        assert(parseHeader(data, len, h));
        if (h.type == cc("Dbuf") || h.type == cc("Demt")) {
            if (deaf) return true;
            WireBuilder w(h.type, 8, h.uuid, h.request);
            const uint8_t surface[16] = {1};
            w.s32(cc(",err"), 0);
            w.uuid(cc(",uui"), surface);
            const uint32_t id = 7;
            WireHeader back;
            parseHeader(w.buf.data(), uint32_t(w.buf.size()), back);
            films[client].s->onGuestReply(back, w.buf.data(), uint32_t(w.buf.size()), &id, 1);
        } else {
            WireParam e;
            std::lock_guard<std::mutex> lk(m);
            if (findParam(data, len, cc(",err"), e)) errors[h.type] = int32_t(be32(e.value));
            ++replies[h.type];
        }
        return true;
    }
    bool decOpen(const X1EVtVpuDecOpenReq &q, uint32_t &slot) override
    {
        assert(q.width == 6016 && q.height == 1384);
        usleep(1000 * slow);
        std::lock_guard<std::mutex> lk(m);
        ++opens;
        if (refuses) return false;
        slot = next++;
        return true;
    }
    bool heard(uint32_t type, unsigned n) { for (unsigned i = 0; i < 4000; ++i) { { std::lock_guard<std::mutex> lk(m); if (replies[type] == n) return true; } usleep(500); } return false; }
    int decSubmit(uint32_t slot, const uint8_t *, uint32_t, uint64_t token) override
    {
        std::lock_guard<std::mutex> lk(m);
        Film &f = films[slot];
        if (f.in.size() == 2) return 0;             // the unit takes two at a time, and needs two milliseconds for one
        f.latest = std::max(f.latest, std::chrono::duration<double>(Clock::now() - f.handed).count());
        f.in.push_back({token, Clock::now() + std::chrono::milliseconds(2)});
        return 1;
    }
    int decPoll(uint32_t slot, X1EVtVpuDecPollResp &r, uint32_t) override
    {
        {
            std::lock_guard<std::mutex> lk(m);
            Film &f = films[slot];
            ++f.polls;
            if (!f.in.empty() && f.in.front().second <= Clock::now() && !(keeps && !forgot)) {
                grey += forgot && !keeps;
                r = {}; r.token = f.in.front().first; f.in.erase(f.in.begin()); return 1; }
        }
        usleep(800);                                // the question itself takes its time, and just then the next picture may come
        return 0;
    }
    bool decEmit(uint32_t, uint32_t, uint32_t slot, uint32_t) override { std::lock_guard<std::mutex> lk(m); ++films[slot].shown; return true; }
    bool decDrain(uint32_t, bool) override { std::lock_guard<std::mutex> lk(m); ++drains; forgot = true; return true; }
    void decClose(uint32_t slot) override { std::lock_guard<std::mutex> lk(m); films[slot].closed = true; }
};

static std::vector<uint8_t> described(const x1e_vt_dec::DecStreamConfig &c)
{
    // The film's description: the size, and its header as it stands in a file.
    std::vector<uint8_t> about(86), atom{1, 66, 0, 51, 0xff, 0xe1, uint8_t(c.sps.size() >> 8), uint8_t(c.sps.size())};
    atom.insert(atom.end(), c.sps.begin(), c.sps.end());
    atom.insert(atom.end(), {1, 0, 4, 0x68, 0xce, 0x3c, 0x80});
    put32(&about[4], cc("avc1"));
    about[32] = 6016 >> 8; about[33] = 6016 & 255; about[34] = 1384 >> 8; about[35] = 1384 & 255;
    AtomVec box; box.atom(cc("avcC"), atom.data(), atom.size());
    about.insert(about.end(), box.buf.begin(), box.buf.end());
    put32(&about[0], uint32_t(about.size()));
    return about;
}
static WireBuilder shot(const uint8_t *name, unsigned k)
{
    const uint8_t picture[] = {0, 0, 0, 4, 0x65, 0x88, 0x84, 0x21};
    WireBuilder w(cc("dfrm"), kFlagRequest, name, 10 + k);
    AtomVec a; const size_t at = a.begin(cc("sbuf")); a.atom(cc("sdat"), picture, sizeof picture); a.end(at);
    w.s64(cc(",frm"), 100 + k); w.u32(cc(",dfl"), 1); w.sampleChunk(cc(",sbf"), a.buf.data(), uint32_t(a.buf.size()));
    return w;
}

static void sixteen(const x1e_vt_dec::DecStreamConfig &c)
{
    Side side;
    const std::vector<uint8_t> about = described(c);
    std::vector<std::unique_ptr<x1e_vt_dec::DecoderSession>> all;
    const auto tell = [&](unsigned i, const WireBuilder &w) { WireHeader h; parseHeader(w.buf.data(), uint32_t(w.buf.size()), h); all[i]->handleMessage(h, w.buf.data(), uint32_t(w.buf.size())); };
    for (unsigned i = 0; i < 16; ++i) {
        const uint8_t name[16] = {uint8_t(i)};
        all.push_back(std::make_unique<x1e_vt_dec::DecoderSession>(i, 1, name, cc("avc1"), side));
        side.films[i].s = all[i].get();
        WireBuilder w(cc("dsta"), kFlagRequest, name, 1);
        w.addPara(cc(",fds"), cc("=fds"), about.data(), uint32_t(about.size()));
        tell(i, w);
        assert(side.heard(cc("dsta"), i + 1) && !side.errors[cc("dsta")]);
    }
    assert(side.next == 16);
    std::vector<std::thread> people;
    for (unsigned i = 0; i < 16; ++i) people.emplace_back([&, i] {
        std::mt19937 dice(i);
        const uint8_t name[16] = {uint8_t(i)};
        for (unsigned k = 0; k < 60; ++k) {
            usleep(dice() % 9000);              // sometimes the film stands still by then, sometimes it is just going to
            const WireBuilder w = shot(name, k);
            { std::lock_guard<std::mutex> lk(side.m); side.films[i].handed = Clock::now(); }
            tell(i, w);
        }
    });
    for (auto &p : people) p.join();
    usleep(200000);
    double latest = 0;
    unsigned before = 0, after = 0;
    { std::lock_guard<std::mutex> lk(side.m); for (auto &f : side.films) { assert(f.shown == 60); latest = std::max(latest, f.latest); before += f.polls; } }
    usleep(500000);
    { std::lock_guard<std::mutex> lk(side.m); for (auto &f : side.films) after += f.polls; }
    if (latest > 0.1) printf("a picture waited for %.0f ms\n", 1000 * latest);
    assert(latest < 0.1 && after - before <= 16 * 4);
    for (unsigned i = 0; i < 16; ++i) { const uint8_t name[16] = {uint8_t(i)}; tell(i, WireBuilder(cc("dfin"), kFlagRequest, name, 900)); tell(i, WireBuilder(cc("dinv"), kFlagRequest, name, 901)); }
    all.clear();
    for (auto &f : side.films) assert(f.closed);
    assert(side.replies[cc("dsta")] == 16 && side.replies[cc("dfrm")] == 960 && side.replies[cc("dfin")] == 16 && side.replies[cc("dinv")] == 16);
    printf("PASS sixteen films in the service: 960 pictures, the slowest %.1f ms on its way, %u looks in half a second when all stand still\n", 1000 * latest, after - before);
}

// Safari finishes after the first picture, which it shows while the film stands, and goes on with the second: nothing may be forgotten. And thirty at once.
static void goesOn(const x1e_vt_dec::DecStreamConfig &c, bool keeps)
{
    Side side;
    side.keeps = keeps;
    const uint8_t name[16] = {};
    x1e_vt_dec::DecoderSession film(0, 1, name, cc("avc1"), side);
    side.films[0].s = &film;
    const auto tell = [&](const WireBuilder &w) { WireHeader h; parseHeader(w.buf.data(), uint32_t(w.buf.size()), h); film.handleMessage(h, w.buf.data(), uint32_t(w.buf.size())); };
    const auto finished = [&](unsigned n) { for (unsigned t = 0; t < 4000; ++t) { { std::lock_guard<std::mutex> lk(side.m); if (side.replies[cc("dfin")] == n) return true; } usleep(1000); } return false; };
    const std::vector<uint8_t> about = described(c);
    WireBuilder w(cc("dsta"), kFlagRequest, name, 1);
    w.addPara(cc(",fds"), cc("=fds"), about.data(), uint32_t(about.size()));
    tell(w);
    assert(side.heard(cc("dsta"), 1));
    unsigned given = 0, ends = 0;
    for (unsigned part : {1u, 1u, 7u, 30u}) {
        for (unsigned k = 0; k < part; ++k) tell(shot(name, given++));
        tell(WireBuilder(cc("dfin"), kFlagRequest, name, 900 + given));
        assert(finished(++ends));
        std::lock_guard<std::mutex> lk(side.m);
        assert(side.films[0].shown == given);
        if (keeps) break;
    }
    assert(side.drains == (keeps ? 1 : 0) && !side.grey);
    tell(WireBuilder(cc("dinv"), kFlagRequest, name, 999));
}

// Opening a film takes the driver a while: whoever hands out the messages does not wait for it, and another film's picture goes on its way at once.
static void apart(const x1e_vt_dec::DecStreamConfig &c)
{
    const std::vector<uint8_t> about = described(c);
    const auto begin = [&](const uint8_t *name) { WireBuilder w(cc("dsta"), kFlagRequest, name, 1); w.addPara(cc(",fds"), cc("=fds"), about.data(), uint32_t(about.size())); return w; };
    const auto tell = [](x1e_vt_dec::DecoderSession &s, const WireBuilder &w) {
        WireHeader h;
        parseHeader(w.buf.data(), uint32_t(w.buf.size()), h);
        const auto from = Clock::now();
        s.handleMessage(h, w.buf.data(), uint32_t(w.buf.size()));
        const double took = std::chrono::duration<double>(Clock::now() - from).count();
        if (took > 0.05) printf("a message held up the others for %.0f ms\n", 1000 * took);
        assert(took < 0.05);
    };
    const uint8_t one[16] = {1}, two[16] = {2};
    {
        Side side;
        x1e_vt_dec::DecoderSession runs(0, 1, one, cc("avc1"), side), comes(1, 1, two, cc("avc1"), side);
        side.films[0].s = &runs; side.films[1].s = &comes;
        tell(runs, begin(one));
        assert(side.heard(cc("dsta"), 1));
        side.slow = 200;
        tell(comes, begin(two));
        for (unsigned k = 0; k < 10; ++k) { { std::lock_guard<std::mutex> lk(side.m); side.films[0].handed = Clock::now(); } tell(runs, shot(one, k)); usleep(8000); }
        { std::lock_guard<std::mutex> lk(side.m); assert(side.films[0].shown >= 8 && side.films[0].latest < 0.05 && side.replies[cc("dsta")] == 1); }
        // Asked twice, it opens only once; and nothing can be decoded before it is open.
        tell(comes, begin(two));
        assert(side.heard(cc("dsta"), 2) && side.errors[cc("dsta")] == -12900);
        assert(side.heard(cc("dsta"), 3) && !side.errors[cc("dsta")] && side.opens == 2);
        tell(comes, shot(two, 0));
        tell(comes, WireBuilder(cc("dfin"), kFlagRequest, two, 5));
        assert(side.heard(cc("dfin"), 1) && side.films[1].shown == 1);
        tell(comes, WireBuilder(cc("dinv"), kFlagRequest, two, 6));
        assert(side.heard(cc("dinv"), 1) && side.films[1].closed && !side.films[0].closed);
    }
    // It is to end before it is open: it says that it was opened, and then that it has ended, and the driver has nothing left.
    {
        Side side;
        side.slow = 100;
        x1e_vt_dec::DecoderSession film(0, 1, one, cc("avc1"), side);
        side.films[0].s = &film;
        tell(film, begin(one));
        tell(film, WireBuilder(cc("dinv"), kFlagRequest, one, 2));
        assert(side.heard(cc("dinv"), 1) && side.replies[cc("dsta")] == 1 && side.films[0].closed);
    }
    // The driver has no room: that is said, and it may be tried again. Also when it was to end meanwhile.
    for (const bool ends : {false, true}) {
        Side side;
        side.refuses = true; side.slow = 50;
        x1e_vt_dec::DecoderSession film(0, 1, one, cc("avc1"), side);
        side.films[0].s = &film;
        tell(film, begin(one));
        if (ends) tell(film, WireBuilder(cc("dinv"), kFlagRequest, one, 2));
        assert(side.heard(cc("dsta"), 1) && side.errors[cc("dsta")] == -12900 && side.heard(cc("dinv"), ends) && !side.next);
        if (ends) continue;
        side.refuses = false;
        tell(film, begin(one));
        assert(side.heard(cc("dsta"), 2) && !side.errors[cc("dsta")] && side.next == 1);
    }
    // Its program has gone, and nobody answers any more: the others do not wait for its end.
    {
        static Side side;
        auto film = std::make_shared<x1e_vt_dec::DecoderSession>(0, 1, one, cc("avc1"), side);
        side.films[0].s = film.get();
        tell(*film, begin(one));
        assert(side.heard(cc("dsta"), 1));
        side.deaf = true;
        tell(*film, shot(one, 0));
        usleep(20000);
        const auto from = Clock::now();
        endApart(std::move(film));
        assert(Clock::now() - from < std::chrono::milliseconds(50) && !film);
        for (unsigned i = 0; i < 8000; ++i) { { std::lock_guard<std::mutex> lk(side.m); if (side.films[0].closed) break; } usleep(1000); }
        usleep(1700000);                // it still says good-bye for its picture
        assert(side.films[0].closed);
    }
    puts("PASS films are opened and ended apart from the others");
}

int main()
{
    x1e_vt_dec::DecStreamConfig c;
    for (const auto &[w, h] : std::initializer_list<std::pair<uint32_t, uint32_t>>{{96, 96}, {200, 144}, {1392, 904}, {2520, 1560}, {2880, 2160}, {3840, 2160}, {6016, 1384}, {8192, 4352}})
        assert(takes(w, h, c) && c.width == w && c.height == h && c.codedW == (w + 15) / 16 * 16 && c.codedH == (h + 15) / 16 * 16);
    for (const auto &[w, h] : std::initializer_list<std::pair<uint32_t, uint32_t>>{{2, 2}, {16, 16}, {80, 400}, {400, 80}, {8208, 1000}, {1000, 4368}})
        assert(!takes(w, h, c));
    assert(takes(6016, 1384, c));
    sixteen(c);
    goesOn(c, false);
    goesOn(c, true);
    apart(c);
    puts("PASS a film that is finished and goes on: 39 pictures, none refused, none without those before it");
    puts("PASS the sizes: 96 x 96 to 8192 x 4352 go to the unit, and nothing smaller or larger");
}
