// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.1.9. One direction's samples between the kernel and the sound plug-in (AudioAbi.h). What the plug-in writes is not trusted: a wrong
// cursor gives silence, never a place outside of the ring.
#pragma once
#include "SoundVoice.h"

namespace surface8 {
struct SoundRing {
    M8AudioStatus *status = nullptr;
    const M8AudioClient *client = nullptr;
    int16_t *samples = nullptr;
    M8VoiceValues *values = nullptr;            // these two: for the plug-in, behind STATUS in the same page
    M8FactoryValues *factory = nullptr;
    // The beat: its time and its length, evened out, since what comes back is only looked for every millisecond.
    uint64_t at = 0, length = 0, beats = 0;     // in the clock's ticks, LENGTH 256 times
    uint64_t before = 0;                        // the periods that were done when it began: the speakers run a while before anybody is heard
    uint64_t nominal = 0;
    // Playing begins with some periods in hand. If that was not enough, the next beginning waits for more: the system writes in larger pieces.
    unsigned hand = 2;
    bool primed = false;

    // TICKS of the clock in one beat. DONE: the periods so far, the last one at NOW.
    void begin(unsigned direction, uint64_t now, uint64_t ticks, uint64_t done = 0)
    {
        const uint32_t generation = status->generation + 1;
        *status = {};
        status->magic = M8_AUDIO_MAGIC; status->version = M8_AUDIO_ABI; status->direction = direction; status->rate = M8_RATE;
        status->channels = M8_CHANNELS; status->period = M8_PERIOD; status->capacity = M8_CAPACITY; status->generation = generation;
        at = now; length = nominal = ticks * 256; beats = 0; before = done; hand = 2; primed = false; told = 0;
        status->beatTime = now;
        M8_STORE(&status->running, 1u);
    }
    // What of the speakers' sound works, and with which values: whole, in one piece. VERSION: of both, never 0. CROSSED: the left samples go to the right speaker and the other way round
    // (SurfaceAudio::pull), so what was worked out for a speaker has to go to the other side as well.
    uint32_t told = 0;
    bool over = false;
    void voice(uint32_t version, uint32_t parts, const M8VoiceValues &now, bool crossed, const SoundFactory &maker)
    {
        if (!values || (told == version && over == crossed)) return;
        const uint32_t turn = values->turn | 1;
        __atomic_store_n(&values->turn, turn, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        values->serial = now.serial;
        values->parts = parts;
        for (unsigned i = 0; i < 2; ++i) { values->way[i] = now.way[i ^ crossed]; values->trim100[i] = now.trim100[i ^ crossed]; }
        for (unsigned i = 0; i < 3; ++i) values->ceiling1000[i] = now.ceiling1000[i];
        values->old100 = now.old100;
        values->sections = now.sections;
        for (unsigned i = 0; i < M8VoiceSections; ++i) {
            values->section[i] = now.section[i];
            if (const int32_t s = now.section[i].sides; crossed && (s == 1 || s == 2)) values->section[i].sides = 3 - s;
        }
        if (factory) {                          // as they are: the plug-in changes the sides of these
            factory->serial = maker.serial; factory->bytes = maker.bytes; factory->crossed = crossed;
            for (unsigned i = 0; i < M8FactoryRoom; ++i) factory->values[i] = maker.values[i];
        }
        M8_STORE(&values->turn, turn + 1);
        told = version; over = crossed;
    }
    void end(int why) { if (status) { status->fault = why; M8_STORE(&status->running, 0u); } }
    bool pull(int16_t *to)
    {
        const uint64_t done = status->cursor, given = M8_LOAD(&client->cursor), waits = given - done;
        if (given < done || waits > M8_CAPACITY) { ++status->invalidCursors; return false; }
        if (!primed) { if (waits < hand * M8_PERIOD) return false; primed = true; }
        if (waits < M8_PERIOD) {
            // The end of what is played looks the same, and costs nothing.
            status->shortFrames += M8_PERIOD;
            primed = false;
            if (hand < 12) hand += 2;
            return false;
        }
        for (unsigned i = 0; i < M8_PERIOD; ++i) {
            const unsigned slot = unsigned(done + i) & (M8_CAPACITY - 1);
            to[2 * i] = samples[2 * slot];
            to[2 * i + 1] = samples[2 * slot + 1];
        }
        M8_STORE(&status->cursor, done + M8_PERIOD);
        return true;
    }
    void push(const int16_t *from, unsigned frames)
    {
        const uint64_t made = status->cursor, taken = M8_LOAD(&client->cursor), waits = made - taken;
        if (taken > made || waits > M8_CAPACITY) { ++status->invalidCursors; return; }
        if (frames > M8_CAPACITY - waits) { status->shortFrames += frames; return; }
        for (unsigned i = 0; i < frames; ++i) {
            const unsigned slot = unsigned(made + i) & (M8_CAPACITY - 1);
            samples[2 * slot] = from[2 * i];
            samples[2 * slot + 1] = from[2 * i + 1];
        }
        M8_STORE(&status->cursor, made + frames);
    }
    // PERIODS done since the beginning, the last one at NOW.
    void beat(uint64_t periods, uint64_t now)
    {
        periods -= before;
        if (periods / (M8_BEAT / M8_PERIOD) <= beats || periods % (M8_BEAT / M8_PERIOD)) return;
        ++beats;
        const uint64_t due = at + length / 256;
        const int64_t late = int64_t(now - due), most = int64_t(nominal / 256 / 10);
        if (late > most || late < -most) at = now;              // something stood still: from here on anew
        else {
            at = uint64_t(int64_t(due) + late / 8);
            length = uint64_t(int64_t(length) + late * 256 / 64);
            const uint64_t play = nominal / 256;                // at most 0.4 percent beside the nominal rate
            if (length > nominal + play) length = nominal + play;
            if (length < nominal - play) length = nominal - play;
        }
        __atomic_store_n(&status->beatTurn, status->beatTurn + 1, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        status->beatFrames = beats * M8_BEAT;
        status->beatTime = at;
        M8_STORE(&status->beatTurn, status->beatTurn + 1);
    }
};
} // namespace surface8
