// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The ring between the kernel and the sound plug-in, and the beat, without any hardware.
#include "../../drivers/audio/SoundRing.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <vector>
using surface8::SoundRing;
struct Side { M8AudioStatus status{}; M8AudioClient client{}; std::vector<int16_t> samples = std::vector<int16_t>(M8_CAPACITY * 2); SoundRing ring; Side() { ring.status = &status; ring.client = &client; ring.samples = samples.data(); } };
int main()
{
    // Playing: nothing before two periods are there, then every sample once and in order, over the end of the ring, whatever the pieces.
    for (unsigned piece : {128u, 441u, 512u, 1024u, 4096u}) {
        Side s;
        s.ring.begin(M8Playback, 1000, 7200000);
        uint64_t written = 0, heard = 0, empty = 0;
        int16_t out[2 * M8_PERIOD];
        // The system writes PIECE frames whenever as many have gone by.
        for (uint64_t frame = 0; frame < 48000 * 5; ++frame) {
            if (frame % piece == 0) {
                for (unsigned i = 0; i < piece; ++i, ++written) { const unsigned at = written % M8_CAPACITY; s.samples[2 * at] = int16_t(written % 32000); s.samples[2 * at + 1] = int16_t(-int(written % 32000)); }
                M8_STORE(&s.client.cursor, written);
            }
            if (frame % M8_PERIOD == 100) {
                if (!s.ring.pull(out)) { ++empty; continue; }
                for (unsigned i = 0; i < M8_PERIOD; ++i, ++heard) assert(out[2 * i] == int16_t(heard % 32000) && out[2 * i + 1] == int16_t(-int(heard % 32000)));
            }
        }
        assert(heard > 48000 * 4 && !s.status.invalidCursors);
        const uint64_t late = written - heard;
        printf("pieces of %u: %llu empty periods at the beginning, %llu frames in hand\n", piece, empty, late);
        assert(empty < 30 && late < 3 * piece + 8 * M8_PERIOD);
    }
    // A client that lies about its cursor gets silence, and nothing outside of the ring is read.
    {
        Side s;
        int16_t out[2 * M8_PERIOD];
        s.ring.begin(M8Playback, 0, 7200000);
        for (uint64_t lie : {~0ull, uint64_t(M8_CAPACITY) + 1, 1ull << 63}) { s.client.cursor = lie; assert(!s.ring.pull(out)); }
        assert(s.status.invalidCursors == 3 && s.status.cursor == 0);
        s.ring.begin(M8Capture, 0, 7200000);
        s.client.cursor = 5;
        s.ring.push(out, M8_PERIOD);
        assert(s.status.cursor == 0 && s.status.invalidCursors == 1);
        s.client.cursor = 0;
        for (unsigned i = 0; i < 40; ++i) s.ring.push(out, M8_PERIOD);          // nobody takes it: it ends at the ring's size
        assert(s.status.cursor == M8_CAPACITY / M8_PERIOD * M8_PERIOD && s.status.shortFrames);
    }
    // The beat: a sound clock 0.02 percent beside the computer's, seen up to 2 ms late. The time stamps follow it, evenly.
    {
        Side s;
        const double ticks = 24000000, one = ticks * M8_BEAT / 48000 * 1.0002;
        s.ring.begin(M8Playback, 5000000, uint64_t(ticks * M8_BEAT / 48000));
        srand(1);
        double worst = 0;
        uint64_t before = 0;
        for (unsigned period = 1; period <= 30 * 400; ++period) {
            const double real = 5000000 + one * period / 30;
            s.ring.beat(period, uint64_t(real) + uint64_t(rand() % 48000));
            if (period % 30) continue;
            assert(s.status.beatFrames == uint64_t(period) * M8_PERIOD && !(s.status.beatTurn & 1) && s.status.beatTime > before);
            const double step = before ? double(s.status.beatTime - before) / one - 1 : 0, off = (double(s.status.beatTime) - real) / ticks;
            if (period > 30 * 200) { if (step > worst) worst = step; if (-step > worst) worst = -step; assert(off > -0.001 && off < 0.003); }
            before = s.status.beatTime;
        }
        printf("two time stamps differ by at most %.3f percent from the real clock\n", worst * 100);
        assert(worst < 0.0025);
        // After a stand-still it begins anew instead of running after it.
        const uint64_t late = s.status.beatTime + uint64_t(one * 5);
        s.ring.beat(30 * 401, late);
        assert(s.status.beatTime == late);
    }
    // The speakers have run for six periods before somebody is heard: the first beat is 30 periods later, and not 24 (until 27.3-1.1.24).
    {
        Side s;
        const uint64_t one = 19200000ull / 100;
        s.ring.begin(M8Playback, 6 * one, 30 * one, 6);
        for (unsigned period = 7; period <= 36; ++period) { assert(!s.status.beatFrames); s.ring.beat(period, period * one); }
        assert(s.status.beatFrames == M8_BEAT && s.status.beatTime == 36 * one);
    }
    printf("PASS\n");
}
