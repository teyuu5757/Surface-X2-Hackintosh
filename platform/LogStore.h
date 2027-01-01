// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// rc31. Lines of the drivers on their way to the one that writes the file: whole
// lines in their order, counted if there is no room. The caller serializes.
#pragma once

namespace surface6 {
struct LogStore {
    static constexpr unsigned size = 64 * 1024;
    char *text = nullptr;           // SIZE bytes
    unsigned first = 0, used = 0, dropped = 0;

    bool add(const char *line, unsigned n)
    {
        if (!text || !n || line[n - 1] != '\n' || n > size - used) { ++dropped; return false; }
        for (unsigned i = 0; i < n; ++i) text[(first + used + i) % size] = line[i];
        used += n;
        return true;
    }
    // As many whole lines as fit. A line longer than ROOM is dropped, or it would stay for good.
    unsigned take(char *out, unsigned room)
    {
        for (;;) {
            unsigned end = 0, n = 0;
            while (n < used && n < room) {
                out[n] = text[(first + n) % size];
                if (out[n++] == '\n') end = n;
            }
            if (end || n == used) { remove(end); return end; }
            while (text[(first + n) % size] != '\n') ++n;
            remove(n + 1);
            ++dropped;
        }
    }
private:
    void remove(unsigned n)
    {
        first = (first + n) % size;
        used -= n;
    }
};

// When a driver tells its state: at once, then every 3 seconds five times, then every 15.
struct LogPace {
    unsigned count = 0;
    uint64_t next = 0;
    bool due(uint64_t us)
    {
        if (count && us < next) return false;
        next = us + (++count < 6 ? 3000000 : 15000000);
        return true;
    }
};
} // namespace surface6
