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
    puts("PASS the journal keeps the early boot, writes it once and goes on");
}
