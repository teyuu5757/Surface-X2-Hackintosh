// SPDX-License-Identifier: BSD-2-Clause-Patent
// 27.3-0.1.9. One picture after the other from one camera, with the exposure following the light. Three places in memory take turns: one is
// being written, one is the newest whole picture, and one may be in a reader's hands. One thread calls everything here.
//
// The rules for the exposure are Guoguang's (X1ECameraLadder.h, autoExposure, eaa3489, BSD-2-Clause-Patent) with this model's two cameras. A new
// exposure shows two pictures later (measured), so it is looked at in every third one.
#pragma once
#include "CameraPath.h"

namespace surfacecam {
// What the camera is told, from Microsoft's description of the module (module.py), as lines of text: "size W H LINE FRAME DOTS", then
// "init|mode|start|stop ADDRESS VALUE BYTES DELAY", in hexadecimal but for the sizes and the delay.
struct CameraMode {
    struct Setting { char part; uint8_t bytes; uint16_t at; uint32_t value, wait; };
    static constexpr unsigned most = 640;
    Setting list[most]{};
    unsigned count = 0;
    uint32_t width = 0, height = 0, line = 0, length = 0, dots = 0;       // DOTS: the red one's place among the first four, 0 to 3
    uint32_t stride() const { return (width * 10 / 8 + 15) & ~15u; }
    uint32_t bytes() const { return stride() * height; }
    bool read(const char *p, uint32_t n)
    {
        const char *end = p + n;
        count = width = 0;
        while (p < end) {
            char word[8];
            if (!name(p, end, word)) return false;
            if (word[0] == 's' && word[1] == 'i') {
                char kind[8];
                if (!number(p, end, 10, width) || !number(p, end, 10, height) || !number(p, end, 10, line) || !number(p, end, 10, length) || !name(p, end, kind)) return false;
                dots = kind[0] == 'R' ? 0 : kind[0] == 'B' ? 3 : kind[1] == 'R' ? 1 : 2;
            } else {
                uint32_t at, value, bytes, wait;
                if (count == most || !number(p, end, 16, at) || !number(p, end, 16, value) || !number(p, end, 10, bytes) || !number(p, end, 10, wait)) return false;
                const char part = word[0] == 'i' ? 'i' : word[0] == 'm' ? 'm' : word[0] == 's' && word[2] == 'a' ? 's' : word[0] == 's' && word[2] == 'o' ? 'e' : 0;
                if (!part || at > 0xffff || bytes < 1 || bytes > 2 || value >> 8 * bytes || wait > 100000) return false;
                list[count++] = {part, uint8_t(bytes), uint16_t(at), value, wait};
            }
            while (p < end && (*p == '\n' || *p == ' ')) ++p;
        }
        return count > 2 && width >= 1280 && width <= 4608 && height >= 720 && height <= 3456 && !(width % 4) && !(height % 2) && length > height && length < 65536;
    }
private:
    static bool name(const char *&p, const char *end, char (&to)[8])
    {
        unsigned n = 0;
        while (p < end && *p == ' ') ++p;
        while (p < end && *p > ' ' && n < 7) to[n++] = *p++;
        to[n] = 0;
        return n > 2;
    }
    static bool number(const char *&p, const char *end, unsigned base, uint32_t &v)
    {
        unsigned digits = 0;
        v = 0;
        while (p < end && *p == ' ') ++p;
        for (; p < end && digits < 8; ++p, ++digits) {
            const unsigned c = unsigned(*p), d = c - '0' < 10 ? c - '0' : (c | 32) - 'a' < 6 ? (c | 32) - 'a' + 10 : 99;
            if (d >= base) break;
            v = v * base + d;
        }
        return digits;
    }
};

template<class Board> struct CameraTake {
    enum Why : int { Fine = 0, NoMode = -971, Stalled = -972 };
    enum : unsigned { places = 3, none = 3 };
    Board &b;
    CameraBoard<Board> camera;
    CameraPath<Board> path;
    const CameraMode *mode = nullptr;
    const uint8_t *picture[places]{};       // where the processor reads them
    uint32_t seen[places]{};                // where the camera's side writes them
    unsigned writing = 0, newest = none, reading = none, total = 0;
    uint64_t last = 0;
    uint32_t lines = 0, gain = 1024;        // the exposure: lines, and 1024 for once
    unsigned mean = 0, bright = 0, turn = 0;
    bool on = false, automatic = true;
    int why = 0;
    explicit CameraTake(Board &board) : b(board), camera(board), path(camera) {}

    // BARS: the camera's own test picture instead of the room.
    int start(Lens lens, const CameraMode &m, uint32_t bandwidth, bool bars = false)
    {
        if (on || !m.count) return NoMode;
        on = true;
        mode = &m;
        path.lens = lens;
        writing = 0; newest = reading = none; total = turn = 0; gain = 1024; lines = 1600; automatic = !bars;
        uint32_t id = 0;
        if ((why = camera.power(lens, true)) || (why = camera.identify(lens, id)) || (why = path.open(lens, bandwidth)) || (why = play('i')) || (why = play('m')) ||
            (why = expose()) || (why = lens == Front ? camera.write(lens, 0x0600, bars ? 2 : 0, 2) : camera.write(lens, 0x4503, bars ? 0x80 : 0, 1))) { (void)stop(); return why; }
        path.shape(m.stride(), m.height);
        path.arm(seen[0]);
        if ((why = play('s'))) (void)stop();
        last = b.clock();
        return why;
    }
    // READY is told when a place has a new picture, before it is looked at: the caller makes it readable.
    int step(void (*ready)(void *, unsigned), void *context)
    {
        if (!on) return NoMode;
        if (!path.done()) return b.clock() - last > 1000000 ? why = Stalled : 0;
        last = b.clock();
        ++total;
        const unsigned full = writing;
        for (unsigned i = 0; i < places; ++i) if (i != full && i != reading) { writing = i; break; }
        path.arm(seen[writing]);
        ready(context, full);
        newest = full;
        if (automatic && ++turn == 3) { turn = 0; follow(full); }
        return why;
    }
    // Everything off, the light last. Afterwards nothing is written any more.
    int stop()
    {
        if (!on) return 0;
        const int before = why;
        why = 0;
        if (path.on) { (void)play('e'); b.pause(40000); }
        path.close();
        const int rc = camera.power(path.lens, false);
        closeBus();
        why = before;
        on = false;
        newest = none;
        return rc;
    }

private:
    void closeBus() { if (camera.busy) geni_i2c_stop(&camera.bus); camera.busy = false; }
    int play(char part)
    {
        for (unsigned i = 0; i < mode->count; ++i) if (mode->list[i].part == part) {
            const auto &s = mode->list[i];
            if (const int rc = camera.write(path.lens, s.at, s.value, s.bytes)) return rc;
            if (s.wait) b.pause(s.wait);
        }
        return 0;
    }
    int expose()
    {
        const Lens l = path.lens;
        int rc;
        if (l == Rear) return (rc = camera.write(l, 0x3500, lines << 4, 3)) ? rc : camera.write(l, 0x3508, gain / 8, 2);        // 128 is once
        // 1024 / (1024 - code) times; both at once, by the camera's own hold.
        if ((rc = camera.write(l, 0x0104, 1, 1)) || (rc = camera.write(l, 0x0202, lines, 2)) || (rc = camera.write(l, 0x0204, 1024 - 1024 * 1024 / gain, 2))) return rc;
        return camera.write(l, 0x0104, 0, 1);
    }
    // The green dots' mean above black, in the middle three quarters, should be 50 of 255; between 40 and 62 it is left alone.
    void follow(unsigned place)
    {
        const uint8_t *p = picture[place];
        const unsigned w = mode->width, h = mode->height, stride = mode->stride(), green = mode->dots == 0 || mode->dots == 3 ? 1 : 0;
        uint32_t sum = 0, n = 0, over = 0;
        for (unsigned y = h / 8 & ~1u; y < h * 7 / 8; y += 64)
            for (unsigned x = w / 8 & ~3u; x < w * 7 / 8; x += 32, ++n) { const uint8_t v = p[y * stride + x / 4 * 5 + green]; sum += v; over += v > 250; }
        mean = sum / n > 16 ? sum / n - 16 : 0;
        bright = over * 100 / n;
        if (mean >= 40 && mean <= 62) return;
        const uint32_t old = lines * gain / 1024 ? lines * gain / 1024 : 1, most = mode->length - 48;
        uint32_t want = mean ? old * 50 / mean : old * 4;
        want = want > old * 4 ? old * 4 : want < old / 4 ? old / 4 : want;
        const uint32_t wasLines = lines, wasGain = gain, top = 15 * 1024;
        lines = want < 8 ? 8 : want < most ? want : most;
        gain = uint32_t(uint64_t(want) * 1024 / lines);
        gain = gain < 1024 ? 1024 : gain > top ? top : gain;
        if (lines != wasLines || gain != wasGain) why = expose();
    }
};
} // namespace surfacecam
