// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// What macOS hears of a finger, through the driver's own code (test_touch.py cuts it out of TouchDriver.h). Places in points of the desktop.
#include "../../drivers/touch/Touch.h"
#include "../../drivers/touch/Gestures.h"
#include "../../drivers/touch/i2c-hid/touch-native.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
using namespace surface6;
static constexpr x1etouch::Axes touchAxes{32767, 32767, 2743, 1829};

struct Heard { uint64_t us; unsigned slot; bool down; double x, y; };
struct Driver {
    Gestures gestures{};
    Rise rise{};
    Touches now{};
    x1etouch::Router router{};
    x1etouch::Out out{};
    struct { unsigned zones, edgeSteps; } stats{};
    Touches::Point begun{};
    uint64_t begunAt = 0, lastContact = 0, told = 0, time = 1000000;
    bool touched = false;
    unsigned late = 0, docks = 0, turn = 0;
    std::vector<Heard> heard;
    std::vector<unsigned> bright;
    bool is[10]{};
    static inline Driver *self;
    static uint64_t nowUs(void *) { return self->time; }
    static unsigned shown() { return self->turn; }
    static bool request(const char *what, unsigned v) { if (!strcmp(what, "SurfaceEdgeLevel")) self->bright.push_back(v); return true; }
    void hand(uint64_t us)
    {
        for (unsigned r = 0; r < out.count; ++r)
            for (unsigned i = 0; i < 10; ++i) {
                const uint8_t *p = out.report[r] + 1 + i * 6;
                if (!(p[0] & 4)) { assert(!is[i]); continue; }              // no finger there, and none was
                const bool down = p[0] & 1;
                assert(down || is[i]);                                      // a lift only after a touch
                assert(heard.empty() || us >= heard.back().us);
                is[i] = down;
                heard.push_back({us, i, down, (p[2] | p[3] << 8) * 1440. / 32767, (p[4] | p[5] << 8) * 960. / 32767});
            }
    }
    // The processors hear of each look at a finger (InputSign.h); the swipe for the Dock counts as well, and a hand at the edge that macOS is not told of does not.
    struct InputSign { static void give(void *, unsigned ms) { assert(ms == self->time / 1000); ++self->hands; } };
    struct { void *shared() const { return nullptr; } } platform;
    unsigned hands = 0;
#include "touch_driver.inc"
    struct At { double x, y; };
    void frame(const std::vector<At> &fingers)
    {
        self = this;
        now.count = unsigned(fingers.size());
        for (unsigned i = 0; i < now.count; ++i)
            now.point[i] = {i + 3, unsigned(fingers[i].x * 32767 / 1440 + .5), unsigned(fingers[i].y * 32767 / 960 + .5)};
        moved();
    }
    void pass_time(unsigned us) { self = this; time += us; idle(time); }
    bool down() const { for (bool b : is) if (b) return true; return false; }
};
static bool near(double a, double b) { return a - b < .1 && b - a < .1; }
// One finger from A to B in MS, a report every 8 ms, or only the first and the last.
static Driver stroke(Driver::At a, Driver::At b, unsigned ms, bool talks = true, unsigned turn = 0)
{
    Driver d;
    d.turn = turn;
    d.frame({a});
    for (unsigned t = 2; t < ms; t += 2) {
        d.pass_time(2000);
        if (talks && t % 8 == 0) d.frame({{a.x + (b.x - a.x) * t / ms, a.y + (b.y - a.y) * t / ms}});
    }
    d.time = 1000000 + ms * 1000ull;
    d.frame({});
    if (d.docks) for (unsigned i = 0; i < 60; ++i) d.pass_time(2000);   // the swipe for the Dock goes on by itself
    assert(!d.down() && d.gestures.state == Gestures::Free);
    return d;
}
static bool whole(const Driver &d, Driver::At a, unsigned ms)     // the system has it from the first moment on, at the right place
{
    return d.heard.size() >= 2 && d.heard[0].down && near(d.heard[0].x, a.x) && near(d.heard[0].y, a.y) && d.heard[0].us == 1000000 &&
           !d.heard.back().down && d.heard.back().us == 1000000 + ms * 1000ull && d.bright.empty();
}

int main()
{
    // A tap, anywhere: the Apple menu, the clock, a button at the right edge, a scroll bar.
    const Driver::At taps[] = {{22,12}, {5,5}, {34,20}, {45,12}, {1420,480}, {1406,480}, {1439,300}, {1400,480}, {1420,12}, {1435,940}, {700,480}};
    for (auto t : taps) for (unsigned ms : {24u, 80u, 200u, 400u, 900u}) for (bool talks : {true, false}) {
        const auto d = stroke(t, t, ms, talks);
        assert(whole(d, t, ms));
        // At the edge a tap comes with its lift; a finger that rests is told after a quarter of a second, whether the panel speaks or not.
        const bool edge = (t.x > 1405 && t.y > 96 && t.y < 864) || t.y > 912;
        assert(d.late == edge);
    }
    {   // A finger that rests at the edge: the system knows it while it is still down, for a long press needs that.
        Driver d;
        d.frame({{1420,480}});
        for (unsigned i = 0; i < 124; ++i) d.pass_time(2000);
        assert(d.heard.empty());
        for (unsigned i = 0; i < 3; ++i) d.pass_time(2000);
        assert(d.is[0] && d.heard[0].us == 1000000 && d.late == 1);
        const size_t n = d.heard.size();
        for (unsigned i = 0; i < 100; ++i) d.pass_time(2000);
        assert(d.heard.size() == n);                                    // once
    }
    {   // A hand is never quite still.
        const auto d = stroke({1420,480}, {1414,488}, 700);
        assert(whole(d, {1420,480}, 700));
    }
    {   // From the right edge into the picture: known after 12 points.
        const auto d = stroke({1435,480}, {1100,500}, 200);
        assert(whole(d, {1435,480}, 200) && d.late == 1);
        double x = 1440;
        for (auto &h : d.heard) if (h.down) { assert(h.x <= x + .1); x = h.x; }
    }
    // Aslant, more across than along it, and the other way round.
    assert(whole(stroke({1435,480}, {1335,420}, 200), {1435,480}, 200));
    assert(stroke({1435,300}, {1405,700}, 400).heard.empty());
    // Along the edge: the brightness, and nothing for the system. As before it is 90 at the top and 15 at the bottom.
    {
        auto d = stroke({1430,480}, {1428,0}, 400);
        assert(d.heard.empty() && !d.late && d.bright.size() > 10 && d.bright.back() >= 88 && d.bright.back() <= 90);
        for (unsigned i = 1; i < d.bright.size(); ++i) assert(d.bright[i] > d.bright[i-1]);
        d = stroke({1430,480}, {1410,955}, 2000);
        assert(d.heard.empty() && d.bright.back() <= 17);
        d = stroke({1430,300}, {1430,600}, 3000);                       // slowly
        assert(!d.bright.empty() && d.heard.empty());
    }
    {   // Two fingers near the edge scroll and pinch.
        Driver d;
        d.frame({{1420,400}});
        d.pass_time(8000);
        d.frame({{1420,402}, {1350,402}});
        assert(d.late == 1 && d.is[0] && d.is[1] && d.heard[0].us == 1000000);
        for (unsigned i = 0; i < 40; ++i) { d.pass_time(8000); d.frame({{1420,402. + i * 5}, {1350,402. + i * 5}}); }
        d.frame({{1350,600}}); d.frame({});
        assert(!d.down() && d.bright.empty());
    }
    {   // A finger elsewhere first: the edge is nothing special then, nor for a second one there.
        Driver d;
        d.frame({{700,400}});
        d.frame({{700,400}, {1430,400}});
        for (unsigned i = 0; i < 40; ++i) { d.pass_time(8000); d.frame({{700,400}, {1430,400. + 10 * i}}); }
        d.frame({});
        assert(d.bright.empty() && !d.late && !d.down());
    }
    // Turned pictures: the edge goes with the picture, the places stay the panel's.
    const unsigned most = 32767, corners[4][4][2] = {{{0,0},{most,0},{most,most},{0,most}}, {{most,0},{most,most},{0,most},{0,0}},
                                                     {{most,most},{0,most},{0,0},{most,0}}, {{0,most},{0,0},{most,0},{most,most}}};
    for (unsigned t = 0; t < 4; ++t) for (unsigned c = 0; c < 4; ++c) {
        unsigned x = corners[0][c][0], y = corners[0][c][1];
        Gestures::place(t, x, y);
        assert(x == corners[t][c][0] && y == corners[t][c][1]);
    }
    assert(stroke({700,2}, {300,2}, 400, true, 1).heard.empty() && whole(stroke({700,2}, {700,2}, 80, true, 1), {700,2}, 80));
    assert(whole(stroke({1430,480}, {1430,100}, 400, true, 2), {1430,480}, 400));

    // 27.3-0.9.15: from below into the picture. However fast, slow or aslant, and however the picture stands, the system hears of one swipe that it takes.
    auto turned = [](Driver::At p, unsigned t) {                        // a place of the picture, in points as the panel has it
        const double w = t & 1 ? 960 : 1440, h = t & 1 ? 1440 : 960;
        unsigned x = unsigned(p.x / w * 32767), y = unsigned(p.y / h * 32767);
        Gestures::back(t, x, y);
        return Driver::At{x * 1440. / 32767, y * 960. / 32767};
    };
    for (unsigned t = 0; t < 4; ++t) for (double from : {1., 6., 14., 25.}) for (unsigned ms : {40u, 90u, 160u, 640u, 1500u}) for (double lean : {0., 60.}) {
        const double h = t & 1 ? 1440 : 960;
        const auto d = stroke(turned({500, h - from}, t), turned({500 + lean, h - from - 170}, t), ms, true, t);
        assert(d.docks == 1 && !d.late && d.heard.size() == 10 && d.heard[0].down && !d.heard[9].down);
        for (unsigned i = 0; i < 10; ++i) {
            const auto at = turned({500, h - 14 - 6. * (i < 9 ? i : 8)}, t);
            assert(d.heard[i].x - at.x < 1.5 && at.x - d.heard[i].x < 1.5 && d.heard[i].y - at.y < 1.5 && at.y - d.heard[i].y < 1.5);
        }
        const uint64_t took = d.heard[9].us - d.heard[0].us;
        assert(took >= 63000 && took <= 130000);
    }
    assert(stroke({700,920}, {700,600}, 80).docks == 1);                // seen late, but it moves as if it came from below
    assert(whole(stroke({700,920}, {700,700}, 500), {700,920}, 500));   // the same start, slowly: a scroll
    assert(whole(stroke({700,905}, {700,600}, 80), {700,905}, 80));     // too high up for one from below
    assert(whole(stroke({700,950}, {900,945}, 300), {700,950}, 300));   // along the edge, over the Dock
    assert(whole(stroke({700,940}, {700,958}, 200), {700,940}, 200));   // down and out
    {   // A finger that rests on the Dock is told while it is down: after a quarter of a second, and higher up at once.
        Driver d;
        d.frame({{700,945}});
        for (unsigned i = 0; i < 124; ++i) d.pass_time(2000);
        assert(d.heard.empty());
        for (unsigned i = 0; i < 3; ++i) d.pass_time(2000);
        assert(d.is[0] && d.heard[0].us == 1000000 && near(d.heard[0].y, 945) && d.late == 1 && !d.docks);
        Driver e;
        e.frame({{700,920}});
        for (unsigned i = 0; i < 14; ++i) e.pass_time(2000);
        assert(e.is[0] && near(e.heard[0].y, 920));
    }
    {   // The finger stays down and moves on: nothing more of it, and the next one is as any other.
        Driver d;
        d.frame({{700,955}});
        for (unsigned i = 1; i < 100; ++i) { d.pass_time(8000); d.frame({{700,955. - i * 5}}); }
        assert(d.docks == 1 && !d.down() && d.heard.size() == 10);
        d.frame({}); d.pass_time(2000); d.frame({{300,300}});
        assert(d.is[0] && d.heard.size() == 11 && near(d.heard[10].x, 300));
        d.frame({});
    }
    {   // Another finger in the middle of the swipe: that one is up first, and the times go on.
        Driver d;
        d.frame({{700,955}}); d.pass_time(8000); d.frame({{700,930}}); d.pass_time(8000); d.frame({}); d.pass_time(2000);
        assert(d.docks == 1 && d.down() && d.rise.left);
        d.frame({{300,300}});
        size_t ups = 0; for (auto &h : d.heard) ups += !h.down;
        assert(ups == 1 && !d.rise.left && d.is[0] + d.is[1] == 1 && near(d.heard.back().x, 300));
    }

    // Whatever fingers do: what goes down comes up, in the order of time, and with the brightness the system hears nothing.
    srand(7);
    for (unsigned run = 0; run < 3000; ++run) {
        Driver d;
        std::vector<Driver::At> f;
        for (unsigned step = 0; step < 60; ++step) {
            if (rand() % 6 == 0 && f.size() < 5) f.push_back({rand() % 3 ? 1400. + rand() % 40 : rand() % 1440, double(rand() % 960)});
            if (rand() % 9 == 0 && !f.empty()) f.erase(f.begin() + rand() % f.size());
            for (auto &p : f) {
                p.x += rand() % 21 - 10; p.y += rand() % 61 - 30;
                p.x = p.x < 0 ? 0 : p.x > 1440 ? 1440 : p.x; p.y = p.y < 0 ? 0 : p.y > 960 ? 960 : p.y;
            }
            for (unsigned i = rand() % 60; i--;) d.pass_time(2000);
            const size_t heard = d.heard.size(), bright = d.bright.size();
            d.frame(f);
            assert(heard == d.heard.size() || bright == d.bright.size());
            assert(!f.empty() || !d.down() || d.rise.left);
        }
        d.frame({});
        for (unsigned i = 0; i < 60; ++i) d.pass_time(2000);
        assert(!d.down());
    }
    printf("PASS every tap and stroke reaches the system whole, a slide along the edge is ours, and one from below brings the Dock\n");
}
