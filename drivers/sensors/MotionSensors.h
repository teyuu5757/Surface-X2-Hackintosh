// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The accelerometer, the gyroscope, the compass, and what the processor works out of them: gravity, and how the machine is held. On the Surface they
// are an LSM6DSO and an MMC56x3 behind the audio processor [Microsoft's settings; all five kinds answered in 27.3-0.1.9].
//
// The accelerometer always runs, slowly, for the edge that is up (Posture.h). The others rest until a program reads the sensors (wanted), except that
// each of them is tried once after the start: the journal then says what it gave. One is asked at a time. A sensor takes only certain rates and
// refuses the rest (measured with the light sensor), so after a refusal or no answer the next rate of a list is tried; one that never answers is
// asked once a minute.
#pragma once
#include "MotionReport.h"
#include "Posture.h"
#include "SensorStream.h"

namespace surface8 {
struct MotionSensors {
    using Kind = MotionReport::Kind;
    static constexpr unsigned Count = MotionReport::Count;
    static constexpr uint32_t slow = 0x41200000, quick = 0x42480000;            // 10 and 50 a second, as floats
    // 26, 52, 25, 50, 100, 20, 5 and 1: the first of the list is the wanted one
    static constexpr uint32_t rates[] = {0, 0x41d00000, 0x42500000, 0x41c80000, 0x42480000, 0x42c80000, 0x41a00000, 0x40a00000, 0x3f800000};
    static constexpr unsigned steps = sizeof(rates) / sizeof(rates[0]), patience = 2 * steps, enough = 3;
    static constexpr uint64_t answer = 5000000, silence = 10000000, pause = 1000000, later = 60000000;     // µs
    struct Way {
        SensorStream s;
        bool on = false, tried = false, tested = false;     // TESTED: it has been tried, whatever came of it; TRIED: it gave readings
        unsigned step = 0, misses = 0, had = 0, faults = 0;
        uint32_t want = 0, first[3]{};
        uint64_t again = 0, heard = 0;
        Way(x1e_qrtr::State &r, const char *kind, uint32_t port, unsigned least) : s(r, kind, port, least) {}
    } way[Count];
    Posture posture{};
    bool wanted = false;        // a program reads them
    int asking = -1;            // the one that has not answered yet
    uint64_t until = 0;
    uint64_t time = 0;          // of the last look, in µs: what comes in between is as old as that
    void *context = nullptr;
    void (*give)(void *, Kind, const SensorStream &) = nullptr;     // a reading for the programs
    void (*turned)(void *, int edge) = nullptr;

    explicit MotionSensors(x1e_qrtr::State &r)
        : way{{r, "accel", 20, 3}, {r, "gyro", 21, 3}, {r, "mag", 22, 3}, {r, "gravity", 23, 3}, {r, "device_orient", 24, 1}} {}
    // Not to be moved afterwards.
    void open(SensorDesk &desk)
    {
        for (auto &w : way) { w.s.context = this; w.s.take = took; desk.add(w.s); }
    }
    // Again and again. Sends one message at the most.
    void look(uint64_t now)
    {
        time = now;
        if (asking >= 0) {
            Way &w = way[asking];
            const bool no = w.s.refused + w.s.errors != w.faults, late = now >= until;
            // The last one speaks only when something changes; that it has not refused has to be enough.
            const bool on = w.s.readings != w.had || (asking == MotionReport::Orient && late && !no && w.s.asked);
            if (!on && !no && !late) return;
            asking = -1;
            if (on) { w.on = true; w.misses = 0; w.heard = now; return; }
            miss(w, now);
            return;
        }
        bool trial = false;                     // one after the other
        for (unsigned i = 0; i < Count; ++i) {
            Way &w = way[i];
            const bool test = !trial && !w.tested;
            trial = trial || test;
            const bool need = i == MotionReport::Accel || wanted || test;
            const bool steady = i != MotionReport::Orient;
            const uint32_t want = !steady ? 0 : i == MotionReport::Accel && !wanted ? slow : quick;
            if (test && w.on && (!steady || w.s.readings - w.had >= enough)) { w.tested = w.tried = true; return; }
            if (steady && w.on && now - w.heard > silence) { miss(w, now); return; }
            if (!need && w.on) { w.s.end(); w.on = false; return; }
            if (need && now >= w.again && (!w.on || w.want != want)) {
                w.want = want;
                w.had = w.s.readings;
                w.faults = w.s.refused + w.s.errors;
                w.s.asked = false;
                asking = int(i);
                until = now + (steady || !w.s.known ? answer : pause);
                w.s.ask(want && rates[w.step] ? rates[w.step] : want);
                return;
            }
        }
    }

private:
    void miss(Way &w, uint64_t now)
    {
        w.on = false;
        if (w.s.known) w.step = (w.step + 1) % steps;       // until it is found there is nothing wrong with the rate
        w.again = now + pause;
        if (++w.misses < patience) return;
        w.tested = true;
        w.misses = patience - 1;
        w.again = now + later;
    }
    static void took(void *self, SensorStream &s)
    {
        auto &m = *static_cast<MotionSensors *>(self);
        const unsigned i = s.port - m.way[0].s.port;
        Way &w = m.way[i];
        w.heard = m.time;
        if (!w.tried) for (unsigned k = 0; k < 3; ++k) w.first[k] = k < s.count ? s.raw[k] : 0;
        if (i == MotionReport::Accel) {
            int64_t v[3];
            for (unsigned k = 0; k < 3; ++k) v[k] = MotionReport::millionths(s.raw[k]) / 1000;
            if (m.posture.feed(v[0], v[1], v[2], m.time / 1000) && m.turned) m.turned(m.context, m.posture.edge);
        }
        if (m.wanted && m.give) m.give(m.context, Kind(i), s);
    }
};
} // namespace surface8
