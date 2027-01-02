// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The journal before, while and after the Data volume is mounted. The kernel's
// file calls are answered from memory (test_journal.py writes the headers).
#include "../../diagnostics/Journal.h"
#include <cassert>

int main()
{
    std::string want;
    auto text = [&](sam::Journal &j, unsigned i) {
        char line[128];
        snprintf(line, sizeof(line), "Surface M61 test line=%u of the early boot, before there is a volume\n", i);
        j.line("%s", line);
        want += line;
    };
    for (unsigned bytes : {0u, 96u * 1024}) {
        disk = {};
        want.clear();
        sam::Journal j{};
        if (bytes) assert(j.hold(bytes) && !j.hold(bytes));
        // Three states in which nothing may be written: no volume, another one at its place, read-only.
        for (unsigned i = 0; i < 300; ++i) {
            disk.mounted = i >= 100;
            disk.name = i < 200 ? "/private/tmp/elsewhere" : "/System/Volumes/Data";
            disk.readOnly = i >= 200;
            text(j, i);
            if (!(i % 10)) j.flush();
        }
        assert(disk.files.empty() && !j.offset && j.previousError);
        disk.readOnly = false;
        disk.files["/System/Volumes/Data/private/var/log/surface-devices-" SURFACE_VERSION ".log"] = "an earlier boot\n";
        if (bytes) assert(j.used == want.size() && !j.dropped && j.early);
        else assert(j.dropped && j.used <= 2048);
        j.flush();
        assert(j.offset && !j.used && !j.previousError && !j.early && !live);
        const std::string &file = disk.files["/System/Volumes/Data/private/var/log/surface-devices-" SURFACE_VERSION "-0001.log"];
        if (bytes) assert(file == want);
        else assert(file.size() < want.size() && want.compare(0, file.size(), file) == 0);
        assert(disk.files["/System/Volumes/Data/private/var/log/surface-devices-" SURFACE_VERSION ".log"] == "an earlier boot\n");
        // From then on as before: small pieces, one file.
        const std::string before = file;
        want.clear();
        for (unsigned i = 0; i < 200; ++i) { text(j, i); if (!(i % 7)) j.flush(); }
        j.flush();
        assert(file == before + want && disk.files.size() == 2 && !disk.open);
        // A pair of records goes into a file of its own.
        static char pair[2048];
        assert(!j.append(pair, sizeof(pair)) && disk.files.count("/System/Volumes/Data/private/var/log/surface-radio-" SURFACE_VERSION ".bin"));
        assert(j.append(pair, 100) == EINVAL && file == before + want);
    }
    // rc29, the GPU's: it works while the text is whole, in memory or on the volume, and stops when some of it is lost.
    static unsigned now;
    now = 0;
    disk = {};
    {
        sam::Journal g{};
        g.clock = [] { return now += 5; };
        assert(!g.kept() && g.hold(4096) && g.kept());
        text(g, 0);
        g.flush();
        assert(g.kept() && g.previousError && !g.said && g.written == 5);
        disk.mounted = true;
        disk.name = "/System/Volumes/Data";
        text(g, 1);
        g.flush();
        assert(g.kept() && !g.early && !g.used && !live && !g.said && g.written == 10);
        // rc30: nothing of it on the screen but what is meant for it, and everything if asked.
        const unsigned calls = shown, chars = screen;
        text(g, 1);
        assert(shown == calls);
        g.show("gpu:%u ", 14);
        assert(shown == calls + 1 && screen == chars + 7 && g.said == 5);
        g.loud = true;
        text(g, 1);
        assert(shown == calls + 2 && screen > chars + 60 && g.said == 10);
        g.loud = false;
        g.flush();
        disk.mounted = false;
        text(g, 2);
        g.flush();
        assert(!g.kept());
        g.leave();
        // It ends without ever seeing a volume.
        sam::Journal n{};
        assert(n.hold(4096));
        text(n, 3);
        n.leave();
        assert(!live && !n.kept());
        sam::Journal full{};
        assert(full.hold(256));
        for (unsigned i = 0; i < 9; ++i) text(full, i);
        assert(!full.kept());
        full.leave();
        assert(!live);
    }
    // A full early buffer counts what it loses and keeps whole lines.
    disk = {};
    sam::Journal j{};
    assert(j.hold(4096));
    for (unsigned i = 0; i < 100; ++i) text(j, i);
    assert(j.dropped && j.used <= 4096);
    disk.mounted = true;
    disk.name = "/System/Volumes/Data";
    j.flush();
    const std::string &file = disk.files["/System/Volumes/Data/private/var/log/surface-devices-" SURFACE_VERSION ".log"];
    assert(!file.empty() && file.back() == '\n' && !live);
    // 27.3-0.0.17: on request each flush goes to the disk itself. A volume that refuses that has the lines all the same.
    assert(!pushed);
    j.hard = true;
    text(j, 1);
    j.flush();
    assert(pushed == 1 && !j.hardError && j.kept());
    j.flush();
    assert(pushed == 1);
    refusal = ENOTSUP;
    text(j, 2);
    j.flush();
    assert(pushed == 2 && j.hardError == ENOTSUP && j.kept());
    // 27.3-1.1.3: weeks. The first file is the same with and without ROLLS, to the last byte; then two others in turn, and the last lines are always there.
    refusal = 0;
    const std::string folder = "/System/Volumes/Data/private/var/log/", version = SURFACE_VERSION;
    std::string alone;
    for (const bool gpu : {false, true}) for (const bool rolls : {false, true}) for (const bool second : {false, true}) {
        const std::string kind = gpu ? "surface-gpu-" : "surface-devices-", next = gpu ? "surface-gpuon-" : "surface-later-";
        disk = {};
        disk.mounted = true;
        disk.name = "/System/Volumes/Data";
        if (second) disk.files[folder + kind + version + ".log"] = "an earlier boot\n";
        const std::string tail = version + (second ? "-0001" : ""), name = folder + kind + tail + ".log", a = folder + next + tail + "-a.log", b = folder + next + tail + "-b.log";
        if (rolls) disk.files[b] = "left from another time\n";
        sam::Journal w{};
        w.rolls = rolls;
#ifdef SURFACE_M7
        w.gpuTrial = gpu;
#else
        if (gpu) continue;
#endif
        want.clear();
        unsigned turns = 0;
        const size_t earlier = second + rolls;
        for (unsigned i = 0; i < 60000; ++i) {
            text(w, i);
            if (!(i % 9)) w.flush();
            if (w.turn == turns) continue;
            // Just changed: the one before is whole, and nothing was lost between them.
            turns = w.turn;
            const std::string &full = disk.files[turns == 1 ? name : turns % 2 ? b : a], &now = disk.files[turns % 2 ? a : b];
            assert(full.size() > sam::Journal::limit - 2048 && full.size() <= sam::Journal::limit && full.back() == '\n' && !w.previousError && !w.dropped);
            assert(want.compare(want.size() - w.used - now.size() - full.size(), full.size(), full) == 0 && want.compare(want.size() - w.used - now.size(), now.size(), now) == 0);
        }
        w.flush();
        assert(!disk.open && !w.dropped && disk.files[name].size() <= sam::Journal::limit && want.compare(0, disk.files[name].size(), disk.files[name]) == 0);
        if (!rolls) { alone = disk.files[name]; assert(!w.turn && disk.files.size() == earlier + 1 && w.offset == sam::Journal::limit); continue; }
        assert(disk.files[name] == alone && turns >= 7 && disk.files.size() == size_t(second) + 3 && std::string(w.path) == (turns % 2 ? a : b));
        // Between them at least as much as one file holds, up to the last line.
        const std::string &now = disk.files[turns % 2 ? a : b], &old = disk.files[turns % 2 ? b : a];
        assert(want.size() - want.rfind(now) == now.size() && want.compare(want.size() - now.size() - old.size(), old.size(), old) == 0 && now.size() + old.size() > sam::Journal::limit - 2048);
    }
    {
        // No room for the next file: what does not fit any more is counted, the first file stays, and it goes on when there is room.
        disk = {};
        disk.mounted = true;
        disk.name = "/System/Volumes/Data";
        sam::Journal w{};
        w.rolls = true;
        unsigned i = 0;
        while (!w.turn) { if (w.offset > sam::Journal::limit - 8192) full = true; text(w, i++); w.flush(); }
        const std::string kept = disk.files[folder + "surface-devices-" + version + ".log"];
        for (unsigned k = 0; k < 200; ++k) { text(w, i++); w.flush(); }
        assert(w.previousError == ENOSPC && w.dropped && !w.offset && w.turn == 1 && disk.files.size() == 1 && disk.files[folder + "surface-devices-" + version + ".log"] == kept && !disk.open);
        full = false;
        w.flush();
        text(w, i++);
        w.flush();
        assert(!w.previousError && w.offset && disk.files.size() == 2 && disk.files[folder + "surface-devices-" + version + ".log"] == kept);
        // The file is there but cannot be emptied, or not be written: the lines stay in memory as long as there is room, what does not fit is counted, the system's log has one line
        // and not one for each try, and then it goes on as if nothing had been.
        for (const bool emptied : {false, true}) {
            disk = {};
            disk.mounted = true;
            disk.name = "/System/Volumes/Data";
            sam::Journal v{};
            v.rolls = true;
            want.clear();
            i = 0;
            while (v.turn < 2) { text(v, i++); v.flush(); }
            const std::string a = folder + "surface-later-" + version + "-a.log", b = folder + "surface-later-" + version + "-b.log";
            while (v.offset < sam::Journal::limit - 1024) { text(v, i++); v.flush(); }
            const std::string first = disk.files[a], second = disk.files[b];
            const unsigned lines = shown;
            while (v.turn < 3) { text(v, i++); if (v.offset + v.used > sam::Journal::limit) (emptied ? writes : resize) = EIO; v.flush(); }
            const size_t since = want.size() - v.used;
            for (unsigned k = 0; k < 10; ++k) { text(v, i++); v.flush(); }
            assert(!v.dropped && v.used == want.size() - since && v.previousError == EIO && !v.offset && shown == lines + 1 && (emptied ? disk.files[a].size() <= 1024 : disk.files[a] == first) && disk.files[b].compare(0, second.size(), second) == 0);
            const size_t whole = want.size();
            for (unsigned k = 0; k < 100; ++k) { text(v, i++); v.flush(); }
            assert(v.dropped && v.used <= 2048 && v.turn == 3 && shown == lines + 1 && !disk.open);
            writes = resize = 0;
            v.flush();
            assert(!v.previousError && v.offset && !v.used && shown == lines + 2 && disk.files[a].size() == v.offset && disk.files[a].compare(0, whole - since, want, since, whole - since) == 0);
            text(v, i++);
            v.flush();
            assert(!v.previousError && disk.files[a].size() == v.offset && disk.files.size() == 3);
            // Half a write in the middle of a later file: it is cut off, and the lines are there once.
            const std::string good = disk.files[a];
            const size_t from = want.size();
            writes = EIO;
            for (unsigned k = 0; k < 5; ++k) { text(v, i++); v.flush(); }
            assert(v.previousError == EIO && disk.files[a].size() > good.size() && v.offset == good.size());
            writes = 0;
            v.flush();
            assert(!v.previousError && !v.used && disk.files[a] == good + want.substr(from) && v.offset == disk.files[a].size() && !disk.open);
            // Somebody has made it shorter: nothing is written behind a hole.
            disk.files[a].resize(10);
            text(v, i++);
            v.flush();
            assert(v.previousError == EINVAL && disk.files[a].size() == 10);
        }
        // A journal of another name, like the GPU's, ends as before.
        sam::Journal o{};
        o.rolls = true;
        text(o, 1);
        o.flush();
        memcpy(strstr(o.path, "devices"), "xevices", 7);
        disk.files[o.path] = std::string(o.offset, 'x');
        assert(!o.next() && !o.turn);
    }
    // The last line of a file ends one letter before LIMIT, at it, or one beyond: what comes after is kept each time. With "at it" the journal had been silent for the rest of the start.
    for (const int spare : {1, 0, -1}) {
        disk = {};
        disk.mounted = true;
        disk.name = "/System/Volumes/Data";
        sam::Journal j{};
        j.rolls = true;
        const auto put = [&](unsigned n) { const std::string s(n - 1, 'x'); j.line("%s\n", s.c_str()); j.flush(); };
        const auto all = [&] { size_t n = 0; for (const auto &f : disk.files) n += f.second.size(); return n; };
        while (sam::Journal::limit - j.offset > 1100) put(500);
        put(sam::Journal::limit - j.offset - 400);
        assert(!j.turn && j.offset + 400 == sam::Journal::limit);
        put(unsigned(400 - spare));
        assert(j.offset < sam::Journal::limit && j.turn == (spare == 1 ? 0u : 1u));
        const size_t before = all();
        for (unsigned i = 0; i < 100; ++i) put(100);
        assert(all() == before + 100 * 100 && j.turn == 1 && !j.dropped && !j.used && !j.previousError);
    }
    {   // 27.3-1.1.5: with THIN the first file is as it was, byte for byte, and the later ones have few of the fixed lines and all that tells of something. By both ways in: line() and add().
        static unsigned clock;
        static std::string first[2], later[2];
        for (const bool thins : {false, true}) {
            clock = 1000;
            disk = {};
            disk.mounted = true;
            disk.name = "/System/Volumes/Data";
            sam::Journal j{};
            static sam::Thin thin;
            memset(static_cast<void *>(&thin), 0, sizeof(thin));
            thin.now = [] { return clock; };
            j.rolls = true;
            if (thins) j.thin = &thin;
            unsigned events = 0;
            for (unsigned i = 0; j.turn < 1 || events < 40; ++i, clock += 250) {
                j.line("Surface M61 timeline now=%u platform=55 display=70 usb=80 sam=90 battery=100 radio=110 bluetooth=120 touch=130 data=140\n", clock);
                char more[200];
                const int n = snprintf(more, sizeof(more), "Surface M61 temp scan=%u channel=%u decic=381\n%sSurface M61 aer errors=0\n", i, i % 9, j.turn && !(i % 50) ? "Surface M61 cpumode at=1 now=2\n" : "");
                if (j.turn && !(i % 50)) ++events;
                j.add(more, unsigned(n));
                j.flush();
            }
            for (auto &f : disk.files) (f.first.find("later") == std::string::npos ? first : later)[thins] = f.second;
            size_t told = 0;
            for (size_t at = 0; (at = later[thins].find("cpumode", at)) != std::string::npos; ++at) ++told;
            assert(told >= events - 1 && !j.dropped && !j.used);
            if (thins) assert(thin.left > 5000 && later[1].back() == '\n');
        }
        assert(first[0] == first[1] && later[1].size() * 50 < later[0].size());
        // A fixed line whose turn it is, and for which the buffer is full just then: it goes into the file behind what was before it.
        disk = {};
        disk.mounted = true;
        disk.name = "/System/Volumes/Data";
        sam::Journal j{};
        static sam::Thin thin;
        memset(static_cast<void *>(&thin), 0, sizeof(thin));
        thin.now = [] { return clock; };
        j.thin = &thin;
        j.rolls = true;
        for (unsigned i = 0; !j.turn; ++i) j.line("Surface M61 cpumode at=%u now=1 rests=0 first=1056 second=1056 fails=0\n", i);
        j.flush();
        while (j.used + 27 <= 2048) j.line("Surface M61 cpumode at=%s\n", "1");
        assert(j.used + 57 > 2048);
        const unsigned used = j.used, before = j.offset;
        j.line("Surface M61 hci features=1 le=2 buffers=3 mtu=4 packets=5\n");
        assert(j.offset == before + used && j.used && !j.dropped);
        j.flush();
        bool there = false;
        for (auto &f : disk.files) there |= f.second.find("hci features=1") != std::string::npos;
        assert(there);
    }
    {
        // Lines that wait for a beat: how much of them is not in the file yet stands beside them at any moment, and they are written once.
        disk = {};
        sam::Journal j{};
        unsigned told = 77;
        assert(j.hold(4096) && j.widen(1024) && !j.widen(1024));
        j.told = &told;
        j.line("Surface M61 loaded\n");
        assert(!told && j.text() != j.wide);                            // the early text is somewhere else
        disk.mounted = true;
        disk.name = "/System/Volumes/Data";
        j.flush();
        assert(j.offset && !j.used && !told && j.text() == j.wide);
        j.waits = true;
        std::string all;
        for (auto &f : disk.files) all = f.second;
        for (unsigned i = 0, moves = j.moves; i < 200; ++i) {
            char text[64];
            const int n = snprintf(text, sizeof(text), "Surface M61 temp scan=%u\n", i);
            j.add(text, unsigned(n));
            j.flush();
            all += text;
            assert(told == j.used && all.compare(all.size() - told, told, j.wide, told) == 0 && all.size() == j.offset + j.used && j.moves - moves <= i / 20);
        }
        j.write();
        assert(!told && !j.used && !j.dropped);
        for (auto &f : disk.files) assert(f.second == all);
        j.leave();
    }
    puts("PASS the journal keeps the early boot, writes it once and goes on");
}
