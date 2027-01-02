// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The charge limit: powerd's words (drivers/battery/SmcKeys.h), and the rule by which the SAM is told (ChargeLimit.h), against a SAM as linux-surface's people found it.
#include "../../drivers/battery/ChargeDesk.h"
#include "../../drivers/battery/SmcKeys.h"
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <vector>
using namespace charge;

struct Sam {
    unsigned ways = 3, way = 0, before = 0, percent = 0, asks = 0, silent = 0, size = 10;
    unsigned more = 0;                                           // behind the percent, where there is nothing
    bool refuses = false, deaf = false, mute = false, wrong = false;             // says no; hears nothing; does as told and does not answer; does something else, the first time
    std::vector<unsigned> told;
    unsigned slow = 0, lag = 0, oldWay = 0, oldPercent = 0, slept = 0;       // SLOW: so many answers still say what was before
    void pause(unsigned n) { slept += n; }
    unsigned ask(uint8_t *b, unsigned room, unsigned &got)
    {
        ++asks;
        if (silent) { --silent; return 2; }
        assert(room == 16);
        for (unsigned i = 0; i < room; ++i) b[i] = 0;
        b[0] = uint8_t(ways); const bool was = lag && lag--; b[4] = uint8_t(was ? oldWay : way); b[5] = uint8_t(before); b[6] = uint8_t(was ? oldPercent : percent); b[9] = uint8_t(more);
        got = size;
        return 0;
    }
    unsigned set(unsigned to, unsigned &status)
    {
        assert(!to || (to >= 50 && to <= 80));                   // never anything else, whatever macOS says
        told.push_back(to);
        status = refuses ? 3 : 0;
        if (refuses) return 3;
        if (deaf) return 2;
        oldWay = way; oldPercent = percent; lag = slow;
        before = way; way = to != 0; percent = wrong && told.size() == 1 ? 75 : to;
        return mute ? 2 : 0;
    }
};

static SmcResult says(unsigned selector, const SmcKeyData &in, SmcKeyData &out, Wish w = {}, unsigned size = keyBytes)
{
    uint8_t a[keyBytesLong]{}, b[keyBytesLong];
    memset(b, 0xee, sizeof(b));
    memcpy(a, &in, sizeof(in));
    const auto r = smcCall({selector, a, size, b, size, true}, w);
    if (r.size) { memcpy(&out, b, sizeof(out)); for (unsigned i = sizeof(out); i < size; ++i) assert(!b[i]); }
    return r;
}

int main()
{
    // What powerd sends: 80 percent, and the end of it. Then what the others ask.
    SmcKeyData in{}, out{};
    in.key = keyChls; in.data8 = SmcKeyInfo;
    auto r = says(2, in, out); assert(r.status == SmcSays::Ok && !out.result && out.dataSize == 2 && !r.apply);
    in.data8 = SmcWrite; in.dataSize = 2; in.bytes[0] = 80; in.bytes[1] = 1;
    r = says(2, in, out); assert(r.apply && r.percent == 80 && r.flags == 1 && !out.result && r.size == keyBytes);
    in.bytes[0] = 0; in.bytes[1] = 0; r = says(2, in, out); assert(r.apply && !r.percent);
    for (unsigned p = 0; p < 256; ++p) {
        in.bytes[0] = uint8_t(p); r = says(2, in, out);
        const bool can = !p || p == 100 || (p >= 50 && p <= 80);
        assert(r.apply == can && (can || r.status == (p > 100 ? SmcSays::BadArgument : SmcSays::Unsupported)) && (can || !r.size));
    }
    in.bytes[0] = 80; in.dataSize = 1; assert(says(2, in, out).status == SmcSays::BadArgument);
    in.data8 = SmcRead; r = says(2, in, out, Wish::of(Wish::pack(80, 5))); assert(out.bytes[0] == 80 && out.bytes[1] == 5 && out.dataSize == 2);
    in.key = 0x42535443; r = says(2, in, out); assert(r.status == SmcSays::Ok && out.result == SmcNoKey && !r.apply && r.missing == 0x42535443);
    in.data8 = SmcWrite; in.dataSize = 2; r = says(2, in, out); assert(out.result == SmcNoKey && !r.apply);
    in.data8 = SmcKeyFromIndex; r = says(2, in, out, {}, keyBytesLong); assert(out.result == SmcNoIndex && !out.key && r.size == keyBytesLong);
    for (unsigned size : {0u, 79u, 81u, 167u}) assert(says(2, in, out, {}, size).status == SmcSays::BadArgument);
    assert(smcCall({0, nullptr, 0, nullptr, 0, true}, {}).status == SmcSays::Ok && smcCall({1, nullptr, 0, nullptr, 0, true}, {}).status == SmcSays::Ok);
    assert(smcCall({3, nullptr, 0, nullptr, 0, true}, {}).status == SmcSays::Unsupported && smcCall({2, nullptr, 80, nullptr, 80, true}, {}).status == SmcSays::BadArgument);
    assert(smcCall({0, nullptr, 0, nullptr, 0, false}, {}).status == SmcSays::BadArgument);
    for (unsigned i = 0; i < 32; ++i) assert(smcOpens(i >> 3, i & 1, i & 2, i & 4) == ((i & 7) == 7 && i >> 3 < 2));
    const Wish w = Wish::of(Wish::pack(80, 0x81)); assert(w.any && w.percent == 80 && w.flags == 0x81 && !Wish::of(0).any);

    const Wish eighty = Wish::of(Wish::pack(80, 0)), none = Wish::of(Wish::pack(0, 0)), full = Wish::of(Wish::pack(100, 0));
    using Told = std::vector<unsigned>;
    unsigned ms = 5000;
    const auto run = [&](Limit &l, Sam &s, Wish wish, bool may, unsigned rounds, bool kept = true) { unsigned news = 0; for (unsigned i = 0; i < rounds; ++i, ms += 2000) news += l.step(s, wish, may, kept, ms); return news; };
    {   // Nobody may send anything, or the first answer is not on the disk: it is looked at, and nothing else, whatever is wanted. Macos does not hear of a limit.
        Sam s; Limit l; assert(run(l, s, {}, false, 1000) == 1 && run(l, s, eighty, false, 1000) == 0 && run(l, s, eighty, true, 1000, false) == 0);
        assert(s.told.empty() && s.asks < 24 && l.state == Limit::Known && !l.now() && !l.agrees(eighty) && l.agrees(none) && l.agrees(full) && l.raw[0] == 3 && l.size == 10);
        // Then it may: once, and never again while it stays so. And nobody has said anything: nothing.
        Sam t; Limit m; assert(run(m, t, {}, true, 1000) == 1 && t.told.empty());
        assert(run(l, s, eighty, true, 1000) == 1 && s.told == Told{80} && l.now() == 80 && l.agrees(eighty) && !l.off && l.before == 0 && l.raw[6] == 80);
        assert(run(l, s, none, true, 1000) == 1 && (s.told == Told{80, 0}) && !l.now() && s.way == 0 && l.agrees(none));
        assert(run(l, s, full, true, 1000) == 0 && s.told.size() == 2);
    }
    {   // It has the limit from the start before, or from Windows: nothing is sent, macOS hears that it holds, and off is off.
        Sam s; s.way = 1; s.percent = 80; Limit l; run(l, s, eighty, false, 100); assert(s.told.empty() && l.now() == 80 && l.agrees(eighty) && !l.agrees(none));
        run(l, s, none, true, 100); assert(s.told == Told{0} && !s.way);
        Sam t; t.way = 1; t.percent = 60; Limit m; run(m, t, {}, true, 100); assert(t.told.empty() && m.now() == 60);
        run(m, t, eighty, true, 100); assert(t.told == Told{80});
    }
    {   // Somebody changes it behind our back: seen within five minutes, and put right.
        Sam s; Limit l; run(l, s, eighty, true, 10); s.way = 0; s.percent = 0; run(l, s, eighty, true, 160); assert((s.told == Told{80, 80}) && l.now() == 80);
    }
    // It says no, does not hear it, or does something else: what was there is sent back, once, and that is all for this start. And one that does it without an answer.
    for (const unsigned old : {0u, 60u}) for (int kind = 0; kind < 4; ++kind) {
        Sam s; s.way = old != 0; s.percent = old; Limit l; run(l, s, {}, true, 3);
        (kind == 0 ? s.refuses : kind == 1 ? s.deaf : kind == 2 ? s.wrong : s.mute) = true;
        run(l, s, eighty, true, 2000);
        if (kind == 3) { assert(s.told == Told{80} && l.agrees(eighty) && !l.off); continue; }
        assert((s.told == Told{80, old}) && l.off && !l.agrees(eighty) && l.now() == old && s.percent == old && l.sent == 1 && (kind || l.status == 3));
        s.refuses = s.deaf = s.wrong = false;
        run(l, s, none, true, 200); run(l, s, Wish::of(Wish::pack(70, 0)), true, 200); assert(s.told.size() == 2);
    }
    {   // Silent right after it has been told, or not yet of the new mind, for a moment and for longer.
        Sam s; Limit l; run(l, s, {}, true, 3); s.silent = 7; run(l, s, eighty, true, 50); assert(s.told == Told{80} && l.agrees(eighty) && s.slept == 7 * Limit::between);
        Sam u; Limit n; run(n, u, {}, true, 3); u.slow = 7; run(n, u, eighty, true, 50); assert(u.told == Told{80} && n.agrees(eighty) && !n.off);
        Sam t; Limit m; run(m, t, {}, true, 3); t.silent = 8; run(m, t, eighty, true, 50); assert((t.told == Told{80, 0}) && m.off && !m.now() && !t.way);
    }
    {   // One that does not know of it, is silent, or answers in another form: left alone. Silent for a moment later: what is known stays.
        Sam s; s.silent = 9; Limit l; run(l, s, eighty, true, 1000); assert(l.state == Limit::Without && s.asks == 5 && s.told.empty());
        Sam y; y.silent = 4; Limit r0; run(r0, y, eighty, true, 1000); assert(r0.agrees(eighty) && y.told == Told{80});
        Sam t; t.ways = 1; Limit m; run(m, t, eighty, true, 1000); assert(m.state == Limit::Without && t.asks == 1 && t.told.empty());
        Sam v; Limit o; run(o, v, eighty, true, 5); v.silent = 1; run(o, v, eighty, true, 160); assert(o.now() == 80 && v.told.size() == 1);
        for (int kind = 0; kind < 7; ++kind) {
            Sam u; (kind == 0 ? u.size : kind == 1 ? u.ways : kind == 2 ? u.way : kind == 3 ? u.before : kind == 4 ? u.more : u.percent) = kind == 0 ? 9 : kind == 5 ? 30 : 9;
            if (kind == 5) u.way = 1;
            if (kind == 6) { u.percent = 101; u.way = 1; }
            Limit n; run(n, u, eighty, true, 1000); assert(n.state == Limit::Without && n.error == Limit::Strange && u.told.empty() && n.size == u.size && n.raw[0] == u.ways);
        }
        Sam w; w.size = 30; Limit q; run(q, w, eighty, true, 10); assert(q.agrees(eighty) && q.size == 30);               // more settings with a later firmware
        // A wish of something that it does not take goes nowhere.
        Sam x; Limit p; for (unsigned bad : {1u, 49u, 81u, 85u, 95u, 99u, 255u}) { run(p, x, Wish::of(Wish::pack(bad, 0)), true, 50); assert(!p.agrees(Wish::of(Wish::pack(bad, 0)))); } assert(x.told.empty());
    }
    // The one that asks and the one that answers, a twentieth of a second apart: LOOKS, the SAM's thread comes by every so many pauses; KEPT, when its first answer is on the disk; WAKES,
    // when it speaks for the first time.
    struct Play {
        Sam sam; Limit limit; Desk desk{}; unsigned t = 0, looks = 12, kept = 0, wakes = 0; bool may = true; unsigned secondAt = ~0u, second = 0, ms = 7000;
        void thread() { if (t < wakes) return; const auto q = desk.question(); limit.step(sam, q.wish, may, t >= kept, ms + 20 * t); desk.answer(q, limit, may, t >= kept); }
        bool want(unsigned percent) { return desk.want(percent, 0, [this](unsigned n) { assert(n == Desk::step); if (++t == secondAt) { __atomic_store_n(&desk.wish, Wish::pack(second, 0), __ATOMIC_RELEASE); __atomic_add_fetch(&desk.asked, 1, __ATOMIC_ACQ_REL); } if (t % looks == 0) thread(); }); }
    };
    { Play p; assert(p.want(80) && p.sam.told == Told{80} && p.desk.now().percent == 80 && !p.desk.open() && p.t <= 24); assert(p.want(80) && p.sam.told.size() == 1); assert(p.want(0) && !p.sam.way && !p.desk.now().percent); }
    // The first answer comes onto the disk while it waits, or the SAM speaks only then: yes, as soon as it is so. Later than three seconds: no, and the SAM is told all the same.
    for (const unsigned at : {1u, 60u, 120u, 138u}) {
        Play p; p.kept = at; assert(p.want(80) && p.t >= at && p.sam.told == Told{80});
        Play q; q.wakes = at; assert(q.want(80) && q.t >= at);
        Play r; r.kept = at; r.sam.way = 1; r.sam.percent = 80; assert(r.want(80) && r.t <= 24 && r.sam.told.empty());          // it has it from the start before: nothing to wait for
    }
    { Play p; p.kept = 400; assert(!p.want(80) && p.t == 151 && p.sam.told.empty() && p.desk.open()); p.t = 408; p.thread(); assert(p.sam.told == Told{80} && p.desk.now().percent == 80 && !p.desk.open()); }
    // May not, cannot, or has no such way: no, and at once.
    { Play p; p.may = false; p.kept = 400; assert(!p.want(80) && p.t <= 12 && p.sam.told.empty()); assert(p.want(0)); }
    { Play p; p.sam.ways = 1; assert(!p.want(80) && p.t <= 24); const unsigned t = p.t; assert(!p.want(80) && p.t == t); }
    { Play p; p.sam.deaf = true; assert(!p.want(80) && p.t <= 12 && p.limit.off && (p.sam.told == Told{80, 0})); assert(!p.want(70) && p.sam.told.size() == 2); }
    // Something else is wanted while the first one waits: that is what is done, and the first one hears no. The same once more: both hear yes.
    { Play p; p.kept = 60; p.secondAt = 30; p.second = 0; assert(!p.want(80) && p.sam.told.empty() && !p.sam.way && !p.desk.open()); }
    { Play p; p.kept = 60; p.secondAt = 30; p.second = 70; assert(!p.want(80) && p.sam.told == Told{70} && p.desk.now().percent == 70); }
    { Play p; p.kept = 60; p.secondAt = 30; p.second = 80; assert(p.want(80) && p.sam.told == Told{80}); }

    Limit l; l.state = Limit::Known; l.way = Limit::User; l.percent = 80;
    assert(l.holds(true, false, 80) && l.holds(true, false, 90) && l.holds(true, false, 75) && !l.holds(true, false, 74) && !l.holds(true, true, 80) && !l.holds(false, false, 80));
    l.way = Limit::Own; assert(!l.holds(true, false, 80));
    puts("PASS the charge limit: powerd's words, and the SAM told once of what it takes, and of nothing else");
}
